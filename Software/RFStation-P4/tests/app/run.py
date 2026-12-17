"""Exercise the application and real USB parser with all combinations of radios."""

from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]


def main():
    with tempfile.TemporaryDirectory(prefix="rfstation-app-") as tmp:
        for header in (
            "freertos/FreeRTOS.h", "freertos/task.h", "freertos/semphr.h",
            "driver/spi_master.h", "driver/gpio.h", "esp_log.h", "esp_timer.h",
            "tusb.h", "tinyusb_cdc_acm.h",
        ):
            path = Path(tmp, header)
            path.parent.mkdir(exist_ok=True)
            path.write_text('#include "mock_app.h"\n', encoding="ascii")

        exe = Path(tmp, "test_radio_app.exe")
        subprocess.run([
            "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", tmp, "-I", HERE, "-I", PROJECT / "main",
            "-I", PROJECT / "components" / "si446x" / "include",
            HERE / "test_radio_app.c", PROJECT / "main" / "usb_console.c", "-o", exe,
        ], check=True)
        # Each process starts with the same zero-initialized globals as a fresh boot.
        for mask in range(4):
            subprocess.run([exe, str(mask)], check=True, timeout=10)


if __name__ == "__main__":
    main()
