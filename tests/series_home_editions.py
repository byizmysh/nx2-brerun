"""Drive installed HOME title/revision/pack selection against a synthetic SD and official NS record shapes."""
import os
from pathlib import Path
import subprocess
import tempfile

repo=Path(__file__).resolve().parents[1]
actions=(repo/'src/layered/input.inc').read_text()
session=(repo/'src/layered/session.c').read_text()


def section(source, first, after, offset=0):
    i=source.index(first,offset)
    return source[i:source.index(after,i)]


header=r'''
#include "layered/session.h"
#include "settings.h"
#include <switch.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define GAME UINT64_C(0x010013c00e930000)
#define EDITION UINT64_C(0x040013c00e930000)
enum {LAYERED_HOME_TITLES,LAYERED_HOME_VERSIONS,LAYERED_HOME_PACKS,LAYERED_HOME_REVIEW,LAYERED_HOME_CHANGE};
enum {HidNpadButton_A=1,HidNpadButton_X=2,HidNpadButton_Minus=4,grid_up=8,grid_down=16,DIALOG_LAYERED=17};
typedef struct { IzLayeredSession layered; int layered_parent,dialog;struct {bool active;} layered_options; } Browser;
typedef struct { const char *self;int action,result; } Work;
static bool changed;
Result nsInitialize(void){return 0;}
void nsExit(void){}
Result nsListApplicationRecord(NsApplicationRecord *out,s32 size,s32 offset,s32 *count){
    assert(size>=2);*count=offset?0:2;
    if(*count){out[0].application_id=GAME;out[1].application_id=EDITION;}return 0;
}
Result nsGetApplicationControlData(int src,uint64_t id,NsApplicationControlData *out,size_t cap,u64 *size){
    (void)src;assert(cap>=sizeof *out);strcpy(out->nacp.name.name,id==GAME?"A. Original":"B. Edition");
    *size=sizeof *out;return 0;
}
Result nacpGetLanguageEntry(NacpStruct *n,NacpLanguageEntry **entry){*entry=&n->name;return 0;}
Result nsListApplicationContentMetaStatus(uint64_t id,s32 offset,NsApplicationContentMetaStatus *out,s32 size,s32 *count){
    assert(!offset && size>=3 && (id==GAME || id==EDITION));*count=3;
    out[0]=(NsApplicationContentMetaStatus){NcmContentMetaType_Application,NcmStorageId_GameCard,0,id};
    out[1]=(NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,65536,GAME+0x800};
    out[2]=(NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,changed?196608u:131072u,EDITION+0x800};
    return 0;
}
void iz_home_checkpoint(const char *step){const char *v=getenv("BRERUN_CUT");if(v && !strcmp(step,v))_exit(77);}
static void layered_note(IzLayeredSession *l,const char *s){snprintf(l->message,sizeof l->message,"%s",s);iz_layered_show(l,IZ_LFS_MESSAGE);}
static void open_mod_inbox(Browser *b,const char *self){(void)b;(void)self;abort();}
'''
runner=r'''
static void start_layered_work(Browser *b,const char *self,int action){
    IzLayeredSession *l=&b->layered;Work request={self,action,0};Work *work=&request;
    switch(action){
'''
runner+=section(actions,'        case LAYERED_HOME_PACKS:', '        case LAYERED_MOD_INSPECT:')
runner+='    }\n    switch(action){\n'
runner+=section(actions,'        case LAYERED_HOME_PACKS:', '        case LAYERED_MOD_INSPECT:',actions.index('case LAYERED_HOME_CHANGE:')+100)
runner+='    }\n}\n'
runner+=section(actions,'static void open_home_catalog(', 'static void open_mod_inbox(')
runner+='static bool key(Browser *b,const char *self,int keys){IzLayeredSession *l=&b->layered;\n'
runner+=section(actions,'    if (l->screen == IZ_LFS_HOME_TITLES ||', '    if (l->screen == IZ_LFS_PATCHES)')
runner+=section(actions,'    if (l->screen == IZ_LFS_HOME_CONFIRM) {','    }',actions.index('if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_StickL)'))+'    }\nreturn false;}\n'
main=r'''
int main(int argc,char **argv){
    assert(argc==3);
    const char *self="sdmc:/switch/nx2-brerun/launcher.nro",*action=argv[2];
    bool edition=!strcmp(argv[1],"04");uint64_t id=edition?EDITION:GAME;
    Browser b={0};IzLayeredSession *l=&b.layered;open_home_catalog(&b,self);
    assert(l->screen==IZ_LFS_HOME_TITLES && iz_home_titles_count()==2);
    if(edition)key(&b,self,grid_down);
    key(&b,self,HidNpadButton_A);assert(l->screen==IZ_LFS_HOME_VERSIONS && l->home_application==id);
    while(iz_home_version_at(l->cursor)->program!=id || !iz_home_version_current(l->cursor))key(&b,self,grid_down);
    key(&b,self,HidNpadButton_A);
    assert(l->screen==IZ_LFS_HOME_PACKS && l->home_revision.program==id && l->home_revision.version==(edition?131072:65536));
    if(!strcmp(action,"list")){
        for(int i=0;i<iz_modsets_count();++i) printf("%s %d\n",iz_modset_name(i),iz_modset_home_active(i));
        return 0;
    }
    assert(iz_modsets_count()==1 && !strcmp(iz_modset_name(0),"Local"));
    key(&b,self,HidNpadButton_A);
    if(l->screen!=IZ_LFS_HOME_CONFIRM){puts(l->message);return 1;}
    assert(l->home_pack.revision.version==l->home_revision.version && l->home_pack.version_bound &&
           l->home_pack.program==id && l->home_pack.revision.program==id);
    if(!strcmp(action,"changed"))changed=true;
    if(!strcmp(action,"other-game")){
        FILE *f=fopen("sdmc:/kaihen/layeredfs/status.txt","w");assert(f);
        assert(fprintf(f,"LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/%016llx/ (0 loose RomFS files)\n",
                       (unsigned long long)(edition?GAME:EDITION))>0 && !fclose(f));
    }
    key(&b,self,HidNpadButton_A);puts(l->message);
    return strstr(l->message,"Managed resources")?0:1;
}
'''
code=(header+section(session,'bool iz_layered_game_data(', 'static void data_path(')
      +section(session,'void iz_layered_show(', 'void iz_layered_choose_archive(')
      +section(actions,'static bool refresh_home_packs(', 'static bool stop_image_work(')+runner+main)
