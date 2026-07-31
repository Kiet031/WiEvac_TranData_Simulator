/*
 * Mục đích: sao chép tối thiểu packet contract từ main/app_main.c.
 * Trách nhiệm: khóa ABI feature plane tương thích với Pi hiện tại.
 * Không được thêm metadata, CRC hoặc padding vào kiểu dữ liệu này.
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Datagram feature legacy đúng 17 byte.
 *
 * Wire little-endian: node_id [0:1], delta [1:5], std [5:9],
 * SAD [9:13], timestamp_ms [13:17]. ESP32 là little-endian và IEEE-754,
 * nên layout này tương thích bit-level với Python ``<BfffI``.
 * Producer là generator task; consumer là transport TX task; không block.
 */
typedef struct __attribute__((packed)) {
    uint8_t node_id;
    float delta_amp;
    float std_dev;
    float sad_value;
    uint32_t timestamp;
} csi_feature_packet_t;

_Static_assert(sizeof(csi_feature_packet_t) == 17,
               "Feature plane cua Pi chi chap nhan datagram 17 byte");

/** @brief Kiểm tra ba feature hữu hạn trước khi enqueue; hàm thuần, không block. */
static inline bool sim_packet_is_valid(const csi_feature_packet_t *packet)
{
    return packet != NULL && packet->node_id <= 254U &&
           isfinite(packet->delta_amp) && isfinite(packet->std_dev) &&
           isfinite(packet->sad_value);
}
