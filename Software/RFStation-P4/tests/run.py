"""Run the complete RFStation host suite without opening a device."""

import subprocess
import sys
from pathlib import Path


if __name__ == "__main__":
    tests = Path(__file__).resolve().parent
    suites = ("driver", "console", "app", "storage", "ui", "client")
    for suite in suites:
        print(f"\n--- {suite} ---", flush=True)
        subprocess.run([sys.executable, tests / suite / "run.py"], check=True)
    print(f"\nAll {len(suites)} RFStation host suites passed.")