with tempfile.TemporaryDirectory() as temp:
    tmp=Path(temp); (tmp/'menu.c').write_text(code)
    flags=['-O1','-ffunction-sections','-fdata-sections','-DIZ_HAS_SWITCH1','-DIZ_HOME_TEST','-Wall','-Wextra','-Werror','-Isrc','-Itests/home_catalog_host']
    objs=[]
    for src in [tmp/'menu.c','src/settings.c','src/layered/home_catalog.c','src/layered/home_installed.c',
                'src/layered/home_resources.cpp','src/layered/modsets.cpp','src/layered/modimport.cpp']:
        obj=tmp/(Path(src).stem+'.o'); objs.append(obj)
        cpp=str(src).endswith('.cpp')
        subprocess.run(['c++' if cpp else 'cc','-std=c++17' if cpp else '-std=gnu17',*flags,'-c',src,'-o',obj],cwd=repo,check=True)
    subprocess.run(['c++',*objs,'-Wl,--gc-sections','-lminizip','-lz','-lcrypto','-o',tmp/'menu'],check=True)
    def write(path,value):
        path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(value)
    status=tmp/'sdmc:/kaihen/layeredfs/status.txt'
    def observe(id):
        write(status,f'LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/{id}/ (0 loose RomFS files)\n'.encode())
    def run(family,action='list',expected=0,cut=None):
        env=dict(os.environ)
        if cut: env['BRERUN_CUT']=cut
        r=subprocess.run([tmp/'menu',family,action],cwd=tmp,env=env,text=True,capture_output=True,timeout=10)
        assert r.returncode==expected,(family,action,r.returncode,r.stdout,r.stderr)
        return r.stdout
    setup={}
    for family,prefix,suffix in [('01','nsz-','-layeredfs'),('04','nup-','')]:
        id=family+'0013c00e930000'; data=tmp/'sdmc:/switch/nx2-brerun'/(prefix+id+suffix)
        pack=data/'modsets/Local'; target=tmp/'sdmc:/kaihen/contents'/id/'romfs'
        write(pack/'romfs/shared/en.txt',('translation '+family).encode());write(pack/'romfs/textures/tile',family.encode())
        write(target/'shared/manual.bin',b'hand-installed')
        setup[family]=(id,data,pack,target)
    write(status,b'LayeredFS: off\n')
    assert 'Program ID' in run('01','apply',1)
    observe(setup['04'][0])
    assert 'Program ID' in run('01','apply',1)
    assert 'revision' in run('04','changed',1)
    assert 'revision' in run('04','other-game',1)
    collision=setup['01'][3]/'shared/en.txt'
    write(collision,b'manual collision');observe(setup['01'][0]);run('01','apply',1)
    assert collision.read_bytes()==b'manual collision';collision.unlink()
    for family,(id,data,pack,target) in setup.items():
        observe(id);assert run(family)=='Local 0\n'
        run(family,'apply',77,'file')
        assert run(family)=='Local 0\n' and not (target/'shared/en.txt').exists()
        run(family,'apply')
        assert (target/'shared/en.txt').read_bytes()==('translation '+family).encode()
        pack.rename(tmp/('archived-'+family))
        assert run(family)=='Local 1\n'
    for family,(id,data,pack,target) in setup.items():
        wrong='04' if family=='01' else '01'
        observe(setup[wrong][0]);run(family,'apply',1);observe(id)
        write(target/'shared/en.txt',b'manual edit')
        run(family,'apply',1);assert (target/'shared/en.txt').read_bytes()==b'manual edit'
        write(target/'shared/en.txt',('translation '+family).encode())
        run(family,'apply',77,'file')
        assert run(family)=='Local 1\n' and (target/'textures/tile').read_bytes()==family.encode()
        run(family,'apply');assert run(family)==''
        assert (target/'shared/manual.bin').read_bytes()==b'hand-installed' and not (target/'shared/en.txt').exists()
        if family=='01':
            assert (setup['04'][3]/'shared/en.txt').read_bytes()==b'translation 04'
            assert (setup['04'][3]/'textures/tile').read_bytes()==b'04'
        foreign=data/'home-resources'/id/'Manual'
        write(foreign/'active',b'manual');write(foreign/'owner',b'foreign')
        assert run(family)==''
        write(foreign/'owner',f'BreRun HOME resources 1\n{id}\nManual\n'.encode())
        assert run(family)==''
print('HOME input, exact 01/04 revisions, moved pack removal, crash/reopen and external resource preservation passed.')
