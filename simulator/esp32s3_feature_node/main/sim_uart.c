/*
 * Mục đích: hiện thực command UART cho hardware test độc lập.
 * Trách nhiệm: parser bounded, reject số ngoài miền/NaN/Inf.
 * Không được in secret hoặc bỏ qua lỗi command âm thầm.
 */
#include "sim_uart.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sim_runtime.h"

static const char *TAG = "sim_uart";

typedef struct {
    sim_config_t *config;
    sim_scenario_t *scenario;
    sim_generator_control_t *generator_control;
    sim_transport_t *transport;
    sim_health_t *health;
} uart_context_t;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool parse_float_value(const char *text, float *value)
{
    if (text == NULL || value == NULL) return false;
    errno = 0;
    char *end;
    const float candidate = strtof(text, &end);
    if (errno != 0 || end == text || *end != '\0' || !isfinite(candidate)) return false;
    *value = candidate;
    return true;
}

static bool parse_u32_value(const char *text, uint32_t maximum, uint32_t *value)
{
    if (text == NULL || value == NULL || text[0] == '-') return false;
    errno = 0;
    char *end;
    const unsigned long candidate = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || candidate > maximum) return false;
    *value = (uint32_t)candidate;
    return true;
}

static void print_help(void)
{
    puts("status | start | pause | reset");
    puts("mode <autonomous|controlled|hybrid>");
    puts("state <normal|watch|emergency|recovery>");
    puts("scenario <quiet|watch|emergency|zone_spread|static_obstruction|baseline_drift|noisy_sensor|recovery|manual>");
    puts("rate <1..10> (11..100 requires ALLOW_STRESS_RATE_OVER_10HZ lab option)");
    puts("manual <delta> <std> <sad> | noise <value>");
    puts("fault loss <0..100> | fault jitter <min_ms> <max_ms> | fault clear");
    puts("save | config-reset | help");
}

