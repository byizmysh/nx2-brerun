"""Exercise native resource edits and recovery using the production C code."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
with tempfile.TemporaryDirectory(prefix="brerun-native-resources-") as temporary:
    root = Path(temporary)
    for name in ("native_resources", "native_resource_faults"):
        work = root / name
        work.mkdir()
        flags = ["-Wl,--wrap=write,--wrap=fsync,--wrap=rename"] if name.endswith("faults") else []
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie", "-Isrc",
                        "tests/" + name + ".c", "src/layered/native_resources.c", *flags,
                        "-o", work / "check"], cwd=repo, check=True)
        subprocess.run([work / "check"], cwd=work, env=env, check=True)
    print("Native descriptor grow-only fields, identity, policy preservation and recovery passed (ASan/UBSan).")
