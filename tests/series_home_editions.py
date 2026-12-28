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
#include "nup.h"
#include "layered/save_slot.h"
#include "layered/addon_catalog.h"
#include "layered/switch_dlc.h"
bool iz_dlc_for_launch(const char *path,const char *root,uint64_t id,IzDlcRequest *job,
                       IzAddonCatalog *out,char *error,size_t size) {
    (void)path;(void)root;(void)id;(void)job;(void)error;(void)size;
    *out=(IzAddonCatalog){0};return true;
}
#include "settings.h"
#include "install_layout.h"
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
uint64_t armGetSystemTick(void){return 9;}
uint64_t randomGet64(void){return 7;}
void lfs_support(LfsSupport *out){*out=(LfsSupport){.answered=1,.protocol=14,.usable=1};}
int lfs_put_back(char *msg,size_t room){(void)msg;(void)room;return 0;}
bool iz_layered_settings_write(const char *data,const IzLayeredSettings *settings){
    (void)data;(void)settings;return true;
}
uint64_t iz_layered_slot_size(const char *slot){assert(*slot);return 0;}
int lfs_launch(const LfsGame *game,LfsPreview *preview,char *msg,size_t room){
    (void)preview;(void)msg;(void)room;printf("Handoff from %s\n",game->data);return 0;
}
Result nsInitialize(void){return 0;}
void nsExit(void){}
Result nsListApplicationRecord(NsApplicationRecord *out,s32 size,s32 offset,s32 *count){
    assert(size>=2);*count=offset?0:2;
    if(*count){out[0].application_id=GAME;out[1].application_id=EDITION;}return 0;
}
Result nsGetApplicationControlData(int src,uint64_t id,NsApplicationControlData *out,size_t cap,u64 *size){
    (void)src;assert(cap>=sizeof *out);memset(out,0,sizeof *out);strcpy(out->nacp.lang_data.lang[0].name,id==GAME?"A. Original":"B. Edition");
    *size=sizeof *out;return 0;
}
Result nacpGetLanguageEntry(NacpStruct *n,NacpLanguageEntry **entry){*entry=&n->lang_data.lang[0];return 0;}
Result nsListApplicationContentMetaStatus(uint64_t id,s32 offset,NsApplicationContentMetaStatus *out,s32 size,s32 *count){
    assert(!offset && size>=3 && (id==GAME || id==EDITION));*count=3;
    out[0]=(NsApplicationContentMetaStatus){NcmContentMetaType_Application,NcmStorageId_GameCard,0,id};
    out[1]=(NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,changed?131072u:65536u,GAME+0x800};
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
runner+=section(actions,'static void open_home_catalog(', 'static void open_mod_upload(')
runner+='static bool key(Browser *b,const char *self,int keys){IzLayeredSession *l=&b->layered;\n'
runner+=section(actions,'    if (l->screen == IZ_LFS_HOME_TITLES ||', '    if (l->screen == IZ_LFS_PATCHES)')
runner+=section(actions,'    if (l->screen == IZ_LFS_HOME_CONFIRM) {','    }')+'    }\nreturn false;}\n'
main=r'''
static void withdraw_record(IzHomePackRow row,uint64_t id,bool replace){
    char active[480],saved[512],replacement[512];
    int n=snprintf(active,sizeof active,"%s/home-resources/%016llx/%s/active",row.data,
                   (unsigned long long)id,row.name);
    assert(n>0 && n<(int)sizeof active);
    snprintf(saved,sizeof saved,"%s.saved",active);
    assert(!rename(active,saved));
    if(replace){
        snprintf(replacement,sizeof replacement,"%s.replacement",active);
        assert(!rename(replacement,active));
    }
}
int main(int argc,char **argv){
    assert(argc==3 || argc==4);
    const char *self=argc==4?argv[3]:KAIHEN_APP_ROOT "/launcher.nro",*action=argv[2];
    bool edition=!strcmp(argv[1],"04");uint64_t id=edition?EDITION:GAME;
    Browser b={0};IzLayeredSession *l=&b.layered;
    if(!strcmp(action,"launch")){
        l->id=id;l->nsz=!edition;l->settings.slot=1;
        strcpy(l->folder,"prepared");
        assert(iz_layered_game_data(self,id,l->nsz,l->data,sizeof l->data));
        int rc=iz_layered_start(l,self,NULL,NULL);
        if(rc<0)puts(l->message);
        return rc<0;
    }
    open_home_catalog(&b,self);
    assert(l->screen==IZ_LFS_HOME_TITLES && iz_home_titles_count()==2);
    if(edition)key(&b,self,grid_down);
    key(&b,self,HidNpadButton_A);assert(l->screen==IZ_LFS_HOME_VERSIONS && l->home_application==id);
    while(iz_home_version_at(l->cursor)->program!=id || !iz_home_version_current(l->cursor))key(&b,self,grid_down);
    key(&b,self,HidNpadButton_A);
    if(l->screen!=IZ_LFS_HOME_PACKS){puts(l->message);return 1;}
    assert(l->screen==IZ_LFS_HOME_PACKS && l->home_revision.program==id && l->home_revision.version==(edition?131072:65536));
    if(!strcmp(action,"list-path")){puts(l->data);return 0;}
    if(!strcmp(action,"list") || !strcmp(action,"list-origins")){
        for(int i=0;i<iz_home_packs_count();++i){
            const IzHomePackRow row=iz_home_pack_at(i);
            printf("%s %d",row.name,row.active);
            if(!strcmp(action,"list-origins"))printf(" %s",row.data);
            putchar('\n');
        }
        return 0;
    }
    const char *selected=getenv("BRERUN_HOME_TEST_SELECT");
    if(selected){
        while(strcmp(iz_home_pack_at(l->cursor).data,selected)){
            assert(l->cursor+1<iz_home_packs_count());
            key(&b,self,grid_down);
        }
    }else assert(iz_home_packs_count()==1);
    const IzHomePackRow row=iz_home_pack_at(l->cursor);
    assert(!strcmp(row.name,"Local"));
    if(!strcmp(action,"withdraw-review"))withdraw_record(row,id,false);
    key(&b,self,HidNpadButton_A);
    if(l->screen!=IZ_LFS_HOME_CONFIRM){puts(l->message);return 1;}
    assert(l->home_pack.revision.version==l->home_revision.version && l->home_pack.version_bound &&
           l->home_pack.program==id && l->home_pack.revision.program==id &&
           !strcmp(l->home_pack.data,row.data) && l->home_pack.enabled==row.active);
    if(!strcmp(action,"withdraw-confirm"))withdraw_record(row,id,false);
    if(!strcmp(action,"replace-confirm"))withdraw_record(row,id,true);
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
code=(header+section(session,'static bool ready_folder(', 'static void log_step(')
      +section(session,'bool iz_layered_game_data(', 'static void data_path(')
      +section(session,'static void find_launch_slots(', 'bool iz_layered_check_save_folder(')
      +section(session,'static uint64_t guest_language(', 'static bool read_native_control(')
      +section(session,'int iz_layered_start(', 'const char *iz_layered_kind(')
      +section(session,'void iz_layered_show(', 'void iz_layered_choose_archive(')
      +section(actions,'static bool refresh_home_packs(', 'static bool stop_image_work(')+runner+main)
with tempfile.TemporaryDirectory() as temp:
    tmp=Path(temp); (tmp/'menu.c').write_text(code)
    flags=['-O1','-ffunction-sections','-fdata-sections','-DIZ_HAS_SWITCH1','-DIZ_HOME_TEST','-Wall','-Wextra','-Werror','-Isrc','-Itests/home_catalog_host']
    shared=[]
    for src in ['src/nup.c','src/save_backup.c','src/layered/home_catalog.c','src/layered/home_installed.c','src/layered/save_slot.c',
                'src/layered/home_resources.cpp','src/layered/modsets.cpp','src/layered/modimport.cpp']:
        obj=tmp/(Path(src).stem+'.o'); shared.append(obj)
        cpp=src.endswith('.cpp')
        subprocess.run(['c++' if cpp else 'cc','-std=c++17' if cpp else '-std=gnu17',*flags,'-c',src,'-o',obj],cwd=repo,check=True)
    for binary in ('menu','test-menu'):
        edition=['-DIZ_BRERUN_TEST_INSTALL'] if binary=='test-menu' else []
        objs=[]
        for src in (tmp/'menu.c', Path('src/settings.c')):
            obj=tmp/(binary+'-'+src.stem+'.o'); objs.append(obj)
            subprocess.run(['cc','-std=gnu17',*flags,*edition,'-c',src,'-o',obj],cwd=repo,check=True)
        subprocess.run(['c++',*shared,*objs,'-Wl,--gc-sections','-lminizip','-larchive','-lz','-lcrypto','-lzstd','-o',tmp/binary],check=True)
    def write(path,value):
        path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(value)
    status=tmp/'sdmc:/kaihen/layeredfs/status.txt'
    def observe(id, card=tmp):
        path=card/'sdmc:/kaihen/layeredfs/status.txt'
        write(path,f'LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/{id}/ (0 loose RomFS files)\n'.encode())
    def run(family,action='list',expected=0,cut=None,*,card=tmp,self=None,binary='menu',select=None):
        env=dict(os.environ)
        if cut: env['BRERUN_CUT']=cut
        if select: env['BRERUN_HOME_TEST_SELECT']=str(select.relative_to(card))
        args=[tmp/binary,family,action]
        if self: args.append(self)
        r=subprocess.run(args,cwd=card,env=env,text=True,capture_output=True,timeout=10)
        assert r.returncode==expected,(family,action,r.returncode,r.stdout,r.stderr)
        return r.stdout
    setup={}
    for family,prefix,suffix in [('01','nsz-','-layeredfs'),('04','nup-','')]:
        id=family+'0013c00e930000'; data=tmp/'sdmc:/switch/nx2-brerun/contents'/id.upper()
        pack=data/'mods/Local'; target=tmp/'sdmc:/kaihen/contents'/id/'romfs'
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

    def switched_root(family, old_root, destination_root, *, launch, test_install):
        card=tmp/f'{family}-{launch}-{test_install}'
        id=family+'0013c00e930000'
        other_id=('04' if family=='01' else '01')+id[2:]
        old_folder=new_folder='contents/'+id.upper()
        old=card/old_root/old_folder
        destination=card/destination_root/new_folder
        self=destination_root+'/launcher.nro'
        binary='test-menu' if test_install else 'menu'
        def action_on_card(action,expected=0,cut=None,app=self):
            return run(family,action,expected,cut,card=card,self=app,binary=binary).strip()

        pack=old/'mods/Local/romfs'
        record=old/'home-resources'/id/'Local'
        live=card/'sdmc:/kaihen/contents'/id/'romfs'
        original=live/'shared/manual.bin'
        unrelated=card/'sdmc:/kaihen/contents'/other_id/'romfs'/'shared/en.txt'
        observe(id,card)
        write(pack/'shared/en.txt',b'translation');write(pack/'textures/tile',b'texture')
        write(original,b'manual');write(unrelated,b'other installed title')
        marker=card/'sdmc:/iz2s/iz2sciv-sd-manifest.json'
        layout=b'{"format":"iz2sciv.sd.v1"}'
        if old_root.startswith('sdmc:/iz2s/'):
            write(marker,layout)
        assert action_on_card('list-path')==str(old.relative_to(card))
        action_on_card('apply',77,'file')
        pending=(record/'enabling').read_bytes()
        assert (live/'shared/en.txt').read_bytes()==b'translation'

        progress=destination/'saves/slot-1'/'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'/'progress.dat'
        write(progress,b'new slot data')
        action='launch' if launch else 'list-path'
        assert action_on_card(action)==('Handoff from ' if launch else '')+str(destination.relative_to(card))
        assert not (record/'enabling').exists() and not (record/'stage').exists(), (family, action, record)
        assert not (live/'shared/en.txt').exists() and not (live/'textures/tile').exists()

        # Reproduce the interruption and change routes again for refusal and retry.
        progress.unlink()
        progress.parent.rmdir()
        progress.parent.parent.rmdir()
        action_on_card('apply',77,'file')
        write(progress,b'new slot data')
        assert (record/'enabling').read_bytes()==pending
        donor=card/'sdmc:/switch/nx2-brerun/.layered'
        write(donor,b'another donor recovery')
        assert 'previous HOME resource operation' in action_on_card(action,1)
        assert donor.read_bytes()==b'another donor recovery'
        assert (record/'enabling').read_bytes()==pending and (live/'shared/en.txt').read_bytes()==b'translation'
        donor.unlink()

        if old_root.startswith('sdmc:/switch/'):
            write(marker,layout)
        else:
            marker.unlink()
        launcher=card/old_root
        moved=card/'unrelated-installation'
        launcher.rename(moved)
        launcher.symlink_to(moved, target_is_directory=True)
        assert 'HOME resource record directory' in action_on_card(action,1)
        assert (moved/record.relative_to(launcher)/'enabling').read_bytes()==pending
        assert (live/'shared/en.txt').read_bytes()==b'translation'
        launcher.unlink()
        moved.rename(launcher)

        other_install='nx2-brerun' if test_install else 'nx2-brerun-test'
        excluded=['sdmc:/switch/'+other_install, 'sdmc:/iz2s/modules/nx-brerun']
        for install in excluded:
            state=card/install/old_folder/'home-resources'/id/'ForeignInstall'
            write(state/'owner',f'BreRun HOME resources 1\n{id}\nForeignInstall\n'.encode())
            write(state/'stage/held',b'keep separate')
        if not test_install:
            custom='sdmc:/custom/launcher.nro'
            custom_data='sdmc:/custom/contents/'+id.upper()
            assert action_on_card('list-path',app=custom)==custom_data
            assert (record/'enabling').read_bytes()==pending

        message=action_on_card(action)
        assert message==('Handoff from ' if launch else '')+str(destination.relative_to(card))
        assert not (record/'enabling').exists() and not (record/'stage').exists(), (family, action, record)
        assert not (live/'shared/en.txt').exists() and not (live/'textures/tile').exists()
        assert original.read_bytes()==b'manual' and unrelated.read_bytes()==b'other installed title'
        assert progress.read_bytes()==b'new slot data'
        for install in excluded:
            assert (card/install/old_folder/'home-resources'/id/'ForeignInstall/stage/held').read_bytes()==b'keep separate'

    for test_install in (False,True):
        install='nx2-brerun-test' if test_install else 'nx2-brerun'
        kaihen='sdmc:/switch/'+install
        iz2s='sdmc:/iz2s/modules/'+install
        for family in ('01','04'):
            switched_root(family,kaihen,iz2s,launch=False,test_install=test_install)
            switched_root(family,iz2s,kaihen,launch=True,test_install=test_install)

    def committed_pack(family, old_root, new_root, *, test_install, reverse):
        card=tmp/f'active-{family}-{test_install}-{reverse}-{old_root==new_root}'
        id=family+'0013c00e930000'
        prefix=canonical='contents/'+id.upper()
        old=card/old_root/(prefix if reverse else canonical)
        new=card/new_root/(canonical if reverse else prefix)
        binary='test-menu' if test_install else 'menu'
        live=card/'sdmc:/kaihen/contents'/id/'romfs'
        def action(name,expected=0,select=None):
            return run(family,name,expected,card=card,binary=binary,select=select)
        def row(active, data):
            return f'Local {active} {data.relative_to(card)}\n'

        if reverse:
            write(card/'sdmc:/iz2s/iz2sciv-sd-manifest.json',b'{"format":"iz2sciv.sd.v1"}')
        observe(id,card)
        original=live/'common/manual.bin'
        old_file=live/'common/old.txt'
        new_file=live/'common/new.txt'
        first_record=old/'home-resources'/id/'Local/active'
        second_record=new/'home-resources'/id/'Local/active'
        write(original,b'manual')
        other_install='nx2-brerun' if test_install else 'nx2-brerun-test'
        separate=card/'sdmc:/switch'/other_install/canonical
        write(separate/'mods/Local/romfs/common/separate.txt',b'other installation')
        run(family,'apply',card=card,binary='menu' if test_install else 'test-menu')
        separate_record=separate/'home-resources'/id/'Local/active'
        separate_plan=separate_record.read_bytes()
        write(old/'mods/Local/romfs/common/old.txt',b'older managed copy')
        assert action('list-origins')==row(0,old)
        action('apply')
        assert action('list-origins')==row(1,old)
        first=first_record.read_bytes()
        directories=(first_record.parent/'directories').read_bytes()

        write(new/'saves/slot-1/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/progress.dat',b'new slot data')
        write(new/'mods/Local/romfs/common/old.txt',b'conflicting source')
        write(new/'profiles/selection.txt',b'/slot=1\nLocal\n')
        assert action('list-path').strip()==str(new.relative_to(card))
        assert action('list-origins')==row(0,new)+row(1,old)
        assert 'Another mod owns' in action('apply',1,select=new)
        assert not second_record.exists() and first_record.read_bytes()==first
        (new/'mods/Local/romfs/common/old.txt').unlink()
        write(new/'mods/Local/romfs/common/new.txt',b'newer managed copy')
        action('apply',select=new)
        second=second_record.read_bytes()
        assert action('list-origins')==row(1,new)+row(1,old)

        for moment in ('withdraw-review','withdraw-confirm','replace-confirm'):
            if moment=='replace-confirm':
                # A valid-looking owner revision changes after the user reviews the old one.
                write(first_record.with_suffix('.replacement'),second)
            assert 'changed' in action(moment,1,select=old)
            first_record.with_suffix('.saved').replace(first_record)
            assert first_record.read_bytes()==first and second_record.read_bytes()==second
            assert (first_record.parent/'directories').read_bytes()==directories
            assert old_file.read_bytes()==b'older managed copy' and new_file.read_bytes()==b'newer managed copy'
        assert 'revision' in action('changed',1,select=old)
        assert 'revision' in action('other-game',1,select=old)
        observe(id,card)

        # The old managed record remains removable without its original source tree.
        (old/'mods/Local').rename(old/'moved-source')
        action('apply',select=old)
        assert action('list-origins')==row(1,new)
        assert not first_record.exists() and not old_file.exists()
        assert second_record.read_bytes()==second and new_file.read_bytes()==b'newer managed copy'
        assert original.read_bytes()==b'manual' and (new/'profiles/selection.txt').read_bytes()==b'/slot=1\nLocal\n'
        action('apply',select=new)
        assert action('list-origins')==row(0,new)
        assert not new_file.exists() and original.read_bytes()==b'manual'
        assert separate_record.read_bytes()==separate_plan
        assert (live/'common/separate.txt').read_bytes()==b'other installation'

    for test_install in (False,True):
        suffix='nx2-brerun-test' if test_install else 'nx2-brerun'
        kaihen='sdmc:/switch/'+suffix
        iz2s='sdmc:/iz2s/modules/'+suffix
        for family in ('01','04'):
            committed_pack(family,kaihen,iz2s,test_install=test_install,reverse=False)
            committed_pack(family,iz2s,kaihen,test_install=test_install,reverse=True)
print('HOME input, exact revisions, cross-layout recovery, disjoint same-name packs and stale selection refusals passed.')
