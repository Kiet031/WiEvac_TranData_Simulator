"""Compatibility entry point for the retired single-file Pi receiver.

The original implementation only accepted 17-byte FEATURE V1, omitted the
``math`` import used by its adaptive analysis, sent unauthenticated raw 0xFF
commands, and silently discarded exceptions.  The preserved calculation now
lives in ``pi_controller/src/wievac_pi/analysis/legacy_adapter.py``; the
production receiver supports both V1 and FEATURE V2 and emits versioned control
only through the controller service.
"""

from pathlib import Path
import sys


def main() -> None:
    package = Path(__file__).parent / "pi_controller" / "src"
    sys.path.insert(0, str(package))
    from wievac_pi.main import run
    run()


if __name__ == "__main__":
    main()
