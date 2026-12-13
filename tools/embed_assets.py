"""Prepare verified, immutable resources for the single-file NRO release."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil

parser = argparse.ArgumentParser()
parser.add_argument("output", type=Path)
parser.add_argument("--switch1-source", type=Path)
args = parser.parse_args()
repo = Path(__file__).resolve().parents[1]
args.output.mkdir(parents=True, exist_ok=True)
module = (repo / "standin/standin.nso").read_bytes()
expected = json.loads((repo / "standin/upstream.json").read_text())["binary"]
assert len(module) == expected["bytes"] and hashlib.sha256(module).hexdigest() == expected["sha256"]
(args.output / "brerun-standin.bin").write_bytes(module)
device = (repo / "standin/switch2/device.nso").read_bytes()
device_hash = hashlib.sha256(device).hexdigest()
if device_hash != "39faff2a13dafecedb4173c504bf6a2728480e8ada0722188681a9d894cecef2":
    raise ValueError("Unexpected Switch 2 save module")
(args.output / "brerun-device.bin").write_bytes(device)
print(f"Embedded Switch 2 device saves: {len(device)} bytes, SHA-256 {device_hash}")

files = [(name, repo / name) for name in ("LICENSE", "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_LICENSES.txt",
                                        "standin/LICENSE", "standin/upstream.json", "assets/menu-icons/LICENSE")]
for group in (("common", "switch1") if args.switch1_source else ("common",)):
    files.extend((p.relative_to(repo).as_posix(), p) for p in sorted((repo / "licenses" / group).iterdir()) if p.is_file())
if args.switch1_source:
    files.extend((name, args.switch1_source / source) for name, source in (
        ("LICENSE-NX-BreRun", "LICENSE"), ("LICENSE-SeedSwap", "vendor/seedswap-dump/LICENSE")))
licences = args.output / "licenses"
for name, path in files:
    if name.startswith("licenses/"):
        name = name[len("licenses/"):]
    elif name.startswith("assets/menu-icons/"):
        name = "menu-icons/" + path.name
    elif name.startswith("LICENSE-"):
        name = "switch1/" + name
    destination = licences / name
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(path, destination)
print(f"Embedded upstream stand-in: {len(module)} bytes, SHA-256 {expected['sha256']}; {len(files)} external notice files.")
