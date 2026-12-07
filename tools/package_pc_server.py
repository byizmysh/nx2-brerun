"""Build standalone BreRun PC Server executables from the current source checkout."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "tools/brerun-server"
TARGETS = [("windows", "amd64"), ("linux", "amd64"), ("darwin", "arm64"), ("darwin", "amd64")]


def package(output):
    version = re.search(r"^version=(.+)$", (ROOT / "build.sh").read_text(), re.M).group(1)
    if output.exists():
        raise SystemExit(f"Choose a new output directory: {output}")
    output.parent.mkdir(exist_ok=True, parents=True)
    env = dict(os.environ, CGO_ENABLED="0", GOWORK="off", GOTOOLCHAIN="local", GOPROXY="off")
    toolchain = subprocess.check_output(["go", "version"], text=True).strip()
    goroot = Path(subprocess.check_output(["go", "env", "GOROOT"], text=True).strip())
    licence = next((p for p in (goroot / "LICENSE", Path("/usr/share/licenses/go/LICENSE")) if p.is_file()), None)
    if licence is None:
        raise SystemExit("The Go distribution's LICENSE file is required for packaging.")
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        stage = Path(temp) / "pc-server"
        stage.mkdir()

        def build(target):
            system, arch = target
            label = "macos" if system == "darwin" else system
            suffix = ".exe" if system == "windows" else ""
            file = stage / f"brerun-server-{label}-{arch}{suffix}"
            subprocess.run(["go", "build", "-p", "4", "-trimpath", "-buildvcs=false", "-ldflags",
                            f"-s -w -X main.version={version}", "-o", file, "."],
                           cwd=SERVER, env={**env, "GOOS": system, "GOARCH": arch}, check=True)
            meta = subprocess.check_output(["go", "version", "-m", file], text=True)
            if any(f"build\t{k}={v}" not in meta for k, v in (("GOOS", system), ("GOARCH", arch), ("CGO_ENABLED", "0"))):
                raise RuntimeError(f"Incorrect target in {file.name}")
            return dict(file=file.name, os=system, arch=arch, sha256=hashlib.sha256(file.read_bytes()).hexdigest())

        with ThreadPoolExecutor(max_workers=2) as pool:
            binaries = list(pool.map(build, TARGETS))
        shutil.copyfile(SERVER / "README.md", stage / "README.md")
        shutil.copyfile(ROOT / "LICENSE", stage / "LICENSE-BreRun.txt")
        shutil.copyfile(licence, stage / "LICENSE-Go.txt")
        (stage / "build.json").write_text(json.dumps(dict(version=version, toolchain=toolchain, binaries=binaries), indent=2) + "\n")
        (stage / "SHA256SUMS").write_text("".join(
            f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(stage.iterdir())))
        stage.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    package(parser.parse_args().output.resolve())
