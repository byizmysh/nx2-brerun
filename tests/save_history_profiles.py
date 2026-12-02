"""Verify every profile and byte through the real History menu in both layouts."""
from pathlib import Path
import hashlib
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

def action(card,app,selected,target=0,fault=''):
    return subprocess.check_output([exe,app,str(selected.relative_to(card)),str(target),fault],cwd=card,text=True).strip()

def exercise(card,iz):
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
    return restored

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

with tempfile.TemporaryDirectory() as work:
    work=Path(work)
    for iz in (False,True): restored=exercise(work/('iz' if iz else 'kai'),iz)
    check_fat32(work,restored)
print('Both History UIs restored two complete profiles from active and legacy sources. ENOSPC, omitted entries, retry, occupied destinations, Unicode and empty files passed.')
