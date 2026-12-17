"""Exercise boot-time SD mounting and scan logging with simulated hardware."""

from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
MAIN = HERE.parents[1] / "main"


def main():
    with tempfile.TemporaryDirectory(prefix="rfstation-storage-") as tmp:
        for header in ("driver/gpio.h", "driver/sdmmc_host.h", "esp_vfs_fat.h", "esp_err.h"):
            path = Path(tmp, header)
            path.parent.mkdir(exist_ok=True)
            path.write_text('#include "mock_idf.h"\n', encoding="ascii")
        exe = Path(tmp, "test_storage.exe")
        subprocess.run([
            "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", tmp, "-I", HERE, "-I", MAIN,
            MAIN / "sd_storage.c", HERE / "test_storage.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True, timeout=10)

        for header in ("freertos/FreeRTOS.h", "freertos/queue.h", "freertos/task.h",
                       "esp_timer.h", "esp_log.h"):
            path = Path(tmp, header)
            path.parent.mkdir(exist_ok=True)
            path.write_text('#include "mock_log.h"\n', encoding="ascii")
        exe = Path(tmp, "test_scan_log.exe")
        subprocess.run([
            "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", tmp, "-I", HERE, "-I", MAIN,
            MAIN / "scan_log.c", HERE / "test_scan_log.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], cwd=tmp, check=True, timeout=10)


if __name__ == "__main__":
    main()
