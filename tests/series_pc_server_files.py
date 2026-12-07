"""Check read-only serving, split inputs and changed library files without a socket."""
import os
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-pc-file-tests-") as directory:
    env = {**os.environ, "GOTOOLCHAIN": "local", "GOPROXY": "off"}
    env.setdefault("GOCACHE", directory)
    subprocess.run(["go", "test", "-count=1", "./..."], env=env, cwd=repo / "tools/brerun-server", check=True)
