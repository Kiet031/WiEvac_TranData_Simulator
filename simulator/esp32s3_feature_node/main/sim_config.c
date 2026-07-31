/*
 * Mục đích: triển khai cấu hình Kconfig/NVS cho simulator.
 * Trách nhiệm: giữ credential ngoài source và giới hạn mọi giá trị runtime.
 * Không được log password/HMAC key hoặc ghi flash theo packet.
 */
#include "sim_config.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "sim_config";

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0U) {
        return;
    }
    snprintf(dst, dst_size, "%s", src != NULL ? src : "");
}

static void load_u8(nvs_handle_t nvs, const char *key, uint8_t *value)
{
    uint8_t candidate;
    if (nvs_get_u8(nvs, key, &candidate) == ESP_OK) {
        *value = candidate;
    }
}

static void load_u16(nvs_handle_t nvs, const char *key, uint16_t *value)
{
    uint16_t candidate;
    if (nvs_get_u16(nvs, key, &candidate) == ESP_OK) {
        *value = candidate;
    }
}

static void load_u32(nvs_handle_t nvs, const char *key, uint32_t *value)
{
    uint32_t candidate;
    if (nvs_get_u32(nvs, key, &candidate) == ESP_OK) {
        *value = candidate;
    }
}

static void load_text(nvs_handle_t nvs, const char *key, char *value, size_t size)
{
    size_t required = size;
    (void)nvs_get_str(nvs, key, value, &required);
    value[size - 1U] = '\0';
}

