/*
 * Mục đích: triển khai control V1 và discovery slot hash.
 * Trách nhiệm: length/version/target/CRC/HMAC/replay trước mọi side effect.
 * Không được coi CRC là authentication production; unsigned chỉ dành build lab.
 */
#include "sim_control.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "sim_protocol.h"
#include "sim_runtime.h"

static const char *TAG = "sim_control";

typedef struct {
    uint32_t epoch;
    uint16_t zone;
    uint16_t slot_count;
    uint16_t slot_duration_ms;
    uint16_t guard_ms;
    uint8_t flags;
    bool pending;
} discovery_request_t;

typedef struct {
    uint32_t boot_id;
    uint32_t last_sequence;
    uint32_t last_seen_ms;
    esp_err_t last_status;
    bool used;
} replay_slot_t;

struct sim_control {
    sim_config_t config;
    uint8_t device_uid[6];
    uint32_t node_boot_id;
    sim_scenario_t *scenario;
    sim_generator_control_t *generator_control;
    sim_transport_t *transport;
    sim_health_t *health;
    SemaphoreHandle_t discovery_lock;
    TaskHandle_t discovery_task;
    discovery_request_t discovery;
    replay_slot_t replay[4];
};

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void close_control_socket(sim_control_t *control, int socket_fd)
{
    if (socket_fd >= 0 && close(socket_fd) != 0) {
        sim_health_increment(control->health, SIM_METRIC_SOCKET_ERROR);
    }
}

static bool target_matches(const sim_control_t *control,
                           const sim_control_message_t *message)
{
    switch (message->target_kind) {
    case SIM_TARGET_NODE: return message->target_id == control->config.node_id;
    case SIM_TARGET_ZONE: return message->target_zone == control->config.zone_id;
    case SIM_TARGET_ALL_LAB: return true;
    default: return false;
    }
}

static void send_ack(sim_control_t *control, const sim_control_message_t *message,
                     esp_err_t status, bool duplicate)
{
    uint8_t payload[16];
    uint16_t length;
    if (sim_health_build_ack(message->controller_boot_id,
                             message->command_sequence, (uint16_t)status,
                             duplicate, payload, sizeof(payload), &length) == ESP_OK) {
        (void)sim_transport_enqueue_telemetry(control->transport, SIM_TELEM_ACK,
                                              payload, length);
    }
}

