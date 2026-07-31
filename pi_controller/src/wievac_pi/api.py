from __future__ import annotations

import asyncio
import hmac
import json
import secrets
import struct
from pathlib import Path
from typing import Any

from fastapi import (
    Depends,
    FastAPI,
    HTTPException,
    Query,
    Request,
    WebSocket,
    WebSocketDisconnect,
)
from fastapi.responses import FileResponse, JSONResponse
from pydantic import BaseModel, Field

from wievac_pi.auth import AuthStore
from wievac_pi.models import ControlCommand, OperatingMode
from wievac_pi.protocol.codec import (
    CMD_GRANT_V2,
    CMD_PAUSE,
    CMD_PING,
    CMD_RESET,
    CMD_SET_FAULTS,
    CMD_SET_MODE,
    CMD_SET_RATE,
    CMD_SET_SCENARIO,
    CMD_SET_STATE,
    CMD_START,
    TARGET_NODE,
    encode_grant_v2,
)
from wievac_pi.service import ControllerService


class Login(BaseModel):
    username: str
    password: str


class NodeAction(BaseModel):
    command: str
    value: int | None = None
    reason: str = Field(min_length=3, max_length=200)
    confirm: bool = False


class ModeChange(BaseModel):
    mode: OperatingMode
    reason: str = Field(min_length=3, max_length=200)
    lease_seconds: int = Field(default=900, ge=1, le=3600)


class GrantRequest(BaseModel):
    max_packets: int = Field(ge=1, le=1000)
    max_bytes: int = Field(ge=182, le=232_000)
    duration_ms: int = Field(ge=100, le=60_000)
    max_rate_x100: int = Field(ge=1, le=1000)
    replace: bool = False
    reason: str = Field(min_length=3, max_length=200)


class ExperimentRequest(BaseModel):
    nodes: list[str] = Field(min_length=1, max_length=64)
    scenario: int = Field(ge=0, le=8)
    duration_s: int = Field(ge=1, le=3600)
    expected_rate_hz: int = Field(ge=1, le=10)
    body_size: str
    loss_percent: int = Field(default=0, ge=0, le=100)


