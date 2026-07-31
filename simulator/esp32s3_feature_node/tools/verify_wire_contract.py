"""Host smoke test for the documented WiEvac wire contracts.

This is a development test under the firmware simulator project, not Pi runtime.
"""

from __future__ import annotations

import math
import struct
import zlib


FEATURE = struct.Struct("<BfffI")
MAGIC = 0x43535657
CONTROL_HEADER_SIZE = 34
TELEMETRY_HEADER_SIZE = 16
HEALTH_COMPACT_SIZE = 64
FEATURE_V2_MAGIC = 0x32564657
FEATURE_V2_HEADER_SIZE = 32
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


def make_v2(body_len: int) -> bytes:
    assert 150 <= body_len <= 200
    synthetic_value_count = (body_len - 40) // 2
    trailer_count = body_len - 40 - synthetic_value_count * 2
    prng = mix32(0x10203040 ^ 0x12345678 ^ (1 << 24) ^ (3 << 16))
    samples = bytearray()
    values = []
    amplitude = 1800
    for index in range(synthetic_value_count):
        prng = mix32(prng ^ ((index * 0x9E3779B9) & 0xFFFFFFFF))
        value = (((prng & 0x7FF) - 1024) * amplitude)
        value = abs(value) // 1024 * (-1 if value < 0 else 1)
        values.append(value)
        samples.extend(struct.pack("<h", value))
    count = f32(synthetic_value_count)
    mean = f32(f32(sum(values)) / count)
    variance = f32(
        f32(f32(sum(value * value for value in values)) / count)
        - f32(mean * mean)
    )
    delta = f32(f32(max(values) - min(values)) / f32(4096))
    std = f32(f32(math.sqrt(max(0.0, variance))) / f32(2048))
    sad = f32(
        f32(sum(abs(b - a) for a, b in zip(values, values[1:])))
        / f32(f32(synthetic_value_count - 1) * f32(2048))
    )
    body = struct.pack(
        "<IBBBBHHIIffffBBH",
        0x324E5953, 2, 1, 1, 3, body_len, synthetic_value_count,
        0x10203040, 0x12345678, delta, std, sad, amplitude / 2048.0,
        1, trailer_count, 0,
    ) + bytes(samples)
    if trailer_count:
        body += bytes((mix32(prng ^ body_len) & 0xFF,))
    frame = bytearray(FEATURE_V2_HEADER_SIZE + body_len)
    struct.pack_into("<IBBBB HBBHHIII", frame, 0,
                     FEATURE_V2_MAGIC, 2, 1, 0x08, FEATURE_V2_HEADER_SIZE,
                     len(frame), 7, 2, 12, 1, 9, 0x12345678, 0xAABBCCDD)
    frame[32:] = body
    struct.pack_into("<I", frame, 28, crc32(frame))
    return bytes(frame)


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def main() -> None:
    import hashlib

    feature = FEATURE.pack(7, 1.0, 2.0, -0.5, 0x12345678)
    assert len(feature) == 17
    assert feature.hex() == "070000803f00000040000000bf78563412"
    values = FEATURE.unpack(feature)
    assert values[0] == 7 and values[4] == 0x12345678
    assert all(math.isfinite(value) for value in values[1:4])

    for body_len, total in ((150, 182), (175, 207), (200, 232)):
        v2 = make_v2(body_len)
        assert len(v2) == total
        assert struct.unpack_from("<I", v2, 0)[0] == FEATURE_V2_MAGIC
        assert v2[4:8] == bytes((2, 1, 0x08, 32))
        assert struct.unpack_from("<H", v2, 8)[0] == total
        assert struct.unpack_from("<I", v2, 16)[0] == 9
        assert struct.unpack_from("<I", v2, 24)[0] == 0xAABBCCDD
        assert v2[11] == 2
        assert struct.unpack_from("<I", v2, 32)[0] == 0x324E5953
        assert struct.unpack_from("<H", v2, 40)[0] == body_len
        assert struct.unpack_from("<H", v2, 42)[0] == (body_len - 40) // 2
        assert struct.unpack_from("<H", v2, 14)[0] == 1
        check = bytearray(v2)
        stored = struct.unpack_from("<I", check, 28)[0]
        expected_crc, expected_sha256 = GOLDEN_V2[body_len]
        assert stored == expected_crc
        assert hashlib.sha256(v2).hexdigest() == expected_sha256
        struct.pack_into("<I", check, 28, 0)
        assert stored == crc32(check)
        check[40] ^= 1
        assert stored != crc32(check)

    header = bytearray(CONTROL_HEADER_SIZE + 1)
    struct.pack_into("<I", header, 0, MAGIC)
    struct.pack_into("<BBBBHBBHIIII", header, 4, 1, 2, 0,
                     CONTROL_HEADER_SIZE, 1, 1, 7, 1,
                     0x11111111, 4, 1000, 0)
    header[CONTROL_HEADER_SIZE] = 3
    struct.pack_into("<I", header, 30, crc32(header))
    stored_crc = struct.unpack_from("<I", header, 30)[0]
    check = bytearray(header)
    struct.pack_into("<I", check, 30, 0)
    assert stored_crc == crc32(check)

    compact = bytearray(HEALTH_COMPACT_SIZE)
    compact[0:6] = bytes.fromhex("102030405060")
    struct.pack_into(
        "<BBHBBBBHIHHHbBIIIIIIfff",
        compact,
        6,
        7,  # node
        2,  # ESP32-S3
        12,  # zone
        1,  # profile
        3,  # WATCH
        1,  # HEALTHY
        2,  # HYBRID
        0x0017,  # latch + grant + low latency + fault
        1000,
        500,
        500,
        475,
        -42,
        1,
        10,
        9,
        1,
        2,
        3,
        4,
        1.25,
        0.5,
        0.75,
    )
    assert len(compact) == 64
    assert compact[0:10].hex() == "10203040506007020c00"
    assert struct.unpack_from("<H", compact, 14)[0] == 0x0017
    assert struct.unpack_from("<I", compact, 28)[0] == 10
    assert struct.unpack_from("<fff", compact, 52) == (1.25, 0.5, 0.75)

    telemetry = bytearray(TELEMETRY_HEADER_SIZE) + compact
    struct.pack_into("<IBBHI", telemetry, 0, MAGIC, 1, 6, len(compact), 1)
    struct.pack_into("<I", telemetry, 12, crc32(telemetry))
    assert len(telemetry) == 80
    telemetry_check = bytearray(telemetry)
    telemetry_crc = struct.unpack_from("<I", telemetry_check, 12)[0]
    struct.pack_into("<I", telemetry_check, 12, 0)
    assert telemetry_crc == crc32(telemetry_check)

    print(
        "PASS: V1 <BfffI>=17; V2 body/total=150/182,175/207,200/232; "
        "control CRC; HEALTH_COMPACT=64/80 with golden offsets"
    )


if __name__ == "__main__":
    main()
