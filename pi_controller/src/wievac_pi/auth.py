from __future__ import annotations

import base64
import hashlib
import hmac
import os
import secrets
import sqlite3
import time
from pathlib import Path


ITERATIONS = 310_000


class AuthStore:
    def __init__(self, database_path: str, session_secret: str) -> None:
        self.path = database_path; self.secret = session_secret.encode("utf-8")
    def _db(self) -> sqlite3.Connection:
        Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        db = sqlite3.connect(self.path)
        db.execute("CREATE TABLE IF NOT EXISTS users (username TEXT PRIMARY KEY, role TEXT NOT NULL, salt BLOB NOT NULL, digest BLOB NOT NULL)")
        return db
    def create_user(self, username: str, password: str, role: str = "admin") -> None:
        if len(username) < 3 or len(password) < 12: raise ValueError("username needs 3 chars; password needs 12 chars")
        salt = os.urandom(16); digest = hashlib.pbkdf2_hmac("sha256", password.encode(), salt, ITERATIONS)
        with self._db() as db: db.execute("INSERT INTO users VALUES (?,?,?,?)", (username, role, salt, digest))
    def verify(self, username: str, password: str) -> str | None:
        with self._db() as db: row = db.execute("SELECT role,salt,digest FROM users WHERE username=?", (username,)).fetchone()
        if not row: return None
        digest = hashlib.pbkdf2_hmac("sha256", password.encode(), row[1], ITERATIONS)
        return row[0] if hmac.compare_digest(digest, row[2]) else None
    def has_users(self) -> bool:
        with self._db() as db: return db.execute("SELECT 1 FROM users LIMIT 1").fetchone() is not None
    def issue(self, username: str, role: str) -> str:
        nonce = secrets.token_urlsafe(16); payload = f"{username}|{role}|{int(time.time())+28800}|{nonce}".encode()
        sig = hmac.new(self.secret, payload, hashlib.sha256).digest()
        encoded_payload = base64.urlsafe_b64encode(payload).decode().rstrip("=")
        encoded_sig = base64.urlsafe_b64encode(sig).decode().rstrip("=")
        return f"{encoded_payload}.{encoded_sig}"
    def verify_token(self, token: str) -> tuple[str, str] | None:
        try:
            encoded_payload, encoded_sig = token.split(".", 1)
            payload = base64.urlsafe_b64decode(
                encoded_payload + "=" * (-len(encoded_payload) % 4)
            )
            sig = base64.urlsafe_b64decode(
                encoded_sig + "=" * (-len(encoded_sig) % 4)
            )
            if not hmac.compare_digest(sig, hmac.new(self.secret, payload, hashlib.sha256).digest()): return None
            user, role, expiry, _ = payload.decode().split("|", 3)
            return (user, role) if int(expiry) >= time.time() else None
        except (ValueError, UnicodeDecodeError, base64.binascii.Error): return None
