from __future__ import annotations

from dataclasses import asdict, dataclass, field
from enum import Enum
from typing import Any


class Lifecycle(str, Enum):
    UNKNOWN = "UNKNOWN"
    ONLINE = "ONLINE"
    STALE = "STALE"
    OFFLINE = "OFFLINE"
    REBOOTED = "REBOOTED"
    DEGRADED = "DEGRADED"


class PiInferredState(str, Enum):
    UNKNOWN = "UNKNOWN"
    NORMAL = "NORMAL"
    WATCH = "WATCH"
    EMERGENCY = "EMERGENCY"
    RECOVERY = "RECOVERY"
    STALE = "STALE"
    OFFLINE = "OFFLINE"
    DEGRADED = "DEGRADED"


class PressureLevel(str, Enum):
    LOW = "LOW"
    MODERATE = "MODERATE"
    HIGH = "HIGH"
    CRITICAL = "CRITICAL"


class OperatingMode(str, Enum):
    OBSERVE_ONLY = "OBSERVE_ONLY"
    AUTOMATIC = "AUTOMATIC"
    MANUAL = "MANUAL"
    HYBRID = "HYBRID"


class Priority(str, Enum):
    CRITICAL = "CRITICAL"
    HIGH = "HIGH"
    MEDIUM = "MEDIUM"
    BACKGROUND = "BACKGROUND"
    HEALTH_ONLY = "HEALTH_ONLY"


class CommandState(str, Enum):
    CREATED = "CREATED"
    SENT = "SENT"
    ACKED = "ACKED"
    REJECTED = "REJECTED"
    TIMED_OUT = "TIMED_OUT"
    SUPERSEDED = "SUPERSEDED"
    EXPIRED = "EXPIRED"


class AlertLifecycle(str, Enum):
    NEW = "NEW"
    PENDING = "PENDING"
    GRANTED = "GRANTED"
    ACTIVE = "ACTIVE"
    RECOVERING = "RECOVERING"
    CLEARED = "CLEARED"
    REJECTED = "REJECTED"
    EXPIRED = "EXPIRED"


@dataclass(slots=True)
class FeatureObservation:
    node_id: int
    zone_id: int | None
    source_ip: str
    wire_version: int
    encoding: str
    sequence: int | None
    boot_id: int | None
    timestamp_ms: int
    received_monotonic_ns: int
    received_utc: str
    total_length: int
    body_length: int | None
    delta_amp: float | None
    std_dev: float | None
    sad_value: float | None
    reported_profile: int | None = None
    reported_state: int | None = None
    uid: str | None = None
    analysis_supported: bool = True
    flags: int = 0
    sample_count: int | None = None
    body_schema: str | None = None
    synthetic_value_count: int | None = None
    synthetic_seed: int | None = None


@dataclass(slots=True)
class TelemetryEnvelope:
    message_type: int
    sequence: int
    source_ip: str
    received_monotonic_ns: int
    received_utc: str
    payload: bytes
    data: dict[str, Any] = field(default_factory=dict)


@dataclass(slots=True)
class GrantV2:
    grant_id: int
    max_packets: int
    max_bytes: int
    duration_ms: int
    max_rate_x100: int
    flags: int = 0


@dataclass(slots=True)
class ControlCommand:
    command_type: int
    target_kind: int
    target_id: int = 0
    target_zone: int = 0
    payload: bytes = b""
    lease_ms: int = 15000
    reason: str = ""
    dangerous: bool = False


@dataclass(slots=True)
class PendingCommand:
    controller_boot_id: int
    sequence: int
    target_uid: str | None
    target_ip: str
    frame: bytes
    command: ControlCommand
    created_ns: int
    attempts: int = 0
    acked: bool = False
    status: int | None = None
    state: CommandState = CommandState.CREATED
    updated_ns: int = 0
    expires_ns: int = 0
    expected_boot_id: int | None = None
    ack_source_ip: str | None = None
    ack_rtt_ms: float | None = None


@dataclass(slots=True)
class AlertEvent:
    uid: str
    node_id: int
    zone_id: int
    boot_id: int
    alert_sequence: int
    alert_level: int
    flags: int
    reason_bits: int
    desired_rate_x100: int
    received_utc: str
    lifecycle: AlertLifecycle = AlertLifecycle.NEW
    updated_utc: str = ""
    reason: str = ""


@dataclass(slots=True)
class NodeSnapshot:
    uid: str
    node_id: int
    zone_id: int
    source_ip: str
    lifecycle: Lifecycle = Lifecycle.UNKNOWN
    first_seen_utc: str = ""
    last_feature_utc: str | None = None
    last_telemetry_utc: str | None = None
    last_seen_ns: int = 0
    boot_id: int | None = None
    previous_boot_id: int | None = None
    device_type: int | None = None
    label: str | None = None
    reported_profile: int | None = None
    reported_state: int | None = None
    reported_link: int | None = None
    reported_mode: int | None = None
    inferred_state: PiInferredState = PiInferredState.UNKNOWN
    priority: Priority = Priority.BACKGROUND
    feature_wire_version: int | None = None
    encoding: str | None = None
    last_sequence: int | None = None
    sequence_gaps: int = 0
    duplicates: int = 0
    reorders: int = 0
    packet_count: int = 0
    packet_bytes: int = 0
    crc_errors: int = 0
    parser_errors: int = 0
    rssi: int | None = None
    queue_depth: int | None = None
    generated: int | None = None
    sendto_ok: int | None = None
    socket_errors: int | None = None
    queue_drops: int | None = None
    stale_drops: int | None = None
    deadline_misses: int | None = None
    latest_delta: float | None = None
    latest_std: float | None = None
    latest_sad: float | None = None
    active_alert: AlertEvent | None = None
    current_grant: GrantV2 | None = None
    grant_started_ns: int | None = None
    grant_packets_received: int = 0
    grant_bytes_received: int = 0
    latest_total_length: int | None = None
    latest_body_length: int | None = None
    latest_body_schema: str | None = None
    latest_sample_count: int | None = None
    latest_synthetic_value_count: int | None = None
    latest_synthetic_seed: int | None = None
    received_rate_x100: int = 0
    bootstrap_received: int = 0
    base_entitlement_received: int = 0
    watch_evidence_received: int = 0
    fallback_received: int = 0
    grant_authorized_received: int = 0
    latest_flags: int = 0
    latest_health: dict[str, Any] = field(default_factory=dict)
    confirmed_config: dict[str, Any] = field(default_factory=dict)
    feature_authorization: str = "UNKNOWN"
    effective_rate_limit_x100: int = 0
    last_feature_interarrival_ms: float | None = None
    feature_interarrival_jitter_ms: float | None = None
    recent_series: list[dict[str, Any]] = field(default_factory=list)
    command_timeline: list[dict[str, Any]] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)

    def public(self) -> dict[str, Any]:
        value = asdict(self)
        for key in ("lifecycle", "inferred_state", "priority"):
            value[key] = value[key].value
        return value


@dataclass(slots=True)
class NetworkPressureSnapshot:
    level: PressureLevel
    feature_pps: float
    total_pps: float
    feature_bytes_per_second: float
    total_bytes_per_second: float
    ingress_drops: int
    parser_errors: int
    queue_depth: int
    active_alerts: int
    event_loop_lag_ms: float
    reason: str
    reasons: list[str] = field(default_factory=list)
    rf_inference: str = "UNKNOWN"
    dimensions: dict[str, Any] = field(default_factory=dict)
