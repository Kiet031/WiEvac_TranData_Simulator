/*
 * Component tests chạy trên target cho packet/generator/protocol/state.
 * Test không mở Wi-Fi và không cần chương trình Pi.
 */
#include <math.h>
#include <string.h>

#include "mbedtls/md.h"
#include "sim_generator.h"
#include "sim_feature.h"
#include "sim_health.h"
#include "sim_packet.h"
#include "sim_protocol.h"
#include "sim_runtime.h"
#include "sim_scenario.h"
#include "freertos/queue.h"
#include "unity.h"

static sim_config_t test_config(void)
{
    return (sim_config_t){
        .node_id = 7,
        .mode = SIM_MODE_PI_CONTROLLED,
        .default_profile = SIM_PROFILE_QUIET_BASELINE,
        .scenario_seed = 12345U,
        .baseline_delta = 0.1f,
        .baseline_std = 0.02f,
        .baseline_sad = 0.03f,
        .max_delta = 5.0f,
        .max_std = 5.0f,
        .max_sad = 5.0f,
        .default_noise = 0.01f,
        .default_ramp_ms = 1000U,
        .profile_warmup_ms = 3000U,
        .profile_hold_ms = 30000U,
        .profile_ramp_down_ms = 1000U,
        .zone_spread_delay_ms = 15000U,
        .rate_warmup_hz = 1,
        .rate_normal_hz = 1,
        .rate_watch_hz = 5,
        .rate_emergency_hz = 10,
        .rate_recovery_hz = 2,
        .feature_ttl_warmup_ms = 1500U,
        .feature_ttl_normal_ms = 1500U,
        .feature_ttl_watch_ms = 350U,
        .feature_ttl_emergency_ms = 180U,
        .feature_ttl_recovery_ms = 750U,
        .controller_lease_ms = 1000U,
        .emergency_requires_grant = true,
        .bootstrap_max_packets = 2U,
        .bootstrap_window_ms = 300U,
        .bootstrap_rate_cap_x100 = 1000U,
        .feature_wire_mode = SIM_FEATURE_WIRE_V2_150_200,
        .feature_body_default_size = 175U,
        .feature_body_size_pattern = SIM_FEATURE_BODY_FIXED,
        .alert_slot_count = 16U,
    };
}

TEST_CASE("short polling delay always yields at least one FreeRTOS tick", "[runtime]")
{
    TEST_ASSERT_GREATER_THAN_UINT32(0U, sim_delay_ticks_at_least_one(0U));
    TEST_ASSERT_GREATER_THAN_UINT32(0U,
                                    sim_delay_ticks_at_least_one(SIM_FEATURE_POLL_MS));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(pdMS_TO_TICKS(SIM_FEATURE_POLL_MS),
                                        sim_delay_ticks_at_least_one(SIM_FEATURE_POLL_MS));
}

