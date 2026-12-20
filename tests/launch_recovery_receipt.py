"""Validate launch-specific recovery receipts on real disposable SD directories."""
import os
from pathlib import Path
import subprocess
import zlib


def check_launch_receipts(tmp, exe, synthetic):
    game='contents/0100000000010000'
    kaihen=Path('sdmc:/switch/nx2-brerun-test')/game
    iz2s=Path('sdmc:/iz2s/modules/nx2-brerun')/game
    home=Path('sdmc:/guest')
    state=Path('sdmc:/switch/nx2-brerun/.layered')
    title=Path('sdmc:/kaihen/contents/0000000000001000')
    record='last-layered-launch.txt'
    receipt='last-layered-recovery.txt'
    for mode in ('return','rollback','interrupted-rollback','audit-warning','rollback-warning','newer',
                 'legacy','duplicate','bad-field','wrong-donor','wrong-program','wrong-install','malformed',
                 'receipt-write-error','interrupted-write','bad-receipt','replay'):
        data,other=(iz2s,kaihen) if mode in ('return','rollback-warning','newer','wrong-install') else (kaihen,iz2s)
        card=tmp/('receipt-'+mode)
        card.mkdir()
        def put(path,contents):
            file=card/path
            file.parent.mkdir(parents=True,exist_ok=True)
            file.write_bytes(contents)
        def run(action,root=data,rc=0,**env):
            result=subprocess.run([exe,action,str(home),str(root)],cwd=card,capture_output=True,text=True,
                                  env={**os.environ,'OLD':'1','NONCE':'cafe',**env})
            assert result.returncode==rc,(mode,action,result.stdout,result.stderr)
            return result.stdout.strip()
        def phase(expected,root=data):
            observed=run('receipt',root)
            assert int(observed.splitlines()[0])==expected,(mode,expected,observed)
            return observed
        put(home/'exefs/main',b'guest')
        put(home/'romfs.bin',synthetic({'a':b'data'}))
        put(title/'donor',b'original')
        put(data/'saves/slot-1/user/slot',b'progress')
        (card/other).mkdir(parents=True)
        run('report',UNRESOLVED='1')
        phase(1)
        run('stage')
        phase(2)
        original=(card/state).read_bytes()
        binding=next(line for line in original.splitlines(keepends=True) if line.startswith(b'report_v1\t'))
        assert b'000000000000cafe' in binding
        run('report')
        phase(2)
        if mode in ('return','rollback','audit-warning','rollback-warning','replay'):
            run('restore',**({'ROLLBACK':'1'} if 'rollback' in mode else {}),
                **({'WARN':'1'} if 'warning' in mode else {}))
            expected={'return':7,'rollback':8,'audit-warning':9,'rollback-warning':10,'replay':7}[mode]
            note=phase(expected)
            if 'warning' in mode:
                assert 'Save audit unavailable.' in note
                run('receipt',EXPORT='1')
                exported=next((card/'exports').iterdir()).read_text()
                assert note.splitlines()[1] in exported and 'Save audit unavailable.' in exported
            if mode=='replay':
                put(state,original)
                run('restore')
                phase(expected)
        elif mode=='interrupted-rollback':
            put(home/'exefs/main',b'foreign')
            run('restore',rc=1,ROLLBACK='1')
            note=phase(6)
            assert 'Returning the game files' in note and (card/state).exists()
            (card/home/'exefs/main').unlink()
            (card/home/'exefs').rmdir()
            run('restore')
            phase(8)
        elif mode=='newer':
            run('report',NONCE='caff')
            phase(1)
            run('restore')
            phase(1)
        elif mode in ('legacy','duplicate','bad-field','wrong-donor','wrong-program'):
            replacement={'legacy':b'', 'duplicate':binding+binding,'bad-field':binding.replace(b'cafe',b'caXX'),
                         'wrong-donor':binding.replace(b' 0000000000001000 ',b' 0000000000004000 '),
                         'wrong-program':binding[:-17]+b'0000000000004000\n'}[mode]
            put(state,original.replace(binding,replacement))
            run('restore')
            phase(2)  # The old staged receipt has no verified conclusion.
        elif mode=='malformed':
            put(state,original.replace(b'kept\t1\n',b'kept\t99\n'))
            run('restore',rc=1)
            phase(2)
            put(state,original)
            run('restore')
            phase(7)
        elif mode=='wrong-install':
            put(other/record,(card/data/record).read_bytes())
            put(other/receipt,(card/data/receipt).read_bytes())
            phase(1,other)
            changed=original.replace(str(data).encode(),str(other).encode())
            assert changed!=original
            put(state,changed)
            run('restore',rc=1)
            assert (card/state).read_bytes()==changed
            phase(2)
            phase(1,other)
            # Even a complete journal from the other layout cannot certify
            # this install's launch. Seal the file-only case independently.
            crc=next(line for line in changed.splitlines(True) if line.startswith(b'record_crc32\t'))
            assert changed.endswith(b'saves\t0\n')
            payload=changed.replace(crc,b'').replace(binding,b'')
            put(state,changed.replace(crc,f'record_crc32\t{zlib.crc32(payload):08x}\n'.encode()))
            run('restore')
            phase(2)
            phase(1,other)
        elif mode=='receipt-write-error':
            (card/data/(receipt+'.tmp')).mkdir()
            run('restore')
            phase(2)
        elif mode=='interrupted-write':
            (card/data/receipt).rename(card/data/(receipt+'.previous'))
            put(data/(receipt+'.tmp'),b'incomplete')
            phase(2)
            run('restore')
            phase(7)
        elif mode=='bad-receipt':
            run('restore')
            raw=(card/data/receipt).read_bytes()
            put(data/receipt,raw[:-1])
            phase(1)
            put(data/receipt,raw+b'forged\n')
            phase(1)
            put(data/receipt,raw.replace(b'Donor 0000000000001000',b'Donor 0000000000004000'))
            phase(1)
        assert not (card/state).exists(),mode
        assert (card/title/'donor').read_bytes()==b'original',mode
        assert (card/data/'saves/slot-1/user/slot').read_bytes()==b'progress',mode
    print('17 recovery receipt scenarios passed on a disposable SD tree with the actual journal and donor restoration.')
