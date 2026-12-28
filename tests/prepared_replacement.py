"""Run the import decision and file-copy worker with ordinary files and injected capacity/failures."""
import hashlib
import os
import re
import shutil
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
src = (ROOT / 'src/layered/upstream/extract.cpp').read_text()
session = (ROOT / 'src/layered/session.c').read_text()
flags = ['-O1', '-ffunction-sections', '-fdata-sections', '-Isrc', '-Itests', '-Itests/save_audit_host',
         '-Isrc/layered/upstream', '-Wno-deprecated-declarations']


def section(source, start, end):
    return source[source.index(start):source.index(end, source.index(start))]


def build(tmp):
    # Compile unchanged production functions, including file creation, copying, matching and deletion.
    decision = section(session, 'static void run_switch_import(', 'static bool start_nsz_import(')
    (tmp/'import_decision.inc').write_text(decision)
    copy = section(src, 'using u8 = ', 'struct RomFile {')
    copy += section(src, 'u64 NpdmProgramId(', 'struct Facts {')
    copy += section(src, 'bool WriteStubs(', '// A NUP container')
    copy += src[src.rindex('bool CreateExtractWork('):src.index('bool WriteNupIntent(')]
    copy += src[src.rindex('bool PublishExtract('):src.index('bool UsbRomfsHeader(')]
    copy += section(src, 'bool RemoveSwitchCopy(', 'bool StartNup(')
    (tmp/'prepared_copy.inc').write_text(copy)
    objects = []
    includes = [*flags, '-I' + str(tmp)]
    sources = ['tests/storage_replacement_host.c', 'src/storage_verify.c', 'src/storage.c',
               'src/settings.c', 'src/nup_parts.c', 'src/library_cache.c', 'src/switch_archive.c']
    for filename in sources:
        obj = tmp / (Path(filename).stem + '.o')
        subprocess.run(['cc', '-std=gnu11', *includes, '-c', filename, '-o', obj], cwd=ROOT, check=True)
        objects.append(obj)
    subprocess.run(['c++', '-std=gnu++20', *includes, 'tests/storage_replacement_host.cpp',
                    'src/layered/prepared_exefs.cpp',
                    'src/layered/storage_cleanup.cpp', *objects,
                    '-Wl,--gc-sections,--wrap=open,--wrap=fsync,--wrap=unlink,--wrap=rename,--wrap=renameat2',
                    '-lcrypto', '-pthread', '-o', tmp / 'scenario'], cwd=ROOT, check=True)


old = Path('sdmc:/nx2-brerun/native-switch/0100000000001000-0011223344556677')
new = Path('sdmc:/nx2-brerun/native-switch/0100000000002000-0011223344556677')
source = Path('sdmc:/Games/new.nsz.nxbrerun/game')
old_import = Path('sdmc:/Games/example.nsz.nxbrerun/game')
layouts = ['sdmc:/switch/nx2-brerun', 'sdmc:/iz2s/modules/nx2-brerun']


def contents(base):
    paths = sorted(base.rglob('*'))
    return {p.relative_to(base).as_posix(): (hashlib.sha256(p.read_bytes()).digest() if p.is_file() else None)
            for p in paths}


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def invoke(tmp, folder, command, status=0, **env):
    result = subprocess.run([tmp/'scenario', command], cwd=folder, capture_output=True, text=True,
                            env={**os.environ, 'INSTALL': layouts[0]+'/launcher.nro', **env}, timeout=90)
    assert result.returncode == status, (result.stderr, result.stdout, command)
    return result.stdout.strip()


def prepare(tmp, folder):
    folder.mkdir()
    invoke(tmp, folder, 'fixture')
    put(folder/'sdmc:/Games/example.nsz', b'synthetic archive')
    for layout in layouts:
        data = folder/layout/'nsz-0100000000001000-layeredfs'
        put(data/'mods/text/locale', b'custom text')
        put(data/'save-lfs-1/account/progress', b'progress')
        put(data/'save-lfs-1.backups/manual/account/progress', b'earlier progress')
    program = bytes(range(256)) * (8192 * 4)
    for sub in (old_import, old):
        put(folder/sub/'exefs/main', program)


