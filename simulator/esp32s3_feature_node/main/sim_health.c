/*
 * Mục đích: metrics/counter và payload telemetry compact.
 * Trách nhiệm: phân biệt injected fault với socket error thật.
 * Không được thực hiện network; transport task là owner duy nhất của TX socket.
 */
#include "sim_health.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"

struct sim_health {
    portMUX_TYPE lock;
    sim_metrics_snapshot_t value;
};

esp_err_t sim_health_init(sim_health_t **health_out, uint32_t now_ms)
{
    if (health_out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    sim_health_t *health = calloc(1, sizeof(*health));
    if (health == NULL) {
        return ESP_ERR_NO_MEM;
    }
    health->lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    health->value.window_started_ms = now_ms;
    health->value.rssi = -127;
    *health_out = health;
    return ESP_OK;
}

void sim_health_add(sim_health_t *health, sim_metric_id_t metric, uint32_t delta)
{
    if (health == NULL) return;
    portENTER_CRITICAL(&health->lock);
    switch (metric) {
    case SIM_METRIC_SCHEDULED_TICK: health->value.scheduled_ticks += delta; break;
    case SIM_METRIC_GENERATED:
        health->value.generated += delta;
        health->value.generated_window += delta;
        break;
    case SIM_METRIC_SENT:
        health->value.sent += delta;
        health->value.sent_window += delta;
        break;
    case SIM_METRIC_SOCKET_ERROR: health->value.socket_errors += delta; break;
    case SIM_METRIC_QUEUE_DROP: health->value.queue_drops += delta; break;
    case SIM_METRIC_STALE_DROP: health->value.stale_drops += delta; break;
    case SIM_METRIC_DEADLINE_MISS: health->value.deadline_misses += delta; break;
    case SIM_METRIC_SUPPRESSED_NO_GRANT:
        health->value.suppressed_no_grant += delta;
        break;
    case SIM_METRIC_SUPPRESSED_PAUSED:
        health->value.suppressed_paused += delta;
        break;
    case SIM_METRIC_ACK_ENQUEUED: health->value.ack_enqueued += delta; break;
    case SIM_METRIC_ACK_DROPPED:
        health->value.ack_dropped_or_coalesced += delta;
        break;
    case SIM_METRIC_HEALTH_COMPACT_SENT:
        health->value.health_compact_sent += delta;
        break;
    case SIM_METRIC_HEALTH_EXTENDED_SENT:
        health->value.health_extended_sent += delta;
        break;
    case SIM_METRIC_TELEMETRY_DEFERRED:
        health->value.telemetry_deferred_for_feature += delta;
        break;
    case SIM_METRIC_WIFI_PS_ERROR: health->value.wifi_ps_errors += delta; break;
    case SIM_METRIC_INVALID_FEATURE: health->value.invalid_features += delta; break;
    case SIM_METRIC_INJECTED_DROP: health->value.injected_drops += delta; break;
    case SIM_METRIC_INJECTED_DUPLICATE:
        health->value.injected_duplicates += delta;
        break;
    case SIM_METRIC_INJECTED_REORDER:
        health->value.injected_reorders += delta;
        break;
    case SIM_METRIC_INVALID_COMMAND: health->value.invalid_commands += delta; break;
    case SIM_METRIC_DUPLICATE_COMMAND:
        health->value.duplicate_commands += delta;
        break;
    case SIM_METRIC_REJECTED_COMMAND:
        health->value.rejected_commands += delta;
        break;
    case SIM_METRIC_RECONNECT:
        health->value.reconnect_count += delta;
        break;
    case SIM_METRIC_FEATURE_V1_GENERATED: health->value.feature_v1_generated += delta; break;
    case SIM_METRIC_FEATURE_V1_SENT: health->value.feature_v1_sent += delta; break;
    case SIM_METRIC_FEATURE_V2_GENERATED: health->value.feature_v2_generated += delta; break;
    case SIM_METRIC_FEATURE_V2_SENDTO_OK: health->value.feature_v2_sendto_ok += delta; break;
    case SIM_METRIC_FEATURE_V2_SEND_ERROR: health->value.feature_v2_send_errors += delta; break;
    case SIM_METRIC_FEATURE_V2_BYTES_SENDTO_OK: health->value.feature_v2_bytes_sendto_ok += delta; break;
    case SIM_METRIC_FEATURE_BODY_BYTES_GENERATED: health->value.feature_body_bytes_generated += delta; break;
    case SIM_METRIC_FEATURE_BODY_UNDERSIZE: health->value.feature_body_undersize += delta; break;
    case SIM_METRIC_FEATURE_BODY_OVERSIZE: health->value.feature_body_oversize += delta; break;
    case SIM_METRIC_FEATURE_LENGTH_REJECT: health->value.feature_length_reject += delta; break;
    case SIM_METRIC_FEATURE_CRC_REJECT: health->value.feature_crc_reject += delta; break;
    case SIM_METRIC_GRANT_PACKETS_USED: health->value.grant_packets_used += delta; break;
    case SIM_METRIC_GRANT_BYTES_USED: health->value.grant_bytes_used += delta; break;
    case SIM_METRIC_GRANT_EXPIRED: health->value.grant_expired += delta; break;
    case SIM_METRIC_GRANT_PACKET_EXHAUSTED: health->value.grant_packet_exhausted += delta; break;
    case SIM_METRIC_GRANT_BYTE_EXHAUSTED: health->value.grant_byte_exhausted += delta; break;
    case SIM_METRIC_GRANT_RATE_SUPPRESSED: health->value.grant_rate_suppressed += delta; break;
    case SIM_METRIC_ALERT_GENERATED: health->value.alert_generated += delta; break;
    case SIM_METRIC_ALERT_SENT: health->value.alert_sent += delta; break;
    case SIM_METRIC_ALERT_COALESCED: health->value.alert_coalesced += delta; break;
    case SIM_METRIC_ALERT_RETRY: health->value.alert_retry += delta; break;
    case SIM_METRIC_ALERT_SUPPRESSED_RATE_LIMIT: health->value.alert_suppressed_rate_limit += delta; break;
    case SIM_METRIC_BOOTSTRAP_SENT: health->value.bootstrap_sent += delta; break;
    case SIM_METRIC_BOOTSTRAP_DENIED: health->value.bootstrap_denied += delta; break;
    case SIM_METRIC_BOOTSTRAP_EXPIRED: health->value.bootstrap_expired += delta; break;
    case SIM_METRIC_BASE_ENTITLEMENT_SENT: health->value.base_entitlement_sent += delta; break;
    case SIM_METRIC_WATCH_EVIDENCE_SENT: health->value.watch_evidence_sent += delta; break;
    case SIM_METRIC_FALLBACK_SENT: health->value.fallback_sent += delta; break;
    case SIM_METRIC_GRANT_AUTHORIZED_SENT: health->value.grant_authorized_sent += delta; break;
    case SIM_METRIC_SUPPRESSED_RATE_OR_QUOTA: health->value.suppressed_rate_or_quota += delta; break;
    }
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_increment(sim_health_t *health, sim_metric_id_t metric)
{
    sim_health_add(health, metric, 1U);
}

void sim_health_set_latest(sim_health_t *health, const csi_feature_packet_t *packet)
{
    if (health == NULL || packet == NULL) return;
    portENTER_CRITICAL(&health->lock);
    health->value.latest = *packet;
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_set_queue(sim_health_t *health, uint16_t depth)
{
    if (health == NULL) return;
    portENTER_CRITICAL(&health->lock);
    health->value.queue_depth = depth;
    if (depth > health->value.queue_high_water) {
        health->value.queue_high_water = depth;
    }
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_set_rssi(sim_health_t *health, int8_t rssi)
{
    if (health == NULL) return;
    portENTER_CRITICAL(&health->lock);
    health->value.rssi = rssi;
    portEXIT_CRITICAL(&health->lock);
}

static uint32_t clamp_u64_to_u32(uint64_t value)
{
    return value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
}

void sim_health_record_generation_lateness(sim_health_t *health, uint64_t value_us)
{
    if (health == NULL) return;
    const uint32_t value = clamp_u64_to_u32(value_us);
    portENTER_CRITICAL(&health->lock);
    health->value.generation_lateness_us = value;
    if (value > health->value.generation_lateness_max_us) {
        health->value.generation_lateness_max_us = value;
    }
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_record_queue_age(sim_health_t *health, uint64_t value_us)
{
    if (health == NULL) return;
    const uint32_t value = clamp_u64_to_u32(value_us);
    portENTER_CRITICAL(&health->lock);
    health->value.queue_age_us = value;
    if (value > health->value.queue_age_max_us) {
        health->value.queue_age_max_us = value;
    }
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_record_send_duration(sim_health_t *health, uint64_t value_us)
{
    if (health == NULL) return;
    const uint32_t value = clamp_u64_to_u32(value_us);
    portENTER_CRITICAL(&health->lock);
    health->value.send_call_duration_us = value;
    if (value > health->value.send_call_duration_max_us) {
        health->value.send_call_duration_max_us = value;
    }
    portEXIT_CRITICAL(&health->lock);
}

void sim_health_snapshot(sim_health_t *health, uint32_t now_ms,
                         sim_metrics_snapshot_t *snapshot)
{
    if (health == NULL || snapshot == NULL) return;
    portENTER_CRITICAL(&health->lock);
    const uint32_t elapsed = now_ms - health->value.window_started_ms;
    if (elapsed >= 1000U) {
        const uint64_t generated_rate =
            ((uint64_t)health->value.generated_window * 100000ULL) / elapsed;
        const uint64_t sent_rate =
            ((uint64_t)health->value.sent_window * 100000ULL) / elapsed;
        health->value.generated_rate_x100 =
            (uint16_t)(generated_rate > UINT16_MAX ? UINT16_MAX : generated_rate);
        health->value.sent_rate_x100 =
            (uint16_t)(sent_rate > UINT16_MAX ? UINT16_MAX : sent_rate);
        health->value.generated_window = 0U;
        health->value.sent_window = 0U;
        health->value.window_started_ms = now_ms;
    }
    *snapshot = health->value;
    portEXIT_CRITICAL(&health->lock);
}

static void put_u64(uint8_t *output, uint64_t value)
{
    sim_protocol_put_u32(output, (uint32_t)value);
    sim_protocol_put_u32(output + 4, (uint32_t)(value >> 32));
}

esp_err_t sim_health_build_payload(const uint8_t device_uid[6], uint8_t node_id,
                                   uint16_t zone_id, uint8_t device_type,
                                   uint32_t boot_id, uint32_t uptime_ms,
                                   uint32_t free_heap, uint32_t min_free_heap,
                                   const char *firmware_version,
                                   const sim_scenario_snapshot_t *scenario,
                                   const sim_metrics_snapshot_t *metrics,
                                   uint8_t *output, size_t capacity,
                                   uint16_t *output_length)
{
    const uint16_t length = 144U;
    if (device_uid == NULL || scenario == NULL || metrics == NULL ||
        firmware_version == NULL || output == NULL || output_length == NULL ||
        capacity < length) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(output, 0, length);
    memcpy(&output[0], device_uid, 6);
    output[6] = node_id;
    output[7] = device_type;
    sim_protocol_put_u16(&output[8], zone_id);
    output[10] = (uint8_t)scenario->profile;
    output[11] = (uint8_t)scenario->state;
    output[12] = (uint8_t)scenario->link;
    output[13] = (uint8_t)scenario->mode;
    output[14] = scenario->running ? 1U : 0U;
    output[15] = scenario->emergency_latched ? 1U : 0U;
    sim_protocol_put_u32(&output[16], boot_id);
    sim_protocol_put_u32(&output[20], uptime_ms);
    sim_protocol_put_u16(&output[24], scenario->desired_rate_hz * 100U);
    sim_protocol_put_u16(&output[26], metrics->generated_rate_x100);
    sim_protocol_put_u16(&output[28], metrics->sent_rate_x100);
    output[30] = (uint8_t)metrics->rssi;
    put_u64(&output[32], metrics->generated);
    put_u64(&output[40], metrics->sent);
    put_u64(&output[48], metrics->socket_errors);
    put_u64(&output[56], metrics->queue_drops);
    put_u64(&output[64], metrics->stale_drops);
    put_u64(&output[72], metrics->injected_drops);
    sim_protocol_put_u32(&output[80], (uint32_t)metrics->injected_duplicates);
    sim_protocol_put_u32(&output[84], (uint32_t)metrics->injected_reorders);
    sim_protocol_put_u16(&output[88], metrics->queue_depth);
    sim_protocol_put_u16(&output[90], metrics->queue_high_water);
    sim_protocol_put_u32(&output[92], scenario->last_command_sequence);
    const uint32_t lease_remaining =
        scenario->lease_deadline_ms != 0U &&
                (int32_t)(scenario->lease_deadline_ms - uptime_ms) > 0
            ? scenario->lease_deadline_ms - uptime_ms
            : 0U;
    sim_protocol_put_u32(&output[96], lease_remaining);
    sim_protocol_put_u32(&output[100], free_heap);
    sim_protocol_put_u32(&output[104], min_free_heap);
    sim_protocol_put_u32(&output[108], metrics->reconnect_count);
    sim_protocol_put_f32(&output[112], metrics->latest.delta_amp);
    sim_protocol_put_f32(&output[116], metrics->latest.std_dev);
    sim_protocol_put_f32(&output[120], metrics->latest.sad_value);
    sim_protocol_put_u32(&output[124], metrics->latest.timestamp);
    sim_protocol_put_u32(&output[128], (uint32_t)metrics->invalid_commands);
    const uint32_t lease_age =
        scenario->last_command_ms != 0U ? uptime_ms - scenario->last_command_ms : 0U;
    sim_protocol_put_u32(&output[132], lease_age);
    const size_t version_length = strnlen(firmware_version, 8U);
    memcpy(&output[136], firmware_version, version_length);
    *output_length = length;
    return ESP_OK;
}

esp_err_t sim_health_build_ack(uint32_t controller_boot_id, uint32_t command_sequence,
                               uint16_t status, bool duplicate,
                               uint8_t *output, size_t capacity,
                               uint16_t *output_length)
{
    if (output == NULL || output_length == NULL || capacity < 16U) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(output, 0, 16U);
    sim_protocol_put_u32(&output[0], controller_boot_id);
    sim_protocol_put_u32(&output[4], command_sequence);
    sim_protocol_put_u16(&output[8], status);
    output[10] = duplicate ? 1U : 0U;
    *output_length = 16U;
    return ESP_OK;
}

esp_err_t sim_health_build_compact_payload(
    const uint8_t device_uid[6], uint8_t node_id, uint16_t zone_id,
    uint8_t device_type, uint32_t uptime_ms,
    const sim_scenario_snapshot_t *scenario,
    const sim_metrics_snapshot_t *metrics, bool low_latency_wifi_active,
    bool fault_active, uint8_t *output, size_t capacity,
    uint16_t *output_length)
{
    if (device_uid == NULL || scenario == NULL || metrics == NULL ||
        output == NULL || output_length == NULL ||
        capacity < SIM_HEALTH_COMPACT_PAYLOAD_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(output, 0, SIM_HEALTH_COMPACT_PAYLOAD_SIZE);
    memcpy(&output[0], device_uid, 6);
    output[6] = node_id;
    output[7] = device_type;
    sim_protocol_put_u16(&output[8], zone_id);
    output[10] = (uint8_t)scenario->profile;
    output[11] = (uint8_t)scenario->state;
    output[12] = (uint8_t)scenario->link;
    output[13] = (uint8_t)scenario->mode;
    uint16_t flags = 0U;
    if (scenario->emergency_latched) flags |= SIM_HEALTH_FLAG_EMERGENCY_LATCHED;
    if (scenario->grant_remaining > 0U &&
        (int32_t)(uptime_ms - scenario->grant_deadline_ms) < 0) {
        flags |= SIM_HEALTH_FLAG_GRANT_ACTIVE;
    }
    if (low_latency_wifi_active) flags |= SIM_HEALTH_FLAG_LOW_LATENCY_WIFI;
    if (!scenario->running) flags |= SIM_HEALTH_FLAG_FEATURE_TX_PAUSED;
    if (fault_active) flags |= SIM_HEALTH_FLAG_FAULT_ACTIVE;
    sim_protocol_put_u16(&output[14], flags);
    sim_protocol_put_u32(&output[16], uptime_ms);
    sim_protocol_put_u16(&output[20], scenario->desired_rate_hz * 100U);
    sim_protocol_put_u16(&output[22], metrics->generated_rate_x100);
    sim_protocol_put_u16(&output[24], metrics->sent_rate_x100);
    output[26] = (uint8_t)metrics->rssi;
    output[27] =
        metrics->queue_depth > UINT8_MAX ? UINT8_MAX : (uint8_t)metrics->queue_depth;
    sim_protocol_put_u32(&output[28], (uint32_t)metrics->generated);
    sim_protocol_put_u32(&output[32], (uint32_t)metrics->sent);
    sim_protocol_put_u32(&output[36], (uint32_t)metrics->socket_errors);
    sim_protocol_put_u32(&output[40], (uint32_t)metrics->queue_drops);
    sim_protocol_put_u32(&output[44], (uint32_t)metrics->stale_drops);
    sim_protocol_put_u32(&output[48], (uint32_t)metrics->deadline_misses);
    sim_protocol_put_f32(&output[52], metrics->latest.delta_amp);
    sim_protocol_put_f32(&output[56], metrics->latest.std_dev);
    sim_protocol_put_f32(&output[60], metrics->latest.sad_value);
    *output_length = SIM_HEALTH_COMPACT_PAYLOAD_SIZE;
    return ESP_OK;
}

esp_err_t sim_health_build_alert_summary(const uint8_t device_uid[6], uint8_t node_id,
                                         uint8_t alert_level, uint16_t zone_id,
                                         uint16_t flags, uint32_t boot_id,
                                         uint32_t alert_sequence,
                                         uint32_t timestamp_ms,
                                         uint16_t pending_body_length,
                                         uint16_t desired_rate_x100,
                                         uint32_t reason_bits, uint8_t *output,
                                         size_t capacity, uint16_t *output_length)
{
    if (device_uid == NULL || output == NULL || output_length == NULL ||
        alert_level < 1u || alert_level > 3u || capacity < SIM_ALERT_SUMMARY_PAYLOAD_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(output, 0, SIM_ALERT_SUMMARY_PAYLOAD_SIZE);
    memcpy(&output[0], device_uid, 6u);
    output[6] = node_id;
    output[7] = alert_level;
    sim_protocol_put_u16(&output[8], zone_id);
    sim_protocol_put_u16(&output[10], flags & 0x000fu);
    sim_protocol_put_u32(&output[12], boot_id);
    sim_protocol_put_u32(&output[16], alert_sequence);
    sim_protocol_put_u32(&output[20], timestamp_ms);
    sim_protocol_put_u16(&output[24], pending_body_length);
    sim_protocol_put_u16(&output[26], desired_rate_x100);
    sim_protocol_put_u32(&output[28], reason_bits);
    *output_length = SIM_ALERT_SUMMARY_PAYLOAD_SIZE;
    return ESP_OK;
}
