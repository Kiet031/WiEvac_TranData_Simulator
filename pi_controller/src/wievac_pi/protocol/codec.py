from __future__ import annotations

import hashlib
import hmac
import math
import struct
import zlib
from dataclasses import dataclass

from wievac_pi.models import ControlCommand, FeatureObservation, TelemetryEnvelope

SIM_PROTOCOL_MAGIC = 0x43535657  # wire bytes WVSC
SIM_PROTOCOL_VERSION = 1
FEATURE_V2_MAGIC = 0x32564657  # wire bytes WFV2
CONTROL_HEADER_SIZE = 34
CONTROL_HMAC_SIZE = 16
TELEMETRY_HEADER_SIZE = 16
FEATURE_V1 = struct.Struct("<BfffI")
FEATURE_V2_HEADER = struct.Struct("<IBBBB HBBHHIII")
TELEMETRY_HEADER = struct.Struct("<IBBHII")

CMD_SET_MODE, CMD_SET_STATE, CMD_SET_SCENARIO, CMD_SET_RATE = 1, 2, 3, 4
CMD_SET_PROFILE_PARAMS, CMD_START, CMD_PAUSE, CMD_RESET = 5, 6, 7, 8
CMD_GRANT, CMD_DISCOVERY_WINDOW, CMD_SET_FAULTS, CMD_PING, CMD_GRANT_V2 = range(9, 14)
CMD_SET_FEATURE_BODY = 14
TARGET_NODE, TARGET_ZONE, TARGET_ALL_LAB = 1, 2, 3
TELEM_HELLO, TELEM_ACK, TELEM_HEALTH_EXTENDED, TELEM_DISCOVERY_RESPONSE = range(1, 5)
TELEM_ERROR_STATUS, TELEM_HEALTH_COMPACT, TELEM_ALERT_SUMMARY = 5, 6, 7
FEATURE_ENCODING_LEGACY_PADDED_V1 = 1
FEATURE_ENCODING_STRUCTURED_SYNTH_V2 = 2
SYNTH_BODY_MAGIC = 0x324E5953  # wire bytes SYN2
SYNTH_BODY_HEADER_SIZE = 40
FEATURE_ALLOWED_FLAGS = 0x39  # emergency, simulator, grant-controlled, bootstrap
GRANT_V2_REPLACE = 0x0001


class ProtocolError(ValueError):
    """Malformed or unsupported wire input; callers count and rate-limit it."""


def crc32(data: bytes | bytearray) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _utc() -> str:
    from datetime import UTC, datetime
    return datetime.now(UTC).isoformat()


