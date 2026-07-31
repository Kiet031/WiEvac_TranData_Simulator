from __future__ import annotations

import asyncio
import sqlite3
import time
from datetime import UTC, datetime, timedelta

import pytest
from fastapi.testclient import TestClient

from wievac_pi.api import create_app
from wievac_pi.auth import AuthStore
from wievac_pi.config import Settings
from wievac_pi.models import (
    AlertEvent,
    CommandState,
    ControlCommand,
    GrantV2,
    OperatingMode,
    PressureLevel,
    Priority,
    TelemetryEnvelope,
)
from wievac_pi.protocol.codec import (
    CMD_DISCOVERY_WINDOW,
    CMD_PING,
    TARGET_NODE,
    TELEM_ACK,
    TELEM_HELLO,
)
from wievac_pi.registry import NodeRegistry
from wievac_pi.service import ControllerService
from wievac_pi.storage import StorageWriter
from wievac_pi.models import FeatureObservation


UID = "10:20:30:40:50:60"


def telemetry(
    uid: str = UID,
    source: str = "10.42.0.2",
    node_id: int = 7,
    boot_id: int = 9,
) -> TelemetryEnvelope:
    return TelemetryEnvelope(
        TELEM_HELLO,
        1,
        source,
        2_000_000_000,
        "2026-01-01T00:00:00+00:00",
        b"",
        {
            "uid": uid,
            "node_id": node_id,
            "zone_id": 1,
            "boot_id": boot_id,
            "device_type": 2,
            "label": "s3",
        },
    )


def feature(source: str = "10.42.0.2", boot_id: int = 9) -> FeatureObservation:
    return FeatureObservation(
        7,
        1,
        source,
        2,
        "STRUCTURED_SYNTHETIC_BODY_V2",
        1,
        boot_id,
        1,
        1_900_000_000,
        "2026-01-01T00:00:00+00:00",
        182,
        150,
        1.0,
        2.0,
        3.0,
        1,
        3,
        body_schema="structured-synthetic-v2",
        sample_count=1,
        synthetic_value_count=55,
        synthetic_seed=0x10203040,
    )


def test_pre_hello_feature_is_bounded_and_merged_only_after_uid_mapping() -> None:
    registry = NodeRegistry(orphan_capacity=2, orphan_ttl_ms=1500)
    assert registry.on_feature(feature()) is None
    assert not registry.nodes and len(registry.orphans) == 1
    node = registry.on_telemetry(telemetry())
    assert node is not None and node.uid == UID
    assert node.packet_count == 1 and not registry.orphans


def test_duplicate_logical_ids_do_not_merge_full_uids() -> None:
    registry = NodeRegistry()
    first = registry.on_telemetry(telemetry())
    second = registry.on_telemetry(
        telemetry("aa:bb:cc:dd:ee:ff", "10.42.0.3")
    )
    assert first is not second and len(registry.nodes) == 2
    assert "duplicate logical node ID" in first.warnings
    assert "duplicate logical node ID" in second.warnings


def test_alert_level_two_is_emergency_critical_and_source_bound() -> None:
    registry = NodeRegistry()
    node = registry.on_telemetry(telemetry())
    alert = AlertEvent(UID, 7, 1, 9, 1, 2, 0, 1, 1000, "now")
    assert registry.on_alert(alert, "10.42.0.99", 3_000_000_000) is None
    accepted = registry.on_alert(alert, "10.42.0.2", 3_000_000_000)
    assert accepted is node
    assert accepted.priority == Priority.CRITICAL
    assert accepted.inferred_state.value == "EMERGENCY"


class FakeTransport:
    def __init__(self) -> None:
        self.frames: list[tuple[bytes, tuple[str, int]]] = []

    def sendto(self, frame: bytes, target: tuple[str, int]) -> None:
        self.frames.append((frame, target))


def test_ack_must_match_source_ip_and_uid_binding() -> None:
    async def run() -> None:
        settings = Settings(
            require_control_hmac=False,
            unsafe_allow_crc_only_control=True,
            mode="MANUAL",
            control_ack_timeout_ms=10,
            control_retry_count=0,
        )
        service = ControllerService(settings)
        service.mode = OperatingMode.MANUAL
        node = service.registry.on_telemetry(telemetry())
        service.control_transport = FakeTransport()  # type: ignore[assignment]
        pending = await service.dispatch(
            ControlCommand(CMD_PING, TARGET_NODE, 7, 1, reason="test"),
            UID,
            node.source_ip,
        )
        wrong = TelemetryEnvelope(
            TELEM_ACK,
            1,
            "10.42.0.99",
            time.monotonic_ns(),
            "now",
            b"",
            {
                "controller_boot_id": pending.controller_boot_id,
                "command_sequence": pending.sequence,
                "status": 0,
                "duplicate": False,
            },
        )
        service._handle_ack(wrong)
        assert not pending.acked
        right = TelemetryEnvelope(
            TELEM_ACK,
            2,
            "10.42.0.2",
            time.monotonic_ns(),
            "now",
            b"",
            wrong.data,
        )
        service._handle_ack(right)
        assert pending.acked and pending.state == CommandState.ACKED
        await asyncio.sleep(0)

    asyncio.run(run())