TEST_CASE("FEATURE V2 has variable 150..200 body and golden offsets", "[feature_v2]")
{
    const csi_feature_packet_t sample = {
        .node_id = 7U, .delta_amp = 1.0f, .std_dev = 2.0f,
        .sad_value = -0.5f, .timestamp = 0x12345678U,
    };
    uint8_t body[WIEVAC_FEATURE_BODY_MAX_SIZE];
    uint8_t frame[WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE];
    sim_feature_body_provider_configure(0x10203040u, 175u, SIM_FEATURE_BODY_FIXED);
    sim_feature_body_provider_set_sample(&sample, SIM_PROFILE_LOCAL_WATCH,
                                         SIM_STATE_WATCH);
    const uint32_t golden_crc[] = {
        0x0D5C7E56u, 0x915C2D1Du, 0x09E93594u,
    };
    size_t golden_index = 0u;
    for (size_t requested = 150u; requested <= 200u; requested += 25u) {
        size_t body_len = 0u;
        size_t frame_len = 0u;
        TEST_ASSERT_EQUAL(ESP_OK, sim_feature_body_build(body, sizeof(body), requested,
                                                          0u, &body_len));
        TEST_ASSERT_EQUAL_UINT32(requested, body_len);
        TEST_ASSERT_EQUAL(ESP_OK, sim_feature_v2_encode(
                                      frame, sizeof(frame), 7u, 12u,
                                      WIEVAC_FEATURE_FLAG_SIMULATOR_BODY, 9u,
                                      sample.timestamp, 0xAABBCCDDu, body, body_len,
                                      &frame_len));
        TEST_ASSERT_EQUAL_UINT32(32u + requested, frame_len);
        TEST_ASSERT_EQUAL_HEX32(WIEVAC_FEATURE_V2_MAGIC, sim_protocol_get_u32(&frame[0]));
        TEST_ASSERT_EQUAL_UINT8(2u, frame[4]);
        TEST_ASSERT_EQUAL_UINT8(32u, frame[7]);
        TEST_ASSERT_EQUAL_UINT16(frame_len, sim_protocol_get_u16(&frame[8]));
        TEST_ASSERT_EQUAL_UINT32(9u, sim_protocol_get_u32(&frame[16]));
        TEST_ASSERT_EQUAL_HEX32(0xAABBCCDDu, sim_protocol_get_u32(&frame[24]));
        TEST_ASSERT_EQUAL_HEX32(
            golden_crc[golden_index++], sim_protocol_get_u32(&frame[28]));
        TEST_ASSERT_EQUAL_UINT8(
            WIEVAC_FEATURE_ENCODING_STRUCTURED_SYNTH_V2, frame[11]);
        TEST_ASSERT_EQUAL_HEX32(
            WIEVAC_SYNTH_BODY_MAGIC,
            sim_protocol_get_u32(&frame[WIEVAC_FEATURE_V2_HEADER_SIZE]));
        TEST_ASSERT_EQUAL_UINT16(
            requested,
            sim_protocol_get_u16(&frame[WIEVAC_FEATURE_V2_HEADER_SIZE + 8u]));
        TEST_ASSERT_EQUAL_UINT16(
            (requested - WIEVAC_SYNTH_BODY_HEADER_SIZE) / 2u,
            sim_protocol_get_u16(&frame[WIEVAC_FEATURE_V2_HEADER_SIZE + 10u]));
        TEST_ASSERT_TRUE(sim_feature_v2_validate(frame, frame_len));
        frame[40] ^= 1u;
        TEST_ASSERT_FALSE(sim_feature_v2_validate(frame, frame_len));
    }
    size_t ignored = 0u;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, sim_feature_body_build(body, sizeof(body), 149u, 0u, &ignored));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, sim_feature_body_build(body, sizeof(body), 201u, 0u, &ignored));
}

TEST_CASE("variable synthetic body stays bounded and deterministic", "[feature_v2]")
{
    const csi_feature_packet_t sample = {
        .node_id = 7U, .delta_amp = 0.25f, .std_dev = 0.5f,
        .sad_value = 0.75f, .timestamp = 1234U,
    };
    uint8_t first[WIEVAC_FEATURE_BODY_MAX_SIZE];
    uint8_t second[WIEVAC_FEATURE_BODY_MAX_SIZE];
    sim_feature_body_provider_configure(
        0x55667788u, 175u, SIM_FEATURE_BODY_SEEDED_RANDOM);
    sim_feature_body_provider_set_sample(
        &sample, SIM_PROFILE_NOISY_SENSOR, SIM_STATE_WATCH);
    for (uint32_t sequence = 1u; sequence <= 128u; ++sequence) {
        const size_t requested = sim_feature_body_requested_size(
            SIM_FEATURE_BODY_SEEDED_RANDOM, 175u, sequence, SIM_STATE_WATCH);
        size_t first_len = 0u;
        size_t second_len = 0u;
        TEST_ASSERT_UINT_WITHIN(
            25u, 175u, requested); /* exact bounds 150..200 */
        TEST_ASSERT_EQUAL(
            ESP_OK, sim_feature_body_build(
                        first, sizeof(first), requested, 0u, &first_len));
        TEST_ASSERT_EQUAL(
            ESP_OK, sim_feature_body_build(
                        second, sizeof(second), requested, 999u, &second_len));
        TEST_ASSERT_EQUAL_UINT32(requested, first_len);
        TEST_ASSERT_EQUAL_UINT32(first_len, second_len);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(first, second, first_len);
    }
}