def parse_feature(data: bytes, source_ip: str, received_ns: int) -> FeatureObservation:
    if len(data) == FEATURE_V1.size:
        node_id, delta, std, sad, timestamp = FEATURE_V1.unpack(data)
        if node_id == 255 or not all(math.isfinite(value) for value in (delta, std, sad)):
            raise ProtocolError("invalid FEATURE V1 values")
        return FeatureObservation(node_id, None, source_ip, 1, "legacy", None, None, timestamp,
                                  received_ns, _utc(), len(data), None, delta, std, sad)
    if not 182 <= len(data) <= 232:
        raise ProtocolError(f"FEATURE size {len(data)} is neither V1 nor V2")
    magic, version, msg_type, flags, header_len, total_len, node_id, encoding, zone_id, sample_count, sequence, timestamp, boot_id = FEATURE_V2_HEADER.unpack_from(data)
    stored_crc = struct.unpack_from("<I", data, 28)[0]
    if magic != FEATURE_V2_MAGIC or version != 2 or msg_type != 1:
        raise ProtocolError("invalid FEATURE V2 magic/version/type")
    if header_len != 32 or total_len != len(data) or not 150 <= len(data) - 32 <= 200:
        raise ProtocolError("invalid FEATURE V2 lengths")
    if node_id == 255 or sample_count != 1 or flags & ~FEATURE_ALLOWED_FLAGS:
        raise ProtocolError("invalid FEATURE V2 header field")
    check = bytearray(data)
    struct.pack_into("<I", check, 28, 0)
    if crc32(check) != stored_crc:
        raise ProtocolError("FEATURE V2 CRC mismatch")
    body = data[32:]
    if encoding not in {
        FEATURE_ENCODING_LEGACY_PADDED_V1,
        FEATURE_ENCODING_STRUCTURED_SYNTH_V2,
    }:
        raise ProtocolError(f"unsupported FEATURE V2 encoding {encoding}")
    if encoding == FEATURE_ENCODING_LEGACY_PADDED_V1:
        # Read-only compatibility for earlier fixtures. Active S3 firmware sends encoding 2.
        delta, std, sad = struct.unpack_from("<fff", body)
        profile, state, schema_version, reserved = struct.unpack_from("<BBBB", body, 12)
        if schema_version != 1 or reserved != 0 or not all(
            math.isfinite(value) for value in (delta, std, sad)
        ):
            raise ProtocolError("invalid SIM_FEATURE_BODY_V1")
        return FeatureObservation(
            node_id, zone_id, source_ip, 2, "SIM_FEATURE_BODY_V1_LEGACY",
            sequence, boot_id, timestamp, received_ns, _utc(), len(data),
            len(body), delta, std, sad, profile, state, flags=flags,
            sample_count=sample_count,
            body_schema="legacy-padded-v1",
        )

    if len(body) < SYNTH_BODY_HEADER_SIZE:
        raise ProtocolError("structured synthetic body is too short")
    magic, schema_version, synth_flags, profile, state, declared_len, synthetic_value_count, seed, body_timestamp = struct.unpack_from(
        "<IBBBBHHII", body, 0
    )
    delta, std, sad, noise_scale = struct.unpack_from("<ffff", body, 20)
    sample_format, trailer_count, reserved = struct.unpack_from("<BBH", body, 36)
    if (
        magic != SYNTH_BODY_MAGIC
        or schema_version != 2
        or synth_flags != 1
        or declared_len != len(body)
        or body_timestamp != timestamp
        or profile > 8
        or state > 5
        or sample_format != 1
        or trailer_count > 1
        or reserved != 0
        or SYNTH_BODY_HEADER_SIZE + synthetic_value_count * 2 + trailer_count != len(body)
        or not all(math.isfinite(value) for value in (delta, std, sad, noise_scale))
    ):
        raise ProtocolError("invalid STRUCTURED_SYNTHETIC_BODY_V2")
    values = struct.unpack_from(
        f"<{synthetic_value_count}h", body, SYNTH_BODY_HEADER_SIZE
    )
    mean = sum(values) / synthetic_value_count
    variance = sum(value * value for value in values) / synthetic_value_count - mean * mean
    expected_delta = (max(values) - min(values)) / 4096.0
    expected_std = math.sqrt(max(0.0, variance)) / 2048.0
    expected_sad = (
        sum(abs(right - left) for left, right in zip(values, values[1:]))
        / ((synthetic_value_count - 1) * 2048.0)
    )
    if any(
        abs(actual - expected) > 1e-4
        for actual, expected in (
            (delta, expected_delta),
            (std, expected_std),
            (sad, expected_sad),
        )
    ):
        raise ProtocolError("SYN2 summary/sample coherence mismatch")
    return FeatureObservation(
        node_id, zone_id, source_ip, 2, "STRUCTURED_SYNTHETIC_BODY_V2",
        sequence, boot_id, timestamp, received_ns, _utc(), len(data), len(body),
        delta, std, sad, profile, state, flags=flags,
        sample_count=sample_count,
        body_schema="structured-synthetic-v2",
        synthetic_value_count=synthetic_value_count,
        synthetic_seed=seed,
    )


