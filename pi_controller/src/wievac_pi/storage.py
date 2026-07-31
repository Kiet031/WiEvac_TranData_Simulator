from __future__ import annotations

import asyncio
import json
import sqlite3
from datetime import UTC, datetime, timedelta
from pathlib import Path
from typing import Any


class StorageWriter:
    """Bounded batched SQLite/WAL owner; network workers only use put_nowait."""

    def __init__(self, path: str, capacity: int, retention_days: int = 14) -> None:
        self.path = path
        self.queue: asyncio.Queue[dict[str, Any]] = asyncio.Queue(capacity)
        self.retention_days = max(1, retention_days)
        self.dropped = 0
        self.write_errors = 0
        self.rows_written = 0
        self.rows_deleted = 0
        self._stop = asyncio.Event()

    def put(self, item: dict[str, Any]) -> None:
        try:
            self.queue.put_nowait(item)
        except asyncio.QueueFull:
            self.dropped += 1

    async def run(self) -> None:
        await asyncio.to_thread(self._init)
        last_cleanup = 0.0
        loop = asyncio.get_running_loop()
        while not self._stop.is_set():
            try:
                first = await asyncio.wait_for(self.queue.get(), timeout=1)
            except TimeoutError:
                first = None
            if first is not None:
                batch = [first]
                while len(batch) < 200:
                    try:
                        batch.append(self.queue.get_nowait())
                    except asyncio.QueueEmpty:
                        break
                try:
                    await asyncio.to_thread(self._write, batch)
                    self.rows_written += len(batch)
                except sqlite3.Error:
                    self.write_errors += 1
            if loop.time() - last_cleanup >= 3600:
                try:
                    self.rows_deleted += await asyncio.to_thread(self._cleanup)
                except sqlite3.Error:
                    self.write_errors += 1
                last_cleanup = loop.time()

    def stop(self) -> None:
        self._stop.set()

    def _init(self) -> None:
        Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        with sqlite3.connect(self.path) as db:
            db.execute("PRAGMA journal_mode=WAL")
            db.execute("PRAGMA synchronous=NORMAL")
            db.execute(
                "CREATE TABLE IF NOT EXISTS events "
                "(utc TEXT NOT NULL, kind TEXT NOT NULL, uid TEXT, payload TEXT NOT NULL)"
            )
            db.execute("CREATE INDEX IF NOT EXISTS events_utc ON events(utc)")
            db.execute(
                "CREATE TABLE IF NOT EXISTS experiments "
                "(id TEXT PRIMARY KEY, state TEXT NOT NULL, updated_utc TEXT NOT NULL, "
                "payload TEXT NOT NULL)"
            )

    @staticmethod
    def _json_default(value: Any) -> Any:
        if isinstance(value, bytes):
            return {"__bytes_hex__": value.hex()}
        return str(value)

    @staticmethod
    def _json_object_hook(value: dict[str, Any]) -> Any:
        if set(value) == {"__bytes_hex__"}:
            return bytes.fromhex(value["__bytes_hex__"])
        return value

    async def save_experiment(self, run: dict[str, Any]) -> None:
        await asyncio.to_thread(self._save_experiment, run)

    def _save_experiment(self, run: dict[str, Any]) -> None:
        self._init()
        payload = json.dumps(
            run, default=self._json_default, separators=(",", ":")
        )
        with sqlite3.connect(self.path, timeout=5) as db:
            db.execute(
                "INSERT INTO experiments VALUES(?,?,?,?) "
                "ON CONFLICT(id) DO UPDATE SET state=excluded.state, "
                "updated_utc=excluded.updated_utc, payload=excluded.payload",
                (
                    run["id"],
                    run["state"],
                    datetime.now(UTC).isoformat(),
                    payload,
                ),
            )

    async def load_experiments(self, limit: int = 64) -> list[dict[str, Any]]:
        def read() -> list[dict[str, Any]]:
            self._init()
            with sqlite3.connect(self.path, timeout=5) as db:
                rows = db.execute(
                    "SELECT payload FROM experiments ORDER BY updated_utc DESC LIMIT ?",
                    (max(1, min(limit, 256)),),
                )
                return [
                    json.loads(row[0], object_hook=self._json_object_hook)
                    for row in rows
                ]
        return await asyncio.to_thread(read)

    def _write(self, batch: list[dict[str, Any]]) -> None:
        with sqlite3.connect(self.path, timeout=5) as db:
            db.executemany(
                "INSERT INTO events VALUES(?,?,?,?)",
                [
                    (
                        item.get("utc", ""),
                        item.get("kind", "event"),
                        item.get("uid"),
                        json.dumps(item, default=str, separators=(",", ":")),
                    )
                    for item in batch
                ],
            )

    def _cleanup(self) -> int:
        cutoff = (
            datetime.now(UTC) - timedelta(days=self.retention_days)
        ).isoformat()
        with sqlite3.connect(self.path, timeout=5) as db:
            cursor = db.execute(
                "DELETE FROM events WHERE utc != '' AND utc < ?", (cutoff,)
            )
            return max(0, cursor.rowcount)

    async def cleanup_now(self) -> int:
        deleted = await asyncio.to_thread(self._cleanup)
        self.rows_deleted += deleted
        return deleted

    async def export_events(
        self, limit: int = 500, offset: int = 0
    ) -> list[dict]:
        limit = min(max(limit, 1), 2000)
        offset = max(offset, 0)

        def read() -> list[dict]:
            with sqlite3.connect(self.path, timeout=5) as db:
                return [
                    json.loads(row[0])
                    for row in db.execute(
                        "SELECT payload FROM events ORDER BY rowid DESC LIMIT ? OFFSET ?",
                        (limit, offset),
                    )
                ]

        return await asyncio.to_thread(read)

    def metrics(self) -> dict[str, int]:
        return {
            "queue_depth": self.queue.qsize(),
            "drops": self.dropped,
            "write_errors": self.write_errors,
            "rows_written": self.rows_written,
            "rows_deleted": self.rows_deleted,
        }