def protected(folder):
    return [contents(folder/'sdmc:'/x) for x in ('Games','switch','iz2s')]


def fat_free(tmp, path):
    # Recreate an identical FAT32 geometry from each real before/after tree.
    # Host filesystem operations use ordinary temporary files throughout.
    if not all(shutil.which(x) for x in ('mkfs.fat', 'mcopy', 'mdir')):
        return None
    image = tmp/'card.fat'
    with image.open('wb') as f:
        f.truncate(80 * 1024 * 1024)
    subprocess.run(['mkfs.fat', '-F', '32', '-s', '1', image], stdout=subprocess.DEVNULL, check=True)
    subprocess.run(['mcopy', '-i', image, '-s', *sorted((path/'sdmc:').iterdir()), '::/'], check=True)
    listing = subprocess.check_output(['mdir', '-i', image, '::/'], env={**os.environ,'LC_ALL':'C'}, text=True)
    return int(re.search(r'([\d ,]+) bytes free',listing).group(1).replace(' ','').replace(',',''))


def manual(tmp, path, layout, faults):
    prepare(tmp, path)
    env = {'INSTALL': layout+'/launcher.nro'}
    kept = protected(path)
    original = contents(path/old)
    assert not invoke(tmp, path, 'back', **env)
    assert contents(path/old) == original
    for fault in faults:
        cancel_at_park = fault == 'pause-park'
        result = invoke(tmp, path, 'clean', status=0 if cancel_at_park else 86, FAULT=fault, **env)
        if cancel_at_park:
            assert result.startswith('0 '), result
        assert protected(path) == kept
        if fault == 'cut-purge':
            assert not (path/old).exists()
            assert invoke(tmp, path, 'undo', **env).startswith('0 ')
            assert invoke(tmp, path, 'clean', **env).startswith('1 ')
            assert protected(path) == kept
            return
        assert invoke(tmp, path, 'undo', **env).startswith('1 ')
        assert contents(path/old) == original

    before_fat = fat_free(tmp, path)
    keys = [path/old, *(path/old).rglob('*')]
    allocated = sum(f.stat().st_blocks * 512 for f in keys)
    payload = sum(f.stat().st_size for f in keys if f.is_file())
    assert invoke(tmp, path, 'clean', **env).startswith('1 ')
    assert not (path/old).exists() and not (path/(str(old)+'.reclaim')).exists()
    assert protected(path) == kept
    if before_fat is not None:
        after_fat = fat_free(tmp, path)
        assert after_fat - before_fat >= payload
        print(f'{layout}: FAT32 free {before_fat} -> {after_fat} bytes (+{after_fat - before_fat}).')
    print(f'{layout}: explicit cleanup removed {payload} payload bytes, {allocated} allocated bytes.')


