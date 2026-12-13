// SPDX-License-Identifier: GPL-2.0-or-later
#include "layered/session.h"
#include "layered/save_slot.h"
unsigned iz_layered_initial_slot(const char *app,uint64_t id,const char *dir,unsigned slot,unsigned own) {
    (void)app; (void)id; (void)dir; (void)own; return slot;
}
#include "layered/save_slot.h"
#include "settings.h"
#include "external_cache.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static uint64_t host_pid = 81;
static int kind = 1, binding = 3, folder_reads, archive_reads;
static bool saved = true, broken = false;
static uint64_t armGetSystemTick(void) { return 100; }
void lfs_support(LfsSupport *out) {
    *out = (LfsSupport){.answered=1,.protocol=14,.usable=1,.ready_host_pid=host_pid};
}
bool iz_external_cache_path(const char *folder,uint64_t title) { return title && !strcmp(folder,"sdmc:/cache"); }
bool iz_layered_external_folder(const char *folder,const IzExternalGame *game,IzLayeredMetadata *out) {
    assert(!strcmp(folder,"sdmc:/cache"));
    *out=(IzLayeredMetadata){.kind=kind,.title=game->title,.bytes=game->image_bytes,.romfs_parts=game->parts};
    return !broken;
}
bool iz_layered_game_data(const char *app,uint64_t title,bool switch1,char *out,size_t cap) {
    assert(title && app);
    return snprintf(out,cap,"%s",switch1 ? "switch1" : "native") < (int)cap;
}
int iz_modsets_binding(const char *folder) { assert(*folder); return binding; }
bool iz_app_data_path(const char *app,const char *leaf,char *out,size_t cap) {
    assert(app); return snprintf(out,cap,"%s",leaf) < (int)cap;
}
IzLibrarySettings iz_load_library_settings(void) { return (IzLibrarySettings){.save_slot=2}; }
static const char *read_failure;
IzLayeredConfigStatus iz_layered_settings_load(const char *folder,IzLayeredSettings *out) {
    *out=(IzLayeredSettings){.method=IZ_LAYERED_DIRECT,.mode=IZ_DONOR_TITLE,.donor=99,.self=true,.slot=4};
    if (read_failure && !strcmp(folder,read_failure)) return IZ_CONFIG_ERROR;
    return !strcmp(folder,".launch") || saved ? IZ_CONFIG_READY : IZ_CONFIG_MISSING;
}
bool iz_find_import_keys(const char *app,char *out,size_t cap) { (void)app;(void)out;(void)cap; ++archive_reads; return false; }
bool iz_layered_switch_pinned(uint64_t id) { (void)id; return false; }
static void read_folder(IzLayeredSession *l,const char *app,const char *path) {
    (void)l; (void)app; (void)path; ++folder_reads;
}
static void read_extraction(IzLayeredSession *l,const char *app) { (void)l; (void)app; ++archive_reads; }
static void find_launch_slots(IzLayeredSession *l) { strcpy(l->slot,"selected slot"); }
uint64_t iz_layered_slot_size(const char *slot) { assert(*slot); return 0; }
#include "external_session_functions.inc"

