from __future__ import annotations

import argparse
import getpass
from wievac_pi.auth import AuthStore
from wievac_pi.config import load_settings


def main() -> None:
    parser = argparse.ArgumentParser(description="Create the first local WiEvac Pi administrator")
    parser.add_argument("--config"); parser.add_argument("--username", required=True)
    args = parser.parse_args(); settings = load_settings(args.config)
    if not settings.session_secret: raise SystemExit("Set WIEVAC_SESSION_SECRET before creating a user")
    first = getpass.getpass("Password: "); second = getpass.getpass("Repeat password: ")
    if first != second: raise SystemExit("Passwords differ")
    AuthStore(settings.sqlite_path, settings.session_secret).create_user(args.username, first)
    print("Administrator created.")