static void print_status(uart_context_t *context)
{
    sim_scenario_snapshot_t scenario = {0};
    sim_metrics_snapshot_t metrics = {0};
    sim_fault_config_t faults = {0};
    sim_wifi_status_t wifi = {0};
    sim_scenario_snapshot(context->scenario, &scenario);
    sim_health_snapshot(context->health, now_ms(), &metrics);
    sim_transport_get_faults(context->transport, &faults);
    sim_transport_get_wifi_status(context->transport, &wifi);
    printf("node=%u zone=%u mode=%s state=%s profile=%s link=%u running=%u latch=%u\n",
           (unsigned)context->config->node_id,
           (unsigned)context->config->zone_id,
           sim_mode_name(scenario.mode), sim_state_name(scenario.state),
           sim_profile_name(scenario.profile), (unsigned)scenario.link,
           (unsigned)scenario.running, (unsigned)scenario.emergency_latched);
    printf("wifi ssid=\"%s\" pass_len=%u pi=%s connected=%u connecting=%u last_disconnect=%u(%s)\n",
           context->config->wifi_ssid,
           (unsigned)strlen(context->config->wifi_password),
           context->config->pi_ipv4, (unsigned)wifi.connected,
           (unsigned)wifi.connecting, (unsigned)wifi.last_disconnect_reason,
           sim_transport_wifi_reason_name(wifi.last_disconnect_reason));
    printf("rate=%uHz scheduled=%llu generated=%llu sent=%llu sock_err=%llu queue=%u/%u\n",
           (unsigned)scenario.desired_rate_hz,
           (unsigned long long)metrics.scheduled_ticks,
           (unsigned long long)metrics.generated,
           (unsigned long long)metrics.sent,
           (unsigned long long)metrics.socket_errors,
           (unsigned)metrics.queue_depth, (unsigned)metrics.queue_high_water);
    printf("drop=%llu stale=%llu miss=%llu suppress(grant=%llu pause=%llu) rates(gen=%u.%02u send=%u.%02u)Hz\n",
           (unsigned long long)metrics.queue_drops,
           (unsigned long long)metrics.stale_drops,
           (unsigned long long)metrics.deadline_misses,
           (unsigned long long)metrics.suppressed_no_grant,
           (unsigned long long)metrics.suppressed_paused,
           (unsigned)(metrics.generated_rate_x100 / 100U),
           (unsigned)(metrics.generated_rate_x100 % 100U),
           (unsigned)(metrics.sent_rate_x100 / 100U),
           (unsigned)(metrics.sent_rate_x100 % 100U));
    printf("timing_us late=%lu/%lu age=%lu/%lu send=%lu/%lu ack=%llu/%llu health=%llu/%llu defer=%llu ps_err=%llu\n",
           (unsigned long)metrics.generation_lateness_us,
           (unsigned long)metrics.generation_lateness_max_us,
           (unsigned long)metrics.queue_age_us,
           (unsigned long)metrics.queue_age_max_us,
           (unsigned long)metrics.send_call_duration_us,
           (unsigned long)metrics.send_call_duration_max_us,
           (unsigned long long)metrics.ack_enqueued,
           (unsigned long long)metrics.ack_dropped_or_coalesced,
           (unsigned long long)metrics.health_compact_sent,
           (unsigned long long)metrics.health_extended_sent,
           (unsigned long long)metrics.telemetry_deferred_for_feature,
           (unsigned long long)metrics.wifi_ps_errors);
    printf("feature v1 gen/send=%llu/%llu v2 gen/sendto_ok/err/bytes=%llu/%llu/%llu/%llu body_bad=%llu/%llu grant used(pkt/bytes)=%llu/%llu alert gen/send/retry=%llu/%llu/%llu\n",
           (unsigned long long)metrics.feature_v1_generated,
           (unsigned long long)metrics.feature_v1_sent,
           (unsigned long long)metrics.feature_v2_generated,
           (unsigned long long)metrics.feature_v2_sendto_ok,
           (unsigned long long)metrics.feature_v2_send_errors,
           (unsigned long long)metrics.feature_v2_bytes_sendto_ok,
           (unsigned long long)metrics.feature_body_undersize,
           (unsigned long long)metrics.feature_body_oversize,
           (unsigned long long)metrics.grant_packets_used,
           (unsigned long long)metrics.grant_bytes_used,
           (unsigned long long)metrics.alert_generated,
           (unsigned long long)metrics.alert_sent,
           (unsigned long long)metrics.alert_retry);
    printf("bootstrap epoch=%lu remaining/used=%u/%u deadline_ms=%lu sent/denied/expired=%llu/%llu/%llu\n",
           (unsigned long)scenario.emergency_epoch,
           (unsigned)scenario.bootstrap_remaining,
           (unsigned)scenario.bootstrap_used,
           (unsigned long)scenario.bootstrap_deadline_ms,
           (unsigned long long)metrics.bootstrap_sent,
           (unsigned long long)metrics.bootstrap_denied,
           (unsigned long long)metrics.bootstrap_expired);
    printf("authorization base/watch/bootstrap/grant/fallback=%llu/%llu/%llu/%llu/%llu suppress_rate_quota=%llu\n",
           (unsigned long long)metrics.base_entitlement_sent,
           (unsigned long long)metrics.watch_evidence_sent,
           (unsigned long long)metrics.bootstrap_sent,
           (unsigned long long)metrics.grant_authorized_sent,
           (unsigned long long)metrics.fallback_sent,
           (unsigned long long)metrics.suppressed_rate_or_quota);
    printf("latest delta=%.4f std=%.4f sad=%.4f ts=%lu faults loss=%u jitter=%u..%u\n",
           metrics.latest.delta_amp, metrics.latest.std_dev,
           metrics.latest.sad_value, (unsigned long)metrics.latest.timestamp,
           (unsigned)faults.loss_percent, (unsigned)faults.jitter_min_ms,
           (unsigned)faults.jitter_max_ms);
}

static esp_err_t handle_fault(uart_context_t *context, char *subcommand,
                              char *first, char *second)
{
    sim_fault_config_t faults;
    sim_transport_get_faults(context->transport, &faults);
    uint32_t a;
    uint32_t b;
    if (subcommand == NULL) return ESP_ERR_INVALID_ARG;
    if (strcmp(subcommand, "clear") == 0) {
        const uint32_t seed = faults.seed;
        memset(&faults, 0, sizeof(faults));
        faults.seed = seed;
    } else if (strcmp(subcommand, "loss") == 0 &&
               parse_u32_value(first, 100U, &a)) {
        faults.loss_percent = (uint8_t)a;
    } else if (strcmp(subcommand, "jitter") == 0 &&
               parse_u32_value(first, 10000U, &a) &&
               parse_u32_value(second, 10000U, &b) && a <= b) {
        faults.jitter_min_ms = (uint16_t)a;
        faults.jitter_max_ms = (uint16_t)b;
    } else {
        return ESP_ERR_INVALID_ARG;
    }
    return sim_transport_set_faults(context->transport, &faults);
}

