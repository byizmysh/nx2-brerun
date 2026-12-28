"""Read an isolated SD fixture through the production worker, with a stalled HEN reply."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / "src/browser.c").read_text()
state = browser[browser.index("static struct {\n    BrHenReport report;"):browser.index("static void collect_footer(")]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    kai = work / "sdmc:/kaihen"
    lib = kai / "lib"
    lib.mkdir(parents=True)
    for name, metadata in {
        "Example": {"auto_start": False, "requires_reboot": True, "load_priority": 30},
        "Other": {"auto_start": "false"}, "Quiet": None, "Extra": {"auto_start": True}
    }.items():
        folder = kai / "plugins" / name
        folder.mkdir(parents=True)
        (folder / (name+".nso")).write_bytes(b"no code")
        if metadata:
            (folder / "toolbox.json").write_text(json.dumps(metadata))
    (kai / "plugins/Misc.nso").write_bytes(b"old layout")
    files = []
    payload = b"test"*100000
    for i in range(8):
        name = f"libexample{i}.so.1"
        files.append(dict(path="kaihen/lib/"+name, sha256=hashlib.sha256(payload).hexdigest(), size=len(payload)))
        if i != 1:
            (lib / name).write_bytes(b"x" if i == 2 else b"!" + payload[1:] if i == 3 else payload)
    obj = dict(version="20261219.1",hen_reload=1,components=[
        dict(name="libounce",version="20261127-1",files=files[:2]),
        dict(name="ouncevk",version="20261123.1-1",files=files[2:])])
    manifest = kai / "system.json"
    manifest.write_text(json.dumps(obj)+"\n")
    (work / "state.inc").write_text(state)
    exe = work / "check"
    subprocess.run(["cc","-std=gnu17","-Wall","-Wextra","-Werror","-O2","-pthread","-Isrc","-I"+tmp,
                    "tests/kaihen_status.c","src/kaihen_status.c","-Wl,--wrap=open","-Wl,--wrap=fopen",
                    "-ljson-c","-lcrypto","-o",exe], check=True,cwd=repo)
    def run(*args):
        subprocess.run([exe,*args],cwd=work,check=True,timeout=8)
    run()
    assert manifest.read_text() == json.dumps(obj)+"\n"
    for attr, val in (("path","kaihen/lib/../../outside"),("path",files[1]["path"]),("sha256","!"+63*"0"),
                      ("size",-1),("size","100"),("path","kaihen/lib/libx.so\x00.other")):
        orig=files[0][attr]
        files[0][attr]=val
        manifest.write_text(json.dumps(obj))
        run("invalid")
        files[0][attr]=orig
    manifest.write_text(json.dumps(obj)+" garbage")
    run("invalid")
    manifest.unlink()
    run("invalid")
print("PASS kaiHEN status, async cancel, refresh, plugins, explicit size/SHA-256 and invalid manifests")