def parse_telemetry(data: bytes, source_ip: str, received_ns: int) -> TelemetryEnvelope:
    if len(data) < TELEMETRY_HEADER_SIZE or len(data) > 256:
        raise ProtocolError("invalid telemetry datagram size")
    magic, version, msg_type, payload_len, sequence, stored_crc = TELEMETRY_HEADER.unpack_from(data)
    if magic != SIM_PROTOCOL_MAGIC or version != SIM_PROTOCOL_VERSION:
        raise ProtocolError("invalid telemetry magic/version")
    if payload_len + TELEMETRY_HEADER_SIZE != len(data):
        raise ProtocolError("telemetry length mismatch")
    check = bytearray(data)
    struct.pack_into("<I", check, 12, 0)
    if crc32(check) != stored_crc:
        raise ProtocolError("telemetry CRC mismatch")
    payload = data[16:]
    known_size = {TELEM_HELLO: 40, TELEM_ACK: 16, TELEM_HEALTH_EXTENDED: 144,
                  TELEM_DISCOVERY_RESPONSE: 16, TELEM_HEALTH_COMPACT: 64,
                  TELEM_ALERT_SUMMARY: 32}
    if msg_type not in known_size:
        raise ProtocolError(f"unsupported telemetry type {msg_type}")
    if len(payload) != known_size[msg_type]:
        raise ProtocolError(f"unexpected telemetry type {msg_type} length")
    envelope = TelemetryEnvelope(msg_type, sequence, source_ip, received_ns, _utc(), payload)
    envelope.data = decode_telemetry_payload(envelope)
    return envelope


def _uid(raw: bytes) -> str:
    return ":".join(f"{item:02x}" for item in raw)


def decode_telemetry_payload(envelope: TelemetryEnvelope) -> dict:
    p, t = envelope.payload, envelope.message_type
    if t == TELEM_HELLO:
        # uid[6], node, device, zone, boot, firmware-protocol-minor, label[24]
        return {"uid": _uid(p[:6]), "node_id": p[6], "device_type": p[7],
                "zone_id": struct.unpack_from("<H", p, 8)[0], "boot_id": struct.unpack_from("<I", p, 10)[0],
                "firmware_protocol_major": p[14], "firmware_protocol_minor": p[15],
                "label": p[16:40].split(b"\0", 1)[0].decode("utf-8", "replace")}
    if t == TELEM_ACK:
        if p[11:] != b"\0" * 5 or p[10] not in (0, 1):
            raise ProtocolError("invalid ACK reserved/duplicate fields")
        return {"controller_boot_id": struct.unpack_from("<I", p, 0)[0],
                "command_sequence": struct.unpack_from("<I", p, 4)[0],
                "status": struct.unpack_from("<H", p, 8)[0], "duplicate": bool(p[10])}
    if t == TELEM_HEALTH_COMPACT:
        return {"uid": _uid(p[:6]), "node_id": p[6], "device_type": p[7],
                "zone_id": struct.unpack_from("<H", p, 8)[0], "profile": p[10], "state": p[11],
                "link": p[12], "mode": p[13], "flags": struct.unpack_from("<H", p, 14)[0],
                "uptime_ms": struct.unpack_from("<I", p, 16)[0], "desired_rate_x100": struct.unpack_from("<H", p, 20)[0],
                "generated_rate_x100": struct.unpack_from("<H", p, 22)[0], "sent_rate_x100": struct.unpack_from("<H", p, 24)[0],
                "rssi": struct.unpack_from("<b", p, 26)[0], "queue_depth": p[27],
                "generated": struct.unpack_from("<I", p, 28)[0], "sendto_ok": struct.unpack_from("<I", p, 32)[0],
                "socket_errors": struct.unpack_from("<I", p, 36)[0], "queue_drops": struct.unpack_from("<I", p, 40)[0],
                "stale_drops": struct.unpack_from("<I", p, 44)[0], "deadline_misses": struct.unpack_from("<I", p, 48)[0],
                "delta_amp": struct.unpack_from("<f", p, 52)[0], "std_dev": struct.unpack_from("<f", p, 56)[0],
                "sad_value": struct.unpack_from("<f", p, 60)[0]}
    if t == TELEM_HEALTH_EXTENDED:
        # Exact 144-byte firmware payload; counters at 32..79 are u64 LE.
        return {"uid": _uid(p[:6]), "node_id": p[6], "device_type": p[7], "zone_id": struct.unpack_from("<H", p, 8)[0],
                "profile": p[10], "state": p[11], "link": p[12], "mode": p[13], "running": bool(p[14]),
                "emergency_latched": bool(p[15]), "boot_id": struct.unpack_from("<I", p, 16)[0],
                "uptime_ms": struct.unpack_from("<I", p, 20)[0], "desired_rate_x100": struct.unpack_from("<H", p, 24)[0],
                "generated_rate_x100": struct.unpack_from("<H", p, 26)[0], "sent_rate_x100": struct.unpack_from("<H", p, 28)[0],
                "rssi": struct.unpack_from("<b", p, 30)[0], "generated": struct.unpack_from("<Q", p, 32)[0],
                "sendto_ok": struct.unpack_from("<Q", p, 40)[0], "socket_errors": struct.unpack_from("<Q", p, 48)[0],
                "queue_drops": struct.unpack_from("<Q", p, 56)[0], "stale_drops": struct.unpack_from("<Q", p, 64)[0],
                "injected_drops": struct.unpack_from("<Q", p, 72)[0], "queue_depth": struct.unpack_from("<H", p, 88)[0],
                "queue_high_water": struct.unpack_from("<H", p, 90)[0], "lease_sequence": struct.unpack_from("<I", p, 92)[0],
                "lease_remaining_ms": struct.unpack_from("<I", p, 96)[0], "free_heap": struct.unpack_from("<I", p, 100)[0],
                "min_free_heap": struct.unpack_from("<I", p, 104)[0], "reconnect_count": struct.unpack_from("<I", p, 108)[0],
                "delta_amp": struct.unpack_from("<f", p, 112)[0], "std_dev": struct.unpack_from("<f", p, 116)[0],
                "sad_value": struct.unpack_from("<f", p, 120)[0], "feature_timestamp_ms": struct.unpack_from("<I", p, 124)[0],
                "invalid_commands": struct.unpack_from("<I", p, 128)[0], "lease_age_ms": struct.unpack_from("<I", p, 132)[0],
                "firmware_version": p[136:144].split(b"\0", 1)[0].decode("ascii", "replace")}
    if t == TELEM_DISCOVERY_RESPONSE:
        if p[15] & ~0x01:
            raise ProtocolError("invalid discovery flags")
        return {"epoch": struct.unpack_from("<I", p, 0)[0], "slot": struct.unpack_from("<H", p, 4)[0],
                "node_id": p[6], "zone_id": struct.unpack_from("<H", p, 7)[0], "uid": _uid(p[9:15]), "flags": p[15]}
    if t == TELEM_ALERT_SUMMARY:
        return {"uid": _uid(p[:6]), "node_id": p[6], "alert_level": p[7], "zone_id": struct.unpack_from("<H", p, 8)[0],
                "flags": struct.unpack_from("<H", p, 10)[0], "boot_id": struct.unpack_from("<I", p, 12)[0],
                "alert_sequence": struct.unpack_from("<I", p, 16)[0], "timestamp_ms": struct.unpack_from("<I", p, 20)[0],
                "pending_body_length": struct.unpack_from("<H", p, 24)[0], "desired_rate_x100": struct.unpack_from("<H", p, 26)[0],
                "reason_bits": struct.unpack_from("<I", p, 28)[0]}
    raise ProtocolError(f"unsupported telemetry type {t}")


