/*
 * Mục đích: Wi-Fi STA, reconnect backoff và một owner duy nhất cho TX UDP.
 * Trách nhiệm: P0 ACK/ALERT (ERROR reserved), P1 feature,
 * P2 health/discovery, TTL và fault app.
 * Không được sinh feature, parse command hoặc cấp phát heap theo datagram.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "sim_config.h"
#include "sim_feature.h"
#include "sim_health.h"
#include "sim_packet.h"
#include "sim_protocol.h"
#include "sim_scenario.h"

/** @brief Opaque transport context; TX task là owner duy nhất của hai socket gửi. */
typedef struct sim_transport sim_transport_t;

typedef struct {
    bool connected;
    bool connecting;
    uint8_t last_disconnect_reason;
} sim_wifi_status_t;

/** @brief Khởi tạo queue/socket state/Wi-Fi; có thể block trong init, không gửi packet. */
esp_err_t sim_transport_init(sim_transport_t **transport, const sim_config_t *config,
                             const uint8_t device_uid[6], uint32_t boot_id,
                             sim_scenario_t *scenario, sim_health_t *health);

/** @brief Start Wi-Fi manager và TX task; chỉ gọi một lần từ app_main. */
esp_err_t sim_transport_start(sim_transport_t *transport);

/**
 * @brief Enqueue P1 feature non-blocking.
 *
 * Producer là scheduler; consumer là TX task. Khi đầy, bỏ item cũ rồi enqueue
 * item mới để latest-wins và tăng queue_drop.
 */
esp_err_t sim_transport_enqueue_feature(sim_transport_t *transport,
                                        const wievac_feature_frame_t *frame);

/**
 * @brief Enqueue telemetry non-blocking vào P0 hoặc P2 theo message type.
 *
 * ACK/ALERT vào P0; HELLO/HEALTH/discovery vào P2. Khi đầy, item cũ nhất trong
 * đúng lớp bị bỏ, nên P2 không thể chiếm chỗ hoặc làm rơi P0.
 */
esp_err_t sim_transport_enqueue_telemetry(sim_transport_t *transport,
                                          sim_telemetry_type_t type,
                                          const uint8_t *payload,
                                          uint16_t payload_len);

/** Queue a bounded hash-slotted alert when a full feature is locked by grant. */
void sim_transport_request_alert(sim_transport_t *transport, uint8_t alert_level,
                                 uint16_t pending_body_length,
                                 uint16_t desired_rate_x100,
                                 uint32_t reason_bits, bool emergency_latched);
/** GRANT_V2 immediately cancels outstanding alert retries. */
void sim_transport_notify_grant(sim_transport_t *transport);

/** @brief Thay fault injection runtime dưới mutex; không block dài. */
esp_err_t sim_transport_set_faults(sim_transport_t *transport,
                                   const sim_fault_config_t *faults);

/** @brief Copy fault config hiện tại; không block dài. */
void sim_transport_get_faults(sim_transport_t *transport,
                              sim_fault_config_t *faults);

/** @brief Trả true khi STA có IP; atomic read, không block. */
bool sim_transport_is_connected(sim_transport_t *transport);

/** @brief Copy trạng thái STA và mã disconnect gần nhất dưới critical section. */
void sim_transport_get_wifi_status(sim_transport_t *transport,
                                   sim_wifi_status_t *status);

/** @brief Tên ngắn cho các mã disconnect thường gặp của ESP-IDF. */
const char *sim_transport_wifi_reason_name(uint8_t reason);

/** @brief Cho HEALTH biết policy hiện tại đang dùng WIFI_PS_NONE. */
bool sim_transport_low_latency_active(sim_transport_t *transport);

/** @brief True khi có fault application đang hoạt động; không block dài. */
bool sim_transport_faults_active(sim_transport_t *transport);