int main(void) {
    IzLayeredSession l={.paths_grant={81,14},.preview_ready=true,.nsz=true,.archive=true,.direct=true};
    IzExternalGame game={.folder="/Games/Prepared",.title=UINT64_C(0x0100000000010000),.image_bytes=100,.parts=2,.kind=1};
    IzPathHost consent = {81,14};
    char endpoint[]="192.0.2.1:1234";
    assert(!iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_PC,endpoint,consent));
    assert(!l.nsz && !l.archive && !l.direct && !l.preview_ready && !l.path[0] && l.support.confirmed_paths);
    assert(!folder_reads && !archive_reads && l.settings.method==IZ_LAYERED_DIRECT);
    assert(!strcmp(l.data,"switch1") && !strcmp(l.name,"Prepared") && l.profile_slot==3 && iz_layered_effective_slot(&l)==3);
    memset(endpoint,0,sizeof endpoint);
    LfsGame request=make_request(&l);
    assert(request.external && request.external!=&game && request.external->title==game.title && request.content_parts==2);
    assert(!strcmp(request.external_endpoint,"192.0.2.1:1234") && !request.romfs_source && request.confirmed_paths);
    l.paths_grant = (IzPathHost){0};
    game.kind=kind=4;
    saved=false;
    assert(!iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,NULL,consent));
    request=make_request(&l);
    assert(request.require_known_bits && !request.external_endpoint && l.settings.slot==2 && !l.settings.self &&
           l.settings.mode==IZ_DONOR_AUTO && !l.settings.donor);
    kind=3; game.kind=1;
    assert(!iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,"",consent));
    assert(!strcmp(l.data,"native") && !iz_layered_switch1_data(&l));
    iz_layered_open(&l,"self","sdmc:/ordinary","SD game",game.title,false,true,false);
    request=make_request(&l);
    assert(!request.external && !request.external_endpoint && l.direct && folder_reads==1 && !archive_reads);
    assert(!l.paths_grant.pid && !l.external_grant.pid && !request.confirmed_paths);
    read_failure="native";
    iz_layered_open(&l,"self","sdmc:/ordinary","SD game",game.title,false,true,false);
    assert(l.settings_unreadable && l.screen==IZ_LFS_MESSAGE && strstr(l.message,"layered.cfg"));
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,NULL,consent)==EIO);
    assert(!l.external.title && !l.folder[0]);
    read_failure=".launch";
    iz_layered_open(&l,"self","sdmc:/ordinary","SD game",game.title,false,true,false);
    assert(l.settings_unreadable && l.screen==IZ_LFS_MESSAGE);
    saved=true;
    iz_layered_open(&l,"self","sdmc:/ordinary","SD game",game.title,false,true,false);
    assert(!l.settings_unreadable && l.settings.slot==4);
    read_failure=NULL; saved=false;
    broken=true;
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,NULL,consent)==EBADMSG);
    assert(!l.external.title && !l.folder[0] && !l.direct);
    broken=false;
    binding=-1;
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,NULL,consent)==EIO && !l.external.title);
    binding=0;
    assert(iz_layered_external_begin(&l,"self",&game,"outside",IZ_EXTERNAL_USB,NULL,consent)==EINVAL);
    char path[300]; memset(path,'x',sizeof path); path[sizeof path-1]=0;
    assert(iz_layered_external_begin(&l,"self",&game,path,IZ_EXTERNAL_USB,NULL,consent)==ENAMETOOLONG);
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_PC,NULL,consent)==EINVAL);
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,"192.0.2.1",consent)==EINVAL);
    IzExternalOptions options={.kind=3,.aspace=-1,.name="An Edition"};
    saved=true;
    l.paths_grant=(IzPathHost){0};
    assert(!iz_layered_external_options_begin(&l,"self",&game,&options));
    assert(l.settings_only && !l.folder[0] && !l.external_grant.pid && !l.paths_grant.pid && !l.direct);
    assert(!strcmp(l.data,"native") && !strcmp(l.name,"An Edition") && l.settings.method==IZ_LAYERED_DIRECT && l.settings.slot==4);
    assert(l.cursor==IZ_LAYERED_DONOR_ROW && iz_layered_row_visible(&l,IZ_LAYERED_DONOR_ROW));
    assert(iz_layered_row_visible(&l,IZ_LAYERED_MODS_ROW) && !iz_layered_row_visible(&l,IZ_LAYERED_KEEP_ROW));
    assert(!iz_layered_row_visible(&l,IZ_LAYERED_ROMFS_ROW) && !iz_layered_row_visible(&l,IZ_LAYERED_START_ROW));
    assert(!iz_layered_row_visible(&l,IZ_LAYERED_PATCHES_ROW) && !iz_layered_row_visible(&l,IZ_LAYERED_METHOD_ROW));
    game.kind=options.kind=4; options.aspace=3; binding=5;
    assert(!iz_layered_external_options_begin(&l,"self",&game,&options));
    assert(!strcmp(l.data,"switch1") && l.metadata.aspace==3 && !iz_layered_row_visible(&l,IZ_LAYERED_STANDIN_ROW));
    l.screen=IZ_LFS_SAVED_DATA;
    assert(iz_layered_effective_slot(&l)==5 && iz_layered_row_visible(&l,IZ_LAYERED_SLOT_ROW));
    assert(!iz_layered_row_visible(&l,IZ_LAYERED_SD_ROW) && !iz_layered_row_visible(&l,IZ_LAYERED_IMPORT_ROW));
    options.aspace=-1;
    assert(iz_layered_external_options_begin(&l,"self",&game,&options)==EINVAL && !l.external.title);
    game.kind=1;
    host_pid++;
    assert(iz_layered_external_begin(&l,"self",&game,"sdmc:/cache",IZ_EXTERNAL_USB,NULL,consent)==EACCES);
    assert(!l.paths_grant.pid && !l.external.title);
    puts("External session preserved SD settings, checked the live grant and cleared prior launch state.");
}
