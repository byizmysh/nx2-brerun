"""Build standalone BreRun PC Link executables from the current source checkout."""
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
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "tools/brerun-server"
TARGETS = [(os_name, arch) for os_name in ("windows", "linux", "darwin", "freebsd")
           for arch in ("amd64", "arm64")] + [("linux", "arm")]


def package(output, revision=0):
    version = re.search(r"^version=(.+)$", (ROOT / "build.sh").read_text(), re.M).group(1)
    if revision < 0:
        raise SystemExit("PC Link revision must be non-negative")
    if revision:
        version += f".{revision}"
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
            platform = "armv7" if arch == "arm" else arch
            suffix = ".exe" if system == "windows" else ""
            file = stage / f"brerun-server-{label}-{platform}{suffix}"
            subprocess.run(["go", "build", "-p", "4", "-trimpath", "-buildvcs=false", "-ldflags",
                            f"-s -w -X main.version={version}", "-o", file, "."],
                           cwd=SERVER, env={**env, "GOOS": system, "GOARCH": arch, "GOARM": "7"}, check=True)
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
        for target in binaries:
            exe = stage / target["file"]
            name = exe.stem.replace("brerun-server-", f"brerun-pc-link-v{version}-")
            with zipfile.ZipFile(stage / f"{name}.zip", "w", compression=zipfile.ZIP_DEFLATED) as bundle:
                for src in (exe, stage/"README.md", stage/"LICENSE-BreRun.txt", stage/"LICENSE-Go.txt"):
                    bundle.write(src, src.name)
                if target["os"] == "windows":
                    bundle.writestr("Choose game folder.cmd", f'@echo off\r\n"%~dp0{exe.name}" --choose\r\n')
                else:
                    ext = "command" if target["os"] == "darwin" else "sh"
                    for label, args in [("Start PC Link",""), ("Choose game folder"," --choose")]:
                        entry = zipfile.ZipInfo(f"{label}.{ext}")
                        entry.create_system = 3
                        entry.external_attr = 0o100755 << 16
                        bundle.writestr(entry, f'#!/bin/sh\ncd "$(dirname "$0")" || exit 1\nexec "./{exe.name}"{args}\n')
        (stage / "SHA256SUMS").write_text("".join(
            f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(stage.iterdir())))
        stage.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--revision", type=int, default=0, help="PC Link-only revision for the current NRO version")
    args = parser.parse_args()
    package(args.output.resolve(), args.revision)
