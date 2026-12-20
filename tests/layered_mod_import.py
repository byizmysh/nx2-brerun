#!/usr/bin/env python3
from pathlib import Path
import os
import subprocess
import tempfile
import zipfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    exe = root / "test"
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DIZ_MODIMPORT_TEST",
                    str(repo/"src/layered/modimport.cpp"), str(repo/"tests/layered_mod_import.cpp"),
                    str(repo/"tests/resource_faults.cpp"), "-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write", "-lminizip", "-larchive", "-lz", "-o", str(exe)], check=True)
    data = root/"card"
    inbox = data/"downloads"
    inbox.mkdir(parents=True)
    zipname = inbox/"Tex.zip"
    final = data/"mods/Tex"
    file = final/"romfs/UI/text"
    def execute(action, expected=0, cut=None, fault=None):
        env = os.environ.copy()
        if cut: env["BRERUN_IMPORT_CUT"] = cut
        if fault: env.update(fault)
        result = subprocess.run([exe, data, action], capture_output=True, text=True, env=env)
        assert result.returncode == expected, (action, cut, result.returncode, result.stdout, result.stderr)
        return result.stdout.strip()
    def write(entries, compression=zipfile.ZIP_DEFLATED):
        with zipfile.ZipFile(zipname, "w", compression=compression) as z:
            for name,payload in entries:
                z.writestr(name,payload)
    def game(text):
        write([("Tex/romfs/UI/text", text), ("Tex/romfs/Text-Ω.dat", b"resource"), ("Tex/about.txt", "Example")])
    game("v1")
    execute("changed", 1)
    assert not final.exists()
    execute("install")
    assert file.read_text() == "v1" and (final/"romfs/Text-Ω.dat").is_file()
    assert not (data/"profiles/selection.txt").exists()
    game("v2")
    assert "space" in execute("install",1,fault={"BRERUN_CARD_FULL":"1"})
    execute("install",1,fault={"BRERUN_WRITE_FULL":"/new/romfs/UI/text"})
    execute("recover")
    assert file.read_text()=="v1" and not (data/".brerun-mod-import").exists()

    for step in ("stage", "file", "before-publish", "published"):
        execute("install",77,step)
        execute("recover")
        assert file.read_text() == ("v2" if step == "published" else "v1")
        assert not (data/".brerun-mod-import").exists()
    for entry in ("../escape", "/romfs/file", "romfs/../out", "romfs/dir\\file", "romfs/Dir./x",
                  "romfs/AUX.txt", "romfs/UI /file", "romfs/.alias", "exefs/main", "romfs/code/main",
                  "romfs/ui/module.nro", "romfs/x.ips", "romfs/foo:bar", "romfs/"+"d/"*17+"f"):
        write([(entry,b"x")])
        assert execute("inspect",1)
    for entries in [[("romfs/UI/x",b"a"),("romfs/ui/y",b"b")],
                    [("romfs/UI",b"a"),("romfs/UI/a",b"b")],
                    [("romfs/F",b"a"),("romfs/f",b"b")],
                    [("romfs/file",b"a"),("outside.txt",b"b")]]:
        write(entries)
        assert execute("inspect",1)
    link = zipfile.ZipInfo("romfs/link")
    link.external_attr = (0o120777 << 16)
    write([(link,"../../outside")])
    assert execute("inspect",1)
    write([("romfs/texture.bin", b"\x7fELFnot-a-texture")])
    assert execute("install",1) and file.read_text()=="v2"
    write([("romfs/new.txt","CRC-test-payload")],zipfile.ZIP_STORED)
    zipname.write_bytes(zipname.read_bytes().replace(b"CRC-test-payload",b"xxx-test-payload",1))
    assert execute("install",1) and file.read_text()=="v2"
    game("v3")
    execute("install",77,"before-publish")
    final.mkdir()
    (final/"other").write_text("another tool")
    assert execute("recover",1)
    assert (final/"other").read_text()=="another tool" and (data/".brerun-mod-import/old/romfs/UI/text").read_text()=="v2"
    (final/"other").unlink(); final.rmdir()
    execute("recover")
    assert file.read_text()=="v2"
    (final/".brerun-resource-id").unlink()
    assert execute("install",1) and file.read_text()=="v2"
print("ZIP resources, FAT aliases, unsafe entries, content checks, ownership and interrupted publication passed.")
