"""Verify every profile and byte through the real History menu in both layouts."""
from pathlib import Path
import hashlib
import selectors
import shutil
import subprocess
import sys
import tempfile

exe=Path(sys.argv[1]).resolve()
a='0123456789abcdef0123456789abcdef'
b='fedcba9876543210fedcba9876543210'
files={f'{a}/.hidden':bytes(range(256))*513, f'{a}/глава/進行 100%.bin':b'\x00\xff',
       f'{b}/пустой файл.bin':b'', f'{b}/chapter/save.bin':b'player two\x00'}
empty=f'{b}/пустая папка'

def inventory(root):
    return {f.relative_to(root).as_posix(): hashlib.sha256(f.read_bytes()).digest() if f.is_file() else None
            for f in root.rglob('*')}

def populate(root, value):
    for rel,data in files.items():
        name=root/rel
        name.parent.mkdir(parents=True,exist_ok=True)
        name.write_bytes(data+value if data else b'')
    (root/empty).mkdir(parents=True)

def restore_command(card, app, selected, target, fault):
    return [exe, app, str(selected.relative_to(card)), str(target), fault]

def action(card, app, selected, target=0, fault=''):
    return subprocess.check_output(restore_command(card, app, selected, target, fault),
                                   cwd=card, timeout=5, text=True).strip()

def interrupted_restores(card, app, root, snapshot, another_snapshot):
    target = root/'save-lfs-5'
    legacy = root/'.pending-save-lfs-5'
    populate(legacy, b'legacy partial')
    ambiguous = root/'.restore-u9K4rB'
    ambiguous.mkdir()
    (ambiguous/'unrelated.txt').write_text('keep this directory')
    source_files, legacy_files, unrelated = map(inventory, (snapshot, legacy, ambiguous))

    owned = set()
    for mode in ('cut-claim', 'cut-copy', 'cut-copy'):
        stopped = subprocess.run(restore_command(card, app, snapshot, 5, mode),
                                 cwd=card, timeout=5)
        assert stopped.returncode == 86 and not target.exists()
        candidates = set(root.glob('.restore-*')) - {ambiguous} - owned
        assert len(candidates) == 1
        stage = candidates.pop()
        assert (stage/'BreRun-restore.txt').read_text() == 'BreRun save restore staging v2\nTarget: save-lfs-5\n'
        if mode == 'cut-copy':
            copied = [p for p in (stage/'tmp').rglob('*') if p.is_file()]
            assert len(copied) == 1
            for path in copied:
                assert path.read_bytes() == (snapshot/path.relative_to(stage/'tmp')).read_bytes()
        else:
            assert not (stage/'tmp').exists()
        owned.add(stage)
    old_attempts = {stage: inventory(stage) for stage in owned}
    low = action(card, app, snapshot, 5, 'low-space')
    assert any(low == f'Restore stopped. Check {stage.name} for slot 5 on a PC.' for stage in owned)
    assert action(card, app, snapshot, 5) == 'Verified copy restored to slot 5.'
    assert inventory(target) == source_files and action(card, app, another_snapshot, 5) == 'Occupied'
    assert {stage: inventory(stage) for stage in owned} == old_attempts
    assert inventory(legacy) == legacy_files and inventory(ambiguous) == unrelated

    # A second live worker can publish first. This owner's scratch data stays
    # available while it waits, and the final rename rejects the losing copy.
    with subprocess.Popen(restore_command(card, app, snapshot, 6, 'pause-copy'),
                          cwd=card, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True) as work:
        try:
            with selectors.DefaultSelector() as events:
                events.register(work.stdout, selectors.EVENT_READ)
                assert events.select(5) and work.stdout.readline().strip() == 'Copy paused'
            stages = set(root.glob('.restore-*')) - {ambiguous} - owned
            assert len(stages) == 1
            working_stage = stages.pop()
            working_files = inventory(working_stage)
            assert action(card, app, another_snapshot, 6) == 'Verified copy restored to slot 6.'
            assert inventory(working_stage) == working_files
            output, _ = work.communicate('\n', timeout=5)
            assert work.returncode == 0
            assert output.strip() == f'Restore stopped. Check {working_stage.name} for slot 6 on a PC.'
        finally:
            if work.poll() is None:
                work.kill()
    assert inventory(working_stage/'ready') == source_files
    owned.add(working_stage)
    assert inventory(root/'save-lfs-6') == inventory(another_snapshot)
    assert inventory(snapshot) == source_files and inventory(target) == source_files

    # Fail the actual nested-directory flush before publishing, then fail the
    # destination-parent flush after publishing a different free slot.
    before_flush = root/'save-lfs-7'
    warning = action(card, app, snapshot, 7, 'sync-stage')
    assert any(stage.name in warning for stage in owned)
    assert not before_flush.exists() and set(root.glob('.restore-*')) == owned | {ambiguous}
    assert action(card, app, snapshot, 7) == 'Verified copy restored to slot 7.'
    assert inventory(before_flush) == source_files

    after_flush = root/'save-lfs-8'
    assert action(card, app, snapshot, 8, 'sync-published') == 'Slot 8 is visible. Card write unconfirmed.'
    assert inventory(after_flush) == source_files
    assert action(card, app, another_snapshot, 8) == 'Occupied'
    assert inventory(after_flush) == source_files and inventory(snapshot) == source_files
    assert (root/'save-lfs-1').is_dir() and (root/'save-lfs-2').is_dir()
    assert set(root.glob('.restore-*')) == owned | {ambiguous}

