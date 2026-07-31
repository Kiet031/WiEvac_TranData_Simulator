/*
 * Mục đích: UDP control receiver V1, replay defense và discovery scheduling.
 * Trách nhiệm: validate/authenticate trước side effect, duplicate re-ACK.
 * Không được gửi feature, ghi NVS theo command hoặc block Wi-Fi callback.
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "sim_config.h"
#include "sim_generator_control.h"
#include "sim_health.h"
#include "sim_scenario.h"
#include "sim_transport.h"

/** @brief Opaque control context; receiver task là owner của replay state. */
typedef struct sim_control sim_control_t;

/**
 * @brief Khởi tạo control/discovery tasks và bind UDP control port.
 *
 * Generator command đi qua mailbox bounded do scheduler sở hữu. Hàm init cấp
 * phát bounded resources một lần; receiver có thể block ở recvfrom timeout.
 */
esp_err_t sim_control_start(sim_control_t **control, const sim_config_t *config,
                            const uint8_t device_uid[6], uint32_t node_boot_id,
                            sim_scenario_t *scenario,
                            sim_generator_control_t *generator_control,
                            sim_transport_t *transport, sim_health_t *health);
