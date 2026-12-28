"""Exercise the actual library worker and source switching with delayed transports."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    binary = Path(work) / "external-library"
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-O1", "-g",
                    "-fno-omit-frame-pointer", "-fsanitize=address,undefined", "-no-pie", "-pthread",
                    "-I" + str(repo / "src"), str(repo / "tests/external_library_ui.c"), str(repo / "src/pc_reader.c"), "-o", binary],
                   check=True)
    subprocess.run([binary], check=True, timeout=15)
    subprocess.run([binary, "focus"], check=True, timeout=15)
    subprocess.run([binary, "hotplug"], check=True, timeout=15)
    subprocess.run([binary, "protocol"], check=True, timeout=15)
    subprocess.run([binary, "mods"], check=True, timeout=15)
    subprocess.run([binary, "files"], check=True, timeout=15)
    subprocess.run([binary, "archives"], check=True, timeout=15)
    subprocess.run([binary, "cleanup"], check=True, timeout=15)