def auto(tmp, path, scenario, capacity, fault=''):
    prepare(tmp, path)
    npdm = bytearray(0x100)
    npdm[:4] = b'META'
    struct.pack_into('<I', npdm, 0x70, 0x80)
    npdm[0x80:0x84] = b'ACI0'
    struct.pack_into('<Q', npdm, 0x90, 0x0100000000002000)
    put(path/source/'exefs/main.npdm', npdm if scenario != 'bad' else bytes(0x100))
    put(path/source/'exefs/main', b'Y' * 4096)
    put(path/source/'romfs.bin', b'1234567')
    put(path/source/'source.id', bytes(range(49)))
    kept = protected(path)
    original = contents(path/old)
    arguments = {'AVAILABLE': str(capacity), 'FAULT': fault}
    if scenario.startswith('commit-'):
        arguments['COMMIT_FAIL_AT'] = scenario.removeprefix('commit-')
    output = invoke(tmp, path, 'import' if scenario.startswith('import') else
                    'first' if scenario == 'first' else 'stage',
                    86 if fault == 'cut-new' else 0, **arguments)
    old_expected = scenario != 'exact'
    new_expected = scenario in ('exact', 'first', 'cancel-ready', 'commit-5', 'commit-6', 'cut-new',
                                'race-empty', 'race-nonempty')
    assert (path/old).exists() == old_expected and (path/new).exists() == new_expected, (scenario, output)
    if old_expected:
        assert contents(path/old) == original
    if new_expected:
        if scenario.startswith('race-'):
            assert (path/new).is_dir() and not (path/new/'exefs/main').exists()
            if scenario == 'race-nonempty': assert (path/new/'foreign').read_bytes() == b'FOREIGN'
            else: assert not list((path/new).iterdir())
            assert 'finished game folder could not be published' in output
            assert not list((path/new.parent).glob('.nsz-preparing-*'))
        else:
            assert (path/new/'exefs/main').read_bytes() == (path/source/'exefs/main').read_bytes()
            assert (path/new/'.brerun-prepare-v2').exists()
            if scenario in ('cut-new', 'commit-5'):
                assert not (path/new/'.brerun-ready-v2').exists()
            else:
                assert (path/new/'.brerun-ready-v2').exists()
        verification = invoke(tmp, path, 'verify')
        verified = verification.startswith('1 ')
        assert verified == (scenario not in ('cut-new', 'commit-5', 'race-empty', 'race-nonempty')), (scenario, verification)
    if scenario in ('import-low', 'stage-low'):
        delta = (4096 if scenario == 'import-low' else 4352) - capacity
        assert f'{delta} more bytes' in output
    if scenario == 'cancel-ready':
        assert 'staging folder=' + str(new) + ' error= recovery=' in output, output
        assert 'New copy ready. Previous copy cleanup pending.' in output, output
    if scenario == 'import-fail':
        assert 'calls=1' in output
    if scenario.startswith('commit-'):
        assert 'staging folder= error=' in output and 'confirm' in output, output
    assert protected(path) == kept


