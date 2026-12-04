"""Verify the SD release format against disposable, in-memory ZIP files."""

import hashlib
import io
import json
from pathlib import Path
import stat
import sys
import unittest
import warnings
from zipfile import BadZipFile, ZipFile, ZipInfo

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import release_manifest as package


VERSION = "0.9.0-26"
IZ = package.IZ2S_ROOT
KAI = package.KAIHEN_ROOT
NAME = package.MANIFEST_NAME


def release_files(full=True, schema=package.PACKAGE_SCHEMA):
    module = b"save module"
    upstream = {"binary": {"path": "standin.nso", "bytes": len(module),
                           "sha256": hashlib.sha256(module).hexdigest()}}
    data = {}
    for path in package.package_paths(full, schema):
        basename = path.rsplit("/", 1)[1]
        if basename.endswith(".nro"):
            data[path] = b"launcher payload"
        elif basename == "standin.nso":
            data[path] = module
        elif basename == "standin-upstream.json":
            data[path] = json.dumps(upstream).encode()
        else:
            data[path] = (basename + " fixture").encode()
    return data


def make_zip(entries):
    buf = io.BytesIO()
    with warnings.catch_warnings(), ZipFile(buf, "w") as archive:
        warnings.simplefilter("ignore", UserWarning)
        for path, data in entries:
            archive.writestr(path, data)
    return buf.getvalue()


def seal(files, schema=package.PACKAGE_SCHEMA):
    buf = io.BytesIO(make_zip(files.items()))
    with ZipFile(buf, "a") as archive:
        if schema != package.PACKAGE_SCHEMA:
            manifest = {
                "schema": schema, "version": VERSION,
                "files": {name: {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
                          for name, data in files.items()},
            }
            archive.writestr(NAME, json.dumps(manifest).encode())
        else:
            manifest = package.write_manifest(archive, VERSION)
    return buf.getvalue(), manifest


def verify(raw):
    with ZipFile(io.BytesIO(raw)) as archive:
        manifest = package.read_manifest(archive)
        package.verify_payload(archive, manifest)
    return manifest


class ReleaseManifestTests(unittest.TestCase):
    def setUp(self):
        self.files = release_files()
        self.raw, self.doc = seal(self.files)

    def bundle(self, files=None, manifest=None):
        members = self.files if files is None else files
        doc = self.doc if manifest is None else manifest
        return make_zip([*members.items(), (NAME, json.dumps(doc).encode())])

    def test_round_trip_with_both_build_configurations(self):
        for schema in (package.LEGACY_SCHEMA, package.NOTICES_SCHEMA, package.PACKAGE_SCHEMA):
            for full in (False, True):
                with self.subTest(schema=schema, full=full):
                    raw, doc = seal(release_files(full, schema), schema)
                    self.assertEqual(verify(raw), doc)
                    self.assertEqual(set(doc["files"]), package.package_paths(full, schema))
                    self.assertEqual(doc["version"], VERSION)
                    self.assertEqual(doc["schema"], schema)

    def test_unknown_paths_or_partial_install(self):
        for path in (f"{KAI}/save-lfs-1/00/game.sav", f"{IZ}/licenses/own-save.dat",
                     f"{IZ}/../nx2-brerun/launcher.nro", f"/{IZ}/launcher.nro",
                     f"{KAI}\\standin.nso", f"{KAI}/STANDIN.NSO"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                verify(self.bundle(dict(self.files, **{path: b"bad"})))
        for key in (f"{KAI}/nx2-brerun.nro", f"{IZ}/licenses/switch1/sirit-BSD-3-Clause.txt",
                     f"{KAI}/LICENSE", f"{KAI}/THIRD_PARTY_LICENSES.txt", f"{KAI}/licenses/common/ftpsrv-MIT.txt"):
            with self.subTest(key=key):
                files = self.files.copy()
                del files[key]
                with self.assertRaises(ValueError):
                    verify(self.bundle(files))
                with self.assertRaises(ValueError):
                    seal(files)

    def test_zip_duplicate_and_symlink(self):
        path = f"{IZ}/launcher.nro"
        symbolic = ZipInfo(path)
        symbolic.create_system = 3
        symbolic.external_attr = (stat.S_IFLNK | 0o777) << 16
        base = list(self.files.items()) + [(NAME, json.dumps(self.doc).encode())]
        with self.assertRaises(ValueError):
            verify(make_zip(base + [(path, b"duplicate")]))
        with self.assertRaises(ValueError):
            verify(make_zip([(symbolic if name == path else name, data) for name, data in base]))

    def test_size_and_hash_both_verified(self):
        paths = [f"{root}/THIRD_PARTY_NOTICES.md" for root in (IZ, KAI)]
        for path in paths:
            self.doc["files"][path]["size"] += 1
        with self.assertRaisesRegex(ValueError, "size"):
            verify(self.bundle())
        for path in paths:
            self.doc["files"][path]["size"] -= 1
            self.doc["files"][path]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "contents"):
            verify(self.bundle())

    def test_wrong_alias_and_wrong_save_module(self):
        for path in (f"{IZ}/launcher.nro", f"{KAI}/nx2-brerun.nro",
                     f"{KAI}/standin.nso", f"{KAI}/THIRD_PARTY_LICENSES.txt"):
            with self.subTest(path=path):
                files = self.files | {path: b"different contents"}
                with self.assertRaises(ValueError):
                    seal(files)
                with self.assertRaises(ValueError):
                    verify(self.bundle(files))
        files = self.files.copy()
        for root in (IZ, KAI):
            files[f"{root}/standin.nso"] = b"other module"
        with self.assertRaisesRegex(ValueError, "upstream record"):
            seal(files)

    def test_local_manifest_types_and_duplicate_json_keys(self):
        for bad in (dict(self.doc, schema=True), dict(self.doc, version="../../1"),
                    dict(self.doc, files=self.doc["files"] | {"save.dat": {}})):
            with self.assertRaises(ValueError):
                package.validate_manifest(bad)
        path = f"{IZ}/THIRD_PARTY_NOTICES.md"
        self.doc["files"][path]["size"] = True
        with self.assertRaises(ValueError):
            package.validate_manifest(self.doc)
        schema = f'"schema": {self.doc["schema"]}'
        text = json.dumps(self.doc).replace(schema, f'{schema}, {schema}', 1)
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            verify(make_zip([*self.files.items(), (NAME, text.encode())]))

    def test_truncated_archive_and_corrupt_member(self):
        with self.assertRaises(BadZipFile):
            verify(self.raw[:-22])
        crc_bad = self.raw.replace(b"launcher payload", b"launcher payloaX", 1)
        self.assertNotEqual(crc_bad, self.raw)
        with self.assertRaises(BadZipFile):
            verify(crc_bad)
        with self.assertRaisesRegex(ValueError, "Missing"):
            verify(make_zip(self.files.items()))


if __name__ == "__main__":
    unittest.main()