static esp_err_t require_payload(const sim_control_message_t *message,
                                 uint16_t expected)
{
    return message->payload_len == expected ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t apply_discovery(sim_control_t *control,
                                 const sim_control_message_t *message)
{
    if (require_payload(message, 13U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
    discovery_request_t request = {
        .epoch = sim_protocol_get_u32(&message->payload[0]),
        .zone = sim_protocol_get_u16(&message->payload[4]),
        .slot_count = sim_protocol_get_u16(&message->payload[6]),
        .slot_duration_ms = sim_protocol_get_u16(&message->payload[8]),
        .guard_ms = sim_protocol_get_u16(&message->payload[10]),
        .flags = message->payload[12],
        .pending = true,
    };
    if (request.slot_count == 0U || request.slot_count > 1024U ||
        request.slot_duration_ms < 2U || request.slot_duration_ms > 10000U ||
        request.guard_ms >= request.slot_duration_ms || request.flags != 0U ||
        (request.zone != 0xFFFFU && request.zone != control->config.zone_id)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(control->discovery_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    control->discovery = request;
    xSemaphoreGive(control->discovery_lock);
    xTaskNotifyGive(control->discovery_task);
    return ESP_OK;
}

static esp_err_t apply_command(sim_control_t *control,
                               const sim_control_message_t *message)
{
    const uint32_t current_ms = now_ms();
    switch (message->type) {
    case SIM_CMD_SET_MODE:
        if (require_payload(message, 1U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        return sim_scenario_set_mode(control->scenario,
                                     (sim_control_mode_t)message->payload[0],
                                     current_ms);
    case SIM_CMD_SET_STATE:
        if (require_payload(message, 1U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        return sim_scenario_set_state(
            control->scenario, (sim_operational_state_t)message->payload[0],
            current_ms, message->authenticated);
    case SIM_CMD_SET_SCENARIO:
        if (require_payload(message, 1U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        return sim_scenario_set_profile(
            control->scenario, (sim_profile_t)message->payload[0], current_ms);
    case SIM_CMD_SET_RATE:
        if (require_payload(message, 2U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        return sim_scenario_set_rate(control->scenario,
                                     sim_protocol_get_u16(message->payload));
    case SIM_CMD_SET_PROFILE_PARAMS: {
        if (require_payload(message, 60U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        if (message->payload[1] != 0U || message->payload[2] != 0U ||
            message->payload[3] != 0U) return ESP_ERR_INVALID_ARG;
        const sim_profile_t profile = (sim_profile_t)message->payload[0];
        sim_profile_config_t params = {
            .baseline_delta = sim_protocol_get_f32(&message->payload[4]),
            .baseline_std = sim_protocol_get_f32(&message->payload[8]),
            .baseline_sad = sim_protocol_get_f32(&message->payload[12]),
            .target_delta = sim_protocol_get_f32(&message->payload[16]),
            .target_std = sim_protocol_get_f32(&message->payload[20]),
            .target_sad = sim_protocol_get_f32(&message->payload[24]),
            .noise = sim_protocol_get_f32(&message->payload[28]),
            .min_delta = 0.0f,
            .min_std = 0.0f,
            .min_sad = 0.0f,
            .max_delta = control->config.max_delta,
            .max_std = control->config.max_std,
            .max_sad = control->config.max_sad,
            .warmup_ms = sim_protocol_get_u32(&message->payload[32]),
            .start_delay_ms = sim_protocol_get_u32(&message->payload[36]),
            .ramp_up_ms = sim_protocol_get_u32(&message->payload[40]),
            .hold_ms = sim_protocol_get_u32(&message->payload[44]),
            .ramp_down_ms = sim_protocol_get_u32(&message->payload[48]),
            .duration_ms = sim_protocol_get_u32(&message->payload[52]),
            .seed = sim_protocol_get_u32(&message->payload[56]),
            .shock = false,
        };
        if (profile >= SIM_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
        esp_err_t err = sim_generator_control_enqueue_params(
            control->generator_control, profile, &params, current_ms);
        if (err == ESP_OK)
            err = sim_scenario_set_profile(control->scenario, profile,
                                           current_ms);
        return err;
    }
    case SIM_CMD_START:
        if (require_payload(message, 0U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        sim_scenario_set_running(control->scenario, true);
        return ESP_OK;
    case SIM_CMD_PAUSE:
        if (require_payload(message, 0U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        sim_scenario_set_running(control->scenario, false);
        return ESP_OK;
    case SIM_CMD_RESET:
        if (require_payload(message, 0U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        {
        const esp_err_t generator_err = sim_generator_control_enqueue_reset(
            control->generator_control, current_ms);
        if (generator_err != ESP_OK) return generator_err;
        sim_scenario_reset(control->scenario, current_ms);
        }
        return ESP_OK;
    case SIM_CMD_GRANT:
        if (require_payload(message, 12U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        if (control->config.feature_wire_mode == SIM_FEATURE_WIRE_V2_150_200 &&
            !control->config.grant_v1_compatibility) return ESP_ERR_NOT_SUPPORTED;
        if (control->config.feature_wire_mode == SIM_FEATURE_WIRE_V2_150_200) {
            const uint32_t grant_id = sim_protocol_get_u32(&message->payload[0]);
            const uint32_t max_packets = sim_protocol_get_u32(&message->payload[4]);
            const uint32_t max_bytes = max_packets > (UINT32_MAX / WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE)
                ? UINT32_MAX : max_packets * WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE;
            const esp_err_t v1_map = sim_scenario_set_grant_v2(
                control->scenario, grant_id, max_packets, max_bytes,
                sim_protocol_get_u32(&message->payload[8]), 1000u, 0u, current_ms);
            if (v1_map == ESP_OK) sim_transport_notify_grant(control->transport);
            return v1_map;
        }
        return sim_scenario_set_grant(
            control->scenario, sim_protocol_get_u32(&message->payload[0]),
            sim_protocol_get_u32(&message->payload[4]),
            sim_protocol_get_u32(&message->payload[8]), current_ms);
    case SIM_CMD_GRANT_V2: {
        if (require_payload(message, 20U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        const esp_err_t grant_result = sim_scenario_set_grant_v2(
            control->scenario, sim_protocol_get_u32(&message->payload[0]),
            sim_protocol_get_u32(&message->payload[4]),
            sim_protocol_get_u32(&message->payload[8]),
            sim_protocol_get_u32(&message->payload[12]),
            sim_protocol_get_u16(&message->payload[16]),
            sim_protocol_get_u16(&message->payload[18]), current_ms);
        if (grant_result == ESP_OK) sim_transport_notify_grant(control->transport);
        return grant_result;
    }
    case SIM_CMD_DISCOVERY_WINDOW:
        return apply_discovery(control, message);
    case SIM_CMD_SET_FAULTS: {
        if (require_payload(message, 14U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        sim_fault_config_t faults;
        sim_transport_get_faults(control->transport, &faults);
        faults.loss_percent = message->payload[0];
        faults.duplicate_percent = message->payload[1];
        faults.reorder_percent = message->payload[2];
        faults.burst_loss_length = message->payload[3];
        faults.jitter_min_ms = sim_protocol_get_u16(&message->payload[4]);
        faults.jitter_max_ms = sim_protocol_get_u16(&message->payload[6]);
        faults.pause_until_ms = current_ms +
            sim_protocol_get_u32(&message->payload[8]);
        faults.force_disconnect = message->payload[12] != 0U;
        faults.expire_controller_lease = message->payload[13] != 0U;
        if (faults.loss_percent > 100U ||
            faults.duplicate_percent > 100U ||
            faults.reorder_percent > 100U ||
            faults.jitter_min_ms > faults.jitter_max_ms) {
            return ESP_ERR_INVALID_ARG;
        }
        if (faults.expire_controller_lease) {
            sim_scenario_expire_lease(control->scenario);
        }
        return sim_transport_set_faults(control->transport, &faults);
    }
    case SIM_CMD_SET_FEATURE_BODY: {
        if (require_payload(message, 3U) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        const sim_feature_body_size_pattern_t pattern =
            (sim_feature_body_size_pattern_t)message->payload[0];
        const uint16_t body_size = sim_protocol_get_u16(&message->payload[1]);
        if (pattern == SIM_FEATURE_BODY_FIXED &&
            body_size != 150U && body_size != 175U && body_size != 200U) {
            return ESP_ERR_INVALID_ARG;
        }
        if (pattern != SIM_FEATURE_BODY_FIXED &&
            pattern != SIM_FEATURE_BODY_SEEDED_RANDOM &&
            pattern != SIM_FEATURE_BODY_SCENARIO_DEPENDENT) {
            return ESP_ERR_INVALID_ARG;
        }
        return sim_feature_body_provider_set_size(body_size, pattern);
    }
    case SIM_CMD_PING:
        return require_payload(message, 0U);
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

static void handle_datagram(sim_control_t *control, const uint8_t *data,
                            size_t length)
{
    if (length == 1U && data[0] == 0xFFU) {
        if (!control->config.allow_legacy_0xff) {
            sim_health_increment(control->health, SIM_METRIC_INVALID_COMMAND);
            return;
        }
        /* Cờ lab explicit là ngoại lệ duy nhất cho raw legacy không xác thực. */
        const uint32_t current_ms = now_ms();
        if (sim_generator_control_enqueue_reset(
                control->generator_control, current_ms) != ESP_OK) {
            sim_health_increment(control->health, SIM_METRIC_REJECTED_COMMAND);
            return;
        }
        sim_scenario_reset(control->scenario, current_ms);
        return;
    }

    sim_control_message_t message;
    esp_err_t err = sim_protocol_decode_control(
        data, length, control->config.control_hmac_key,
        control->config.allow_unsigned_lab_control, &message);
    if (err != ESP_OK || !target_matches(control, &message)) {
        sim_health_increment(control->health, SIM_METRIC_INVALID_COMMAND);
        return;
    }
    replay_slot_t *slot = NULL;
    replay_slot_t *oldest = &control->replay[0];
    for (size_t i = 0; i < sizeof(control->replay) / sizeof(control->replay[0]); ++i) {
        if (control->replay[i].used &&
            control->replay[i].boot_id == message.controller_boot_id) {
            slot = &control->replay[i];
            break;
        }
        if (!control->replay[i].used) {
            oldest = &control->replay[i];
        } else if (oldest->used &&
                   (int32_t)(control->replay[i].last_seen_ms -
                             oldest->last_seen_ms) < 0) {
            oldest = &control->replay[i];
        }
    }
    bool duplicate = false;
    if (slot != NULL) {
        if (message.command_sequence == slot->last_sequence) {
            duplicate = true;
        } else if ((int32_t)(message.command_sequence -
                             slot->last_sequence) < 0) {
            sim_health_increment(control->health, SIM_METRIC_REJECTED_COMMAND);
            send_ack(control, &message, ESP_ERR_INVALID_STATE, false);
            return;
        }
    }
    if (duplicate) {
        sim_health_increment(control->health, SIM_METRIC_DUPLICATE_COMMAND);
        send_ack(control, &message, slot->last_status, true);
        return;
    }

    err = apply_command(control, &message);
    if (slot == NULL) slot = oldest;
    slot->used = true;
    slot->boot_id = message.controller_boot_id;
    slot->last_sequence = message.command_sequence;
    slot->last_seen_ms = now_ms();
    slot->last_status = err;
    if (err == ESP_OK) {
        sim_scenario_note_command(control->scenario,
                                  message.controller_boot_id,
                                  message.command_sequence,
                                  message.ttl_or_lease_ms, now_ms());
    } else {
        sim_health_increment(control->health, SIM_METRIC_REJECTED_COMMAND);
    }
    send_ack(control, &message, err, false);
}

static void receiver_task(void *argument)
{
    sim_control_t *control = argument;
    uint8_t buffer[SIM_PROTOCOL_MAX_DATAGRAM];
    for (;;) {
        if (!sim_transport_is_connected(control->transport)) {
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
        if (sock < 0) {
            sim_health_increment(control->health, SIM_METRIC_SOCKET_ERROR);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        const struct timeval timeout = {.tv_sec = 1, .tv_usec = 0};
        if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                       sizeof(timeout)) != 0) {
            close_control_socket(control, sock);
            sim_health_increment(control->health, SIM_METRIC_SOCKET_ERROR);
            continue;
        }
        struct sockaddr_in local = {
            .sin_family = AF_INET,
            .sin_port = htons(control->config.control_port),
            .sin_addr.s_addr = htonl(INADDR_ANY),
        };
        if (bind(sock, (const struct sockaddr *)&local, sizeof(local)) != 0) {
            close_control_socket(control, sock);
            sim_health_increment(control->health, SIM_METRIC_SOCKET_ERROR);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        while (sim_transport_is_connected(control->transport)) {
            struct sockaddr_in source;
            socklen_t source_len = sizeof(source);
            const int received =
                recvfrom(sock, buffer, sizeof(buffer), 0,
                         (struct sockaddr *)&source, &source_len);
            if (received > 0) {
                handle_datagram(control, buffer, (size_t)received);
            } else if (received < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                sim_health_increment(control->health, SIM_METRIC_SOCKET_ERROR);
                break;
            }
        }
        close_control_socket(control, sock);
    }
}

static uint32_t discovery_hash(const sim_control_t *control, uint32_t epoch)
{
    uint8_t input[14];
    memcpy(input, control->device_uid, 6);
    sim_protocol_put_u32(&input[6], control->node_boot_id);
    sim_protocol_put_u32(&input[10], epoch);
    return sim_protocol_crc32(input, sizeof(input));
}

static void discovery_task(void *argument)
{
    sim_control_t *control = argument;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        discovery_request_t request;
        if (xSemaphoreTake(control->discovery_lock, pdMS_TO_TICKS(20)) != pdTRUE)
            continue;
        request = control->discovery;
        control->discovery.pending = false;
        xSemaphoreGive(control->discovery_lock);
        if (!request.pending || request.slot_count == 0U) continue;

        const uint32_t hash = discovery_hash(control, request.epoch);
        const uint16_t slot = (uint16_t)(hash % request.slot_count);
        const uint16_t usable =
            request.slot_duration_ms > (2U * request.guard_ms)
                ? request.slot_duration_ms - (2U * request.guard_ms)
                : 1U;
        const uint16_t jitter = (uint16_t)((hash >> 16) % usable);
        const uint32_t wait_ms =
            ((uint32_t)slot * request.slot_duration_ms) +
            request.guard_ms + jitter;
        vTaskDelay(pdMS_TO_TICKS(wait_ms));

        uint8_t payload[16] = {0};
        sim_protocol_put_u32(&payload[0], request.epoch);
        sim_protocol_put_u16(&payload[4], slot);
        payload[6] = control->config.node_id;
        sim_protocol_put_u16(&payload[7], control->config.zone_id);
        memcpy(&payload[9], control->device_uid, 6);
        payload[15] = request.flags;
        (void)sim_transport_enqueue_telemetry(
            control->transport, SIM_TELEM_DISCOVERY_RESPONSE,
            payload, sizeof(payload));
        /* Không có ACK cấp epoch thì controller phải mở epoch sau; không retry nóng. */
    }
}

esp_err_t sim_control_start(sim_control_t **control_out,
                            const sim_config_t *config,
                            const uint8_t device_uid[6], uint32_t node_boot_id,
                            sim_scenario_t *scenario,
                            sim_generator_control_t *generator_control,
                            sim_transport_t *transport, sim_health_t *health)
{
    if (control_out == NULL || config == NULL || device_uid == NULL ||
        scenario == NULL || generator_control == NULL ||
        transport == NULL || health == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    sim_control_t *control = calloc(1, sizeof(*control));
    if (control == NULL) return ESP_ERR_NO_MEM;
    control->config = *config;
    memcpy(control->device_uid, device_uid, sizeof(control->device_uid));
    control->node_boot_id = node_boot_id;
    control->scenario = scenario;
    control->generator_control = generator_control;
    control->transport = transport;
    control->health = health;
    control->discovery_lock = xSemaphoreCreateMutex();
    if (control->discovery_lock == NULL) return ESP_ERR_NO_MEM;
    if (xTaskCreate(discovery_task, "sim_discovery", SIM_TASK_STACK_DISCOVERY,
                    control, SIM_TASK_PRIO_DISCOVERY,
                    &control->discovery_task) != pdPASS ||
        xTaskCreate(receiver_task, "sim_control", SIM_TASK_STACK_CONTROL,
                    control, SIM_TASK_PRIO_CONTROL, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    *control_out = control;
    ESP_LOGI(TAG, "Control V1 listening on UDP %u",
             (unsigned)config->control_port);
    return ESP_OK;
}
