from __future__ import annotations

import time
from collections import OrderedDict, defaultdict, deque
from datetime import UTC, datetime

from wievac_pi.models import (
    AlertEvent,
    AlertLifecycle,
    FeatureObservation,
    Lifecycle,
    NodeSnapshot,
    PiInferredState,
    Priority,
    TelemetryEnvelope,
)


FEATURE_FLAG_EMERGENCY_BOOTSTRAP = 1 << 5
FEATURE_FLAG_GRANT_CONTROLLED = 1 << 4
S3_DEVICE_TYPE = 2


def _now() -> str:
    return datetime.now(UTC).isoformat()


class NodeRegistry:
    """Event-loop-owned identity registry; full S3 UID is the only canonical key."""

    def __init__(
        self,
        orphan_capacity: int = 256,
        orphan_ttl_ms: int = 1500,
        recent_series_points: int = 300,
    ) -> None:
        self.nodes: dict[str, NodeSnapshot] = {}
        self.by_node_id: dict[int, set[str]] = defaultdict(set)
        self.by_ip: dict[str, set[str]] = defaultdict(set)
        self.transport_identity: dict[tuple[str, int, int], str] = {}
        self.legacy_identity: dict[tuple[str, int], str] = {}
        self.orphans: OrderedDict[
            tuple[str, int, int], FeatureObservation
        ] = OrderedDict()
        self.orphan_capacity = orphan_capacity
        self.orphan_ttl_ns = orphan_ttl_ms * 1_000_000
        self.recent_series_points = recent_series_points
        self.arrival_times: dict[str, deque[int]] = defaultdict(
            lambda: deque(maxlen=256)
        )
        self.events: list[dict] = []

    def _event(self, kind: str, message: str, uid: str | None = None) -> None:
        self.events.append(
            {"time": _now(), "kind": kind, "message": message, "uid": uid}
        )
        del self.events[:-500]

    @staticmethod
    def _warn(node: NodeSnapshot, text: str) -> None:
        if text not in node.warnings:
            node.warnings.append(text)
            del node.warnings[:-32]

    def _get(
        self,
        uid: str,
        node_id: int,
        zone_id: int,
        source_ip: str,
        now_ns: int,
        *,
        identity_validated: bool,
    ) -> NodeSnapshot:
        node = self.nodes.get(uid)
        if node is None:
            node = NodeSnapshot(
                uid,
                node_id,
                zone_id,
                source_ip,
                Lifecycle.ONLINE,
                _now(),
                last_seen_ns=now_ns,
            )
            self.nodes[uid] = node
            self._event("node_online", f"ESP32-S3 node {node_id} discovered", uid)
        if node.node_id != node_id:
            self._warn(node, "UID changed logical node ID")
            self._event("identity_conflict", "UID changed logical node ID", uid)
            self.by_node_id[node.node_id].discard(uid)
            node.node_id = node_id
        if node.source_ip != source_ip:
            if not identity_validated:
                self._warn(node, "source IP change rejected until HELLO/HEALTH")
                return node
            self.by_ip[node.source_ip].discard(uid)
            self._event("source_change", f"Validated source changed to {source_ip}", uid)
            node.source_ip = source_ip
        node.zone_id = zone_id
        node.last_seen_ns = now_ns
        node.lifecycle = Lifecycle.ONLINE
        self.by_node_id[node_id].add(uid)
        self.by_ip[source_ip].add(uid)
        if len(self.by_node_id[node_id]) > 1:
            for conflict_uid in self.by_node_id[node_id]:
                self._warn(self.nodes[conflict_uid], "duplicate logical node ID")
            self._event(
                "identity_conflict",
                f"logical node ID {node_id} belongs to multiple full UIDs",
            )
        return node

    def _remember_orphan(self, obs: FeatureObservation) -> None:
        key = (obs.source_ip, obs.node_id, obs.boot_id or 0)
        self.orphans[key] = obs
        self.orphans.move_to_end(key)
        while len(self.orphans) > self.orphan_capacity:
            self.orphans.popitem(last=False)

    def _apply_feature(
        self, node: NodeSnapshot, obs: FeatureObservation
    ) -> NodeSnapshot:
        obs.uid = node.uid
        node.last_seen_ns = obs.received_monotonic_ns
        node.lifecycle = Lifecycle.ONLINE
        node.last_feature_utc = obs.received_utc
        node.feature_wire_version = obs.wire_version
        node.encoding = obs.encoding
        node.packet_count += 1
        node.packet_bytes += obs.total_length
        node.latest_total_length = obs.total_length
        node.latest_body_length = obs.body_length
        node.latest_body_schema = obs.body_schema
        node.latest_sample_count = obs.sample_count
        node.latest_synthetic_value_count = obs.synthetic_value_count
        node.latest_synthetic_seed = obs.synthetic_seed
        node.latest_flags = obs.flags
        node.latest_delta = obs.delta_amp
        node.latest_std = obs.std_dev
        node.latest_sad = obs.sad_value
        previous_reported_state = node.reported_state
        if obs.reported_state is not None:
            node.reported_state = obs.reported_state
        if obs.flags & FEATURE_FLAG_EMERGENCY_BOOTSTRAP:
            node.bootstrap_received += 1
            node.feature_authorization = "EMERGENCY_BOOTSTRAP"
        if obs.flags & FEATURE_FLAG_GRANT_CONTROLLED and node.current_grant:
            node.grant_packets_received += 1
            node.grant_bytes_received += obs.total_length
            node.grant_authorized_received += 1
            node.feature_authorization = "GRANT_AUTHORIZED"
        elif not obs.flags & FEATURE_FLAG_EMERGENCY_BOOTSTRAP:
            if obs.reported_state == 3 and previous_reported_state != 3:
                node.feature_authorization = "WATCH_EVIDENCE"
                node.watch_evidence_received += 1
            elif obs.reported_state in (3, 4):
                node.feature_authorization = "FALLBACK"
                node.fallback_received += 1
            else:
                node.feature_authorization = "BASE_ENTITLEMENT"
                node.base_entitlement_received += 1
        if obs.boot_id is not None:
            self._boot(node, obs.boot_id)
        if obs.sequence is not None:
            if node.last_sequence is not None:
                delta = (obs.sequence - node.last_sequence) & 0xFFFFFFFF
                if delta == 0:
                    node.duplicates += 1
                elif delta > 0x80000000:
                    node.reorders += 1
                elif delta > 1:
                    node.sequence_gaps += delta - 1
            node.last_sequence = obs.sequence
        arrivals = self.arrival_times[node.uid]
        if arrivals:
            interarrival_ms = (
                obs.received_monotonic_ns - arrivals[-1]
            ) / 1_000_000
            previous = node.last_feature_interarrival_ms
            node.last_feature_interarrival_ms = interarrival_ms
            if previous is not None:
                absolute_delta = abs(interarrival_ms - previous)
                node.feature_interarrival_jitter_ms = (
                    absolute_delta
                    if node.feature_interarrival_jitter_ms is None
                    else 0.8 * node.feature_interarrival_jitter_ms
                    + 0.2 * absolute_delta
                )
        arrivals.append(obs.received_monotonic_ns)
        cutoff = obs.received_monotonic_ns - 2_000_000_000
        while arrivals and arrivals[0] < cutoff:
            arrivals.popleft()
        node.received_rate_x100 = len(arrivals) * 50
        node.recent_series.append(
            {
                "t": obs.received_utc,
                "delta": obs.delta_amp,
                "std": obs.std_dev,
                "sad": obs.sad_value,
                "body": obs.body_length,
                "total": obs.total_length,
                "sequence": obs.sequence,
                "flags": obs.flags,
            }
        )
        del node.recent_series[: -self.recent_series_points]
        return node

    def on_feature(self, obs: FeatureObservation) -> NodeSnapshot | None:
        uid = obs.uid
        if uid is None and obs.boot_id is not None:
            uid = self.transport_identity.get(
                (obs.source_ip, obs.node_id, obs.boot_id)
            )
        if uid is None and obs.wire_version == 1:
            uid = self.legacy_identity.get((obs.source_ip, obs.node_id))
        if uid is None:
            self._remember_orphan(obs)
            return None
        node = self.nodes.get(uid)
        if node is None:
            # Tests and trusted adapters may provide an already canonical UID.
            node = self._get(
                uid,
                obs.node_id,
                obs.zone_id or 0,
                obs.source_ip,
                obs.received_monotonic_ns,
                identity_validated=True,
            )
        elif node.source_ip != obs.source_ip:
            self._warn(node, "feature source differs from validated identity")
            return None
        return self._apply_feature(node, obs)

    def _boot(self, node: NodeSnapshot, boot_id: int) -> bool:
        changed = node.boot_id is not None and node.boot_id != boot_id
        if changed:
            node.previous_boot_id = node.boot_id
            node.boot_id = boot_id
            node.lifecycle = Lifecycle.REBOOTED
            node.last_sequence = None
            node.current_grant = None
            node.grant_started_ns = None
            if node.active_alert:
                node.active_alert.lifecycle = AlertLifecycle.EXPIRED
            node.active_alert = None
            node.priority = Priority.BACKGROUND
            node.inferred_state = PiInferredState.UNKNOWN
            self._event("reboot", "Node boot ID changed; old authority expired", node.uid)
        else:
            node.boot_id = boot_id
        return changed

    def on_telemetry(self, envelope: TelemetryEnvelope) -> NodeSnapshot | None:
        data = envelope.data
        uid = data.get("uid")
        if not uid:
            return None
        device_type = data.get("device_type")
        if device_type is not None and device_type != S3_DEVICE_TYPE:
            self._event(
                "unsupported_device",
                f"Rejected non-S3 device type {device_type}",
                uid,
            )
            return None
        node = self._get(
            uid,
            data.get("node_id", 0),
            data.get("zone_id", 0),
            envelope.source_ip,
            envelope.received_monotonic_ns,
            identity_validated=True,
        )
        node.last_telemetry_utc = envelope.received_utc
        node.device_type = device_type if device_type is not None else node.device_type
        node.label = data.get("label", node.label)
        if "boot_id" in data:
            self._boot(node, data["boot_id"])
        if node.boot_id is not None:
            key = (node.source_ip, node.node_id, node.boot_id)
            self.transport_identity[key] = uid
            orphan = self.orphans.pop(key, None)
            if orphan is not None:
                self._apply_feature(node, orphan)
                self._event("orphan_merged", "Pre-HELLO FEATURE merged by IP/node/boot", uid)
        self.legacy_identity[(node.source_ip, node.node_id)] = uid
        for target, source in (
            ("reported_profile", "profile"),
            ("reported_state", "state"),
            ("reported_link", "link"),
            ("reported_mode", "mode"),
            ("rssi", "rssi"),
            ("queue_depth", "queue_depth"),
            ("generated", "generated"),
            ("sendto_ok", "sendto_ok"),
            ("socket_errors", "socket_errors"),
            ("queue_drops", "queue_drops"),
            ("stale_drops", "stale_drops"),
            ("deadline_misses", "deadline_misses"),
        ):
            if source in data:
                setattr(node, target, data[source])
        node.latest_health = dict(data)
        if node.active_alert and node.reported_state == 5:
            node.active_alert.lifecycle = AlertLifecycle.RECOVERING
            node.inferred_state = PiInferredState.RECOVERY
            node.priority = Priority.MEDIUM
        elif (
            node.active_alert
            and node.active_alert.lifecycle == AlertLifecycle.RECOVERING
            and node.reported_state == 2
        ):
            node.active_alert.lifecycle = AlertLifecycle.CLEARED
            self._event("alert_cleared", "Recovery confirmed by S3 health", uid)
            node.active_alert = None
            node.current_grant = None
            node.priority = Priority.BACKGROUND
            node.inferred_state = PiInferredState.NORMAL
        return node

    def on_alert(
        self, alert: AlertEvent, source_ip: str, now_ns: int
    ) -> NodeSnapshot | None:
        known = self.nodes.get(alert.uid)
        if known is None or known.source_ip != source_ip:
            self._event("alert_rejected", "Alert identity/source is not validated", alert.uid)
            return None
        if known.boot_id is not None and known.boot_id != alert.boot_id:
            self._event(
                "alert_rejected",
                "Alert boot ID differs from validated HELLO/HEALTH",
                alert.uid,
            )
            return None
        node = self._get(
            alert.uid,
            alert.node_id,
            alert.zone_id,
            source_ip,
            now_ns,
            identity_validated=False,
        )
        self._boot(node, alert.boot_id)
        if (
            node.active_alert
            and node.active_alert.boot_id == alert.boot_id
            and node.active_alert.alert_sequence == alert.alert_sequence
        ):
            return node
        alert.lifecycle = AlertLifecycle.PENDING
        alert.updated_utc = _now()
        node.active_alert = alert
        if alert.alert_level >= 2:
            node.priority = Priority.CRITICAL
            node.inferred_state = PiInferredState.EMERGENCY
        else:
            node.priority = Priority.HIGH
            node.inferred_state = PiInferredState.WATCH
        self._event("alert", f"Alert severity {alert.alert_level}", alert.uid)
        return node

    def cleanup_orphans(self, now_ns: int) -> int:
        expired = [
            key
            for key, obs in self.orphans.items()
            if now_ns - obs.received_monotonic_ns >= self.orphan_ttl_ns
        ]
        for key in expired:
            self.orphans.pop(key, None)
        return len(expired)

    def refresh_lifecycle(self, now_ns: int, stale_s: int, offline_s: int) -> None:
        for node in self.nodes.values():
            age = (now_ns - node.last_seen_ns) / 1_000_000_000
            if age >= offline_s:
                node.lifecycle = Lifecycle.OFFLINE
                node.inferred_state = PiInferredState.OFFLINE
                node.priority = Priority.HEALTH_ONLY
                node.current_grant = None
            elif age >= stale_s:
                node.lifecycle = Lifecycle.STALE
                node.inferred_state = PiInferredState.STALE
                node.priority = Priority.HEALTH_ONLY
            elif node.lifecycle in (Lifecycle.STALE, Lifecycle.OFFLINE):
                node.lifecycle = Lifecycle.ONLINE
                node.inferred_state = PiInferredState.UNKNOWN

    def snapshots(self) -> list[dict]:
        return [
            node.public()
            for node in sorted(
                self.nodes.values(),
                key=lambda item: (item.zone_id, item.node_id, item.uid),
            )
        ]
