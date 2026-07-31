/*
 * Mục đích: tập trung priority, stack và nhịp polling của các task simulator.
 * Trách nhiệm: giữ scheduler/TX ưu tiên hơn telemetry nhưng thấp hơn Wi-Fi/TCP-IP.
 * Không được chứa state mutable, I/O hoặc giá trị wire protocol.
 */
#pragma once

#include <stdint.h>

#include "freertos/FreeRTOS.h"

/*
 * ESP-IDF dành priority cao hơn cho Wi-Fi/TCP-IP. Các task ứng dụng ở đây
 * không pin core để cùng source chạy trên ESP32 dual-core và ESP32-S3.
 */
#define SIM_TASK_PRIO_FEATURE 7
#define SIM_TASK_PRIO_TX 6
#define SIM_TASK_PRIO_CONTROL 6
#define SIM_TASK_PRIO_WIFI 5
#define SIM_TASK_PRIO_HEALTH 4
#define SIM_TASK_PRIO_DISCOVERY 4
#define SIM_TASK_PRIO_UART 3

#define SIM_TASK_STACK_FEATURE 4096
#define SIM_TASK_STACK_TX 5120
#define SIM_TASK_STACK_CONTROL 5120
#define SIM_TASK_STACK_WIFI 3584
#define SIM_TASK_STACK_HEALTH 4096
#define SIM_TASK_STACK_DISCOVERY 3072
#define SIM_TASK_STACK_UART 4096

/* Poll ngắn chỉ để phản ứng state/control; cadence vẫn dựa deadline tuyệt đối. */
#define SIM_FEATURE_POLL_MS 2U
#define SIM_TX_IDLE_POLL_MS 1U
#define SIM_WIFI_POLICY_POLL_MS 100U

/*
 * pdMS_TO_TICKS() rounds down.  On the default 100 Hz FreeRTOS tick, a 1 ms
 * or 2 ms delay otherwise becomes zero and a higher-priority task can starve
 * the idle task until the task watchdog fires.  Cadence remains governed by
 * the absolute scheduler deadline; this is only the cooperative poll wait.
 */
static inline TickType_t sim_delay_ticks_at_least_one(uint32_t delay_ms)
{
    const TickType_t ticks = pdMS_TO_TICKS(delay_ms);
    return ticks == 0 ? (TickType_t)1 : ticks;
}
