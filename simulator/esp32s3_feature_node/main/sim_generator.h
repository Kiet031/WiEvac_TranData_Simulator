/*
 * Mục đích: sinh trực tiếp ba feature cuối bằng PRNG xác định.
 * Trách nhiệm: ramp, bounded noise, drift và clamp; không giả raw CSI/DSP.
 * Không được gọi network, NVS, malloc theo mẫu hoặc block.
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "sim_config.h"
#include "sim_packet.h"
#include "sim_types.h"

/** @brief Tham số đầy đủ của một profile tổng hợp; generator task sở hữu. */
typedef struct {
    float baseline_delta;
    float baseline_std;
    float baseline_sad;
    float target_delta;
    float target_std;
    float target_sad;
    float noise;
    float min_delta;
    float min_std;
    float min_sad;
    float max_delta;
    float max_std;
    float max_sad;
    uint32_t warmup_ms;
    uint32_t start_delay_ms;
    uint32_t ramp_up_ms;
    uint32_t hold_ms;
    uint32_t ramp_down_ms;
    uint32_t duration_ms;
    uint32_t seed;
    bool shock;
} sim_profile_config_t;

/** @brief State generator có bộ nhớ cố định; chỉ generator task ghi sau init. */
typedef struct {
    sim_profile_t profile;
    sim_profile_config_t params;
    uint32_t prng_state;
    uint32_t profile_started_ms;
    float start_delta;
    float start_std;
    float start_sad;
    float current_delta;
    float current_std;
    float current_sad;
    float drift_delta;
    float drift_std;
    float drift_sad;
    bool initialized;
} sim_generator_t;

/** @brief Khởi tạo generator từ cấu hình; caller sở hữu context, không block. */
esp_err_t sim_generator_init(sim_generator_t *generator, const sim_config_t *config,
                             sim_profile_t profile, uint32_t now_ms);

/** @brief Chuyển profile và bắt đầu ramp từ giá trị hiện tại; không block. */
esp_err_t sim_generator_set_profile(sim_generator_t *generator, sim_profile_t profile,
                                    uint32_t now_ms);

/**
 * @brief Áp cấu hình profile đầy đủ từ control sau khi validate.
 *
 * Scheduler sở hữu generator; hàm không block và không cấp phát.
 */
esp_err_t sim_generator_set_params(sim_generator_t *generator, sim_profile_t profile,
                                   const sim_profile_config_t *params,
                                   uint32_t now_ms);

/** @brief Validate profile params mà không thay state; dùng trước khi enqueue control. */
bool sim_generator_params_valid(sim_profile_t profile,
                                const sim_profile_config_t *params);

/** @brief Đặt target MANUAL; reject NaN/Inf, không block. */
esp_err_t sim_generator_set_manual_targets(sim_generator_t *generator, float delta,
                                           float std_dev, float sad, uint32_t now_ms);

/** @brief Đặt biên độ noise hữu hạn không âm; không block. */
esp_err_t sim_generator_set_noise(sim_generator_t *generator, float noise);

/** @brief Đặt thời gian ramp của profile hiện tại; không block. */
void sim_generator_set_ramp(sim_generator_t *generator, uint32_t duration_ms);

/** @brief Sinh một packet mới với timestamp caller cung cấp; không block/malloc. */
esp_err_t sim_generator_generate(sim_generator_t *generator, uint8_t node_id,
                                 uint32_t now_ms, csi_feature_packet_t *packet);

/** @brief Reset PRNG/timeline để cùng seed cho cùng chuỗi; không block. */
void sim_generator_reset(sim_generator_t *generator, uint32_t now_ms);

/** @brief Lấy cấu hình mặc định của profile; hàm thuần, không block. */
sim_profile_config_t sim_generator_profile_defaults(const sim_config_t *config,
                                                    sim_profile_t profile);