TEST_CASE("every SYN2 length is initialized coherent and unbatched", "[feature_v2]")
{
    const csi_feature_packet_t sample = {
        .node_id = 7U, .delta_amp = 0.7f, .std_dev = 0.2f,
        .sad_value = 0.3f, .timestamp = 55U,
    };
    uint8_t body[WIEVAC_FEATURE_BODY_MAX_SIZE];
    uint8_t frame[WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE];
    sim_feature_body_provider_configure(
        123U, 175U, SIM_FEATURE_BODY_SEEDED_RANDOM);
    sim_feature_body_provider_set_sample(
        &sample, SIM_PROFILE_NOISY_SENSOR, SIM_STATE_WATCH);
    for (size_t requested = 150U; requested <= 200U; ++requested) {
        size_t body_len = 0U;
        size_t frame_len = 0U;
        memset(body, 0xa5, sizeof(body));
        TEST_ASSERT_EQUAL(
            ESP_OK, sim_feature_body_build(
                        body, sizeof(body), requested, 0U, &body_len));
        TEST_ASSERT_EQUAL(
            ESP_OK, sim_feature_v2_encode(
                        frame, sizeof(frame), 7U, 12U,
                        WIEVAC_FEATURE_FLAG_SIMULATOR_BODY, 1U,
                        sample.timestamp, 2U, body, body_len, &frame_len));
        TEST_ASSERT_EQUAL_UINT16(1U, sim_protocol_get_u16(&frame[14]));
        TEST_ASSERT_TRUE(sim_feature_v2_validate(frame, frame_len));
        sim_protocol_put_u16(&frame[14], 0U);
        TEST_ASSERT_FALSE(sim_feature_v2_validate(frame, frame_len));
    }
}

