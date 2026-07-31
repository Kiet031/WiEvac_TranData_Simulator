/*
 * Mục đích: transport UDP feature-first, bounded và một TX owner duy nhất.
 * Trách nhiệm: reconnect, power-save policy, deadline arbitration, TTL và fault app.
 * Không được replay backlog, block generator hoặc coi fault app là collision RF.
 */
#include "sim_transport.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "sim_runtime.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_DISCONNECTED_BIT BIT1
#define PENDING_FEATURES 4U
#define CONNECT_ATTEMPT_TIMEOUT_MS 15000U
#define REPEATED_LOG_INTERVAL_MS 5000U

static const char *TAG = "sim_transport";

typedef wievac_feature_frame_t feature_item_t;

typedef struct {
    uint8_t data[SIM_PROTOCOL_MAX_DATAGRAM];
    uint16_t length;
    sim_telemetry_type_t type;
} telemetry_item_t;

typedef struct {
    feature_item_t item;
    uint64_t due_us;
    bool used;
} pending_feature_t;

typedef enum {
    LOW_HELLO = 0,
    LOW_HEALTH_EXTENDED,
    LOW_DISCOVERY,
    LOW_HEALTH_COMPACT,
    LOW_QUEUE_COUNT
} low_queue_index_t;

struct sim_transport {
    sim_config_t config;
    sim_scenario_t *scenario;
    sim_health_t *health;
    QueueHandle_t feature_queue;
    QueueHandle_t p0_queue;
    QueueHandle_t low_queue[LOW_QUEUE_COUNT];
    EventGroupHandle_t wifi_events;
    SemaphoreHandle_t fault_lock;
    SemaphoreHandle_t p0_lock;
    sim_fault_config_t faults;
    portMUX_TYPE state_lock;
    bool connected;
    bool connecting;
    uint8_t last_disconnect_reason;
    bool wifi_config_valid;
    bool low_latency_active;
    wifi_ps_type_t current_ps;
    uint32_t telemetry_sequence;
    uint32_t reconnect_prng;
    uint32_t fault_prng;
    uint8_t burst_remaining;
    uint8_t low_round_robin;
    uint32_t last_send_error_log_ms;
    uint32_t last_ps_error_log_ms;
    uint8_t device_uid[6];
    uint32_t boot_id;
    uint32_t feature_sequence;
    struct {
        bool pending;
        bool queued;
        uint8_t level;
        uint16_t body_length;
        uint16_t desired_rate_x100;
        uint32_t reason_bits;
        uint32_t sequence;
        uint32_t epoch;
        uint32_t next_due_ms;
        uint32_t last_created_ms;
        uint8_t retries_done;
        bool emergency_latched;
    } alert;
    struct sockaddr_in feature_addr;
    struct sockaddr_in telemetry_addr;
};

static void count_grant_denial(sim_transport_t *transport,
                               sim_grant_permission_t permission)
{
    switch (permission) {
    case SIM_GRANT_DENY_EXPIRED:
        sim_health_increment(transport->health, SIM_METRIC_GRANT_EXPIRED); break;
    case SIM_GRANT_DENY_PACKETS:
        sim_health_increment(transport->health, SIM_METRIC_GRANT_PACKET_EXHAUSTED); break;
    case SIM_GRANT_DENY_BYTES:
        sim_health_increment(transport->health, SIM_METRIC_GRANT_BYTE_EXHAUSTED); break;
    case SIM_GRANT_DENY_RATE:
        sim_health_increment(transport->health, SIM_METRIC_GRANT_RATE_SUPPRESSED); break;
    default: break;
    }
}

static uint64_t now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

static uint32_t now_ms(void)
{
    return (uint32_t)(now_us() / 1000ULL);
}

static void set_connection_state(sim_transport_t *transport, bool connected,
                                 bool connecting)
{
    portENTER_CRITICAL(&transport->state_lock);
    transport->connected = connected;
    transport->connecting = connecting;
    portEXIT_CRITICAL(&transport->state_lock);
}

static void get_connection_state(sim_transport_t *transport, bool *connected,
                                 bool *connecting)
{
    portENTER_CRITICAL(&transport->state_lock);
    *connected = transport->connected;
    *connecting = transport->connecting;
    portEXIT_CRITICAL(&transport->state_lock);
}

static uint32_t next_telemetry_sequence(sim_transport_t *transport)
{
    portENTER_CRITICAL(&transport->state_lock);
    const uint32_t sequence = transport->telemetry_sequence++;
    portEXIT_CRITICAL(&transport->state_lock);
    return sequence;
}

static uint32_t fault_prng_next(sim_transport_t *transport)
{
    uint32_t x = transport->fault_prng;
    if (x == 0U) x = 0xA341316CU;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    transport->fault_prng = x;
    return x;
}

static uint32_t random_range(sim_transport_t *transport, uint32_t minimum,
                             uint32_t maximum)
{
    if (maximum <= minimum) return minimum;
    return minimum + (fault_prng_next(transport) % (maximum - minimum + 1U));
}

static void wifi_event_handler(void *argument, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    sim_transport_t *transport = argument;
    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        set_connection_state(transport, true, false);
        portENTER_CRITICAL(&transport->state_lock);
        transport->last_disconnect_reason = 0U;
        portEXIT_CRITICAL(&transport->state_lock);
        xEventGroupClearBits(transport->wifi_events, WIFI_DISCONNECTED_BIT);
        xEventGroupSetBits(transport->wifi_events, WIFI_CONNECTED_BIT);
        sim_scenario_set_link(transport->scenario, SIM_LINK_HEALTHY);
    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *disconnected = event_data;
        const uint8_t reason = disconnected != NULL ? disconnected->reason : 0U;
        set_connection_state(transport, false, false);
        portENTER_CRITICAL(&transport->state_lock);
        transport->last_disconnect_reason = reason;
        portEXIT_CRITICAL(&transport->state_lock);
        xEventGroupClearBits(transport->wifi_events, WIFI_CONNECTED_BIT);
        xEventGroupSetBits(transport->wifi_events, WIFI_DISCONNECTED_BIT);
        sim_scenario_set_link(transport->scenario, SIM_LINK_DISCONNECTED);
        sim_health_increment(transport->health, SIM_METRIC_RECONNECT);
        ESP_LOGW(TAG, "Wi-Fi disconnected reason=%u (%s)", (unsigned)reason,
                 sim_transport_wifi_reason_name(reason));
    }
}

