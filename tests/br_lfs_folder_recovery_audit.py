"""Use the public recovery entry point and stop after real filesystem mutations."""
import os
from pathlib import Path
import subprocess
import zlib


def audit_folder_recovery(work, exe, synthetic):
    sd = Path('sdmc:')
    home = sd/'guest'
    donor = sd/'kaihen/contents/0000000000001000'
    parked = donor.with_name(donor.name+'.kept')
    journal = sd/'switch/nx2-brerun/.layered'
    previous = journal.with_name(journal.name+'.previous')
    original = b'donor original mod'
    guest = b'guest original code'
    image = synthetic({'payload': b'guest game data'})

    def put(card, path, data):
        file = card/path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)

    def run(card, action, app_data, expected=0, **env):
        call = subprocess.run([exe, action, str(home), str(app_data)], cwd=card, capture_output=True, text=True,
                              env={**os.environ, 'OLD':'1', 'SLOT':'1', 'NONCE':'cdef', 'DIRECT':'1',
                                   'HANDOFF':'1', 'PUBLIC_RECOVERY':'1', **env})
        assert call.returncode == expected, (action, card.name, env, call.returncode, call.stdout, call.stderr)
        return call.stdout + call.stderr

    def modern_finished(card):
        assert (card/home/'exefs/main').read_bytes() == guest
        assert (card/home/'romfs.bin').read_bytes() == image
        assert (card/donor/'romfs/donor-mod').read_bytes() == original
        assert not (card/parked).exists()
        assert not (card/donor/'exefs').exists()

    for layout in ('switch/nx2-brerun-test', 'iz2s/modules/nx2-brerun'):
        app_data = sd/layout/'contents/0100000000010000'
        role = layout.split('/')[0]
        for mode in ('donor-returned', 'receipt-completed', 'finish-commit', 'previous-cleared', 'journal-cleared'):
            card = work/f'audit-{role}-{mode}'
            put(card, donor/'romfs/donor-mod', original)
            put(card, home/'exefs/main', guest)
            put(card, home/'romfs.bin', image)
            put(card, app_data/'saves/slot-1/12345678123456781234567812345678/save', b'guest progress')
            run(card,'stage',app_data)
            run(card,'report',app_data)
            assert (card/parked/'romfs/donor-mod').read_bytes() == original
            assert not (card/home/'exefs/main').exists()
            receipt = card/app_data/'last-layered-recovery.txt'
            if mode == 'donor-returned':
                # The public entry point must not guess where a damaged journal
                # meant to return files or remove the donor's original folder.
                active = card/journal
                intact = active.read_bytes()
                def inventory():
                    # The recovery log is written even when validation stops the operation.
                    return {p.relative_to(card):p.read_bytes() for p in card.rglob('*')
                            if p.is_file() and p != card/sd/'switch/nx2-brerun/layered-restore.txt'}
                before = inventory()
                for damaged in (intact.replace(b'kept\t1\n', b'kept\t1\nkept\t0\n'),
                                intact.replace(b'home\tsdmc:/guest', b'home\tsdmc:/xuest'),
                                intact.replace(b'kept\t1\n', b'kept\t0\n'),
                                intact.replace(b'folder\t0000000000001000', b'folder\t0000000000002000'),
                                intact+b'late\t1\n',
                                intact.replace(b'romfs_dir\t0\n', b''),
                                intact.replace(b'folder\t0000000000001000', b'folder\t0000000000001000?'),
                                intact.replace(b'slot\t', b'slot\t' + b'x'*270)):
                    assert damaged != intact
                    active.write_bytes(damaged)
                    assert 'journal could not be read' in run(card,'restore',app_data,1)
                    assert active.read_bytes()==damaged
                    assert inventory() == {**before, journal:damaged}
                active.write_bytes(intact)
                # A temporary disappearance must not be reported as a successful return.
                hidden=active.with_name('.layered.hidden')
                run(card,'restore',app_data,1,LOSE_JOURNAL='1')
                assert hidden.read_bytes()==intact and not active.exists()
                hidden.rename(active)
                assert inventory()==before
                # When a previous record exists, losing the active one still
                # must not silently change the record under the return operation.
                put(card,previous,intact)
                run(card,'restore',app_data,1,LOSE_JOURNAL='1')
                assert hidden.read_bytes()==intact and not active.exists()
                hidden.rename(active)
                assert inventory()=={**before,previous:intact}
                (card/previous).unlink()
                # A claim from another launcher also blocks the return.
                foreign=sd/'nx2-flow/.layered'
                (card/foreign).parent.mkdir(exist_ok=True)
                assert 'Two recovery records' in run(card,'restore',app_data,1,EXTERNAL_APPEARS='1')
                assert inventory()=={**before,foreign:b'other'}
                (card/foreign).unlink()
                # A valid new selection can never inherit a previous session's approval.
                staged=active.with_name('.layered.next')
                changed=intact.replace(b'/saves/slot-1\n',b'/saves/slot-2\n')
                assert changed!=intact and changed.endswith(b'saves\t0\n')
                check=next(line for line in changed.splitlines(True) if line.startswith(b'record_crc32\t'))
                payload=b''.join(line for line in changed.splitlines(True)
                                 if not line.startswith((b'record_crc32\t',b'report_v1\t')))
                changed=changed.replace(check,f'record_crc32\t{zlib.crc32(payload):08x}\n'.encode())
                staged.write_bytes(changed)
                run(card,'restore',app_data,1,REPLACE_JOURNAL='1')
                assert inventory()=={**before,journal:changed}
                active.write_bytes(intact)
                run(card,'restore',app_data,1,CUT='donor-return-denied')
                assert (card/parked/'romfs/donor-mod').read_bytes() == original
                assert not (card/donor).exists()
                assert b'\nincomplete\n' in receipt.read_bytes()
                assert 'offer 0' in run(card,'receipt',app_data,OFFER='1')
            if mode == 'previous-cleared':
                run(card,'restore',app_data,91,CUT='journal-replaced')
                assert (card/previous).is_file()
                assert b'content_restored\t1\n' in (card/journal).read_bytes()
                assert b'content_restored\t1\n' not in (card/previous).read_bytes()
                run(card,'restore',app_data,1,CUT='previous-remove-denied')
                modern_finished(card)
                assert (card/journal).exists() and (card/previous).is_file()
            if mode == 'finish-commit':
                run(card,'restore',app_data,1,CUT='finish-commit-denied')
                modern_finished(card)
                assert (card/journal).is_file() and b'\nrestored\n' in receipt.read_bytes()
            cuts = {'donor-returned':90, 'receipt-completed':94, 'finish-commit':95,
                    'previous-cleared':92, 'journal-cleared':93}
            run(card,'restore',app_data,cuts[mode],CUT=mode)
            modern_finished(card)
            assert not (card/previous).exists()
            complete = receipt.read_bytes()
            if mode == 'donor-returned':
                assert b'\nrestoring\n' in complete
                assert 'offer 0' in run(card,'receipt',app_data,OFFER='1')
            else:
                assert b'\nrestored\n' in complete
            if mode == 'journal-cleared':
                assert not (card/journal).exists()
                assert 'foreground offer 0' in run(card,'restore',app_data)
            else:
                assert (card/journal).exists()
                assert 'foreground offer 1 slot 1' in run(card,'restore',app_data)
                assert not (card/journal).exists()
            if mode == 'donor-returned':
                complete = receipt.read_bytes()
                assert b'\nrestored\n' in complete
            assert 'offer 1 slot 1' in run(card,'receipt',app_data,OFFER='1')
            assert 'foreground offer 0' in run(card,'restore',app_data)
            assert 'offer 1 slot 1' in run(card,'receipt',app_data,OFFER='1')
            assert receipt.read_bytes() == complete
            modern_finished(card)
            print(f'{role}: interrupted recovery at {mode} preserved the files, receipt and snapshot offer.')

    for old_root in ('nx2', 'nx2-relink'):
        legacy = sd/old_root/'.layered'
        legacy_home = sd/old_root/'fixture'
        original_record = b'fixture 0000000000001000 1\n'
        donor_file = Path('romfs/donor-mod')
        nested = Path('romfs', *(f'd{i}' for i in range(24))) / 'empty'

        def verify_legacy_files(card, where):
            assert (card/legacy_home/'exefs/main').read_bytes() == guest
            assert (card/legacy_home/'romfs.bin').read_bytes() == image
            assert (card/where/donor_file).read_bytes() == original
            assert (card/where/nested).is_dir()

        for mode, cut, code in (
            ('partial', 'legacy-partial-proof', 96),
            ('prepared', 'legacy-proof-committed', 97),
            ('proof-write', 'legacy-proof-commit-denied', 1),
            ('rename', 'donor-returned', 90),
            ('return-write', 'legacy-rename-commit-denied', 1),
        ):
            card = work/f'audit-{old_root}-{mode}'
            (card/legacy_home).mkdir(parents=True)
            put(card, legacy, original_record)
            put(card, parked/donor_file, original)
            (card/parked/nested).mkdir(parents=True)
            put(card, donor/'exefs/main', guest)
            put(card, donor/'romfs.bin', image)
            run(card, 'restore', legacy_home, code, CUT=cut, EXPECT_LEGACY_PROOF='1')

            location = donor if mode in ('rename', 'return-write') else parked
            other = parked if location == donor else donor
            verify_legacy_files(card, location)
            assert not (card/other).exists()
            note = (card/legacy).read_bytes()
            assert note.startswith(original_record) and b'!BreRun legacy donor return v1 ' in note
            assert note.endswith(b'\n') == (mode != 'partial')
            if mode in ('prepared', 'rename'):
                data = card/location/donor_file
                damaged = b'X' + original[1:]
                data.write_bytes(damaged)
                run(card, 'restore', legacy_home, 1)
                assert (card/legacy).read_bytes() == note and not (card/other).exists()
                assert data.read_bytes() == damaged
                data.write_bytes(original)
                (card/location/nested).rmdir()
                run(card, 'restore', legacy_home, 1)
                assert (card/legacy).read_bytes() == note and not (card/other).exists()
                (card/location/nested).mkdir()
            if mode == 'prepared':
                alien = donor/'exefs/main'
                put(card, alien, b'new unrelated code')
                run(card, 'restore', legacy_home, 1)
                verify_legacy_files(card, parked)
                assert (card/alien).read_bytes() == b'new unrelated code'
                (card/alien).unlink()
                (card/alien.parent).rmdir()
                (card/donor).rmdir()
            if mode == 'rename':
                other_root = 'nx2-relink' if old_root == 'nx2' else 'nx2'
                other_journal = sd/other_root/'.layered'
                other_home = sd/other_root/'fixture'
                put(card, other_journal, note)
                put(card, other_home/'exefs/main', guest)
                put(card, other_home/'romfs.bin', image)
                (card/legacy).unlink()
                run(card, 'restore', other_home, 1)
                assert (card/other_journal).read_bytes() == note
                (card/other_journal).unlink()
                put(card, legacy, note)
            run(card, 'restore', legacy_home, EXPECT_LEGACY_PROOF='1')
            assert not (card/legacy).exists() and not (card/parked).exists()
            verify_legacy_files(card, donor)
            run(card, 'restore', legacy_home)
            verify_legacy_files(card, donor)

        orphan = work/f'audit-{old_root}-orphan'
        put(orphan, legacy, original_record)
        put(orphan, legacy_home/'exefs/main', guest)
        put(orphan, legacy_home/'romfs.bin', image)
        put(orphan, donor/donor_file, original)
        (orphan/donor/nested).mkdir(parents=True)
        run(orphan, 'restore', legacy_home, 1)
        assert (orphan/legacy).read_bytes() == original_record and not (orphan/parked).exists()
        verify_legacy_files(orphan, donor)

        for fields in (b' 0000000000001000 0\n', b' 0000000000001000 0 1\n'):
            card = work/f'audit-{old_root}-fields-{fields.count(b" ")}'
            (card/legacy_home).mkdir(parents=True)
            put(card, legacy, original_record.rstrip() + fields)
            put(card, parked/donor_file, original)
            (card/parked/nested).mkdir(parents=True)
            put(card, donor/'exefs/main', guest)
            put(card, donor/'romfs.bin', image)
            run(card, 'restore', legacy_home)
            verify_legacy_files(card, donor)
            assert not (card/legacy).exists() and not (card/parked).exists()
        print(f'{old_root}: three-field resume passed partial writes, reboots, changed donor trees and orphaned records.')
