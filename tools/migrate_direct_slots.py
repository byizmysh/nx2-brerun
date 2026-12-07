#!/usr/bin/env python3
"""One-time test-only Direct save migration to Slot 1. No runtime legacy fallback.

Read-only by default: preserve complete local backups and an immutable plan.
--apply requires installed test 195. Original trees are retained on the SD card,
with owned staging, restartable renames and a fresh-connection final SHA-256 read.
"""
import argparse,fcntl,importlib.util,json,re
from pathlib import Path
from migrate_title_data import Migration as FtpTree,ROOTS,require,digest,atomic_json
VERSION='0.9.0-195'
FORMAT='BreRun Direct slots 195'
MARKER='.brerun-data-layout-pending'
class Migration(FtpTree):
 def prepare(self):
  self.guard(self.ftp)
  if self.plan is not None:return self.plan
  games=[]
  for root in ROOTS:
   if 'contents' not in self.items(root):continue
   for title,meta in self.items(root+'/contents').items():
    require(re.fullmatch('[0-9A-F]{16}',title) and meta['type']=='dir','Unexpected contents entry '+title)
    data=root+'/contents/'+title
    entries=self.items(data)
    require(MARKER not in entries and '.direct-slots-195' not in entries,'Unowned migration state')
    if 'saves' not in entries or 'direct' not in self.items(data+'/saves'):continue
    source=data+'/saves/direct'
    before=self.tree(source,self.folder/'backup'/str(len(games)))
    require(not any(re.fullmatch('slot-[1-9]',p.split('/')[0]) for p in before),'Numbered slots already exist; do not merge: '+data)
    cfg={name:self.read(data+'/'+name).hex() for name in ('loader.cfg','loader.cfg.previous') if name in entries}
    require(not any(b'direct_slot' in bytes.fromhex(raw) for raw in cfg.values()),'Existing selector needs review: '+data)
    games.append({'data':data,'title':title,'before':before,'config':cfg})
  self.plan={'format':FORMAT,'games':games};atomic_json(self.file,self.plan);return self.plan
 def check_plan(self):
  require(self.plan and self.plan['format']==FORMAT,'Missing or foreign plan')
  for i,g in enumerate(self.plan['games']):
   require(re.fullmatch('[0-9A-F]{16}',g['title']) and g['data'] in [r+'/contents/'+g['title'] for r in ROOTS],'Plan scope changed')
   for rel,meta in g['before'].items():
    require(rel=='' or all(p not in ('','.','..') and '\\' not in p and ':' not in p for p in rel.split('/')),'Unsafe backup path')
    require(meta['type'] in ('file','dir'),'Unexpected backup entry')
    if meta['type']=='file':require(digest((self.folder/'backup'/str(i)/rel).read_bytes())==meta['sha256'],'Local backup changed')
 def owner(self):return (FORMAT+'\n'+digest(self.file.read_bytes())+'\n').encode()
 def stage(self,g):return g['data']+'/.direct-slots-195'
 def exists(self,p):
  # Only known game/staging parents are probed, without swallowing FTP errors.
  parent=p.rsplit('/',1)[0]
  if parent.endswith('/.direct-slots-195') and not self.entry(parent):return None
  return self.entry(p)
 def expected(self,g):return {'':{'type':'dir'},**{('slot-1/'+p if p else 'slot-1'):m for p,m in g['before'].items()}}
 def check_config(self,g):
  entries=self.items(g['data'])
  current={n:self.read(g['data']+'/'+n).hex() for n in ('loader.cfg','loader.cfg.previous') if n in entries}
  require(current==g['config'],'Game configuration changed after backup')
 def apply(self):
  self.check_plan();self.guard(self.ftp)
  marker=json.loads(self.read('/switch/nx2-brerun-test/brerun-test-install.json'))
  require(marker.get('version')==VERSION,'Install and verify test 195 before migration')
  owner=self.owner()
  # Check every source before any publication; existing target trees never merge.
  for g in self.plan['games']:
   self.check_config(g);stage=self.stage(g);source=g['data']+'/saves/direct'
   if self.entry(stage):
    names=self.items(stage)
    require(set(names)<={'owner','new','old'},'Foreign migration staging')
    if 'owner' in names:require(owner.startswith(self.read(stage+'/owner')),'Foreign migration owner')
    else:require(not names,'Unowned migration stage')
   if self.entry(source):
    observed=self.tree(source)
    require(observed==g['before'] or (self.exists(stage+'/old') and observed==self.expected(g)),'Source or target changed since backup')
   else:require(self.exists(stage+'/old') and self.tree(stage+'/old')==g['before'],'Missing original saved data')
  for i,g in enumerate(self.plan['games']):
   stage=self.stage(g);source=g['data']+'/saves/direct';pending=g['data']+'/'+MARKER
   self.upload(pending,owner);self.ensure(stage);self.upload(stage+'/owner',owner)
   if self.entry(source) and self.tree(source)==self.expected(g):continue
   new=stage+'/new';self.ensure(new);self.ensure(new+'/slot-1')
   for rel,meta in sorted(g['before'].items(),key=lambda x:(x[0].count('/'),x[0])):
    if not rel:continue
    path=new+'/slot-1/'+rel
    if meta['type']=='dir':self.ensure(path)
    else:
     payload=(self.folder/'backup'/str(i)/rel).read_bytes()
     if self.entry(path) and digest(self.read(path))==meta['sha256']:continue
     self.upload(path,payload)
   require(self.tree(new)==self.expected(g),'Staged saves failed verification')
   if self.entry(source):
    require(self.tree(source)==g['before'] and not self.exists(stage+'/old'),'Original saves changed')
    self.rename(source,stage+'/old')
   require(self.tree(stage+'/old')==g['before'],'Original SD backup changed')
   self.rename(new,source)
   print('Published Slot 1: '+g['title'],flush=True)
  self.verify()
 def verify(self):
  self.check_plan();self.guard(self.ftp)
  for g in self.plan['games']:
   self.check_config(g)
   require(self.tree(g['data']+'/saves/direct')==self.expected(g),'Slot 1 SHA-256 readback mismatch')
   require(self.tree(self.stage(g)+'/old')==g['before'],'Original SD backup mismatch')
  atomic_json(self.folder/'verification.json',{'verified':True,'version':VERSION,'plan_sha256':digest(self.file.read_bytes()),'games':len(self.plan['games']),
   'files':sum(sum(v['type']=='file' for v in g['before'].values()) for g in self.plan['games']),
   'bytes':sum(sum(v.get('size',0) for v in g['before'].values()) for g in self.plan['games'])})
 def finish(self):
  self.verify()
  for g in self.plan['games']:
   path=g['data']+'/'+MARKER
   if self.entry(path):
    require(self.read(path)==self.owner(),'Foreign migration lock');self.mutate(lambda:self.ftp.delete(path))
  self.verify();atomic_json(self.folder/'completed.json',{'completed':True,'version':VERSION,'fresh_connection':True,'original_sd_backups_retained':True})

