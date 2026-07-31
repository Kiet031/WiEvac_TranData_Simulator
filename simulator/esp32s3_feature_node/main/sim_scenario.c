/*
 * Mục đích: triển khai state machine và scheduler monotonic.
 * Trách nhiệm: invariant emergency latch, lease không hạ state, grant khóa feature.
 * Không được để link disconnect làm node tự chuyển NORMAL hoặc khóa HEALTH.
 */
#include "sim_scenario.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

struct sim_scenario {
    SemaphoreHandle_t lock;
    sim_config_t config;
    sim_scenario_snapshot_t value;
    uint64_t next_feature_deadline_us;
    uint16_t scheduled_rate_hz;
    uint64_t last_grant_send_us;
    uint64_t last_bootstrap_send_us;
    uint64_t last_base_send_us;
    bool base_send_recorded;
    bool watch_evidence_used;
    bool scheduler_armed;
    bool rate_overridden;
};

static void enter_emergency_locked(sim_scenario_t *scenario, uint32_t now_ms)
{
    scenario->value.emergency_epoch++;
    if (scenario->value.emergency_epoch == 0U) {
        scenario->value.emergency_epoch = 1U;
    }
    scenario->value.bootstrap_remaining =
        scenario->config.bootstrap_max_packets;
    scenario->value.bootstrap_used = 0U;
    scenario->value.bootstrap_deadline_ms =
        now_ms + scenario->config.bootstrap_window_ms;
    scenario->last_bootstrap_send_us = 0U;
    /* First emergency evidence is due now; missed periods are never replayed. */
    scenario->next_feature_deadline_us = (uint64_t)now_ms * 1000ULL;
}

static uint16_t state_rate(const sim_scenario_t *scenario)
{
    switch (scenario->value.state) {
    case SIM_STATE_WARMUP: return scenario->config.rate_warmup_hz;
    case SIM_STATE_WATCH: return scenario->config.rate_watch_hz;
    case SIM_STATE_EMERGENCY: return scenario->config.rate_emergency_hz;
    case SIM_STATE_RECOVERY: return scenario->config.rate_recovery_hz;
    case SIM_STATE_NORMAL:
    case SIM_STATE_BOOT:
    default: return scenario->config.rate_normal_hz;
    }
}

static bool transition_valid(sim_operational_state_t from,
                             sim_operational_state_t to)
{
    if (from == to) {
        return true;
    }
    switch (from) {
    case SIM_STATE_BOOT: return to == SIM_STATE_WARMUP;
    case SIM_STATE_WARMUP: return to == SIM_STATE_NORMAL;
    case SIM_STATE_NORMAL: return to == SIM_STATE_WATCH || to == SIM_STATE_EMERGENCY;
    case SIM_STATE_WATCH:
        return to == SIM_STATE_NORMAL || to == SIM_STATE_EMERGENCY;
    case SIM_STATE_EMERGENCY: return to == SIM_STATE_RECOVERY;
    case SIM_STATE_RECOVERY:
        return to == SIM_STATE_NORMAL || to == SIM_STATE_EMERGENCY;
    default: return false;
    }
}

static sim_profile_t profile_for_state(sim_operational_state_t state)
{
    switch (state) {
    case SIM_STATE_WATCH: return SIM_PROFILE_LOCAL_WATCH;
    case SIM_STATE_EMERGENCY: return SIM_PROFILE_EMERGENCY_HOTSPOT;
    case SIM_STATE_RECOVERY: return SIM_PROFILE_RECOVERY_RAMP;
    default: return SIM_PROFILE_QUIET_BASELINE;
    }
}

static void reset_entitlement_epoch_locked(
    sim_scenario_t *scenario, sim_operational_state_t previous,
    sim_operational_state_t next)
{
    if (previous != next) {
        scenario->last_base_send_us = 0U;
        scenario->base_send_recorded = false;
    }
    if (next == SIM_STATE_WATCH && previous != SIM_STATE_WATCH) {
        scenario->watch_evidence_used = false;
    } else if (next != SIM_STATE_WATCH) {
        scenario->watch_evidence_used = false;
    }
}

