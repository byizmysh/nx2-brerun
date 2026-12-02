"""Use the real restore worker, immutable launch report, receipt and profile copy."""
import os
from pathlib import Path
import subprocess


def check_return_snapshot_offer(tmp, exe, synthetic):
    game='nsz-0100000000010000-layeredfs'
    kaihen=Path('sdmc:/switch/nx2-brerun-test')/game
    iz2s=Path('sdmc:/iz2s/modules/nx2-brerun')/game
    modes=('kaihen','iz2s','ten','declined','nondirect','rollback','warning','wrong','old','copied','empty','retry',
           'bare-kaihen','bare-iz2s')
    for mode in modes:
        card=tmp/('post-'+mode)
        card.mkdir()
        data,other=(iz2s,kaihen) if mode in ('iz2s','copied','bare-iz2s') else (kaihen,iz2s)
        slot='9' if mode=='kaihen' else '10' if mode=='ten' else '1'
        bare=mode.startswith('bare-')
        leaf='save-lfs' if bare else 'save-lfs-'+slot
        def put(path,contents):
            file=card/path
            file.parent.mkdir(parents=True,exist_ok=True)
            file.write_bytes(contents)
        home=Path('sdmc:/guest')
        donor=Path('sdmc:/kaihen/contents/0000000000001000')
        def run(action,root=data,**env):
            context={'OLD':'1','SLOT':slot,'NONCE':'cdef'}
            if bare: context['BARE_SLOT']='1'
            if mode!='nondirect': context['DIRECT']='1'
            if mode!='declined': context['HANDOFF']='1'
            proc=subprocess.run([exe,action,str(home),str(root)],cwd=card,capture_output=True,text=True,
                                env={**os.environ,**context,**env})
            assert not proc.returncode,(mode,action,proc.stderr)
            return proc.stdout
        put(home/'exefs/main',b'guest')
        put(home/'romfs.bin',synthetic({'orig':b'x'}))
        put(donor/'original',b'donor')
        live=data/leaf
        (card/live).mkdir(parents=True)
        uid='12345678123456781234567812345678'
        if mode!='empty': put(live/uid/'progress',b'after playing')
        (card/other).mkdir(parents=True)
        put(data/'save-lfs-2'/uid/'progress',b'other slot')
        backups=card/data/(leaf+'.backups')
        def dirs():
            return [x for x in backups.glob('return-*-000') if x.is_dir()]
        run('report',UNRESOLVED='1')
        run('stage')
        run('report',**({'SLOT':'2'} if mode=='wrong' else {}))
        assert 'offer 0' in run('receipt',OFFER='1') and not dirs()
        out=run('restore',**({'ROLLBACK':'1'} if mode=='rollback' else {'WARN':'1'} if mode=='warning' else {}))
        if mode in ('ten','declined','nondirect','rollback','warning','wrong'):
            assert 'foreground offer 0' in out and 'offer 0' in run('receipt',OFFER='1')
            assert not dirs()
            continue
        assert 'foreground offer 1 slot '+slot in out,mode
        assert not dirs()
        report=data/'last-layered-launch.txt'
        receipt=data/'last-layered-recovery.txt'
        if mode=='old':
            r=(card/receipt).read_text().replace('BreRun recovery 2','BreRun recovery 1').replace('Direct slot 1\n','')
            put(receipt,r.encode())
            assert 'offer 0' in run('receipt',OFFER='1') and not dirs()
            continue
        if mode=='copied':
            put(other/report.name,(card/report).read_bytes())
            put(other/receipt.name,(card/receipt).read_bytes())
            assert 'offer 0' in run('receipt',other,OFFER='1',CONFIRM='1') and not dirs()
            continue
        if bare:
            original=(card/report).read_bytes()
            assert b'Requested slot: save-lfs\n' in original
            assert b'BreRun recovery 3\n' in (card/receipt).read_bytes()
            put(report,original.replace(b'Requested slot: save-lfs\n',b'Requested slot: save-lfs-1\n'))
            assert 'offer 0' in run('receipt',OFFER='1',CONFIRM='1') and not dirs()
            put(report,original)
            # A later numbered folder changes the active route, not this completed session.
            put(data/'save-lfs-1'/uid/'progress',b'numbered slot')
        assert 'no longer matches' in run('receipt',OFFER='1',CONFIRM='1',WRONG_NONCE='1') and not dirs()
        assert 'no longer matches' in run('receipt',OFFER='1',CONFIRM='1',WRONG_SLOT='1') and not dirs()
        if mode=='retry':
            backups.write_bytes(b'foreign file')
            assert 'Could not verify or publish' in run('receipt',OFFER='1',CONFIRM='1') and not dirs()
            assert backups.read_bytes()==b'foreign file'
            backups.unlink()
        output=run('receipt',OFFER='1',CONFIRM='1')
        if mode=='empty':
            assert 'no profile save files' in output and not dirs()
            continue
        assert 'verified copy' in output and len(dirs())==1
        assert (dirs()[0]/uid/'progress').read_bytes()==b'after playing'
        assert (card/data/'save-lfs-2'/uid/'progress').read_bytes()==b'other slot'
        if bare:
            assert (card/data/'save-lfs-1'/uid/'progress').read_bytes()==b'numbered slot'
            assert not (card/data/'save-lfs-1.backups').exists()
        put(live/uid/'progress',b'later')
        assert 'verified copy' in run('receipt',OFFER='1',CONFIRM='1') and len(dirs())==1
        assert (dirs()[0]/uid/'progress').read_bytes()==b'after playing'
    print(f'{len(modes)} post-session offer scenarios passed, including exact bare/numbered slot matching across both layouts.')
