/*
 * Mục đích: counters và payload HEALTH/HELLO/ACK bounded.
 * Trách nhiệm: snapshot metrics thread-safe và encode fields tường minh.
 * Không được gửi socket trực tiếp hoặc log theo packet.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sim_packet.h"
#include "sim_protocol.h"
#include "sim_scenario.h"

/** @brief Metrics monotonic; nhiều task update qua critical section ngắn. */
typedef struct {
    uint64_t scheduled_ticks;
    uint64_t generated;
    uint64_t sent;
    uint64_t socket_errors;
    uint64_t queue_drops;
    uint64_t stale_drops;
    uint64_t deadline_misses;
    uint64_t suppressed_no_grant;
    uint64_t suppressed_paused;
    uint64_t ack_enqueued;
    uint64_t ack_dropped_or_coalesced;
    uint64_t health_compact_sent;
    uint64_t health_extended_sent;
    uint64_t telemetry_deferred_for_feature;
    uint64_t wifi_ps_errors;
    uint64_t invalid_features;
    uint64_t injected_drops;
    uint64_t injected_duplicates;
    uint64_t injected_reorders;
    uint64_t invalid_commands;
    uint64_t duplicate_commands;
    uint64_t rejected_commands;
    uint64_t feature_v1_generated;
    uint64_t feature_v1_sent;
    uint64_t feature_v2_generated;
    uint64_t feature_v2_sendto_ok;
    uint64_t feature_v2_send_errors;
    uint64_t feature_body_bytes_generated;
    uint64_t feature_v2_bytes_sendto_ok;
    uint64_t feature_body_undersize;
    uint64_t feature_body_oversize;
    uint64_t feature_length_reject;
    uint64_t feature_crc_reject;
    uint64_t grant_packets_used;
    uint64_t grant_bytes_used;
    uint64_t grant_expired;
    uint64_t grant_packet_exhausted;
    uint64_t grant_byte_exhausted;
    uint64_t grant_rate_suppressed;
    uint64_t alert_generated;
    uint64_t alert_sent;
    uint64_t alert_coalesced;
    uint64_t alert_retry;
    uint64_t alert_suppressed_rate_limit;
    uint64_t bootstrap_sent;
    uint64_t bootstrap_denied;
    uint64_t bootstrap_expired;
    uint64_t base_entitlement_sent;
    uint64_t watch_evidence_sent;
    uint64_t fallback_sent;
    uint64_t grant_authorized_sent;
    uint64_t suppressed_rate_or_quota;
    uint32_t reconnect_count;
    uint16_t queue_depth;
    uint16_t queue_high_water;
    uint32_t generated_window;
    uint32_t sent_window;
    uint32_t window_started_ms;
    uint16_t generated_rate_x100;
    uint16_t sent_rate_x100;
    int8_t rssi;
    uint32_t generation_lateness_us;
    uint32_t generation_lateness_max_us;
    uint32_t queue_age_us;
    uint32_t queue_age_max_us;
    uint32_t send_call_duration_us;
    uint32_t send_call_duration_max_us;
    csi_feature_packet_t latest;
} sim_metrics_snapshot_t;

/** @brief Opaque metrics context; tạo một lần, không cấp phát theo packet. */
typedef struct sim_health sim_health_t;

/** @brief Tạo metrics context cố định; gọi một lần lúc init. */
esp_err_t sim_health_init(sim_health_t **health, uint32_t now_ms);

/** @brief Increment một counter theo ID; không block. */
typedef enum {
    SIM_METRIC_SCHEDULED_TICK,
    SIM_METRIC_GENERATED,
    SIM_METRIC_SENT,
    SIM_METRIC_SOCKET_ERROR,
    SIM_METRIC_QUEUE_DROP,
    SIM_METRIC_STALE_DROP,
    SIM_METRIC_DEADLINE_MISS,
    SIM_METRIC_SUPPRESSED_NO_GRANT,
    SIM_METRIC_SUPPRESSED_PAUSED,
    SIM_METRIC_ACK_ENQUEUED,
    SIM_METRIC_ACK_DROPPED,
    SIM_METRIC_HEALTH_COMPACT_SENT,
    SIM_METRIC_HEALTH_EXTENDED_SENT,
    SIM_METRIC_TELEMETRY_DEFERRED,
    SIM_METRIC_WIFI_PS_ERROR,
    SIM_METRIC_INVALID_FEATURE,
    SIM_METRIC_INJECTED_DROP,
    SIM_METRIC_INJECTED_DUPLICATE,
    SIM_METRIC_INJECTED_REORDER,
    SIM_METRIC_INVALID_COMMAND,
    SIM_METRIC_DUPLICATE_COMMAND,
    SIM_METRIC_REJECTED_COMMAND,
    SIM_METRIC_RECONNECT
    ,SIM_METRIC_FEATURE_V1_GENERATED
    ,SIM_METRIC_FEATURE_V1_SENT
    ,SIM_METRIC_FEATURE_V2_GENERATED
    ,SIM_METRIC_FEATURE_V2_SENDTO_OK
    ,SIM_METRIC_FEATURE_V2_SEND_ERROR
    ,SIM_METRIC_FEATURE_V2_BYTES_SENDTO_OK
    ,SIM_METRIC_FEATURE_BODY_BYTES_GENERATED
    ,SIM_METRIC_FEATURE_BODY_UNDERSIZE
    ,SIM_METRIC_FEATURE_BODY_OVERSIZE
    ,SIM_METRIC_FEATURE_LENGTH_REJECT
    ,SIM_METRIC_FEATURE_CRC_REJECT
    ,SIM_METRIC_GRANT_PACKETS_USED
    ,SIM_METRIC_GRANT_BYTES_USED
    ,SIM_METRIC_GRANT_EXPIRED
    ,SIM_METRIC_GRANT_PACKET_EXHAUSTED
    ,SIM_METRIC_GRANT_BYTE_EXHAUSTED
    ,SIM_METRIC_GRANT_RATE_SUPPRESSED
    ,SIM_METRIC_ALERT_GENERATED
    ,SIM_METRIC_ALERT_SENT
    ,SIM_METRIC_ALERT_COALESCED
    ,SIM_METRIC_ALERT_RETRY
    ,SIM_METRIC_ALERT_SUPPRESSED_RATE_LIMIT
    ,SIM_METRIC_BOOTSTRAP_SENT
    ,SIM_METRIC_BOOTSTRAP_DENIED
    ,SIM_METRIC_BOOTSTRAP_EXPIRED
    ,SIM_METRIC_BASE_ENTITLEMENT_SENT
    ,SIM_METRIC_WATCH_EVIDENCE_SENT
    ,SIM_METRIC_FALLBACK_SENT
    ,SIM_METRIC_GRANT_AUTHORIZED_SENT
    ,SIM_METRIC_SUPPRESSED_RATE_OR_QUOTA
} sim_metric_id_t;
void sim_health_increment(sim_health_t *health, sim_metric_id_t metric);

