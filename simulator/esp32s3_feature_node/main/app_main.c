/*
 * Mục đích: wiring project firmware mô phỏng ESP32-S3.
 * Trách nhiệm: init bounded resources và chạy scheduler/health tasks.
 * Không thu CSI, không chạy DSP thật và không chứa chương trình phía Pi.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sim_config.h"
#include "sim_control.h"
#include "sim_generator.h"
#include "sim_generator_control.h"
#include "sim_feature.h"
#include "sim_health.h"
#include "sim_runtime.h"
#include "sim_scenario.h"
#include "sim_transport.h"
#include "sim_uart.h"

static const char *TAG = "wievac_sim";
#define SIM_FIRMWARE_VERSION "2.0.0-feature-v2"

typedef struct {
    sim_config_t config;
    uint8_t device_uid[6];
    uint32_t boot_id;
    sim_device_type_t device_type;
    sim_generator_t generator;
    sim_generator_control_t *generator_control;
    sim_scenario_t *scenario;
    sim_health_t *health;
    sim_transport_t *transport;
    sim_control_t *control;
    uint32_t feature_v2_sequence;
} app_context_t;

static app_context_t app;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static uint64_t now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

static void scheduler_task(void *argument)
{
    app_context_t *context = argument;
    const TickType_t poll_delay_ticks =
        sim_delay_ticks_at_least_one(SIM_FEATURE_POLL_MS);
    for (;;) {
        const uint64_t current_us = now_us();
        const uint32_t current_ms = (uint32_t)(current_us / 1000ULL);
        sim_scenario_tick(context->scenario, current_ms);
        sim_generator_control_apply_pending(context->generator_control,
                                            &context->generator);
        const sim_profile_t applied_profile = context->generator.profile;
        sim_scenario_snapshot_t snapshot = {0};
        sim_scenario_snapshot(context->scenario, &snapshot);

        if (applied_profile != snapshot.profile) {
            const esp_err_t profile_err = sim_generator_set_profile(
                &context->generator, snapshot.profile, current_ms);
            if (profile_err != ESP_OK) {
                ESP_LOGW(TAG, "Profile update failed: %s",
                         esp_err_to_name(profile_err));
            }
        }

        sim_feature_schedule_t schedule = {0};
        sim_scenario_schedule_feature(context->scenario, current_us, &schedule);
        if (schedule.due || schedule.suppressed_paused) {
            sim_health_increment(context->health, SIM_METRIC_SCHEDULED_TICK);
            sim_health_add(context->health, SIM_METRIC_DEADLINE_MISS,
                           schedule.missed_ticks);
        }
        if (schedule.suppressed_paused) {
            sim_health_increment(context->health, SIM_METRIC_SUPPRESSED_PAUSED);
        } else if (schedule.due) {
            csi_feature_packet_t packet;
            esp_err_t err = ESP_ERR_TIMEOUT;
            const uint64_t generated_at_us = now_us();
            sim_health_record_generation_lateness(
                context->health,
                generated_at_us >= schedule.scheduled_deadline_us
                    ? generated_at_us - schedule.scheduled_deadline_us
                    : 0U);
            err = sim_generator_generate(&context->generator,
                                         context->config.node_id,
                                         (uint32_t)(generated_at_us / 1000ULL),
                                         &packet);
            if (err == ESP_OK) {
                sim_health_increment(context->health, SIM_METRIC_GENERATED);
                sim_health_set_latest(context->health, &packet);
                wievac_feature_frame_t frame = {0};
                frame.generated_at_us = generated_at_us;
                frame.scheduled_deadline_us = schedule.scheduled_deadline_us;
                frame.expire_at_us = generated_at_us +
                    ((uint64_t)sim_config_feature_ttl_ms(&context->config,
                                                          snapshot.state) * 1000ULL);
                bool authorized = false;
                if (context->config.feature_wire_mode == SIM_FEATURE_WIRE_V1_LEGACY) {
                    frame.length = sizeof(packet);
                    memcpy(frame.data, &packet, sizeof(packet));
                    sim_health_increment(context->health, SIM_METRIC_FEATURE_V1_GENERATED);
                    authorized =
                        sim_scenario_feature_tx_permitted(
                            context->scenario, current_ms, frame.length) ==
                        SIM_GRANT_ALLOW;
                } else {
                    const uint32_t sequence = ++context->feature_v2_sequence;
                    const size_t requested =
                        sim_feature_body_current_requested_size(
                            sequence, snapshot.state);
                    uint8_t body[WIEVAC_FEATURE_BODY_MAX_SIZE];
                    size_t body_len = 0u;
                    size_t frame_len = 0u;
                    sim_feature_body_provider_set_sample(&packet, snapshot.profile,
                                                         snapshot.state);
                    if (requested < WIEVAC_FEATURE_BODY_MIN_SIZE) {
                        sim_health_increment(context->health, SIM_METRIC_FEATURE_BODY_UNDERSIZE);
                        continue;
                    }
                    if (requested > WIEVAC_FEATURE_BODY_MAX_SIZE) {
                        sim_health_increment(context->health, SIM_METRIC_FEATURE_BODY_OVERSIZE);
                        continue;
                    }
                    if (sim_feature_body_build(body, sizeof(body), requested,
                                               generated_at_us, &body_len) != ESP_OK) {
                        sim_health_increment(context->health, SIM_METRIC_FEATURE_LENGTH_REJECT);
                        continue;
                    }
                    const uint16_t exact_frame_len =
                        (uint16_t)(WIEVAC_FEATURE_V2_HEADER_SIZE + body_len);
                    const bool sustained_grant_required =
                        (snapshot.state == SIM_STATE_WATCH ||
                         snapshot.state == SIM_STATE_EMERGENCY) &&
                        snapshot.mode != SIM_MODE_AUTONOMOUS;
                    const bool bootstrap_allowed =
                        snapshot.state == SIM_STATE_EMERGENCY &&
                        sustained_grant_required &&
                        sim_scenario_bootstrap_available(context->scenario,
                                                         current_ms);
                    sim_grant_permission_t denial = SIM_GRANT_DENY_NO_GRANT;
                    const sim_feature_authorization_t authorization =
                        bootstrap_allowed
                            ? SIM_FEATURE_AUTH_BOOTSTRAP
                            : sim_scenario_preview_authorization(
                                  context->scenario, current_ms,
                                  exact_frame_len, &denial);
                    authorized = authorization != SIM_FEATURE_AUTH_DENIED;
                    uint8_t flags = WIEVAC_FEATURE_FLAG_SIMULATOR_BODY;
                    if (snapshot.state == SIM_STATE_EMERGENCY) {
                        flags |= WIEVAC_FEATURE_FLAG_EMERGENCY;
                    }
                    if (authorization == SIM_FEATURE_AUTH_GRANT) {
                        flags |= WIEVAC_FEATURE_FLAG_GRANT_CONTROLLED;
                    } else if (authorization == SIM_FEATURE_AUTH_BOOTSTRAP) {
                        flags |= WIEVAC_FEATURE_FLAG_EMERGENCY_BOOTSTRAP;
                    }
                    if (sim_feature_v2_encode(frame.data, sizeof(frame.data),
                                              context->config.node_id,
                                              context->config.zone_id, flags,
                                              sequence, packet.timestamp,
                                              context->boot_id, body, body_len,
                                              &frame_len) != ESP_OK) {
                        sim_health_increment(context->health, SIM_METRIC_FEATURE_LENGTH_REJECT);
                        continue;
                    }
                    frame.length = (uint16_t)frame_len;
                    frame.body_length = (uint16_t)body_len;
                    frame.sequence = sequence;
                    frame.authorization = (uint8_t)authorization;
                    sim_health_increment(context->health, SIM_METRIC_FEATURE_V2_GENERATED);
                    sim_health_add(context->health, SIM_METRIC_FEATURE_BODY_BYTES_GENERATED,
                                   (uint32_t)body_len);
                }
                if (authorized) {
                    (void)sim_transport_enqueue_feature(context->transport, &frame);
                } else {
                    sim_health_increment(context->health,
                                         SIM_METRIC_SUPPRESSED_NO_GRANT);
                    if (context->config.feature_wire_mode == SIM_FEATURE_WIRE_V2_150_200 &&
                        (snapshot.state == SIM_STATE_WATCH ||
                         snapshot.state == SIM_STATE_EMERGENCY)) {
                        sim_transport_request_alert(
                            context->transport,
                            snapshot.state == SIM_STATE_EMERGENCY ? 2u : 1u,
                            frame.body_length, snapshot.desired_rate_hz * 100u,
                            1u, snapshot.emergency_latched);
                    }
                }
            } else {
                sim_health_increment(context->health, SIM_METRIC_INVALID_FEATURE);
            }
        }
        vTaskDelay(poll_delay_ticks);
    }
}

static void build_and_send_hello(app_context_t *context)
{
    uint8_t payload[40] = {0};
    memcpy(&payload[0], context->device_uid, 6);
    payload[6] = context->config.node_id;
    payload[7] = (uint8_t)context->device_type;
    sim_protocol_put_u16(&payload[8], context->config.zone_id);
    sim_protocol_put_u32(&payload[10], context->boot_id);
    payload[14] = 1U; /* firmware protocol major */
    payload[15] = 0U; /* firmware protocol minor */
    snprintf((char *)&payload[16], 24, "%.23s", context->config.device_label);
    (void)sim_transport_enqueue_telemetry(context->transport, SIM_TELEM_HELLO,
                                          payload, sizeof(payload));
}

