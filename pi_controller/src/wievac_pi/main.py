from __future__ import annotations

import argparse
import asyncio
import logging

import uvicorn
from wievac_pi.api import create_app
from wievac_pi.config import load_settings
from wievac_pi.service import ControllerService


async def serve(config: str | None) -> None:
    settings = load_settings(config); service = ControllerService(settings); await service.start()
    server = uvicorn.Server(uvicorn.Config(create_app(service), host=settings.web_bind, port=settings.web_port, log_level="info"))
    try: await server.serve()
    finally: await service.stop()


def run() -> None:
    parser = argparse.ArgumentParser(); parser.add_argument("--config")
    args = parser.parse_args(); logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s %(message)s")
    asyncio.run(serve(args.config))


if __name__ == "__main__": run()
