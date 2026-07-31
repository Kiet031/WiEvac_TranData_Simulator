/*
 * Mục đích: triển khai generator feature tổng hợp xác định được bằng seed.
 * Trách nhiệm: profile/ramp/noise/drift/burst đều bounded và hữu hạn.
 * Không được diễn giải output như số người thật hoặc chạy lại CSI/DSP.
 */
#include "sim_generator.h"

#include <math.h>
#include <string.h>

static float clampf(float value, float minimum, float maximum)
{
    return fminf(maximum, fmaxf(minimum, value));
}

static uint32_t prng_next(sim_generator_t *generator)
{
    uint32_t x = generator->prng_state;
    if (x == 0U) {
        x = 0x6D2B79F5U;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    generator->prng_state = x;
    return x;
}

static float symmetric_noise(sim_generator_t *generator)
{
    const float unit = (float)(prng_next(generator) & 0x00FFFFFFU) / 16777215.0f;
    return (unit * 2.0f) - 1.0f;
}

static float smoothstep(float value)
{
    const float x = clampf(value, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

static float interpolate(float from, float to, float t)
{
    return from + ((to - from) * smoothstep(t));
}

sim_profile_config_t sim_generator_profile_defaults(const sim_config_t *config,
                                                    sim_profile_t profile)
{
    sim_profile_config_t value = {
        .baseline_delta = config->baseline_delta,
        .baseline_std = config->baseline_std,
        .baseline_sad = config->baseline_sad,
        .target_delta = config->baseline_delta,
        .target_std = config->baseline_std,
        .target_sad = config->baseline_sad,
        .noise = config->default_noise,
        .min_delta = 0.0f,
        .min_std = 0.0f,
        .min_sad = 0.0f,
        .max_delta = config->max_delta,
        .max_std = config->max_std,
        .max_sad = config->max_sad,
        .warmup_ms = config->profile_warmup_ms,
        .start_delay_ms = config->profile_start_delay_ms,
        .ramp_up_ms = config->default_ramp_ms,
        .hold_ms = config->profile_hold_ms,
        .ramp_down_ms = config->profile_ramp_down_ms,
        .duration_ms = config->profile_duration_ms,
        .seed = config->scenario_seed ^ ((uint32_t)profile * 0x9E3779B9U),
        .shock = false,
    };

    switch (profile) {
    case SIM_PROFILE_LOCAL_WATCH:
        value.target_delta *= 3.0f;
        value.target_std *= 4.0f;
        value.target_sad *= 4.0f;
        break;
    case SIM_PROFILE_EMERGENCY_HOTSPOT:
        value.target_delta *= 8.0f;
        value.target_std *= 10.0f;
        value.target_sad *= 12.0f;
        value.noise *= 4.0f;
        value.shock = true;
        break;
    case SIM_PROFILE_ZONE_SPREAD:
        value.start_delay_ms = config->zone_spread_delay_ms;
        value.target_delta *= 5.0f;
        value.target_std *= 6.0f;
        value.target_sad *= 7.0f;
        break;
    case SIM_PROFILE_STATIC_OBSTRUCTION:
        value.target_delta *= 6.0f;
        value.target_std *= 1.4f;
        value.target_sad *= 0.7f;
        break;
    case SIM_PROFILE_BASELINE_DRIFT:
        value.target_delta *= 1.4f;
        value.target_std *= 1.2f;
        value.target_sad *= 1.2f;
        value.ramp_up_ms = 60000U;
        break;
    case SIM_PROFILE_NOISY_SENSOR:
        value.target_delta *= 1.8f;
        value.target_std *= 5.0f;
        value.target_sad *= 5.0f;
        value.noise *= 8.0f;
        break;
    case SIM_PROFILE_RECOVERY_RAMP:
        value.target_delta = value.baseline_delta;
        value.target_std = value.baseline_std;
        value.target_sad = value.baseline_sad;
        break;
    case SIM_PROFILE_MANUAL:
    case SIM_PROFILE_QUIET_BASELINE:
    default:
        break;
    }
    value.target_delta = clampf(value.target_delta, value.min_delta, value.max_delta);
    value.target_std = clampf(value.target_std, value.min_std, value.max_std);
    value.target_sad = clampf(value.target_sad, value.min_sad, value.max_sad);
    return value;
}

esp_err_t sim_generator_init(sim_generator_t *generator, const sim_config_t *config,
                             sim_profile_t profile, uint32_t now_ms)
{
    if (generator == NULL || config == NULL || profile >= SIM_PROFILE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(generator, 0, sizeof(*generator));
    generator->profile = profile;
    generator->params = sim_generator_profile_defaults(config, profile);
    generator->prng_state = generator->params.seed;
    generator->profile_started_ms = now_ms;
    generator->start_delta = generator->params.baseline_delta;
    generator->start_std = generator->params.baseline_std;
    generator->start_sad = generator->params.baseline_sad;
    generator->current_delta = generator->start_delta;
    generator->current_std = generator->start_std;
    generator->current_sad = generator->start_sad;
    generator->initialized = true;
    return ESP_OK;
}

esp_err_t sim_generator_set_profile(sim_generator_t *generator, sim_profile_t profile,
                                    uint32_t now_ms)
{
    if (generator == NULL || !generator->initialized || profile >= SIM_PROFILE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    const sim_profile_config_t old = generator->params;
    generator->profile = profile;
    /* Giữ clamp/baseline cấu hình cũ, chỉ thay hành vi profile tương đối. */
    sim_config_t minimal = {
        .baseline_delta = old.baseline_delta,
        .baseline_std = old.baseline_std,
        .baseline_sad = old.baseline_sad,
        .max_delta = old.max_delta,
        .max_std = old.max_std,
        .max_sad = old.max_sad,
        .default_noise = old.noise,
        .default_ramp_ms = old.ramp_up_ms,
        .profile_warmup_ms = old.warmup_ms,
        .profile_start_delay_ms = old.start_delay_ms,
        .profile_hold_ms = old.hold_ms,
        .profile_ramp_down_ms = old.ramp_down_ms,
        .profile_duration_ms = old.duration_ms,
        .zone_spread_delay_ms = old.start_delay_ms,
        .scenario_seed = old.seed,
    };
    generator->params = sim_generator_profile_defaults(&minimal, profile);
    generator->start_delta = generator->current_delta;
    generator->start_std = generator->current_std;
    generator->start_sad = generator->current_sad;
    generator->profile_started_ms = now_ms;
    generator->prng_state = generator->params.seed;
    return ESP_OK;
}

esp_err_t sim_generator_set_params(sim_generator_t *generator, sim_profile_t profile,
                                   const sim_profile_config_t *params,
                                   uint32_t now_ms)
{
    if (generator == NULL || !sim_generator_params_valid(profile, params)) {
        return ESP_ERR_INVALID_ARG;
    }
    generator->profile = profile;
    generator->start_delta = generator->current_delta;
    generator->start_std = generator->current_std;
    generator->start_sad = generator->current_sad;
    generator->params = *params;
    generator->params.target_delta =
        clampf(params->target_delta, params->min_delta, params->max_delta);
    generator->params.target_std =
        clampf(params->target_std, params->min_std, params->max_std);
    generator->params.target_sad =
        clampf(params->target_sad, params->min_sad, params->max_sad);
    generator->profile_started_ms = now_ms;
    generator->prng_state = params->seed;
    generator->drift_delta = 0.0f;
    generator->drift_std = 0.0f;
    generator->drift_sad = 0.0f;
    return ESP_OK;
}

bool sim_generator_params_valid(sim_profile_t profile,
                                const sim_profile_config_t *params)
{
    if (params == NULL || profile >= SIM_PROFILE_COUNT ||
        !isfinite(params->baseline_delta) || !isfinite(params->baseline_std) ||
        !isfinite(params->baseline_sad) || !isfinite(params->target_delta) ||
        !isfinite(params->target_std) || !isfinite(params->target_sad) ||
        !isfinite(params->noise) || !isfinite(params->min_delta) ||
        !isfinite(params->min_std) || !isfinite(params->min_sad) ||
        !isfinite(params->max_delta) || !isfinite(params->max_std) ||
        !isfinite(params->max_sad) || params->noise < 0.0f ||
        params->min_delta > params->max_delta ||
        params->min_std > params->max_std ||
        params->min_sad > params->max_sad ||
        params->baseline_delta < params->min_delta ||
        params->baseline_delta > params->max_delta ||
        params->baseline_std < params->min_std ||
        params->baseline_std > params->max_std ||
        params->baseline_sad < params->min_sad ||
        params->baseline_sad > params->max_sad ||
        params->warmup_ms > 3600000U ||
        params->start_delay_ms > 3600000U ||
        params->ramp_up_ms > 3600000U || params->hold_ms > 3600000U ||
        params->ramp_down_ms > 3600000U ||
        params->duration_ms > 3600000U || params->seed == 0U) {
        return false;
    }
    return true;
}

esp_err_t sim_generator_set_manual_targets(sim_generator_t *generator, float delta,
                                           float std_dev, float sad, uint32_t now_ms)
{
    if (generator == NULL || !isfinite(delta) || !isfinite(std_dev) ||
        !isfinite(sad)) {
        return ESP_ERR_INVALID_ARG;
    }
    generator->profile = SIM_PROFILE_MANUAL;
    generator->start_delta = generator->current_delta;
    generator->start_std = generator->current_std;
    generator->start_sad = generator->current_sad;
    generator->params.target_delta =
        clampf(delta, generator->params.min_delta, generator->params.max_delta);
    generator->params.target_std =
        clampf(std_dev, generator->params.min_std, generator->params.max_std);
    generator->params.target_sad =
        clampf(sad, generator->params.min_sad, generator->params.max_sad);
    generator->profile_started_ms = now_ms;
    return ESP_OK;
}

esp_err_t sim_generator_set_noise(sim_generator_t *generator, float noise)
{
    if (generator == NULL || !isfinite(noise) || noise < 0.0f) {
        return ESP_ERR_INVALID_ARG;
    }
    generator->params.noise = clampf(noise, 0.0f, generator->params.max_delta);
    return ESP_OK;
}

void sim_generator_set_ramp(sim_generator_t *generator, uint32_t duration_ms)
{
    if (generator != NULL) {
        generator->params.ramp_up_ms = duration_ms;
    }
}

esp_err_t sim_generator_generate(sim_generator_t *generator, uint8_t node_id,
                                 uint32_t now_ms, csi_feature_packet_t *packet)
{
    if (generator == NULL || packet == NULL || !generator->initialized ||
        node_id > 254U) {
        return ESP_ERR_INVALID_ARG;
    }
    const sim_profile_config_t *p = &generator->params;
    const uint32_t elapsed = now_ms - generator->profile_started_ms;
    const uint32_t activation_delay = p->warmup_ms + p->start_delay_ms;
    const uint32_t active_elapsed =
        elapsed > activation_delay ? elapsed - activation_delay : 0U;
    float progress;
    if (elapsed < activation_delay) {
        progress = 0.0f;
    } else if (p->shock || p->ramp_up_ms == 0U) {
        progress = 1.0f;
    } else {
        progress = (float)active_elapsed / (float)p->ramp_up_ms;
    }
    const uint32_t down_start =
        p->duration_ms > 0U
            ? p->duration_ms
            : (p->shock ? 0U : p->ramp_up_ms) + p->hold_ms;
    if (active_elapsed >= down_start && p->ramp_down_ms > 0U) {
        const uint32_t down_elapsed = active_elapsed - down_start;
        progress = 1.0f - ((float)down_elapsed / (float)p->ramp_down_ms);
    }
    progress = clampf(progress, 0.0f, 1.0f);

    float target_delta = p->target_delta;
    float target_std = p->target_std;
    float target_sad = p->target_sad;
    if (generator->profile == SIM_PROFILE_BASELINE_DRIFT) {
        generator->drift_delta =
            clampf(generator->drift_delta + symmetric_noise(generator) * p->noise * 0.05f,
                   -p->noise * 5.0f, p->noise * 5.0f);
        generator->drift_std =
            clampf(generator->drift_std + symmetric_noise(generator) * p->noise * 0.02f,
                   -p->noise * 2.0f, p->noise * 2.0f);
        generator->drift_sad =
            clampf(generator->drift_sad + symmetric_noise(generator) * p->noise * 0.02f,
                   -p->noise * 2.0f, p->noise * 2.0f);
        target_delta += generator->drift_delta;
        target_std += generator->drift_std;
        target_sad += generator->drift_sad;
    }

    const float burst =
        (generator->profile == SIM_PROFILE_EMERGENCY_HOTSPOT ||
         generator->profile == SIM_PROFILE_NOISY_SENSOR) &&
                ((prng_next(generator) % 20U) == 0U)
            ? 3.0f
            : 1.0f;
    generator->current_delta = clampf(
        interpolate(generator->start_delta, target_delta, progress) +
            symmetric_noise(generator) * p->noise * burst,
        p->min_delta, p->max_delta);
    generator->current_std = clampf(
        interpolate(generator->start_std, target_std, progress) +
            symmetric_noise(generator) * p->noise * burst,
        p->min_std, p->max_std);
    generator->current_sad = clampf(
        interpolate(generator->start_sad, target_sad, progress) +
            symmetric_noise(generator) * p->noise * burst,
        p->min_sad, p->max_sad);

    packet->node_id = node_id;
    packet->delta_amp = generator->current_delta;
    packet->std_dev = generator->current_std;
    packet->sad_value = generator->current_sad;
    packet->timestamp = now_ms;
    return sim_packet_is_valid(packet) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

void sim_generator_reset(sim_generator_t *generator, uint32_t now_ms)
{
    if (generator == NULL) {
        return;
    }
    generator->prng_state = generator->params.seed;
    generator->profile_started_ms = now_ms;
    generator->current_delta = generator->params.baseline_delta;
    generator->current_std = generator->params.baseline_std;
    generator->current_sad = generator->params.baseline_sad;
    generator->start_delta = generator->current_delta;
    generator->start_std = generator->current_std;
    generator->start_sad = generator->current_sad;
    generator->drift_delta = 0.0f;
    generator->drift_std = 0.0f;
    generator->drift_sad = 0.0f;
}
