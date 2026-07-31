/*
 * Mục đích: CLI UART bounded để thử simulator khi chưa có Pi controller V1.
 * Trách nhiệm: validate text rồi gọi API state/generator/transport.
 * Không được dùng buffer không giới hạn, ghi credential hoặc log từng feature.
 */
#pragma once

#include "esp_err.h"
#include "sim_config.h"
#include "sim_generator_control.h"
#include "sim_health.h"
#include "sim_scenario.h"
#include "sim_transport.h"

/**
 * @brief Start CLI task với bộ tích lũy dòng 160 byte.
 *
 * USB Serial/JTAG có thể trả từng mảnh ký tự; task echo đầu vào, bỏ escape ANSI
 * và chỉ thực thi lệnh sau CR/LF.
 */
esp_err_t sim_uart_start(sim_config_t *config, sim_scenario_t *scenario,
                         sim_generator_control_t *generator_control,
                         sim_transport_t *transport, sim_health_t *health);
