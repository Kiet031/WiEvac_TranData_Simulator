from __future__ import annotations

import struct
import zlib

from wievac_pi.models import ControlCommand
from wievac_pi.protocol.codec import (CMD_GRANT_V2, FEATURE_V1, FEATURE_V2_MAGIC,
                                      TARGET_NODE, encode_control, encode_grant_v2,
                                      parse_feature, parse_telemetry)

GOLDEN_V2 = {
    150: (0x0D5C7E56, "ff74dcbf83b37222a870a3d47b8156fa70f6ad407d652e8c3a9f12c050124d42"),
    175: (0x915C2D1D, "bca00e3cb26a3765847213528fc5b33bd02df9129aed32c584e27fde455957f3"),
    200: (0x09E93594, "922943c01afbd3d5496a0e80082130026a7f1d918aa149fb2477b9378fcf267b"),
}

def f32(value: float) -> float:
    return struct.unpack("<f", struct.pack("<f", value))[0]

def mix32(value: int) -> int:
    value &= 0xFFFFFFFF
    value ^= value >> 16
    value = (value * 0x7FEB352D) & 0xFFFFFFFF
    value ^= value >> 15
    value = (value * 0x846CA68B) & 0xFFFFFFFF
    return (value ^ (value >> 16)) & 0xFFFFFFFF


def v2(body_len: int = 175) -> bytes:
    synthetic_value_count = (body_len - 40) // 2
    trailer_count = body_len - 40 - synthetic_value_count * 2
    prng = mix32(0x10203040 ^ 0x12345678 ^ (1 << 24) ^ (3 << 16))
    samples = bytearray()
    values = []
    amplitude = 1800
    for index in range(synthetic_value_count):
        prng = mix32(prng ^ ((index * 0x9E3779B9) & 0xFFFFFFFF))
        scaled = ((prng & 0x7FF) - 1024) * amplitude
        value = abs(scaled) // 1024 * (-1 if scaled < 0 else 1)
        values.append(value)
        samples.extend(struct.pack("<h", value))
    count = f32(synthetic_value_count)
    mean = f32(f32(sum(values)) / count)
    variance = f32(
        f32(f32(sum(value * value for value in values)) / count)
        - f32(mean * mean)
    )
    body = bytearray(struct.pack(
        "<IBBBBHHIIffffBBH",
        0x324E5953, 2, 1, 1, 3, body_len, synthetic_value_count,
        0x10203040, 0x12345678,
        f32(f32(max(values) - min(values)) / f32(4096)),
        f32(f32(variance ** 0.5) / f32(2048)),
        f32(
            f32(sum(abs(b - a) for a, b in zip(values, values[1:])))
            / f32(f32(synthetic_value_count - 1) * f32(2048))
        ),
        amplitude / 2048.0, 1, trailer_count, 0,
    ))
    body.extend(samples)
    if trailer_count:
        body.append(mix32(prng ^ body_len) & 0xFF)
    frame = bytearray(32 + body_len)
    struct.pack_into("<IBBBB HBBHHIII", frame, 0, FEATURE_V2_MAGIC, 2, 1, 8, 32, len(frame), 7, 2, 12, 1, 9, 0x12345678, 0xAABBCCDD)
    frame[32:] = body; struct.pack_into("<I", frame, 28, zlib.crc32(frame) & 0xFFFFFFFF)
    return bytes(frame)


def test_feature_v1_and_v2_golden_contract() -> None:
    import hashlib

    legacy = FEATURE_V1.pack(7, 1.0, 2.0, -0.5, 0x12345678)
    assert len(legacy) == 17 and parse_feature(legacy, "10.42.0.2", 1).wire_version == 1
    for size in (150, 175, 200):
        frame = v2(size)
        expected_crc, expected_sha256 = GOLDEN_V2[size]
        assert struct.unpack_from("<I", frame, 28)[0] == expected_crc
        assert hashlib.sha256(frame).hexdigest() == expected_sha256
        observation = parse_feature(frame, "10.42.0.2", 1)
        assert observation.total_length == size + 32
        assert observation.sequence == 9 and observation.boot_id == 0xAABBCCDD
        assert observation.body_schema == "structured-synthetic-v2"
        assert observation.sample_count == 1
        assert observation.synthetic_value_count == (size - 40) // 2


def test_v2_crc_and_reserved_flags_are_rejected() -> None:
    bad = bytearray(v2()); bad[40] ^= 1
    try: parse_feature(bytes(bad), "10.42.0.2", 1)
    except ValueError as error: assert "CRC" in str(error)
    else: raise AssertionError("corrupt CRC accepted")
    batched = bytearray(v2()); batched[6] |= 0x04
    struct.pack_into("<I", batched, 28, 0)
    struct.pack_into("<I", batched, 28, zlib.crc32(batched) & 0xFFFFFFFF)
    try: parse_feature(bytes(batched), "10.42.0.2", 1)
    except ValueError: pass
    else: raise AssertionError("unsupported batched FEATURE accepted")
    zero = bytearray(v2()); struct.pack_into("<H", zero, 14, 0)
    struct.pack_into("<I", zero, 28, 0)
    struct.pack_into("<I", zero, 28, zlib.crc32(zero) & 0xFFFFFFFF)
    try: parse_feature(bytes(zero), "10.42.0.2", 1)
    except ValueError: pass
    else: raise AssertionError("zero FEATURE sample_count accepted")


def test_unknown_v2_encoding_is_rejected_without_reinterpretation() -> None:
    frame = bytearray(v2())
    frame[11] = 99
    struct.pack_into("<I", frame, 28, 0)
    struct.pack_into("<I", frame, 28, zlib.crc32(frame) & 0xFFFFFFFF)
    try:
        parse_feature(bytes(frame), "10.42.0.2", 1)
    except ValueError as error:
        assert "encoding" in str(error)
    else:
        raise AssertionError("unknown encoding was silently accepted")


def test_control_grant_v2_is_exact_20_bytes() -> None:
    payload = encode_grant_v2(1, 3, 696, 3000, 500)
    assert len(payload) == 20
    frame = encode_control(ControlCommand(CMD_GRANT_V2, TARGET_NODE, 7, 12, payload), 9, 10, 11)
    assert len(frame) == 54 and struct.unpack_from("<I", frame, 0)[0] == 0x43535657


def test_health_compact_golden_layout() -> None:
    payload = bytearray(64); payload[:6] = bytes.fromhex("102030405060")
    payload[6], payload[7] = 7, 2; struct.pack_into("<H", payload, 8, 12); struct.pack_into("<f", payload, 52, 1.25)
    packet = bytearray(80); struct.pack_into("<IBBHI", packet, 0, 0x43535657, 1, 6, 64, 1); packet[16:] = payload; struct.pack_into("<I", packet, 12, zlib.crc32(packet) & 0xFFFFFFFF)
    decoded = parse_telemetry(bytes(packet), "10.42.0.2", 1)
    assert decoded.data["uid"] == "10:20:30:40:50:60" and decoded.data["delta_amp"] == 1.25
