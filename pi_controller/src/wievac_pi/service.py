from __future__ import annotations

import asyncio
import math
import os
import secrets
import socket
import struct
import time
from collections import deque
from dataclasses import asdict, dataclass
from datetime import UTC, datetime
from typing import Any

from wievac_pi.analysis.legacy_adapter import LegacyAnalysis
from wievac_pi.config import Settings
from wievac_pi.models import (
    AlertEvent,
    AlertLifecycle,
    CommandState,
    ControlCommand,
    GrantV2,
    Lifecycle,
    NetworkPressureSnapshot,
    OperatingMode,
    PendingCommand,
    PiInferredState,
    PressureLevel,
    Priority,
)
from wievac_pi.protocol.codec import (
    CMD_DISCOVERY_WINDOW,
    CMD_GRANT_V2,
    CMD_SET_FAULTS,
    CMD_SET_FEATURE_BODY,
    CMD_SET_MODE,
    CMD_SET_RATE,
    CMD_SET_SCENARIO,
    CMD_SET_STATE,
    CMD_START,
    TARGET_NODE,
    TARGET_ZONE,
    TELEM_ACK,
    TELEM_ALERT_SUMMARY,
    ProtocolError,
    encode_control,
    encode_grant_v2,
    parse_feature,
    parse_telemetry,
)
from wievac_pi.registry import NodeRegistry
from wievac_pi.storage import StorageWriter


@dataclass(slots=True)
class Datagram:
    data: bytes
    source_ip: str
    received_ns: int
    plane: str


class BoundedDatagramProtocol(asyncio.DatagramProtocol):
    """The callback only timestamps and put_nowait()s into a bounded queue."""

    def __init__(
        self,
        queue: asyncio.Queue[Datagram],
        counters: dict[str, int],
        plane: str,
    ) -> None:
        self.queue = queue
        self.counters = counters
        self.plane = plane

    def datagram_received(self, data: bytes, addr: tuple[str, int]) -> None:
        self.counters[f"{self.plane}_datagrams"] += 1
        self.counters[f"{self.plane}_bytes"] += len(data)
        item = Datagram(bytes(data), addr[0], time.monotonic_ns(), self.plane)
        try:
            self.queue.put_nowait(item)
        except asyncio.QueueFull:
            self.counters["ingress_drops"] += 1
            self.counters[f"{self.plane}_queue_drops"] += 1

    def error_received(self, exc: Exception) -> None:
        self.counters["socket_errors"] += 1


