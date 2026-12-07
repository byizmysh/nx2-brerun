#!/usr/bin/env python3
"""Verified, resumable TitleID migration for the isolated test install only.

Default: download and verify a complete backup and save the concrete plan.
--apply requires the 191 test binary marker, no pending donor/metadata work,
unchanged source hashes and empty destinations. No save trees are merged.
"""
import argparse
import fcntl
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re

ROOTS=('/iz2s/modules/nx2-brerun-test','/switch/nx2-brerun-test')
LEGACY=re.compile(r'(?:nsz|nup)-([0-9a-fA-F]{16})(?:-layeredfs)?\Z')
STAGE='.brerun-title-layout-191'
PENDING={'.brerun-mod-import','.brerun-mod-delete','.brerun-import-publication',
         '.brerun-import-sealing','.brerun-restore-publication','.brerun-snapshot-pending',
         '.brerun-snapshot-seal'}

def digest(data): return hashlib.sha256(data).hexdigest()
def require(ok,message):
    if not ok: raise RuntimeError(message)
def atomic_json(path,value):
    tmp=path.with_suffix('.tmp');tmp.write_text(json.dumps(value,indent=2)+'\n');tmp.replace(path)
def transformed(relative,raw,old,new):
    name=relative.rsplit('/',1)[-1];a=('sdmc:'+old).encode();b=('sdmc:'+new).encode()
    if '/' not in relative and name in ('last-layered-launch.txt','last-layered-launch.txt.previous'):
        require(raw.startswith(b'Attempt '),'Unrecognized launch report: '+relative)
        return raw.replace(b'\nReport folder '+a+b'\n',b'\nReport folder '+b+b'\n')
    if '/' not in relative and name in ('last-layered-recovery.txt','last-layered-recovery.txt.previous'):
        require(raw.startswith(b'BreRun recovery '),'Unrecognized recovery receipt: '+relative)
        return raw.replace(b'\n'+a+b'\n',b'\n'+b+b'\n')
    if name=='.brerun-return-v1':
        lines=raw.splitlines(keepends=True)
        require(len(lines)==4 and lines[0]==b'BreRun returned slot v1\n' and
                re.fullmatch(rb'[0-9a-f]{64}\n',lines[3]),'Unrecognized returned-save seal: '+relative)
        require(lines[1].startswith(a+b'/save-lfs'),'Returned-save seal belongs to another game: '+relative)
        lines[1]=b+lines[1][len(a):]
        return b''.join(lines)
    return raw