TEST_CASE("base watch grant emergency and recovery entitlements stay visible", "[scenario]")
{
    sim_config_t config = test_config();
    config.mode = SIM_MODE_HYBRID;
    sim_scenario_t *scenario = NULL;
    sim_grant_permission_t denial = SIM_GRANT_DENY_NO_GRANT;
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_init(&scenario, &config, 0U));

    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_BASE,
        sim_scenario_preview_authorization(scenario, 0U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_BASE,
        sim_scenario_consume_authorization(
            scenario, 0U, 207U, SIM_FEATURE_AUTH_BASE, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_DENIED,
        sim_scenario_preview_authorization(scenario, 100U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_BASE,
        sim_scenario_preview_authorization(scenario, 1000U, 207U, &denial));

    TEST_ASSERT_EQUAL(
        ESP_OK, sim_scenario_set_state(
                    scenario, SIM_STATE_NORMAL, 2000U, true));
    TEST_ASSERT_EQUAL(
        ESP_OK, sim_scenario_set_state(
                    scenario, SIM_STATE_WATCH, 2100U, true));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_WATCH_EVIDENCE,
        sim_scenario_preview_authorization(scenario, 2100U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_WATCH_EVIDENCE,
        sim_scenario_consume_authorization(
            scenario, 2100U, 207U, SIM_FEATURE_AUTH_WATCH_EVIDENCE, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_DENIED,
        sim_scenario_preview_authorization(scenario, 2200U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_FALLBACK,
        sim_scenario_preview_authorization(scenario, 3100U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_FALLBACK,
        sim_scenario_consume_authorization(
            scenario, 3100U, 207U, SIM_FEATURE_AUTH_FALLBACK, &denial));

    TEST_ASSERT_EQUAL(
        ESP_OK, sim_scenario_set_grant_v2(
                    scenario, 9U, 2U, 414U, 1000U, 500U, 0U, 3200U));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_GRANT,
        sim_scenario_preview_authorization(scenario, 3200U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_GRANT,
        sim_scenario_consume_authorization(
            scenario, 3200U, 207U, SIM_FEATURE_AUTH_GRANT, &denial));

    TEST_ASSERT_EQUAL(
        ESP_OK, sim_scenario_set_state(
                    scenario, SIM_STATE_EMERGENCY, 4000U, true));
    sim_scenario_expire_lease(scenario);
    TEST_ASSERT_TRUE(sim_scenario_bootstrap_available(scenario, 4000U));
    TEST_ASSERT_EQUAL(
        SIM_GRANT_ALLOW, sim_scenario_consume_bootstrap(scenario, 4000U));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_DENIED,
        sim_scenario_preview_authorization(scenario, 4000U, 207U, &denial));
    TEST_ASSERT_EQUAL(
        ESP_OK, sim_scenario_set_state(
                    scenario, SIM_STATE_RECOVERY, 5000U, true));
    TEST_ASSERT_EQUAL(
        SIM_FEATURE_AUTH_BASE,
        sim_scenario_preview_authorization(scenario, 5000U, 207U, &denial));
}

TEST_CASE("legacy feature packet has golden <BfffI> bytes", "[packet]")
{
    const csi_feature_packet_t packet = {
        .node_id = 7,
        .delta_amp = 1.0f,
        .std_dev = 2.0f,
        .sad_value = -0.5f,
        .timestamp = 0x12345678U,
    };
    const uint8_t expected[17] = {
        0x07, 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x40,
        0x00, 0x00, 0x00, 0xbf, 0x78, 0x56, 0x34, 0x12};
    TEST_ASSERT_EQUAL_UINT32(17U, sizeof(packet));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, &packet, sizeof(expected));
    TEST_ASSERT_TRUE(sim_packet_is_valid(&packet));
}

TEST_CASE("packet rejects non finite features", "[packet]")
{
    csi_feature_packet_t packet = {.node_id = 1, .delta_amp = NAN};
    TEST_ASSERT_FALSE(sim_packet_is_valid(&packet));
    packet.delta_amp = 0.1f;
    packet.std_dev = INFINITY;
    TEST_ASSERT_FALSE(sim_packet_is_valid(&packet));
}

TEST_CASE("generator repeats sequence for same seed and clamps", "[generator]")
{
    sim_config_t config = test_config();
    sim_generator_t first;
    sim_generator_t second;
    TEST_ASSERT_EQUAL(ESP_OK, sim_generator_init(
                                  &first, &config, SIM_PROFILE_NOISY_SENSOR, 0U));
    TEST_ASSERT_EQUAL(ESP_OK, sim_generator_init(
                                  &second, &config, SIM_PROFILE_NOISY_SENSOR, 0U));
    for (uint32_t i = 0; i < 10000U; ++i) {
        csi_feature_packet_t a;
        csi_feature_packet_t b;
        const uint32_t timestamp = i * 10U;
        TEST_ASSERT_EQUAL(ESP_OK, sim_generator_generate(
                                      &first, 7, timestamp, &a));
        TEST_ASSERT_EQUAL(ESP_OK, sim_generator_generate(
                                      &second, 7, timestamp, &b));
        TEST_ASSERT_EQUAL_MEMORY(&a, &b, sizeof(a));
        TEST_ASSERT_TRUE(isfinite(a.delta_amp));
        TEST_ASSERT_TRUE(isfinite(a.std_dev));
        TEST_ASSERT_TRUE(isfinite(a.sad_value));
        TEST_ASSERT_FLOAT_WITHIN(5.0f, 0.0f, a.delta_amp);
        TEST_ASSERT_TRUE(a.delta_amp >= 0.0f && a.delta_amp <= config.max_delta);
    }
}

TEST_CASE("generator ramp moves toward watch target", "[generator]")
{
    sim_config_t config = test_config();
    config.default_noise = 0.0f;
    sim_generator_t generator;
    TEST_ASSERT_EQUAL(ESP_OK, sim_generator_init(
                                  &generator, &config, SIM_PROFILE_LOCAL_WATCH, 0U));
    csi_feature_packet_t early;
    csi_feature_packet_t late;
    TEST_ASSERT_EQUAL(ESP_OK, sim_generator_generate(&generator, 7, 3000U, &early));
    TEST_ASSERT_EQUAL(ESP_OK, sim_generator_generate(&generator, 7, 5000U, &late));
    TEST_ASSERT_TRUE(late.delta_amp > early.delta_amp);
}

TEST_CASE("telemetry codec CRC and control decoder validate bytes", "[protocol]")
{
    uint8_t telemetry[64];
    size_t telemetry_length;
    const uint8_t payload[16] = {1, 2, 3, 4};
    TEST_ASSERT_EQUAL(ESP_OK, sim_protocol_encode_telemetry(
                                  SIM_TELEM_ACK, 9U, payload, sizeof(payload),
                                  telemetry, sizeof(telemetry), &telemetry_length));
    TEST_ASSERT_EQUAL_UINT32(32U, telemetry_length);
    const uint32_t crc = sim_protocol_get_u32(&telemetry[12]);
    memset(&telemetry[12], 0, 4);
    TEST_ASSERT_EQUAL_HEX32(crc, sim_protocol_crc32(telemetry, telemetry_length));

    uint8_t control[SIM_CONTROL_HEADER_SIZE + 1] = {0};
    sim_protocol_put_u32(&control[0], SIM_PROTOCOL_MAGIC);
    control[4] = SIM_PROTOCOL_VERSION;
    control[5] = SIM_CMD_SET_STATE;
    control[7] = SIM_CONTROL_HEADER_SIZE;
    sim_protocol_put_u16(&control[8], 1U);
    control[10] = SIM_TARGET_NODE;
    control[11] = 7;
    sim_protocol_put_u32(&control[14], 0x11111111U);
    sim_protocol_put_u32(&control[18], 4U);
    sim_protocol_put_u32(&control[22], 1000U);
    control[SIM_CONTROL_HEADER_SIZE] = SIM_STATE_WATCH;
    sim_protocol_put_u32(&control[30],
                         sim_protocol_crc32(control, sizeof(control)));
    sim_control_message_t decoded;
    TEST_ASSERT_EQUAL(ESP_OK, sim_protocol_decode_control(
                                  control, sizeof(control), "", true, &decoded));
    TEST_ASSERT_EQUAL(SIM_CMD_SET_STATE, decoded.type);
    TEST_ASSERT_EQUAL_UINT32(4U, decoded.command_sequence);
    control[8] ^= 1U;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, sim_protocol_decode_control(
                                      control, sizeof(control), "", true, &decoded));
}

TEST_CASE("signed control requires valid HMAC", "[security]")
{
    static const char key[] = "unit-test-key";
    uint8_t frame[SIM_CONTROL_HEADER_SIZE + SIM_CONTROL_HMAC_SIZE] = {0};
    sim_protocol_put_u32(&frame[0], SIM_PROTOCOL_MAGIC);
    frame[4] = SIM_PROTOCOL_VERSION;
    frame[5] = SIM_CMD_PING;
    frame[6] = SIM_CONTROL_FLAG_HMAC;
    frame[7] = SIM_CONTROL_HEADER_SIZE;
    frame[10] = SIM_TARGET_ALL_LAB;
    sim_protocol_put_u32(&frame[14], 1U);
    sim_protocol_put_u32(&frame[18], 1U);
    sim_protocol_put_u32(&frame[22], 1000U);
    sim_protocol_put_u32(&frame[30],
                         sim_protocol_crc32(frame, SIM_CONTROL_HEADER_SIZE));
    uint8_t digest[32];
    const mbedtls_md_info_t *info =
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    TEST_ASSERT_NOT_NULL(info);
    TEST_ASSERT_EQUAL(0, mbedtls_md_hmac(
                             info, (const unsigned char *)key, strlen(key),
                             frame, SIM_CONTROL_HEADER_SIZE, digest));
    memcpy(&frame[SIM_CONTROL_HEADER_SIZE], digest, SIM_CONTROL_HMAC_SIZE);
    sim_control_message_t message;
    TEST_ASSERT_EQUAL(ESP_OK, sim_protocol_decode_control(
                                  frame, sizeof(frame), key, false, &message));
    frame[SIM_CONTROL_HEADER_SIZE] ^= 1U;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, sim_protocol_decode_control(
                                      frame, sizeof(frame), key, false, &message));
}

