/*
 * Mục đích: state machine, cadence, lease, emergency latch và grant.
 * Trách nhiệm: quyết định khi nào tạo/gửi feature; độc lập link state.
 * Không được gọi socket, NVS hoặc sinh feature.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sim_config.h"
#include "sim_types.h"

/** @brief Snapshot state an toàn để health/UART đọc; copy dưới mutex ngắn. */
typedef struct {
    sim_operational_state_t state;
    sim_link_state_t link;
    sim_control_mode_t mode;
    sim_profile_t profile;
    bool running;
    bool emergency_latched;
    uint16_t desired_rate_hz;
    uint32_t state_since_ms;
    uint32_t controller_boot_id;
    uint32_t last_command_sequence;
    uint32_t last_command_ms;
    uint32_t lease_deadline_ms;
    uint32_t grant_id;
    uint32_t grant_deadline_ms;
    uint32_t grant_remaining;
    uint32_t grant_bytes_remaining;
    uint16_t grant_max_rate_x100;
    bool grant_v2;
    uint32_t emergency_epoch;
    uint32_t bootstrap_deadline_ms;
    uint8_t bootstrap_remaining;
    uint8_t bootstrap_used;
} sim_scenario_snapshot_t;

typedef enum {
    SIM_GRANT_ALLOW = 0,
    SIM_GRANT_DENY_NO_GRANT,
    SIM_GRANT_DENY_EXPIRED,
    SIM_GRANT_DENY_PACKETS,
    SIM_GRANT_DENY_BYTES,
    SIM_GRANT_DENY_RATE,
} sim_grant_permission_t;

typedef enum {
    SIM_FEATURE_AUTH_DENIED = 0,
    SIM_FEATURE_AUTH_AUTONOMOUS,
    SIM_FEATURE_AUTH_BASE,
    SIM_FEATURE_AUTH_WATCH_EVIDENCE,
    SIM_FEATURE_AUTH_FALLBACK,
    SIM_FEATURE_AUTH_GRANT,
    SIM_FEATURE_AUTH_BOOTSTRAP,
} sim_feature_authorization_t;

/** @brief Opaque state scenario; API dùng mutex, block tối đa thời gian critical section ngắn. */
typedef struct sim_scenario sim_scenario_t;

/**
 * @brief Kết quả một lần đánh giá scheduler bằng fake/monotonic clock.
 *
 * `scheduled_deadline_us` là deadline tuyệt đối của tick được xử lý.
 * Wake-up muộn chỉ tạo tối đa một feature và báo số tick đã bỏ qua.
 */
typedef struct {
    bool due;
    bool suppressed_paused;
    uint32_t missed_ticks;
    uint64_t scheduled_deadline_us;
    uint64_t next_deadline_us;
} sim_feature_schedule_t;

/** @brief Khởi tạo scenario và mutex; gọi một lần trước scheduler. */
esp_err_t sim_scenario_init(sim_scenario_t **scenario, const sim_config_t *config,
                            uint32_t now_ms);

/** @brief Tick timeline autonomous và lease; không làm I/O, critical section ngắn. */
void sim_scenario_tick(sim_scenario_t *scenario, uint32_t now_ms);

/** @brief Chuyển state nếu transition hợp lệ; emergency latch được giữ, không block dài. */
esp_err_t sim_scenario_set_state(sim_scenario_t *scenario,
                                 sim_operational_state_t target, uint32_t now_ms,
                                 bool authenticated_controller);

/** @brief Đổi profile độc lập state; không block dài. */
esp_err_t sim_scenario_set_profile(sim_scenario_t *scenario, sim_profile_t profile,
                                   uint32_t now_ms);

/** @brief Đổi control mode; không block dài. */
esp_err_t sim_scenario_set_mode(sim_scenario_t *scenario, sim_control_mode_t mode,
                                uint32_t now_ms);

/** @brief Override rate hiện tại, 1..100 Hz; không block dài. */
esp_err_t sim_scenario_set_rate(sim_scenario_t *scenario, uint16_t rate_hz);

/** @brief Start/pause scheduler; HEALTH không bị pause, không block dài. */
void sim_scenario_set_running(sim_scenario_t *scenario, bool running);

/** @brief Reset timeline về WARMUP và xóa latch/grant; command phải xác thực. */
void sim_scenario_reset(sim_scenario_t *scenario, uint32_t now_ms);