def test_critical_pressure_keeps_minimum_critical_grant() -> None:
    async def run() -> None:
        settings = Settings(
            require_control_hmac=False,
            unsafe_allow_crc_only_control=True,
            mode="AUTOMATIC",
            control_ack_timeout_ms=10,
            control_retry_count=0,
            critical_min_rate_x100=200,
        )
        service = ControllerService(settings)
        service.mode = OperatingMode.AUTOMATIC
        node = service.registry.on_telemetry(telemetry())
        event = AlertEvent(UID, 7, 1, 9, 1, 2, 0, 1, 1000, "now")
        service.registry.on_alert(event, "10.42.0.2", time.monotonic_ns())
        service.pressure.level = PressureLevel.CRITICAL
        service.control_transport = FakeTransport()  # type: ignore[assignment]
        service.alerts_pending[UID] = event
        service.alert_event.set()
        task = asyncio.create_task(service._orchestrator())
        await asyncio.sleep(0.02)
        task.cancel()
        await asyncio.gather(task, return_exceptions=True)
        assert node.current_grant is not None
        assert node.current_grant.max_rate_x100 == 200

    asyncio.run(run())


def test_pressure_critical_escalates_immediately_and_deescalates_after_dwell() -> None:
    service = ControllerService(Settings())
    service.event_loop_lag_ms = 150
    service._calculate_pressure()
    assert service.pressure.level == PressureLevel.CRITICAL
    service.event_loop_lag_ms = 0
    service._calculate_pressure()
    assert service.pressure.level == PressureLevel.CRITICAL
    service._pressure_candidate_since_ns -= (
        service.settings.pressure_exit_dwell_seconds + 1
    ) * 1_000_000_000
    service._calculate_pressure()
    assert service.pressure.level == PressureLevel.LOW


def test_retention_deletes_only_old_rows(tmp_path) -> None:
    path = str(tmp_path / "events.sqlite3")
    storage = StorageWriter(path, 4, retention_days=2)
    storage._init()
    old = (datetime.now(UTC) - timedelta(days=3)).isoformat()
    fresh = datetime.now(UTC).isoformat()
    storage._write(
        [
            {"utc": old, "kind": "old"},
            {"utc": fresh, "kind": "fresh"},
        ]
    )
    assert storage._cleanup() == 1
    with sqlite3.connect(path) as db:
        assert db.execute("SELECT count(*) FROM events").fetchone()[0] == 1


def test_api_auth_rbac_csrf_and_dashboard_assets(tmp_path) -> None:
    path = str(tmp_path / "api.sqlite3")
    secret = "s" * 32
    auth = AuthStore(path, secret)
    auth.create_user("admin", "correct-horse-battery", "admin")
    auth.create_user("viewer", "correct-horse-staple", "user")
    service = ControllerService(Settings(sqlite_path=path, session_secret=secret))
    app = create_app(service)

    with TestClient(app) as client:
        assert client.get("/api/v1/system").status_code == 401
        login = client.post(
            "/api/v1/auth/login",
            json={"username": "admin", "password": "correct-horse-battery"},
        )
        assert login.status_code == 200
        body = {
            "mode": "MANUAL",
            "reason": "bounded API test",
            "lease_seconds": 2,
        }
        assert client.post("/api/v1/mode", json=body).status_code == 403
        csrf = login.json()["csrf"]
        changed = client.post(
            "/api/v1/mode", json=body, headers={"X-WiEvac-CSRF": csrf}
        )
        assert changed.status_code == 200
        assert changed.json()["mode"] == "MANUAL"
        page = client.get("/")
        assert page.status_code == 200
        assert "ESP32 Classic" not in page.text

    with TestClient(app) as viewer:
        login = viewer.post(
            "/api/v1/auth/login",
            json={"username": "viewer", "password": "correct-horse-staple"},
        )
        response = viewer.post(
            "/api/v1/mode",
            json=body,
            headers={"X-WiEvac-CSRF": login.json()["csrf"]},
        )
        assert response.status_code == 403


