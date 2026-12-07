"""Package the self-contained NRO and external licences in the kaiHEN layout."""
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
import argparse
import hashlib
import stat

PREFIX = "switch/nx2-brerun/"


def package(nro: Path, licences: Path, output: Path) -> dict:
    if nro.is_symlink() or not nro.is_file():
        raise ValueError("Expected an ordinary NRO file")
    with nro.open("rb") as source:
        header = source.read(32)
    if header[16:20] != b"NRO0":
        raise ValueError("Invalid NRO header")
    if licences.is_symlink() or not licences.is_dir():
        raise ValueError("Expected an ordinary licence directory")
    entries = {PREFIX + "nx2-brerun.nro": nro}
    for path in sorted(licences.rglob("*")):
        if path.is_symlink() or not (path.is_dir() or path.is_file()):
            raise ValueError("Unsupported licence entry: " + str(path))
        if path.is_dir():
            continue
        name = path.relative_to(licences).as_posix()
        if any(ord(c) < 32 or c in "\\:" for c in name):
            raise ValueError("Non-portable licence path: " + name)
        entries[PREFIX + "licenses/" + name] = path
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_LICENSES.txt", "standin/LICENSE"):
        if PREFIX + "licenses/" + name not in entries:
            raise ValueError("Missing licence: " + name)
    if len({name.casefold() for name in entries}) != len(entries):
        raise ValueError("Case-insensitive path collision")
    records = {name: {"size": path.stat().st_size, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
               for name, path in entries.items()}
    with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
        for name, path in entries.items():
            archive.write(path, name)
    with ZipFile(output) as archive:
        if set(archive.namelist()) != set(records):
            raise ValueError("Unexpected archive inventory")
        for info in archive.infolist():
            expected = records[info.filename]
            if (stat.S_IFMT(info.external_attr >> 16) != stat.S_IFREG or
                    info.file_size != expected["size"] or
                    hashlib.sha256(archive.read(info)).hexdigest() != expected["sha256"]):
                raise ValueError("Archive readback mismatch: " + info.filename)
    return records


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("nro", type=Path)
    parser.add_argument("licences", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    records = package(args.nro, args.licences, args.output)
    print(f"Verified kaiHEN ZIP: one NRO and {len(records) - 1} licence/provenance files.")
