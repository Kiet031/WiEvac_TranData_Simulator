/*
 * Mục đích: lấy mặc định Kconfig và overlay các giá trị runtime từ NVS.
 * Trách nhiệm: validate cấu hình trước khi task dùng.
 * Không được ghi NVS định kỳ hoặc từ đường gửi packet.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sim_feature.h"
#include "sim_types.h"

#define SIM_DEVICE_LABEL_MAX 24
#define SIM_IPV4_TEXT_MAX 16
#define SIM_WIFI_SSID_MAX 33
#define SIM_WIFI_PASSWORD_MAX 65

/** @brief Cấu hình runtime đã validate; app_main sở hữu, chỉ ghi qua command/CLI. */
typedef struct {
    char wifi_ssid[SIM_WIFI_SSID_MAX];
    char wifi_password[SIM_WIFI_PASSWORD_MAX];
    char pi_ipv4[SIM_IPV4_TEXT_MAX];
    char device_label[SIM_DEVICE_LABEL_MAX];
    uint8_t node_id;
    uint16_t zone_id;
    uint16_t feature_port;
    uint16_t control_port;
    uint16_t telemetry_port;
    sim_feature_wire_mode_t feature_wire_mode;
    uint16_t feature_body_default_size;
    sim_feature_body_size_pattern_t feature_body_size_pattern;
    sim_control_mode_t mode;
    sim_profile_t default_profile;
    uint32_t scenario_seed;
    float baseline_delta;
    float baseline_std;
    float baseline_sad;
    float max_delta;
    float max_std;
    float max_sad;
    float default_noise;
    uint32_t default_ramp_ms;
    uint32_t profile_warmup_ms;
    uint32_t profile_start_delay_ms;
    uint32_t profile_hold_ms;
    uint32_t profile_ramp_down_ms;
    uint32_t profile_duration_ms;
    uint32_t zone_spread_delay_ms;
    uint16_t rate_warmup_hz;
    uint16_t rate_normal_hz;
    uint16_t rate_watch_hz;
    uint16_t rate_emergency_hz;
    uint16_t rate_recovery_hz;
    uint16_t health_compact_hz;
    uint16_t health_extended_sec;
    uint16_t feature_queue_len;
    uint16_t p0_queue_len;
    uint16_t telemetry_queue_len;
    uint32_t feature_ttl_warmup_ms;
    uint32_t feature_ttl_normal_ms;
    uint32_t feature_ttl_watch_ms;
    uint32_t feature_ttl_emergency_ms;
    uint32_t feature_ttl_recovery_ms;
    uint16_t feature_send_timeout_ms;
    uint16_t low_priority_guard_ms;
    uint8_t max_p0_burst;
    bool low_latency_always_on;
    bool disable_ps_in_watch;
    bool disable_ps_in_emergency;
    uint32_t recovery_ps_grace_ms;
    uint32_t controller_lease_ms;
    bool emergency_requires_grant;
    uint8_t bootstrap_max_packets;
    uint16_t bootstrap_window_ms;
    uint16_t bootstrap_rate_cap_x100;
    bool allow_stress_rate_over_10hz;
    bool grant_v1_compatibility;
    bool alert_summary_enable;
    uint32_t alert_min_interval_ms;
    uint8_t alert_retry_max;
    uint16_t alert_slot_count;
    uint16_t alert_slot_duration_ms;
    uint16_t alert_jitter_max_ms;
    bool allow_legacy_0xff;
    bool allow_unsigned_lab_control;
    char control_hmac_key[65];
    sim_fault_config_t faults;
} sim_config_t;

/** @brief Trả TTL theo operational state; hàm thuần, không block. */
uint32_t sim_config_feature_ttl_ms(const sim_config_t *config,
                                   sim_operational_state_t state);

/** @brief Nạp Kconfig rồi overlay NVS; gọi một lần từ app_main, có thể block flash. */
esp_err_t sim_config_load(sim_config_t *config);

/** @brief Lưu các trường runtime được phép; chỉ gọi bởi CLI/control explicit, có block flash. */
esp_err_t sim_config_save_runtime(const sim_config_t *config);

/** @brief Xóa overlay runtime NVS; chỉ gọi explicit, có block flash. */
esp_err_t sim_config_erase_runtime(void);
