"""Exercise the actual PC updater against disposable SD trees."""
from contextlib import contextmanager
import errno
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import BadZipFile, ZipFile

from series_release_manifest import release_files, seal, IZ, KAI
import sd_update as updater


class Interrupted(Exception):
    pass


@contextmanager
def stop_after(operation, nth, remove=False):
    """Stop immediately after a selected live-file rename or unlink."""
    target = Path.unlink if remove else updater.os.replace
    count = 0

    def event(*args, **kwargs):
        nonlocal count
        target(*args, **kwargs)
        if operation(*args):
            count += 1
            if count == nth:
                raise Interrupted()

    owner, name = (Path, 'unlink') if remove else (updater.os, 'replace')
    with patch.object(owner, name, event):
        yield
    if count < nth:
        raise AssertionError('Fault point was not reached')


class UpdateTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.card = self.root/'card'
        self.card.mkdir()
        self.archive = self.root/'release.zip'
        self.files = release_files()
        self.archive.write_bytes(seal(self.files)[0])
        self.save = self.card / IZ / 'nsz-game/save-lfs-1/профиль/進行.sav'
        self.save.parent.mkdir(parents=True)
        self.save.write_bytes(b'current progress')
        self.original = {}
        for name in sorted(self.files):
            if name.startswith(IZ + '/') and name.endswith(('.nro', '.nso')):
                self.write(name, ('previous-' + name).encode())

    def write(self, name, data):
        p = self.card/name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        self.original[name] = data

    def assert_payload(self, files):
        for name in self.files:
            p = self.card/name
            if name in files:
                self.assertEqual(p.read_bytes(), files[name], name)
            else:
                self.assertFalse(p.exists(), name)
        self.assertEqual(self.save.read_bytes(), b'current progress')

    def test_roundtrip_clean_or_existing_both_layouts(self):
        self.write(f'{KAI}/nx2-brerun.nro', b'previous kaiHEN')
        updater.install(self.archive, self.card)
        self.assert_payload(self.files)
        self.assertIn('already installed', updater.install(self.archive, self.card))
        updater.rollback(self.card)
        self.assert_payload(self.original)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_truncated_archive_and_incomplete_stage_keep_original(self):
        raw = self.archive.read_bytes()
        self.archive.write_bytes(raw[:-19])
        with self.assertRaises(BadZipFile):
            updater.install(self.archive, self.card)
        self.assertFalse((self.card/updater.CONTROL).exists())
        self.archive.write_bytes(raw)
        real = updater.transfer
        def disk_full(stream, path):
            if path.name == 'old-0' or path.name == 'new-2':
                path.write_bytes(b'partial')
                raise OSError(errno.ENOSPC, 'full')
            return real(stream, path)
        with patch.object(updater, 'transfer', disk_full), self.assertRaises(OSError):
            updater.install(self.archive, self.card)
        self.assert_payload(self.original)
        self.assertFalse((self.card/updater.CONTROL/'current.json').exists())
        updater.install(self.archive, self.card)
        self.assert_payload(self.files)

    def test_followup_update_retains_immediately_previous_release(self):
        updater.install(self.archive, self.card)
        newer = dict(self.files)
        for name in newer:
            if name.endswith('.nro'):
                newer[name] += b' revision 2'
        self.archive.write_bytes(seal(newer)[0])
        updater.install(self.archive, self.card)
        self.assert_payload(newer)
        self.archive.unlink()
        updater.rollback(self.card)
        self.assert_payload(self.files)

    def test_failed_upgrade_keeps_the_previous_rollback_point(self):
        updater.install(self.archive, self.card)
        newer = {name: data + b' updated' if name.endswith('.nro') else data
                 for name, data in self.files.items()}
        self.archive.write_bytes(seal(newer)[0])
        with patch.object(updater, 'transfer', side_effect=OSError(errno.ENOSPC, 'full')):
            with self.assertRaises(OSError):
                updater.install(self.archive, self.card)
        self.assert_payload(self.files)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def leave_staged(self, marked, complete):
        with updater.locked(self.card) as (root, base):
            active = updater.current(base)
            txn = base / ('txn-' + 'e' * 32)
            txn.mkdir()
            if marked:
                marker = {'id': txn.name, 'before': active['id'] if active else None}
                updater.atomic_bytes(base/'preparing.json', json.dumps(marker).encode())
            if complete:
                with ZipFile(self.archive) as bundle:
                    updater.stage(root, txn, bundle, updater.read_manifest(bundle))
            else:
                (txn/'new-0').write_bytes(b'unfinished file')
            return txn

    def test_first_interrupted_staging_can_be_discarded(self):
        for marked in (False, True):
            with self.subTest(marked=marked):
                txn = self.leave_staged(marked, complete=False)
                for _ in range(2):
                    self.assertIn('retained', updater.rollback(self.card))
                    self.assertFalse(txn.exists())
                    self.assert_payload(self.original)
                updater.install(self.archive, self.card)
                updater.rollback(self.card)

    def test_rollback_of_unpublished_upgrade_keeps_the_running_release(self):
        updater.install(self.archive, self.card)
        newer = {name: data + b' next' if name.endswith('.nro') else data
                 for name, data in self.files.items()}
        self.archive.write_bytes(seal(newer)[0])
        for marked in (False, True):
            for complete in (False, True):
                with self.subTest(marked=marked, complete=complete):
                    txn = self.leave_staged(marked, complete)
                    for _ in range(2):
                        self.assertIn('retained', updater.rollback(self.card))
                        self.assertFalse(txn.exists())
                        self.assert_payload(self.files)
                    updater.install(self.archive, self.card)
                    self.assert_payload(newer)
                    updater.rollback(self.card)
                    self.assert_payload(self.files)

    def test_legacy_recovery_releases_staging_space_for_the_receipt(self):
        updater.install(self.archive, self.card)
        txn = self.leave_staged(marked=False, complete=False)
        write = updater.atomic_bytes
        def write_on_full_card(path, data):
            if path.name == 'preparing.json' and (txn/'new-0').stat().st_size:
                raise OSError(errno.ENOSPC, 'full')
            write(path, data)
        with patch.object(updater, 'atomic_bytes', write_on_full_card):
            self.assertIn('retained', updater.rollback(self.card))
        self.assertFalse(txn.exists())
        self.assert_payload(self.files)

    def test_interrupt_at_every_install_promotion(self):
        def promotion(src, dst):
            return Path(src).name.startswith('new-')
        for n in range(1, len(self.files) + 1):
            with self.subTest(n=n):
                with self.assertRaises(Interrupted), stop_after(promotion, n):
                    updater.install(self.archive, self.card)
                updater.rollback(self.card)
                self.assert_payload(self.original)

    def test_restart_after_failed_install_or_interrupted_rollback(self):
        with self.assertRaises(Interrupted), stop_after(lambda src, dst: Path(src).name.startswith('new-'), 3):
            updater.install(self.archive, self.card)
        updater.install(self.archive, self.card)
        self.assert_payload(self.files)
        with self.assertRaises(Interrupted), stop_after(lambda src, dst: Path(src).name.startswith('old-'), 1):
            updater.rollback(self.card)
        updater.rollback(self.card)
        self.assert_payload(self.original)
        updater.install(self.archive, self.card)
        def newly_installed(path):
            return path.is_relative_to(self.card) and path.relative_to(self.card).as_posix() in self.files
        with self.assertRaises(Interrupted), stop_after(newly_installed, 1, remove=True):
            updater.rollback(self.card)
        updater.install(self.archive, self.card)
        self.assert_payload(self.files)

    def test_edited_target_and_corrupt_backup_stop_before_any_replacement(self):
        updater.install(self.archive, self.card)
        target = self.card/IZ/'launcher.nro'
        target.write_bytes(b'changed elsewhere')
        with self.assertRaises(ValueError):
            updater.rollback(self.card)
        self.assertEqual(target.read_bytes(), b'changed elsewhere')
        with self.assertRaises(ValueError):
            updater.install(self.archive, self.card)
        target.write_bytes(self.files[f'{IZ}/launcher.nro'])
        base = self.card/updater.CONTROL
        txn = base/updater.current(base)['id']
        next(txn.glob('old-*')).write_bytes(b'damaged backup')
        with self.assertRaises(ValueError):
            updater.rollback(self.card)
        self.assert_payload(self.files)

    def test_other_updater_or_symlink(self):
        if updater.os.name == 'posix':
            with updater.locked(self.card), self.assertRaises(BlockingIOError):
                updater.install(self.archive, self.card)
            outside = self.root/'private'
            outside.mkdir()
            (self.card/'switch').symlink_to(outside, target_is_directory=True)
            with self.assertRaises(ValueError):
                updater.install(self.archive, self.card)
            self.assertEqual(list(outside.iterdir()), [])
            self.assert_payload(self.original)


if __name__ == '__main__':
    unittest.main()
