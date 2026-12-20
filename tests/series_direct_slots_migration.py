"""Run the actual migration through every interrupted FTP mutation boundary."""
from pathlib import Path
import hashlib,importlib.util,json,sys,tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import migrate_direct_slots as m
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
 put(root,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-195"}')
 z=m.ROOTS[0]+'/contents/0400486024DEC000';a=m.ROOTS[1]+'/contents/0100000000010000'
 put(root,z+'/saves/direct/account.sav',b'account')
 for n in ('slot_00','slot_05'):put(root,z+'/saves/direct/'+n+'/progress.sav',('Zelda '+n).encode())
 put(root,z+'/saves/slot-2/user/data',b'LayeredFS unchanged')
 put(root,z+'/loader.cfg',b'language=ru\nroom=384\n')
 put(root,a+'/saves/direct/progress',b'other game')
 put(root,z+'/mods/Test/romfs/file',b'mod unchanged')
 put(root,'/switch/nx2-brerun/save/old',b'stable unchanged')
 return z,a
with tempfile.TemporaryDirectory(prefix='brerun-slot-migration-') as tmp:
 base=Path(tmp);mutations=0
 for cut in range(1,80):
  card=base/str(cut);card.mkdir();z,a=setup(card);ftp=Card(card);audit=base/(str(cut)+'-audit')
  job=m.Migration(ftp,audit,guard,ftp.checkpoint);plan=job.prepare();assert len(plan['games'])==2
  ftp.cut=cut
  try:job.apply()
  except Cut:pass
  else:mutations=ftp.mutations;assert cut==mutations+1
  ftp.cut=0;m.Migration(ftp,audit,guard).apply()
  m.Migration(Card(card),audit,guard).finish()
  assert (audit/'completed.json').exists()
  for g in plan['games']:
   assert not ftp.path(g['data']+'/'+m.MARKER).exists()
   for rel,meta in g['before'].items():
    if meta['type']=='file':
     assert hashlib.sha256(ftp.path(g['data']+'/saves/direct/slot-1/'+rel).read_bytes()).hexdigest()==meta['sha256']
     assert ftp.path(g['data']+'/.direct-slots-195/old/'+rel).read_bytes()==ftp.path(g['data']+'/saves/direct/slot-1/'+rel).read_bytes()
  assert ftp.path(z+'/saves/slot-2/user/data').read_bytes()==b'LayeredFS unchanged'
  assert ftp.path(z+'/mods/Test/romfs/file').read_bytes()==b'mod unchanged'
  assert ftp.path('/switch/nx2-brerun/save/old').read_bytes()==b'stable unchanged'
  if mutations:break
 for scenario in ('partial','changed','backup','collision','donor','wrong-version','symlink','configuration','foreign-owner'):
  card=base/scenario;card.mkdir();z,a=setup(card);ftp=Card(card);audit=base/(scenario+'-audit');job=m.Migration(ftp,audit,guard)
  if scenario=='collision':put(card,z+'/saves/direct/slot-1/progress',b'existing slot')
  if scenario=='symlink':ftp.path(z+'/saves/direct/link').symlink_to('account.sav')
  if scenario in ('collision','symlink'):
   try:job.prepare();raise AssertionError('unsafe plan accepted')
   except RuntimeError:continue
  job.prepare()
  if scenario=='partial':
   ftp.partial=True
   try:job.apply();raise AssertionError('expected cut')
   except Cut:pass
   m.Migration(ftp,audit,guard).apply();m.Migration(Card(card),audit,guard).finish();continue
  if scenario=='changed':put(card,z+'/saves/direct/account.sav',b'new progress')
  if scenario=='backup':(audit/'backup/0/account.sav').write_bytes(b'changed backup')
  if scenario=='donor':put(card,'/switch/nx2-brerun/.layered',b'pending')
  if scenario=='wrong-version':put(card,'/switch/nx2-brerun-test/brerun-test-install.json',b'{"version":"0.9.0-194"}')
  if scenario=='configuration':put(card,z+'/loader.cfg',b'direct_slot=3\n')
  if scenario=='foreign-owner':put(card,z+'/.direct-slots-195/owner',b'someone else')
  try:job.apply()
  except (RuntimeError,AssertionError):pass
  else:raise AssertionError('unsafe migration accepted: '+scenario)
  assert not ftp.path(z+'/saves/direct/slot-1').exists()
 print('Direct save migration: all',mutations,'mutation boundaries resumed; original bytes, local/SD backups, LayeredFS, mods and stable data preserved; collisions, changed data, donor journal and wrong version refused.')
