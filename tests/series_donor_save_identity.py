"""Exercise the actual legacy-swap journal and recovery against mock account saves."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile
import zlib

from layered_stage_errors import ROOT, RUN, CORE, function, section


def compile_harness(temp):
    source = section(RUN, 'enum { BR_LFS_ROMFS_SOURCE_CAPACITY', 'static bool switch_romfs_source(')
    for name in ('exists', 'is_dir', 'listed_in', 'listed_path'):
        source += function(CORE, f'static int {name}(')
    for name in ('save_directory', 'sync_close', 'clear_state', 'rm_tree', 'remove_generated_dir'):
        source += function(CORE, f'static {"int" if name == "save_directory" else "bool"} {name}(')
    source += function(CORE, 'static void slot_dir_at(')
    source += section(CORE, 'enum { SAVE_DIGEST_SIZE', 'static bool legacy_digest_file(')
    source += function(CORE, 'static FILE *legacy_open_regular(')
    source += function(CORE, 'static bool legacy_digest_file(')
    source += function(CORE, 'static void copy_dir(')
    source += function(CORE, 'static void copy_in(')
    for name in ('native_save_tree_digest', 'save_tree_digest', 'copy_verified_save'):
        source += function(CORE, f'static int {name}(')
    source += CORE[CORE.index('// the donor\'s account saves (one per user)'):]
    for name in ('original_backup_valid', 'original_backup_stage', 'back_up_saves'):
        source += function(RUN, f'static bool {name}(')
    for name in ('state_write', 'state_read', 'move_back', 'br_lfs_clear_state', 'br_lfs_restore_files', 'stage_error', 'swap_in'):
        source += function(RUN, f'static int {name}(')
        if name == 'state_read':
            for helper in ('record_swap_phase', 'commit_swap_phase'):
                source += function(RUN, f'static bool {helper}(')
        if name == 'br_lfs_clear_state':
            source += function(RUN, 'static bool br_lfs_home_ready(')
    (temp/'donor_save_identity.inc').write_text(source)
    executable = temp/'identity'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-ffunction-sections', '-fdata-sections',
                    '-Wno-unused-function', '-Wno-format-truncation', '-Isrc', '-I'+str(temp),
                    'tests/donor_save_identity.c', 'src/save_backup.c', 'src/settings.c',
                    '-Wl,--gc-sections,--wrap=readdir,--wrap=fopen,--wrap=fsync,--wrap=rename,--wrap=remove',
                    '-lcrypto', '-lz', '-o', executable], cwd=ROOT, check=True)
    return executable


def check(exe, temp, layout):
    card = temp/layout.replace('/', '-')
    data = Path('sdmc:')/layout/'contents/0100000000101000'
    slot = card/data/'saves/slot-1'
    journal = card/'sdmc:/switch/nx2-brerun/.layered'
    backups = card/'sdmc:/nx2/.donor-saves/0100000000001000/current'
    roster = backups/'users'
    native = card/'native'
    current_roster = b'save_roster\t6\n'
    all_started = b'save_started\t2 14\n'

    def unsealed(history):
        return b''.join(line for line in history.splitlines(True)
                        if not line.startswith((b'record_format\t',b'record_crc32\t')))

    def new_phase(history, phase):
        # Independent check of the C serializer, including the final phase.
        assert b'record_format\t2\n' in history
        payload=b''.join(line for line in history.splitlines(True) if not line.startswith(b'record_crc32\t'))
        assert f'record_crc32\t{zlib.crc32(payload):08x}\n'.encode() in history
        end=payload.rindex(b'\nsaves\t')+1
        tail=f'saves\t{phase}\n'.encode()
        check=f'record_crc32\t{zlib.crc32(payload[:end]+tail):08x}\n'.encode()
        return payload[:end]+check+tail

    def older_journal(history, version):
        legacy = f'save_roster\t{version}\n'.encode() if version else b''
        return unsealed(history).replace(current_roster, legacy).replace(all_started, b'')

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

    def previous(index):
        return slot/(account(index) + '.prev')/'progress'

    def received(index):
        return backups/(account(index) + '.captured')

    def returned(index):
        return backups/(account(index) + '.returned')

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
    assert current_roster in pending and all_started in pending
    assert identities[:8] == b'BRSAVE6\0' and len(identities) == 1680
    legacy_returned = b'BRSAVE5\0' + identities[8:1168]
    legacy_verified = b'BRSAVE4\0' + identities[8:1168]
    legacy_checked = b'BRSAVE3\0' + identities[8:1168]
    stable = save_signatures()
    # The complete save phase is essential for interpreting every earlier field.
    last_phase = b'saves\t1\n'
    assert pending.endswith(last_phase)
    assert new_phase(pending,1)==pending
    version=b'record_format\t2\n'
    check=next(line for line in pending.splitlines(True) if line.startswith(b'record_crc32\t'))
    for cut in (pending.index(b'romfs_dir\t'), pending.index(current_roster),
                len(pending) - len(last_phase), len(pending) - 2, len(pending) - 1):
        incomplete = pending[:cut]
        write(journal, incomplete)
        run('recover', status=1)
        assert journal.read_bytes() == incomplete and save_signatures() == stable
    # Even a valid-looking one-byte change can turn an export into donor-only
    # rollback. No file or native profile may change under either journal name.
    for damaged in (pending.replace(last_phase,b'saves\t2\n'),
                    pending.replace(b'home\tsdmc:/game',b'home\tsdmc:/xame'),
                    pending.replace(b'kept\t0',b'kept\t1'),
                    pending.replace(version,b''),
                    pending.replace(version,b'record_format\t3\n'),
                    pending.replace(check,b''),
                    pending.replace(check,check+check),
                    pending.replace(check,b'record_crc32\tzzzzzzzz\n'),
                    pending+b'unknown\t1\n', pending+b'x'*4096, pending+b'\0'):
        assert damaged!=pending
        for path in (journal, journal.with_name('.layered.previous')):
            if path!=journal: journal.unlink()
            write(path,damaged)
            run('probe',status=1)
            run('recover',status=1)
            assert path.read_bytes()==damaged and save_signatures()==stable
            if path!=journal:
                path.unlink()
                write(journal,pending)
    # A damaged active record must never roll back to an older phase.
    older_path=journal.with_name('.layered.previous')
    write(older_path,pending)
    damaged=pending.replace(last_phase,b'saves\t2\n')
    write(journal,damaged)
    run('probe',status=1)
    run('recover',status=1)
    assert older_path.read_bytes()==pending and journal.read_bytes()==damaged
    assert save_signatures()==stable
    older_path.unlink()
    # A complete journal from the previous writer has the phase before the slot.
    prior = unsealed(pending)[:-len(last_phase)].replace(b'\nslot\t', b'\n' + last_phase + b'slot\t', 1)
    write(journal, prior)
    assert 'recovery remains pending' in run('recover', 'recreated', status=1)
    assert journal.read_bytes() == prior and save_signatures() == stable
    write(journal, pending)
    for changed in ('recreated', 'missing', 'changed-index', 'changed-program', 'metadata-error'):
        assert 'recovery remains pending' in run('recover', changed, status=1)
        assert journal.read_bytes() == pending and save_signatures() == stable

    legacy = struct.pack('<8s32QI4x', b'BRSAVE1\0', 1, 0, 2, 0, *[0]*28, 2)
    legacy_exact = b'BRSAVE2\0' + identities[8:656]
    for wrong_roster in (legacy, legacy_exact, legacy_checked, legacy_verified, legacy_returned, identities[:-1], identities + b'extra bytes'):
        write(roster, wrong_roster)
        assert 'backup user list' in run('recover', status=1)
        assert journal.read_bytes() == pending and (native/'200').read_bytes() == b'after-play-2'
    write(roster, identities)
    write(journal, pending + b'save_roster\t1\n')
    run('recover', status=1)
    write(journal, older_journal(pending, 2))
    assert 'backup user list' in run('recover', status=1)
    unversioned = older_journal(pending, 0)
    write(journal, unversioned)
    assert 'backup user list' in run('recover', 'recreated', status=1)
    assert journal.read_bytes() == unversioned
    write(journal, pending)
    assert save_signatures() == stable

    published = new_phase(pending, 3)
    assert 'recovery remains pending' in run('recover', 'change-on-write-open', status=1)
    assert journal.read_bytes() == published
    assert (native/'100').read_bytes() == b'after-play-1' and (native/'200').read_bytes() == b'after-play-2'
    assert profile(slot, 1).read_bytes() == b'after-play-1' and profile(slot, 2).read_bytes() == b'after-play-2'
    run('recover', 'commit-error', status=1)
    assert journal.read_bytes() == published
    assert (native/'100').read_bytes() == b'original-1'
    assert (native/'200').read_bytes() == b'after-play-2'
    assert profile(slot, 1).read_bytes() == b'after-play-1'
    assert profile(slot, 2).read_bytes() == b'after-play-2'
    seal = returned(1).read_bytes()
    assert seal.startswith(b'BRRTN01\0') and not returned(2).exists()
    write(native/'100', b'new donor progress')
    for wrong in (seal[:-1], received(1).read_bytes(), seal[:-1] + bytes([seal[-1] ^ 1])):
        write(returned(1), wrong)
        stable = save_signatures()
        assert 'could not verify the donor return receipt' in run('recover', status=1)
        assert journal.read_bytes() == published and save_signatures() == stable
    write(returned(1), seal)
    write(native/'300', b'new account after export')
    stable = save_signatures()
    assert 'system saves were left in place' in run('recover', 'new-account', status=1)
    assert journal.read_bytes() == published and save_signatures() == stable
    run('recover', 'never-write-first')
    assert not journal.exists()
    for index in (1, 2):
        assert (native/str(index * 100)).read_bytes() == (b'new donor progress' if index == 1 else b'original-2')
        assert profile(slot, index).read_bytes() == f'after-play-{index}'.encode()
    assert (native/'101').read_bytes() == b'new allocation during mount'
    assert (native/'201').read_bytes() == b'newly created account save'

    reset_saves()
    after_play()
    write(native/'300', b'game-created profile')
    run('recover', 'new-account')
    assert not journal.exists()
    assert (native/'300').read_bytes() == b''
    assert profile(slot, 3).read_bytes() == b'game-created profile'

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
    run('stage', 'cut-after-native-commit', status=84)
    partial = journal.read_bytes()
    first_started = b'save_started\t1 15\n'
    assert b'saves\t2\n' in partial and first_started in partial
    assert (native/'100').read_bytes() == b'before-play-1' and (native/'200').read_bytes() == b'original-2'
    write(native/'200', b'new progress in an untouched donor profile')
    untouched = save_signatures()
    for wrong in (b'', b'save_started\t0 15\n', b'save_started\t3 13\n', first_started * 2):
        write(journal, partial.replace(first_started, wrong))
        run('recover', status=1)
        assert save_signatures() == untouched
    write(journal, partial)
    run('recover', 'reordered')
    assert not journal.exists() and (native/'100').read_bytes() == b'original-1'
    assert (native/'200').read_bytes() == b'new progress in an untouched donor profile'
    assert not received(1).exists() and not returned(2).exists()
    assert profile(slot, 1).read_bytes() == b'before-play-1' and profile(slot, 2).read_bytes() == b'before-play-2'

    for failed in ('prepare-sd-commit-error', 'cut-before-prepare-commit', 'cut-after-prepare-commit', 'previous-retained'):
        reset_saves()
        run('stage', failed, status=84 if failed.startswith('cut-') else 1)
        assert first_started in journal.read_bytes()
        assert (native/'100').read_bytes() == b'original-1' and (native/'200').read_bytes() == b'original-2'
        if failed == 'previous-retained':
            assert b'save_started\t0 16\n' in journal.with_name('.layered.previous').read_bytes()
        run('recover', 'never-write-first')
        assert not journal.exists() and not journal.with_name('.layered.previous').exists()

    reset_saves()
    assert 'donor profile changed' in run('stage', 'donor-changed-before-staging', status=1)
    assert first_started in journal.read_bytes()
    run('recover', 'never-write-second')
    assert not journal.exists() and (native/'100').read_bytes() == b'original-1'
    assert (native/'200').read_bytes() == b'new donor progress'

    reset_saves()
    assert 'Could not prepare the donor save' in run('stage', 'slot-changed-during-copy', status=1)
    assert b'saves\t2\n' in journal.read_bytes() and all_started in journal.read_bytes()
    assert (native/'100').read_bytes() == b'before-play-1' and (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 2).read_bytes() == b'newer-play-2!'
    run('recover', 'never-write-second')
    assert not journal.exists() and (native/'100').read_bytes() == b'original-1'
    assert profile(slot, 2).read_bytes() == b'newer-play-2!'

    reset_saves()
    run('stage', 'commit-error', status=1)
    assert b'saves\t2\n' in journal.read_bytes() and all_started in journal.read_bytes()
    write(native/'200', b'new progress in a possibly displaced profile')
    assert 'system save changed during preparation' in run('recover', status=1)
    assert returned(1).is_file() and not returned(2).exists() and journal.exists()
    assert (native/'100').read_bytes() == b'original-1'
    assert (native/'200').read_bytes() == b'new progress in a possibly displaced profile'
    write(native/'100', b'progress made after rollback of the first profile')
    write(native/'200', b'original-2')
    run('recover', 'never-write-first')
    assert not journal.exists() and (native/'100').read_bytes() == b'progress made after rollback of the first profile'

    reset_saves()
    missing_profile = profile(slot, 2)
    missing_profile.unlink()
    missing_profile.parent.rmdir()
    run('stage')
    assert (native/'200').read_bytes() == b''
    write(journal, new_phase(journal.read_bytes(), 2))
    write(profile(slot, 1), b'updated slot after preparation')
    run('recover')
    assert not journal.exists() and (native/'100').read_bytes() == b'original-1' and (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 1).read_bytes() == b'updated slot after preparation' and not missing_profile.parent.exists()

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 1))
    write(roster, legacy)
    run('recover', 'missing', status=1)
    assert journal.exists() and profile(slot, 1).read_bytes() == b'before-play-1'
    run('recover', 'metadata-error')
    assert not journal.exists()
    assert (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 2))
    write(roster, legacy_exact)
    assert 'recovery remains pending' in run('recover', 'recreated', status=1)
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 0))
    roster.unlink()
    run('recover')
    assert not journal.exists()
    assert (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 3))
    write(roster, legacy_checked)
    run('recover', 'commit-error', status=1)
    assert received(1).read_bytes() == b'' and (native/'100').read_bytes() == b'original-1'
    assert profile(slot, 1).read_bytes() == b'after-play-1'
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
    assert profile(slot, 1).read_bytes() == b'after-play-1'

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 4))
    write(roster, legacy_verified)
    run('recover', 'cut-after-native-commit', status=84)
    assert (native/'100').read_bytes() == b'original-1' and not returned(1).exists()
    assert profile(slot, 1).read_bytes() == b'after-play-1'
    run('recover', 'never-write-first')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
    assert not returned(1).exists() and not returned(2).exists()

    reset_saves()
    after_play()
    write(journal, older_journal(journal.read_bytes(), 5))
    write(roster, legacy_returned)
    run('recover', 'commit-error', status=1)
    assert returned(1).exists() and not returned(2).exists()
    write(native/'100', b'new progress with an older return receipt')
    run('recover', 'never-write-first')
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
    assert (native/'100').read_bytes() == b'new progress with an older return receipt'

    reset_saves()
    assert run('lookup').strip() == str(data)
    after_play('unicode-original')
    hidden = profile(backups, 2).with_name('進行.dat')
    empty = hidden.parent/'empty'
    assert empty.is_dir()
    history = journal.read_bytes()
    future = 'iz2s/modules/nx2-brerun' if layout.startswith('switch') else 'switch/nx2-brerun'
    other_data = Path('sdmc:')/future/'contents'/data.name
    unrelated = card/other_data/'saves/slot-1'/account(2)/'progress'
    write(unrelated, b'other installation progress')
    if future.startswith('iz2s'):
        write(card/'sdmc:/iz2s/iz2sciv-sd-manifest.json', b'{"format":"iz2sciv.sd.v1"}')
    assert run('lookup').strip() == str(other_data)
    assert 'system saves were left in place' in run('recover', 'card-full', status=1)
    assert journal.read_bytes() == history and (native/'200').read_bytes() == b'after-play-2'
    assert (native/'100').read_bytes() == b'after-play-1'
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

    assert 'donor save restoration incomplete' in run('recover', 'backup-changed-during-copy', status=1)
    assert backup.read_bytes() == b'corrupt--2'
    assert journal.read_bytes() == new_phase(history, 3)
    assert (native/'200').read_bytes() == b'after-play-2'
    assert (native/'100').read_bytes() == b'original-1' and profile(slot, 2).read_bytes() == b'after-play-2'
    backup.write_bytes(original)
    run('recover')
    assert not journal.exists() and (native/'200').read_bytes() == original
    assert profile(slot, 2).read_bytes() == b'after-play-2'

    reset_saves()
    hidden = unicode_profile(slot, 2)
    assert 'Could not verify the profile' in run('stage', 'short-card-list', status=1)
    assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
    assert hidden.read_bytes() == b'before-play-2'
    assert (native/'100').read_bytes() == b'original-1'
    assert hidden.read_bytes() == b'before-play-2' and unrelated.read_bytes() == b'other installation progress'
    hidden.rename(profile(slot, 2))

    for fault, detail in (
            ('restore-clean-failure', 'system save preparation failed, result 0x00001001'),
            ('restore-create-failure', 'create system file failed, result 0x00001002'),
            ('restore-open-failure', 'open system file failed, result 0x00001003'),
            ('restore-write-failure', 'system write failed, result 0x00001004, offset 0, chunk 10, size 10'),
            ('commit-error', 'system save commit failed, result 0x00000001')):
        reset_saves()
        after_play()
        message = run('recover', fault, status=1)
        assert detail in message and 'restoration incomplete (1 error)' in message, message
        assert b'saves\t3\n' in journal.read_bytes() and received(2).is_file() and not returned(2).exists()
        assert (native/'200').read_bytes() == b'after-play-2'
        assert profile(backups, 2).read_bytes() == b'original-2'
        assert profile(slot, 2).read_bytes() == b'after-play-2'
        run('recover', 'never-write-first')
        assert not journal.exists() and (native/'200').read_bytes() == b'original-2'

    for fault in ('short-native-list', 'native-read-error', 'file-fsync-error', 'marker-fsync-error',
                  'cut-before-marker-fsync', 'corrupt-export', 'phase-fsync-error', 'corrupt-phase', 'changed-home', 'journal-read-error',
                  'sd-commit-error', 'cut-before-sd-commit'):
        reset_saves()
        after_play()
        history = journal.read_bytes()
        run('recover', fault, status=84 if fault.startswith('cut-') else 1)
        if fault in ('sd-commit-error', 'cut-before-sd-commit'):
            history = new_phase(history, 3)
        assert journal.read_bytes() == history
        assert all((native/str(index * 100)).read_bytes() == f'after-play-{index}'.encode() for index in (1, 2))
        if fault not in ('phase-fsync-error', 'corrupt-phase', 'changed-home', 'journal-read-error', 'sd-commit-error', 'cut-before-sd-commit'):
            assert not received(2).exists() and profile(slot, 2).read_bytes() == b'before-play-2'
        run('recover')
        assert not journal.exists() and unrelated.read_bytes() == b'other installation progress'
        for index in (1, 2):
            assert profile(slot, index).read_bytes() == f'after-play-{index}'.encode()
            assert previous(index).read_bytes() == f'before-play-{index}'.encode()
            assert (native/str(index * 100)).read_bytes() == f'original-{index}'.encode()

    for fault in ('cut-after-previous', 'cut-after-publication', 'cut-after-native-commit'):
        reset_saves()
        after_play()
        history = journal.read_bytes()
        run('recover', fault, status=84)
        assert previous(1).read_bytes() == b'before-play-1'
        assert received(1).read_bytes().startswith(b'BREXPT1\0')
        if fault == 'cut-after-native-commit':
            history = new_phase(history, 3)
            assert (native/'100').read_bytes() == b'original-1'
            assert (native/'200').read_bytes() == b'after-play-2'
            receipt = received(1)
            trusted = receipt.read_bytes()
            for wrong in (None, b'', received(2).read_bytes()):
                if wrong is None:
                    receipt.unlink()
                else:
                    write(receipt, wrong)
                stable = save_signatures()
                assert 'system saves were left in place' in run('recover', status=1)
                assert journal.read_bytes() == history and save_signatures() == stable
            write(receipt, trusted)
            published_file = profile(slot, 1)
            trusted = published_file.read_bytes()
            for wrong in (None, b'!' + trusted[1:]):
                if wrong is None:
                    published_file.unlink()
                else:
                    write(published_file, wrong)
                stable = save_signatures()
                assert 'system saves were left in place' in run('recover', status=1)
                assert journal.read_bytes() == history and save_signatures() == stable
            write(published_file, trusted)
            # A duplicate phase cannot make a partially restored transaction
            # enter capture again.
            write(journal, history + b'saves\t1\n')
            run('recover', status=1)
            assert (native/'100').read_bytes() == b'original-1' and published_file.read_bytes() == trusted
            write(journal, history)
            assert not returned(1).exists()
            write(native/'100', b'new donor progress before the return receipt')
            changed = save_signatures()
            assert 'system save changed after export' in run('recover', status=1)
            assert journal.read_bytes() == history and save_signatures() == changed
            write(native/'100', b'original-1')
        else:
            assert (native/'100').read_bytes() == b'after-play-1'
            assert (native/'200').read_bytes() == b'after-play-2'
            if fault == 'cut-after-publication':
                assert profile(slot, 1).read_bytes() == b'after-play-1'
                received(1).unlink()  # No native write has started, so the exact copy may be proved again.
            else:
                assert not profile(slot, 1).exists()
        assert journal.read_bytes() == history
        run('recover', 'never-write-first' if fault == 'cut-after-native-commit' else 'none')
        assert not journal.exists() and unrelated.read_bytes() == b'other installation progress'
        assert profile(slot, 1).read_bytes() == b'after-play-1' and previous(1).read_bytes() == b'before-play-1'
        assert (native/'100').read_bytes() == b'original-1' and (native/'200').read_bytes() == b'original-2'

    for fault in ('return-fsync-error', 'cut-before-return-fsync', 'return-sd-commit-error', 'live-read-error'):
        reset_saves()
        after_play()
        history = new_phase(journal.read_bytes(), 3)
        run('recover', fault, status=84 if fault.startswith('cut-') else 1)
        assert journal.read_bytes() == history
        assert (native/'100').read_bytes() == b'original-1' and (native/'200').read_bytes() == b'after-play-2'
        assert profile(slot, 1).read_bytes() == b'after-play-1' and previous(1).read_bytes() == b'before-play-1'
        if fault == 'live-read-error':
            assert returned(1).exists()
        elif fault == 'return-sd-commit-error':
            returned(1).unlink()  # A failed SD commit may leave only the earlier journal on disk.
        else:
            assert not returned(1).exists()
        run('recover', 'never-write-first')
        assert not journal.exists() and (native/'200').read_bytes() == b'original-2'
        assert returned(1).exists() and returned(2).exists()

    reset_saves()
    after_play()
    write(native/'200', b'')
    run('recover', 'empty-guest')
    assert not journal.exists()
    assert profile(slot, 2).parent.is_dir() and not list(profile(slot, 2).parent.iterdir())
    assert previous(2).read_bytes() == b'before-play-2'
    assert (native/'200').read_bytes() == b'original-2'


def check_baseline(exe, temp, layout):
    account = lambda i: f'{i:032x}'
    for fault in ('none', 'baseline-enumeration-error', 'change-on-read-open', 'native-read-error',
                  'baseline-card-full', 'baseline-readback-tamper', 'baseline-commit-error',
                  'baseline-cut-after-first-commit', 'baseline-final-commit-error',
                  'baseline-occupied-target'):
        card = temp / (layout.replace('/', '-') + '-baseline-' + fault)
        native = card / 'native'
        top = card / 'sdmc:/nx2/.donor-saves/0100000000001000'
        original = top / 'original-v1'
        native.mkdir(parents=True)
        top.mkdir(parents=True)
        (native/'100').write_bytes(b'original-1')
        (native/'200').write_bytes(b'original-2')
        # A previous release may have put root-level profile copies here.
        legacy = top/account(1)/'progress'
        legacy.parent.mkdir()
        legacy.write_bytes(b'old separate backup')
        current = top/'current'/account(2)/'progress'
        current.parent.mkdir(parents=True)
        current.write_bytes(b'active recovery backup')

        def run(case, code=0):
            p = subprocess.run([exe, 'baseline', 'unused', case], cwd=card, capture_output=True, text=True)
            assert p.returncode == code, (layout, fault, case, p.returncode, p.stdout, p.stderr)
            return p.stdout + p.stderr

        run(fault, 84 if fault == 'baseline-cut-after-first-commit' else 1 if fault != 'none' else 0)
        assert legacy.read_bytes() == b'old separate backup'
        assert current.read_bytes() == b'active recovery backup'
        assert (native/'100').read_bytes() == b'original-1' and (native/'200').read_bytes() == b'original-2'
        if fault == 'baseline-occupied-target':
            assert original.is_dir() and not list(original.iterdir())
            run('none', 1)  # A foreign occupied destination is never replaced.
            original.rmdir()
        elif fault in ('baseline-final-commit-error', 'none'):
            assert (original/'users').is_file()
        else:
            assert not original.exists(), fault
        run('none')
        assert legacy.read_bytes() == b'old separate backup'
        assert current.read_bytes() == b'active recovery backup'
        assert (original/account(1)/'progress').read_bytes() == b'original-1'
        assert (original/account(2)/'progress').read_bytes() == b'original-2'
        assert (original/'users').is_file()
        before = (original/'users').read_bytes()
        staged = sorted(top.glob('.original-v1.pending-*'))
        (native/'200').write_bytes(b'new donor progress')
        run('none')
        assert (original/'users').read_bytes() == before and sorted(top.glob('.original-v1.pending-*')) == staged
        assert (original/account(2)/'progress').read_bytes() == b'original-2'
        (original/account(2)/'progress').write_bytes(b'corrupt--2')
        assert 'could not be verified' in run('none', 1)
        assert (original/account(2)/'progress').read_bytes() == b'corrupt--2'
        assert current.read_bytes() == b'active recovery backup'


with tempfile.TemporaryDirectory(prefix='brerun-native-saves-') as name:
    temp = Path(name)
    executable = compile_harness(temp)
    layouts = sys.argv[1:] or ['switch/nx2-brerun', 'iz2s/modules/nx2-brerun']
    for layout in layouts:
        check(executable, temp, layout)
        check_baseline(executable, temp, layout)
print('Donor saves: verified one-time baseline, interrupted copies, occupied targets, legacy backup preservation, exchange and recovery passed in both layouts.')
