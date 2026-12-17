"""Check the local LVGL API, then run the mode callbacks with in-memory doubles."""

from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[1]
MAIN = FIRMWARE / "main"
LVGL = FIRMWARE / "managed_components" / "lvgl__lvgl"


def main():
    gcc = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]
    if (LVGL / "lvgl.h").is_file():
        subprocess.run([
            *gcc, "-fsyntax-only", "-DLV_CONF_SKIP", "-DLV_KCONFIG_IGNORE",
            "-I", LVGL, MAIN / "lvgl_demo_ui.c",
        ], check=True)
    else:
        print("Skipping the LVGL header check until managed components are installed.")

    with tempfile.TemporaryDirectory(prefix="rfstation-ui-") as tmp:
        exe = Path(tmp, "test_ui.exe")
        subprocess.run([
            *gcc, "-I", HERE, "-I", MAIN, HERE / "test_ui.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    main()
