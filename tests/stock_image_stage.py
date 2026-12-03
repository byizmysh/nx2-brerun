"""Run stock image staging and recovery on disposable host SD trees."""
import os
from pathlib import Path
import subprocess
from layered_stage_errors import ROOT, RUN, CORE, HARNESS, function, section


def compile_stock_harness(tmp, cc):
    # Keep real journal, movement and owned image operations. Simulate the
    # console save service so the guest export and donor restore are distinguishable.
    src = HARNESS[:HARNESS.index('static int flow_put_back(')]
    src += section(CORE, 'enum { SAVE_DIGEST_SIZE', '\ntypedef struct {')
    src += r'''
#include "layered/launch_observation.h"
#include "layered/return_snapshot.h"
#include "layered/prepared_romfs.h"
#include "layered/modsets.h"
#define FLOW_STATE "sdmc:/nx2-flow/test-state"
#define FLOW_STATE_PREVIOUS FLOW_STATE ".previous"
#define SAVES_ROOT "saves"
#define stand_in_out(...) true
#define card_saves_for(...) (getenv("DIRECT") != NULL)
static char recovery_save_warning[300];
#define flow_check_direct_saves(...) ((void)snprintf(recovery_save_warning,sizeof recovery_save_warning,"%s",getenv("WARN") ? "Save audit unavailable." : ""))
static int swap_out_dir_mode(u64 donor, const char *slot, const char *root, SaveRecoveryMode mode, unsigned version) {
    if (!getenv("SAVE_EXCHANGE") || donor != 0x1000 || strcmp(root, SAVES_ROOT) || !version) abort();
    if (mode == SAVE_LEGACY_EXPORT) {
        char exported[512];
        if (snprintf(exported, sizeof exported, "%s/guest-export", slot) >= (int)sizeof exported) abort();
        FILE *file = fopen(exported, "wb");
        if (!file || fputs("guest save from donor", file) < 0 || fclose(file)) abort();
    }
    const char *cut = getenv("CUT");
    if (cut && !strcmp(cut, "save-restore")) _Exit(87);
    return 0;
}
#define iz_layered_restore_game_sdk(...) (abort(),false)
#define iz_native_resource_restore(...) (abort(),false)
#define iz_patch_prepare_selection(...) (abort(),false)
#define remove_generated_dir(...) (abort(),false)
#define copy_tree(...) abort()
'''
    src += section(RUN,'enum { FLOW_ROMFS_SOURCE_CAPACITY','#define FLOW_STATE_PREVIOUS')
    for name in ('exists','is_dir','listed_in','listed_path'):
        src += function(CORE,'static int '+name+'(')
    src += function(CORE,'static bool clear_state(')
    for declaration in ('static bool switch_romfs_source(','static int state_write(','static int state_read(',
                        'static int move_back(','static int flow_clear_state(','static bool flow_home_ready(',
                        'static int flow_restore_files(','static void flow_record_recovery(','static int flow_recover(','static int flow_put_back(','static int stage_error('):
        src += function(RUN,declaration)
    src += section(RUN,'typedef struct {\n    FlowState *state;','static bool copy_modset')
    src += 'static bool copy_modset(void *ctx,const char *path,bool flat) {abort();}\n'
    src += function(RUN, 'static int move_in(')
    src += r'''
int iz_stock_harness(const char *action,const char *home,const char *data) {
    if (!strcmp(action,"restore")) {
        IzReturnSnapshot pending={0}, offer={0};
        if (flow_recover(getenv("ROLLBACK")!=NULL,&pending)) return 1;
        iz_queue_return_snapshot(pending.nonce ? &pending : NULL);
        bool show=iz_take_return_snapshot_offer(&offer);
        printf("foreground offer %u slot %u\n",(unsigned)show,offer.slot);
        if (iz_take_return_snapshot_offer(&offer)) abort();
        return 0;
    }
    char slot[256];
    if (getenv("BARE_SLOT")) snprintf(slot,sizeof slot,"%s/save-lfs",data);
    else snprintf(slot,sizeof slot,"%s/save-lfs-%s",data,getenv("SLOT") ? getenv("SLOT") : "1");
    game.home=home; game.data=data; game.saves=slot; game.romfs_source=getenv("BORROW");
    game.title=UINT64_C(0x0100000000010000); game.attempt=17;
    game.recovery_nonce=getenv("NONCE") ? strtoull(getenv("NONCE"),NULL,16) : 0;
    game.standard_whole=!getenv("OLD"); game.whole=1;
    if (!strcmp(action,"report")) {
        bool unresolved = getenv("UNRESOLVED") != NULL;
        LfsPreview preview = {.donor=unresolved ? 0 : 0x1000,.sdsaves=getenv("DIRECT")!=NULL};
        return !iz_write_launch_observation(&game,&preview,preview.donor,NULL,NULL,"Fixture launch.","No user mods.",getenv("HANDOFF")!=NULL);
    }
    if (!strcmp(action,"receipt")) {
        char path[512], raw[4096], detail[320];
        snprintf(path,sizeof path,"%s/" IZ_LAST_LAUNCH_LOG,data);
        if (getenv("OFFER")) {
            IzReturnSnapshot offer={0};
            bool available=iz_return_snapshot_offer(path,game.title,&offer);
            printf("offer %u slot %u\n",(unsigned)available,offer.slot);
            if (getenv("CONFIRM") && available) {
                if (getenv("WRONG_NONCE")) offer.nonce++;
                if (getenv("WRONG_SLOT")) offer.slot=offer.slot%9+1;
                IzSaveBackupResult result=iz_commit_return_snapshot(&offer,detail,sizeof detail);
                printf("copy %u: %s\n",(unsigned)result,detail);
            }
            return 0;
        }
        FILE *f=fopen(path,"rb");
        if (!f) return 1;
        size_t n=fread(raw,1,sizeof raw-1,f);
        if (!feof(f) || ferror(f) || fclose(f)) return 1;
        raw[n]=0;
        if (getenv("EXPORT")) {
            IzDiagnosticLog view = {0};
            const char *error;
            char name[IZ_LOG_EXPORT_NAME_CAP];
            if (!iz_read_diagnostic_log(path,&view,&error)) return 1;
            iz_append_launch_recovery(path,game.title,&view);
            bool ok=iz_export_diagnostic_view(&view,"exports","Fixture","Last Launch",name);
            free(view.text);
            if (!ok) return 1;
        }
        IzRecoveryPhase p=iz_read_recovery(path,raw,game.title,detail,sizeof detail);
        printf("%d\n%s\n%s\n",p,iz_recovery_description(p) ? iz_recovery_description(p) : "legacy",detail);
        return 0;
    }
    FlowState state;
    int result=move_in(0x1000,0x1000,&state);
    if (!result && getenv("SAVE_EXCHANGE")) {
        state.donor = 0x1000;
        state.saves = state.save_roster = 1;
        result = state_write(&state);
    }
    if (result<0) fprintf(stderr,"%s\n",why);
    return result<0;
}
'''
    file = tmp/'stock.c'; obj=tmp/'stock.o'; file.write_text(src)
    subprocess.run(cc+['-c',file,'-o',obj],cwd=ROOT,check=True)
    return obj


