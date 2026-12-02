"""Install or roll back a verified BreRun package on a locally mounted microSD."""
import argparse
from contextlib import contextmanager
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


def apply(root, base, txn, record, restore):
    entries = record['manifest']['files']
    desired = {}
    for i, name in enumerate(sorted(entries)):
        new, old = entries[name]['sha256'], record['before'][name]
        expect = old if restore else new
        src = txn / (('old-' if restore else 'new-') + str(i))
        actual = digest(card_path(root, name))
        if actual not in (new, old):
            raise ValueError(f'File changed outside this update: {name}')
        # A previous invocation may already have renamed this exact file.
        if actual != expect and expect is not None and (not checked(src) or digest(src) != expect):
            raise ValueError(f'Damaged staged copy: {name}')
        desired[name] = src, expect, old if not restore else new
    publish(base, txn, 'rolling-back' if restore else 'installing')
    for name, (src, expect, alternate) in desired.items():
        dst = card_path(root, name, create=expect is not None)
        actual = digest(dst)
        if actual == expect:
            continue
        if actual != alternate:
            raise ValueError(f'File changed during update: {name}')
        if expect is None:
            dst.unlink()
        else:
            # Both paths are on this card. Promotion needs no second copy or free space.
            os.replace(src, dst)
            sync_dir(txn)
        sync_dir(dst.parent)
    for name, (_, expect, _) in desired.items():
        if digest(card_path(root, name)) != expect:
            raise ValueError(f'Final verification failed: {name}')
    publish(base, txn, 'restored' if restore else 'installed')


def discard_staged(txn, restored=False):
    for path in txn.iterdir():
        if re.fullmatch(r'new-[0-9]+', path.name) or (restored and re.fullmatch(r'old-[0-9]+', path.name)):
            if checked(path):
                path.unlink()
    sync_dir(txn)


def collect(base, keep):
    # Only transaction directories created in our marked, locked control directory.
    for p in base.iterdir():
        if p.name != keep and re.fullmatch(r'txn-[a-f0-9]{32}', p.name):
            if checked(p, directory=True):
                files = list(p.iterdir())
                if all(re.fullmatch(r'(?:new|old)-[0-9]+|record\.json|write-[a-zA-Z0-9_-]+', f.name)
                       and checked(f) for f in files):
                    for f in files:
                        f.unlink()
                    p.rmdir()
    sync_dir(base)


def rollback(root):
    with locked(root) as (root, base):
        state = current(base)
        if not state:
            return 'No recorded update.'
        txn = base / state['id']
        record = read_record(txn)
        if state['phase'] != 'restored':
            apply(root, base, txn, record, True)
        discard_staged(txn, restored=True)
        collect(base, txn.name)
        return 'Previous installation restored.'


def install(archive, root):
    with zipfile.ZipFile(archive) as bundle:
        manifest = read_manifest(bundle)
        verify_payload(bundle, manifest)
        with locked(root) as (root, base):
            state = current(base)
            if state:
                previous = base/state['id']
                record = read_record(previous)
                if state['phase'] in ('installing', 'rolling-back'):
                    apply(root, base, previous, record, True)
                elif state['phase'] == 'installed' and record['manifest'] == manifest:
                    if all(digest(card_path(root, n)) == e['sha256']
                           for n, e in manifest['files'].items()):
                        discard_staged(previous)
                        collect(base, previous.name)
                        return 'This release is already installed and verified.'
                    raise ValueError('Installed files have changed since this update. The rollback copy was retained.')
            collect(base, state['id'] if state else None)
            txn = base / ('txn-' + uuid.uuid4().hex)
            txn.mkdir()
            sync_dir(base)
            try:
                record = stage(root, txn, bundle, manifest)
                apply(root, base, txn, record, False)
            finally:
                active = current(base)
                if not active or active['id'] != txn.name:
                    shutil.rmtree(txn)
            discard_staged(txn)
            collect(base, txn.name)
            return f"Installed and verified {manifest['version']} for IZ2S and kaiHEN."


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
    args = parser.parse_args()
    try:
        if args.command == 'install':
            print(install(args.archive, args.card))
        elif args.command == 'rollback':
            print(rollback(args.card))
        else:
            with zipfile.ZipFile(args.archive) as z:
                doc = read_manifest(z)
                verify_payload(z, doc)
            print(f"Verified package {doc['version']} for IZ2S and kaiHEN.")
    except (OSError, ValueError, KeyError, TypeError, zipfile.BadZipFile) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