esp_err_t sim_scenario_init(sim_scenario_t **scenario_out,
                            const sim_config_t *config, uint32_t now_ms)
{
    if (scenario_out == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    sim_scenario_t *scenario = calloc(1, sizeof(*scenario));
    if (scenario == NULL) {
        return ESP_ERR_NO_MEM;
    }
    scenario->lock = xSemaphoreCreateMutex();
    if (scenario->lock == NULL) {
        free(scenario);
        return ESP_ERR_NO_MEM;
    }
    scenario->config = *config;
    scenario->value.state = SIM_STATE_WARMUP;
    scenario->value.link = SIM_LINK_CONNECTING;
    scenario->value.mode = config->mode;
    scenario->value.profile = config->default_profile;
    scenario->value.running = true;
    scenario->value.state_since_ms = now_ms;
    scenario->value.desired_rate_hz = config->rate_warmup_hz;
    scenario->next_feature_deadline_us = (uint64_t)now_ms * 1000ULL;
    scenario->scheduled_rate_hz = config->rate_warmup_hz;
    scenario->scheduler_armed = true;
    *scenario_out = scenario;
    return ESP_OK;
}

void sim_scenario_tick(sim_scenario_t *scenario, uint32_t now_ms)
{
    if (scenario == NULL || xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    /* Lease expiry chỉ mất quyền controller/grant; emergency latch là invariant an toàn. */
    if (scenario->value.lease_deadline_ms != 0U &&
        (int32_t)(now_ms - scenario->value.lease_deadline_ms) >= 0) {
        scenario->value.lease_deadline_ms = 0U;
        scenario->value.grant_remaining = 0U;
        scenario->value.grant_bytes_remaining = 0U;
        scenario->value.grant_v2 = false;
        scenario->value.grant_id = 0U;
        scenario->value.grant_deadline_ms = 0U;
    }
    if (scenario->value.mode != SIM_MODE_PI_CONTROLLED && scenario->value.running) {
        const uint32_t elapsed = now_ms - scenario->value.state_since_ms;
        sim_operational_state_t next = scenario->value.state;
        if (scenario->value.state == SIM_STATE_WARMUP && elapsed >= 3000U) {
            next = SIM_STATE_NORMAL;
        } else if (scenario->value.state == SIM_STATE_NORMAL && elapsed >= 30000U) {
            next = SIM_STATE_WATCH;
        } else if (scenario->value.state == SIM_STATE_WATCH && elapsed >= 20000U) {
            next = SIM_STATE_EMERGENCY;
        } else if (scenario->value.state == SIM_STATE_EMERGENCY &&
                   elapsed >= 30000U && scenario->value.mode == SIM_MODE_AUTONOMOUS) {
            next = SIM_STATE_RECOVERY;
        } else if (scenario->value.state == SIM_STATE_RECOVERY && elapsed >= 10000U) {
            next = SIM_STATE_NORMAL;
        }
        if (next != scenario->value.state) {
            const sim_operational_state_t previous = scenario->value.state;
            scenario->value.state = next;
            reset_entitlement_epoch_locked(scenario, previous, next);
            scenario->value.state_since_ms = now_ms;
            scenario->value.profile = profile_for_state(next);
            scenario->value.emergency_latched = next == SIM_STATE_EMERGENCY;
            if (next == SIM_STATE_RECOVERY) {
                scenario->value.emergency_latched = false;
            }
            if (!scenario->rate_overridden) {
                scenario->value.desired_rate_hz = state_rate(scenario);
            }
            if (next == SIM_STATE_EMERGENCY &&
                previous != SIM_STATE_EMERGENCY) {
                enter_emergency_locked(scenario, now_ms);
            }
        }
    }
    xSemaphoreGive(scenario->lock);
}

esp_err_t sim_scenario_set_state(sim_scenario_t *scenario,
                                 sim_operational_state_t target, uint32_t now_ms,
                                 bool authenticated_controller)
{
    if (scenario == NULL || target > SIM_STATE_RECOVERY ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t result = ESP_OK;
    if (!transition_valid(scenario->value.state, target)) {
        result = ESP_ERR_INVALID_STATE;
    } else if (scenario->value.emergency_latched &&
               target != SIM_STATE_EMERGENCY && target != SIM_STATE_RECOVERY) {
        result = ESP_ERR_INVALID_STATE;
    } else if (scenario->value.state == SIM_STATE_EMERGENCY &&
               target == SIM_STATE_RECOVERY && !authenticated_controller &&
               scenario->value.mode == SIM_MODE_PI_CONTROLLED) {
        result = ESP_ERR_INVALID_STATE;
    } else {
        const sim_operational_state_t previous = scenario->value.state;
        scenario->value.state = target;
        reset_entitlement_epoch_locked(scenario, previous, target);
        scenario->value.state_since_ms = now_ms;
        scenario->value.profile = profile_for_state(target);
        scenario->value.emergency_latched = target == SIM_STATE_EMERGENCY;
        if (target == SIM_STATE_RECOVERY) {
            scenario->value.emergency_latched = false;
        }
        if (!scenario->rate_overridden) {
            scenario->value.desired_rate_hz = state_rate(scenario);
        }
        if (target == SIM_STATE_EMERGENCY &&
            previous != SIM_STATE_EMERGENCY) {
            enter_emergency_locked(scenario, now_ms);
        }
    }
    xSemaphoreGive(scenario->lock);
    return result;
}

esp_err_t sim_scenario_set_profile(sim_scenario_t *scenario, sim_profile_t profile,
                                   uint32_t now_ms)
{
    (void)now_ms;
    if (scenario == NULL || profile >= SIM_PROFILE_COUNT ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    scenario->value.profile = profile;
    xSemaphoreGive(scenario->lock);
    return ESP_OK;
}

esp_err_t sim_scenario_set_mode(sim_scenario_t *scenario, sim_control_mode_t mode,
                                uint32_t now_ms)
{
    (void)now_ms;
    if (scenario == NULL || mode > SIM_MODE_HYBRID ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    scenario->value.mode = mode;
    xSemaphoreGive(scenario->lock);
    return ESP_OK;
}

esp_err_t sim_scenario_set_rate(sim_scenario_t *scenario, uint16_t rate_hz)
{
    if (scenario == NULL || rate_hz == 0U || rate_hz > 100U ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    scenario->value.desired_rate_hz = rate_hz;
    scenario->rate_overridden = true;
    xSemaphoreGive(scenario->lock);
    return ESP_OK;
}

void sim_scenario_set_running(sim_scenario_t *scenario, bool running)
{
    if (scenario != NULL && xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        scenario->value.running = running;
        xSemaphoreGive(scenario->lock);
    }
}

void sim_scenario_reset(sim_scenario_t *scenario, uint32_t now_ms)
{
    if (scenario != NULL && xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        scenario->value.state = SIM_STATE_WARMUP;
        scenario->last_base_send_us = 0U;
        scenario->base_send_recorded = false;
        scenario->watch_evidence_used = false;
        scenario->value.profile = SIM_PROFILE_QUIET_BASELINE;
        scenario->value.state_since_ms = now_ms;
        scenario->value.emergency_latched = false;
        scenario->value.grant_remaining = 0U;
        scenario->value.grant_bytes_remaining = 0U;
        scenario->value.grant_deadline_ms = 0U;
        scenario->value.bootstrap_remaining = 0U;
        scenario->value.bootstrap_used = 0U;
        scenario->value.bootstrap_deadline_ms = 0U;
        scenario->value.running = true;
        scenario->rate_overridden = false;
        scenario->value.desired_rate_hz = scenario->config.rate_warmup_hz;
        scenario->next_feature_deadline_us = (uint64_t)now_ms * 1000ULL;
        scenario->scheduled_rate_hz = scenario->config.rate_warmup_hz;
        scenario->scheduler_armed = true;
        xSemaphoreGive(scenario->lock);
    }
}

void sim_scenario_note_command(sim_scenario_t *scenario, uint32_t boot_id,
                               uint32_t sequence, uint32_t lease_ms,
                               uint32_t now_ms)
{
    if (scenario != NULL && xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        scenario->value.controller_boot_id = boot_id;
        scenario->value.last_command_sequence = sequence;
        scenario->value.last_command_ms = now_ms;
        scenario->value.lease_deadline_ms = now_ms + lease_ms;
        xSemaphoreGive(scenario->lock);
    }
}

void sim_scenario_expire_lease(sim_scenario_t *scenario)
{
    if (scenario != NULL &&
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        scenario->value.lease_deadline_ms = 0U;
        scenario->value.grant_remaining = 0U;
        scenario->value.grant_bytes_remaining = 0U;
        scenario->value.grant_id = 0U;
        scenario->value.grant_deadline_ms = 0U;
        scenario->value.grant_v2 = false;
        xSemaphoreGive(scenario->lock);
    }
}

esp_err_t sim_scenario_set_grant(sim_scenario_t *scenario, uint32_t grant_id,
                                 uint32_t max_packets, uint32_t duration_ms,
                                 uint32_t now_ms)
{
    if (scenario == NULL || max_packets == 0U || duration_ms == 0U ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    scenario->value.grant_id = grant_id;
    scenario->value.grant_remaining = max_packets;
    scenario->value.grant_bytes_remaining = UINT32_MAX;
    scenario->value.grant_max_rate_x100 = 0U;
    scenario->value.grant_v2 = false;
    scenario->value.grant_deadline_ms = now_ms + duration_ms;
    xSemaphoreGive(scenario->lock);
    return ESP_OK;
}

esp_err_t sim_scenario_set_grant_v2(sim_scenario_t *scenario, uint32_t grant_id,
                                    uint32_t max_packets, uint32_t max_bytes,
                                    uint32_t duration_ms, uint16_t max_rate_x100,
                                    uint16_t flags, uint32_t now_ms)
{
    const uint16_t maximum_rate =
        scenario != NULL && scenario->config.allow_stress_rate_over_10hz ? 10000U : 1000U;
    if (scenario == NULL || grant_id == 0U || max_packets == 0U ||
        max_packets > 1000U || max_bytes < 182U ||
        max_bytes > max_packets * WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE ||
        duration_ms < 100U || duration_ms > 60000U ||
        max_rate_x100 == 0U || (flags & ~1U) != 0U ||
        max_rate_x100 > maximum_rate ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_INVALID_ARG;
    }
    const bool current_active =
        scenario->value.grant_id != 0U &&
        scenario->value.grant_remaining != 0U &&
        (int32_t)(now_ms - scenario->value.grant_deadline_ms) < 0;
    if (current_active && scenario->value.grant_id != grant_id &&
        (flags & 1U) == 0U) {
        xSemaphoreGive(scenario->lock);
        return ESP_ERR_INVALID_STATE;
    }
    scenario->value.grant_id = grant_id;
    scenario->value.grant_remaining = max_packets;
    scenario->value.grant_bytes_remaining = max_bytes;
    scenario->value.grant_max_rate_x100 = max_rate_x100;
    scenario->value.grant_v2 = true;
    /* Expiry uses the local monotonic receive time, never controller issued_at. */
    scenario->value.grant_deadline_ms = now_ms + duration_ms;
    scenario->last_grant_send_us = 0U;
    xSemaphoreGive(scenario->lock);
    return ESP_OK;
}

void sim_scenario_schedule_feature(sim_scenario_t *scenario, uint64_t now_us,
                                   sim_feature_schedule_t *result)
{
    if (result == NULL) {
        return;
    }
    memset(result, 0, sizeof(*result));
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    const uint16_t hz = scenario->value.desired_rate_hz > 0U
                            ? scenario->value.desired_rate_hz
                            : 1U;
    const uint64_t period_us = 1000000ULL / hz;
    if (!scenario->scheduler_armed) {
        scenario->next_feature_deadline_us = now_us;
        scenario->scheduler_armed = true;
        scenario->scheduled_rate_hz = hz;
    } else if (scenario->scheduled_rate_hz != hz) {
        /*
         * Rate mới bắt đầu từ một period đầy đủ tính từ hiện tại để không tạo
         * double-send ngay tại command/state transition.
         */
        scenario->next_feature_deadline_us = now_us + period_us;
        scenario->scheduled_rate_hz = hz;
    }
    if (now_us >= scenario->next_feature_deadline_us) {
        result->scheduled_deadline_us = scenario->next_feature_deadline_us;
        const uint64_t late_intervals =
            (now_us - scenario->next_feature_deadline_us) / period_us;
        result->missed_ticks =
            late_intervals > UINT32_MAX ? UINT32_MAX : (uint32_t)late_intervals;
        scenario->next_feature_deadline_us +=
            (late_intervals + 1ULL) * period_us;
        if (scenario->value.running) {
            result->due = true;
        } else {
            result->suppressed_paused = true;
        }
    }
    result->next_deadline_us = scenario->next_feature_deadline_us;
    xSemaphoreGive(scenario->lock);
}

uint64_t sim_scenario_next_feature_deadline_us(sim_scenario_t *scenario)
{
    uint64_t deadline = 0U;
    if (scenario != NULL &&
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        deadline = scenario->next_feature_deadline_us;
        xSemaphoreGive(scenario->lock);
    }
    return deadline;
}

static sim_grant_permission_t feature_tx_permitted_locked(const sim_scenario_t *scenario,
                                                          uint32_t now_ms,
                                                          uint16_t frame_len)
{
    if ((scenario->value.state != SIM_STATE_EMERGENCY &&
         scenario->value.state != SIM_STATE_WATCH) ||
        scenario->value.mode == SIM_MODE_AUTONOMOUS) {
        return SIM_GRANT_ALLOW;
    }
    if (scenario->value.grant_id == 0U) return SIM_GRANT_DENY_NO_GRANT;
    if ((int32_t)(now_ms - scenario->value.grant_deadline_ms) >= 0)
        return SIM_GRANT_DENY_EXPIRED;
    if (scenario->value.grant_remaining == 0U) return SIM_GRANT_DENY_PACKETS;
    if (scenario->value.grant_v2 && frame_len > scenario->value.grant_bytes_remaining)
        return SIM_GRANT_DENY_BYTES;
    if (scenario->value.grant_v2 && scenario->value.grant_max_rate_x100 != 0U &&
        scenario->last_grant_send_us != 0U) {
        const uint64_t minimum_gap_us =
            100000000ULL / scenario->value.grant_max_rate_x100;
        if (((uint64_t)now_ms * 1000ULL) - scenario->last_grant_send_us <
            minimum_gap_us) return SIM_GRANT_DENY_RATE;
    }
    return SIM_GRANT_ALLOW;
}

static uint32_t base_period_ms(sim_operational_state_t state)
{
    return state == SIM_STATE_RECOVERY ? 500U : 1000U;
}

static sim_feature_authorization_t authorization_locked(
    const sim_scenario_t *scenario, uint32_t now_ms, uint16_t frame_len,
    sim_grant_permission_t *denial)
{
    if (denial != NULL) *denial = SIM_GRANT_DENY_RATE;
    if (scenario->value.mode == SIM_MODE_AUTONOMOUS) {
        if (denial != NULL) *denial = SIM_GRANT_ALLOW;
        return SIM_FEATURE_AUTH_AUTONOMOUS;
    }
    if (scenario->value.state == SIM_STATE_WATCH &&
        !scenario->watch_evidence_used) {
        if (denial != NULL) *denial = SIM_GRANT_ALLOW;
        return SIM_FEATURE_AUTH_WATCH_EVIDENCE;
    }
    if (scenario->value.state == SIM_STATE_WATCH ||
        scenario->value.state == SIM_STATE_EMERGENCY) {
        const sim_grant_permission_t grant =
            feature_tx_permitted_locked(scenario, now_ms, frame_len);
        if (grant == SIM_GRANT_ALLOW && scenario->value.grant_id != 0U) {
            if (denial != NULL) *denial = SIM_GRANT_ALLOW;
            return SIM_FEATURE_AUTH_GRANT;
        }
        if (denial != NULL) *denial = grant;
    }
    const uint64_t now_us = (uint64_t)now_ms * 1000ULL;
    const uint64_t minimum_gap_us =
        (uint64_t)base_period_ms(scenario->value.state) * 1000ULL;
    if (!scenario->base_send_recorded ||
        now_us - scenario->last_base_send_us >= minimum_gap_us) {
        if (denial != NULL) *denial = SIM_GRANT_ALLOW;
        return scenario->value.state == SIM_STATE_WATCH ||
                       scenario->value.state == SIM_STATE_EMERGENCY
                   ? SIM_FEATURE_AUTH_FALLBACK
                   : SIM_FEATURE_AUTH_BASE;
    }
    return SIM_FEATURE_AUTH_DENIED;
}

sim_feature_authorization_t sim_scenario_preview_authorization(
    sim_scenario_t *scenario, uint32_t now_ms, uint16_t frame_len,
    sim_grant_permission_t *denial)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        if (denial != NULL) *denial = SIM_GRANT_DENY_NO_GRANT;
        return SIM_FEATURE_AUTH_DENIED;
    }
    const sim_feature_authorization_t result =
        authorization_locked(scenario, now_ms, frame_len, denial);
    xSemaphoreGive(scenario->lock);
    return result;
}

sim_feature_authorization_t sim_scenario_consume_authorization(
    sim_scenario_t *scenario, uint32_t now_ms, uint16_t frame_len,
    sim_feature_authorization_t expected, sim_grant_permission_t *denial)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        if (denial != NULL) *denial = SIM_GRANT_DENY_NO_GRANT;
        return SIM_FEATURE_AUTH_DENIED;
    }
    const sim_feature_authorization_t result =
        authorization_locked(scenario, now_ms, frame_len, denial);
    if (result != expected ||
        (result == SIM_FEATURE_AUTH_DENIED)) {
        xSemaphoreGive(scenario->lock);
        return SIM_FEATURE_AUTH_DENIED;
    }
    if (result == SIM_FEATURE_AUTH_GRANT) {
        scenario->value.grant_remaining--;
        if (scenario->value.grant_v2) {
            scenario->value.grant_bytes_remaining -= frame_len;
        }
        scenario->last_grant_send_us = (uint64_t)now_ms * 1000ULL;
    } else if (result == SIM_FEATURE_AUTH_WATCH_EVIDENCE) {
        scenario->watch_evidence_used = true;
        scenario->last_base_send_us = (uint64_t)now_ms * 1000ULL;
        scenario->base_send_recorded = true;
    } else if (result == SIM_FEATURE_AUTH_BASE ||
               result == SIM_FEATURE_AUTH_FALLBACK) {
        scenario->last_base_send_us = (uint64_t)now_ms * 1000ULL;
        scenario->base_send_recorded = true;
    }
    xSemaphoreGive(scenario->lock);
    return result;
}

void sim_scenario_refund_authorization(
    sim_scenario_t *scenario, uint16_t frame_len,
    sim_feature_authorization_t authorization)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    if (authorization == SIM_FEATURE_AUTH_GRANT) {
        if (scenario->value.grant_remaining < UINT32_MAX)
            scenario->value.grant_remaining++;
        if (scenario->value.grant_v2 &&
            UINT32_MAX - scenario->value.grant_bytes_remaining >= frame_len)
            scenario->value.grant_bytes_remaining += frame_len;
        scenario->last_grant_send_us = 0U;
    } else if (authorization == SIM_FEATURE_AUTH_WATCH_EVIDENCE) {
        scenario->watch_evidence_used = false;
        scenario->last_base_send_us = 0U;
        scenario->base_send_recorded = false;
    } else if (authorization == SIM_FEATURE_AUTH_BASE ||
               authorization == SIM_FEATURE_AUTH_FALLBACK) {
        scenario->last_base_send_us = 0U;
        scenario->base_send_recorded = false;
    }
    xSemaphoreGive(scenario->lock);
}

sim_grant_permission_t sim_scenario_feature_tx_permitted(sim_scenario_t *scenario,
                                                          uint32_t now_ms,
                                                          uint16_t frame_len)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return SIM_GRANT_DENY_NO_GRANT;
    }
    const sim_grant_permission_t allowed =
        feature_tx_permitted_locked(scenario, now_ms, frame_len);
    xSemaphoreGive(scenario->lock);
    return allowed;
}

