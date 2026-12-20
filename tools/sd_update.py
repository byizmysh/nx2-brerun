"""Install or roll back a verified BreRun package on a locally mounted microSD."""
import argparse
from contextlib import contextmanager
import errno
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import tempfile
import uuid
import zipfile

from release_manifest import read_manifest, validate_manifest, verify_payload


CONTROL = '.nx2-brerun-update'
OWNER = b'NX2 BreRun offline updater v1\n'
BUFFER = 1024 * 1024
# This updater is also distributed as a standalone zipapp without the FTP tools.
EXTERNAL_OWNER = 'nx2-flow'
GAME_RECOVERY_JOURNALS = (
    f'{EXTERNAL_OWNER}/.layered',
    *(f'switch/{folder}/{file}' for folder in ('nx2-brerun', 'nx2-brerun-test')
      for file in ('.layered', '.layered.previous', '.brerun-file-return', '.layered-language', '.brerun-romfs-parts')),
    'nx2-brerun-test/.layered-language',
    'nx2/.layered', 'nx2-relink/.layered', 'nx2-brerun/.layered-language',
)


def digest(path):
    try:
        stream = path.open('rb')
    except FileNotFoundError:
        return None
    h = hashlib.sha256()
    with stream:
        for chunk in iter(lambda: stream.read(BUFFER), b''):
            h.update(chunk)
    return h.hexdigest()


def sync_dir(path):
    # Windows provides no portable directory fsync. Files are flushed on both platforms.
    if os.name == 'posix':
        fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)


def atomic_bytes(dst, data):
    with tempfile.NamedTemporaryFile(dir=dst.parent, delete=False, prefix='write-') as f:
        tmp = Path(f.name)
        try:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        except BaseException:
            tmp.unlink(missing_ok=True)
            raise
    try:
        os.replace(tmp, dst)
        sync_dir(dst.parent)
    finally:
        tmp.unlink(missing_ok=True)


