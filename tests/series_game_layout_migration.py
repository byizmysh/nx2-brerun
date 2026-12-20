"""Run the actual migration through every interrupted FTP mutation boundary."""
from pathlib import Path
import hashlib,importlib.util,json,sys,tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import migrate_game_layout as m
class Cut(Exception):pass
class Card:
    def __init__(self,root):self.root=root;self.mutations=0;self.cut=0;self.partial=False
    def path(self,p):
        assert p.startswith('/') and all(x not in ('.','..') for x in p.split('/')[1:]);return self.root/p[1:]
    def mlsd(self,p):
        parent=self.path(p)
        if not parent.exists():raise RuntimeError('450 No such file: '+p)
        for f in sorted(parent.iterdir()):
            yield f.name,{'type':'link' if f.is_symlink() else 'dir' if f.is_dir() else 'file','size':str(f.stat().st_size)}
    def retrbinary(self,cmd,take,blocksize=8192):
        with self.path(cmd.removeprefix('RETR ')).open('rb') as f:
            while b:=f.read(blocksize):take(b)
    def storbinary(self,cmd,source):
        raw=source.read();target=self.path(cmd.removeprefix('STOR '))
        if self.partial:self.partial=False;target.write_bytes(raw[:len(raw)//2]);raise Cut()
        target.write_bytes(raw)
    def mkd(self,p):self.path(p).mkdir()
    def rename(self,a,b):assert not self.path(b).exists();self.path(a).rename(self.path(b))
    def delete(self,p):self.path(p).unlink()
    def rmd(self,p):self.path(p).rmdir()
    def checkpoint(self):
        self.mutations+=1
        if self.mutations==self.cut:raise Cut()
def put(root,path,b):
    p=root/path.lstrip('/');p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b)
def guard(card):assert not card.path('/switch/nx2-brerun/.layered').exists(),'donor pending'
def setup(root):
    for r in m.ROOTS:(root/r[1:]).mkdir(parents=True)
    put(root,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-193"}')
    z=m.ROOTS[0]+'/contents/0400486024DEC000';a=m.ROOTS[0]+'/contents/0100000000010000'
    for name in ('slot_02','slot_04'):put(root,z+'/save/'+name,('Zelda '+name).encode())
    put(root,z+'/save.before-stable-zelda/slot_02',b'old Zelda, keep too')
    put(root,z+'/save-lfs-2/user/data',b'Zelda account')
    put(root,z+'/save-lfs-2.backups/return-one/user/data',b'Zelda snapshot')
    put(root,z+'/save-lfs-2.backups/return-one/.brerun-return-v1',
        ('BreRun returned slot v1\nsdmc:'+z+'/save-lfs-2\nreturn-one\n'+'a'*64+'\n').encode())
    put(root,a+'/save-lfs-1/user/data',b'delete old Mario save')
    put(root,a+'/save-lfs-1.backups/one/user/data',b'delete old Mario snapshot')
    put(root,a+'/modsets/Steve/romfs/Mario.szs',b'original author bytes')
    put(root,a+'/modsets.inbox/Steve.zip',b'original ZIP bytes')
    put(root,a+'/modsets.enabled',b'Steve\n')
    put(root,a+'/modsets.profiles/Default/modsets.enabled',b'/slot=1\nSteve\n')
    put(root,'/switch/nx2-brerun/save/untouched',b'STABLE')
    put(root,'/atmosphere/contents/010080B00AD66000/romfs/game.win',b'UNDERTALE')
    return z,a
def check(card,z,a):
    assert card.path(z+'/saves/direct/slot_02').read_bytes()==b'Zelda slot_02'
    assert card.path(z+'/saves/direct/slot_04').read_bytes()==b'Zelda slot_04'
    assert card.path(z+'/backups/direct/save.before-stable-zelda/slot_02').read_bytes()==b'old Zelda, keep too'
    assert card.path(z+'/saves/slot-2/user/data').read_bytes()==b'Zelda account'
    assert ('sdmc:'+z+'/saves/slot-2\n').encode() in card.path(z+'/backups/slot-2/return-one/.brerun-return-v1').read_bytes()
    assert card.path(a+'/mods/Steve/romfs/Mario.szs').read_bytes()==b'original author bytes'
    assert card.path(a+'/downloads/Steve.zip').read_bytes()==b'original ZIP bytes'
    assert card.path(a+'/profiles/selection.txt').read_bytes()==b'Steve\n'
    assert card.path(a+'/profiles/presets/Default/selection.txt').read_bytes()==b'/slot=1\nSteve\n'
    assert not list(card.path(a+'/saves').iterdir()) and not list(card.path(a+'/backups').iterdir())
    assert card.path('/switch/nx2-brerun/save/untouched').read_bytes()==b'STABLE'
    assert card.path('/atmosphere/contents/010080B00AD66000/romfs/game.win').read_bytes()==b'UNDERTALE'
    assert not list(card.root.rglob(m.MARKER)) and not list(card.root.rglob('.brerun-layout-193-*'))
with tempfile.TemporaryDirectory(prefix='brerun-layout-migration-') as tmp:
    base=Path(tmp);boundaries=None
    for cut in range(1,180):
        root=base/str(cut);root.mkdir();z,a=setup(root);card=Card(root);audit=base/(str(cut)+'-audit')
        job=m.Migration(card,audit,guard,card.checkpoint);job.prepare();card.cut=cut
        try:job.apply();job.finish()
        except Cut:pass
        else:boundaries=card.mutations;assert cut==boundaries+1
        card.cut=0
        job=m.Migration(Card(root),audit,guard);job.apply();job.finish();m.Migration(Card(root),audit,guard).verify()
        check(card,z,a)
        if boundaries is not None:break
    assert boundaries
    root=base/'partial';root.mkdir();z,a=setup(root);card=Card(root);audit=base/'partial-audit'
    job=m.Migration(card,audit,guard);job.prepare();card.partial=True
    try:job.apply();assert False
    except Cut:pass
    m.Migration(card,audit,guard).apply();m.Migration(Card(root),audit,guard).finish();check(card,z,a)
    for fault in ('donor','changed','backup','version','foreign-stage','unknown','link','plan'):
        root=base/fault;root.mkdir();z,a=setup(root);card=Card(root);audit=base/(fault+'-audit')
        job=m.Migration(card,audit,guard,card.checkpoint)
        if fault=='unknown':put(root,m.ROOTS[0]+'/contents/0100000000090000/save/value',b'unknown preserve')
        if fault=='link':card.path(z+'/redirect').symlink_to('/tmp')
        if fault in ('unknown','link'):
            try:job.prepare();raise AssertionError('unexpected success')
            except RuntimeError:pass
            continue
        plan=job.prepare()
        if fault=='donor':put(root,'/switch/nx2-brerun/.layered',b'pending')
        if fault=='changed':put(root,z+'/save/slot_02',b'new progress')
        if fault=='backup':(audit/'backup/0/modsets.enabled').write_bytes(b'changed')
        if fault=='plan':plan['games'][0]['after']['unplanned']={'type':'dir'}
        if fault=='version':put(root,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-192"}')
        if fault=='foreign-stage':put(root,job.stage(plan['games'][0])+'/owner',b'foreign')
        try:job.apply();raise AssertionError('unexpected success')
        except (RuntimeError,AssertionError) as e:assert 'unexpected success' not in str(e)
        assert card.mutations==0
print('Unified layout migration passed:',boundaries,'mutation cuts, partial uploads, fresh-session verification, Zelda preservation, scoped old-save deletion and donor/collision/backup protections.')
