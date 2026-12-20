"""Upgrade only a disposable standard installation. Never use a mounted device."""
from pathlib import Path
import hashlib, os, subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
from update_fixture import fake
def sums(data,name):
    return hashlib.sha256(data).hexdigest().encode()+b'  '+name.encode()+b'\n'
with tempfile.TemporaryDirectory() as work:
    root=Path(work)
    exe=root/'update'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-sanitize-recover=all','-fsanitize=address,undefined',
                    '-no-pie','-Wall','-Wextra','-Werror','-DIZ_NUP_VERSION="1.1-55"','-Isrc','tests/app_update.c',
                    '-lcrypto','-o',exe],cwd=repo,check=True)
    old=fake('1.1-55')
    new=fake('1.1-56')
    def trial(fault,version='1.1-56',data=new,adjust=None,original=old):
        with tempfile.TemporaryDirectory(dir=root) as folder:
            cwd=Path(folder)
            app=cwd/'sdmc:/switch/nx2-brerun'
            update=app/'updates'
            update.mkdir(parents=True)
            active=app/'nx2-brerun.nro'
            backup=app/'nx2-brerun.nro.previous-1.1-55'
            active.write_bytes(original)
            saved=app/'contents/ABC/saves/slot-1/data'
            saved.parent.mkdir(parents=True)
            saved.write_bytes(b'progress')
            source=update/f'nx2-brerun-v{version}.nro'
            source.write_bytes(data)
            manifest=update/'SHA256SUMS'
            manifest.write_bytes(sums(data,source.name)+sums(b'zip','bundle.zip'))
            if adjust: adjust(app,source,manifest)
            prior=backup.read_bytes() if backup.exists() else None
            def stages():
                return {p.name:p.read_bytes() for p in app.glob('nx2-brerun.nro.installing-*')}
            expected=stages()
            # A stale complete copy after each failed install exhausts the 16
            # stage names. Repeat in one folder, then prove installation can retry.
            repeat=fault in ('backup-fail','install-fail','lost-commit')
            for _ in range(17 if repeat else 1):
                proc=subprocess.run([exe,fault],cwd=cwd,capture_output=True,timeout=20)
                if repeat:
                    assert proc.returncode==0 and active.read_bytes()==original and stages()==expected,fault
            assert proc.returncode=={'power':77,'power2':78}.get(fault,0),(fault,proc.stdout,proc.stderr)
            assert saved.read_bytes()==b'progress'
            if fault=='power':
                assert not active.exists() and backup.read_bytes()==original
                backup.rename(active)
            if fault in ('ok','power2'):
                assert active.read_bytes()==data and backup.read_bytes()==original
            else:
                assert active.read_bytes()==original
                assert (backup.read_bytes() if backup.exists() else None)==prior
            if fault!='source': assert source.read_bytes()==data
            if fault=='journal-after': assert (app/'.layered').exists()
            if fault in ('damage','lost-commit2'):
                expected['nx2-brerun.nro.installing-0']=data[:128] if fault=='damage' else data
            if fault=='stage-replaced': expected['nx2-brerun.nro.installing-0']=b'external'
            if fault!='power': assert stages()==expected,fault
            if repeat:
                subprocess.run([exe,'ok'],cwd=cwd,capture_output=True,timeout=20,check=True)
                assert active.read_bytes()==data and backup.read_bytes()==original
                assert stages()==expected and saved.read_bytes()==b'progress'
    for case in ('ok','backup-fail','install-fail','lost-commit','lost-commit2','damage','journal-after',
                 'source','changed','cancel','full','sync','power','power2'):
        trial(case)
    for version in ('1.1-55','1.1-02','1.1','1.0.1','1.1-58','1.23.4.5'):
        trial('refuse',version)
    for off in (4,16,24,0x28,0xf0,0x62000,0x62010,0x62020,-0x4000,-0x3e00,-0xfa0):
        bad=bytearray(new)
        bad[off]^=1
        trial('refuse',data=bad)
    for stale in ('.layered','.layered.previous','.brerun-file-return','.brerun-romfs-parts','nx2-brerun.nro.previous-1.1-55',
                  '../../nx2-flow/.layered','../../nx2-brerun/.layered-language','../nx2-brerun-test/.layered'):
        def plant(app,f,m):
            (app/stale).parent.mkdir(parents=True,exist_ok=True)
            (app/stale).write_bytes(b'keep')
        trial('refuse',adjust=plant)
    for record in (b'',b'0'*8193,sums(new,'../outside.nro'),sums(new,'nx2-brerun-v1.1-56.nro')*2,
                   sums(new,'nx2-brerun-v1.1-56.nro')+b'\0',sums(b'wrong','nx2-brerun-v1.1-56.nro')):
        trial('refuse',adjust=lambda a,f,m:m.write_bytes(record))
    def link(app,source,manifest):
        source.rename(app/'example')
        source.symlink_to(app/'example')
    trial('refuse',adjust=link)
    def collision(app,source,manifest):
        (app/'nx2-brerun.nro.installing-0').write_bytes(b'do not replace')
    trial('ok',adjust=collision)
    trial('install-fail',adjust=collision)
    trial('stage-replaced')
    print('PASS 17 consecutive failed installs per rename case, retry, occupied and externally changed stage')
    print('PASS local updates, version and NRO structure checks, changed files, space, sync, 8 recovery/backup conflicts, both rename failures and two process cuts')
    if os.getenv('BR_REAL_UPDATE_SERIES'):
        base=Path(os.environ['BR_REAL_UPDATE_SERIES'])
        def build(n): return (base/f'1.1-{n}/nx2-brerun-v1.1-{n}.nro').read_bytes()
        trial('ok',data=build(56),original=build(55))
        print('PASS full 1.1-55 to 1.1-56 NRO, original package, installed file and retained backup byte comparison')
