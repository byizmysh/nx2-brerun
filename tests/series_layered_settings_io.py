"""Verify that incomplete reads cannot select the default LayeredFS save route."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-layered-config-") as directory:
    exe = Path(directory) / "config"
    subprocess.run(["c++", "-std=gnu++20", "-O1", "-g", "-Wall", "-Wextra", "-Wno-missing-field-initializers",
                    "-DTEST_CONFIG_IO", "-ffunction-sections", "-fdata-sections", "-Isrc",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    "tests/sd_save_settings.cpp", "src/layered/bridge.cpp",
                    "-Wl,--gc-sections,--wrap=fgetc,--wrap=fclose", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], cwd=directory, check=True, timeout=15)