def checked(path, directory=False):
    """Reject links, Windows junctions and the wrong kind of existing entry."""
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    is_kind = stat.S_ISDIR if directory else stat.S_ISREG
    if not is_kind(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
        raise ValueError(f'Unexpected file type: {path}')
    return True


def card_path(root, name, create=False):
    parts = name.split('/')
    path = root
    for part in parts[:-1]:
        path = path / part
        if not checked(path, directory=True) and create:
            path.mkdir()
            sync_dir(path.parent)
    target = path / parts[-1]
    checked(target)
    return target


@contextmanager
def locked(root):
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise ValueError('Select the root directory of the mounted card.')
    base = root / CONTROL
    if not checked(base, directory=True):
        # Publish a marked directory in one rename. A crash cannot claim a foreign directory.
        seed = Path(tempfile.mkdtemp(prefix=CONTROL + '-init-', dir=root))
        try:
            atomic_bytes(seed/'owner', OWNER)
            try:
                seed.rename(base)
            except OSError:
                if not checked(base, directory=True):
                    raise
            sync_dir(root)
        finally:
            if seed.exists():
                (seed/'owner').unlink(missing_ok=True)
                seed.rmdir()
    if not checked(base/'owner') or (base/'owner').read_bytes() != OWNER:
        raise ValueError(f'Unrecognised update directory: {base}')
    lock = base / 'lock'
    checked(lock)
    with lock.open('a+b') as handle:
        if os.name == 'nt':
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield root, base


def read_json(path):
    if not checked(path) or path.stat().st_size > 512 * 1024:
        raise ValueError(f'Invalid update record: {path}')
    return json.loads(path.read_text(encoding='utf-8'))


def current(base):
    path = base / 'current.json'
    if not checked(path):
        return None
    p = read_json(path)
    if not isinstance(p, dict) or set(p) != {'id', 'phase'} or not isinstance(p['id'], str):
        raise ValueError('Invalid update pointer')
    if not re.fullmatch(r'txn-[a-f0-9]{32}', p['id']) or p['phase'] not in (
            'installing', 'installed', 'rolling-back', 'restored'):
        raise ValueError('Unknown update state')
    return p


def publish(base, txn, phase):
    atomic_bytes(base/'current.json', json.dumps({'id': txn.name, 'phase': phase}).encode())


def read_record(txn):
    checked(txn, directory=True)
    record = read_json(txn/'record.json')
    validate_manifest(record['manifest'])
    entries = record['manifest']['files']
    old = record['before']
    if not isinstance(old, dict) or set(entries) != set(old) or any(
            x is not None and (not isinstance(x, str) or not re.fullmatch('[0-9a-f]{64}', x))
            for x in old.values()):
        raise ValueError('Invalid backup inventory')
    return record


def transfer(src, dest):
    with dest.open('xb') as f:
        shutil.copyfileobj(src, f, BUFFER)
        f.flush()
        os.fsync(f.fileno())


def stage(root, txn, bundle, manifest):
    before = {}
    for i, name in enumerate(sorted(manifest['files'])):
        dst = card_path(root, name)
        new_file = txn/f'new-{i}'
        with bundle.open(name) as stream:
            transfer(stream, new_file)
        if digest(new_file) != manifest['files'][name]['sha256']:
            raise ValueError(f'Package verification failed: {name}')
        before[name] = digest(dst)
        if before[name] is not None:
            with dst.open('rb') as stream:
                transfer(stream, txn/f'old-{i}')
            if digest(txn/f'old-{i}') != before[name]:
                raise ValueError(f'Failed to back up: {name}')
    record = {'manifest': manifest, 'before': before}
    atomic_bytes(txn/'record.json', json.dumps(record, sort_keys=True).encode())
    return record


def sync_restored_directories(root, names):
    # A previous attempt can leave the right bytes visible before its directory
    # updates are durable. Flush those paths too before discarding the backups.
    directories = set()
    for name in names:
        path = card_path(root, name).parent
        while path not in directories:
            if checked(path, directory=True):
                directories.add(path)
            if path == root:
                break
            path = path.parent
    for path in sorted(directories, key=lambda directory: len(directory.parts), reverse=True):
        sync_dir(path)


def matches_installed_launcher(root, files):
    # A card installed by unzipping can still be repaired from the same ZIP.
    matched_nro = False
    for name, metadata in files.items():
        if not name.endswith(('.nro', '.nso')):
            continue
        installed = digest(card_path(root, name))
        if installed is None:
            continue
        if installed != metadata['sha256']:
            return False
        if name.endswith('.nro'):
            matched_nro = True
    return matched_nro


def require_game_recovery_clear(root, operation, repair_files=None):
    for name in GAME_RECOVERY_JOURNALS:
        try:
            (root/name).lstat()
        except FileNotFoundError:
            continue
        if name == f'{EXTERNAL_OWNER}/.layered':
            raise ValueError(f'Game recovery is pending ({name}). Reopen {EXTERNAL_OWNER} to finish recovery '
                             f'and then retry the {operation}.')
        if repair_files is not None and matches_installed_launcher(root, repair_files):
            return
        raise ValueError(f'Game recovery is pending ({name}). Reopen the current BreRun on the console, '
                         f'finish recovery and then retry the {operation}.')


def apply(root, base, txn, record, restore, *, finalized=False):
    """Apply a transaction, or verify and fill missing files for a completed one."""
    entries = record['manifest']['files']
    desired = {}
    changed = False
    for i, name in enumerate(sorted(entries)):
        new, old = entries[name]['sha256'], record['before'][name]
        expect, alternate = (old, new) if restore else (new, old)
        src = txn / (('old-' if restore else 'new-') + str(i))
        actual = digest(card_path(root, name))
        # A finished transaction can fill holes, but no longer owns any other
        # bytes found on the card. Rollback may also encounter a missing live
        # directory entry while applying an unfinished transaction.
        allowed = {expect}
        if not finalized:
            allowed.add(alternate)
        if finalized or restore:
            allowed.add(None)
        if actual not in allowed:
            raise ValueError(f'File changed outside this update: {name}')
        needs_source = actual != expect and expect is not None
        if needs_source and (not checked(src) or digest(src) != expect):
            if restore:
                raise ValueError(f'Previous file is missing or damaged in the backup: {name}')
            raise ValueError(f'Damaged staged copy: {name}')
        if actual != expect:
            changed = True
        desired[name] = src, expect, allowed, needs_source
    if finalized and not changed and not restore:
        return
    if changed and not finalized:
        require_game_recovery_clear(root, 'rollback' if restore else 'installation',
                                    None if restore else entries)
    if restore:
        # A previous update or repair can still occupy space with staged files.
        discard_staged(txn)
    if not finalized:
        publish(base, txn, 'rolling-back' if restore else 'installing')
    for name, (src, expect, allowed, verified_source) in desired.items():
        dst = card_path(root, name, create=expect is not None)
        actual = digest(dst)
        if actual == expect:
            continue
        if actual not in allowed:
            raise ValueError(f'File changed during update: {name}')
        if expect is None:
            dst.unlink()
        else:
            if not verified_source and (not checked(src) or digest(src) != expect):
                raise ValueError(f'File changed during update and its verified copy is unavailable: {name}')
            replacement = src
            if restore:
                # Keep the verified backup until the complete rollback is
                # durable. A FAT rename can lose either directory entry.
                replacement = src.with_name('restore-' + src.name.removeprefix('old-'))
                try:
                    with src.open('rb') as stream:
                        transfer(stream, replacement)
                except OSError as error:
                    if error.errno == errno.ENOSPC:
                        raise OSError(errno.ENOSPC,
                                      f'Free space on the card to restore {name}. The backup was kept.') from error
                    raise
                if digest(replacement) != expect:
                    raise ValueError(f'Rollback copy verification failed: {name}')
                if digest(card_path(root, name)) != actual:
                    raise ValueError(f'File changed during update: {name}')
            os.replace(replacement, dst)
            if not restore:
                sync_dir(txn)
        if not restore:
            sync_dir(dst.parent)
    if restore:
        sync_restored_directories(root, desired)
    for name, (_, expect, _, _) in desired.items():
        if digest(card_path(root, name)) != expect:
            raise ValueError(f'Final verification failed: {name}')
    if not finalized:
        publish(base, txn, 'restored' if restore else 'installed')
    elif restore:
        # A failed receipt flush can leave the completed state visible.
        sync_dir(base)
    if restore:
        discard_staged(txn, restored=True)


def repair_installed(root, base, txn, record, bundle):
    entries = record['manifest']['files']
    missing = []
    for i, name in enumerate(sorted(entries)):
        expected = entries[name]['sha256']
        actual = digest(card_path(root, name))
        if actual == expected:
            continue
        if actual is not None:
            raise ValueError(f'Installed file changed outside this update: {name}. The rollback copy was retained.')
        missing.append((name, txn/f'new-{i}', expected))
    if not missing:
        return False

    # Reuse the installed transaction so a repair does not replace its rollback
    # point. Only new-* files are disposable. A partial write can be retried.
    for name, staged, expected in missing:
        if checked(staged):
            if digest(staged) == expected:
                continue
            staged.unlink()
        with bundle.open(name) as stream:
            transfer(stream, staged)
    apply(root, base, txn, record, False, finalized=True)
    return True


def discard_staged(txn, restored=False):
    for path in txn.iterdir():
        if re.fullmatch(r'(?:new|restore)-[0-9]+', path.name) or (restored and re.fullmatch(r'old-[0-9]+', path.name)):
            if checked(path):
                path.unlink()
    sync_dir(txn)


def collect(base, keep):
    # Only transaction directories created in our marked, locked control directory.
    for p in base.iterdir():
        if p.name != keep and re.fullmatch(r'txn-[a-f0-9]{32}', p.name):
            if checked(p, directory=True):
                files = list(p.iterdir())
                if all(re.fullmatch(r'(?:new|old|restore)-[0-9]+|record\.json|write-[a-zA-Z0-9_-]+', f.name)
                       and checked(f) for f in files):
                    for f in files:
                        f.unlink()
                    p.rmdir()
    sync_dir(base)


def legacy_preparation(root, base, active):
    # Older updaters created the directory before recording its transaction ID.
    for txn in base.iterdir():
        if not re.fullmatch(r'txn-[a-f0-9]{32}', txn.name) or txn.name == active:
            continue
        checked(txn, directory=True)
        if not checked(txn/'new-0') and any(txn.iterdir()):
            continue
        if checked(txn/'record.json'):
            before = read_record(txn)['before']
            if not all(checked(txn/f'new-{i}') for i in range(len(before))):
                continue
            if not all(digest(card_path(root, name)) == old for name, old in before.items()):
                continue
        return txn.name
    return None


def recover_staging(root, base, state, rollback_requested):
    """Keep the live release when a process stopped before its first promotion."""
    pointer = base/'preparing.json'
    active = state['id'] if state else None
    changing_files = state and state['phase'] in ('installing', 'rolling-back')
    if checked(pointer):
        record = read_json(pointer)
        if not isinstance(record, dict) or set(record) != {'id', 'before'}:
            raise ValueError('Invalid staging pointer')
        preparing, before = record['id'], record['before']
        if not isinstance(preparing, str) or not re.fullmatch(r'txn-[a-f0-9]{32}', preparing):
            raise ValueError('Invalid staging transaction')
        if before is not None and (not isinstance(before, str) or not re.fullmatch(r'txn-[a-f0-9]{32}', before)):
            raise ValueError('Invalid preceding transaction')
    else:
        if changing_files:
            return False
        preparing = legacy_preparation(root, base, active)
        if preparing is None:
            return False
        before = active
        receipt = json.dumps({'id': preparing, 'before': before}).encode()
        try:
            atomic_bytes(pointer, receipt)
        except OSError as exc:
            if exc.errno != errno.ENOSPC:
                raise
            # Keep the stage names identifiable across another power cut. Only
            # the unpublished copies are expendable, even on a full volume.
            for entry in (base/preparing).iterdir():
                if re.fullmatch(r'(?:new|old)-[0-9]+', entry.name) and checked(entry):
                    with entry.open('r+b') as staged:
                        staged.truncate(0)
            atomic_bytes(pointer, receipt)
    if active == before and not changing_files:
        collect(base, active)
        if (base/preparing).exists():
            raise ValueError('Unexpected files in the unfinished staging directory.')
        if rollback_requested:
            # Keep the receipt until the next install so that a second rollback is harmless.
            return True
    pointer.unlink()
    sync_dir(base)
    return False


def rollback(root):
    with locked(root) as (root, base):
        state = current(base)
        if recover_staging(root, base, state, rollback_requested=True):
            return 'Unfinished update discarded. Previous installation retained.'
        if not state:
            return 'No recorded update.'
        txn = base / state['id']
        record = read_record(txn)
        apply(root, base, txn, record, True, finalized=state['phase'] == 'restored')
        collect(base, txn.name)
        return 'Previous installation restored.'


def install(archive, root):
    with zipfile.ZipFile(archive) as bundle:
        manifest = read_manifest(bundle)
        verify_payload(bundle, manifest)
        with locked(root) as (root, base):
            state = current(base)
            recover_staging(root, base, state, rollback_requested=False)
            if state:
                previous = base/state['id']
                record = read_record(previous)
                if state['phase'] in ('installing', 'rolling-back'):
                    apply(root, base, previous, record, True)
                elif state['phase'] == 'installed' and record['manifest'] == manifest:
                    repaired = repair_installed(root, base, previous, record, bundle)
                    discard_staged(previous)
                    collect(base, previous.name)
                    return ('Missing package files restored. Installation verified.' if repaired else
                            'This release is already installed and verified.')
            require_game_recovery_clear(root, 'installation', manifest['files'])
            collect(base, state['id'] if state else None)
            txn = base / ('txn-' + uuid.uuid4().hex)
            pointer = base/'preparing.json'
            txn.mkdir()
            sync_dir(base)
            try:
                atomic_bytes(pointer, json.dumps({'id': txn.name, 'before': state['id'] if state else None}).encode())
                record = stage(root, txn, bundle, manifest)
                apply(root, base, txn, record, False)
            finally:
                active = current(base)
                if not active or active['id'] != txn.name:
                    shutil.rmtree(txn)
                pointer.unlink(missing_ok=True)
                sync_dir(base)
            discard_staged(txn)
            collect(base, txn.name)
            return f"Installed and verified {manifest['version']} for IZ2S and kaiHEN."


def verify_system(root):
    root = root.resolve(strict=True)
    manifest = card_path(root, 'kaihen/system.json')
    with manifest.open('rb') as stream:
        raw = stream.read(512 * 1024 + 1)
    if len(raw) > 512 * 1024:
        raise ValueError('kaihen/system.json exceeds 512 KiB.')
    doc = json.loads(raw)
    def label(value):
        if not isinstance(value, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._+-]{0,126}', value):
            raise ValueError('Invalid component name or version in kaihen/system.json.')
        return value

    if not isinstance(doc, dict):
        raise ValueError('Invalid kaiHEN system manifest.')
    version = label(doc.get('version'))
    components = doc.get('components')
    if not isinstance(components, list) or not components:
        raise ValueError('No component list in kaihen/system.json.')
    lines = [f'kaiHEN libraries on this card, manifest {version}']
    problems = []
    seen = set()
    component_names = set()
    for component in components:
        if not isinstance(component, dict) or not isinstance(component.get('files'), list) or not component['files']:
            raise ValueError('Missing component file list in kaihen/system.json.')
        name = label(component.get('name'))
        if name.lower() in component_names:
            raise ValueError(f'Duplicate component in kaihen/system.json: {name}')
        component_names.add(name.lower())
        component_name = name + ' ' + label(component.get('version'))
        for item in component['files']:
            if not isinstance(item, dict):
                raise ValueError('Invalid library entry in kaihen/system.json.')
            name, size, expected = (item.get(key) for key in ('path','size','sha256'))
            if (not isinstance(name, str) or not re.fullmatch(r'kaihen/lib/[A-Za-z0-9][A-Za-z0-9._+-]{0,254}',name)
                    or name.lower() in seen or name.endswith('.') or type(size) is not int or size < 0
                    or not isinstance(expected, str) or not re.fullmatch('[a-fA-F0-9]{64}',expected)):
                raise ValueError('Invalid or duplicate library entry in kaihen/system.json.')
            seen.add(name.lower())
            try:
                path = card_path(root,name)
                if path.stat().st_size != size:
                    issue = 'size mismatch'
                elif digest(path) != expected.lower():
                    issue = 'SHA-256 mismatch'
                else:
                    continue
            except FileNotFoundError:
                issue = 'missing'
            except (OSError,ValueError) as error:
                issue = str(error)
            problems.append(f'{component_name}, {name}: {issue}')
        lines.append(f'{component_name}: {len(component["files"])} listed')
    if problems:
        raise ValueError('\n'.join(lines + problems))
    lines.append(f'Shared libraries verified against system.json: {len(seen)}.')
    return '\n'.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest='command', required=True)
    get = subs.add_parser('install', help='install both layouts and retain the prior files')
    get.add_argument('archive', type=Path)
    get.add_argument('card', type=Path, help='mount point or drive letter of the microSD')
    undo = subs.add_parser('rollback', help='restore the installation from before the last update')
    undo.add_argument('card', type=Path)
    verify = subs.add_parser('verify', help='verify the package without a microSD')
    verify.add_argument('archive', type=Path)
    system = subs.add_parser('verify-system', help='check the installed shared libraries against kaihen/system.json')
    system.add_argument('card',type=Path)
    args = parser.parse_args()
    try:
        if args.command == 'install':
            print(install(args.archive, args.card))
        elif args.command == 'rollback':
            print(rollback(args.card))
        elif args.command == 'verify-system':
            print(verify_system(args.card))
        else:
            with zipfile.ZipFile(args.archive) as z:
                doc = read_manifest(z)
                verify_payload(z, doc)
            print(f"Verified package {doc['version']} for IZ2S and kaiHEN.")
    except (OSError, ValueError, KeyError, TypeError, zipfile.BadZipFile) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