def main():
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--workspace',type=Path,required=True);p.add_argument('--audit',type=Path,required=True);p.add_argument('--apply',action='store_true');a=p.parse_args()
 spec=importlib.util.spec_from_file_location('install',a.workspace/'outputs/nx2-brerun-0.9-deployment/install_ftp.py');api=importlib.util.module_from_spec(spec);spec.loader.exec_module(api)
 api.MARKERS['nx2-flow'].add('.brerun-file-return');api.MARKERS['nx2-brerun-test']={'.layered-language'}
 with (a.workspace/'outputs/nx2-brerun-0.9-deployment/.console-ftp.lock').open('a') as lock:
  fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
  ftp=api.connect();ftp.sock.settimeout(45)
  try:
   m=Migration(ftp,a.audit,api.check_donor);plan=m.prepare()
   print('Backed up '+str(len(plan['games']))+' current Direct save trees.',flush=True)
   if a.apply:m.apply()
  finally:ftp.close()
  ftp=api.connect();ftp.sock.settimeout(45)
  try:
   m=Migration(ftp,a.audit,api.check_donor)
   if a.apply:m.finish()
   else:
    m.check_plan();api.check_donor(ftp)
    for g in plan['games']:require(m.tree(g['data']+'/saves/direct')==g['before'],'Current saves changed during backup')
    atomic_json(a.audit/'backup-verified.json',{'fresh_connection':True,'remote_changes':False})
  finally:ftp.close()
if __name__=='__main__':main()
