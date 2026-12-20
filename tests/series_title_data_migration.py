"""Exercise the production FTP migration against a fault-injected local card."""
from pathlib import Path
import hashlib, importlib.util, json, tempfile
spec=importlib.util.spec_from_file_location('migration',Path(__file__).resolve().parents[1]/'tools/migrate_title_data.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
class Cut(Exception):pass
class Card:
    def __init__(self,root):self.root=root;self.mutations=0;self.cut=None;self.partial=False
    def path(self,p):
        assert p.startswith('/') and all(c not in ('.','..') for c in p.split('/')[1:]);return self.root/p[1:]
    def mlsd(self,p):
        for f in sorted(self.path(p).iterdir()):
            yield f.name,{'type':'link' if f.is_symlink() else 'dir' if f.is_dir() else 'file','size':str(f.stat().st_size)}
    def retrbinary(self,cmd,take,blocksize=8192):
        with self.path(cmd.removeprefix('RETR ')).open('rb') as f:
            while b:=f.read(blocksize):take(b)
    def storbinary(self,cmd,source):
        raw=source.read();target=self.path(cmd.removeprefix('STOR '))
        if self.partial: self.partial=False;target.write_bytes(raw[:len(raw)//2]);raise Cut()
        target.write_bytes(raw)
    def mkd(self,p):self.path(p).mkdir()
    def rename(self,a,b):
        assert not self.path(b).exists();self.path(a).rename(self.path(b))
    def checkpoint(self):
        self.mutations+=1
        if self.mutations==self.cut:raise Cut()
def guard(card):
    assert not card.path('/switch/nx2-brerun/.layered').exists(),'donor pending'
def put(root,path,payload):
    target=root/path.lstrip('/');target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(payload)
def hashes(root):
    return {str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob('*') if p.is_file()}
def setup(root):
    for path in m.ROOTS:(root/path[1:]).mkdir(parents=True)
    put(root,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-191"}')
    old=m.ROOTS[0]+'/nsz-0100abcd00001000';other=m.ROOTS[1]+'/nup-0400abcd00002000'
    put(root,old+'/save-lfs-1/user/slot',b'only copy of progress')
    put(root,old+'/save-lfs-1.backups/return-one/user/slot',b'older progress')
    put(root,old+'/save-lfs-1.backups/return-one/.brerun-return-v1',
        ('BreRun returned slot v1\nsdmc:'+old+'/save-lfs-1\nreturn-one\n'+'a'*64+'\n').encode())
    put(root,old+'/last-layered-launch.txt',('Attempt 123\nReport folder sdmc:'+old+'\nRequested slot: save-lfs-1\n').encode())
    put(root,old+'/last-layered-recovery.txt',('BreRun recovery v1\nsdmc:'+old+'\nrestored\n').encode())
    put(root,old+'/home-resources/0100abcd00001000/Local/active',b'unchanged HOME manifest')
    put(root,other+'/save/user/progress',b'Zelda progress')
    put(root,other+'/save.before-copy/user/progress',b'prior Zelda progress')
    put(root,'/switch/nx2-brerun/nup-0400abcd00002000/save/user/progress',b'STABLE')
    put(root,'/atmosphere/contents/010080b00ad66000/romfs/game.win',b'existing Undertale mod')
    return old,other
with tempfile.TemporaryDirectory(prefix='brerun-migrate-test-') as tmp:
    base=Path(tmp)
    # Every interruption after a server mutation, plus a partial STOR, must be
    # resumable using the persisted plan and exact original local backup.
    mutations=None
    for case in range(1,48):
        card=base/str(case);card.mkdir();setup(card);ftp=Card(card);audit=base/(str(case)+'-audit')
        before=hashes(card);job=m.Migration(ftp,audit,guard,ftp.checkpoint);plan=job.prepare()
        assert hashes(card)==before and len(plan['moves'])==2
        ftp.cut=case
        try:job.apply()
        except Cut:pass
        else:
            mutations=ftp.mutations;assert case==mutations+1
        ftp.cut=None
        m.Migration(ftp,audit,guard).apply()
        # Simulates reconnect: only persisted disk state is available.
        m.Migration(Card(card),audit,guard).verify()
        for move in plan['moves']:
            assert not ftp.path(move['old']).exists()
            for rel,meta in move['before'].items():
                if meta['type']=='file' and rel not in move['changes']:
                    assert hashlib.sha256(ftp.path(move['new']+'/'+rel).read_bytes()).hexdigest()==meta['sha256']
        after=hashes(card)
        for path in before:
            if not any(('/'+path).startswith(move['old']+'/') for move in plan['moves']):assert after[path]==before[path]
        if mutations is not None:break
    card=base/'partial';card.mkdir();setup(card);ftp=Card(card);audit=base/'partial-audit'
    job=m.Migration(ftp,audit,guard);job.prepare();ftp.partial=True
    try:job.apply();raise AssertionError('expected partial upload')
    except Cut:pass
    m.Migration(ftp,audit,guard).apply()
    for scenario in ('occupied','pending','changed','backup','foreign-stage','donor','wrong-version','link'):
        card=base/scenario;card.mkdir();old,other=setup(card);ftp=Card(card);audit=base/(scenario+'-audit')
        job=m.Migration(ftp,audit,guard)
        if scenario=='occupied':put(card,m.ROOTS[0]+'/contents/0100ABCD00001000/file',b'collision')
        if scenario=='pending':put(card,old+'/.brerun-import-publication',b'pending')
        if scenario=='link':ftp.path(old+'/redirect').symlink_to('/tmp')
        if scenario in ('occupied','pending','link'):
            try:job.prepare();raise AssertionError('should refuse '+scenario)
            except RuntimeError:pass
            assert ftp.mutations==0
            continue
        job.prepare()
        if scenario=='changed':put(card,old+'/save-lfs-1/user/slot',b'new user progress')
        if scenario=='backup':(audit/'backup/0/save-lfs-1/user/slot').write_bytes(b'bad backup')
        if scenario=='foreign-stage':put(card,m.ROOTS[0]+'/'+m.STAGE+'/owner',b'other owner')
        if scenario=='donor':put(card,'/switch/nx2-brerun/.layered',b'pending donor')
        if scenario=='wrong-version':put(card,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-190"}')
        saved=hashes(card)
        try:job.apply();raise RuntimeError('unexpected success '+scenario)
        except (RuntimeError,AssertionError) as e:
            assert 'unexpected success' not in str(e)
        assert hashes(card)==saved,scenario
print('TitleID FTP migration:',mutations,'mutation boundaries, partial upload, fresh-session SHA verification, complete local backups, metadata-only updates, donor/version/collision/pending-work/link refusal and protected stable/Atmosphere data passed.')
