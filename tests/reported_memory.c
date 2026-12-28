#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "memory_fixture.h"
#include "settings.h"
#include "game_memory.h"
#include "direct_room.h"

int main(void) {
    char dir[] = "/tmp/brerun-reported-XXXXXX", self[160], cfg[192], game[160];
    assert(mkdtemp(dir));
    snprintf(self, sizeof self, "%s/nx2-brerun.nro", dir);
    const uint64_t id = IZ_OCARINA_TITLE_ID;
    assert(iz_game_data_path(self, id, game, sizeof game));
    snprintf(cfg, sizeof cfg, "%s/loader.cfg", game);
    IzGameSettings defaults = iz_load_game_settings(self, id, false);
    assert(defaults.reported_mib == 0);
    bool automatic=false, fitted=false;
    const uint64_t host=UINT64_C(0x0400230000123000);
    _Static_assert(sizeof(BrRun)==176 && offsetof(BrRun,read_bytes)==96, "check session format");
    assert(iz_direct_initial_room(self,UINT64_C(0x0400123456789000),&automatic,host,&fitted)==272 && automatic);
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272);
    assert(iz_direct_initial_room(self,IZ_SPORTS_RESORT_TITLE_ID,&automatic,host,&fitted)==384);
    assert(iz_room_from_args("--nup=abcd room=auto272 --profile=abcd")==272);
    assert(iz_room_from_args("room=auto272")==384);
    assert(iz_room_from_args("--nup=ab room=fit264")==264);
    assert(iz_room_from_args("--nup=ab room=fit263")==384);
    assert(iz_room_from_args("--nup=ab room=fit268")==384);
    assert(iz_room_from_args("--nup=ab room=fit264invalid")==384);
    assert(iz_room_from_args("room=fit264")==384);
    assert(iz_room_from_args("--nup=abcd room=270")==384);
    assert(iz_room_from_args("--nup=ab room=272")==384);
    assert(iz_room_from_args("--nup=ab room=auto272")==272);
    assert(iz_room_from_args("--nup=ab room=auto264")==264);
    assert(iz_room_from_args("--nup=ab room=auto269")==384);
    assert(iz_room_from_args("--nup=ab room=auto3073")==384);
    assert(!iz_room_hint(0) && !iz_room_hint(UINT64_MAX));
    assert(iz_room_hint(96u<<20)==(IZ_ROOM_HINT|264));
    assert(iz_room_hint((96u<<20)+1)==(IZ_ROOM_HINT|272));
    IzLaunchError report={.title=id,.room_auto=true,.room=272,.exefs={IZ_EXEFS_CHECK_TOTAL,105u<<20,104u<<20}};
    assert(iz_auto_bss_room(&report)==386);
    report.room_auto=false;report.room=386; assert(!iz_auto_bss_room(&report));
    report.room=272; report.title=0; assert(!iz_auto_bss_room(&report));
    IzGameSettings configured=defaults;
    configured.exefs_budget=128;
    assert(iz_save_game_settings(self,id,false,&configured));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==384);
    configured=defaults;configured.room=512;
    assert(iz_save_game_settings(self,id,false,&configured));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==512);
    configured=defaults;configured.learned.enabled=true;
    assert(iz_save_game_settings(self,id,false,&configured));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==384);
    uint64_t physical = UINT64_C(8958) << 20;
    assert(iz_visible_game_heap(0, physical) == physical);
    for (unsigned setting = IZ_REPORTED_MIN_MIB; setting <= IZ_REPORTED_MAX_MIB; setting += 128) {
        IzGameSettings chosen = defaults;
        chosen.reported_mib = setting;
        assert(iz_save_game_settings(self, id, false, &chosen));
        assert(iz_game_reported_mib(self, id) == setting);
        assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==384);
        assert(iz_load_game_settings(self, id, false).reported_mib == setting);
        assert(iz_visible_game_heap(setting, physical) == (uint64_t)setting << 20);
    }
    IzGameSettings invalid = defaults;
    invalid.reported_mib = IZ_REPORTED_MAX_MIB + 1;
    assert(!iz_save_game_settings(self, id, false, &invalid));
    invalid.reported_mib = IZ_REPORTED_MIN_MIB;
    assert(!iz_save_game_settings(self, id, true, &invalid));
    assert(!iz_load_game_settings(self, id, true).reported_mib);
    FILE *f = fopen(cfg, "a");
    assert(f && fputs("reported_mib=12289\nreported_mib=512\nreported_mib=-2\n", f) >= 0 && !fclose(f));
    assert(iz_game_reported_mib(self, id) == IZ_REPORTED_MAX_MIB);
    assert(iz_save_game_settings(self, id, false, &defaults));
    assert(!iz_game_reported_mib(self, id));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272);
    assert(iz_step_reported_mib(0, -128) == 0);
    assert(iz_step_reported_mib(0, 1024) == 2048);
    assert(iz_step_reported_mib(2048, -128) == 0);
    assert(iz_step_reported_mib(2176, -1024) == 2048);
    assert(iz_step_reported_mib(2176, 1024) == 3200);
    assert(iz_step_reported_mib(12288, 128) == 12288);
    BrRun saved={.title=id,.state=BR_RUN_END};
    char path[512];
    assert(br_run_save(game,&saved));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && automatic);
    for (unsigned bytes=1;bytes<=700;bytes+=23) {
        saved.room_hint=iz_room_hint((uint64_t)bytes<<20);
        assert(br_run_save(game,&saved));
        const unsigned n=iz_direct_initial_room(self,id,&automatic,host,&fitted);
        assert(automatic && n>=bytes+IZ_ROOM_OVERHEAD_MIB && !(n%8));
        assert(n==IZ_ROOM_AUTO_MIN || n<bytes+IZ_ROOM_OVERHEAD_MIB+8);
    }
    saved.room_hint=iz_room_hint(101u<<20);
    saved.host=host; saved.seconds=14; saved.samples=600; saved.timing=18; saved.read_bytes=12345;
    const uint64_t spare=128ull<<20;
    assert(iz_measured_hint(&saved,spare-1,272,false)==saved.room_hint);
    assert(iz_measured_hint(&saved,spare,272,false)==(IZ_ROOM_FIT|272));
    assert(iz_measured_hint(&saved,120ull<<20,264,true)==(IZ_ROOM_FIT|272));
    assert(iz_measured_hint(&saved,(120ull<<20)-1,264,true)==saved.room_hint);
    assert(iz_measured_hint(&saved,spare,280,true)==saved.room_hint);
    saved.room_hint=IZ_ROOM_FIT|272;
    assert(br_run_save(game,&saved));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==264 && fitted && automatic);
    assert(iz_direct_initial_room(self,id,&automatic,host+1,&fitted)==272 && !fitted);
    // The fallback report is useful to the UI, but an incomplete newer
    // report must never reinstate its memory credit after a failed launch.
    BrRun fault=saved;
    fault.state=BR_RUN_FAULT;
    fault.room_hint=IZ_ROOM_HINT|272;
    assert(br_run_save(game,&fault));
    assert(br_run_path(path,sizeof path,game,fault.serial&1));
    assert(!truncate(path,41));
    assert(br_run_read(game,id,false).serial==saved.serial);
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && !fitted);
    assert(!unlink(path));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && !fitted);
    for(unsigned i=0;i<5;i++) {
        BrRun peer=fault;
        if(i==0) peer.serial-=4; // valid checksum but a non-consecutive pair
        if(i==1) peer.title+=4096;
        if(i==2) peer.classic=1;
        if(i==3) peer.serial-=1; // wrong alternating file
        peer.checksum=br_run_sum(&peer);
        if(i==4) peer.checksum^=1;
        FILE *out=fopen(path,"wb");
        assert(out && fwrite(&peer,1,sizeof peer,out)==sizeof peer && !fclose(out));
        assert(br_run_read(game,id,false).serial==saved.serial);
        assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && !fitted);
    }
    assert(!unlink(path) && !symlink("loader.cfg",path));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && !fitted);
    assert(!unlink(path));
    assert(br_run_save(game,&saved));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==264 && fitted);
    for (int i=0;i<5;i++) {
        BrRun bad=saved;
        if(i==0) bad.state=BR_RUN_FAULT;
        if(i==1) bad.seconds=11;
        if(i==2) bad.samples=179;
        if(i==3) bad.read_errors=1;
        if(i==4) bad.read_bytes=0;
        assert(br_run_save(game,&bad));
        saved.serial=bad.serial;
        assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && !fitted);
    }
    saved.room_hint=IZ_ROOM_FIT|264;
    assert(br_run_save(game,&saved));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==264 && !fitted);
    saved.room_hint=IZ_ROOM_HINT|24;
    assert(br_run_save(game,&saved));
    assert(iz_direct_initial_room(self,id,&automatic,host,&fitted)==272 && automatic);
    for(unsigned i=0;i<2;i++) {assert(br_run_path(path,sizeof path,game,i));assert(!unlink(path));}
    // A long comment used to be split at 127 bytes and its tail treated
    // as a second setting. Read the menu and individual launch settings alike.
    FILE *stream=fopen(cfg,"wb");
    assert(stream);
    fprintf(stream,"room=512\nexefs=184\ndlc=on\ndirect_slot=3\nnvnnative=on\n"
                   "direct_menu=off\ndirect_panel=on\ndirect_hud=4\ndirect_learning=on 8992 1 0\n"
                   "reported_mib=8992\n#%0126u%s\n#%0126u%s\n#%0126u%s\n"
                   "language=ru\r\ndirect_slot=6",0,"dlc=off",0,"direct_panel=off",0,"room=640");
    assert(!fclose(stream));
    char chosen[704];
    IzGameSettings snapshot;
    assert(iz_game_settings_snapshot(self,id,false,chosen,sizeof chosen,&snapshot));
    assert(!strcmp(chosen,game) && snapshot.room==512 && snapshot.exefs_budget==184);
    assert(snapshot.dlc_enabled && snapshot.native_nvn && snapshot.direct_slot==6);
    assert(snapshot.hud==4 && snapshot.menu_override==IZ_FORCE_OFF && snapshot.hud_override==IZ_FORCE_ON);
    assert(snapshot.language==IZ_LANGUAGE_RUSSIAN && snapshot.reported_mib==8992);
    assert(snapshot.learned.enabled && snapshot.learned.next==8992 && snapshot.learned.good_mask==1);
    assert(iz_game_room(self,id)==snapshot.room && iz_game_dlc(self,id)==snapshot.dlc_enabled);
    assert(iz_game_direct_slot(self,id)==snapshot.direct_slot && iz_game_hud(self,id)==snapshot.hud);
    // An unreadable file must not open the editor with a replacement profile.
    for (int kind=0;kind<3;kind++) {
        stream=fopen(cfg,"wb"); assert(stream);
        if (!kind) fprintf(stream,"direct_slot=0\n");
        if (kind==1) fprintf(stream,"dlc=off%croom=448\ndirect_slot=3\n",0);
        if (kind==2) fprintf(stream,"#%0650u%s\ndirect_slot=1\n",0,"direct_slot=1");
        assert(!fclose(stream));
        assert(!iz_game_settings_snapshot(self,id,false,chosen,sizeof chosen,&snapshot));
        assert(snapshot.direct_slot==6 && snapshot.dlc_enabled);
        bool route,custom;
        if (kind) {
            assert(!iz_read_nup_launch(self,id,&route,&custom));
            bool enabled;
            assert(!iz_read_game_dlc(self,id,&enabled) && !iz_game_dlc(self,id));
            assert(!iz_game_direct_slot(self,id));
            assert(!iz_set_game_dlc(self,id,true));
            assert(!iz_game_settings_snapshot(self,id,false,chosen,sizeof chosen,&snapshot));
        }
    }
    remove_memory_fixture(dir, game, cfg);
}