esp_err_t sim_config_load(sim_config_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(config, 0, sizeof(*config));
    copy_text(config->wifi_ssid, sizeof(config->wifi_ssid), CONFIG_WIEVAC_SIM_WIFI_SSID);
    copy_text(config->wifi_password, sizeof(config->wifi_password), CONFIG_WIEVAC_SIM_WIFI_PASSWORD);
    copy_text(config->pi_ipv4, sizeof(config->pi_ipv4), CONFIG_WIEVAC_SIM_PI_IPV4);
    copy_text(config->device_label, sizeof(config->device_label), CONFIG_WIEVAC_SIM_DEVICE_LABEL);
    copy_text(config->control_hmac_key, sizeof(config->control_hmac_key),
              CONFIG_WIEVAC_SIM_CONTROL_HMAC_KEY);
    config->node_id = CONFIG_WIEVAC_SIM_NODE_ID;
    config->zone_id = CONFIG_WIEVAC_SIM_ZONE_ID;
    config->feature_port = CONFIG_WIEVAC_SIM_FEATURE_PORT;
    config->control_port = CONFIG_WIEVAC_SIM_CONTROL_PORT;
    config->telemetry_port = CONFIG_WIEVAC_SIM_TELEMETRY_PORT;
#if CONFIG_WIEVAC_SIM_FEATURE_WIRE_V1_LEGACY
    config->feature_wire_mode = SIM_FEATURE_WIRE_V1_LEGACY;
#else
    config->feature_wire_mode = SIM_FEATURE_WIRE_V2_150_200;
#endif
    config->feature_body_default_size = CONFIG_WIEVAC_SIM_FEATURE_BODY_DEFAULT_SIZE;
#if CONFIG_WIEVAC_SIM_FEATURE_BODY_SIZE_PATTERN_SEEDED_RANDOM
    config->feature_body_size_pattern = SIM_FEATURE_BODY_SEEDED_RANDOM;
#elif CONFIG_WIEVAC_SIM_FEATURE_BODY_SIZE_PATTERN_SCENARIO_DEPENDENT
    config->feature_body_size_pattern = SIM_FEATURE_BODY_SCENARIO_DEPENDENT;
#else
    config->feature_body_size_pattern = SIM_FEATURE_BODY_FIXED;
#endif
    config->mode = (sim_control_mode_t)CONFIG_WIEVAC_SIM_CONTROL_MODE;
    config->default_profile = (sim_profile_t)CONFIG_WIEVAC_SIM_DEFAULT_PROFILE;
    config->scenario_seed = CONFIG_WIEVAC_SIM_SCENARIO_SEED;
    config->baseline_delta = CONFIG_WIEVAC_SIM_BASELINE_DELTA_MILLI / 1000.0f;
    config->baseline_std = CONFIG_WIEVAC_SIM_BASELINE_STD_MILLI / 1000.0f;
    config->baseline_sad = CONFIG_WIEVAC_SIM_BASELINE_SAD_MILLI / 1000.0f;
    config->max_delta = CONFIG_WIEVAC_SIM_MAX_DELTA_MILLI / 1000.0f;
    config->max_std = CONFIG_WIEVAC_SIM_MAX_STD_MILLI / 1000.0f;
    config->max_sad = CONFIG_WIEVAC_SIM_MAX_SAD_MILLI / 1000.0f;
    config->default_noise = CONFIG_WIEVAC_SIM_NOISE_MILLI / 1000.0f;
    config->default_ramp_ms = CONFIG_WIEVAC_SIM_RAMP_MS;
    config->profile_warmup_ms = CONFIG_WIEVAC_SIM_PROFILE_WARMUP_MS;
    config->profile_start_delay_ms = CONFIG_WIEVAC_SIM_PROFILE_START_DELAY_MS;
    config->profile_hold_ms = CONFIG_WIEVAC_SIM_PROFILE_HOLD_MS;
    config->profile_ramp_down_ms = CONFIG_WIEVAC_SIM_PROFILE_RAMP_DOWN_MS;
    config->profile_duration_ms = CONFIG_WIEVAC_SIM_PROFILE_DURATION_MS;
    config->zone_spread_delay_ms = CONFIG_WIEVAC_SIM_ZONE_SPREAD_DELAY_MS;
    config->rate_warmup_hz = CONFIG_WIEVAC_SIM_RATE_WARMUP_HZ;
    config->rate_normal_hz = CONFIG_WIEVAC_SIM_RATE_NORMAL_HZ;
    config->rate_watch_hz = CONFIG_WIEVAC_SIM_RATE_WATCH_HZ;
    config->rate_emergency_hz = CONFIG_WIEVAC_SIM_RATE_EMERGENCY_HZ;
    config->rate_recovery_hz = CONFIG_WIEVAC_SIM_RATE_RECOVERY_HZ;
    config->health_compact_hz = CONFIG_WIEVAC_SIM_HEALTH_COMPACT_HZ;
    config->health_extended_sec = CONFIG_WIEVAC_SIM_HEALTH_EXTENDED_SEC;
    config->feature_queue_len = CONFIG_WIEVAC_SIM_FEATURE_QUEUE_LEN;
    config->p0_queue_len = CONFIG_WIEVAC_SIM_P0_QUEUE_LEN;
    config->telemetry_queue_len = CONFIG_WIEVAC_SIM_TELEMETRY_QUEUE_LEN;
    config->feature_ttl_warmup_ms = CONFIG_WIEVAC_SIM_FEATURE_TTL_WARMUP_MS;
    config->feature_ttl_normal_ms = CONFIG_WIEVAC_SIM_FEATURE_TTL_NORMAL_MS;
    config->feature_ttl_watch_ms = CONFIG_WIEVAC_SIM_FEATURE_TTL_WATCH_MS;
    config->feature_ttl_emergency_ms = CONFIG_WIEVAC_SIM_FEATURE_TTL_EMERG_MS;
    config->feature_ttl_recovery_ms = CONFIG_WIEVAC_SIM_FEATURE_TTL_RECOV_MS;
    config->feature_send_timeout_ms =
        CONFIG_WIEVAC_SIM_FEATURE_SEND_TIMEOUT_MS;
    config->low_priority_guard_ms =
        CONFIG_WIEVAC_SIM_LOW_PRIORITY_GUARD_MS;
    config->max_p0_burst = CONFIG_WIEVAC_SIM_MAX_P0_BURST;
#if CONFIG_WIEVAC_SIM_LOW_LATENCY_ALWAYS_ON
    config->low_latency_always_on = true;
#else
    config->low_latency_always_on = false;
#endif
#if CONFIG_WIEVAC_SIM_DISABLE_PS_IN_WATCH
    config->disable_ps_in_watch = true;
#else
    config->disable_ps_in_watch = false;
#endif
#if CONFIG_WIEVAC_SIM_DISABLE_PS_IN_EMERGENCY
    config->disable_ps_in_emergency = true;
#else
    config->disable_ps_in_emergency = false;
#endif
    config->recovery_ps_grace_ms =
        CONFIG_WIEVAC_SIM_RECOVERY_PS_GRACE_MS;
    config->controller_lease_ms = CONFIG_WIEVAC_SIM_CONTROLLER_LEASE_MS;
#if CONFIG_WIEVAC_SIM_EMERGENCY_REQUIRES_GRANT
    config->emergency_requires_grant = true;
#else
    config->emergency_requires_grant = false;
#endif
    config->bootstrap_max_packets = CONFIG_WIEVAC_SIM_BOOTSTRAP_MAX_PACKETS;
    config->bootstrap_window_ms = CONFIG_WIEVAC_SIM_BOOTSTRAP_WINDOW_MS;
    config->bootstrap_rate_cap_x100 =
        CONFIG_WIEVAC_SIM_BOOTSTRAP_RATE_CAP_X100;
#if CONFIG_WIEVAC_SIM_ALLOW_STRESS_RATE_OVER_10HZ
    config->allow_stress_rate_over_10hz = true;
#endif
#if CONFIG_WIEVAC_SIM_GRANT_V1_COMPATIBILITY
    config->grant_v1_compatibility = true;
#endif
#if CONFIG_WIEVAC_SIM_ALERT_SUMMARY_ENABLE
    config->alert_summary_enable = true;
#endif
    config->alert_min_interval_ms = CONFIG_WIEVAC_SIM_ALERT_MIN_INTERVAL_MS;
    config->alert_retry_max = CONFIG_WIEVAC_SIM_ALERT_RETRY_MAX;
    config->alert_slot_count = CONFIG_WIEVAC_SIM_ALERT_SLOT_COUNT;
    config->alert_slot_duration_ms = CONFIG_WIEVAC_SIM_ALERT_SLOT_DURATION_MS;
    config->alert_jitter_max_ms = CONFIG_WIEVAC_SIM_ALERT_JITTER_MAX_MS;
#if CONFIG_WIEVAC_SIM_ALLOW_LEGACY_0XFF
    config->allow_legacy_0xff = true;
#else
    config->allow_legacy_0xff = false;
#endif
#if CONFIG_WIEVAC_SIM_ALLOW_UNSIGNED_LAB_CONTROL
    config->allow_unsigned_lab_control = true;
#else
    config->allow_unsigned_lab_control = false;
#endif
    config->faults.loss_percent = CONFIG_WIEVAC_SIM_FAULT_LOSS_PERCENT;
    config->faults.duplicate_percent = CONFIG_WIEVAC_SIM_FAULT_DUP_PERCENT;
    config->faults.reorder_percent = CONFIG_WIEVAC_SIM_FAULT_REORDER_PERCENT;
    config->faults.burst_loss_length = CONFIG_WIEVAC_SIM_FAULT_BURST_LENGTH;
    config->faults.jitter_min_ms = CONFIG_WIEVAC_SIM_FAULT_JITTER_MIN_MS;
    config->faults.jitter_max_ms = CONFIG_WIEVAC_SIM_FAULT_JITTER_MAX_MS;
    config->faults.seed = config->scenario_seed ^ 0xA5A55A5AU;

    nvs_handle_t nvs;
    esp_err_t err = nvs_open("wievac_sim", NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    ESP_LOGW(TAG,
             "Applying saved NVS overlay (SSID/password/IP may override SDKCONFIG); use config-reset to erase it");
    load_text(nvs, "ssid", config->wifi_ssid, sizeof(config->wifi_ssid));
    load_text(nvs, "pass", config->wifi_password, sizeof(config->wifi_password));
    load_text(nvs, "pi", config->pi_ipv4, sizeof(config->pi_ipv4));
    load_text(nvs, "label", config->device_label, sizeof(config->device_label));
    load_u8(nvs, "node", &config->node_id);
    load_u16(nvs, "zone", &config->zone_id);
    load_u32(nvs, "seed", &config->scenario_seed);
    uint8_t mode = (uint8_t)config->mode;
    uint8_t profile = (uint8_t)config->default_profile;
    load_u8(nvs, "mode", &mode);
    load_u8(nvs, "profile", &profile);
    nvs_close(nvs);

    if (config->node_id > 254U || mode > SIM_MODE_HYBRID ||
        profile >= SIM_PROFILE_COUNT ||
        config->feature_body_default_size < WIEVAC_FEATURE_BODY_MIN_SIZE ||
        config->feature_body_default_size > WIEVAC_FEATURE_BODY_MAX_SIZE ||
        config->alert_slot_count == 0U ||
        config->bootstrap_max_packets == 0U ||
        config->bootstrap_window_ms == 0U ||
        config->bootstrap_rate_cap_x100 == 0U ||
        config->bootstrap_rate_cap_x100 > 1000U) {
        return ESP_ERR_INVALID_STATE;
    }
    config->mode = (sim_control_mode_t)mode;
    config->default_profile = (sim_profile_t)profile;
    return ESP_OK;
}

uint32_t sim_config_feature_ttl_ms(const sim_config_t *config,
                                   sim_operational_state_t state)
{
    if (config == NULL) {
        return 0U;
    }
    switch (state) {
    case SIM_STATE_WARMUP: return config->feature_ttl_warmup_ms;
    case SIM_STATE_WATCH: return config->feature_ttl_watch_ms;
    case SIM_STATE_EMERGENCY: return config->feature_ttl_emergency_ms;
    case SIM_STATE_RECOVERY: return config->feature_ttl_recovery_ms;
    case SIM_STATE_BOOT:
    case SIM_STATE_NORMAL:
    default: return config->feature_ttl_normal_ms;
    }
}

esp_err_t sim_config_save_runtime(const sim_config_t *config)
{
    if (config == NULL || config->node_id > 254U) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("wievac_sim", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
#define SAVE(call) do { err = (call); if (err != ESP_OK) { nvs_close(nvs); return err; } } while (0)
    SAVE(nvs_set_str(nvs, "ssid", config->wifi_ssid));
    SAVE(nvs_set_str(nvs, "pass", config->wifi_password));
    SAVE(nvs_set_str(nvs, "pi", config->pi_ipv4));
    SAVE(nvs_set_str(nvs, "label", config->device_label));
    SAVE(nvs_set_u8(nvs, "node", config->node_id));
    SAVE(nvs_set_u16(nvs, "zone", config->zone_id));
    SAVE(nvs_set_u32(nvs, "seed", config->scenario_seed));
    SAVE(nvs_set_u8(nvs, "mode", (uint8_t)config->mode));
    SAVE(nvs_set_u8(nvs, "profile", (uint8_t)config->default_profile));
    SAVE(nvs_commit(nvs));
#undef SAVE
    nvs_close(nvs);
    return ESP_OK;
}

esp_err_t sim_config_erase_runtime(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("wievac_sim", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_all(nvs);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}