sim_grant_permission_t sim_scenario_consume_send_permission(sim_scenario_t *scenario,
                                                             uint32_t now_ms,
                                                             uint16_t frame_len)
{
    if (scenario == NULL || xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return SIM_GRANT_DENY_NO_GRANT;
    }
    const sim_grant_permission_t allowed =
        feature_tx_permitted_locked(scenario, now_ms, frame_len);
    if (allowed == SIM_GRANT_ALLOW && scenario->value.state == SIM_STATE_EMERGENCY &&
        scenario->config.emergency_requires_grant &&
        scenario->value.mode != SIM_MODE_AUTONOMOUS) {
        scenario->value.grant_remaining--;
        if (scenario->value.grant_v2) {
            scenario->value.grant_bytes_remaining -= frame_len;
            scenario->last_grant_send_us = (uint64_t)now_ms * 1000ULL;
        }
    }
    xSemaphoreGive(scenario->lock);
    return allowed;
}

static bool bootstrap_available_locked(const sim_scenario_t *scenario,
                                       uint32_t now_ms)
{
    if (scenario->value.state != SIM_STATE_EMERGENCY ||
        !scenario->config.emergency_requires_grant ||
        scenario->value.mode == SIM_MODE_AUTONOMOUS ||
        scenario->value.bootstrap_remaining == 0U ||
        scenario->value.bootstrap_deadline_ms == 0U ||
        (int32_t)(now_ms - scenario->value.bootstrap_deadline_ms) >= 0) {
        return false;
    }
    if (scenario->last_bootstrap_send_us != 0U) {
        const uint64_t minimum_gap_us =
            100000000ULL / scenario->config.bootstrap_rate_cap_x100;
        if (((uint64_t)now_ms * 1000ULL) -
                scenario->last_bootstrap_send_us < minimum_gap_us) {
            return false;
        }
    }
    return true;
}

