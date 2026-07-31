/*
 * Mục đích: tập trung các enum dùng xuyên suốt simulator.
 * Trách nhiệm: giữ giá trị wire ổn định giữa scenario, control và telemetry.
 * Không được chứa state mutable hoặc thực hiện I/O.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/** @brief Profile feature tổng hợp; mọi API dùng enum này đều không block. */
typedef enum {
    SIM_PROFILE_QUIET_BASELINE = 0,
    SIM_PROFILE_LOCAL_WATCH = 1,
    SIM_PROFILE_EMERGENCY_HOTSPOT = 2,
    SIM_PROFILE_ZONE_SPREAD = 3,
    SIM_PROFILE_STATIC_OBSTRUCTION = 4,
    SIM_PROFILE_BASELINE_DRIFT = 5,
    SIM_PROFILE_NOISY_SENSOR = 6,
    SIM_PROFILE_RECOVERY_RAMP = 7,
    SIM_PROFILE_MANUAL = 8,
    SIM_PROFILE_COUNT
} sim_profile_t;

/** @brief Trạng thái hoạt động của node; BOOT/WARMUP chỉ hạ tầng init được đặt. */
typedef enum {
    SIM_STATE_BOOT = 0,
    SIM_STATE_WARMUP = 1,
    SIM_STATE_NORMAL = 2,
    SIM_STATE_WATCH = 3,
    SIM_STATE_EMERGENCY = 4,
    SIM_STATE_RECOVERY = 5,
    SIM_STATE_COUNT
} sim_operational_state_t;

/** @brief Trạng thái kết nối độc lập với trạng thái hoạt động. */
typedef enum {
    SIM_LINK_CONNECTING = 0,
    SIM_LINK_HEALTHY = 1,
    SIM_LINK_DEGRADED = 2,
    SIM_LINK_DISCONNECTED = 3,
    SIM_LINK_COUNT
} sim_link_state_t;

/** @brief Quyền điều khiển timeline và cadence của node. */
typedef enum {
    SIM_MODE_AUTONOMOUS = 0,
    SIM_MODE_PI_CONTROLLED = 1,
    SIM_MODE_HYBRID = 2
} sim_control_mode_t;

/** @brief Loại board gửi trong telemetry; giữ wire value 2 từ contract cũ. */
typedef enum {
    SIM_DEVICE_ESP32_S3 = 2
} sim_device_type_t;

/** @brief Cấu hình fault tầng ứng dụng; không đại diện collision RF. */
typedef struct {
    uint8_t loss_percent;
    uint8_t duplicate_percent;
    uint8_t reorder_percent;
    uint8_t burst_loss_length;
    uint16_t jitter_min_ms;
    uint16_t jitter_max_ms;
    uint32_t pause_until_ms;
    uint32_t seed;
    bool force_disconnect;
    bool expire_controller_lease;
} sim_fault_config_t;
