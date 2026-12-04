#!/usr/bin/env python3
"""One-time, verified test-only migration to layout 193; preserve every Zelda save.

Read-only by default. --apply requires the verified 193 test executable. The
complete original trees are backed up locally. No old data layout is supported
by the new application. The stable installation and shared Atmosphere are not
within this tool's write scope.
"""
import argparse
import fcntl
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re
from migrate_title_data import Migration as FtpTree, ROOTS, PENDING, require, digest, atomic_json

VERSION='0.9.0-193'
FORMAT='BreRun unified game data 193'
MARKER='.brerun-data-layout-pending'
# Confirmed against the user's library, not inferred from arbitrary folder names.
ZELDA={'0400486024DEC000':'The Legend of Zelda: Ocarina of Time',
       '01006BB00C6F0000':"The Legend of Zelda: Link's Awakening"}
KNOWN={'0100000000010000':'Super Mario Odyssey','0100698009C6E000':'Blasphemous',
       '040041E0212AE000':'Fast Fusion','0100CD801CE5E000':'Balatro',
       '010080B00AD66000':'Undertale',**ZELDA}

def destination(relative,keep):
    if not relative:return ''
    first,sep,tail=relative.partition('/')
    rest=sep+tail
    if first=='modsets':return 'mods'+rest
    if first=='modsets.inbox':return 'downloads'+rest
    if first=='modsets.profiles':
        parts=('profiles/presets'+rest).split('/')
        if parts[-1].startswith('modsets.enabled'):parts[-1]=parts[-1].replace('modsets.enabled','selection.txt',1)
        return '/'.join(parts)
    if first.startswith('modsets.enabled'):return 'profiles/selection.txt'+first[len('modsets.enabled'):]+rest
    if first=='save':return 'saves/direct'+rest if keep else None
    if first.startswith('save.before-'):return 'backups/direct/'+first+rest if keep else None
    if first=='backups':return 'backups/direct'+rest if keep else None
    slot=re.fullmatch(r'save-lfs(?:-([1-9]))?(.*)',first)
    if slot:
        require(not slot[2] or slot[2].startswith('.'),'Unrecognized old save entry '+relative)
        if not keep:return None
        number=slot[1] or '1';suffix=slot[2]
        if suffix=='.backups':return 'backups/slot-'+number+rest
        return 'saves/slot-'+number+suffix+rest
    return relative

def metadata(relative,payload,game):
    name=relative.rsplit('/',1)[-1]
    if name=='.brerun-return-v1':
        lines=payload.splitlines(keepends=True)
        require(len(lines)==4 and lines[0]==b'BreRun returned slot v1\n' and
                re.fullmatch(rb'[0-9a-f]{64}\n',lines[3]),'Unknown snapshot seal')
        prefix=('sdmc:'+game+'/').encode()
        require(lines[1].startswith(prefix),'Snapshot belongs to another game')
        old=lines[1][len(prefix):].decode().rstrip('\n');new=destination(old,True)
        require(new.startswith('saves/slot-'),'Unknown snapshot slot')
        lines[1]=prefix+new.encode()+b'\n';return b''.join(lines)
    if '/' not in relative and name.startswith(('last-layered-launch.txt','last-layered-recovery.txt')):
        require(payload.startswith((b'Attempt ',b'BreRun recovery ')),'Unknown recovery metadata')
        payload=re.sub(rb'Requested slot: save-lfs-([1-9])\n',rb'Requested slot: slot-\1\n',payload)
    return payload