/** @brief Cộng counter với delta bounded; dùng cho deadline miss nhiều tick. */
void sim_health_add(sim_health_t *health, sim_metric_id_t metric, uint32_t delta);

/** @brief Cập nhật latest feature/depth/RSSI; critical section ngắn, không block. */
void sim_health_set_latest(sim_health_t *health, const csi_feature_packet_t *packet);
void sim_health_set_queue(sim_health_t *health, uint16_t depth);
void sim_health_set_rssi(sim_health_t *health, int8_t rssi);

/** @brief Ghi current/max timing, không lưu lịch sử và không block. */
void sim_health_record_generation_lateness(sim_health_t *health, uint64_t value_us);
void sim_health_record_queue_age(sim_health_t *health, uint64_t value_us);
void sim_health_record_send_duration(sim_health_t *health, uint64_t value_us);

/** @brief Roll cửa sổ đo rate và copy snapshot nhất quán; không block dài. */
void sim_health_snapshot(sim_health_t *health, uint32_t now_ms,
                         sim_metrics_snapshot_t *snapshot);

/**
 * @brief Build payload HEALTH V1 dài cố định 128 byte.
 *
 * Caller cung cấp UID/state/heap; hàm chỉ encode little-endian, không block.
 */
esp_err_t sim_health_build_payload(const uint8_t device_uid[6], uint8_t node_id,
                                   uint16_t zone_id, uint8_t device_type,
                                   uint32_t boot_id, uint32_t uptime_ms,
                                   uint32_t free_heap, uint32_t min_free_heap,
                                   const char *firmware_version,
                                   const sim_scenario_snapshot_t *scenario,
                                   const sim_metrics_snapshot_t *metrics,
                                   uint8_t *output, size_t capacity,
                                   uint16_t *output_length);

#define SIM_HEALTH_COMPACT_PAYLOAD_SIZE 64U
#define SIM_HEALTH_COMPACT_DATAGRAM_SIZE \
    (SIM_TELEMETRY_HEADER_SIZE + SIM_HEALTH_COMPACT_PAYLOAD_SIZE)
#define SIM_HEALTH_FLAG_EMERGENCY_LATCHED (1U << 0)
#define SIM_HEALTH_FLAG_GRANT_ACTIVE (1U << 1)
#define SIM_HEALTH_FLAG_LOW_LATENCY_WIFI (1U << 2)
#define SIM_HEALTH_FLAG_FEATURE_TX_PAUSED (1U << 3)
#define SIM_HEALTH_FLAG_FAULT_ACTIVE (1U << 4)

/**
 * @brief Build HEALTH_COMPACT payload đúng 64 byte theo type 6.
 *
 * Không serialize struct/padding. Caller cung cấp snapshot và các flag transport;
 * hàm encode little-endian, không cấp phát và không block.
 */
esp_err_t sim_health_build_compact_payload(
    const uint8_t device_uid[6], uint8_t node_id, uint16_t zone_id,
    uint8_t device_type, uint32_t uptime_ms,
    const sim_scenario_snapshot_t *scenario,
    const sim_metrics_snapshot_t *metrics, bool low_latency_wifi_active,
    bool fault_active, uint8_t *output, size_t capacity,
    uint16_t *output_length);

/** @brief Build ACK payload 16 byte; không block. */
esp_err_t sim_health_build_ack(uint32_t controller_boot_id, uint32_t command_sequence,
                               uint16_t status, bool duplicate,
                               uint8_t *output, size_t capacity,
                               uint16_t *output_length);

#define SIM_ALERT_SUMMARY_PAYLOAD_SIZE 32U
/** Build telemetry type 7 ALERT_SUMMARY; it is a local simulator warning only. */
esp_err_t sim_health_build_alert_summary(const uint8_t device_uid[6], uint8_t node_id,
                                         uint8_t alert_level, uint16_t zone_id,
                                         uint16_t flags, uint32_t boot_id,
                                         uint32_t alert_sequence,
                                         uint32_t timestamp_ms,
                                         uint16_t pending_body_length,
                                         uint16_t desired_rate_x100,
                                         uint32_t reason_bits, uint8_t *output,
                                         size_t capacity, uint16_t *output_length);