def test_websocket_rejects_anonymous_and_publisher_is_latest_wins() -> None:
    service = ControllerService(
        Settings(session_secret="w" * 32, websocket_queue_size=1, snapshot_hz=5)
    )
    with TestClient(create_app(service)) as client:
        with pytest.raises(Exception):
            with client.websocket_connect("/ws/live") as websocket:
                websocket.receive_text()

    async def run() -> None:
        queue = service.subscribe()
        task = asyncio.create_task(service._snapshot_publisher())
        await asyncio.sleep(0.45)
        task.cancel()
        await asyncio.gather(task, return_exceptions=True)
        assert queue.qsize() == 1
        assert service.counters["web_queue_drops"] >= 1
        item = queue.get_nowait()
        assert "events" in item and "nodes" in item
        service.unsubscribe(queue)
        assert not service.web_clients

    asyncio.run(run())


def test_discovery_broadcast_reaches_unknown_s3_nodes() -> None:
    async def run() -> None:
        service = ControllerService(
            Settings(
                require_control_hmac=False,
                unsafe_allow_crc_only_control=True,
                mode="MANUAL",
                discovery_broadcast="10.42.0.255",
                control_ack_timeout_ms=10,
                control_retry_count=0,
            )
        )
        service.mode = OperatingMode.MANUAL
        transport = FakeTransport()
        service.control_transport = transport  # type: ignore[assignment]
        pending = await service.discovery(1)
        assert not service.registry.nodes
        assert pending.target_uid is None
        assert pending.command.command_type == CMD_DISCOVERY_WINDOW
        await asyncio.sleep(0)
        assert transport.frames[0][1] == ("10.42.0.255", 8889)
        await asyncio.sleep(0.02)

    asyncio.run(run())


def test_housekeeping_expires_override_pending_grant_and_alert() -> None:
    async def run() -> None:
        settings = Settings(
            require_control_hmac=False,
            unsafe_allow_crc_only_control=True,
            mode="MANUAL",
            control_ack_timeout_ms=10,
            control_retry_count=0,
            alert_timeout_seconds=1,
        )
        service = ControllerService(settings)
        service.mode = OperatingMode.MANUAL
        node = service.registry.on_telemetry(telemetry())
        service.control_transport = FakeTransport()  # type: ignore[assignment]
        pending = await service.dispatch(
            ControlCommand(CMD_PING, TARGET_NODE, 7, 1, reason="expiry test"),
            UID,
            node.source_ip,
        )
        pending.expires_ns = 0
        node.current_grant = GrantV2(1, 2, 414, 1, 500)
        node.grant_started_ns = 0
        alert = AlertEvent(UID, 7, 1, 9, 1, 2, 0, 1, 1000, "now")
        service.registry.on_alert(alert, node.source_ip, time.monotonic_ns())
        node.last_seen_ns = time.monotonic_ns() - 2_000_000_000
        service.set_mode(OperatingMode.OBSERVE_ONLY, "admin", "lease test", 1)
        service.manual_override["expires_ns"] = 0

        task = asyncio.create_task(service._housekeeping())
        await asyncio.sleep(0.02)
        task.cancel()
        await asyncio.gather(task, return_exceptions=True)
        assert not service.pending
        assert node.current_grant is None
        assert node.active_alert is None
        assert service.manual_override is None
        assert service.mode == OperatingMode.MANUAL

    asyncio.run(run())


def test_event_loop_lag_monitor_measures_blocking() -> None:
    async def run() -> None:
        service = ControllerService(Settings())
        task = asyncio.create_task(service._lag_monitor())
        await asyncio.sleep(0)
        time.sleep(0.15)
        await asyncio.sleep(0.02)
        task.cancel()
        await asyncio.gather(task, return_exceptions=True)
        assert service.event_loop_lag_ms >= 30

    asyncio.run(run())


def test_experiment_dispatches_body_fault_scenario_and_rate() -> None:
    async def run() -> None:
        service = ControllerService(
            Settings(
                require_control_hmac=False,
                unsafe_allow_crc_only_control=True,
                mode="MANUAL",
                control_ack_timeout_ms=10,
                control_retry_count=0,
                experiment_max_duration_seconds=5,
            )
        )
        service.mode = OperatingMode.MANUAL
        service.registry.on_telemetry(telemetry())
        transport = FakeTransport()
        service.control_transport = transport  # type: ignore[assignment]
        run = await service.start_experiment(
            operator="admin",
            node_uids=[UID],
            scenario=6,
            duration_s=1,
            expected_rate_hz=5,
            body_size="variable",
            loss_percent=7,
        )
        await asyncio.sleep(1.05)
        await asyncio.gather(
            service.experiment_tasks[run["id"]], return_exceptions=True
        )
        command_types = [frame[0][5] for frame in transport.frames]
        # Without ACKs the transaction must stop during PREPARING and execute
        # cleanup instead of pretending that the experiment ran.
        assert command_types[:2] == [14, 11]
        assert transport.frames[0][0][34:37] == b"\x01\xaf\x00"
        assert run["state"] == "FAILED"
        assert run["cleanup"]["attempted"]
        assert UID in run["cleanup"]["dirty_nodes"]

    asyncio.run(run())
