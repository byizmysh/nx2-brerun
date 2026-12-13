"""Exercise the actual PC updater against disposable SD trees."""
from contextlib import contextmanager
import errno
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import BadZipFile, ZipFile

from series_release_manifest import release_files, seal, IZ, KAI, package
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

    def test_pending_game_recovery_keeps_the_current_launcher_and_allows_its_repair(self):
        self.write(f'{KAI}/nx2-brerun.nro', b'previous kaiHEN')
        updater.install(self.archive, self.card)
        older = self.root/'older.zip'
        files = {name: b'older '+data if name.endswith('.nro') else data for name, data in self.files.items()}
        older.write_bytes(seal(files)[0])
        pointer = self.card/updater.CONTROL/'current.json'
        active = pointer.read_bytes()
        for name in ('switch/nx2-brerun/.layered', 'switch/nx2-brerun/.layered.previous',
                     'switch/nx2-brerun/.brerun-file-return', 'switch/nx2-brerun-test/.layered',
                     'switch/nx2-brerun-test/.layered.previous', 'switch/nx2-brerun-test/.brerun-file-return',
                     'nx2-flow/.layered', 'nx2-flow/.layered.previous', 'nx2-flow/.brerun-file-return',
                     'nx2/.layered', 'nx2-relink/.layered', 'nx2-brerun/.layered-language'):
            with self.subTest(journal=name):
                journal = self.card/name
                journal.parent.mkdir(parents=True, exist_ok=True)
                journal.write_bytes(b'pending recovery')
                with self.assertRaisesRegex(ValueError, 'finish recovery') as error:
                    updater.rollback(self.card)
                self.assertIn(name, str(error.exception))
                with self.assertRaisesRegex(ValueError, 'retry the installation') as error:
                    updater.install(older, self.card)
                self.assertIn(name, str(error.exception))
                self.assert_payload(self.files)
                self.assertEqual(pointer.read_bytes(), active)
                self.assertEqual(journal.read_bytes(), b'pending recovery')
                journal.unlink()

        journal = self.card/'nx2-flow/.layered'
        journal.write_bytes(b'save_roster\t2\n')
        (self.card/f'{IZ}/launcher.nro').unlink()
        (self.card/f'{KAI}/nx2-brerun.nro').unlink()
        self.assertIn('restored', updater.install(self.archive, self.card))
        self.assert_payload(self.files)
        self.assertEqual(pointer.read_bytes(), active)
        self.assertEqual(journal.read_bytes(), b'save_roster\t2\n')

        journal.unlink()
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_journal_appearing_during_staging_blocks_launcher_replacement(self):
        updater.install(self.archive, self.card)
        other = self.root/'other.zip'
        files = {name: b'other '+data if name.endswith('.nro') else data for name, data in self.files.items()}
        other.write_bytes(seal(files)[0])
        base = self.card/updater.CONTROL
        pointer = (base/'current.json').read_bytes()
        transactions = set(base.glob('txn-*'))
        journal = self.card/'nx2-flow/.layered'
        journal.parent.mkdir()
        stage = updater.stage

        def finish_with_pending_recovery(*args):
            record = stage(*args)
            journal.write_bytes(b'pending recovery')
            return record

        with patch.object(updater, 'stage', finish_with_pending_recovery):
            with self.assertRaisesRegex(ValueError, 'retry the installation'):
                updater.install(other, self.card)
        self.assert_payload(self.files)
        self.assertEqual((base/'current.json').read_bytes(), pointer)
        self.assertEqual(set(base.glob('txn-*')), transactions)
        self.assertEqual(journal.read_bytes(), b'pending recovery')
        journal.unlink()
        updater.install(other, self.card)
        self.assert_payload(files)

    def test_repair_from_original_zip_after_manual_install_with_pending_recovery(self):
        for letter, name in (('iz', f'{IZ}/launcher.nro'), ('kai', f'{KAI}/nx2-brerun.nro')):
            with self.subTest(layout=letter):
                card = self.root/letter
                launcher = card/name
                launcher.parent.mkdir(parents=True)
                launcher.write_bytes(self.files[name])
                journal = card/'nx2-flow/.layered.previous'
                journal.parent.mkdir()
                journal.write_bytes(b'pending recovery')
                companion = launcher.with_name('standin.nso')
                companion.write_bytes(b'different module')
                with self.assertRaisesRegex(ValueError, 'retry the installation'):
                    updater.install(self.archive, card)
                self.assertEqual(companion.read_bytes(), b'different module')
                companion.unlink()
                updater.install(self.archive, card)
                self.assertEqual(journal.read_bytes(), b'pending recovery')
                for path, data in self.files.items():
                    self.assertEqual((card/path).read_bytes(), data, path)

    def test_update_and_rollback_preserve_the_old_license_layout(self):
        old = self.root/'old.zip'
        earlier = release_files(schema=package.LEGACY_SCHEMA)
        old.write_bytes(seal(earlier, package.LEGACY_SCHEMA)[0])
        updater.install(old, self.card)
        self.assert_payload(earlier)
        updater.install(self.archive, self.card)
        self.assert_payload(self.files)
        updater.rollback(self.card)
        self.assert_payload(earlier)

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
        with self.assertRaises(Interrupted), stop_after(lambda src, dst: Path(src).name.startswith('restore-'), 1):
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

    def test_repair_missing_installed_files_retains_the_original_rollback(self):
        names = [f'{IZ}/launcher.nro', f'{KAI}/nx2-brerun.nro']
        self.write(names[1], b'previous kaiHEN')
        updater.install(self.archive, self.card)
        base = self.card/updater.CONTROL
        pointer = updater.current(base)
        txn = base / pointer['id']
        backups = {p.name: updater.digest(p) for p in txn.glob('old-*')}
        for name in names:
            (self.card/name).unlink()
        def partial(stream, path):
            path.write_bytes(b'partial')
            raise OSError(errno.ENOSPC, 'full')
        with patch.object(updater, 'transfer', partial), self.assertRaises(OSError):
            updater.install(self.archive, self.card)
        self.assertTrue(all(not (self.card/n).exists() for n in names))
        # Interrupt between the two promotions, then replay from the same package.
        with self.assertRaises(Interrupted), stop_after(lambda src, dst: Path(src).name.startswith('new-'), 1):
            updater.install(self.archive, self.card)
        self.assertIn('restored', updater.install(self.archive, self.card))
        self.assertIn('already installed', updater.install(self.archive, self.card))
        self.assert_payload(self.files)
        self.assertEqual(updater.current(base), pointer)
        self.assertEqual({p.name: updater.digest(p) for p in txn.glob('old-*')}, backups)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_rollback_restores_missing_file_on_restart(self):
        name = f'{KAI}/nx2-brerun.nro'
        self.write(name, b'previous kaiHEN')
        updater.install(self.archive, self.card)
        with self.assertRaises(Interrupted), stop_after(lambda src, dst: Path(src).name.startswith('restore-'), 1):
            updater.rollback(self.card)
        self.assertEqual((self.card/name).read_bytes(), self.files[name])
        (self.card/name).unlink()
        updater.rollback(self.card)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_rollback_retries_if_new_directory_entry_is_lost(self):
        name = f'{IZ}/launcher.nro'
        other = f'{KAI}/nx2-brerun.nro'
        self.write(other, b'previous kaiHEN')
        updater.install(self.archive, self.card)
        base = self.card / updater.CONTROL
        txn = base / updater.current(base)['id']
        backups = {p.name: updater.digest(p) for p in txn.glob('old-*')}
        live = self.card / name
        sync = updater.sync_dir

        def lose_target_before_sync(path):
            if path == live.parent and live.read_bytes() == self.original[name]:
                # Model a lost destination after the replacement consumed
                # the temporary name.
                live.unlink()
                raise Interrupted()
            return sync(path)

        with patch.object(updater, 'sync_dir', lose_target_before_sync), self.assertRaises(Interrupted):
            updater.rollback(self.card)
        self.assertFalse(live.exists())
        self.assertEqual(updater.current(base)['phase'], 'rolling-back')
        self.assertEqual({p.name: updater.digest(p) for p in txn.glob('old-*')}, backups)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_rollback_keeps_backups_until_restore_receipt_and_resyncs_on_retry(self):
        self.write(f'{KAI}/nx2-brerun.nro', b'previous kaiHEN')
        updater.install(self.archive, self.card)
        base = self.card / updater.CONTROL
        txn = base / updater.current(base)['id']
        backups = {p.name: updater.digest(p) for p in txn.glob('old-*')}
        publish = updater.publish
        sync = updater.sync_dir
        synced = set()

        def record_sync(path):
            sync(path)
            synced.add(path)

        def publish_restored(base, txn, phase):
            if phase == 'restored':
                self.assert_payload(self.original)
                self.assertEqual({p.name: updater.digest(p) for p in txn.glob('old-*')}, backups)
                self.assertTrue({(self.card/name).parent for name in self.original} <= synced)
                raise Interrupted()
            return publish(base, txn, phase)

        with patch.object(updater, 'sync_dir', record_sync), patch.object(updater, 'publish', publish_restored):
            for attempt in range(2):
                with self.subTest(attempt=attempt), self.assertRaises(Interrupted):
                    synced.clear()
                    updater.rollback(self.card)
                self.assertEqual(updater.current(base)['phase'], 'rolling-back')
        updater.rollback(self.card)
        self.assertEqual(updater.current(base)['phase'], 'restored')
        self.assertEqual(list(txn.glob('old-*')), [])
        self.assert_payload(self.original)

    def test_full_card_during_rollback_copy_can_be_retried(self):
        name = f'{IZ}/launcher.nro'
        updater.install(self.archive, self.card)
        base = self.card / updater.CONTROL
        txn = base / updater.current(base)['id']
        backups = {p.name: updater.digest(p) for p in txn.glob('old-*')}

        def partial_copy(stream, path):
            path.write_bytes(stream.read(4))
            raise OSError(errno.ENOSPC, 'full')

        with patch.object(updater, 'transfer', partial_copy), self.assertRaises(OSError) as error:
            updater.rollback(self.card)
        self.assertEqual(error.exception.errno, errno.ENOSPC)
        self.assertIn(name, str(error.exception))
        self.assertEqual((self.card/name).read_bytes(), self.files[name])
        self.assertEqual(updater.current(base)['phase'], 'rolling-back')
        self.assertEqual({p.name: updater.digest(p) for p in txn.glob('old-*')}, backups)
        updater.rollback(self.card)
        self.assertFalse(list(txn.glob('restore-*')))
        self.assert_payload(self.original)

    def test_resume_legacy_rollback_after_a_backup_was_moved(self):
        name = f'{IZ}/launcher.nro'
        self.write(f'{KAI}/nx2-brerun.nro', b'previous kaiHEN')
        updater.install(self.archive, self.card)
        base = self.card / updater.CONTROL
        txn = base / updater.current(base)['id']
        backup = txn / f'old-{sorted(self.files).index(name)}'
        updater.publish(base, txn, 'rolling-back')
        backup.replace(self.card/name)
        self.assertFalse(backup.exists())

        updater.rollback(self.card)
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_partial_repair_releases_space_for_rollback(self):
        name = f'{IZ}/launcher.nro'
        updater.install(self.archive, self.card)
        (self.card/name).unlink()
        def partial(stream, path):
            path.write_bytes(stream.read(4))
            raise OSError(errno.ENOSPC, 'full')
        with patch.object(updater, 'transfer', partial), self.assertRaises(OSError):
            updater.install(self.archive, self.card)
        base = self.card/updater.CONTROL
        txn = base/updater.current(base)['id']
        staged = txn/f'new-{sorted(self.files).index(name)}'
        self.assertEqual(staged.stat().st_size, 4)
        write = updater.atomic_bytes
        def write_on_full_card(path, data):
            if staged.exists() and path.name == 'current.json':
                raise OSError(errno.ENOSPC, 'full')
            write(path, data)
        with patch.object(updater, 'atomic_bytes', write_on_full_card):
            updater.rollback(self.card)
        self.assert_payload(self.original)
        self.assertFalse(staged.exists())

    def test_missing_live_file_with_unusable_backup_stops_before_writing(self):
        first, second = f'{IZ}/launcher.nro', f'{KAI}/nx2-brerun.nro'
        self.write(second, b'previous kaiHEN')
        updater.install(self.archive, self.card)
        base = self.card/updater.CONTROL
        txn = base/updater.current(base)['id']
        backup = txn/f'old-{sorted(self.files).index(second)}'
        (self.card/first).unlink()
        (self.card/second).unlink()
        backup.unlink()
        for contents in (None, b'damaged backup', self.original[second]):
            if contents is not None:
                backup.write_bytes(contents)
            if contents == self.original[second]:
                updater.rollback(self.card)
                self.assert_payload(self.original)
            else:
                with self.assertRaises(ValueError) as error:
                    updater.rollback(self.card)
                self.assertIn(second, str(error.exception))
                self.assertFalse((self.card/first).exists())
                self.assertEqual(updater.current(base)['phase'], 'installed')

    def test_verified_rollback_rechecks_restored_files_on_each_request(self):
        name = f'{IZ}/launcher.nro'
        updater.install(self.archive, self.card)
        updater.rollback(self.card)
        (self.card/name).unlink()
        with self.assertRaises(ValueError) as error:
            updater.rollback(self.card)
        self.assertIn(name, str(error.exception))
        # Even exact new package bytes are outside a completed rollback.
        (self.card/name).write_bytes(self.files[name])
        with self.assertRaises(ValueError):
            updater.rollback(self.card)
        self.assertEqual((self.card/name).read_bytes(), self.files[name])
        (self.card/name).write_bytes(self.original[name])
        updater.rollback(self.card)
        self.assert_payload(self.original)

    def test_manual_edit_blocks_repair_of_other_missing_file(self):
        missing, edited = f'{IZ}/launcher.nro', f'{KAI}/nx2-brerun.nro'
        updater.install(self.archive, self.card)
        (self.card/missing).unlink()
        (self.card/edited).write_bytes(b'manually installed build')
        for action in (lambda: updater.install(self.archive, self.card), lambda: updater.rollback(self.card)):
            with self.assertRaises(ValueError) as error:
                action()
            self.assertIn(edited, str(error.exception))
            self.assertFalse((self.card/missing).exists())
            self.assertEqual((self.card/edited).read_bytes(), b'manually installed build')
            self.assertEqual(self.save.read_bytes(), b'current progress')

    def test_cli_script_and_zipapp_report_verified_results(self):
        source = Path(updater.__file__).resolve()
        pyz = self.root/'updater.pyz'
        with ZipFile(pyz, 'w') as archive:
            for path in (source, source.with_name('release_manifest.py')):
                archive.write(path, path.name)
            archive.writestr('__main__.py', 'from sd_update import main\nmain()\n')
        def cli(tool, *args, status=0):
            run = subprocess.run([sys.executable, '-B', tool, *args, self.card],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, status, run.stdout + run.stderr)
            return run.stdout + run.stderr

        iz, kai = f'{IZ}/launcher.nro', f'{KAI}/nx2-brerun.nro'
        self.write(kai, b'previous kaiHEN')
        cli(source, 'install', self.archive)
        for name in (iz, kai):
            (self.card/name).unlink()
        self.assertIn('restored', cli(pyz, 'install', self.archive))
        self.assert_payload(self.files)
        cli(source, 'install', self.archive)
        (self.card/iz).unlink()
        (self.card/kai).write_bytes(b'manual')
        self.assertIn(kai, cli(pyz, 'rollback', status=1))
        self.assertEqual((self.card/kai).read_bytes(), b'manual')
        self.assertFalse((self.card/iz).exists())
        (self.card/kai).unlink()
        cli(pyz, 'rollback')
        self.assert_payload(self.original)
        cli(source, 'rollback')
        (self.card/kai).unlink()
        self.assertIn(kai, cli(pyz, 'rollback', status=1))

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