def _validate_control_payload(command: ControlCommand) -> None:
    """Mirror the S3 command decoder; reject malformed/reserved values pre-wire."""
    size = len(command.payload)
    expected = {
        CMD_SET_MODE: 1, CMD_SET_STATE: 1, CMD_SET_SCENARIO: 1,
        CMD_SET_RATE: 2, CMD_SET_PROFILE_PARAMS: 60, CMD_START: 0,
        CMD_PAUSE: 0, CMD_RESET: 0, CMD_GRANT: 12,
        CMD_DISCOVERY_WINDOW: 13, CMD_SET_FAULTS: 14, CMD_PING: 0,
        CMD_GRANT_V2: 20, CMD_SET_FEATURE_BODY: 3,
    }
    if command.command_type not in expected:
        raise ValueError("unsupported control command type")
    if size != expected[command.command_type]:
        raise ValueError("invalid control payload length")
    if command.target_kind not in (TARGET_NODE, TARGET_ZONE, TARGET_ALL_LAB):
        raise ValueError("invalid control target kind")
    p = command.payload
    if command.command_type == CMD_SET_MODE and p[0] > 2:
        raise ValueError("invalid node mode")
    if command.command_type == CMD_SET_STATE and p[0] > 5:
        raise ValueError("invalid operational state")
    if command.command_type == CMD_SET_SCENARIO and p[0] > 8:
        raise ValueError("invalid synthetic scenario")
    if command.command_type == CMD_SET_RATE:
        rate = struct.unpack("<H", p)[0]
        if not 1 <= rate <= 100:
            raise ValueError("invalid feature rate")
    if command.command_type == CMD_SET_PROFILE_PARAMS:
        if p[1:4] != b"\0\0\0" or p[0] > 8:
            raise ValueError("invalid profile params reserved/profile")
        if not all(math.isfinite(value) for value in struct.unpack_from("<7f", p, 4)):
            raise ValueError("non-finite profile params")
    if command.command_type == CMD_GRANT_V2:
        grant_id, packets, byte_limit, duration, rate, flags = struct.unpack("<IIIIHH", p)
        if not grant_id or not packets or byte_limit < 182 or not duration or not 1 <= rate <= 1000:
            raise ValueError("invalid GRANT_V2 limits")
        if flags & ~GRANT_V2_REPLACE:
            raise ValueError("GRANT_V2 reserved flags must be zero")
    elif command.command_type == CMD_SET_FEATURE_BODY:
        policy, body_len = struct.unpack("<BH", p)
        if policy == 0 and body_len not in (150, 175, 200):
            raise ValueError("fixed body length must be 150, 175, or 200")
        if policy in (1, 2) and not 150 <= body_len <= 200:
            raise ValueError("variable/scenario body default must be 150..200")
        if policy not in (0, 1, 2):
            raise ValueError("invalid body policy")
    elif command.command_type == CMD_SET_FAULTS:
        if p[0] > 100 or p[1] > 100 or p[2] > 100:
            raise ValueError("invalid fault percentage")
        if struct.unpack_from("<H", p, 4)[0] > struct.unpack_from("<H", p, 6)[0]:
            raise ValueError("invalid fault jitter range")
        if p[12] not in (0, 1) or p[13] not in (0, 1):
            raise ValueError("invalid fault flags")
    elif command.command_type == CMD_DISCOVERY_WINDOW:
        _, zone, slots, slot_ms, guard_ms, reserved = struct.unpack("<IHHHHB", p)
        if reserved or not slots or not 2 <= slot_ms <= 10000 or guard_ms >= slot_ms:
            raise ValueError("invalid discovery window")
        if command.target_kind == TARGET_ZONE and zone != command.target_zone:
            raise ValueError("discovery zone mismatch")