TEST_CASE("control decoder accepts GRANT_V2 command 13", "[protocol][grant]")
{
    uint8_t frame[SIM_CONTROL_HEADER_SIZE + 20U] = {0};
    sim_protocol_put_u32(&frame[0], SIM_PROTOCOL_MAGIC);
    frame[4] = SIM_PROTOCOL_VERSION;
    frame[5] = SIM_CMD_GRANT_V2;
    frame[7] = SIM_CONTROL_HEADER_SIZE;
    sim_protocol_put_u16(&frame[8], 20U);
    frame[10] = SIM_TARGET_NODE;
    frame[11] = 7U;
    sim_protocol_put_u32(&frame[14], 11U);
    sim_protocol_put_u32(&frame[18], 12U);
    sim_protocol_put_u32(&frame[22], 1000U);
    sim_protocol_put_u32(&frame[SIM_CONTROL_HEADER_SIZE], 1U);
    sim_protocol_put_u32(&frame[SIM_CONTROL_HEADER_SIZE + 4U], 2U);
    sim_protocol_put_u32(&frame[SIM_CONTROL_HEADER_SIZE + 8U], 414U);
    sim_protocol_put_u32(&frame[SIM_CONTROL_HEADER_SIZE + 12U], 1000U);
    sim_protocol_put_u16(&frame[SIM_CONTROL_HEADER_SIZE + 16U], 1000U);
    sim_protocol_put_u32(&frame[30], sim_protocol_crc32(frame, sizeof(frame)));
    sim_control_message_t message = {0};
    TEST_ASSERT_EQUAL(
        ESP_OK,
        sim_protocol_decode_control(frame, sizeof(frame), "", true, &message));
    TEST_ASSERT_EQUAL(SIM_CMD_GRANT_V2, message.type);
    TEST_ASSERT_EQUAL_UINT16(20U, message.payload_len);
}

