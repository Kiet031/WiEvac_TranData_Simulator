from __future__ import annotations

import asyncio
import struct
import time
from types import SimpleNamespace

import pytest

from wievac_pi.config import Settings
from wievac_pi.models import (
    CommandState,
    ControlCommand,
    Lifecycle,
    NodeSnapshot,
    OperatingMode,
)
from wievac_pi.protocol.codec import (
    CMD_GRANT_V2,
    CMD_SET_FEATURE_BODY,
    TARGET_NODE,
    ProtocolError,
    encode_control,
    encode_grant_v2,
    parse_feature,
    parse_telemetry,
)
from wievac_pi.service import ControllerService

from test_protocol import v2


def test_all_structured_body_lengths_are_unbatched_and_coherent() -> None:
    for body_length in range(150, 201):
        observation = parse_feature(v2(body_length), "10.42.0.2", 1)
        assert observation.sample_count == 1
        assert observation.synthetic_value_count == (body_length - 40) // 2
        assert observation.total_length == body_length + 32


def test_control_reserved_values_and_body_policies_are_rejected_consistently() -> None:
    with pytest.raises(ValueError):
        encode_grant_v2(1, 1, 232, 1000, 100, 0x0002)
    for policy, body_length in ((0, 150), (0, 175), (0, 200), (1, 175), (2, 175)):
        command = ControlCommand(
            CMD_SET_FEATURE_BODY,
            TARGET_NODE,
            1,
            1,
            struct.pack("<BH", policy, body_length),
        )
        assert len(encode_control(command, 1, 1, 1)) == 37
    with pytest.raises(ValueError):
        encode_control(
            ControlCommand(
                CMD_SET_FEATURE_BODY,
                TARGET_NODE,
                1,
                1,
                struct.pack("<BH", 3, 175),
            ),
            1,
            1,
            1,
        )


def test_unknown_error_status_and_ack_reserved_bytes_are_rejected() -> None:
    def telemetry(message_type: int, payload: bytes) -> bytes:
        import zlib
        frame = bytearray(16 + len(payload))
        struct.pack_into("<IBBHI", frame, 0, 0x43535657, 1, message_type, len(payload), 1)
        frame[16:] = payload
        struct.pack_into("<I", frame, 12, zlib.crc32(frame) & 0xFFFFFFFF)
        return bytes(frame)

    with pytest.raises(ProtocolError):
        parse_telemetry(telemetry(5, b""), "10.42.0.2", 1)
    bad_ack = bytearray(16)
    bad_ack[11] = 1
    with pytest.raises(ProtocolError):
        parse_telemetry(telemetry(2, bytes(bad_ack)), "10.42.0.2", 1)


def _service_with_node() -> tuple[ControllerService, NodeSnapshot]:
    service = ControllerService(
        Settings(
            mode="MANUAL",
            require_control_hmac=False,
            unsafe_allow_crc_only_control=True,
            experiment_max_duration_seconds=5,
        )
    )
    service.mode = OperatingMode.MANUAL
    node = NodeSnapshot(
        "10:20:30:40:50:60",
        1,
        1,
        "10.42.0.2",
        lifecycle=Lifecycle.ONLINE,
        last_seen_ns=time.monotonic_ns(),
        reported_mode=2,
        reported_state=2,
        reported_profile=0,
        latest_body_length=175,
        latest_health={"desired_rate_x100": 100},
    )
    service.registry.nodes[node.uid] = node
    return service, node


def _acked_pending() -> SimpleNamespace:
    return SimpleNamespace(state=CommandState.ACKED)


def test_experiment_success_restores_snapshot_and_clears_faults() -> None:
    async def run() -> None:
        service, node = _service_with_node()
        commands: list[ControlCommand] = []

        async def dispatch(command: ControlCommand, *_: object) -> SimpleNamespace:
            commands.append(command)
            return _acked_pending()

        service.dispatch = dispatch  # type: ignore[method-assign]
        experiment = await service.start_experiment(
            operator="test",
            node_uids=[node.uid],
            scenario=6,
            duration_s=1,
            expected_rate_hz=5,
            body_size="variable",
            loss_percent=100,
        )
        await service.experiment_tasks[experiment["id"]]
        assert experiment["state"] == "COMPLETED"
        assert experiment["cleanup"]["dirty_nodes"] == []
        assert [item.command_type for item in commands[:4]] == [14, 11, 3, 4]
        cleanup_types = [item.command_type for item in commands[4:]]
        assert cleanup_types == [11, 14, 4, 3, 2, 1, 6]
        assert commands[4].payload == b"\0" * 14

    asyncio.run(run())


def test_experiment_cancel_still_cleans_up() -> None:
    async def run() -> None:
        service, node = _service_with_node()

        async def dispatch(*_: object) -> SimpleNamespace:
            return _acked_pending()

        service.dispatch = dispatch  # type: ignore[method-assign]
        experiment = await service.start_experiment(
            operator="test",
            node_uids=[node.uid],
            scenario=1,
            duration_s=5,
            expected_rate_hz=5,
            body_size="175",
            loss_percent=0,
        )
        await asyncio.sleep(0.02)
        assert service.stop_experiment(experiment["id"])
        await asyncio.gather(
            service.experiment_tasks[experiment["id"]], return_exceptions=True
        )
        assert experiment["state"] == "COMPLETED"
        assert experiment["result"]["cancelled"]
        assert experiment["cleanup"]["attempted"]

    asyncio.run(run())


def test_pressure_and_latency_are_separated_and_clock_safe() -> None:
    service, _ = _service_with_node()
    service._calculate_pressure()
    dimensions = service.pressure.dimensions
    assert set(dimensions) == {"ingress", "queues", "s3", "control", "runtime"}
    snapshot = service.snapshot()
    assert snapshot["latency"]["node_to_pi_one_way"] is None
    assert "monotonic clocks" in snapshot["latency"]["node_to_pi_note"]
    defaults = snapshot["defaults"]
    assert defaults["recommended_node_mode"] == "HYBRID"
    assert defaults["feature"][3]["base_hz"] == 1
    assert defaults["feature"][3]["granted_hz"] == 10
    assert defaults["security"]["unsafe_crc_only"]


def test_pi_restart_marks_interrupted_experiment_dirty(tmp_path) -> None:
    async def run() -> None:
        database = str(tmp_path / "restart.sqlite3")
        settings = Settings(
            sqlite_path=database,
            feature_port=0,
            telemetry_port=0,
            control_port=0,
            require_control_hmac=False,
            unsafe_allow_crc_only_control=True,
        )
        first = ControllerService(settings)
        interrupted = {
            "id": "interrupted",
            "nodes": ["10:20:30:40:50:60"],
            "state": "RUNNING",
            "cleanup": {"attempted": False, "dirty_nodes": [], "errors": []},
            "snapshots": {},
        }
        await first.storage.save_experiment(interrupted)
        restarted = ControllerService(settings)
        await restarted.start()
        try:
            restored = restarted.experiments["interrupted"]
            assert restored["state"] == "COMPLETED_DIRTY"
            assert restored["cleanup"]["dirty_nodes"] == interrupted["nodes"]
            assert "restarted" in restored["cleanup"]["errors"][0]
        finally:
            await restarted.stop()

    asyncio.run(run())
