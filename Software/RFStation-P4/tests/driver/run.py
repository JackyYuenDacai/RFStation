"""Compile and run the real Si446x driver against a simulated SPI peripheral."""

from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
DRIVER = HERE.parents[1] / "components" / "si446x"


def main():
    with tempfile.TemporaryDirectory(prefix="rfstation-driver-") as tmp:
        # Redirect only the platform headers. The driver and both profiles come
        # from the firmware tree and are compiled as separate translation units.
        for header in (
            "freertos/FreeRTOS.h", "freertos/task.h", "freertos/semphr.h",
            "driver/spi_master.h", "driver/gpio.h", "esp_log.h", "esp_rom_sys.h",
        ):
            path = Path(tmp, header)
            path.parent.mkdir(exist_ok=True)
            path.write_text('#include "mock_idf.h"\n', encoding="ascii")

        exe = Path(tmp, "test_si446x.exe")
        subprocess.run([
            "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", tmp, "-I", HERE, "-I", DRIVER / "include",
            DRIVER / "si446x.c", HERE / "test_si446x.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    main()