TEST_CASE("runtime body policy accepts exact and variable modes", "[feature_v2]")
{
    TEST_ASSERT_EQUAL(
        ESP_OK,
        sim_feature_body_provider_set_size(150U, SIM_FEATURE_BODY_FIXED));
    TEST_ASSERT_EQUAL_UINT32(
        150U, sim_feature_body_current_requested_size(1U, SIM_STATE_NORMAL));
    TEST_ASSERT_EQUAL(
        ESP_OK,
        sim_feature_body_provider_set_size(
            175U, SIM_FEATURE_BODY_SEEDED_RANDOM));
    for (uint32_t sequence = 1U; sequence <= 100U; ++sequence) {
        const size_t length = sim_feature_body_current_requested_size(
            sequence, SIM_STATE_WATCH);
        TEST_ASSERT_TRUE(length >= 150U && length <= 200U);
    }
    TEST_ASSERT_NOT_EQUAL(
        ESP_OK,
        sim_feature_body_provider_set_size(149U, SIM_FEATURE_BODY_FIXED));
}

TEST_CASE("feature queue is latest wins and TTL boundary is stale", "[queue][ttl]")
{
    QueueHandle_t queue = xQueueCreate(1U, sizeof(wievac_feature_frame_t));
    TEST_ASSERT_NOT_NULL(queue);
    const wievac_feature_frame_t old = {
        .sequence = 1U, .generated_at_us = 100U, .expire_at_us = 200U,
    };
    const wievac_feature_frame_t latest = {
        .sequence = 2U, .generated_at_us = 110U, .expire_at_us = 210U,
    };
    TEST_ASSERT_EQUAL(pdPASS, xQueueOverwrite(queue, &old));
    TEST_ASSERT_EQUAL(pdPASS, xQueueOverwrite(queue, &latest));
    wievac_feature_frame_t received = {0};
    TEST_ASSERT_EQUAL(pdPASS, xQueueReceive(queue, &received, 0));
    TEST_ASSERT_EQUAL_UINT32(2U, received.sequence);
    TEST_ASSERT_FALSE(sim_feature_frame_is_stale(&received, 209U));
    TEST_ASSERT_TRUE(sim_feature_frame_is_stale(&received, 210U));
    vQueueDelete(queue);
}

TEST_CASE("hybrid emergency bootstrap is bounded per epoch", "[state][bootstrap]")
{
    sim_config_t config = test_config();
    config.mode = SIM_MODE_HYBRID;
    sim_scenario_t *scenario;
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_init(&scenario, &config, 0U));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_state(
                                  scenario, SIM_STATE_NORMAL, 3000U, true));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_state(
                                  scenario, SIM_STATE_EMERGENCY, 4000U, true));
    TEST_ASSERT_TRUE(sim_scenario_bootstrap_available(scenario, 4000U));
    TEST_ASSERT_EQUAL(SIM_GRANT_ALLOW,
                      sim_scenario_consume_bootstrap(scenario, 4000U));
    TEST_ASSERT_TRUE(sim_scenario_bootstrap_available(scenario, 4100U));
    TEST_ASSERT_EQUAL(SIM_GRANT_ALLOW,
                      sim_scenario_consume_bootstrap(scenario, 4100U));
    TEST_ASSERT_FALSE(sim_scenario_bootstrap_available(scenario, 4200U));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_state(
                                  scenario, SIM_STATE_EMERGENCY, 4200U, true));
    TEST_ASSERT_FALSE(sim_scenario_bootstrap_available(scenario, 4200U));
    sim_scenario_snapshot_t snapshot = {0};
    sim_scenario_snapshot(scenario, &snapshot);
    TEST_ASSERT_EQUAL_UINT8(2U, snapshot.bootstrap_used);
    TEST_ASSERT_EQUAL_UINT8(0U, snapshot.bootstrap_remaining);
}

