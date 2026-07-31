/*
 * FEATURE V2 codec and simulator-only body provider.
 *
 * This module owns the explicit little-endian encoding contract only.  It does
 * not know about sockets, queues, grants, or real CSI/DSP.  The 150..200-byte
 * body is synthetic stimulus data, never raw CSI.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "sim_packet.h"
#include "sim_types.h"

#define WIEVAC_FEATURE_V2_MAGIC          0x32564657u /* bytes: WFV2 */
#define WIEVAC_FEATURE_V2_VERSION        2u
#define WIEVAC_FEATURE_V2_MESSAGE_DATA   1u
#define WIEVAC_FEATURE_V2_HEADER_SIZE    32u
#define WIEVAC_FEATURE_BODY_MIN_SIZE     150u
#define WIEVAC_FEATURE_BODY_MAX_SIZE     200u
#define WIEVAC_FEATURE_V2_MIN_TOTAL_SIZE 182u
#define WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE 232u
#define WIEVAC_FEATURE_ENCODING_LEGACY_PADDED_V1 1u
#define WIEVAC_FEATURE_ENCODING_STRUCTURED_SYNTH_V2 2u
#define WIEVAC_SYNTH_BODY_HEADER_SIZE 40u
#define WIEVAC_SYNTH_BODY_MAGIC 0x324e5953u /* bytes: SYN2 */

enum {
    WIEVAC_FEATURE_FLAG_EMERGENCY = 1u << 0,
    WIEVAC_FEATURE_FLAG_COMPRESSED = 1u << 1,
    WIEVAC_FEATURE_FLAG_BATCHED = 1u << 2,
    WIEVAC_FEATURE_FLAG_SIMULATOR_BODY = 1u << 3,
    WIEVAC_FEATURE_FLAG_GRANT_CONTROLLED = 1u << 4,
    WIEVAC_FEATURE_FLAG_EMERGENCY_BOOTSTRAP = 1u << 5,
};
#define WIEVAC_FEATURE_ALLOWED_FLAGS \
    (WIEVAC_FEATURE_FLAG_EMERGENCY | WIEVAC_FEATURE_FLAG_SIMULATOR_BODY | \
     WIEVAC_FEATURE_FLAG_GRANT_CONTROLLED | \
     WIEVAC_FEATURE_FLAG_EMERGENCY_BOOTSTRAP)

typedef enum {
    SIM_FEATURE_WIRE_V1_LEGACY = 1,
    SIM_FEATURE_WIRE_V2_150_200 = 2,
} sim_feature_wire_mode_t;

typedef enum {
    SIM_FEATURE_BODY_FIXED = 0,
    SIM_FEATURE_BODY_SEEDED_RANDOM = 1,
    SIM_FEATURE_BODY_SCENARIO_DEPENDENT = 2,
} sim_feature_body_size_pattern_t;

/* Fixed queue item. `data` contains either V1 (17 bytes) or one whole V2
 * datagram (182..232 bytes); it is never fragmented or heap allocated. */
typedef struct {
    uint16_t length;
    uint16_t body_length;
    uint32_t sequence;
    uint8_t authorization;
    uint64_t generated_at_us;
    uint64_t scheduled_deadline_us;
    uint64_t expire_at_us;
    uint8_t data[WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE];
} wievac_feature_frame_t;

_Static_assert(WIEVAC_FEATURE_V2_MIN_TOTAL_SIZE ==
                   WIEVAC_FEATURE_V2_HEADER_SIZE + WIEVAC_FEATURE_BODY_MIN_SIZE,
               "V2 minimum frame contract");
_Static_assert(WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE ==
                   WIEVAC_FEATURE_V2_HEADER_SIZE + WIEVAC_FEATURE_BODY_MAX_SIZE,
               "V2 maximum frame contract");
_Static_assert(sizeof(((wievac_feature_frame_t *)0)->data) == 232u,
               "FEATURE V2 queue buffer must stay bounded");
_Static_assert(sizeof(wievac_feature_frame_t) == 272u,
               "FEATURE queue item RAM budget");

/* Configure the single simulator provider before the scheduler starts. */
void sim_feature_body_provider_configure(uint32_t seed, size_t default_len,
                                         sim_feature_body_size_pattern_t pattern);
esp_err_t sim_feature_body_provider_set_size(
    size_t default_len, sim_feature_body_size_pattern_t pattern);
/* Publish the current synthetic three-feature sample; scheduler is the sole writer. */
void sim_feature_body_provider_set_sample(const csi_feature_packet_t *packet,
                                          sim_profile_t profile,
                                          sim_operational_state_t state);
/* Select a valid body size without waiting to collect data. */
size_t sim_feature_body_requested_size(sim_feature_body_size_pattern_t pattern,
                                       size_t default_len, uint32_t sequence,
                                       sim_operational_state_t state);
size_t sim_feature_body_current_requested_size(
    uint32_t sequence, sim_operational_state_t state);
/*
 * Build one structured synthetic body.  Its 40-byte metadata header is
 * followed by deterministic signed 16-bit source samples and, for odd body
 * lengths, one deterministic trailer byte.  Every byte has schema meaning;
 * this is never CSI, captured RF data, or uninitialized padding.
 */
esp_err_t sim_feature_body_build(uint8_t *out, size_t capacity,
                                 size_t requested_len, uint64_t now_us,
                                 size_t *out_len);
bool sim_feature_frame_is_stale(
    const wievac_feature_frame_t *frame, uint64_t current_us);

/* Explicit V2 codec: no raw C header struct/padding is transmitted. */
esp_err_t sim_feature_v2_encode(uint8_t *out, size_t capacity,
                                 uint8_t node_id, uint16_t zone_id,
                                 uint8_t flags, uint32_t sequence,
                                 uint32_t timestamp_ms, uint32_t boot_id,
                                 const uint8_t *body, size_t body_len,
                                 size_t *out_len);
bool sim_feature_v2_validate(const uint8_t *data, size_t length);