def card_fixture(card,iz):
    sd=card/'sdmc:'
    if iz:
        (sd/'iz2s').mkdir(parents=True)
        (sd/'iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
    root=sd/('iz2s/modules/nx2-brerun' if iz else 'switch/nx2-brerun')
    game='nsz-0100000000001000'
    active=root/(game+'-layeredfs')/'save-lfs-1'
    old=root/game/'save-lfs.backups/1234567890abcdef-000'
    occupied=active.parent/'save-lfs-2'
    app=str((root/'launcher.nro').relative_to(card))
    for directory,marker in ((active,b'active'),(old,b'old snapshot'),(occupied,b'other slot')):
        populate(directory,marker)
    return active, old, occupied, app

def exercise(card,iz):
    active, old, occupied, app = card_fixture(card,iz)
    before,history,other=map(inventory,(active,old,occupied))
    assert action(card,app,old,2)=='Occupied'
    for fault in ('ENOSPC', b, '進行 100%.bin'):
        assert 'Restore failed' in action(card,app,old,3,fault),fault
        assert not (active.parent/'save-lfs-3').exists() and not (active.parent/'.pending-save-lfs-3').exists()
    assert 'restored to slot 3' in action(card,app,old,3)
    restored=active.parent/'save-lfs-3'
    assert inventory(restored)==history and action(card,app,old,3)=='Occupied'
    for fault in ('ENOSPC',b,'進行 100%.bin'):
        assert 'Snapshot failed' in action(card,app,active,fault=fault),fault
        assert not any(active.with_suffix('.backups').iterdir())
    assert action(card,app,active)=='Snapshot created and verified.'
    shots=[p for p in active.with_suffix('.backups').iterdir() if p.is_dir()]
    assert len(shots)==1 and inventory(shots[0])==before
    assert 'restored to slot 4' in action(card,app,shots[0],4)
    assert inventory(active.parent/'save-lfs-4')==before
    assert [inventory(p) for p in (active,old,occupied,restored)]==[before,history,other,history]
    interrupted_restores(card, app, active.parent, old, shots[0])
    return restored

def prepared_restores(card, iz):
    active, source, occupied, app = card_fixture(card, iz)
    root = active.parent
    target = root/'save-lfs-3'
    source_files, occupied_files = map(inventory, (source, occupied))

    def fake_stage(folder, version, slot=3):
        shutil.copytree(source, folder/'ready')
        (folder/'BreRun-restore.txt').write_text(f'BreRun save restore staging v{version}\nTarget: save-lfs-{slot}\n')

    # A previous build never sealed data. Unknown contents, unrelated slots,
    # and ready trees in the other layout also stay where they were found.
    legacy = root/'.restore-Legacy'
    fake_stage(legacy, 1)
    extra = root/'.restore-Extras'
    fake_stage(extra, 2)
    (extra/'note.txt').write_text('external file')
    wrong_slot = root/'.restore-Slot04'
    fake_stage(wrong_slot, 2, 4)
    other_install = 'switch/nx2-brerun' if iz else 'iz2s/modules/nx2-brerun'
    other_root = card/'sdmc:'/other_install/root.name
    other = other_root/'.restore-mirror'
    fake_stage(other, 2)
    foreign = {folder: inventory(folder) for folder in (legacy, extra, wrong_slot, other)}
    clear = action(card, app, source, 3, 'low-space')
    assert 'Restore stopped' in clear and not any(stage.name in clear for stage in (legacy, extra))
    assert not target.exists() and {folder: inventory(folder) for folder in foreign} == foreign

    cut = subprocess.run(restore_command(card, app, source, 3, 'cut-ready'), cwd=card, timeout=5)
    assert cut.returncode == 86 and not target.exists()
    stages = set(root.glob('.restore-*')) - set(foreign)
    assert len(stages) == 1
    attempt = stages.pop()
    ready = attempt/'ready'
    assert inventory(ready) == source_files and not (attempt/'tmp').exists()
    inode = ready.stat().st_ino
    inspect = f'Restore stopped. Check {attempt.name} for slot 3 on a PC.'
    retry = f'Prepared copy {attempt.name}. Retry its snapshot for slot 3.'

    assert action(card, app, active) == 'Snapshot created and verified.'
    another_snapshot, = (entry for entry in active.with_suffix('.backups').iterdir() if entry.is_dir())
    assert inventory(another_snapshot) != source_files
    assert action(card, app, another_snapshot, 3, 'low-space') == inspect
    assert not target.exists() and inventory(ready) == source_files

    changed = next(path for path in ready.rglob('*') if path.is_file() and path.stat().st_size)
    original = changed.read_bytes()
    tampered = bytes([original[0] ^ 1]) + original[1:]
    changed.write_bytes(tampered)
    assert action(card, app, source, 3, 'low-space') == inspect
    assert not target.exists() and changed.read_bytes() == tampered
    changed.write_bytes(original)
    assert action(card, app, source, 3, 'low-space-publish') == retry
    assert not target.exists() and inventory(ready) == source_files
    assert action(card, app, source, 3, 'low-space') == 'Verified copy restored to slot 3.'
    assert target.stat().st_ino == inode and inventory(target) == source_files and not attempt.exists()

    failed = action(card, app, source, 7, 'publish-ready')
    fresh, = set(root.glob('.restore-*')) - set(foreign)
    assert failed == f'Prepared copy {fresh.name}. Retry its snapshot for slot 7.'
    assert not (root/'save-lfs-7').exists() and inventory(fresh/'ready') == source_files
    assert action(card, app, source, 7, 'low-space') == 'Verified copy restored to slot 7.'
    assert not fresh.exists() and inventory(root/'save-lfs-7') == source_files

    # At the publication boundary the other process owns no writers in the
    # prepared tree. The resumed attempt wins without creating a second copy.
    with subprocess.Popen(restore_command(card, app, source, 5, 'pause-ready'),
                          cwd=card, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True) as work:
        try:
            with selectors.DefaultSelector() as events:
                events.register(work.stdout, selectors.EVENT_READ)
                assert events.select(5) and work.stdout.readline().strip() == 'Copy ready'
            stages = set(root.glob('.restore-*')) - set(foreign)
            assert len(stages) == 1
            publishing = stages.pop()
            publishing_inode = (publishing/'ready').stat().st_ino
            assert action(card, app, source, 5, 'low-space') == 'Verified copy restored to slot 5.'
            work.communicate('\n', timeout=5)
            assert work.returncode == 0 and not publishing.exists()
            winner = root/'save-lfs-5'
            assert winner.stat().st_ino == publishing_inode and inventory(winner) == source_files
        finally:
            if work.poll() is None:
                work.kill()
    assert {folder: inventory(folder) for folder in foreign} == foreign
    assert inventory(source) == source_files and inventory(occupied) == occupied_files

def check_fat32(work,slot):
    if not shutil.which('mkfs.fat') or not shutil.which('mcopy'): return
    image=work/'sd-fat32.img'
    with image.open('wb') as f: f.truncate(64*1024*1024)
    subprocess.run(['mkfs.fat','-F','32',image],check=True,stdout=subprocess.DEVNULL)
    subprocess.run(['mcopy','-s','-i',image,slot,'::/'],check=True)
    target=work/'roundtrip'
    target.mkdir()
    subprocess.run(['mcopy','-s','-i',image,'::/'+slot.name,target],check=True)
    assert inventory(slot)==inventory(target/slot.name)
    print('FAT32 image preserved restored file names, empty directories, sizes and hashes on a round trip.')

def restore_returned_snapshot(card, iz):
    active, old, occupied, app = card_fixture(card, iz)
    root = active.parent
    before = {path: inventory(path) for path in (active, old, occupied)}
    relative = subprocess.check_output([exe, '--returned-slot', str(active.relative_to(card))],
                                       cwd=card, timeout=5, text=True).strip()
    snapshot = card/relative
    invalid = 'Session snapshot failed verification.'
    broken = snapshot/b/'chapter/save.bin'
    original = broken.read_bytes()
    modified = b'X' + original[1:]
    seal = snapshot/'.brerun-return-v1'
    receipt = seal.read_bytes()
    ready = snapshot/'.brerun-return-verified'
    complete = inventory(snapshot)
    target = root/'save-lfs-3'

    def reject(selected):
        assert action(card, app, selected, 3) == invalid
        assert not target.exists() and not list(root.glob('.restore-*'))

    for data in (modified, None):
        if data is None:
            broken.unlink()
        else:
            broken.write_bytes(data)
        changed = inventory(snapshot)
        reject(snapshot)
        assert inventory(snapshot) == changed
        broken.write_bytes(original)

    seal.unlink()
    reject(snapshot)
    seal.write_bytes(receipt[:-1])
    reject(snapshot)
    seal.write_bytes(receipt)
    ready.rmdir()
    reject(snapshot)
    ready.mkdir()
    renamed = snapshot.with_name('imported-manual-001')
    snapshot.rename(renamed)
    reject(renamed)
    renamed.rename(snapshot)
    assert inventory(snapshot) == complete

    stopped = subprocess.run(restore_command(card, app, snapshot, 3, 'cut-ready'), cwd=card, timeout=5)
    assert stopped.returncode == 86 and not target.exists()
    staging, = root.glob('.restore-*')
    prepared = staging/'ready'/broken.relative_to(snapshot)
    assert prepared.read_bytes() == original
    for path in (broken, prepared):
        path.write_bytes(modified)
    assert action(card, app, snapshot, 3, 'low-space') == invalid and not target.exists()
    assert prepared.read_bytes() == broken.read_bytes() == modified

    for path in (broken, prepared):
        path.write_bytes(original)
    assert action(card, app, snapshot, 3, 'low-space') == 'Verified copy restored to slot 3.'
    assert not staging.exists() and inventory(target) == before[active]
    assert inventory(snapshot) == complete
    assert {path: inventory(path) for path in before} == before

with tempfile.TemporaryDirectory() as work:
    work=Path(work)
    for iz in (False,True):
        name = 'iz' if iz else 'kai'
        restore_returned_snapshot(work/f'returned-{name}', iz)
        restored=exercise(work/name,iz)
        prepared_restores(work/(name+'-ready'), iz)
    check_fat32(work,restored)
print('Both History UIs restored two complete profiles from active and legacy sources. ENOSPC, omitted entries, retry, occupied destinations, Unicode and empty files passed.')
print('Both History UIs recovered after real process cuts at the receipt and file flush, preserved old staging, and kept the winner of concurrent restores.')
print('Both History UIs retried after a failed nested-directory flush and kept complete slot data after an unconfirmed publication.')
print('Both History UIs resumed sealed copies with no free payload space, rejected changed and foreign data, and preserved a no-replace winner.')
print('Only a matching prepared copy for a free slot gets the retry message, including after a fresh publication failure.')
print('Both History UIs checked returned-slot digests on new and resumed restores, refused missing and altered files and receipts, and restored the complete snapshot on retry.')