def encode_control(command: ControlCommand, controller_boot_id: int, sequence: int,
                   issued_at_ms: int, hmac_key: str = "") -> bytes:
    if not 0 <= command.target_id <= 254 or not 0 <= command.target_zone <= 65535:
        raise ValueError("invalid control target")
    if len(command.payload) > 222:
        raise ValueError("control payload exceeds firmware datagram cap")
    _validate_control_payload(command)
    flags = 1 if hmac_key else 0
    frame = bytearray(CONTROL_HEADER_SIZE + len(command.payload))
    struct.pack_into("<IBBBBHBBHIIIII", frame, 0, SIM_PROTOCOL_MAGIC, SIM_PROTOCOL_VERSION,
                     command.command_type, flags, CONTROL_HEADER_SIZE, len(command.payload),
                     command.target_kind, command.target_id, command.target_zone,
                     controller_boot_id, sequence, command.lease_ms, issued_at_ms, 0)
    frame[CONTROL_HEADER_SIZE:] = command.payload
    struct.pack_into("<I", frame, 30, crc32(frame))
    if not hmac_key:
        return bytes(frame)
    tag = hmac.new(hmac_key.encode("utf-8"), frame, hashlib.sha256).digest()[:CONTROL_HMAC_SIZE]
    return bytes(frame + tag)


def encode_grant_v2(grant_id: int, max_packets: int, max_bytes: int, duration_ms: int,
                    max_rate_x100: int, flags: int = 0) -> bytes:
    if not (grant_id and max_packets and max_bytes >= 182 and duration_ms and 1 <= max_rate_x100 <= 1000):
        raise ValueError("invalid GRANT_V2 limits")
    if flags & ~GRANT_V2_REPLACE:
        raise ValueError("GRANT_V2 reserved flags must be zero")
    return struct.pack("<IIIIHH", grant_id, max_packets, max_bytes, duration_ms, max_rate_x100, flags)