const char *sim_transport_wifi_reason_name(uint8_t reason)
{
    switch (reason) {
    case 0: return "none";
    case WIFI_REASON_AUTH_EXPIRE: return "auth_expire";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return "4way_handshake_timeout";
    case WIFI_REASON_BEACON_TIMEOUT: return "beacon_timeout";
    case WIFI_REASON_NO_AP_FOUND: return "no_ap_found";
    case WIFI_REASON_AUTH_FAIL: return "auth_fail";
    case WIFI_REASON_ASSOC_FAIL: return "assoc_fail";
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "handshake_timeout";
    case WIFI_REASON_CONNECTION_FAIL: return "connection_fail";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        return "no_compatible_security";
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return "authmode_threshold";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return "rssi_threshold";
    default: return "other";
    }
}

static wifi_ps_type_t desired_power_save(sim_transport_t *transport,
                                         uint32_t current_ms)
{
    if (transport->config.low_latency_always_on) return WIFI_PS_NONE;
    sim_scenario_snapshot_t state = {0};
    sim_scenario_snapshot(transport->scenario, &state);
    if ((state.state == SIM_STATE_WATCH &&
         transport->config.disable_ps_in_watch) ||
        (state.state == SIM_STATE_EMERGENCY &&
         transport->config.disable_ps_in_emergency)) {
        return WIFI_PS_NONE;
    }
    if (state.state == SIM_STATE_RECOVERY &&
        (current_ms - state.state_since_ms) <
            transport->config.recovery_ps_grace_ms) {
        return WIFI_PS_NONE;
    }
    return WIFI_PS_MIN_MODEM;
}

static void update_power_save(sim_transport_t *transport, uint32_t current_ms)
{
    const wifi_ps_type_t desired = desired_power_save(transport, current_ms);
    if (desired == transport->current_ps) return;
    const esp_err_t err = esp_wifi_set_ps(desired);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&transport->state_lock);
        transport->current_ps = desired;
        transport->low_latency_active = desired == WIFI_PS_NONE;
        portEXIT_CRITICAL(&transport->state_lock);
    } else {
        sim_health_increment(transport->health, SIM_METRIC_WIFI_PS_ERROR);
        if ((current_ms - transport->last_ps_error_log_ms) >=
            REPEATED_LOG_INTERVAL_MS) {
            ESP_LOGW(TAG, "esp_wifi_set_ps failed: %s", esp_err_to_name(err));
            transport->last_ps_error_log_ms = current_ms;
        }
    }
}

static void wifi_manager_task(void *argument)
{
    sim_transport_t *transport = argument;
    uint32_t backoff_ms = 500U;
    uint32_t retry_at_ms = 0U;
    uint32_t attempt_deadline_ms = 0U;
    bool attempt_active = false;
    for (;;) {
        const uint32_t current_ms = now_ms();
        update_power_save(transport, current_ms);
        if (!transport->wifi_config_valid) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        bool connected;
        bool connecting;
        get_connection_state(transport, &connected, &connecting);
        if (connected) {
            backoff_ms = 500U;
            retry_at_ms = current_ms;
            attempt_active = false;
            vTaskDelay(pdMS_TO_TICKS(SIM_WIFI_POLICY_POLL_MS));
            continue;
        }

        if (attempt_active && !connecting) {
            transport->reconnect_prng =
                transport->reconnect_prng * 1664525U + 1013904223U;
            const uint32_t jitter = transport->reconnect_prng % 251U;
            retry_at_ms = current_ms + backoff_ms + jitter;
            backoff_ms = backoff_ms < 30000U ? backoff_ms * 2U : 30000U;
            attempt_active = false;
        } else if (connecting &&
                   (int32_t)(current_ms - attempt_deadline_ms) >= 0) {
            /*
             * Một attempt bị kẹt được hủy hữu hạn trước retry; manager riêng
             * nên thao tác này không chặn cadence generator.
             */
            (void)esp_wifi_disconnect();
            set_connection_state(transport, false, false);
            attempt_active = false;
            retry_at_ms = current_ms + backoff_ms;
        } else if (!connecting && !attempt_active &&
                   (int32_t)(current_ms - retry_at_ms) >= 0) {
            sim_scenario_set_link(transport->scenario, SIM_LINK_CONNECTING);
            set_connection_state(transport, false, true);
            const esp_err_t err = esp_wifi_connect();
            if (err == ESP_OK || err == ESP_ERR_WIFI_CONN) {
                attempt_active = true;
                attempt_deadline_ms = current_ms + CONNECT_ATTEMPT_TIMEOUT_MS;
            } else {
                set_connection_state(transport, false, false);
                retry_at_ms = current_ms + backoff_ms;
                if ((current_ms - transport->last_send_error_log_ms) >=
                    REPEATED_LOG_INTERVAL_MS) {
                    ESP_LOGW(TAG, "esp_wifi_connect failed: %s",
                             esp_err_to_name(err));
                    transport->last_send_error_log_ms = current_ms;
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(SIM_WIFI_POLICY_POLL_MS));
    }
}

static void close_udp_socket(sim_transport_t *transport, int socket_fd)
{
    if (socket_fd >= 0 && close(socket_fd) != 0) {
        sim_health_increment(transport->health, SIM_METRIC_SOCKET_ERROR);
    }
}

static int make_udp_socket(sim_transport_t *transport)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) return -1;
    const uint32_t timeout_ms = transport->config.feature_send_timeout_ms;
    const struct timeval timeout = {
        .tv_sec = (time_t)(timeout_ms / 1000U),
        .tv_usec = (suseconds_t)((timeout_ms % 1000U) * 1000U),
    };
    if (setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout,
                   sizeof(timeout)) != 0) {
        close_udp_socket(transport, sock);
        return -1;
    }
    return sock;
}

