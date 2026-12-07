"""Exercise the shared archive list, navigation and both install layouts on host."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
sources = [root / "tests/archive_inventory.c", root / "src/archive_inventory.c",
           root / "src/library_cache.c", root / "src/switch_archive.c"]
with tempfile.TemporaryDirectory() as work:
    for test_install in (False, True):
        output = Path(work) / ("test-install" if test_install else "standard")
        command = ["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                   "-ffunction-sections", "-fdata-sections", "-I" + str(root / "src")]
        if test_install:
            command.append("-DIZ_BRERUN_TEST_INSTALL")
        command += [*(str(source) for source in sources), "-Wl,--gc-sections", "-o", str(output)]
        subprocess.run(command, check=True)
        subprocess.run([str(output)], check=True)

print("Archive roots, status, navigation and v3/v4 cache passed for both SD layouts.")