bool sim_scenario_bootstrap_available(sim_scenario_t *scenario, uint32_t now_ms)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return false;
    }
    const bool available = bootstrap_available_locked(scenario, now_ms);
    xSemaphoreGive(scenario->lock);
    return available;
}

sim_grant_permission_t sim_scenario_consume_bootstrap(sim_scenario_t *scenario,
                                                       uint32_t now_ms)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return SIM_GRANT_DENY_NO_GRANT;
    }
    if (!bootstrap_available_locked(scenario, now_ms)) {
        xSemaphoreGive(scenario->lock);
        return SIM_GRANT_DENY_NO_GRANT;
    }
    scenario->value.bootstrap_remaining--;
    scenario->value.bootstrap_used++;
    scenario->last_bootstrap_send_us = (uint64_t)now_ms * 1000ULL;
    scenario->last_base_send_us = (uint64_t)now_ms * 1000ULL;
    scenario->base_send_recorded = true;
    xSemaphoreGive(scenario->lock);
    return SIM_GRANT_ALLOW;
}

void sim_scenario_refund_send_permission(sim_scenario_t *scenario,
                                         uint16_t frame_len, bool bootstrap)
{
    if (scenario == NULL ||
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    if (bootstrap) {
        if (scenario->value.bootstrap_remaining <
            scenario->config.bootstrap_max_packets) {
            scenario->value.bootstrap_remaining++;
        }
        if (scenario->value.bootstrap_used > 0U) {
            scenario->value.bootstrap_used--;
        }
        scenario->last_bootstrap_send_us = 0U;
        scenario->last_base_send_us = 0U;
        scenario->base_send_recorded = false;
    } else if (scenario->value.state == SIM_STATE_EMERGENCY &&
               scenario->config.emergency_requires_grant &&
               scenario->value.mode != SIM_MODE_AUTONOMOUS) {
        if (scenario->value.grant_remaining < UINT32_MAX) {
            scenario->value.grant_remaining++;
        }
        if (scenario->value.grant_v2 &&
            UINT32_MAX - scenario->value.grant_bytes_remaining >= frame_len) {
            scenario->value.grant_bytes_remaining += frame_len;
        }
        scenario->last_grant_send_us = 0U;
    }
    xSemaphoreGive(scenario->lock);
}

void sim_scenario_set_link(sim_scenario_t *scenario, sim_link_state_t link)
{
    /* Wi-Fi event handler gọi API này nên tuyệt đối không chờ mutex. */
    if (scenario != NULL && xSemaphoreTake(scenario->lock, 0) == pdTRUE) {
        scenario->value.link = link;
        xSemaphoreGive(scenario->lock);
    }
}

void sim_scenario_snapshot(sim_scenario_t *scenario, sim_scenario_snapshot_t *snapshot)
{
    if (scenario != NULL && snapshot != NULL &&
        xSemaphoreTake(scenario->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        *snapshot = scenario->value;
        xSemaphoreGive(scenario->lock);
    }
}

const char *sim_state_name(sim_operational_state_t state)
{
    static const char *const names[] = {
        "boot", "warmup", "normal", "watch", "emergency", "recovery"};
    return state <= SIM_STATE_RECOVERY ? names[state] : "invalid";
}

const char *sim_profile_name(sim_profile_t profile)
{
    static const char *const names[] = {
        "quiet", "watch", "emergency", "zone_spread", "static_obstruction",
        "baseline_drift", "noisy_sensor", "recovery", "manual"};
    return profile < SIM_PROFILE_COUNT ? names[profile] : "invalid";
}

const char *sim_mode_name(sim_control_mode_t mode)
{
    static const char *const names[] = {"autonomous", "controlled", "hybrid"};
    return mode <= SIM_MODE_HYBRID ? names[mode] : "invalid";
}

bool sim_profile_parse(const char *text, sim_profile_t *profile)
{
    if (text == NULL || profile == NULL) return false;
    for (int i = 0; i < SIM_PROFILE_COUNT; ++i) {
        if (strcasecmp(text, sim_profile_name((sim_profile_t)i)) == 0) {
            *profile = (sim_profile_t)i;
            return true;
        }
    }
    return false;
}

bool sim_state_parse(const char *text, sim_operational_state_t *state)
{
    if (text == NULL || state == NULL) return false;
    for (int i = SIM_STATE_NORMAL; i <= SIM_STATE_RECOVERY; ++i) {
        if (strcasecmp(text, sim_state_name((sim_operational_state_t)i)) == 0) {
            *state = (sim_operational_state_t)i;
            return true;
        }
    }
    return false;
}

bool sim_mode_parse(const char *text, sim_control_mode_t *mode)
{
    if (text == NULL || mode == NULL) return false;
    for (int i = 0; i <= SIM_MODE_HYBRID; ++i) {
        if (strcasecmp(text, sim_mode_name((sim_control_mode_t)i)) == 0) {
            *mode = (sim_control_mode_t)i;
            return true;
        }
    }
    return false;
}