def check_stock_launch(tmp,exe,synthetic,read_image):
    for short, install, split in [('kaihen','switch/nx2-brerun',False),('iz2s','iz2s/modules/nx2-brerun',True)]:
        card=tmp/('card-'+short); card.mkdir()
        sd=Path('sdmc:')
        data=sd/install/'nsz-0100000000010000-layeredfs'; home=sd/'guest'
        donor=sd/'kaihen/contents/0000000000001000'; state=card/sd/'nx2-flow/test-state'
        cache=data/'.brerun-resource-cache-v1/active/romfs.bin'
        save='save-lfs-1' if split else 'save-lfs'
        def put(path,contents):
            out=card/path;out.parent.mkdir(parents=True,exist_ok=True);out.write_bytes(contents)
        def run(action,rc=0,app_data=data,**env):
            result=subprocess.run([exe,action,str(home),str(app_data)],cwd=card,capture_output=True,text=True,
                                  env={**os.environ,**({} if split else {'BARE_SLOT':'1'}),**env})
            assert result.returncode==rc,(action,env,rc,result.returncode,result.stdout,result.stderr)
        base=synthetic({'orig':b'x'*(25000 if split else 20),'shared':b'base'})
        update=synthetic({'shared':b'update','updated':b'present'})
        put(home/'romfs.bin',base);put(home/'romfs.layer.bin',update);put(home/'exefs/main',b'guest code')
        put(home/'romfs/shared',b'loose');put(home/'romfs.whole',b'original marker')
        put(data/'mods/shared',b'chosen mod');put(data/save/'user/save',b'progress')
        put(donor/'romfs/donor.txt',b'donor resource')
        run('build')
        assert (card/cache).is_dir()==split
        run('stage',1,NO_ROOM='1')
        assert not state.exists() and (card/cache).exists()
        for stop in ('stock-staged',None):
            run('stage',86 if stop else 0,**({'CUT':stop} if stop else {}))
            assert 'romfs_source\tprepared-image-v1\n' in state.read_text()
            assert not (card/cache).exists()
            assert read_image(card/donor/'romfs.bin')['shared']==b'chosen mod'
            assert (card/home/'romfs.bin').read_bytes()==base and (card/home/'romfs.layer.bin').read_bytes()==update
            assert (card/home/'romfs.whole').read_bytes()==b'original marker'
            if not stop:
                original_journal=state.read_bytes()
                stripped=original_journal.replace(b'romfs_source\tprepared-image-v1\n',b'')
                state.write_bytes(stripped); run('restore',1)
                assert not (card/cache).exists() and (card/donor/'romfs.bin').exists()
                state.write_bytes(original_journal)
                assert (card/donor/'romfs.replace').read_bytes()==b''
                assert not (card/donor/'romfs').exists() and not (card/donor/'nx2.ini').exists()
                # A replacement at the cache destination must never be overwritten.
                put(cache,b'foreign');run('restore',1); assert (card/cache).read_bytes()==b'foreign'
                (card/cache).unlink()
                # An edited staged image must stay available for inspection and retry.
                checked=card/donor/'romfs.bin'
                if split: checked=checked/'00'
                before=checked.read_bytes(); checked.write_bytes(b'!'+before[1:])
                run('restore',1); assert checked.read_bytes()[0]==ord('!')
                checked.write_bytes(before)
            run('restore',86,CUT='stock-returned')
            run('restore')
            assert not state.exists() and read_image(card/cache)['updated']==b'present'
            assert (card/donor/'romfs/donor.txt').read_bytes()==b'donor resource'
            assert (card/home/'exefs/main').read_bytes()==b'guest code'
            assert (card/data/save/'user/save').read_bytes()==b'progress'
        # An unconfirmed older host retains its ordinary base/loose overlay route.
        run('stage',OLD='1')
        assert b'romfs_loan' not in state.read_bytes() and (card/cache).exists()
        assert (card/donor/'romfs.bin').read_bytes()==base
        run('restore')
        assert (card/home/'romfs.bin').read_bytes()==base and (card/cache).exists()
        exchange={'OLD':'1','SAVE_EXCHANGE':'1'}
        live=card/data/save/'user/save'
        exported=card/data/save/'guest-export'
        pending=state.with_suffix('.tmp')
        run('stage',**exchange)
        run('restore',ROLLBACK='1',**exchange)
        assert not exported.exists(), 'Rollback exported a guest save although launch was cancelled'
        run('stage',**exchange)
        before=state.read_bytes()
        assert b'\nsaves\t1\n' in before
        pending.mkdir()
        run('restore',1,ROLLBACK='1',**exchange)
        assert state.read_bytes()==before and not exported.exists()
        assert (card/donor/'exefs/main').read_bytes()==b'guest code'
        pending.rmdir()
        run('restore',87,ROLLBACK='1',CUT='save-restore',**exchange)
        assert b'\nsaves\t2\n' in state.read_bytes() and not exported.exists()
        # A fresh launcher process must still use donor-only rollback.
        run('restore',**exchange)
        assert not state.exists() and not exported.exists() and live.read_bytes()==b'progress'
        assert (card/donor/'romfs/donor.txt').read_bytes()==b'donor resource'
        run('stage',**exchange)
        run('restore',**exchange)
        assert not state.exists() and exported.read_bytes()==b'guest save from donor'
        assert live.read_bytes()==b'progress'
        # If the global journal could not be replaced, the completed rollback
        # intent still belongs to the slot recorded by that journal.
        exported.unlink()
        cancelled={**exchange,'NONCE':'c010'}
        run('report',**cancelled)
        run('stage',**cancelled)
        before=state.read_bytes()
        pending.mkdir()
        run('restore',1,ROLLBACK='1',**cancelled)
        receipt=card/data/'last-layered-recovery.txt'
        assert b'\nrollback-incomplete\n' in receipt.read_bytes()
        assert state.read_bytes()==before and b'\nsaves\t1\n' in before
        pending.rmdir()
        alternate_install='iz2s/modules/nx2-brerun' if short=='kaihen' else 'switch/nx2-brerun'
        other=sd/alternate_install/data.name
        put(other/'save-lfs-1/unrelated/save',b'other installation progress')
        if short=='kaihen':
            put(sd/'iz2s/iz2sciv-sd-manifest.json',b'{"format":"iz2sciv.sd.v1"}')
        run('restore',app_data=other,**cancelled)
        assert not state.exists() and not exported.exists(), (short, 'Recorded cancellation exported the donor save')
        assert b'\nrolled-back\n' in receipt.read_bytes()
        assert (card/other/'save-lfs-1/unrelated/save').read_bytes()==b'other installation progress'

        cancelled={**exchange,'NONCE':'c011'}
        run('report',**cancelled)
        run('stage',**cancelled)
        before=state.read_bytes()
        run('restore',88,ROLLBACK='1',CUT='rollback-journal',**cancelled)
        assert state.read_bytes()==before and b'\nrolling-back\n' in receipt.read_bytes()
        run('restore',app_data=other,**cancelled)
        assert not state.exists() and not exported.exists() and b'\nrolled-back\n' in receipt.read_bytes()

        played={**exchange,'NONCE':'c012'}
        old_receipt=receipt.read_bytes().replace(b'\nrolled-back\n',b'\nrolling-back\n')
        run('report',**played)
        run('stage',**played)
        # A stale exact-filename receipt and a different installation must not suppress a normal export.
        receipt.write_bytes(old_receipt)
        put(other/receipt.name,old_receipt.replace(b'000000000000c011',b'000000000000c012').replace(str(data).encode(),str(other).encode()))
        run('restore',app_data=other,**played)
        assert not state.exists() and exported.read_bytes()==b'guest save from donor'
        assert (card/other/'save-lfs-1/unrelated/save').read_bytes()==b'other installation progress'
    print('Standard whole-image move, real journal recovery, space, split output and refusals passed for both SD layouts.')
    print('Save exchange honored the recorded rollback intent after a failed journal update and process cuts, including when reopening from the other layout.')