TEST_CASE("state rejects invalid transition and emergency lease keeps latch", "[state]")
{
    sim_config_t config = test_config();
    sim_scenario_t *scenario;
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_init(&scenario, &config, 0U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      sim_scenario_set_state(scenario, SIM_STATE_EMERGENCY,
                                             10U, true));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_state(
                                  scenario, SIM_STATE_NORMAL, 3000U, true));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_state(
                                  scenario, SIM_STATE_EMERGENCY, 4000U, true));
    sim_scenario_note_command(scenario, 1U, 1U, 100U, 4000U);
    sim_scenario_tick(scenario, 5000U);
    sim_scenario_snapshot_t snapshot;
    sim_scenario_snapshot(scenario, &snapshot);
    TEST_ASSERT_EQUAL(SIM_STATE_EMERGENCY, snapshot.state);
    TEST_ASSERT_TRUE(snapshot.emergency_latched);
    TEST_ASSERT_NOT_EQUAL(SIM_GRANT_ALLOW,
                          sim_scenario_consume_send_permission(scenario, 5000U, 182U));
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_set_grant_v2(
                                  scenario, 5U, 2U, 414U, 100U, 1000U, 0U, 5000U));
    TEST_ASSERT_EQUAL(SIM_GRANT_ALLOW,
                      sim_scenario_consume_send_permission(scenario, 5001U, 207U));
    TEST_ASSERT_EQUAL(SIM_GRANT_DENY_BYTES,
                      sim_scenario_consume_send_permission(scenario, 5101U, 208U));
    TEST_ASSERT_EQUAL(SIM_GRANT_ALLOW,
                      sim_scenario_consume_send_permission(scenario, 5101U, 207U));
    TEST_ASSERT_EQUAL(SIM_GRANT_DENY_PACKETS,
                      sim_scenario_consume_send_permission(scenario, 5201U, 182U));
}

TEST_CASE("scheduler uses absolute deadlines without catch-up burst", "[scheduler]")
{
    sim_config_t config = test_config();
    sim_scenario_t *scenario;
    sim_feature_schedule_t schedule;
    TEST_ASSERT_EQUAL(ESP_OK, sim_scenario_init(&scenario, &config, 0U));

    sim_scenario_schedule_feature(scenario, 0U, &schedule);
    TEST_ASSERT_TRUE(schedule.due);
    TEST_ASSERT_EQUAL_UINT64(0U, schedule.scheduled_deadline_us);
    TEST_ASSERT_EQUAL_UINT64(1000000U, schedule.next_deadline_us);

    sim_scenario_schedule_feature(scenario, 4500000U, &schedule);
    TEST_ASSERT_TRUE(schedule.due);
    TEST_ASSERT_EQUAL_UINT32(3U, schedule.missed_ticks);
    TEST_ASSERT_EQUAL_UINT64(1000000U, schedule.scheduled_deadline_us);
    TEST_ASSERT_EQUAL_UINT64(5000000U, schedule.next_deadline_us);

    sim_scenario_schedule_feature(scenario, 4500001U, &schedule);
    TEST_ASSERT_FALSE(schedule.due);
    TEST_ASSERT_EQUAL_UINT64(5000000U, schedule.next_deadline_us);

    sim_scenario_set_running(scenario, false);
    sim_scenario_schedule_feature(scenario, 5000000U, &schedule);
    TEST_ASSERT_FALSE(schedule.due);
    TEST_ASSERT_TRUE(schedule.suppressed_paused);
    TEST_ASSERT_EQUAL_UINT64(6000000U, schedule.next_deadline_us);
}

