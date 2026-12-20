"""Run the existing NUP reader and split metadata checks under sanitizers."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-nup-reader-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", work / "fixture.nup"], check=True)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-I" + str(work / "runtime"),
                    "-ffunction-sections", "-fdata-sections", "tests/check.c", "src/nso.c", "src/nup.c",
                    "src/nup_parts.c", "src/nup_lz4b.c", "src/zbic.c", "src/virtual_romfs.c", "src/game_memory.c",
                    "src/settings.c", "src/launch_error.c", "-lzstd", "-lcrypto", "-Wl,--gc-sections", "-o", work / "check"],
                   cwd=repo, check=True)
    subprocess.run([work / "check", work / "fixture.nup", "fixture"], check=True, cwd=work,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    cases = []
    for log in (24, 25, 26):
        output = work / f"window-{1 << (log-20)}.nup"
        subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", output, str(log)], check=True)
        cases.append(output.name)
    for log, mode in ((25, "small"), (26, "small"), (26, "small-multi"), (26, "small-damaged"), (27, "small")):
        output = work / f"{mode}-{log}.nup"
        subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", output, str(log), mode], check=True)
        cases.append(output.name)
    for mode in ("multiframe", "truncated", "extra", "damaged"):
        output = work / f"end-{mode}.nup"
        subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", output, "24", mode], check=True)
        cases.append(output.name)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-ffunction-sections", "-fdata-sections",
                    "tests/nup_windows.c", "src/nup.c", "src/nup_lz4b.c", "src/virtual_romfs.c",
                    "-lzstd", "-Wl,--gc-sections,--wrap=malloc", "-o", work / "windows"], cwd=repo, check=True)
    subprocess.run([work / "windows", *cases], cwd=work, check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