static bool schedule_feature(sim_transport_t *transport,
                             pending_feature_t pending[PENDING_FEATURES],
                             const feature_item_t *item, uint64_t current_us)
{
    sim_fault_config_t faults;
    sim_transport_get_faults(transport, &faults);
    const uint64_t pause_until_us = (uint64_t)faults.pause_until_ms * 1000ULL;
    const uint64_t base_due =
        current_us < pause_until_us ? pause_until_us : current_us;
    bool inject_drop = transport->burst_remaining > 0U;
    if (transport->burst_remaining > 0U) {
        transport->burst_remaining--;
    } else if ((fault_prng_next(transport) % 100U) < faults.loss_percent) {
        inject_drop = true;
        transport->burst_remaining =
            faults.burst_loss_length > 0U ? faults.burst_loss_length - 1U : 0U;
    }
    if (inject_drop) {
        sim_health_increment(transport->health, SIM_METRIC_INJECTED_DROP);
        return false;
    }

    unsigned slot = PENDING_FEATURES;
    for (unsigned i = 0; i < PENDING_FEATURES; ++i) {
        if (!pending[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == PENDING_FEATURES) {
        slot = 0U;
        for (unsigned i = 1; i < PENDING_FEATURES; ++i) {
            if (pending[i].item.generated_at_us <
                pending[slot].item.generated_at_us) {
                slot = i;
            }
        }
        sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
    }
    pending[slot].item = *item;
    pending[slot].due_us =
        base_due + ((uint64_t)random_range(
                        transport, faults.jitter_min_ms,
                        faults.jitter_max_ms) *
                    1000ULL);
    pending[slot].used = true;
    if ((fault_prng_next(transport) % 100U) < faults.reorder_percent) {
        pending[slot].due_us += 50000ULL;
        sim_health_increment(transport->health, SIM_METRIC_INJECTED_REORDER);
    }

    if ((fault_prng_next(transport) % 100U) < faults.duplicate_percent) {
        for (unsigned i = 0; i < PENDING_FEATURES; ++i) {
            if (!pending[i].used) {
                pending[i] = pending[slot];
                pending[i].due_us += 1000ULL;
                sim_health_increment(transport->health,
                                     SIM_METRIC_INJECTED_DUPLICATE);
                break;
            }
        }
    }
    return true;
}

static bool feature_due(const pending_feature_t pending[PENDING_FEATURES],
                        uint64_t current_us)
{
    for (unsigned i = 0; i < PENDING_FEATURES; ++i) {
        if (pending[i].used && current_us >= pending[i].due_us) return true;
    }
    return false;
}

static bool send_one_due_feature(sim_transport_t *transport, int socket_fd,
                                 pending_feature_t pending[PENDING_FEATURES],
                                 uint64_t current_us)
{
    unsigned selected = PENDING_FEATURES;
    for (unsigned i = 0; i < PENDING_FEATURES; ++i) {
        if (!pending[i].used) continue;
        if (sim_feature_frame_is_stale(&pending[i].item, current_us)) {
            pending[i].used = false;
            sim_health_increment(transport->health, SIM_METRIC_STALE_DROP);
            continue;
        }
        if (current_us >= pending[i].due_us &&
            (selected == PENDING_FEATURES ||
             pending[i].due_us < pending[selected].due_us)) {
            selected = i;
        }
    }
    if (selected == PENDING_FEATURES) return false;

    pending_feature_t *candidate = &pending[selected];
    const uint32_t current_ms = (uint32_t)(current_us / 1000ULL);
    if (candidate->item.length == 0U ||
        candidate->item.length > WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE ||
        (candidate->item.body_length != 0U &&
         (candidate->item.body_length < WIEVAC_FEATURE_BODY_MIN_SIZE ||
          candidate->item.body_length > WIEVAC_FEATURE_BODY_MAX_SIZE)) ||
        (candidate->item.body_length != 0U &&
         !sim_feature_v2_validate(candidate->item.data, candidate->item.length))) {
        sim_health_increment(transport->health, SIM_METRIC_FEATURE_LENGTH_REJECT);
        candidate->used = false;
        return true;
    }
    const bool is_v2 = candidate->item.body_length != 0U;
    const bool bootstrap =
        is_v2 &&
        (candidate->item.data[6] &
         WIEVAC_FEATURE_FLAG_EMERGENCY_BOOTSTRAP) != 0U;
    const bool grant_controlled =
        is_v2 &&
        (candidate->item.data[6] &
         WIEVAC_FEATURE_FLAG_GRANT_CONTROLLED) != 0U;
    const sim_feature_authorization_t encoded_authorization =
        (sim_feature_authorization_t)candidate->item.authorization;
    if (is_v2 &&
        (encoded_authorization <= SIM_FEATURE_AUTH_DENIED ||
         encoded_authorization > SIM_FEATURE_AUTH_BOOTSTRAP ||
         (bootstrap !=
          (encoded_authorization == SIM_FEATURE_AUTH_BOOTSTRAP)) ||
         (grant_controlled !=
          (encoded_authorization == SIM_FEATURE_AUTH_GRANT)))) {
        sim_health_increment(transport->health,
                             SIM_METRIC_FEATURE_LENGTH_REJECT);
        candidate->used = false;
        return true;
    }
    /*
     * The single TX owner reserves quota immediately before sendto(). A failed
     * stack submission refunds the reservation, so only sendto_ok consumes the
     * packet/byte/bootstrap budget.
     */
    sim_grant_permission_t permission = SIM_GRANT_DENY_NO_GRANT;
    sim_feature_authorization_t authorization = SIM_FEATURE_AUTH_DENIED;
    if (bootstrap) {
        permission =
            sim_scenario_consume_bootstrap(transport->scenario, current_ms);
        if (permission == SIM_GRANT_ALLOW)
            authorization = SIM_FEATURE_AUTH_BOOTSTRAP;
    } else {
        const sim_feature_authorization_t expected =
            is_v2
                ? encoded_authorization
                : sim_scenario_preview_authorization(
                      transport->scenario, current_ms,
                      candidate->item.length, &permission);
        if (expected != SIM_FEATURE_AUTH_DENIED) {
            authorization = sim_scenario_consume_authorization(
                transport->scenario, current_ms, candidate->item.length,
                expected, &permission);
        }
    }
    if (authorization == SIM_FEATURE_AUTH_DENIED) {
        sim_health_increment(transport->health, SIM_METRIC_SUPPRESSED_NO_GRANT);
        if (bootstrap) {
            sim_scenario_snapshot_t snapshot = {0};
            sim_scenario_snapshot(transport->scenario, &snapshot);
            sim_health_increment(
                transport->health,
                snapshot.bootstrap_deadline_ms != 0U &&
                        (int32_t)(current_ms -
                                  snapshot.bootstrap_deadline_ms) >= 0
                    ? SIM_METRIC_BOOTSTRAP_EXPIRED
                    : SIM_METRIC_BOOTSTRAP_DENIED);
        } else {
            count_grant_denial(transport, permission);
        }
        sim_health_increment(transport->health,
                             SIM_METRIC_SUPPRESSED_RATE_OR_QUOTA);
        candidate->used = false;
        return true;
    }

    sim_health_record_queue_age(
        transport->health, current_us - candidate->item.generated_at_us);
    const uint64_t send_start_us = now_us();
    const int sent =
        sendto(socket_fd, candidate->item.data, candidate->item.length, 0,
               (const struct sockaddr *)&transport->feature_addr,
               sizeof(transport->feature_addr));
    const uint64_t send_end_us = now_us();
    sim_health_record_send_duration(transport->health,
                                    send_end_us - send_start_us);
    if (sent == candidate->item.length) {
        sim_health_increment(transport->health, SIM_METRIC_SENT);
        if (candidate->item.body_length == 0U) {
            sim_health_increment(transport->health, SIM_METRIC_FEATURE_V1_SENT);
        } else {
            sim_health_increment(transport->health, SIM_METRIC_FEATURE_V2_SENDTO_OK);
            sim_health_add(transport->health, SIM_METRIC_FEATURE_V2_BYTES_SENDTO_OK,
                           candidate->item.length);
            if (bootstrap) {
                sim_health_increment(transport->health,
                                     SIM_METRIC_BOOTSTRAP_SENT);
            } else if (grant_controlled) {
                sim_health_add(transport->health,
                               SIM_METRIC_GRANT_PACKETS_USED, 1U);
                sim_health_add(transport->health,
                               SIM_METRIC_GRANT_BYTES_USED,
                               candidate->item.length);
            }
            if (authorization == SIM_FEATURE_AUTH_BASE)
                sim_health_increment(transport->health,
                                     SIM_METRIC_BASE_ENTITLEMENT_SENT);
            else if (authorization == SIM_FEATURE_AUTH_WATCH_EVIDENCE)
                sim_health_increment(transport->health,
                                     SIM_METRIC_WATCH_EVIDENCE_SENT);
            else if (authorization == SIM_FEATURE_AUTH_FALLBACK)
                sim_health_increment(transport->health,
                                     SIM_METRIC_FALLBACK_SENT);
            else if (authorization == SIM_FEATURE_AUTH_GRANT)
                sim_health_increment(transport->health,
                                     SIM_METRIC_GRANT_AUTHORIZED_SENT);
            /* sendto_ok is stack acceptance, not delivery at the Pi. */
        }
        sim_scenario_set_link(transport->scenario, SIM_LINK_HEALTHY);
    } else {
        if (bootstrap) {
            sim_scenario_refund_send_permission(
                transport->scenario, candidate->item.length, true);
        } else {
            sim_scenario_refund_authorization(
                transport->scenario, candidate->item.length, authorization);
        }
        sim_health_increment(transport->health, SIM_METRIC_SOCKET_ERROR);
        if (candidate->item.body_length != 0U)
            sim_health_increment(transport->health, SIM_METRIC_FEATURE_V2_SEND_ERROR);
        sim_scenario_set_link(transport->scenario, SIM_LINK_DEGRADED);
        const uint32_t log_ms = (uint32_t)(send_end_us / 1000ULL);
        if ((log_ms - transport->last_send_error_log_ms) >=
            REPEATED_LOG_INTERVAL_MS) {
            ESP_LOGW(TAG, "feature sendto failed: errno=%d sent=%d",
                     errno, sent);
            transport->last_send_error_log_ms = log_ms;
        }
    }
    /* Không retry cùng feature; tick sau chỉ xem feature mới nhất. */
    candidate->used = false;
    return true;
}

static bool send_telemetry(sim_transport_t *transport, int socket_fd,
                           const telemetry_item_t *item)
{
    const int sent = sendto(socket_fd, item->data, item->length, 0,
                            (const struct sockaddr *)&transport->telemetry_addr,
                            sizeof(transport->telemetry_addr));
    if (sent != item->length) {
        sim_health_increment(transport->health, SIM_METRIC_SOCKET_ERROR);
        sim_scenario_set_link(transport->scenario, SIM_LINK_DEGRADED);
        return false;
    }
    if (item->type == SIM_TELEM_HEALTH_COMPACT) {
        sim_health_increment(transport->health,
                             SIM_METRIC_HEALTH_COMPACT_SENT);
    } else if (item->type == SIM_TELEM_HEALTH_EXTENDED) {
        sim_health_increment(transport->health,
                             SIM_METRIC_HEALTH_EXTENDED_SENT);
    }
    if (item->type == SIM_TELEM_ALERT_SUMMARY) {
        sim_health_increment(transport->health, SIM_METRIC_ALERT_SENT);
        portENTER_CRITICAL(&transport->state_lock);
        transport->alert.queued = false;
        if (transport->alert.retries_done >= transport->config.alert_retry_max) {
            transport->alert.pending = false;
        } else {
            transport->alert.retries_done++;
            transport->alert.next_due_ms = now_ms() + transport->config.alert_min_interval_ms;
            sim_health_increment(transport->health, SIM_METRIC_ALERT_RETRY);
        }
        portEXIT_CRITICAL(&transport->state_lock);
    }
    return true;
}

static bool drain_latest_feature(sim_transport_t *transport,
                                 feature_item_t *latest)
{
    feature_item_t item;
    bool found = false;
    while (xQueueReceive(transport->feature_queue, &item, 0) == pdTRUE) {
        if (found) {
            sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
        }
        *latest = item;
        found = true;
    }
    sim_health_set_queue(
        transport->health,
        (uint16_t)uxQueueMessagesWaiting(transport->feature_queue));
    return found;
}

static void clear_fault_pending(sim_transport_t *transport,
                                pending_feature_t pending[PENDING_FEATURES])
{
    for (unsigned i = 0; i < PENDING_FEATURES; ++i) {
        if (pending[i].used) {
            pending[i].used = false;
            sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
        }
    }
}

static low_queue_index_t low_index_for_type(sim_telemetry_type_t type)
{
    switch (type) {
    case SIM_TELEM_HELLO: return LOW_HELLO;
    case SIM_TELEM_HEALTH_EXTENDED: return LOW_HEALTH_EXTENDED;
    case SIM_TELEM_DISCOVERY_RESPONSE: return LOW_DISCOVERY;
    case SIM_TELEM_HEALTH_COMPACT:
    default: return LOW_HEALTH_COMPACT;
    }
}

static bool low_pending(sim_transport_t *transport)
{
    for (unsigned i = 0; i < LOW_QUEUE_COUNT; ++i) {
        if (uxQueueMessagesWaiting(transport->low_queue[i]) > 0U) return true;
    }
    return false;
}

static bool pop_low_round_robin(sim_transport_t *transport,
                                telemetry_item_t *item)
{
    for (unsigned offset = 0; offset < LOW_QUEUE_COUNT; ++offset) {
        const unsigned index =
            (transport->low_round_robin + offset) % LOW_QUEUE_COUNT;
        if (xQueueReceive(transport->low_queue[index], item, 0) == pdTRUE) {
            transport->low_round_robin =
                (uint8_t)((index + 1U) % LOW_QUEUE_COUNT);
            return true;
        }
    }
    return false;
}

static bool pop_p0(sim_transport_t *transport, telemetry_item_t *item)
{
    if (xSemaphoreTake(transport->p0_lock, 0) != pdTRUE) return false;
    const bool received =
        xQueueReceive(transport->p0_queue, item, 0) == pdTRUE;
    xSemaphoreGive(transport->p0_lock);
    return received;
}

static bool feature_guard_active(sim_transport_t *transport, uint64_t current_us)
{
    const uint64_t deadline =
        sim_scenario_next_feature_deadline_us(transport->scenario);
    return deadline != 0U && deadline <=
           current_us +
               ((uint64_t)transport->config.low_priority_guard_ms * 1000ULL);
}

static uint32_t alert_hash(const sim_transport_t *transport, uint32_t epoch)
{
    uint8_t bytes[14];
    memcpy(bytes, transport->device_uid, 6u);
    sim_protocol_put_u32(&bytes[6], transport->boot_id);
    sim_protocol_put_u32(&bytes[10], epoch);
    return sim_protocol_crc32(bytes, sizeof(bytes));
}

static void pump_alert(sim_transport_t *transport, uint32_t current_ms)
{
    uint8_t level = 0u;
    uint16_t body_length = 0u;
    uint16_t desired_rate_x100 = 0u;
    uint32_t reason_bits = 0u;
    uint32_t sequence = 0u;
    bool emergency_latched = false;
    portENTER_CRITICAL(&transport->state_lock);
    if (transport->alert.pending && !transport->alert.queued &&
        (int32_t)(current_ms - transport->alert.next_due_ms) >= 0) {
        level = transport->alert.level;
        body_length = transport->alert.body_length;
        desired_rate_x100 = transport->alert.desired_rate_x100;
        reason_bits = transport->alert.reason_bits;
        sequence = transport->alert.sequence;
        emergency_latched = transport->alert.emergency_latched;
        transport->alert.queued = true;
    }
    portEXIT_CRITICAL(&transport->state_lock);
    if (level == 0u) return;
    uint8_t payload[SIM_ALERT_SUMMARY_PAYLOAD_SIZE];
    uint16_t length = 0u;
    uint16_t flags = 1u; /* feature_blocked_no_grant */
    if (emergency_latched) flags |= 1u << 1;
    if (!sim_transport_is_connected(transport)) flags |= 1u << 2;
    if (sim_health_build_alert_summary(transport->device_uid, transport->config.node_id,
                                       level, transport->config.zone_id, flags,
                                       transport->boot_id, sequence, current_ms,
                                       body_length, desired_rate_x100, reason_bits,
                                       payload, sizeof(payload), &length) != ESP_OK ||
        sim_transport_enqueue_telemetry(transport, SIM_TELEM_ALERT_SUMMARY,
                                        payload, length) != ESP_OK) {
        portENTER_CRITICAL(&transport->state_lock);
        transport->alert.queued = false;
        portEXIT_CRITICAL(&transport->state_lock);
    }
}

static void tx_task(void *argument)
{
    sim_transport_t *transport = argument;
    const TickType_t idle_poll_ticks =
        sim_delay_ticks_at_least_one(SIM_TX_IDLE_POLL_MS);
    int feature_socket = -1;
    int telemetry_socket = -1;
    pending_feature_t pending[PENDING_FEATURES] = {0};
    feature_item_t offline_latest = {0};
    bool offline_latest_used = false;
    bool was_connected = false;
    for (;;) {
        pump_alert(transport, now_ms());
        const bool connected = sim_transport_is_connected(transport);
        if (!connected) {
            feature_item_t newest;
            if (drain_latest_feature(transport, &newest)) {
                if (offline_latest_used) {
                    sim_health_increment(transport->health,
                                         SIM_METRIC_QUEUE_DROP);
                }
                offline_latest = newest;
                offline_latest_used = true;
            }
            if (was_connected) clear_fault_pending(transport, pending);
            was_connected = false;
            close_udp_socket(transport, feature_socket);
            close_udp_socket(transport, telemetry_socket);
            feature_socket = -1;
            telemetry_socket = -1;
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        was_connected = true;
        if (feature_socket < 0) feature_socket = make_udp_socket(transport);
        if (telemetry_socket < 0) telemetry_socket = make_udp_socket(transport);
        if (feature_socket < 0 || telemetry_socket < 0) {
            sim_health_increment(transport->health, SIM_METRIC_SOCKET_ERROR);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        feature_item_t newest;
        bool have_newest = drain_latest_feature(transport, &newest);
        if (offline_latest_used) {
            if (!have_newest ||
                offline_latest.generated_at_us > newest.generated_at_us) {
                newest = offline_latest;
                have_newest = true;
            } else {
                sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
            }
            offline_latest_used = false;
        }
        if (have_newest) {
            (void)schedule_feature(transport, pending, &newest, now_us());
        }

        uint64_t current_us = now_us();
        if (send_one_due_feature(transport, feature_socket, pending,
                                 current_us)) {
            vTaskDelay(1);
            continue;
        }

        /*
         * P0 được bounded burst. Trước mỗi ACK/ERROR đều ingest/check feature;
         * do đó ACK flood không thể giữ arbiter trong một drain loop vô hạn.
         */
        telemetry_item_t telemetry;
        for (uint8_t i = 0; i < transport->config.max_p0_burst; ++i) {
            if (drain_latest_feature(transport, &newest)) {
                (void)schedule_feature(transport, pending, &newest, now_us());
            }
            current_us = now_us();
            if (feature_due(pending, current_us)) break;
            if (!pop_p0(transport, &telemetry)) break;
            (void)send_telemetry(transport, telemetry_socket, &telemetry);
        }

        if (drain_latest_feature(transport, &newest)) {
            (void)schedule_feature(transport, pending, &newest, now_us());
        }
        current_us = now_us();
        if (send_one_due_feature(transport, feature_socket, pending,
                                 current_us)) {
            vTaskDelay(1);
            continue;
        }

        if (low_pending(transport)) {
            if (feature_guard_active(transport, current_us)) {
                sim_health_increment(transport->health,
                                     SIM_METRIC_TELEMETRY_DEFERRED);
            } else if (pop_low_round_robin(transport, &telemetry)) {
                (void)send_telemetry(transport, telemetry_socket, &telemetry);
                vTaskDelay(1);
                continue;
            }
        }
        vTaskDelay(idle_poll_ticks);
    }
}

esp_err_t sim_transport_init(sim_transport_t **transport_out,
                             const sim_config_t *config,
                             const uint8_t device_uid[6], uint32_t boot_id,
                             sim_scenario_t *scenario, sim_health_t *health)
{
    if (transport_out == NULL || config == NULL || device_uid == NULL || scenario == NULL ||
        health == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    sim_transport_t *transport = calloc(1, sizeof(*transport));
    if (transport == NULL) return ESP_ERR_NO_MEM;
    transport->config = *config;
    transport->scenario = scenario;
    transport->health = health;
    memcpy(transport->device_uid, device_uid, sizeof(transport->device_uid));
    transport->boot_id = boot_id;
    transport->faults = config->faults;
    transport->fault_prng = config->faults.seed;
    transport->reconnect_prng =
        config->scenario_seed ^ config->node_id ^ config->zone_id;
    transport->state_lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->telemetry_sequence = 1U;
    transport->current_ps = config->low_latency_always_on
                                ? WIFI_PS_NONE
                                : WIFI_PS_MIN_MODEM;
    transport->low_latency_active =
        transport->current_ps == WIFI_PS_NONE;
    transport->wifi_config_valid =
        config->wifi_ssid[0] != '\0' && config->wifi_password[0] != '\0';
    transport->feature_queue =
        xQueueCreate(config->feature_queue_len, sizeof(feature_item_t));
    transport->p0_queue =
        xQueueCreate(config->p0_queue_len, sizeof(telemetry_item_t));
    for (unsigned i = 0; i < LOW_QUEUE_COUNT; ++i) {
        transport->low_queue[i] =
            xQueueCreate(config->telemetry_queue_len, sizeof(telemetry_item_t));
    }
    transport->wifi_events = xEventGroupCreate();
    transport->fault_lock = xSemaphoreCreateMutex();
    transport->p0_lock = xSemaphoreCreateMutex();
    bool queues_valid =
        transport->feature_queue != NULL && transport->p0_queue != NULL;
    for (unsigned i = 0; i < LOW_QUEUE_COUNT; ++i) {
        queues_valid = queues_valid && transport->low_queue[i] != NULL;
    }
    if (!queues_valid || transport->wifi_events == NULL ||
        transport->fault_lock == NULL || transport->p0_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    memset(&transport->feature_addr, 0, sizeof(transport->feature_addr));
    transport->feature_addr.sin_family = AF_INET;
    transport->feature_addr.sin_port = htons(config->feature_port);
    transport->feature_addr.sin_addr.s_addr = inet_addr(config->pi_ipv4);
    transport->telemetry_addr = transport->feature_addr;
    transport->telemetry_addr.sin_port = htons(config->telemetry_port);
    if (transport->feature_addr.sin_addr.s_addr == INADDR_NONE) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    if (esp_netif_create_default_wifi_sta() == NULL) return ESP_ERR_NO_MEM;
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&wifi_init)) != ESP_OK) return err;
    if ((err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                          wifi_event_handler, transport)) != ESP_OK)
        return err;
    if ((err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                          wifi_event_handler, transport)) != ESP_OK)
        return err;
    wifi_config_t wifi_config = {0};
    const size_t ssid_length = strlen(config->wifi_ssid);
    const size_t password_length = strlen(config->wifi_password);
    if (ssid_length > sizeof(wifi_config.sta.ssid) ||
        password_length > sizeof(wifi_config.sta.password)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(wifi_config.sta.ssid, config->wifi_ssid, ssid_length);
    memcpy(wifi_config.sta.password, config->wifi_password, password_length);
    wifi_config.sta.pmf_cfg.capable = true;
    wifi_config.sta.pmf_cfg.required = false;
    if ((err = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK ||
        (err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK ||
        (err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config)) != ESP_OK ||
        (err = esp_wifi_set_ps(transport->current_ps)) != ESP_OK) {
        return err;
    }
    if (!transport->wifi_config_valid) {
        ESP_LOGE(TAG,
                 "Wi-Fi SSID/password is empty; network tasks stay safe and UART remains available");
    }
    *transport_out = transport;
    return ESP_OK;
}

esp_err_t sim_transport_start(sim_transport_t *transport)
{
    if (transport == NULL) return ESP_ERR_INVALID_ARG;
    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) return err;
    if (xTaskCreate(wifi_manager_task, "sim_wifi", SIM_TASK_STACK_WIFI,
                    transport, SIM_TASK_PRIO_WIFI, NULL) != pdPASS ||
        xTaskCreate(tx_task, "sim_tx", SIM_TASK_STACK_TX, transport,
                    SIM_TASK_PRIO_TX, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t sim_transport_enqueue_feature(sim_transport_t *transport,
                                        const wievac_feature_frame_t *frame)
{
    if (transport == NULL || frame == NULL || frame->length == 0U ||
        frame->length > WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE ||
        frame->expire_at_us <= frame->generated_at_us ||
        (frame->body_length == 0U && frame->length != sizeof(csi_feature_packet_t)) ||
        (frame->body_length != 0U && !sim_feature_v2_validate(frame->data, frame->length))) {
        if (transport != NULL)
            sim_health_increment(transport->health, SIM_METRIC_INVALID_FEATURE);
        return ESP_ERR_INVALID_ARG;
    }
    const feature_item_t item = *frame;
    if (transport->config.feature_queue_len == 1U) {
        const bool replaced =
            uxQueueMessagesWaiting(transport->feature_queue) > 0U;
        if (xQueueOverwrite(transport->feature_queue, &item) != pdPASS) {
            return ESP_ERR_NO_MEM;
        }
        if (replaced) {
            sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
        }
    } else if (xQueueSend(transport->feature_queue, &item, 0) != pdTRUE) {
        feature_item_t discarded;
        if (xQueueReceive(transport->feature_queue, &discarded, 0) != pdTRUE ||
            xQueueSend(transport->feature_queue, &item, 0) != pdTRUE) {
            sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
            return ESP_ERR_NO_MEM;
        }
        sim_health_increment(transport->health, SIM_METRIC_QUEUE_DROP);
    }
    sim_health_set_queue(
        transport->health,
        (uint16_t)uxQueueMessagesWaiting(transport->feature_queue));
    return ESP_OK;
}

esp_err_t sim_transport_enqueue_telemetry(sim_transport_t *transport,
                                          sim_telemetry_type_t type,
                                          const uint8_t *payload,
                                          uint16_t payload_len)
{
    if (transport == NULL) return ESP_ERR_INVALID_ARG;
    telemetry_item_t item = {.type = type};
    size_t length;
    const uint32_t sequence = next_telemetry_sequence(transport);
    esp_err_t err = sim_protocol_encode_telemetry(
        type, sequence, payload, payload_len, item.data, sizeof(item.data), &length);
    if (err != ESP_OK) return err;
    item.length = (uint16_t)length;

    if (type == SIM_TELEM_ACK || type == SIM_TELEM_ERROR_STATUS ||
        type == SIM_TELEM_ALERT_SUMMARY) {
        if (xSemaphoreTake(transport->p0_lock, 0) != pdTRUE) {
            sim_health_increment(transport->health, SIM_METRIC_ACK_DROPPED);
            return ESP_ERR_TIMEOUT;
        }
        bool coalesced = false;
        if (type == SIM_TELEM_ACK && payload != NULL && payload_len >= 8U) {
            const uint32_t controller_boot_id = sim_protocol_get_u32(&payload[0]);
            const uint32_t command_sequence = sim_protocol_get_u32(&payload[4]);
            const UBaseType_t waiting =
                uxQueueMessagesWaiting(transport->p0_queue);
            for (UBaseType_t i = 0; i < waiting; ++i) {
                telemetry_item_t queued;
                if (xQueueReceive(transport->p0_queue, &queued, 0) != pdTRUE) {
                    break;
                }
                const bool same_ack =
                    queued.type == SIM_TELEM_ACK &&
                    sim_protocol_get_u32(
                        &queued.data[SIM_TELEMETRY_HEADER_SIZE]) ==
                        controller_boot_id &&
                    sim_protocol_get_u32(
                        &queued.data[SIM_TELEMETRY_HEADER_SIZE + 4U]) ==
                        command_sequence;
                if (same_ack) {
                    coalesced = true;
                } else {
                    (void)xQueueSend(transport->p0_queue, &queued, 0);
                }
            }
        }
        if (xQueueSend(transport->p0_queue, &item, 0) != pdTRUE) {
            telemetry_item_t discarded;
            if (xQueueReceive(transport->p0_queue, &discarded, 0) != pdTRUE ||
                xQueueSend(transport->p0_queue, &item, 0) != pdTRUE) {
                sim_health_increment(transport->health, SIM_METRIC_ACK_DROPPED);
                xSemaphoreGive(transport->p0_lock);
                return ESP_ERR_NO_MEM;
            }
            sim_health_increment(transport->health, SIM_METRIC_ACK_DROPPED);
        }
        if (coalesced) {
            sim_health_increment(transport->health, SIM_METRIC_ACK_DROPPED);
        }
        sim_health_increment(transport->health, SIM_METRIC_ACK_ENQUEUED);
        xSemaphoreGive(transport->p0_lock);
        return ESP_OK;
    }

    QueueHandle_t queue = transport->low_queue[low_index_for_type(type)];
    if (transport->config.telemetry_queue_len == 1U) {
        return xQueueOverwrite(queue, &item) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
    }
    if (xQueueSend(queue, &item, 0) != pdTRUE) {
        telemetry_item_t discarded;
        if (xQueueReceive(queue, &discarded, 0) != pdTRUE ||
            xQueueSend(queue, &item, 0) != pdTRUE) {
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

void sim_transport_request_alert(sim_transport_t *transport, uint8_t alert_level,
                                 uint16_t pending_body_length,
                                 uint16_t desired_rate_x100,
                                 uint32_t reason_bits, bool emergency_latched)
{
    if (transport == NULL || !transport->config.alert_summary_enable ||
        alert_level < 1u || alert_level > 3u) return;
    const uint32_t current_ms = now_ms();
    portENTER_CRITICAL(&transport->state_lock);
    if (transport->alert.pending) {
        sim_health_increment(transport->health, SIM_METRIC_ALERT_COALESCED);
        portEXIT_CRITICAL(&transport->state_lock);
        return;
    }
    if (transport->alert.last_created_ms != 0u &&
        (current_ms - transport->alert.last_created_ms) <
            transport->config.alert_min_interval_ms) {
        sim_health_increment(transport->health, SIM_METRIC_ALERT_SUPPRESSED_RATE_LIMIT);
        portEXIT_CRITICAL(&transport->state_lock);
        return;
    }
    transport->alert.pending = true;
    transport->alert.queued = false;
    transport->alert.level = alert_level;
    transport->alert.body_length = pending_body_length;
    transport->alert.desired_rate_x100 = desired_rate_x100;
    transport->alert.reason_bits = reason_bits;
    transport->alert.sequence++;
    transport->alert.epoch++;
    transport->alert.retries_done = 0u;
    transport->alert.emergency_latched = emergency_latched;
    transport->alert.last_created_ms = current_ms;
    const uint32_t hash = alert_hash(transport, transport->alert.epoch);
    const uint32_t slot = hash % transport->config.alert_slot_count;
    const uint32_t jitter = transport->config.alert_jitter_max_ms == 0u ? 0u :
        ((hash >> 16) % (transport->config.alert_jitter_max_ms + 1u));
    transport->alert.next_due_ms = current_ms +
        (slot * transport->config.alert_slot_duration_ms) + jitter;
    sim_health_increment(transport->health, SIM_METRIC_ALERT_GENERATED);
    portEXIT_CRITICAL(&transport->state_lock);
}

void sim_transport_notify_grant(sim_transport_t *transport)
{
    if (transport == NULL) return;
    portENTER_CRITICAL(&transport->state_lock);
    transport->alert.pending = false;
    transport->alert.queued = false;
    portEXIT_CRITICAL(&transport->state_lock);
}

esp_err_t sim_transport_set_faults(sim_transport_t *transport,
                                   const sim_fault_config_t *faults)
{
    if (transport == NULL || faults == NULL || faults->loss_percent > 100U ||
        faults->duplicate_percent > 100U || faults->reorder_percent > 100U ||
        faults->jitter_min_ms > faults->jitter_max_ms ||
        xSemaphoreTake(transport->fault_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    const bool force_disconnect = faults->force_disconnect;
    transport->faults = *faults;
    transport->faults.force_disconnect = false;
    transport->faults.expire_controller_lease = false;
    transport->fault_prng = faults->seed;
    transport->burst_remaining = 0U;
    xSemaphoreGive(transport->fault_lock);
    if (force_disconnect) {
        const esp_err_t err = esp_wifi_disconnect();
        if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT) {
            return err;
        }
    }
    return ESP_OK;
}

void sim_transport_get_faults(sim_transport_t *transport,
                              sim_fault_config_t *faults)
{
    if (faults == NULL) return;
    memset(faults, 0, sizeof(*faults));
    if (transport != NULL &&
        xSemaphoreTake(transport->fault_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        *faults = transport->faults;
        xSemaphoreGive(transport->fault_lock);
    }
}

bool sim_transport_is_connected(sim_transport_t *transport)
{
    if (transport == NULL) return false;
    portENTER_CRITICAL(&transport->state_lock);
    const bool connected = transport->connected;
    portEXIT_CRITICAL(&transport->state_lock);
    return connected;
}

void sim_transport_get_wifi_status(sim_transport_t *transport,
                                   sim_wifi_status_t *status)
{
    if (transport == NULL || status == NULL) return;
    portENTER_CRITICAL(&transport->state_lock);
    status->connected = transport->connected;
    status->connecting = transport->connecting;
    status->last_disconnect_reason = transport->last_disconnect_reason;
    portEXIT_CRITICAL(&transport->state_lock);
}

bool sim_transport_low_latency_active(sim_transport_t *transport)
{
    if (transport == NULL) return false;
    portENTER_CRITICAL(&transport->state_lock);
    const bool active = transport->low_latency_active;
    portEXIT_CRITICAL(&transport->state_lock);
    return active;
}

bool sim_transport_faults_active(sim_transport_t *transport)
{
    if (transport == NULL) return false;
    sim_fault_config_t faults;
    sim_transport_get_faults(transport, &faults);
    return faults.loss_percent != 0U || faults.duplicate_percent != 0U ||
           faults.reorder_percent != 0U || faults.burst_loss_length != 0U ||
           faults.jitter_min_ms != 0U || faults.jitter_max_ms != 0U ||
           (int32_t)(now_ms() - faults.pause_until_ms) < 0;
}
