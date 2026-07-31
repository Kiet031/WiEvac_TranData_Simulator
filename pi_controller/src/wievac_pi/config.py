from __future__ import annotations

import ipaddress
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

try:
    import yaml
except ImportError:  # checked at deployment; keeps protocol tests dependency-free
    yaml = None


@dataclass(slots=True)
class Settings:
    wifi_ssid: str = "WiEvac_Pi5"
    pi_ipv4: str = "10.42.0.1"
    feature_bind: str = "0.0.0.0"
    feature_port: int = 8888
    telemetry_bind: str = "0.0.0.0"
    telemetry_port: int = 8890
    control_port: int = 8889
    web_bind: str = "0.0.0.0"
    web_port: int = 8000
    allowed_subnets: list[str] = field(default_factory=lambda: ["10.42.0.0/24"])
    enforce_ingress_subnet: bool = True
    discovery_broadcast: str = "10.42.0.255"
    receive_buffer_bytes: int = 1_048_576
    control_hmac_key: str = ""
    require_control_hmac: bool = True
    unsafe_allow_crc_only_control: bool = False
    session_secret: str = ""
    mode: str = "OBSERVE_ONLY"
    ingress_queue_size: int = 1024
    storage_queue_size: int = 4096
    snapshot_hz: int = 3
    stale_seconds: int = 5
    offline_seconds: int = 20
    sqlite_path: str = "./wievac.sqlite3"
    retention_days: int = 14
    grant_duration_ms: int = 3000
    control_ack_timeout_ms: int = 500
    control_retry_count: int = 2
    control_concurrency: int = 8
    pending_retention_seconds: int = 60
    orphan_ttl_ms: int = 1500
    orphan_capacity: int = 256
    recent_series_points: int = 300
    websocket_queue_size: int = 2
    alert_timeout_seconds: int = 30
    grant_max_packets: int = 1000
    grant_max_bytes: int = 232_000
    critical_min_rate_x100: int = 200
    pressure_dwell_seconds: int = 3
    pressure_exit_dwell_seconds: int = 6
    pressure_moderate_pps: int = 400
    pressure_high_pps: int = 800
    pressure_critical_pps: int = 1200
    pressure_moderate_bps: int = 120_000
    pressure_high_bps: int = 240_000
    pressure_critical_bps: int = 360_000
    pressure_moderate_lag_ms: int = 20
    pressure_high_lag_ms: int = 50
    pressure_critical_lag_ms: int = 100
    pressure_high_parser_error_ratio: float = 0.02
    pressure_critical_parser_error_ratio: float = 0.10
    pressure_high_queue_ratio: float = 0.70
    pressure_critical_queue_ratio: float = 0.90
    pressure_high_storage_queue_ratio: float = 0.75
    pressure_critical_storage_queue_ratio: float = 0.90
    pressure_high_web_drop_count: int = 10
    pressure_critical_web_drop_count: int = 100
    pressure_fairness_window_seconds: int = 10
    experiment_max_runs: int = 64
    experiment_max_duration_seconds: int = 3600
    discovery_slot_count: int = 16
    discovery_slot_ms: int = 20
    discovery_guard_ms: int = 10

    def ip_allowed(self, ip: str) -> bool:
        address = ipaddress.ip_address(ip)
        return any(address in ipaddress.ip_network(item, strict=False)
                   for item in self.allowed_subnets)


def _merge(settings: Settings, values: dict[str, Any]) -> None:
    sections = ("network", "security", "runtime", "storage", "orchestration")
    aliases = {"feature_bind": "feature_bind", "feature_port": "feature_port",
               "telemetry_bind": "telemetry_bind", "telemetry_port": "telemetry_port",
               "control_port": "control_port", "web_bind": "web_bind", "web_port": "web_port"}
    for section in sections:
        for key, value in values.get(section, {}).items():
            if key in ("control_hmac_key_env", "session_secret_env"):
                env_value = os.getenv(value, "")
                setattr(settings, "control_hmac_key" if key.startswith("control") else "session_secret", env_value)
            elif hasattr(settings, aliases.get(key, key)):
                setattr(settings, aliases.get(key, key), value)


def load_settings(path: str | None = None) -> Settings:
    settings = Settings()
    selected = path or os.getenv("WIEVAC_CONFIG")
    if selected:
        if yaml is None:
            raise RuntimeError("PyYAML is required to load WIEVAC_CONFIG")
        document = yaml.safe_load(Path(selected).read_text(encoding="utf-8")) or {}
        _merge(settings, document)
    settings.control_hmac_key = os.getenv("WIEVAC_CONTROL_HMAC_KEY", settings.control_hmac_key)
    settings.session_secret = os.getenv("WIEVAC_SESSION_SECRET", settings.session_secret)
    if settings.snapshot_hz not in range(2, 6):
        raise ValueError("snapshot_hz must be 2..5")
    if settings.ingress_queue_size < 1 or settings.storage_queue_size < 1:
        raise ValueError("queue sizes must be positive")
    if not 1 <= settings.control_concurrency <= 64:
        raise ValueError("control_concurrency must be 1..64")
    if settings.require_control_hmac and settings.unsafe_allow_crc_only_control:
        raise ValueError("authenticated and CRC-only control modes conflict")
    if settings.pressure_exit_dwell_seconds < settings.pressure_dwell_seconds:
        raise ValueError("pressure exit dwell must be >= entry dwell")
    for value in (
        settings.pressure_high_parser_error_ratio,
        settings.pressure_critical_parser_error_ratio,
        settings.pressure_high_queue_ratio,
        settings.pressure_critical_queue_ratio,
        settings.pressure_high_storage_queue_ratio,
        settings.pressure_critical_storage_queue_ratio,
    ):
        if not 0 <= value <= 1:
            raise ValueError("pressure ratios must be 0..1")
    if not (
        settings.pressure_moderate_pps < settings.pressure_high_pps
        < settings.pressure_critical_pps
        and settings.pressure_moderate_bps < settings.pressure_high_bps
        < settings.pressure_critical_bps
        and settings.pressure_moderate_lag_ms < settings.pressure_high_lag_ms
        < settings.pressure_critical_lag_ms
    ):
        raise ValueError("pressure thresholds must increase by level")
    if not settings.ip_allowed(settings.discovery_broadcast):
        raise ValueError("discovery_broadcast must be inside allowed_subnets")
    return settings