static esp_err_t handle_line(uart_context_t *context, char *line)
{
    char *save;
    char *command = strtok_r(line, " \t\r\n", &save);
    if (command == NULL) return ESP_OK;
    if (strcmp(command, "help") == 0) {
        print_help();
        return ESP_OK;
    }
    if (strcmp(command, "status") == 0) {
        print_status(context);
        return ESP_OK;
    }
    if (strcmp(command, "start") == 0) {
        sim_scenario_set_running(context->scenario, true);
        return ESP_OK;
    }
    if (strcmp(command, "pause") == 0) {
        sim_scenario_set_running(context->scenario, false);
        return ESP_OK;
    }
    if (strcmp(command, "reset") == 0) {
        const uint32_t current_ms = now_ms();
        const esp_err_t err = sim_generator_control_enqueue_reset(
            context->generator_control, current_ms);
        if (err != ESP_OK) return err;
        sim_scenario_reset(context->scenario, current_ms);
        return ESP_OK;
    }
    if (strcmp(command, "save") == 0) {
        return sim_config_save_runtime(context->config);
    }
    if (strcmp(command, "config-reset") == 0) {
        const esp_err_t err = sim_config_erase_runtime();
        if (err != ESP_OK) return err;
        puts("NVS runtime overlay erased; restarting with SDKCONFIG defaults.");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
        return ESP_OK;
    }

    char *arg1 = strtok_r(NULL, " \t\r\n", &save);
    if (strcmp(command, "mode") == 0) {
        sim_control_mode_t mode;
        if (!sim_mode_parse(arg1, &mode)) return ESP_ERR_INVALID_ARG;
        const esp_err_t err =
            sim_scenario_set_mode(context->scenario, mode, now_ms());
        if (err == ESP_OK) context->config->mode = mode;
        return err;
    }
    if (strcmp(command, "state") == 0) {
        sim_operational_state_t state;
        return sim_state_parse(arg1, &state)
                   ? sim_scenario_set_state(context->scenario, state, now_ms(), true)
                   : ESP_ERR_INVALID_ARG;
    }
    if (strcmp(command, "scenario") == 0) {
        sim_profile_t profile;
        if (!sim_profile_parse(arg1, &profile)) return ESP_ERR_INVALID_ARG;
        const esp_err_t err =
            sim_scenario_set_profile(context->scenario, profile, now_ms());
        if (err == ESP_OK) context->config->default_profile = profile;
        return err;
    }
    if (strcmp(command, "rate") == 0) {
        uint32_t rate;
        const uint32_t maximum = context->config->allow_stress_rate_over_10hz ? 100U : 10U;
        return parse_u32_value(arg1, maximum, &rate) && rate > 0U
                   ? sim_scenario_set_rate(context->scenario, (uint16_t)rate)
                   : ESP_ERR_INVALID_ARG;
    }
    if (strcmp(command, "noise") == 0) {
        float noise;
        if (!parse_float_value(arg1, &noise) || noise < 0.0f)
            return ESP_ERR_INVALID_ARG;
        return sim_generator_control_enqueue_noise(
            context->generator_control, noise);
    }
    if (strcmp(command, "manual") == 0) {
        char *arg2 = strtok_r(NULL, " \t\r\n", &save);
        char *arg3 = strtok_r(NULL, " \t\r\n", &save);
        float delta;
        float std_dev;
        float sad;
        if (!parse_float_value(arg1, &delta) ||
            !parse_float_value(arg2, &std_dev) ||
            !parse_float_value(arg3, &sad))
            return ESP_ERR_INVALID_ARG;
        esp_err_t err = sim_generator_control_enqueue_manual(
            context->generator_control, delta, std_dev, sad, now_ms());
        if (err == ESP_OK)
            err = sim_scenario_set_profile(context->scenario, SIM_PROFILE_MANUAL,
                                           now_ms());
        return err;
    }
    if (strcmp(command, "fault") == 0) {
        char *arg2 = strtok_r(NULL, " \t\r\n", &save);
        char *arg3 = strtok_r(NULL, " \t\r\n", &save);
        return handle_fault(context, arg1, arg2, arg3);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static void uart_task(void *argument)
{
    uart_context_t *context = argument;
    char line[160];
    size_t line_length = 0U;
    bool line_overflow = false;
    bool previous_was_cr = false;
    enum {
        TERMINAL_TEXT,
        TERMINAL_ESCAPE,
        TERMINAL_CSI,
    } terminal_state = TERMINAL_TEXT;
    /* Để các log khởi động/Returned from app_main() kết thúc trước prompt. */
    vTaskDelay(pdMS_TO_TICKS(100));
    print_help();
    fputs("wievac> ", stdout);
    fflush(stdout);

    for (;;) {
        /*
         * Chỉ yêu cầu một byte. USB Serial/JTAG VFS có thể giữ một read lớn
         * đến cuối dòng, làm bàn phím trông như không hoạt động; read(1) cho
         * phép echo từng phím trong khi bộ tích lũy bên dưới vẫn đợi CR/LF.
         */
        uint8_t input[1];
        const ssize_t received = read(STDIN_FILENO, input, sizeof(input));
        if (received < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                ESP_LOGW(TAG, "Console read failed: errno=%d", errno);
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (received == 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        for (ssize_t i = 0; i < received; ++i) {
            const uint8_t character = input[i];
            if (terminal_state == TERMINAL_ESCAPE) {
                terminal_state =
                    character == '[' ? TERMINAL_CSI : TERMINAL_TEXT;
                continue;
            }
            if (terminal_state == TERMINAL_CSI) {
                if (character >= 0x40U && character <= 0x7eU) {
                    terminal_state = TERMINAL_TEXT;
                }
                continue;
            }
            if (character == 0x1bU) {
                terminal_state = TERMINAL_ESCAPE;
                continue;
            }
            if (character == '\n' && previous_was_cr) {
                previous_was_cr = false;
                continue;
            }
            if (character == '\r' || character == '\n') {
                previous_was_cr = character == '\r';
                fputs("\r\n", stdout);
                fflush(stdout);
                if (line_overflow) {
                    ESP_LOGW(TAG, "Command rejected: line exceeds %u bytes",
                             (unsigned)(sizeof(line) - 1U));
                } else {
                    line[line_length] = '\0';
                    const esp_err_t err = handle_line(context, line);
                    if (err != ESP_OK) {
                        ESP_LOGW(TAG, "Command rejected: %s input=\"%s\"",
                                 esp_err_to_name(err), line);
                    }
                }
                line_length = 0U;
                line_overflow = false;
                fputs("wievac> ", stdout);
                fflush(stdout);
                continue;
            }

            previous_was_cr = false;
            if (character == '\b' || character == 0x7fU) {
                if (!line_overflow && line_length > 0U) {
                    --line_length;
                    fputs("\b \b", stdout);
                    fflush(stdout);
                }
                continue;
            }
            if (character == 0x15U) {
                while (!line_overflow && line_length > 0U) {
                    --line_length;
                    fputs("\b \b", stdout);
                }
                line_overflow = false;
                fflush(stdout);
                continue;
            }
            if (character == 0x03U) {
                line_length = 0U;
                line_overflow = false;
                fputs("^C\r\nwievac> ", stdout);
                fflush(stdout);
                continue;
            }
            if (character < 0x20U || character > 0x7eU || line_overflow) {
                continue;
            }
            if (line_length < sizeof(line) - 1U) {
                line[line_length++] = (char)character;
                fputc(character, stdout);
                fflush(stdout);
            } else {
                line_overflow = true;
            }
        }
    }
}

esp_err_t sim_uart_start(sim_config_t *config, sim_scenario_t *scenario,
                         sim_generator_control_t *generator_control,
                         sim_transport_t *transport, sim_health_t *health)
{
    if (config == NULL || scenario == NULL || generator_control == NULL ||
        transport == NULL || health == NULL)
        return ESP_ERR_INVALID_ARG;
    uart_context_t *context = calloc(1, sizeof(*context));
    if (context == NULL) return ESP_ERR_NO_MEM;
    context->config = config;
    context->scenario = scenario;
    context->generator_control = generator_control;
    context->transport = transport;
    context->health = health;
    return xTaskCreate(uart_task, "sim_uart", SIM_TASK_STACK_UART, context,
                       SIM_TASK_PRIO_UART, NULL) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}