def create_app(service: ControllerService) -> FastAPI:
    if not service.settings.session_secret:
        raise RuntimeError(
            "WIEVAC_SESSION_SECRET is required; no development fallback is allowed"
        )
    app = FastAPI(title="WiEvac Pi 5 Controller", version="1.0.0")
    auth = AuthStore(service.settings.sqlite_path, service.settings.session_secret)
    static = Path(__file__).parent / "web" / "static"

    def user(request: Request) -> tuple[str, str]:
        result = auth.verify_token(request.cookies.get("wievac_session", ""))
        if not result:
            raise HTTPException(401, "authentication required")
        return result

    def admin(
        request: Request, identity: tuple[str, str] = Depends(user)
    ) -> tuple[str, str]:
        if identity[1] != "admin":
            raise HTTPException(403, "admin role required")
        csrf = request.cookies.get("wievac_csrf", "")
        if not csrf or not hmac.compare_digest(
            csrf, request.headers.get("X-WiEvac-CSRF", "")
        ):
            raise HTTPException(403, "CSRF token required")
        return identity

    @app.get("/")
    async def dashboard() -> FileResponse:
        return FileResponse(static / "index.html")

    @app.get("/static/{name}")
    async def asset(name: str) -> FileResponse:
        path = (static / name).resolve()
        if static.resolve() not in path.parents:
            raise HTTPException(404)
        return FileResponse(path)

    @app.get("/api/v1/health")
    async def health() -> dict[str, Any]:
        return {
            "ok": True,
            "mode": service.mode.value,
            "ports": service.snapshot()["ports"],
            "unsafe_crc_only_control": service.settings.unsafe_allow_crc_only_control,
        }

    @app.post("/api/v1/auth/login")
    async def login(body: Login) -> JSONResponse:
        role = auth.verify(body.username, body.password)
        if not role:
            raise HTTPException(401, "invalid credentials")
        csrf = secrets.token_urlsafe(24)
        response = JSONResponse({"role": role, "csrf": csrf})
        response.set_cookie(
            "wievac_session",
            auth.issue(body.username, role),
            httponly=True,
            secure=False,
            samesite="strict",
        )
        response.set_cookie(
            "wievac_csrf", csrf, httponly=False, secure=False, samesite="strict"
        )
        return response

    @app.post("/api/v1/auth/logout")
    async def logout(_: tuple[str, str] = Depends(user)) -> JSONResponse:
        response = JSONResponse({"ok": True})
        response.delete_cookie("wievac_session")
        response.delete_cookie("wievac_csrf")
        return response

    @app.get("/api/v1/system")
    async def system(_: tuple[str, str] = Depends(user)) -> dict[str, Any]:
        return service.snapshot()

    @app.get("/api/v1/network")
    async def network(_: tuple[str, str] = Depends(user)) -> dict[str, Any]:
        snapshot = service.snapshot()
        return {
            "pressure": snapshot["pressure"],
            "history": snapshot["pressure_history"],
            "queues": snapshot["queues"],
            "counters": snapshot["counters"],
            "latency": snapshot["latency"],
        }

    @app.get("/api/v1/nodes")
    async def nodes(_: tuple[str, str] = Depends(user)) -> list[dict]:
        return service.registry.snapshots()

    @app.get("/api/v1/nodes/{uid}")
    async def node(uid: str, _: tuple[str, str] = Depends(user)) -> dict:
        item = service.registry.nodes.get(uid)
        if not item:
            raise HTTPException(404, "node not found")
        return item.public()

    @app.get("/api/v1/nodes/{uid}/series")
    async def node_series(
        uid: str, _: tuple[str, str] = Depends(user)
    ) -> dict[str, Any]:
        node = service.registry.nodes.get(uid)
        if not node:
            raise HTTPException(404, "node not found")
        return {
            "uid": uid,
            "series": node.recent_series,
            "commands": node.command_timeline,
            "sequence_gaps": node.sequence_gaps,
            "duplicates": node.duplicates,
            "reorders": node.reorders,
        }

    @app.get("/api/v1/commands")
    async def commands(_: tuple[str, str] = Depends(user)) -> list[dict]:
        return service.snapshot()["pending_commands"]

    @app.get("/api/v1/events")
    async def events(_: tuple[str, str] = Depends(user)) -> list[dict]:
        return service.registry.events[-200:]

    @app.get("/api/v1/events/export")
    async def event_export(
        limit: int = Query(default=500, ge=1, le=2000),
        offset: int = Query(default=0, ge=0),
        _: tuple[str, str] = Depends(admin),
    ) -> list[dict]:
        return await service.storage.export_events(limit, offset)

    @app.get("/api/v1/zones")
    async def zones(_: tuple[str, str] = Depends(user)) -> list[dict]:
        return service.snapshot()["zones"]

    @app.get("/api/v1/scenarios")
    async def scenarios(_: tuple[str, str] = Depends(user)) -> dict:
        return {
            "profiles": {
                0: "QUIET_BASELINE",
                1: "LOCAL_WATCH",
                2: "EMERGENCY_HOTSPOT",
                3: "ZONE_SPREAD",
                4: "STATIC_OBSTRUCTION",
                5: "BASELINE_DRIFT",
                6: "NOISY_SENSOR",
                7: "RECOVERY_RAMP",
                8: "MANUAL",
            },
            "body_sizes": [150, 175, 200, "variable"],
        }

    @app.get("/api/v1/experiments")
    async def experiments(_: tuple[str, str] = Depends(user)) -> list[dict]:
        return list(service.experiments.values())[-64:]

    @app.post("/api/v1/experiments")
    async def start_experiment(
        body: ExperimentRequest, identity: tuple[str, str] = Depends(admin)
    ) -> dict:
        try:
            return await service.start_experiment(
                operator=identity[0],
                node_uids=body.nodes,
                scenario=body.scenario,
                duration_s=body.duration_s,
                expected_rate_hz=body.expected_rate_hz,
                body_size=body.body_size,
                loss_percent=body.loss_percent,
            )
        except (PermissionError, RuntimeError, ValueError) as exc:
            raise HTTPException(422, str(exc)) from exc

    @app.post("/api/v1/experiments/{run_id}/stop")
    async def stop_experiment(
        run_id: str, _: tuple[str, str] = Depends(admin)
    ) -> dict:
        if not service.stop_experiment(run_id):
            raise HTTPException(409, "experiment is not running")
        return {"stopping": run_id}

    @app.post("/api/v1/experiments/{run_id}/recover")
    async def recover_experiment(
        run_id: str, _: tuple[str, str] = Depends(admin)
    ) -> dict:
        try:
            return await service.recover_experiment(run_id)
        except ValueError as exc:
            raise HTTPException(409, str(exc)) from exc

    @app.get("/api/v1/experiments/{run_id}/export")
    async def export_experiment(
        run_id: str, _: tuple[str, str] = Depends(admin)
    ) -> dict:
        run = service.experiments.get(run_id)
        if run is None:
            raise HTTPException(404, "experiment not found")
        return run

    @app.post("/api/v1/mode")
    async def set_mode(
        body: ModeChange, identity: tuple[str, str] = Depends(admin)
    ) -> dict:
        try:
            service.set_mode(
                body.mode, identity[0], body.reason, body.lease_seconds
            )
        except ValueError as exc:
            raise HTTPException(422, str(exc)) from exc
        service.storage.put(
            {
                "utc": "",
                "kind": "mode_change",
                "uid": identity[0],
                "mode": body.mode.value,
                "reason": body.reason,
                "lease_seconds": body.lease_seconds,
            }
        )
        return {"mode": service.mode.value, "override": service.manual_override}

    @app.post("/api/v1/nodes/{uid}/action")
    async def action(
        uid: str,
        body: NodeAction,
        identity: tuple[str, str] = Depends(admin),
    ) -> dict:
        node = service.registry.nodes.get(uid)
        if not node:
            raise HTTPException(404, "node not found")
        value = body.value if body.value is not None else 0
        mapping = {
            "start": (CMD_START, b""),
            "pause": (CMD_PAUSE, b""),
            "ping": (CMD_PING, b""),
            "reset": (CMD_RESET, b""),
            "state": (CMD_SET_STATE, bytes([value & 0xFF])),
            "scenario": (CMD_SET_SCENARIO, bytes([value & 0xFF])),
            "rate": (CMD_SET_RATE, int(value & 0xFFFF).to_bytes(2, "little")),
            "node_mode": (CMD_SET_MODE, bytes([value & 0xFF])),
            "fault_loss": (
                CMD_SET_FAULTS,
                bytes([value & 0xFF, 0, 0, 0]) + b"\0" * 10,
            ),
        }
        if body.command not in mapping:
            raise HTTPException(422, "unsupported action")
        if body.command == "rate" and not 1 <= value <= 10:
            raise HTTPException(422, "safe dashboard rate is 1..10 Hz")
        if body.command == "fault_loss" and not 0 <= value <= 100:
            raise HTTPException(422, "loss must be 0..100")
        if body.command == "state" and not 2 <= value <= 5:
            raise HTTPException(422, "state must be NORMAL..RECOVERY")
        if body.command in {"scenario", "node_mode"} and not 0 <= value <= (
            8 if body.command == "scenario" else 2
        ):
            raise HTTPException(422, "invalid enum value")
        command_type, payload = mapping[body.command]
        dangerous = body.command in {"reset", "pause", "fault_loss"}
        if dangerous and not body.confirm:
            raise HTTPException(422, "confirmation required")
        try:
            pending = await service.dispatch(
                ControlCommand(
                    command_type,
                    TARGET_NODE,
                    node.node_id,
                    node.zone_id,
                    payload,
                    reason=f"{identity[0]}: {body.reason}",
                    dangerous=dangerous,
                ),
                uid,
                node.source_ip,
            )
        except (PermissionError, RuntimeError, ValueError) as exc:
            raise HTTPException(409, str(exc)) from exc
        return {"sequence": pending.sequence, "state": pending.state.value}

    @app.post("/api/v1/nodes/{uid}/grant")
    async def manual_grant(
        uid: str,
        body: GrantRequest,
        identity: tuple[str, str] = Depends(admin),
    ) -> dict:
        node = service.registry.nodes.get(uid)
        if not node:
            raise HTTPException(404, "node not found")
        if body.max_bytes > body.max_packets * 232:
            raise HTTPException(422, "byte quota exceeds packet quota x 232")
        grant_id = secrets.randbits(32) or 1
        payload = encode_grant_v2(
            grant_id,
            body.max_packets,
            body.max_bytes,
            body.duration_ms,
            body.max_rate_x100,
            1 if body.replace else 0,
        )
        try:
            pending = await service.dispatch(
                ControlCommand(
                    CMD_GRANT_V2,
                    TARGET_NODE,
                    node.node_id,
                    node.zone_id,
                    payload,
                    reason=f"manual grant by {identity[0]}: {body.reason}",
                ),
                uid,
                node.source_ip,
            )
        except (PermissionError, RuntimeError, ValueError) as exc:
            raise HTTPException(409, str(exc)) from exc
        return {
            "grant_id": grant_id,
            "sequence": pending.sequence,
            "state": pending.state.value,
        }

    @app.post("/api/v1/zones/{zone_id}/discovery")
    async def discovery(
        zone_id: int, _: tuple[str, str] = Depends(admin)
    ) -> dict:
        try:
            pending = await service.discovery(zone_id)
        except (PermissionError, RuntimeError, ValueError) as exc:
            raise HTTPException(409, str(exc)) from exc
        return {"epoch_sequence": pending.sequence, "zone": zone_id}

    @app.websocket("/ws/live")
    async def live(websocket: WebSocket) -> None:
        token = websocket.cookies.get("wievac_session", "")
        if not auth.verify_token(token):
            await websocket.close(code=4401)
            return
        await websocket.accept()
        queue = service.subscribe()
        try:
            while True:
                snapshot = await queue.get()
                await asyncio.wait_for(
                    websocket.send_text(json.dumps(snapshot, default=str)),
                    timeout=2,
                )
        except (WebSocketDisconnect, TimeoutError):
            return
        finally:
            service.unsubscribe(queue)

    return app
