"""Describe and verify the files shipped for both NX2 BreRun SD layouts."""

import hashlib
import json
import re
import stat
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile


MANIFEST_NAME = "nx2-brerun-package.json"
LEGACY_SCHEMA = 1
NOTICES_SCHEMA = 2
PACKAGE_SCHEMA = 3
IZ2S_ROOT = "iz2s/modules/nx2-brerun"
KAIHEN_ROOT = "switch/nx2-brerun"
SHARED_FILES = (
    "nx2-brerun.nro", "standin.nso", "LICENSE-standin", "SAVES.md",
    "README-standin.md", "standin-upstream.json", "TEST-SD-SAVES.txt",
)
COMMON_LICENSES = (
    "GCC-Runtime-Exception-3.1.txt", "GPL-2.0.txt", "GPL-3.0.txt",
    "Newlib.txt", "Noto-Sans-OFL-1.1.txt", "libnx-ISC.txt", "libounce-ISC.txt",
    "mimalloc-MIT.txt", "ouncevk-Mesa.rst", "zlib.txt",
)
SWITCH1_LICENSES = (
    "Boost-BSL-1.0.txt", "LZ4-BSD-2-Clause.txt", "Maxwell-shader-compiler-MPL-2.0.md",
    "SPIRV-Cross.txt", "SPIRV-Headers-MIT.txt", "dav1d-BSD-2-Clause.txt",
    "fmt-MIT.rst", "range-v3-BSL-1.0.txt", "sirit-BSD-3-Clause.txt",
)
JSON_LIMIT = 128 * 1024


def package_paths(switch1: bool = True, schema: int = PACKAGE_SCHEMA) -> set:
    """Only these files may be installed or replaced by this package format."""
    paths = {f"{root}/{name}" for root in (IZ2S_ROOT, KAIHEN_ROOT) for name in SHARED_FILES}
    names = ["LICENSE", "THIRD_PARTY_NOTICES.md"]
    names.extend("licenses/common/" + name for name in COMMON_LICENSES)
    if schema >= 3:
        names.append("licenses/common/ftpsrv-MIT.txt")
    if switch1:
        names.extend(("LICENSE-NX-BreRun", "LICENSE-SeedSwap"))
        names.extend("licenses/switch1/" + name for name in SWITCH1_LICENSES)
    if schema >= NOTICES_SCHEMA:
        names.append("THIRD_PARTY_LICENSES.txt")
        paths.update(f"{KAIHEN_ROOT}/{name}" for name in names)
    paths.update(f"{IZ2S_ROOT}/{name}" for name in names)
    paths.add(f"{IZ2S_ROOT}/launcher.nro")
    return paths