class Migration(FtpTree):
    def prepare(self):
        self.guard(self.ftp)
        if self.plan is not None:return self.plan
        games=[]
        for root in ROOTS:
            entries=self.items(root)
            if 'contents' not in entries:continue
            for title,fact in self.items(root+'/contents').items():
                require(re.fullmatch('[0-9A-F]{16}',title) and fact['type']=='dir','Unexpected contents entry '+title)
                require(title in KNOWN,'Identify this game before deleting any saves: '+title)
                game=root+'/contents/'+title
                before=self.tree(game,self.folder/'backup'/str(len(games)))
                require(not any(p.split('/')[0] in ('saves','mods','downloads','profiles',MARKER) for p in before),
                        'Destination already uses new or mixed layout: '+game)
                after={};sources={};changed={};removed=[]
                for relative,info in before.items():
                    new=destination(relative,title in ZELDA)
                    if new is None:
                        if info['type']=='file':removed.append(relative)
                        continue
                    require(not any(c in PENDING or c.startswith(('.pending-','.restore-','.brerun-file-return')) for c in relative.split('/')),
                            'Finish pending work before migrating '+relative)
                    require(not (relative.startswith('.brerun-mod-upload-v1/') or
                                 'home-resources' in relative.split('/') and relative.split('/')[-1] in ('enabling','disabling','stage','plan.tmp')),
                            'Finish the pending transfer/HOME operation first')
                    require(new not in after,'Colliding save trees or mod destinations: '+new)
                    after[new]=info
                    if info['type']=='file':
                        sources[new]=relative
                        raw=(self.folder/'backup'/str(len(games))/relative).read_bytes()
                        edited=metadata(relative,raw,game)
                        if edited!=raw:
                            changed[new]=edited.hex();after[new]={'type':'file','size':len(edited),'sha256':digest(edited)}
                for relative in list(after):
                    parts=relative.split('/')[:-1]
                    while parts:
                        parent='/'.join(parts)
                        require(parent not in after or after[parent]['type']=='dir','File/directory collision')
                        after[parent]={'type':'dir'};parts.pop()
                for parent in ('saves','backups','mods','downloads','profiles'):after.setdefault(parent,{'type':'dir'})
                games.append({'path':game,'title':title,'name':KNOWN[title],'preserve_saves':title in ZELDA,
                              'before':before,'after':after,'sources':sources,'changes':changed,'removed_save_files':removed})
                print('Backed up '+KNOWN[title]+': '+str(len(sources))+' retained files, '+str(len(removed))+' old save files to remove.',flush=True)
        self.plan={'format':FORMAT,'games':games};atomic_json(self.file,self.plan);return self.plan
    def check_plan(self):
        require(self.plan and self.plan['format']==FORMAT,'Missing or foreign plan')
        for i,g in enumerate(self.plan['games']):
            require(g['title'] in KNOWN and g['path'] in [r+'/contents/'+g['title'] for r in ROOTS], 'Plan scope changed')
            require(g['preserve_saves']==(g['title'] in ZELDA),'Zelda preservation changed')
            for rel in g['after']:
                require(rel=='' or all(p not in ('','.','..') and '\\' not in p and ':' not in p for p in rel.split('/')),'Unsafe destination')
            expected={'','saves','backups','mods','downloads','profiles'};files=set();removed=set()
            for old,meta in g['before'].items():
                require(old=='' or all(p not in ('','.','..') for p in old.split('/')),'Unsafe backup path')
                new=destination(old,g['preserve_saves'])
                if new is not None:
                    expected.add(new)
                    parts=new.split('/')[:-1]
                    while parts:expected.add('/'.join(parts));parts.pop()
                if meta['type']=='file':
                    if new is None:removed.add(old)
                    else:files.add(new)
                    raw=(self.folder/'backup'/str(i)/old).read_bytes()
                    require(digest(raw)==meta['sha256'],'Local backup changed')
                    new=destination(old,g['preserve_saves'])
                    if new is None:require(old in g['removed_save_files'],'Unrecorded deletion')
                    else:
                        require(g['sources'].get(new)==old,'Mapped source changed')
                        payload=metadata(old,raw,g['path'])
                        require(g['after'][new]=={'type':'file','size':len(payload),'sha256':digest(payload)},'Mapped content changed')
                        if g['preserve_saves'] and (old=='save' or old.startswith('save/')):require(payload==raw,'Zelda save payload changed')
            require(set(g['after'])==expected and set(g['sources'])==files and set(g['removed_save_files'])==removed,'Plan entries changed')
            require(all(g['after'][p]=={'type':'dir'} for p in expected-files),'Directory plan changed')
    def payload(self,i,g,new):
        old=g['sources'][new]
        return metadata(old,(self.folder/'backup'/str(i)/old).read_bytes(),g['path'])
    def stage(self,g):return g['path'].rsplit('/',1)[0]+'/.brerun-layout-193-'+g['title']
    def owner(self):return (FORMAT+'\n'+digest(self.file.read_bytes())+'\n').encode()
    def exists(self,path):
        parent=path.rsplit('/',1)[0]
        if parent and parent!='/':
            # Callers use at most two staging levels, with known existing ancestors.
            try:return self.entry(path)
            except Exception as e:
                if str(e).startswith(('450 ','550 ')) and 'No such file' in str(e):return None
                raise
        return self.entry(path)
    def remove_tree(self,path,expected):
        # Never recursively delete an unverified or newly changed tree.
        observed=self.tree(path)
        require(set(observed)<=set(expected),'Unexpected file in old data')
        require(all(expected[k]==v for k,v in observed.items()),'Old data changed before cleanup')
        for rel,meta in sorted(observed.items(),key=lambda x:(x[0].count('/'),len(x[0])),reverse=True):
            if not rel:continue
            target=path+'/'+rel
            self.mutate(lambda target=target,meta=meta:self.ftp.delete(target) if meta['type']=='file' else self.ftp.rmd(target))
        self.mutate(lambda:self.ftp.rmd(path))
    def apply(self):
        self.check_plan();self.guard(self.ftp)
        marker=json.loads(self.read('/switch/nx2-brerun-test/brerun-test-install.json'))
        require(marker.get('version')==VERSION,'Install and verify test 193 before migrating')
        owner=self.owner()
        # Audit all live data and owned stages before publishing any tree.
        for g in self.plan['games']:
            stage=self.stage(g);live=self.exists(g['path']);old=self.exists(stage+'/old')
            if self.exists(stage):
                entries=self.items(stage)
                if 'owner' not in entries:require(not entries,'Unowned stage')
                elif self.read(stage+'/owner')!=owner:
                    require(set(entries)=={'owner'} and owner.startswith(self.read(stage+'/owner')),'Foreign stage')
            if live:
                tree=self.tree(g['path']);require(tree in (g['before'],g['after']),'Game changed since backup: '+g['name'])
                if tree==g['before']:require(not old,'Ambiguous old tree')
            else:require(old and self.tree(stage+'/old')==g['before'],'Missing original game data')
        parents=sorted({g['path'].rsplit('/',1)[0] for g in self.plan['games']})
        for parent in parents:
            pending=parent+'/'+MARKER
            if self.exists(pending):require(owner.startswith(self.read(pending)),'Foreign migration lock')
            self.upload(pending,owner)
        for i,g in enumerate(self.plan['games']):
            stage=self.stage(g)
            self.ensure(stage)
            self.upload(stage+'/owner',owner)
            if self.exists(g['path']) and self.tree(g['path'])==g['after']:continue
            new=stage+'/new';self.ensure(new)
            for rel,meta in sorted(g['after'].items(),key=lambda x:(x[0].count('/'),x[0])):
                if not rel:continue
                target=new+'/'+rel
                if meta['type']=='dir':self.ensure(target)
                else:
                    payload=self.payload(i,g,rel)
                    if self.exists(target) and digest(self.read(target))==meta['sha256']:continue
                    self.upload(target,payload)
            require(self.tree(new)==g['after'],'Staged tree failed readback')
            if self.exists(g['path']):
                require(self.tree(g['path'])==g['before'],'Game changed before publication')
                self.rename(g['path'],stage+'/old')
            require(self.tree(stage+'/old')==g['before'],'Original tree was not preserved')
            self.rename(new,g['path']);print('Published '+g['name'],flush=True)
        self.verify()
    def verify(self):
        self.check_plan();self.guard(self.ftp)
        for g in self.plan['games']:require(self.tree(g['path'])==g['after'],'Final readback mismatch: '+g['name'])
        atomic_json(self.folder/'verification.json',{'verified':True,'plan_sha256':digest(self.file.read_bytes()),
                    'games':len(self.plan['games']),'files':sum(len(g['sources']) for g in self.plan['games']),
                    'removed_save_files':sum(len(g['removed_save_files']) for g in self.plan['games']),
                    'zelda_preserved':[g['title'] for g in self.plan['games'] if g['preserve_saves']]})
    def finish(self):
        # Called only after verification from a newly opened FTP connection.
        self.verify();owner=self.owner()
        for g in self.plan['games']:
            stage=self.stage(g)
            if not self.exists(stage):continue
            if not self.items(stage):
                self.mutate(lambda:self.ftp.rmd(stage));continue
            require(self.read(stage+'/owner')==owner,'Foreign cleanup stage')
            require(set(self.items(stage))<= {'owner','old'},'Unexpected staging files')
            if self.exists(stage+'/old'):self.remove_tree(stage+'/old',g['before'])
            self.mutate(lambda:self.ftp.delete(stage+'/owner'));self.mutate(lambda:self.ftp.rmd(stage))
        for parent in sorted({g['path'].rsplit('/',1)[0] for g in self.plan['games']}):
            path=parent+'/'+MARKER
            if self.exists(path):
                require(self.read(path)==owner,'Foreign migration lock');self.mutate(lambda:self.ftp.delete(path))
        self.verify();atomic_json(self.folder/'completed.json',{'completed':True,'version':VERSION})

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
            m=Migration(ftp,a.audit,api.check_donor);m.prepare()
            if a.apply:m.apply()
        finally:ftp.close()
        if a.apply:
            ftp=api.connect();ftp.sock.settimeout(45)
            try:Migration(ftp,a.audit,api.check_donor).finish()
            finally:ftp.close()
            ftp=api.connect();ftp.sock.settimeout(45)
            try:Migration(ftp,a.audit,api.check_donor).verify()
            finally:ftp.close()
            print('Finished: fresh-connection SHA-256 verification; Zelda saves preserved; obsolete test saves removed.',flush=True)
if __name__=='__main__':main()