TEST_CASE("compact health has fixed 64-byte payload and 80-byte datagram",
          "[health][protocol]")
{
    const uint8_t uid[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    sim_scenario_snapshot_t scenario = {
        .state = SIM_STATE_WATCH,
        .link = SIM_LINK_HEALTHY,
        .mode = SIM_MODE_HYBRID,
        .profile = SIM_PROFILE_LOCAL_WATCH,
        .running = true,
        .emergency_latched = true,
        .desired_rate_hz = 5U,
        .grant_deadline_ms = 2000U,
        .grant_remaining = 2U,
    };
    sim_metrics_snapshot_t metrics = {
        .generated = 10U,
        .sent = 9U,
        .socket_errors = 1U,
        .queue_drops = 2U,
        .stale_drops = 3U,
        .deadline_misses = 4U,
        .generated_rate_x100 = 500U,
        .sent_rate_x100 = 475U,
        .rssi = -42,
        .queue_depth = 1U,
        .latest = {
            .node_id = 7U,
            .delta_amp = 1.25f,
            .std_dev = 0.5f,
            .sad_value = 0.75f,
        },
    };
    uint8_t payload[SIM_HEALTH_COMPACT_PAYLOAD_SIZE];
    uint16_t payload_len = 0U;
    TEST_ASSERT_EQUAL(
        ESP_OK, sim_health_build_compact_payload(
                    uid, 7U, 12U, SIM_DEVICE_ESP32_S3, 1000U,
                    &scenario, &metrics, true, true,
                    payload, sizeof(payload), &payload_len));
    TEST_ASSERT_EQUAL_UINT16(64U, payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uid, payload, sizeof(uid));
    TEST_ASSERT_EQUAL_UINT8(7U, payload[6]);
    TEST_ASSERT_EQUAL_UINT16(12U, sim_protocol_get_u16(&payload[8]));
    TEST_ASSERT_EQUAL_UINT16(500U, sim_protocol_get_u16(&payload[20]));
    TEST_ASSERT_EQUAL_UINT32(10U, sim_protocol_get_u32(&payload[28]));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.25f,
                             sim_protocol_get_f32(&payload[52]));
    const uint16_t expected_flags =
        SIM_HEALTH_FLAG_EMERGENCY_LATCHED |
        SIM_HEALTH_FLAG_GRANT_ACTIVE |
        SIM_HEALTH_FLAG_LOW_LATENCY_WIFI |
        SIM_HEALTH_FLAG_FAULT_ACTIVE;
    TEST_ASSERT_EQUAL_HEX16(expected_flags,
                            sim_protocol_get_u16(&payload[14]));

    uint8_t datagram[SIM_HEALTH_COMPACT_DATAGRAM_SIZE];
    size_t datagram_len = 0U;
    TEST_ASSERT_EQUAL(
        ESP_OK, sim_protocol_encode_telemetry(
                    SIM_TELEM_HEALTH_COMPACT, 1U, payload, payload_len,
                    datagram, sizeof(datagram), &datagram_len));
    TEST_ASSERT_EQUAL_UINT32(80U, datagram_len);
}

TEST_CASE("ALERT_SUMMARY telemetry type 7 is encodable", "[health][protocol]")
{
    const uint8_t uid[6] = {1, 2, 3, 4, 5, 6};
    uint8_t payload[SIM_ALERT_SUMMARY_PAYLOAD_SIZE];
    uint8_t datagram[SIM_TELEMETRY_HEADER_SIZE + SIM_ALERT_SUMMARY_PAYLOAD_SIZE];
    uint16_t payload_len = 0U;
    size_t datagram_len = 0U;
    TEST_ASSERT_EQUAL(ESP_OK, sim_health_build_alert_summary(
        uid, 7U, 2U, 12U, 0U, 0x12345678U, 9U, 10U, 182U, 500U, 1U,
        payload, sizeof(payload), &payload_len));
    TEST_ASSERT_EQUAL_UINT16(SIM_ALERT_SUMMARY_PAYLOAD_SIZE, payload_len);
    TEST_ASSERT_EQUAL(ESP_OK, sim_protocol_encode_telemetry(
        SIM_TELEM_ALERT_SUMMARY, 3U, payload, payload_len, datagram,
        sizeof(datagram), &datagram_len));
    TEST_ASSERT_EQUAL_UINT32(48U, datagram_len);
    TEST_ASSERT_EQUAL_UINT8(SIM_TELEM_ALERT_SUMMARY, datagram[5]);
}

void app_main(void)
{
    unity_run_menu();
}