static void health_task(void *argument)
{
    app_context_t *context = argument;
    bool was_connected = false;
    sim_operational_state_t last_state = SIM_STATE_COUNT;
    sim_link_state_t last_link = SIM_LINK_COUNT;
    uint64_t last_error_total = UINT64_MAX;
    uint64_t next_compact_us = now_us();
    uint64_t next_extended_us = now_us();
    const uint64_t compact_period_us =
        1000000ULL / context->config.health_compact_hz;
    const uint64_t extended_period_us =
        (uint64_t)context->config.health_extended_sec * 1000000ULL;
    for (;;) {
        const bool connected = sim_transport_is_connected(context->transport);
        const bool reconnected = connected && !was_connected;
        if (reconnected) {
            build_and_send_hello(context);
        }
        wifi_ap_record_t ap_info;
        if (connected && esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            sim_health_set_rssi(context->health, ap_info.rssi);
        }
        was_connected = connected;

        const uint64_t current_us = now_us();
        const uint32_t current_ms = now_ms();
        sim_scenario_snapshot_t scenario = {0};
        sim_metrics_snapshot_t metrics = {0};
        sim_scenario_snapshot(context->scenario, &scenario);
        sim_health_snapshot(context->health, current_ms, &metrics);

        if (current_us >= next_compact_us) {
            uint8_t compact[SIM_HEALTH_COMPACT_PAYLOAD_SIZE];
            uint16_t compact_len = 0U;
            if (sim_health_build_compact_payload(
                    context->device_uid, context->config.node_id,
                    context->config.zone_id, (uint8_t)context->device_type,
                    current_ms, &scenario, &metrics,
                    sim_transport_low_latency_active(context->transport),
                    sim_transport_faults_active(context->transport),
                    compact, sizeof(compact), &compact_len) == ESP_OK) {
                (void)sim_transport_enqueue_telemetry(
                    context->transport, SIM_TELEM_HEALTH_COMPACT,
                    compact, compact_len);
            }
            const uint64_t skipped = (current_us - next_compact_us) /
                                     compact_period_us;
            next_compact_us += (skipped + 1ULL) * compact_period_us;
        }

        const uint64_t error_total =
            metrics.socket_errors + metrics.queue_drops + metrics.stale_drops +
            metrics.invalid_commands + metrics.rejected_commands +
            metrics.wifi_ps_errors;
        const bool event_due =
            reconnected || scenario.state != last_state ||
            scenario.link != last_link ||
            (last_error_total != UINT64_MAX && error_total != last_error_total);
        const bool periodic_due =
            extended_period_us > 0U && current_us >= next_extended_us;
        if (event_due || periodic_due) {
            uint8_t extended[144];
            uint16_t extended_len = 0U;
            if (sim_health_build_payload(
                    context->device_uid, context->config.node_id,
                    context->config.zone_id, (uint8_t)context->device_type,
                    context->boot_id, current_ms, esp_get_free_heap_size(),
                    esp_get_minimum_free_heap_size(), SIM_FIRMWARE_VERSION,
                    &scenario, &metrics, extended, sizeof(extended),
                    &extended_len) == ESP_OK) {
                (void)sim_transport_enqueue_telemetry(
                    context->transport, SIM_TELEM_HEALTH_EXTENDED,
                    extended, extended_len);
            }
            if (extended_period_us > 0U) {
                next_extended_us = current_us + extended_period_us;
            }
        }
        last_state = scenario.state;
        last_link = scenario.link;
        last_error_total = error_total;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static esp_err_t initialize_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    return err;
}

void app_main(void)
{
    ESP_ERROR_CHECK(initialize_nvs());
    ESP_ERROR_CHECK(sim_config_load(&app.config));
    ESP_ERROR_CHECK(esp_read_mac(app.device_uid, ESP_MAC_WIFI_STA));
    app.boot_id = esp_random();
#if CONFIG_IDF_TARGET_ESP32S3
    app.device_type = SIM_DEVICE_ESP32_S3;
#else
#error "WiEvac simulator supports ESP32-S3 only"
#endif

    ESP_ERROR_CHECK(sim_generator_control_init(&app.generator_control));
    const uint32_t current_ms = now_ms();
    ESP_ERROR_CHECK(sim_health_init(&app.health, current_ms));
    ESP_ERROR_CHECK(sim_scenario_init(&app.scenario, &app.config, current_ms));
    ESP_ERROR_CHECK(sim_generator_init(&app.generator, &app.config,
                                       app.config.default_profile, current_ms));
    sim_feature_body_provider_configure(app.config.scenario_seed,
                                        app.config.feature_body_default_size,
                                        app.config.feature_body_size_pattern);
    ESP_ERROR_CHECK(sim_transport_init(&app.transport, &app.config,
                                       app.device_uid, app.boot_id,
                                       app.scenario, app.health));
    ESP_ERROR_CHECK(sim_transport_start(app.transport));
    ESP_ERROR_CHECK(sim_control_start(
        &app.control, &app.config, app.device_uid, app.boot_id, app.scenario,
        app.generator_control, app.transport, app.health));
    ESP_ERROR_CHECK(sim_uart_start(
        &app.config, app.scenario, app.generator_control,
        app.transport, app.health));
    ESP_ERROR_CHECK(
        xTaskCreate(scheduler_task, "sim_scheduler", SIM_TASK_STACK_FEATURE,
                    &app, SIM_TASK_PRIO_FEATURE, NULL) == pdPASS
            ? ESP_OK
            : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(
        xTaskCreate(health_task, "sim_health", SIM_TASK_STACK_HEALTH,
                    &app, SIM_TASK_PRIO_HEALTH, NULL) == pdPASS
            ? ESP_OK
            : ESP_ERR_NO_MEM);

    ESP_LOGI(TAG,
             "Ready node=%u zone=%u uid=%02x:%02x:%02x:%02x:%02x:%02x boot=%" PRIu32,
             (unsigned)app.config.node_id, (unsigned)app.config.zone_id,
             (unsigned)app.device_uid[0], (unsigned)app.device_uid[1],
             (unsigned)app.device_uid[2], (unsigned)app.device_uid[3],
             (unsigned)app.device_uid[4], (unsigned)app.device_uid[5],
             app.boot_id);
    ESP_LOGI(TAG, "Feature UDP %s:%u (%s), control :%u, telemetry :%u",
             app.config.pi_ipv4, (unsigned)app.config.feature_port,
             app.config.feature_wire_mode == SIM_FEATURE_WIRE_V2_150_200 ?
                 "V2 182..232 bytes" : "V1 17 bytes",
             (unsigned)app.config.control_port,
             (unsigned)app.config.telemetry_port);
}
