"""Exercise the actual legacy-swap journal and recovery against mock account saves."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile

from layered_stage_errors import ROOT, RUN, CORE, function, section


def compile_harness(temp):
    source = section(RUN, 'enum { FLOW_ROMFS_SOURCE_CAPACITY', 'static bool switch_romfs_source(')
    for name in ('exists', 'is_dir', 'listed_in', 'listed_path'):
        source += function(CORE, f'static int {name}(')
    for name in ('save_directory', 'sync_close', 'clear_state', 'rm_tree', 'remove_generated_dir'):
        source += function(CORE, f'static {"int" if name == "save_directory" else "bool"} {name}(')
    source += function(CORE, 'static void slot_dir_at(')
    source += section(CORE, 'enum { SAVE_DIGEST_SIZE', '\n// -----')
    source += function(CORE, 'static void copy_in(')
    source += function(CORE, 'static int copy_verified_save(')
    source += CORE[CORE.index('// the donor\'s account saves (one per user)'):]
    for name in ('state_write', 'state_read', 'move_back', 'flow_clear_state', 'flow_restore_files', 'stage_error', 'swap_in'):
        source += function(RUN, f'static int {name}(')
        if name == 'flow_clear_state':
            source += function(RUN, 'static bool flow_home_ready(')
    (temp/'donor_save_identity.inc').write_text(source)
    executable = temp/'identity'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-ffunction-sections', '-fdata-sections',
                    '-Wno-unused-function', '-Wno-format-truncation', '-Isrc', '-I'+str(temp),
                    'tests/donor_save_identity.c', 'src/save_backup.c', 'src/settings.c',
                    '-Wl,--gc-sections,--wrap=readdir,--wrap=fopen', '-lcrypto', '-o', executable], cwd=ROOT, check=True)
    return executable


def check(exe, temp, layout):
    card = temp/layout.replace('/', '-')
    data = Path('sdmc:')/layout/'nsz-0100000000101000-layeredfs'
    slot = card/data/'save-lfs-1'
    journal = card/'sdmc:/nx2-flow/.layered'
    backups = card/'sdmc:/nx2/.donor-saves/0100000000001000/current'
    roster = backups/'users'
    native = card/'native'

    def write(path, value):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(value)

    def run(action, fault='none', status=0):
        p = subprocess.run([exe, action, data, fault], cwd=card, capture_output=True, text=True)
        assert p.returncode == status, (layout, action, fault, p.returncode, p.stdout, p.stderr)
        return p.stdout + p.stderr

    def account(index):
        return f'{index:032x}'

    def profile(root, index):
        return root/account(index)/'progress'

    def reset_saves():
        assert not journal.exists()
        for index in (1, 2):
            write(native/str(index * 100), f'original-{index}'.encode())
            write(profile(slot, index), f'before-play-{index}'.encode())

    def after_play(staging='none'):
        run('stage', staging)
        for index in (1, 2):
            backup = profile(backups, index)
            if index == 2 and staging == 'unicode-original':
                backup = backup.with_name('進行.dat')
            assert backup.read_bytes() == f'original-{index}'.encode()
            assert (native/str(index * 100)).read_bytes() == f'before-play-{index}'.encode()
            write(native/str(index * 100), f'after-play-{index}'.encode())

    def save_signatures():
        return {p.relative_to(card): p.read_bytes() for root in (slot, backups, native)
                for p in root.rglob('*') if p.is_file()}

    def unicode_profile(root, index):
        current = profile(root, index)
        hidden = current.with_name('進行.dat')
        current.rename(hidden)
        return hidden

    write(card/'sdmc:/game/exefs/main', b'game code')
    write(card/'sdmc:/game/romfs.bin', b'game data')
    write(native/'101', b'new allocation during mount')
    write(native/'201', b'newly created account save')
    reset_saves()
    run('stage', 'change-on-read-open', status=1)
    assert not journal.exists()
    assert (native/'100').read_bytes() == b'original-1'
    assert not profile(backups, 1).exists()
    before_staging = {name: (native/name).read_bytes() for name in ('100', '200')}
    assert 'Could not verify the backed-up donor profile' in run('stage', 'bad-staged-backup', status=1)
    assert not journal.exists() and all((native/name).read_bytes() == value for name, value in before_staging.items())
    assert profile(backups, 2).read_bytes() == b'corrupt--2'
    after_play()
    pending = journal.read_bytes()
    identities = roster.read_bytes()
    assert b'save_roster\t3\n' in pending and identities[:8] == b'BRSAVE3\0' and len(identities) == 1168
    stable = save_signatures()
    for changed in ('recreated', 'missing', 'changed-index', 'changed-program', 'metadata-error', 'change-on-write-open'):
        assert 'recovery remains pending' in run('recover', changed, status=1)
        assert journal.read_bytes() == pending and save_signatures() == stable

    legacy = struct.pack('<8s32QI4x', b'BRSAVE1\0', 1, 0, 2, 0, *[0]*28, 2)
    legacy_exact = b'BRSAVE2\0' + identities[8:656]
    for wrong_roster in (legacy, legacy_exact, identities[:-1], identities + b'extra bytes'):
        write(roster, wrong_roster)
        assert 'backup user list' in run('recover', status=1)
        assert journal.read_bytes() == pending and (native/'200').read_bytes() == b'after-play-2'
    write(roster, identities)
    write(journal, pending + b'save_roster\t1\n')
    run('recover', status=1)
    write(journal, pending.replace(b'save_roster\t3\n', b'save_roster\t2\n'))
    assert 'backup user list' in run('recover', status=1)
    unversioned = pending.replace(b'save_roster\t3\n', b'')
    write(journal, unversioned)
    assert 'backup user list' in run('recover', 'recreated', status=1)
    assert journal.read_bytes() == unversioned
    write(journal, pending)
    assert save_signatures() == stable

    run('recover', 'commit-error', status=1)
    assert journal.read_bytes() == pending
    assert (native/'100').read_bytes() == b'original-1'
    assert (native/'200').read_bytes() == b'after-play-2'
    assert profile(slot, 1).read_bytes() == b'after-play-1'
    assert profile(slot, 2).read_bytes() == b'after-play-2'
    write(native/'300', b'game-created profile')
    run('recover', 'new-account')
    assert not journal.exists()
    for index in (1, 2):
        assert (native/str(index * 100)).read_bytes() == f'original-{index}'.encode()
        assert profile(slot, index).read_bytes() == f'after-play-{index}'.encode()
    assert (native/'300').read_bytes() == b''
    assert profile(slot, 3).read_bytes() == b'game-created profile'
    assert (native/'101').read_bytes() == b'new allocation during mount'
    assert (native/'201').read_bytes() == b'newly created account save'

    reset_saves()
    run('stage', 'change-on-write-open', status=1)
    assert b'saves\t2\n' in journal.read_bytes()
    assert (native/'100').read_bytes() == b'original-1'
    assert (native/'101').read_bytes() == b'new allocation during mount'
    run('recover', 'new-account')
    assert not journal.exists()
    assert profile(slot, 1).read_bytes() == b'before-play-1'
    assert profile(slot, 3).read_bytes() == b'game-created profile'

    reset_saves()
    after_play()
    write(journal, journal.read_bytes().replace(b'save_roster\t3\n', b'save_roster\t1\n'))
    write(roster, legacy)
    run('recover', 'missing', status=1)
    assert journal.exists() and profile(slot, 1).read_bytes() == b'before-play-1'
    run('recover', 'metadata-error')
    assert not journal.exists()
    assert (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    after_play()
    write(journal, journal.read_bytes().replace(b'save_roster\t3\n', b'save_roster\t2\n'))
    write(roster, legacy_exact)
    assert 'recovery remains pending' in run('recover', 'recreated', status=1)
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'

    reset_saves()
    after_play()
    write(journal, journal.read_bytes().replace(b'save_roster\t3\n', b''))
    roster.unlink()
    run('recover')
    assert not journal.exists()
    assert (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    assert run('lookup').strip() == str(data)
    after_play('unicode-original')
    hidden = profile(backups, 2).with_name('進行.dat')
    empty = hidden.parent/'empty'
    assert empty.is_dir()
    history = journal.read_bytes()
    future = 'iz2s/modules/nx2-brerun' if layout.startswith('switch') else 'switch/nx2-brerun'
    other_data = Path('sdmc:')/future/data.name
    unrelated = card/other_data/'save-lfs-1'/account(2)/'progress'
    write(unrelated, b'other installation progress')
    if future.startswith('iz2s'):
        write(card/'sdmc:/iz2s/iz2sciv-sd-manifest.json', b'{"format":"iz2sciv.sd.v1"}')
    assert run('lookup').strip() == str(other_data)
    assert 'kept in the donor' in run('recover', 'card-full', status=1)
    assert journal.read_bytes() == history and (native/'200').read_bytes() == b'after-play-2'
    assert (native/'100').read_bytes() == b'original-1'
    assert profile(slot, 1).read_bytes() == b'after-play-1'
    assert profile(slot, 2).read_bytes() == b'before-play-2'
    assert 'does not match the recorded contents' in run('recover', 'short-card-list', status=1)
    assert journal.read_bytes() == history and (native/'200').read_bytes() == b'after-play-2'
    assert profile(slot, 2).read_bytes() == b'before-play-2' and hidden.read_bytes() == b'original-2'
    empty.rmdir()
    assert 'does not match the recorded contents' in run('recover', status=1)
    assert journal.read_bytes() == history and (native/'200').read_bytes() == b'after-play-2'
    assert profile(slot, 2).read_bytes() == b'before-play-2'
    empty.mkdir()
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
    assert unrelated.read_bytes() == b'other installation progress'
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    after_play()
    backup = profile(backups, 2)
    original = backup.read_bytes()
    history = journal.read_bytes()
    for corrupt in (b'corrupt--2', None):
        if corrupt is None:
            backup.unlink()
        else:
            assert len(corrupt) == len(original)
            backup.write_bytes(corrupt)
        untouched = save_signatures()
        assert 'does not match the recorded contents' in run('recover', status=1)
        assert journal.read_bytes() == history and save_signatures() == untouched
        backup.write_bytes(original)

    assert 'went back with' in run('recover', 'backup-changed-during-copy', status=1)
    assert backup.read_bytes() == b'corrupt--2'
    assert journal.read_bytes() == history and (native/'200').read_bytes() == b'after-play-2'
    assert (native/'100').read_bytes() == b'original-1' and profile(slot, 2).read_bytes() == b'after-play-2'
    backup.write_bytes(original)
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == original
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    hidden = unicode_profile(slot, 2)
    assert 'Could not prepare the donor save' in run('stage', 'short-card-list', status=1)
    assert b'saves\t2\n' in journal.read_bytes() and (native/'200').read_bytes() == b'original-2'
    assert hidden.read_bytes() == b'before-play-2'
    run('recover')
    assert not journal.exists() and (native/'100').read_bytes() == b'original-1'
    assert hidden.read_bytes() == b'before-play-2' and unrelated.read_bytes() == b'other installation progress'


with tempfile.TemporaryDirectory(prefix='brerun-native-saves-') as name:
    temp = Path(name)
    executable = compile_harness(temp)
    layouts = sys.argv[1:] or ['switch/nx2-brerun', 'iz2s/modules/nx2-brerun']
    for layout in layouts:
        check(executable, temp, layout)
print('Donor save exchange: identity, complete SD copies, verified backup contents, legacy journals, exact slot and retry passed in both layouts.')
