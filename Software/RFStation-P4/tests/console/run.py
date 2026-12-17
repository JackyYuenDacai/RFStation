"""Build and run the PC-mode command parser without ESP-IDF or a device."""

from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
MAIN = HERE.parents[1] / "main"


def main():
    with tempfile.TemporaryDirectory(prefix="rfstation-console-") as tmp:
        exe = Path(tmp, "test_console.exe")
        subprocess.run([
            "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O2",
            "-I", MAIN, MAIN / "usb_console.c", HERE / "test_console.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    main()