def validate_manifest(doc) -> None:
    if not isinstance(doc, dict) or set(doc) != {"schema", "version", "files"}:
        raise ValueError("Invalid BreRun package manifest")
    schema = doc["schema"]
    if type(schema) is not int or schema not in (LEGACY_SCHEMA, NOTICES_SCHEMA, PACKAGE_SCHEMA):
        raise ValueError("Unsupported BreRun package schema")
    version = doc["version"]
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]{1,4}(?:\.[0-9]{1,4}){1,2}(?:-[0-9]{1,6})?", version):
        raise ValueError("Invalid BreRun package version")
    files = doc["files"]
    if not isinstance(files, dict) or set(files) not in (package_paths(False, schema), package_paths(True, schema)):
        raise ValueError("Package includes unknown files or lacks part of an install layout")
    for path, entry in files.items():
        if not isinstance(entry, dict) or set(entry) != {"size", "sha256"}:
            raise ValueError(f"Invalid record for {path}")
        if type(entry["size"]) is not int or not 0 < entry["size"] < 2**32:
            raise ValueError(f"Invalid file size for {path}")
        if not isinstance(entry["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", entry["sha256"]):
            raise ValueError(f"Invalid SHA-256 for {path}")
    kaihen = KAIHEN_ROOT + "/"
    for path, entry in files.items():
        if path.startswith(kaihen):
            name = path[len(kaihen):]
            if files[f"{IZ2S_ROOT}/{name}"] != entry:
                raise ValueError(f"Install layouts disagree on {name}")
    if files[f"{IZ2S_ROOT}/launcher.nro"] != files[f"{IZ2S_ROOT}/nx2-brerun.nro"]:
        raise ValueError("The IZ2S launcher aliases differ")


def _members(bundle: ZipFile) -> dict:
    entries = {}
    seen = set()
    allowed = package_paths() | {MANIFEST_NAME}
    for entry in bundle.infolist():
        name = entry.filename
        if name != entry.orig_filename or name not in allowed or name.casefold() in seen:
            raise ValueError(f"Unexpected or duplicate ZIP path: {name!r}")
        mode = stat.S_IFMT(entry.external_attr >> 16)
        if (mode not in (0, stat.S_IFREG) or entry.external_attr & 0x10 or
                entry.flag_bits & 1 or entry.compress_type not in (ZIP_STORED, ZIP_DEFLATED)):
            raise ValueError(f"Unsupported member type for {name}")
        seen.add(name.casefold())
        entries[name] = entry
    return entries


def _unique_pairs(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate metadata key: {key}")
        result[key] = value
    return result


def _read_json(bundle, name):
    if bundle.getinfo(name).file_size > JSON_LIMIT:
        raise ValueError(f"Package metadata exceeds size limit: {name}")
    return json.loads(bundle.read(name).decode("utf-8"), object_pairs_hook=_unique_pairs)


def read_manifest(bundle: ZipFile) -> dict:
    entries = _members(bundle)
    if MANIFEST_NAME not in entries:
        raise ValueError("Missing BreRun package manifest")
    doc = _read_json(bundle, MANIFEST_NAME)
    validate_manifest(doc)
    files = doc["files"]
    if set(entries) - {MANIFEST_NAME} != set(files):
        raise ValueError("ZIP file list disagrees with the BreRun manifest")
    for path, record in files.items():
        if entries[path].file_size != record["size"]:
            raise ValueError(f"ZIP size disagrees with the manifest for {path}")
    return doc


def _file_record(bundle, path):
    sha = hashlib.sha256()
    size = 0
    with bundle.open(path) as source:
        while chunk := source.read(1024 * 1024):
            size += len(chunk)
            sha.update(chunk)
    return {"size": size, "sha256": sha.hexdigest()}


def _verify_module(bundle, files):
    upstream = _read_json(bundle, f"{IZ2S_ROOT}/standin-upstream.json")
    binary = upstream.get("binary") if isinstance(upstream, dict) else None
    record = files[f"{IZ2S_ROOT}/standin.nso"]
    if (not isinstance(binary, dict) or binary.get("path") != "standin.nso" or
            type(binary.get("bytes")) is not int or binary["bytes"] != record["size"] or
            binary.get("sha256") != record["sha256"]):
        raise ValueError("The save module disagrees with its upstream record")


def verify_payload(bundle: ZipFile, manifest: dict) -> None:
    """Stream all payload bytes, including ZIP CRC verification by ZipFile."""
    for path, expected in manifest["files"].items():
        if _file_record(bundle, path) != expected:
            raise ValueError(f"Package contents disagree with the manifest for {path}")
    _verify_module(bundle, manifest["files"])


def write_manifest(bundle: ZipFile, version: str) -> dict:
    """Seal the finished payload. Call before closing the output ZipFile."""
    entries = _members(bundle)
    if MANIFEST_NAME in entries:
        raise ValueError("The package already has a manifest")
    files = {path: _file_record(bundle, path) for path in sorted(entries)}
    manifest = {"schema": PACKAGE_SCHEMA, "version": version, "files": files}
    validate_manifest(manifest)
    _verify_module(bundle, files)
    data = json.dumps(manifest, indent=2, sort_keys=True) + "\n"
    bundle.writestr(MANIFEST_NAME, data.encode("utf-8"))
    return manifest
