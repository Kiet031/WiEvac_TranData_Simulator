/*
 * Mục đích: mailbox bounded để scheduler là task duy nhất ghi generator.
 * Trách nhiệm: validate/enqueue thay đổi từ control/UART và apply ngoài feature generation.
 * Không được block producer, gọi network hoặc cấp phát theo từng command.
 */
#pragma once

#include "esp_err.h"
#include "sim_generator.h"

typedef struct sim_generator_control sim_generator_control_t;

esp_err_t sim_generator_control_init(sim_generator_control_t **control);
esp_err_t sim_generator_control_enqueue_params(
    sim_generator_control_t *control, sim_profile_t profile,
    const sim_profile_config_t *params, uint32_t requested_at_ms);
esp_err_t sim_generator_control_enqueue_manual(
    sim_generator_control_t *control, float delta, float std_dev, float sad,
    uint32_t requested_at_ms);
esp_err_t sim_generator_control_enqueue_noise(
    sim_generator_control_t *control, float noise);
esp_err_t sim_generator_control_enqueue_reset(
    sim_generator_control_t *control, uint32_t requested_at_ms);

/**
 * Scheduler gọi trước khi generate; xử lý tối đa toàn bộ queue bounded 4 phần tử.
 * Không giữ mutex trong lúc gọi API generator.
 */
void sim_generator_control_apply_pending(sim_generator_control_t *control,
                                         sim_generator_t *generator);