class Migration:
    def __init__(self,ftp,folder,guard,checkpoint=lambda:None):
        self.ftp,self.folder,self.guard,self.checkpoint=ftp,Path(folder),guard,checkpoint
        self.folder.mkdir(parents=True,exist_ok=True)
        self.file=self.folder/'plan.json'
        self.plan=json.loads(self.file.read_text()) if self.file.exists() else None
    def items(self,path):
        entries=dict(self.ftp.mlsd(path));result={}
        for name,fact in entries.items():
            if name in ('.','..'): continue
            require('/' not in name and '\\' not in name and not any(ord(c)<32 for c in name),'Invalid FTP name')
            require(fact['type'] in ('file','dir'),'Unsupported entry type: '+path+'/'+name)
            require(name.casefold() not in {n.casefold() for n in result},'Case alias: '+path+'/'+name)
            result[name]=fact
        return result
    def entry(self,path):
        parent,name=path.rsplit('/',1)
        entries=self.items(parent)
        for n,fact in entries.items():
            if n.casefold()==name.casefold():
                require(n==name,'Case alias at '+path)
                return fact
        return None
    def read(self,path):
        out=io.BytesIO();self.ftp.retrbinary('RETR '+path,out.write,blocksize=262144);return out.getvalue()
    def tree(self,root,backup=None):
        result={'':{'type':'dir'}}
        def walk(at,relative):
            for name,fact in self.items(at).items():
                rel=relative+name;full=at+'/'+name
                if fact['type']=='dir':
                    result[rel]={'type':'dir'};walk(full,rel+'/')
                else:
                    h=hashlib.sha256();count=0
                    file=None
                    if backup is not None:
                        dest=backup/rel;dest.parent.mkdir(parents=True,exist_ok=True);file=dest.open('wb')
                    def take(part):
                        nonlocal count
                        count+=len(part);h.update(part)
                        if file: file.write(part)
                    try:self.ftp.retrbinary('RETR '+full,take,blocksize=262144)
                    finally:
                        if file:file.close()
                    require(count==int(fact['size']),'File changed while reading '+full)
                    result[rel]={'type':'file','size':count,'sha256':h.hexdigest()}
                    if backup is not None:
                        with (backup/rel).open('rb') as saved:
                            require(hashlib.file_digest(saved,'sha256').hexdigest()==h.hexdigest(),'Backup verification failed')
        walk(root,'');return result
    def prepare(self):
        self.guard(self.ftp)
        if self.plan is not None: return self.plan
        moves=[];targets=set()
        for root in ROOTS:
            entries=self.items(root)
            contents=entries.get('contents')
            require(not contents or contents['type']=='dir','Invalid contents folder')
            existing=self.items(root+'/contents') if contents else {}
            for name,meta in entries.items():
                match=LEGACY.fullmatch(name)
                if not match:continue
                title=match[1].upper()
                require(int(title,16) and not int(title,16)&0xfff,'Invalid base TitleID')
                old=root+'/'+name;new=root+'/contents/'+title
                require(meta['type']=='dir' and new not in targets,'Multiple legacy folders for '+new)
                require(title.casefold() not in {n.casefold() for n in existing},'Destination occupied: '+new)
                targets.add(new);moves.append({'old':old,'new':new})
        for i,move in enumerate(moves):
            backup=self.folder/'backup'/str(i)
            before=self.tree(move['old'],backup)
            for relative in before:
                parts=relative.split('/')
                require(not any(p in PENDING or p.startswith('.pending-') for p in parts),'Finish pending work before migrating '+relative)
                require(not ('home-resources' in parts and parts[-1] in ('enabling','disabling','stage','plan.tmp')),
                        'Finish the HOME resource operation first: '+relative)
            changes={}
            for relative,meta in before.items():
                if meta['type']!='file':continue
                name=relative.rsplit('/',1)[-1]
                if name not in ('last-layered-launch.txt','last-layered-launch.txt.previous',
                                'last-layered-recovery.txt','last-layered-recovery.txt.previous','.brerun-return-v1'):continue
                raw=(backup/relative).read_bytes();updated=transformed(relative,raw,move['old'],move['new'])
                if raw!=updated:
                    dest=self.folder/'replacement'/str(i)/relative;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(updated)
                    changes[relative]={'type':'file','size':len(updated),'sha256':digest(updated)}
            move.update(before=before,changes=changes)
        self.plan={'format':'BreRun test TitleID migration 1','moves':moves}
        atomic_json(self.file,self.plan)
        return self.plan
    def check_plan(self):
        require(self.plan and self.plan['format']=='BreRun test TitleID migration 1','Missing or foreign plan')
        for i,m in enumerate(self.plan['moves']):
            parent,name=m['old'].rsplit('/',1);match=LEGACY.fullmatch(name)
            require(parent in ROOTS and match and m['new']==parent+'/contents/'+match[1].upper(),'Plan scope changed')
            for relative,meta in m['before'].items():
                require(relative=='' or all(p not in ('','..','.') for p in relative.split('/')),'Invalid backup path')
                if meta['type']=='file':
                    with (self.folder/'backup'/str(i)/relative).open('rb') as f:
                        require(hashlib.file_digest(f,'sha256').hexdigest()==meta['sha256'],'Local backup changed')
            for relative,meta in m['changes'].items():
                raw=(self.folder/'replacement'/str(i)/relative).read_bytes()
                require(relative in m['before'] and digest(raw)==meta['sha256'],'Replacement changed')
                original=(self.folder/'backup'/str(i)/relative).read_bytes()
                require(raw==transformed(relative,original,m['old'],m['new']),'Replacement outside recognized metadata')
    def mutate(self,fn):
        self.guard(self.ftp);fn();self.checkpoint()
    def rename(self,a,b):
        require(self.entry(a) and not self.entry(b),'Rename source/destination changed: '+a)
        self.mutate(lambda:self.ftp.rename(a,b))
    def ensure(self,path):
        current=self.entry(path)
        if current:require(current['type']=='dir','Invalid folder: '+path)
        else:self.mutate(lambda:self.ftp.mkd(path))
    def upload(self,path,payload):
        current=self.entry(path)
        if current:
            require(current['type']=='file' and payload.startswith(self.read(path)),'Staged metadata changed: '+path)
        self.mutate(lambda:self.ftp.storbinary('STOR '+path,io.BytesIO(payload)))
        require(self.read(path)==payload,'Staged metadata readback mismatch')
    def expected(self,move):return {**move['before'],**move['changes']}
    def apply(self):
        self.check_plan();self.guard(self.ftp)
        marker=json.loads(self.read('/switch/nx2-brerun-test/brerun-test-install.json'))
        require(marker.get('version')=='0.9.0-191','Install and verify test version 191 before migrating data')
        # Audit all roots before the first mutation. On retry, accept only exact
        # old/new metadata or a file parked in this migration's owned staging.
        key=digest(self.file.read_bytes());owner=('BreRun TitleID migration v1\n'+key+'\n').encode()
        for i,m in enumerate(self.plan['moves']):
            old=self.entry(m['old']);parent=m['new'].rsplit('/',1)[0]
            new=self.entry(m['new']) if self.entry(parent) else None
            require(bool(old)!=bool(new),'Both source and target exist, or neither exists')
            observed=self.tree(m['old'] if old else m['new'])
            if old:require(observed==m['before'],'Source changed since backup: '+m['old'])
            else:
                stage=m['old'].rsplit('/',1)[0]+'/'+STAGE
                require(self.read(stage+'/owner')==owner,'Moved tree has no matching owner')
                allowed=self.expected(m)
                require(not (observed.keys()-allowed.keys()),'Unexpected files after migration')
                for relative,meta in m['before'].items():
                    if relative in m['changes']:
                        if relative not in observed:
                            k=list(m['changes']).index(relative)
                            require(digest(self.read(stage+f'/{i}-{k}.old'))==meta['sha256'],'Missing metadata backup')
                        else: require(observed[relative] in (meta,m['changes'][relative]),'Changed metadata')
                    else: require(observed.get(relative)==meta,'Changed game data: '+relative)
        for root in sorted({m['old'].rsplit('/',1)[0] for m in self.plan['moves']}):
            stage=root+'/'+STAGE
            exists=self.entry(stage)
            if exists:
                require(exists['type']=='dir','Invalid migration staging')
                names=self.items(stage)
                if 'owner' in names:require(self.read(stage+'/owner')==owner,'Foreign migration staging')
                else:require(set(names)<= {'owner.upload'},'Unowned migration staging')
            else:self.ensure(stage)
            if not self.entry(stage+'/owner'):
                self.upload(stage+'/owner.upload',owner);self.rename(stage+'/owner.upload',stage+'/owner')
            self.ensure(root+'/contents')
        for i,m in enumerate(self.plan['moves']):
            stage=m['old'].rsplit('/',1)[0]+'/'+STAGE
            for k,(relative,meta) in enumerate(m['changes'].items()):
                pending=stage+f'/{i}-{k}.new';dest=m['new']+'/'+relative
                if not self.entry(pending):
                    ready=self.entry(m['new']) and self.entry(dest)
                    if ready and digest(self.read(dest))==meta['sha256']:continue
                    payload=(self.folder/'replacement'/str(i)/relative).read_bytes()
                    self.upload(pending+'.upload',payload);self.rename(pending+'.upload',pending)
                require(digest(self.read(pending))==meta['sha256'],'Staged replacement changed')
            if self.entry(m['old']):self.rename(m['old'],m['new'])
            for k,(relative,meta) in enumerate(m['changes'].items()):
                dest=m['new']+'/'+relative;pending=stage+f'/{i}-{k}.new';parked=stage+f'/{i}-{k}.old'
                if self.entry(dest):
                    current=digest(self.read(dest))
                    if current==meta['sha256']:continue
                    require(current==m['before'][relative]['sha256'],'Metadata changed before publication')
                    self.rename(dest,parked)
                require(digest(self.read(parked))==m['before'][relative]['sha256'],'Metadata backup changed')
                self.rename(pending,dest)
        self.verify()
    def verify(self):
        self.guard(self.ftp)
        for m in self.plan['moves']:
            require(not self.entry(m['old']),'Legacy folder unexpectedly reappeared')
            require(self.tree(m['new'])==self.expected(m),'Final directory/SHA-256 verification failed')
        atomic_json(self.folder/'verification.json',{'verified':True,'plan_sha256':digest(self.file.read_bytes()),
                    'directories':len(self.plan['moves']),'files':sum(sum(v['type']=='file' for v in m['before'].values()) for m in self.plan['moves'])})

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--workspace',type=Path,required=True)
    p.add_argument('--audit',type=Path,required=True);p.add_argument('--apply',action='store_true');a=p.parse_args()
    spec=importlib.util.spec_from_file_location('install',a.workspace/'outputs/nx2-brerun-0.9-deployment/install_ftp.py')
    api=importlib.util.module_from_spec(spec);spec.loader.exec_module(api)
    api.MARKERS['nx2-flow'].add('.brerun-file-return');api.MARKERS['nx2-brerun-test']={'.layered-language'}
    with (a.workspace/'outputs/nx2-brerun-0.9-deployment/.console-ftp.lock').open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        ftp=api.connect();ftp.sock.settimeout(45)
        try:
            m=Migration(ftp,a.audit,api.check_donor);plan=m.prepare()
            print('Backed up and planned',len(plan['moves']),'test game directories.',flush=True)
            if a.apply:m.apply()
        finally:ftp.close()
        if a.apply:
            ftp=api.connect();ftp.sock.settimeout(45)
            try:Migration(ftp,a.audit,api.check_donor).verify()
            finally:ftp.close()
            print('Verified every migrated file from a fresh FTP connection. Save payloads unchanged.',flush=True)
if __name__=='__main__':main()