def recovery_case(tmp, folder, app, point):
    prepare(tmp, folder)
    def run(*args, **env):
        return invoke(tmp, folder, *args, INSTALL=app + '/launcher.nro', **env)

    npdm = bytearray(0x100)
    npdm[:4] = b'META'
    struct.pack_into('<I', npdm, 0x70, 0x80)
    npdm[0x80:0x84] = b'ACI0'
    struct.pack_into('<Q', npdm, 0x90, 0x0100000000002000)
    put(folder/source/'exefs/main.npdm', npdm)
    put(folder/source/'exefs/main', b'Y' * 4096)
    put(folder/source/'romfs.bin', b'1234567')
    original_id = bytes(range(49))
    put(folder/source/'source.id', original_id)
    original_old = contents(folder/old)
    before = protected(folder)
    result = run('stage', status=86, AVAILABLE='4352', FAULT=point)
    scratch = list((folder/new.parent).glob('.nsz-preparing-*'))
    if point == 'cut-copy':
        assert len(scratch) == 1 and not (folder/new).exists(), (scratch, result)
        pending = scratch[0]
    else:
        assert point == 'cut-new' and (folder/new).is_dir() and not (folder/new/'.brerun-ready-v2').exists()
        assert not scratch
        pending = folder/new
    assert (pending/'.brerun-switch-intent').is_file()
    assert contents(folder/old) == original_old
    pending_arg = str(pending.relative_to(folder))
    legacy = folder/new.parent/'.nsz-preparing-12345'/'foreign'
    put(legacy, b'legacy work')
    result = run('stage', AVAILABLE='4352')
    assert f'recovery={pending_arg}' in result and 'unfinished' in result, result
    # The user must confirm the same exact path; a different selection keeps every file.
    result = run('recover', AVAILABLE='4352', CONFIRMED=pending_arg + '-other')
    assert 'changed' in result and pending.exists() and contents(folder/old) == original_old, result
    changed_id = bytearray(original_id); changed_id[8] ^= 0x40
    put(folder/source/'source.id', changed_id)
    result = run('stage', AVAILABLE='4352')
    assert 'Could not match' in result and 'recovery=' in result and pending.exists(), result
    put(folder/source/'source.id', original_id)
    if point == 'cut-copy':
        ambiguous = pending.with_name(pending.name + '0')
        put(ambiguous/'foreign', b'other work')
        result = run('stage', AVAILABLE='4352')
        assert 'Several unfinished Switch 1 folders' in result and pending.exists(), result
        assert (ambiguous/'foreign').read_bytes() == b'other work'
        (ambiguous/'foreign').unlink()
        ambiguous.rmdir()
        # A foreign upload at the final destination must block retention and survive.
        put(folder/new/'foreign', b'FOREIGN')
        result = run('recover', AVAILABLE='4352', CONFIRMED=pending_arg)
        assert 'already exists' in result and (folder/new/'foreign').read_bytes() == b'FOREIGN'
        assert pending.exists() and contents(folder/old) == original_old
        (folder/new/'foreign').unlink(); (folder/new).rmdir()
        result = run('recover', AVAILABLE='4352', CONFIRMED=pending_arg, FAULT='race-retained')
        assert 'Could not preserve' in result and pending.exists(), result
        retained = list((folder/new.parent).glob('.brerun-switch-recovered-*'))
        assert len(retained) == 1 and (retained[0]/'foreign').read_bytes() == b'FOREIGN'
        assert contents(folder/old) == original_old
        (retained[0]/'foreign').unlink(); retained[0].rmdir()
    result = run('recover', AVAILABLE='4352', CONFIRMED=pending_arg)
    assert 'staging folder=' + str(new) in result and 'error= recovery=' in result, result
    assert (folder/new/'.brerun-ready-v2').is_file() and (point != 'cut-copy' or not pending.exists())
    kept = list((folder/new.parent).glob('.brerun-switch-recovered-*'))
    assert len(kept) == 1 and (kept[0]/'.brerun-switch-intent').is_file()
    assert legacy.read_bytes() == b'legacy work'
    assert run('verify').startswith('1 ')
    assert protected(folder) == before


def run():
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        build(tmp)
        for i, layout in enumerate(layouts):
            manual(tmp, tmp/f'manual{i}', layout, ['pause-park','cut-park','cut-commit'])
        manual(tmp, tmp/'purge', layouts[0], ['cut-purge'])
        for scenario, capacity, fault in [('import-low',100,''), ('stage-low',100,''),
                ('import-fail',4096,''), ('bad',4352,''), ('exact',4352,''), ('first',4352,''),
                ('commit-1',4352,''), ('commit-2',4352,''), ('commit-3',4352,''), ('commit-4',4352,''), ('commit-5',4352,''), ('commit-6',4352,''),
                ('bad-readback',4352,'bad-readback'),
                ('cancel',4352,'cancel-write'), ('cancel-ready',4352,'cancel-ready'), ('commit-6',4352,'cancel-ready'), ('cut-new',4352,'cut-new'),
                ('race-empty',4352,'race-new-empty'), ('race-nonempty',4352,'race-new-nonempty')]:
            auto(tmp, tmp/(scenario + fault), scenario, capacity, fault)
        for index, layout in enumerate(layouts):
            recovery_case(tmp, tmp/f'recovery-scratch-{index}', layout, 'cut-copy')
            recovery_case(tmp, tmp/f'recovery-published-{index}', layout, 'cut-new')
        print('Previous kits and Switch 1 preparation recovery survived cuts, source changes and FTP collisions.')


if __name__ == '__main__':
    run()
