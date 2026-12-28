"""Run the read-only console save workflow against a temporary SD with injected faults."""
from pathlib import Path
import tempfile
import subprocess as sp
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='br-home-save-') as name:
    tmp=Path(name)
    exe=tmp/'reader'
    objects=[]
    for stem in ('bridge','modsets'):
        objects.append(tmp/(stem+'.o'))
        sp.run(['g++','-std=gnu++20','-O1','-ffunction-sections','-fdata-sections','-Isrc',
                '-c','src/layered/'+stem+'.cpp','-o',objects[-1]],check=True,cwd=root)
    sp.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer','-no-pie','-Wall','-Werror',
        '-Wno-deprecated-declarations','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-ffunction-sections','-fdata-sections','-Isrc','-Itests/save_audit_host',
        'tests/home_save.c','src/home_save.c','src/save_backup.c','src/save_history.c',
        'src/settings.c','src/save_history_settings.c','-Wl,--gc-sections','-Wl,--wrap=fsync',
        '-Wl,--wrap=statvfs','src/layered/save_slot.c',*objects,'-lstdc++','-lcrypto','-pthread','-o',exe],cwd=root,check=True)
    sp.run([exe],cwd=tmp,timeout=12,check=True)
    assert not list(tmp.rglob('.home-copy-*'))
    interrupted=tmp/'interrupted'
    interrupted.mkdir()
    assert sp.run([exe,'interrupt'],cwd=interrupted,timeout=12).returncode==71
    private,=interrupted.rglob('.home-copy-*')
    keep={p.relative_to(private):p.read_bytes() for p in private.rglob('*') if p.is_file()}
    assert keep and not list(interrupted.rglob('slot-*'))
    sp.run([exe,'resume'],cwd=interrupted,check=True,timeout=12)
    assert keep=={p.relative_to(private):p.read_bytes() for p in private.rglob('*') if p.is_file()}
    external=tmp/'external'
    external.mkdir()
    sp.run([exe,'external'],cwd=external,check=True,timeout=12)
    assert not list(external.rglob('.home-copy-*'))
    batch=tmp/'batch'
    batch.mkdir()
    sp.run([exe,'batch'],cwd=batch,check=True,timeout=12)
    folder=tmp/'folder'
    folder.mkdir()
    sp.run([exe,'folder'],cwd=folder,check=True,timeout=12)
    assert not list(folder.rglob('.home-copy-*'))
    cut=tmp/'folder-cut'
    cut.mkdir()
    assert sp.run([exe,'folder-cut'],cwd=cut,timeout=12).returncode==71
    assert not list(cut.rglob('slot-3'))
    sp.run([exe,'folder-resume'],cwd=cut,check=True,timeout=12)
    ui=tmp/'ui'
    sp.run(['cc','-std=gnu11','-O1','-Wall','-Werror','-Isrc','-no-pie','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','tests/home_save_ui.c','-o',ui],cwd=root,check=True)
    sp.run([ui],cwd=tmp,check=True,timeout=10)