/** @brief Ghi controller lease và sequence sau command hợp lệ; không block dài. */
void sim_scenario_note_command(sim_scenario_t *scenario, uint32_t boot_id,
                               uint32_t sequence, uint32_t lease_ms,
                               uint32_t now_ms);

/** @brief Fault lab làm lease hết ngay nhưng giữ emergency latch; không block dài. */
void sim_scenario_expire_lease(sim_scenario_t *scenario);

/** @brief Cấp grant bounded; max_packets=0 bị reject, không block dài. */
esp_err_t sim_scenario_set_grant(sim_scenario_t *scenario, uint32_t grant_id,
                                 uint32_t max_packets, uint32_t duration_ms,
                                 uint32_t now_ms);
/** GRANT_V2 is accounted in complete UDP payload bytes and local receive time. */
esp_err_t sim_scenario_set_grant_v2(sim_scenario_t *scenario, uint32_t grant_id,
                                    uint32_t max_packets, uint32_t max_bytes,
                                    uint32_t duration_ms, uint16_t max_rate_x100,
                                    uint16_t flags, uint32_t now_ms);

/**
 * @brief Đánh giá cadence theo deadline tuyệt đối 64 bit; không burst catch-up.
 *
 * Caller truyền monotonic microseconds. Hàm advance từ deadline trước thay vì
 * `now + period`, nhờ đó thời gian generate/send không tích lũy thành drift.
 */
void sim_scenario_schedule_feature(sim_scenario_t *scenario, uint64_t now_us,
                                   sim_feature_schedule_t *result);

/** @brief Lấy deadline feature kế tiếp cho TX starvation guard; không block dài. */
uint64_t sim_scenario_next_feature_deadline_us(sim_scenario_t *scenario);

/** @brief Kiểm tra grant mà không tiêu quota; scheduler dùng trước enqueue. */
sim_grant_permission_t sim_scenario_feature_tx_permitted(sim_scenario_t *scenario,
                                                          uint32_t now_ms,
                                                          uint16_t frame_len);

/** @brief Kiểm tra grant và trừ quota đúng một packet khi gửi; không block dài. */
sim_grant_permission_t sim_scenario_consume_send_permission(sim_scenario_t *scenario,
                                                             uint32_t now_ms,
                                                             uint16_t frame_len);

sim_feature_authorization_t sim_scenario_preview_authorization(
    sim_scenario_t *scenario, uint32_t now_ms, uint16_t frame_len,
    sim_grant_permission_t *denial);
sim_feature_authorization_t sim_scenario_consume_authorization(
    sim_scenario_t *scenario, uint32_t now_ms, uint16_t frame_len,
    sim_feature_authorization_t expected, sim_grant_permission_t *denial);
void sim_scenario_refund_authorization(
    sim_scenario_t *scenario, uint16_t frame_len,
    sim_feature_authorization_t authorization);

/** Bounded first-evidence path, separate from sustained GRANT_V2 authority. */
bool sim_scenario_bootstrap_available(sim_scenario_t *scenario, uint32_t now_ms);
sim_grant_permission_t sim_scenario_consume_bootstrap(sim_scenario_t *scenario,
                                                       uint32_t now_ms);
/** A failed sendto refunds the reservation; the single TX owner prevents races. */
void sim_scenario_refund_send_permission(sim_scenario_t *scenario,
                                         uint16_t frame_len, bool bootstrap);

/** @brief Cập nhật link state từ transport; không đổi emergency state. */
void sim_scenario_set_link(sim_scenario_t *scenario, sim_link_state_t link);

/** @brief Copy snapshot nhất quán; không block dài. */
void sim_scenario_snapshot(sim_scenario_t *scenario, sim_scenario_snapshot_t *snapshot);

/** @brief Tên enum cho status/CLI; trả chuỗi tĩnh, không block. */
const char *sim_state_name(sim_operational_state_t state);
const char *sim_profile_name(sim_profile_t profile);
const char *sim_mode_name(sim_control_mode_t mode);

/** @brief Parse tên profile/state/mode CLI; hàm thuần, không block. */
bool sim_profile_parse(const char *text, sim_profile_t *profile);
bool sim_state_parse(const char *text, sim_operational_state_t *state);
bool sim_mode_parse(const char *text, sim_control_mode_t *mode);