class ControllerService:
    def __init__(self, settings: Settings) -> None:
        self.settings = settings
        self.registry = NodeRegistry(
            settings.orphan_capacity,
            settings.orphan_ttl_ms,
            settings.recent_series_points,
        )
        self.mode = OperatingMode(settings.mode)
        self.feature_queue: asyncio.Queue[Datagram] = asyncio.Queue(
            settings.ingress_queue_size
        )
        self.telemetry_queue: asyncio.Queue[Datagram] = asyncio.Queue(
            settings.ingress_queue_size
        )
        self.alerts_pending: dict[str, AlertEvent] = {}
        self.alert_event = asyncio.Event()
        self.counters: dict[str, int] = {
            "feature_datagrams": 0,
            "feature_bytes": 0,
            "telemetry_datagrams": 0,
            "telemetry_bytes": 0,
            "control_datagrams": 0,
            "control_bytes": 0,
            "ingress_drops": 0,
            "feature_queue_drops": 0,
            "telemetry_queue_drops": 0,
            "socket_errors": 0,
            "parser_errors": 0,
            "analysis_errors": 0,
            "analysis_stale_drops": 0,
            "disallowed_source_drops": 0,
            "orphan_features": 0,
            "orphan_expired": 0,
            "alert_coalesced": 0,
            "alert_drops": 0,
            "command_timeouts": 0,
            "command_rejects": 0,
            "ack_mismatch": 0,
            "web_queue_drops": 0,
        }
        self.analysis: dict[str, LegacyAnalysis] = {}
        self.evidence: dict[str, dict[str, int]] = {}
        self.arrivals: deque[tuple[int, int, bool]] = deque(maxlen=20_000)
        self.parse_latencies_ms: deque[float] = deque(maxlen=10_000)
        self.registry_analysis_latencies_ms: deque[float] = deque(maxlen=10_000)
        self.web_publish_latencies_ms: deque[float] = deque(maxlen=10_000)
        self.ack_rtt_ms: deque[float] = deque(maxlen=10_000)
        self.pending: dict[tuple[int, int, str | None], PendingCommand] = {}
        self.controller_boot_id = secrets.randbits(32) or 1
        self.command_sequence = 0
        self.control_transport: asyncio.DatagramTransport | None = None
        self.control_semaphore = asyncio.Semaphore(settings.control_concurrency)
        self._tasks: list[asyncio.Task] = []
        self._transports: list[asyncio.DatagramTransport] = []
        self.storage = StorageWriter(
            settings.sqlite_path,
            settings.storage_queue_size,
            settings.retention_days,
        )
        self.pressure = NetworkPressureSnapshot(
            PressureLevel.LOW,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            "startup",
            ["startup"],
        )
        self.pressure_history: deque[dict[str, Any]] = deque(maxlen=300)
        self._pressure_candidate = PressureLevel.LOW
        self._pressure_candidate_since_ns = time.monotonic_ns()
        self._pressure_last_counters = dict(self.counters)
        self._pressure_last_process_ns = time.monotonic_ns()
        self._pressure_last_cpu_seconds = time.process_time()
        self.event_loop_lag_ms = 0.0
        self.started_ns = time.monotonic_ns()
        self.web_clients: set[asyncio.Queue[dict[str, Any]]] = set()
        self.experiments: dict[str, dict[str, Any]] = {}
        self.experiment_tasks: dict[str, asyncio.Task] = {}
        self.manual_override: dict[str, Any] | None = None
        self._critical_last_grant_ns: dict[str, int] = {}
        self._critical_fairness_epoch_ns = time.monotonic_ns()

    async def start(self) -> None:
        for run in await self.storage.load_experiments(
            self.settings.experiment_max_runs
        ):
            if run.get("state") in {
                "PREPARING", "RUNNING", "CANCELLING", "CLEANING_UP"
            }:
                run["state"] = "COMPLETED_DIRTY"
                cleanup = run.setdefault(
                    "cleanup", {"attempted": False, "dirty_nodes": [], "errors": []}
                )
                cleanup["dirty_nodes"] = list(run.get("nodes", []))
                cleanup.setdefault("errors", []).append(
                    "Pi controller restarted before cleanup confirmation"
                )
                await self.storage.save_experiment(run)
            self.experiments[run["id"]] = run
        loop = asyncio.get_running_loop()
        for host, port, queue, plane in (
            (
                self.settings.feature_bind,
                self.settings.feature_port,
                self.feature_queue,
                "feature",
            ),
            (
                self.settings.telemetry_bind,
                self.settings.telemetry_port,
                self.telemetry_queue,
                "telemetry",
            ),
        ):
            transport, _ = await loop.create_datagram_endpoint(
                lambda q=queue, p=plane: BoundedDatagramProtocol(
                    q, self.counters, p
                ),
                local_addr=(host, port),
                family=socket.AF_INET,
            )
            sock = transport.get_extra_info("socket")
            sock.setsockopt(
                socket.SOL_SOCKET,
                socket.SO_RCVBUF,
                self.settings.receive_buffer_bytes,
            )
            self._transports.append(transport)
        self.control_transport, _ = await loop.create_datagram_endpoint(
            asyncio.DatagramProtocol,
            local_addr=(self.settings.feature_bind, 0),
            family=socket.AF_INET,
            allow_broadcast=True,
        )
        self._tasks = [
            asyncio.create_task(self._feature_worker(), name="feature-worker"),
            asyncio.create_task(self._telemetry_worker(), name="telemetry-worker"),
            asyncio.create_task(self._orchestrator(), name="orchestrator"),
            asyncio.create_task(self._housekeeping(), name="housekeeping"),
            asyncio.create_task(self._lag_monitor(), name="event-loop-lag"),
            asyncio.create_task(self._snapshot_publisher(), name="snapshot-publisher"),
            asyncio.create_task(self.storage.run(), name="storage-writer"),
        ]

    async def stop(self) -> None:
        self.storage.stop()
        for task in list(self.experiment_tasks.values()) + self._tasks:
            task.cancel()
        await asyncio.gather(
            *list(self.experiment_tasks.values()), *self._tasks, return_exceptions=True
        )
        for transport in self._transports:
            transport.close()
        if self.control_transport:
            self.control_transport.close()

    def _source_allowed(self, ip: str) -> bool:
        return (
            not self.settings.enforce_ingress_subnet
            or self.settings.ip_allowed(ip)
        )

    @staticmethod
    def _feature_ttl_ms(reported_state: int | None) -> int:
        return {3: 350, 4: 180, 5: 750}.get(reported_state, 1500)

    async def _feature_worker(self) -> None:
        while True:
            packet = await self.feature_queue.get()
            if not self._source_allowed(packet.source_ip):
                self.counters["disallowed_source_drops"] += 1
                continue
            self.arrivals.append((packet.received_ns, len(packet.data), True))
            try:
                parse_started_ns = time.monotonic_ns()
                obs = parse_feature(packet.data, packet.source_ip, packet.received_ns)
            except ProtocolError:
                self.counters["parser_errors"] += 1
                continue
            self.parse_latencies_ms.append(
                (time.monotonic_ns() - parse_started_ns) / 1_000_000
            )
            queue_age_ms = (time.monotonic_ns() - packet.received_ns) / 1_000_000
            if queue_age_ms > self._feature_ttl_ms(obs.reported_state):
                self.counters["analysis_stale_drops"] += 1
                continue
            node = self.registry.on_feature(obs)
            if node is None:
                self.counters["orphan_features"] += 1
                continue
            for run in self.experiments.values():
                if run["state"] != "RUNNING" or node.uid not in run["nodes"]:
                    continue
                measured = run["measurements"][node.uid]
                measured["received_packets"] += 1
                if obs.body_length is not None:
                    key = str(obs.body_length)
                    measured["body_length_counts"][key] = (
                        measured["body_length_counts"].get(key, 0) + 1
                    )
            if obs.analysis_supported and obs.delta_amp is not None:
                try:
                    result = self.analysis.setdefault(
                        node.uid, LegacyAnalysis()
                    ).update(
                        obs.delta_amp,
                        obs.std_dev or 0.0,
                        obs.sad_value or 0.0,
                    )
                except (ArithmeticError, ValueError) as exc:
                    self.counters["analysis_errors"] += 1
                    if f"analysis error: {exc}" not in node.warnings:
                        node.warnings.append(f"analysis error: {exc}")
                    continue
                self._update_inference(node.uid, result[0], result[3])
            self.registry_analysis_latencies_ms.append(
                (time.monotonic_ns() - packet.received_ns) / 1_000_000
            )
            self.storage.put(
                {
                    "utc": obs.received_utc,
                    "kind": "feature",
                    "uid": node.uid,
                    "node_id": node.node_id,
                    "wire": obs.wire_version,
                    "body_length": obs.body_length,
                    "total_length": obs.total_length,
                    "sequence": obs.sequence,
                }
            )

    def _update_inference(
        self, uid: str, congestion_pct: float, static_baseline: bool
    ) -> None:
        node = self.registry.nodes[uid]
        evidence = self.evidence.setdefault(
            uid, {"watch": 0, "emergency": 0, "normal": 0}
        )
        if congestion_pct > 70:
            evidence["emergency"] += 1
            evidence["watch"] = evidence["normal"] = 0
        elif congestion_pct > 35:
            evidence["watch"] += 1
            evidence["emergency"] = evidence["normal"] = 0
        else:
            evidence["normal"] += 1
            evidence["watch"] = evidence["emergency"] = 0
        if evidence["emergency"] >= 2:
            node.inferred_state = PiInferredState.EMERGENCY
            node.priority = Priority.CRITICAL
        elif evidence["watch"] >= 3 and node.inferred_state != PiInferredState.EMERGENCY:
            node.inferred_state = PiInferredState.WATCH
            node.priority = Priority.HIGH
        elif evidence["normal"] >= 5 and node.active_alert is None:
            node.inferred_state = PiInferredState.NORMAL
            node.priority = Priority.BACKGROUND
        if static_baseline and "static baseline anomaly" not in node.warnings:
            node.warnings.append("static baseline anomaly; no raw reset was sent")

    async def _telemetry_worker(self) -> None:
        while True:
            packet = await self.telemetry_queue.get()
            if not self._source_allowed(packet.source_ip):
                self.counters["disallowed_source_drops"] += 1
                continue
            self.arrivals.append((packet.received_ns, len(packet.data), False))
            try:
                envelope = parse_telemetry(
                    packet.data, packet.source_ip, packet.received_ns
                )
            except ProtocolError:
                self.counters["parser_errors"] += 1
                continue
            if envelope.message_type == TELEM_ACK:
                self._handle_ack(envelope)
                continue
            if envelope.message_type == TELEM_ALERT_SUMMARY:
                data = envelope.data
                event = AlertEvent(
                    data["uid"],
                    data["node_id"],
                    data["zone_id"],
                    data["boot_id"],
                    data["alert_sequence"],
                    data["alert_level"],
                    data["flags"],
                    data["reason_bits"],
                    data["desired_rate_x100"],
                    envelope.received_utc,
                )
                node = self.registry.on_alert(
                    event, envelope.source_ip, envelope.received_monotonic_ns
                )
                if node is not None:
                    if event.uid in self.alerts_pending:
                        self.counters["alert_coalesced"] += 1
                    elif len(self.alerts_pending) >= 256:
                        self.counters["alert_drops"] += 1
                    else:
                        self.alerts_pending[event.uid] = event
                        self.alert_event.set()
            else:
                node = self.registry.on_telemetry(envelope)
            self.storage.put(
                {
                    "utc": envelope.received_utc,
                    "kind": "telemetry",
                    "uid": node.uid if node else None,
                    "type": envelope.message_type,
                }
            )

    def _handle_ack(self, envelope: Any) -> None:
        data = envelope.data
        prefix = (data["controller_boot_id"], data["command_sequence"])
        matches = [
            (key, pending)
            for key, pending in self.pending.items()
            if key[:2] == prefix and not pending.acked
        ]
        for key, pending in matches:
            node = (
                self.registry.nodes.get(pending.target_uid)
                if pending.target_uid
                else None
            )
            source_matches = pending.target_ip == envelope.source_ip or (
                node is not None and node.source_ip == envelope.source_ip
            ) or (
                pending.target_uid is None
                and pending.command.command_type == CMD_DISCOVERY_WINDOW
                and self.settings.ip_allowed(envelope.source_ip)
            )
            boot_matches = (
                node is None
                or pending.expected_boot_id is None
                or node.boot_id == pending.expected_boot_id
            )
            if not source_matches or not boot_matches:
                continue
            pending.acked = True
            pending.status = data["status"]
            pending.ack_source_ip = envelope.source_ip
            pending.updated_ns = envelope.received_monotonic_ns
            pending.ack_rtt_ms = (
                envelope.received_monotonic_ns - pending.created_ns
            ) / 1_000_000
            self.ack_rtt_ms.append(pending.ack_rtt_ms)
            pending.state = (
                CommandState.ACKED
                if data["status"] == 0
                else CommandState.REJECTED
            )
            if pending.state == CommandState.REJECTED:
                self.counters["command_rejects"] += 1
            elif (
                node is not None
                and pending.command.command_type == CMD_GRANT_V2
                and node.active_alert is not None
            ):
                node.active_alert.lifecycle = AlertLifecycle.ACTIVE
                node.active_alert.updated_utc = envelope.received_utc
            if pending.state == CommandState.ACKED and node is not None:
                self._record_confirmed_config(node, pending.command)
            self._append_command_timeline(pending)
            self.storage.put(
                {
                    "utc": envelope.received_utc,
                    "kind": "command_ack",
                    "uid": key[2],
                    "status": data["status"],
                    "sequence": pending.sequence,
                    "rtt_ms": pending.ack_rtt_ms,
                }
            )
            return
        self.counters["ack_mismatch"] += 1

    @staticmethod
    def _record_confirmed_config(node: Any, command: ControlCommand) -> None:
        p = command.payload
        if command.command_type == CMD_SET_MODE:
            node.confirmed_config["mode"] = p[0]
        elif command.command_type == CMD_SET_STATE:
            node.confirmed_config["state"] = p[0]
        elif command.command_type == CMD_SET_SCENARIO:
            node.confirmed_config["scenario"] = p[0]
        elif command.command_type == CMD_SET_RATE:
            node.confirmed_config["rate_hz"] = int.from_bytes(p, "little")
        elif command.command_type == CMD_SET_FEATURE_BODY:
            node.confirmed_config["body_policy"] = p[0]
            node.confirmed_config["body_size"] = int.from_bytes(p[1:3], "little")
        elif command.command_type == CMD_SET_FAULTS:
            node.confirmed_config["fault_payload"] = bytes(p)

    async def _orchestrator(self) -> None:
        while True:
            await self.alert_event.wait()
            self.alert_event.clear()
            while self.alerts_pending:
                now_ns = time.monotonic_ns()
                if (
                    now_ns - self._critical_fairness_epoch_ns
                    >= self.settings.pressure_fairness_window_seconds
                    * 1_000_000_000
                ):
                    self._critical_last_grant_ns.clear()
                    self._critical_fairness_epoch_ns = now_ns
                critical_uids = [
                    candidate_uid
                    for candidate_uid, candidate in self.alerts_pending.items()
                    if candidate.alert_level >= 2
                ]
                uid = (
                    min(
                        critical_uids,
                        key=lambda candidate_uid:
                            self._critical_last_grant_ns.get(candidate_uid, 0),
                    )
                    if self.pressure.level == PressureLevel.CRITICAL
                    and critical_uids
                    else next(iter(self.alerts_pending))
                )
                alert = self.alerts_pending.pop(uid)
                if self.mode not in (
                    OperatingMode.AUTOMATIC,
                    OperatingMode.HYBRID,
                ):
                    continue
                node = self.registry.nodes.get(uid)
                if node is None or node.lifecycle not in (
                    Lifecycle.ONLINE,
                    Lifecycle.REBOOTED,
                ):
                    continue
                if alert.alert_level >= 2:
                    rate = 1000
                else:
                    rate = 500
                if self.pressure.level == PressureLevel.CRITICAL:
                    if alert.alert_level < 2:
                        alert.lifecycle = AlertLifecycle.REJECTED
                        alert.reason = "Critical pressure sheds non-critical grant"
                        continue
                    rate = min(rate, self.settings.critical_min_rate_x100)
                elif self.pressure.level == PressureLevel.HIGH:
                    rate = min(rate, 500 if alert.alert_level >= 2 else 200)
                packets = max(
                    1,
                    math.ceil(
                        self.settings.grant_duration_ms * rate / 100_000
                    ),
                )
                packets = min(packets, self.settings.grant_max_packets)
                max_bytes = min(
                    packets * 232, self.settings.grant_max_bytes
                )
                replace = 1 if node.current_grant is not None else 0
                grant = GrantV2(
                    secrets.randbits(32) or 1,
                    packets,
                    max_bytes,
                    self.settings.grant_duration_ms,
                    rate,
                    replace,
                )
                payload = encode_grant_v2(
                    grant.grant_id,
                    grant.max_packets,
                    grant.max_bytes,
                    grant.duration_ms,
                    grant.max_rate_x100,
                    grant.flags,
                )
                try:
                    await self.dispatch(
                        ControlCommand(
                            CMD_GRANT_V2,
                            TARGET_NODE,
                            node.node_id,
                            node.zone_id,
                            payload,
                            reason="alert-driven bounded grant",
                        ),
                        node.uid,
                        node.source_ip,
                    )
                except (PermissionError, RuntimeError, ValueError) as exc:
                    alert.lifecycle = AlertLifecycle.REJECTED
                    alert.reason = str(exc)
                    self.registry._event("grant_rejected", str(exc), uid)
                    continue
                node.current_grant = grant
                node.grant_started_ns = time.monotonic_ns()
                node.grant_packets_received = 0
                node.grant_bytes_received = 0
                alert.lifecycle = AlertLifecycle.GRANTED
                alert.updated_utc = datetime.now(UTC).isoformat()
                node.feature_authorization = "GRANT_AUTHORIZED"
                node.effective_rate_limit_x100 = rate
                if alert.alert_level >= 2:
                    self._critical_last_grant_ns[uid] = time.monotonic_ns()

    def _validated_control_key(self) -> str:
        if self.settings.require_control_hmac:
            if not self.settings.control_hmac_key:
                raise RuntimeError(
                    "authenticated control requires WIEVAC_CONTROL_HMAC_KEY"
                )
            return self.settings.control_hmac_key
        if not self.settings.unsafe_allow_crc_only_control:
            raise RuntimeError("CRC-only control is not explicitly enabled")
        return ""

    async def dispatch(
        self, command: ControlCommand, target_uid: str | None, target_ip: str
    ) -> PendingCommand:
        if not self.settings.ip_allowed(target_ip):
            raise PermissionError("control target is outside allowed subnets")
        if self.mode == OperatingMode.OBSERVE_ONLY and command.command_type != 12:
            raise PermissionError("OBSERVE_ONLY blocks mutation")
        node = self.registry.nodes.get(target_uid) if target_uid else None
        if target_uid and (
            node is None
            or node.source_ip != target_ip
            or node.lifecycle not in (Lifecycle.ONLINE, Lifecycle.REBOOTED)
        ):
            raise PermissionError("control target lacks validated live UID/IP binding")
        hmac_key = self._validated_control_key()
        self.command_sequence = (self.command_sequence + 1) & 0xFFFFFFFF
        if self.command_sequence == 0:
            self.command_sequence = 1
        issued = (time.monotonic_ns() // 1_000_000) & 0xFFFFFFFF
        frame = encode_control(
            command,
            self.controller_boot_id,
            self.command_sequence,
            issued,
            hmac_key,
        )
        created = time.monotonic_ns()
        pending = PendingCommand(
            self.controller_boot_id,
            self.command_sequence,
            target_uid,
            target_ip,
            frame,
            command,
            created,
            state=CommandState.CREATED,
            updated_ns=created,
            expires_ns=created
            + self.settings.pending_retention_seconds * 1_000_000_000,
            expected_boot_id=node.boot_id if node else None,
        )
        self.pending[
            (pending.controller_boot_id, pending.sequence, target_uid)
        ] = pending
        self._append_command_timeline(pending)
        asyncio.create_task(
            self._send_with_retry(pending),
            name=f"control-{pending.sequence}",
        )
        return pending

    async def _send_with_retry(self, pending: PendingCommand) -> None:
        async with self.control_semaphore:
            for attempt in range(self.settings.control_retry_count + 1):
                if pending.acked:
                    return
                pending.attempts = attempt + 1
                pending.state = CommandState.SENT
                pending.updated_ns = time.monotonic_ns()
                if self.control_transport:
                    self.control_transport.sendto(
                        pending.frame,
                        (pending.target_ip, self.settings.control_port),
                    )
                    self.counters["control_datagrams"] += 1
                    self.counters["control_bytes"] += len(pending.frame)
                await asyncio.sleep(
                    min(
                        4.0,
                        self.settings.control_ack_timeout_ms
                        / 1000
                        * (2**attempt),
                    )
                )
            if not pending.acked:
                pending.state = CommandState.TIMED_OUT
                pending.updated_ns = time.monotonic_ns()
                self.counters["command_timeouts"] += 1
                self._append_command_timeline(pending)
                self.storage.put(
                    {
                        "utc": datetime.now(UTC).isoformat(),
                        "kind": "command_timeout",
                        "uid": pending.target_uid,
                        "sequence": pending.sequence,
                    }
                )

    def _append_command_timeline(self, pending: PendingCommand) -> None:
        if pending.target_uid is None:
            return
        node = self.registry.nodes.get(pending.target_uid)
        if node is None:
            return
        node.command_timeline.append(
            {
                "sequence": pending.sequence,
                "type": pending.command.command_type,
                "state": pending.state.value,
                "attempts": pending.attempts,
                "status": pending.status,
                "rtt_ms": pending.ack_rtt_ms,
                "reason": pending.command.reason,
            }
        )
        del node.command_timeline[:-100]

    async def discovery(self, zone_id: int) -> PendingCommand:
        if not 0 <= zone_id <= 65535:
            raise ValueError("zone must be 0..65535")
        epoch = secrets.randbits(32) or 1
        payload = struct.pack(
            "<IHHHHB",
            epoch,
            zone_id,
            self.settings.discovery_slot_count,
            self.settings.discovery_slot_ms,
            self.settings.discovery_guard_ms,
            0,
        )
        # One authenticated broadcast epoch can discover nodes absent from registry.
        return await self.dispatch(
            ControlCommand(
                CMD_DISCOVERY_WINDOW,
                TARGET_ZONE,
                0,
                zone_id,
                payload,
                reason="authenticated zone discovery epoch",
            ),
            None,
            self.settings.discovery_broadcast,
        )

    def _calculate_pressure(self) -> None:
        now = time.monotonic_ns()
        cutoff = now - 10_000_000_000
        recent = [item for item in self.arrivals if item[0] >= cutoff]
        total_bytes = sum(item[1] for item in recent)
        features = [item for item in recent if item[2]]
        seconds = 10.0
        pps = len(recent) / seconds
        fps = len(features) / seconds
        bps = total_bytes / seconds
        feature_bps = sum(item[1] for item in features) / seconds
        queue_depth = self.feature_queue.qsize() + self.telemetry_queue.qsize()
        queue_capacity = max(1, self.settings.ingress_queue_size * 2)
        queue_ratio = queue_depth / queue_capacity
        storage_ratio = self.storage.queue.qsize() / max(
            1, self.settings.storage_queue_size
        )
        datagrams = (
            self.counters["feature_datagrams"]
            + self.counters["telemetry_datagrams"]
        )
        parser_ratio = self.counters["parser_errors"] / max(1, datagrams)
        counter_delta = {
            key: max(0, value - self._pressure_last_counters.get(key, 0))
            for key, value in self.counters.items()
        }
        self._pressure_last_counters = dict(self.counters)
        process_now_ns = time.monotonic_ns()
        process_cpu_seconds = time.process_time()
        elapsed_seconds = max(
            0.001, (process_now_ns - self._pressure_last_process_ns) / 1e9
        )
        cpu_percent = max(
            0.0,
            min(
                100.0,
                (process_cpu_seconds - self._pressure_last_cpu_seconds)
                / elapsed_seconds
                * 100.0,
            ),
        )
        self._pressure_last_process_ns = process_now_ns
        self._pressure_last_cpu_seconds = process_cpu_seconds
        try:
            import resource
            rss_kib = int(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)
        except (ImportError, AttributeError):
            rss_kib = 0
        nodes = list(self.registry.nodes.values())
        s3_socket_errors = sum(node.socket_errors or 0 for node in nodes)
        s3_queue_drops = sum(node.queue_drops or 0 for node in nodes)
        s3_stale_drops = sum(node.stale_drops or 0 for node in nodes)
        s3_deadline_misses = sum(node.deadline_misses or 0 for node in nodes)
        reconnects = sum(
            int(node.latest_health.get("reconnect_count", 0)) for node in nodes
        )
        weak_rssi_nodes = sum(
            node.rssi is not None and node.rssi < -80 for node in nodes
        )
        sequence_gaps = sum(node.sequence_gaps for node in nodes)
        active_grants = sum(node.current_grant is not None for node in nodes)
        ack_pending = sum(
            item.state in (CommandState.CREATED, CommandState.SENT)
            for item in self.pending.values()
        )
        dimensions = {
            "ingress": {
                "feature_pps": fps, "total_pps": pps,
                "feature_bps": feature_bps, "total_bps": bps,
                "parser_error_ratio": parser_ratio,
                "ingress_drop_delta": counter_delta["ingress_drops"],
            },
            "queues": {
                "ingress_depth": queue_depth, "ingress_ratio": queue_ratio,
                "storage_depth": self.storage.queue.qsize(),
                "storage_ratio": storage_ratio,
                "web_drop_delta": counter_delta["web_queue_drops"],
            },
            "s3": {
                "socket_errors_total": s3_socket_errors,
                "queue_drops_total": s3_queue_drops,
                "stale_drops_total": s3_stale_drops,
                "deadline_misses_total": s3_deadline_misses,
                "reconnects_total": reconnects,
                "weak_rssi_nodes": weak_rssi_nodes,
                "sequence_gaps_total": sequence_gaps,
            },
            "control": {
                "active_alerts": sum(node.active_alert is not None for node in nodes),
                "active_grants": active_grants, "pending_acks": ack_pending,
                "ack_rtt_ms": self._percentiles(self.ack_rtt_ms),
            },
            "runtime": {
                "event_loop_lag_ms": self.event_loop_lag_ms,
                "process_cpu_percent": cpu_percent,
                "process_rss_kib": rss_kib,
                "pid": os.getpid(),
            },
        }
        reasons: list[str] = []
        candidate = PressureLevel.LOW
        if (
            counter_delta["ingress_drops"]
            or pps > self.settings.pressure_critical_pps
            or bps > self.settings.pressure_critical_bps
            or queue_ratio >= self.settings.pressure_critical_queue_ratio
            or self.event_loop_lag_ms > self.settings.pressure_critical_lag_ms
            or storage_ratio >= self.settings.pressure_critical_storage_queue_ratio
            or parser_ratio >= self.settings.pressure_critical_parser_error_ratio
            or counter_delta["web_queue_drops"]
            >= self.settings.pressure_critical_web_drop_count
        ):
            candidate = PressureLevel.CRITICAL
            reasons.append("drop/queue/lag/storage critical threshold")
        elif (
            pps > self.settings.pressure_high_pps
            or bps > self.settings.pressure_high_bps
            or self.event_loop_lag_ms > self.settings.pressure_high_lag_ms
            or queue_ratio >= self.settings.pressure_high_queue_ratio
            or storage_ratio >= self.settings.pressure_high_storage_queue_ratio
            or parser_ratio >= self.settings.pressure_high_parser_error_ratio
            or counter_delta["web_queue_drops"]
            >= self.settings.pressure_high_web_drop_count
        ):
            candidate = PressureLevel.HIGH
            reasons.append("high pps/bytes/event-loop lag")
        elif (
            pps > self.settings.pressure_moderate_pps
            or bps > self.settings.pressure_moderate_bps
            or self.event_loop_lag_ms > self.settings.pressure_moderate_lag_ms
        ):
            candidate = PressureLevel.MODERATE
            reasons.append("moderate pps/bytes/event-loop lag")
        if not reasons:
            reasons.append("below configured software-ingest thresholds")
        if candidate != self._pressure_candidate:
            self._pressure_candidate = candidate
            self._pressure_candidate_since_ns = now
        pressure_rank = {
            PressureLevel.LOW: 0,
            PressureLevel.MODERATE: 1,
            PressureLevel.HIGH: 2,
            PressureLevel.CRITICAL: 3,
        }
        dwell_seconds = (
            self.settings.pressure_exit_dwell_seconds
            if pressure_rank[candidate] < pressure_rank[self.pressure.level]
            else self.settings.pressure_dwell_seconds
        )
        dwell_met = (
            now - self._pressure_candidate_since_ns
            >= dwell_seconds * 1_000_000_000
        )
        if candidate == PressureLevel.CRITICAL or dwell_met:
            level = candidate
        else:
            level = self.pressure.level
            reasons.append("hysteresis dwell active")
        self.pressure = NetworkPressureSnapshot(
            level,
            fps,
            pps,
            feature_bps,
            bps,
            self.counters["ingress_drops"],
            self.counters["parser_errors"],
            queue_depth,
            sum(node.active_alert is not None for node in self.registry.nodes.values()),
            self.event_loop_lag_ms,
            "; ".join(reasons),
            reasons,
            "UNKNOWN (application metrics are not RF collision proof)",
            dimensions,
        )
        self.pressure_history.append(
            {
                "t": datetime.now(UTC).isoformat(),
                "level": level.value,
                "pps": pps,
                "bps": bps,
                "lag_ms": self.event_loop_lag_ms,
                "reasons": reasons,
            }
        )

    async def _housekeeping(self) -> None:
        while True:
            now_ns = time.monotonic_ns()
            self.registry.refresh_lifecycle(
                now_ns,
                self.settings.stale_seconds,
                self.settings.offline_seconds,
            )
            self.counters["orphan_expired"] += self.registry.cleanup_orphans(now_ns)
            for key, pending in list(self.pending.items()):
                node = (
                    self.registry.nodes.get(pending.target_uid)
                    if pending.target_uid
                    else None
                )
                if (
                    node is not None
                    and pending.expected_boot_id is not None
                    and node.boot_id != pending.expected_boot_id
                    and pending.state not in (
                        CommandState.ACKED,
                        CommandState.REJECTED,
                    )
                ):
                    pending.state = CommandState.EXPIRED
                    pending.updated_ns = now_ns
                if now_ns >= pending.expires_ns:
                    self.pending.pop(key, None)
            for node in self.registry.nodes.values():
                if (
                    node.current_grant
                    and node.grant_started_ns is not None
                    and now_ns
                    >= node.grant_started_ns
                    + node.current_grant.duration_ms * 1_000_000
                ):
                    node.current_grant = None
                    node.grant_started_ns = None
                if (
                    node.active_alert
                    and node.last_seen_ns
                    and now_ns - node.last_seen_ns
                    >= self.settings.alert_timeout_seconds * 1_000_000_000
                ):
                    node.active_alert.lifecycle = AlertLifecycle.EXPIRED
                    node.active_alert = None
                    node.current_grant = None
            if (
                self.manual_override
                and now_ns >= self.manual_override["expires_ns"]
            ):
                self.mode = self.manual_override["previous"]
                self.registry._event(
                    "mode_override_expired",
                    f"Returned to {self.mode.value}",
                    self.manual_override["operator"],
                )
                self.manual_override = None
            self._calculate_pressure()
            await asyncio.sleep(1)

    async def _lag_monitor(self) -> None:
        interval = 0.1
        expected = asyncio.get_running_loop().time() + interval
        while True:
            await asyncio.sleep(interval)
            now = asyncio.get_running_loop().time()
            self.event_loop_lag_ms = max(0.0, (now - expected) * 1000)
            expected = now + interval

    async def _snapshot_publisher(self) -> None:
        period = 1 / self.settings.snapshot_hz
        while True:
            publish_started_ns = time.monotonic_ns()
            snapshot = self.snapshot()
            for queue in list(self.web_clients):
                if queue.full():
                    try:
                        queue.get_nowait()
                    except asyncio.QueueEmpty:
                        pass
                    self.counters["web_queue_drops"] += 1
                try:
                    queue.put_nowait(snapshot)
                except asyncio.QueueFull:
                    self.counters["web_queue_drops"] += 1
            self.web_publish_latencies_ms.append(
                (time.monotonic_ns() - publish_started_ns) / 1_000_000
            )
            await asyncio.sleep(period)

    def subscribe(self) -> asyncio.Queue[dict[str, Any]]:
        queue: asyncio.Queue[dict[str, Any]] = asyncio.Queue(
            self.settings.websocket_queue_size
        )
        self.web_clients.add(queue)
        return queue

    def unsubscribe(self, queue: asyncio.Queue[dict[str, Any]]) -> None:
        self.web_clients.discard(queue)

    def set_mode(
        self,
        mode: OperatingMode,
        operator: str,
        reason: str,
        lease_seconds: int,
    ) -> None:
        if not 1 <= lease_seconds <= 3600:
            raise ValueError("mode override lease must be 1..3600 seconds")
        previous = self.mode
        self.mode = mode
        self.manual_override = {
            "operator": operator,
            "reason": reason,
            "previous": previous,
            "expires_ns": time.monotonic_ns() + lease_seconds * 1_000_000_000,
        }
        self.registry._event(
            "mode_override",
            f"{operator}: {previous.value} -> {mode.value}; {reason}",
        )

    async def start_experiment(
        self,
        *,
        operator: str,
        node_uids: list[str],
        scenario: int,
        duration_s: int,
        expected_rate_hz: int,
        body_size: str,
        loss_percent: int,
    ) -> dict[str, Any]:
        if len(self.experiments) >= self.settings.experiment_max_runs:
            oldest = next(iter(self.experiments))
            self.experiments.pop(oldest, None)
            task = self.experiment_tasks.pop(oldest, None)
            if task is not None and not task.done():
                task.cancel()
        if not 1 <= duration_s <= self.settings.experiment_max_duration_seconds:
            raise ValueError("invalid experiment duration")
        if body_size not in {"150", "175", "200", "variable"}:
            raise ValueError("invalid body-size mode")
        if not 1 <= expected_rate_hz <= 10 or not 0 <= loss_percent <= 100:
            raise ValueError("invalid experiment rate/fault")
        nodes = [self.registry.nodes.get(uid) for uid in node_uids]
        if not nodes or any(node is None for node in nodes):
            raise ValueError("experiment contains unknown node")
        run_id = secrets.token_hex(8)
        snapshots = {}
        for node in nodes:
            assert node is not None
            confirmed = dict(node.confirmed_config)
            snapshots[node.uid] = {
                "mode": confirmed.get("mode", node.reported_mode if node.reported_mode is not None else 2),
                "state": confirmed.get("state", node.reported_state if node.reported_state is not None else 2),
                "scenario": confirmed.get("scenario", node.reported_profile if node.reported_profile is not None else 0),
                "rate_hz": confirmed.get(
                    "rate_hz",
                    max(1, int(node.latest_health.get("desired_rate_x100", 100)) // 100),
                ),
                "body_policy": confirmed.get("body_policy", 0),
                "body_size": confirmed.get(
                    "body_size",
                    node.latest_body_length
                    if node.latest_body_length in (150, 175, 200)
                    else 175,
                ),
                "fault_payload": confirmed.get("fault_payload", b"\0" * 14),
                "source": "pi-confirmed" if confirmed else "observed-safe-default",
            }
        run = {
            "id": run_id,
            "operator": operator,
            "nodes": node_uids,
            "scenario": scenario,
            "duration_s": duration_s,
            "expected_rate_hz": expected_rate_hz,
            "body_size": body_size,
            "loss_percent": loss_percent,
            "state": "PREPARING",
            "started_utc": datetime.now(UTC).isoformat(),
            "progress": 0,
            "result": None,
            "cleanup": {"attempted": False, "dirty_nodes": [], "errors": []},
            "snapshots": snapshots,
            "measurements": {
                uid: {"received_packets": 0, "body_length_counts": {}}
                for uid in node_uids
            },
        }
        self.experiments[run_id] = run
        await self.storage.save_experiment(run)
        self.experiment_tasks[run_id] = asyncio.create_task(
            self._run_experiment(run, [node for node in nodes if node]),
            name=f"experiment-{run_id}",
        )
        return run

    async def _dispatch_confirmed(
        self, command: ControlCommand, node: Any
    ) -> PendingCommand | None:
        pending = await self.dispatch(command, node.uid, node.source_ip)
        # Test doubles may deliberately return None; production dispatch always
        # returns PendingCommand and must be ACKed before the transaction advances.
        if pending is None:
            return None
        timeout_s = sum(
            min(
                4.0,
                self.settings.control_ack_timeout_ms / 1000 * (2**attempt),
            )
            for attempt in range(self.settings.control_retry_count + 1)
        ) + 0.25
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if pending.state == CommandState.ACKED:
                return pending
            if pending.state in (
                CommandState.REJECTED,
                CommandState.TIMED_OUT,
                CommandState.EXPIRED,
            ):
                raise RuntimeError(
                    f"command {command.command_type} {pending.state.value}"
                )
            await asyncio.sleep(0.01)
        raise RuntimeError(f"command {command.command_type} ACK wait expired")

    async def _run_experiment(self, run: dict[str, Any], nodes: list[Any]) -> None:
        before_gaps = {node.uid: node.sequence_gaps for node in nodes}
        run["started_ns"] = time.monotonic_ns()
        cancelled = False
        try:
            for node in nodes:
                variable = run["body_size"] == "variable"
                body_size = 175 if variable else int(run["body_size"])
                await self._dispatch_confirmed(
                    ControlCommand(
                        CMD_SET_FEATURE_BODY,
                        TARGET_NODE,
                        node.node_id,
                        node.zone_id,
                        struct.pack("<BH", 1 if variable else 0, body_size),
                        reason=f"experiment {run['id']} body-size policy",
                    ),
                    node,
                )
                await self._dispatch_confirmed(
                    ControlCommand(
                        CMD_SET_FAULTS,
                        TARGET_NODE,
                        node.node_id,
                        node.zone_id,
                        bytes((run["loss_percent"], 0, 0, 0))
                        + struct.pack("<HHI", 0, 0, 0)
                        + b"\0\0",
                        reason=f"experiment {run['id']} bounded fault profile",
                    ),
                    node,
                )
                await self._dispatch_confirmed(
                    ControlCommand(
                        CMD_SET_SCENARIO,
                        TARGET_NODE,
                        node.node_id,
                        node.zone_id,
                        bytes([run["scenario"]]),
                        reason=f"experiment {run['id']}",
                    ),
                    node,
                )
                await self._dispatch_confirmed(
                    ControlCommand(
                        CMD_SET_RATE,
                        TARGET_NODE,
                        node.node_id,
                        node.zone_id,
                        int(run["expected_rate_hz"]).to_bytes(2, "little"),
                        reason=f"experiment {run['id']}",
                    ),
                    node,
                )
            run["state"] = "RUNNING"
            await self.storage.save_experiment(run)
            for second in range(run["duration_s"]):
                await asyncio.sleep(1)
                run["progress"] = int((second + 1) * 100 / run["duration_s"])
            run["state"] = "CLEANING_UP"
            run["result"] = {
                node.uid: {
                    "received_packets": run["measurements"][node.uid][
                        "received_packets"
                    ],
                    "sequence_gaps_delta":
                        node.sequence_gaps - before_gaps[node.uid],
                    "latest_body_length": node.latest_body_length,
                    "observed_body_lengths": sorted(
                        int(length)
                        for length in run["measurements"][node.uid][
                            "body_length_counts"
                        ]
                    ),
                    "body_length_counts": run["measurements"][node.uid][
                        "body_length_counts"
                    ],
                }
                for node in nodes
            }
        except asyncio.CancelledError:
            cancelled = True
            run["state"] = "CANCELLING"
        except (PermissionError, RuntimeError, ValueError) as exc:
            run["state"] = "FAILED"
            run["result"] = {"error": str(exc)}
        finally:
            cleanup_errors: list[str] = []
            dirty_nodes: list[str] = []
            run["cleanup"]["attempted"] = True
            for node in nodes:
                snapshot = run["snapshots"][node.uid]
                commands = [
                    ControlCommand(
                        CMD_SET_FAULTS, TARGET_NODE, node.node_id, node.zone_id,
                        b"\0" * 14, reason=f"experiment {run['id']} cleanup faults",
                    ),
                    ControlCommand(
                        CMD_SET_FEATURE_BODY, TARGET_NODE, node.node_id, node.zone_id,
                        struct.pack(
                            "<BH", snapshot["body_policy"], snapshot["body_size"]
                        ),
                        reason=f"experiment {run['id']} restore body",
                    ),
                    ControlCommand(
                        CMD_SET_RATE, TARGET_NODE, node.node_id, node.zone_id,
                        int(snapshot["rate_hz"]).to_bytes(2, "little"),
                        reason=f"experiment {run['id']} restore rate",
                    ),
                    ControlCommand(
                        CMD_SET_SCENARIO, TARGET_NODE, node.node_id, node.zone_id,
                        bytes([snapshot["scenario"]]),
                        reason=f"experiment {run['id']} restore scenario",
                    ),
                    ControlCommand(
                        CMD_SET_STATE, TARGET_NODE, node.node_id, node.zone_id,
                        bytes([snapshot["state"]]),
                        reason=f"experiment {run['id']} restore state",
                    ),
                    ControlCommand(
                        CMD_SET_MODE, TARGET_NODE, node.node_id, node.zone_id,
                        bytes([snapshot["mode"]]),
                        reason=f"experiment {run['id']} restore mode",
                    ),
                    ControlCommand(
                        CMD_START, TARGET_NODE, node.node_id, node.zone_id,
                        b"", reason=f"experiment {run['id']} ensure running",
                    ),
                ]
                node_failed = False
                for command in commands:
                    try:
                        await self._dispatch_confirmed(command, node)
                    except (PermissionError, RuntimeError, ValueError) as exc:
                        node_failed = True
                        cleanup_errors.append(
                            f"{node.uid}: command {command.command_type}: {exc}"
                        )
                node.current_grant = None
                node.grant_started_ns = None
                self.alerts_pending.pop(node.uid, None)
                if node_failed:
                    dirty_nodes.append(node.uid)
            run["cleanup"]["dirty_nodes"] = dirty_nodes
            run["cleanup"]["errors"] = cleanup_errors
            if dirty_nodes:
                run["state"] = (
                    "COMPLETED_DIRTY"
                    if run.get("result") and "error" not in run["result"]
                    else "FAILED"
                )
            elif cancelled:
                run["state"] = "COMPLETED"
                run["result"] = {"cancelled": True, "cleanup": "clean"}
            elif run["state"] == "CLEANING_UP":
                run["state"] = "COMPLETED"
            run["finished_utc"] = datetime.now(UTC).isoformat()
            await self.storage.save_experiment(run)

    def stop_experiment(self, run_id: str) -> bool:
        task = self.experiment_tasks.get(run_id)
        if task is None or task.done():
            return False
        task.cancel()
        return True

    async def recover_experiment(self, run_id: str) -> dict[str, Any]:
        run = self.experiments.get(run_id)
        if (
            run is None
            or run["state"] not in ("COMPLETED_DIRTY", "FAILED")
            or not run["cleanup"]["dirty_nodes"]
        ):
            raise ValueError("experiment has no recoverable dirty cleanup")
        previous_state = run["state"]
        nodes = [
            self.registry.nodes[uid]
            for uid in run["cleanup"]["dirty_nodes"]
            if uid in self.registry.nodes
        ]
        run["state"] = "CLEANING_UP"
        errors: list[str] = []
        dirty: list[str] = []
        for node in nodes:
            snapshot = run["snapshots"][node.uid]
            commands = [
                ControlCommand(CMD_SET_FAULTS, TARGET_NODE, node.node_id, node.zone_id, b"\0" * 14, reason=f"experiment {run_id} retry clear faults"),
                ControlCommand(CMD_SET_FEATURE_BODY, TARGET_NODE, node.node_id, node.zone_id, struct.pack("<BH", snapshot["body_policy"], snapshot["body_size"]), reason=f"experiment {run_id} retry body"),
                ControlCommand(CMD_SET_RATE, TARGET_NODE, node.node_id, node.zone_id, int(snapshot["rate_hz"]).to_bytes(2, "little"), reason=f"experiment {run_id} retry rate"),
                ControlCommand(CMD_SET_SCENARIO, TARGET_NODE, node.node_id, node.zone_id, bytes([snapshot["scenario"]]), reason=f"experiment {run_id} retry scenario"),
                ControlCommand(CMD_SET_STATE, TARGET_NODE, node.node_id, node.zone_id, bytes([snapshot["state"]]), reason=f"experiment {run_id} retry state"),
                ControlCommand(CMD_SET_MODE, TARGET_NODE, node.node_id, node.zone_id, bytes([snapshot["mode"]]), reason=f"experiment {run_id} retry mode"),
                ControlCommand(CMD_START, TARGET_NODE, node.node_id, node.zone_id, b"", reason=f"experiment {run_id} retry running"),
            ]
            failed = False
            for command in commands:
                try:
                    await self._dispatch_confirmed(command, node)
                except (PermissionError, RuntimeError, ValueError) as exc:
                    failed = True
                    errors.append(
                        f"{node.uid}: command {command.command_type}: {exc}"
                    )
            node.current_grant = None
            node.grant_started_ns = None
            self.alerts_pending.pop(node.uid, None)
            if failed:
                dirty.append(node.uid)
        missing = set(run["cleanup"]["dirty_nodes"]) - {node.uid for node in nodes}
        dirty.extend(sorted(missing))
        errors.extend(f"{uid}: node is not currently registered" for uid in missing)
        run["cleanup"]["dirty_nodes"] = dirty
        run["cleanup"]["errors"] = errors
        run["cleanup"]["recovered"] = not dirty
        run["state"] = (
            "COMPLETED_DIRTY"
            if dirty
            else ("COMPLETED" if previous_state == "COMPLETED_DIRTY" else "FAILED")
        )
        await self.storage.save_experiment(run)
        return run

    @staticmethod
    def _percentiles(values: deque[float]) -> dict[str, float]:
        if not values:
            return {"p50": 0.0, "p95": 0.0, "p99": 0.0}
        ordered = sorted(values)
        return {
            name: ordered[min(len(ordered) - 1, int(len(ordered) * fraction))]
            for name, fraction in (("p50", 0.50), ("p95", 0.95), ("p99", 0.99))
        }

    def snapshot(self) -> dict[str, Any]:
        pending = [
            {
                "controller_boot_id": item.controller_boot_id,
                "sequence": item.sequence,
                "uid": item.target_uid,
                "target_ip": item.target_ip,
                "command_type": item.command.command_type,
                "state": item.state.value,
                "attempts": item.attempts,
                "status": item.status,
                "ack_rtt_ms": item.ack_rtt_ms,
                "reason": item.command.reason,
            }
            for item in self.pending.values()
        ][-200:]
        nodes = self.registry.snapshots()
        snapshot_now_ns = time.monotonic_ns()
        for item in nodes:
            item["last_seen_age_s"] = max(
                0.0, (snapshot_now_ns - item["last_seen_ns"]) / 1_000_000_000
            )
            grant = item.get("current_grant")
            started = item.get("grant_started_ns")
            if grant and started:
                grant["remaining_packets_at_pi"] = max(
                    0, grant["max_packets"] - item["grant_packets_received"]
                )
                grant["remaining_bytes_at_pi"] = max(
                    0, grant["max_bytes"] - item["grant_bytes_received"]
                )
                grant["remaining_ms_at_pi"] = max(
                    0,
                    grant["duration_ms"]
                    - int((snapshot_now_ns - started) / 1_000_000),
                )
        zone_map: dict[int, dict[str, Any]] = {}
        for node in nodes:
            zone = zone_map.setdefault(
                node["zone_id"],
                {
                    "zone_id": node["zone_id"],
                    "nodes": 0,
                    "online": 0,
                    "throughput_bytes": 0,
                    "state": "UNKNOWN",
                },
            )
            zone["nodes"] += 1
            zone["throughput_bytes"] += node["packet_bytes"]
            if node["lifecycle"] in ("ONLINE", "REBOOTED"):
                zone["online"] += 1
            states = [
                item["inferred_state"]
                for item in nodes
                if item["zone_id"] == node["zone_id"]
            ]
            if "EMERGENCY" in states:
                zone["state"] = "EMERGENCY"
            elif "WATCH" in states:
                zone["state"] = "WATCH"
            elif states and all(state == "NORMAL" for state in states):
                zone["state"] = "NORMAL"
        return {
            "mode": self.mode.value,
            "manual_override": self.manual_override,
            "controller_boot_id": self.controller_boot_id,
            "nodes": nodes,
            "zones": list(zone_map.values()),
            "pressure": asdict(self.pressure),
            "pressure_history": list(self.pressure_history),
            "counters": dict(self.counters),
            "queues": {
                "feature": self.feature_queue.qsize(),
                "telemetry": self.telemetry_queue.qsize(),
                "alerts": len(self.alerts_pending),
                "web_clients": len(self.web_clients),
            },
            "storage": self.storage.metrics(),
            "events": self.registry.events[-200:],
            "pending_commands": pending,
            "experiments": list(self.experiments.values())[-64:],
            "latency": {
                "units": "ms",
                "pi_udp_parse": self._percentiles(self.parse_latencies_ms),
                "pi_ingress_to_registry_analysis": self._percentiles(
                    self.registry_analysis_latencies_ms
                ),
                "pi_web_publish": self._percentiles(self.web_publish_latencies_ms),
                "control_ack_rtt": self._percentiles(self.ack_rtt_ms),
                "node_to_pi_one_way": None,
                "node_to_pi_note": (
                    "not computed: independent monotonic clocks have no "
                    "synchronization/offset model"
                ),
            },
            "ports": {
                "feature": self.settings.feature_port,
                "telemetry": self.settings.telemetry_port,
                "control": self.settings.control_port,
                "web": self.settings.web_port,
            },
            "unsafe_crc_only_control": self.settings.unsafe_allow_crc_only_control,
            "defaults": {
                "recommended_node_mode": "HYBRID",
                "feature": [
                    {"state": "WARMUP", "base_hz": 1, "granted_hz": 1, "ttl_ms": 1500, "special": ""},
                    {"state": "NORMAL", "base_hz": 1, "granted_hz": 1, "ttl_ms": 1500, "special": ""},
                    {"state": "WATCH", "base_hz": 1, "granted_hz": 5, "ttl_ms": 350, "special": "one immediate evidence per WATCH epoch"},
                    {"state": "EMERGENCY", "base_hz": 1, "granted_hz": 10, "ttl_ms": 180, "special": "2 bootstrap packets/300 ms, cap 10 Hz"},
                    {"state": "RECOVERY", "base_hz": 2, "granted_hz": 2, "ttl_ms": 750, "special": ""},
                ],
                "tx": {"max_p0_burst": 1, "feature_deadline_guard_ms": 10},
                "security": {
                    "control_hmac_required": self.settings.require_control_hmac,
                    "control_hmac_configured": bool(self.settings.control_hmac_key),
                    "unsafe_crc_only": self.settings.unsafe_allow_crc_only_control,
                    "hmac_scope": (
                        "application/lab authentication; production also needs "
                        "Secure Boot, Flash Encryption and protected key provisioning"
                    ),
                },
            },
        }
