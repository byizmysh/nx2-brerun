#include "../src/game_card.h"
#include "../src/layered/session.h"
#include "../src/settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned extra_slot_queries;
static unsigned selected_direct=4;
unsigned iz_game_direct_slot(const char *self,uint64_t id) {(void)self;(void)id;++extra_slot_queries;return selected_direct;}
bool iz_save_history_roots(const char *self, uint64_t id, bool sw1,
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], size_t *count) {
    (void)self; (void)id; (void)sw1; strcpy(roots[0],"data"); *count = 1; return true;
}
bool iz_game_save_path(const char *self,uint64_t id,char *out,size_t cap) {(void)self;(void)id;snprintf(out,cap,"%s",id==UINT64_C(0x0400000000001000) ?
    "data/contents/0400000000001000/saves/direct/slot-4" : "data/saves/direct/slot-4");return true;}
static bool prefer_layered, pref_unavailable;
bool iz_read_game_layered_launch(const char *self,uint64_t id,bool *enabled) {
    (void)self;(void)id;*enabled=prefer_layered;return !pref_unavailable;
}
static IzLayeredSettings cfg;
static bool saved = true, accessible = true;
static int reads, lookups;
bool iz_layered_settings_read(const char *dir, IzLayeredSettings *out) {
    ++reads; *out = cfg;
    return saved && strcmp(dir,"defaults");
}
bool iz_layered_game_data(const char *app,uint64_t id,bool sw1,char *out,size_t room) {
    (void)app;(void)id;(void)sw1;snprintf(out,room,"data");return accessible;
}
bool iz_app_data_path(const char *app,const char *leaf,char *out,size_t room) {
    (void)app; assert(!strcmp(leaf,".launch"));snprintf(out,room,"defaults");return true;
}
IzLibrarySettings iz_load_library_settings(void) { return (IzLibrarySettings){.save_slot=6}; }
static void names(IzSaveProfiles *profiles) {
    ++lookups;
    for (size_t i=0;i<profiles->count;++i)
        if (!strcmp(profiles->items[i].uid,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")) strcpy(profiles->items[i].nickname,"Alex");
}
static IzGameCardDetails read_card(IzLibraryEntry game) {
    IzGameCardDetails d; iz_game_card_read("app",&game,true,game.title_id,names,&d);return d;
}
#include "../src/switch1/card_content.h"
static bool import_hint(void) {
    IzGameCardDetails card={0};
    iz_game_card_direct("app",UINT64_C(0x0400000000001000),&card);
    return card.offer_import;
}

static void check_import_hint(void) {
    #define ROOT "data/contents/0400000000001000/saves"
    #define SLOT ROOT "/slot-1"
    #define PROFILE SLOT "/11111111111111111111111111111111"
    assert(!import_hint()); // both the user and shared folders are empty
    FILE *f=fopen(PROFILE "/progress","wb");
    assert(f && fputs("game",f)>=0 && !fclose(f));
    assert(import_hint());
    assert(!mkdir(SLOT "/.brerun-snapshot-pending",0700) && !import_hint());
    assert(!rmdir(SLOT "/.brerun-snapshot-pending"));
    assert(!symlink(PROFILE,SLOT "/22222222222222222222222222222222") && !import_hint());
    assert(!unlink(SLOT "/22222222222222222222222222222222"));
    assert(!unlink(PROFILE "/progress") && !import_hint());
    f=fopen(SLOT "/device/shared","wb");
    assert(f && fputs("shared",f)>=0 && !fclose(f) && import_hint());
    assert(!mkdir(ROOT "/direct",0700) && !mkdir(ROOT "/direct/slot-7",0700));
    assert(!import_hint());
    #undef PROFILE
    #undef SLOT
    #undef ROOT
}

int main(void) {
    check_import_hint();
    assert(!extra_slot_queries);
    {
        IzGameCardDetails card={0};
        IzSwitchArchivePreview m={.control_known=true};
        IzDlcList dlc={.count=3};
        dlc.rows[0].enabled=dlc.rows[1].enabled=dlc.rows[1].duplicate=true;
        strcpy((char *)m.control+0x3060,"1.0.0");
        br_card_content(&card,&m,&dlc);
        assert(!strcmp(card.active_version,"Base 1.0.0") && !strcmp(card.profile,"DLC 0/3 (update off)"));
        m.update_version=131072;
        br_card_content(&card,&m,NULL);
        assert(!strcmp(card.active_version,"Update v131072"));
        strcpy(m.update_display_version,"1.1.0");
        strcpy(card.profile,"Story");
        br_card_content(&card,&m,&dlc);
        assert(!strcmp(card.active_version,"Update 1.1.0") && !strcmp(card.profile,"DLC 1/3  / Story"));
    }
    const uint64_t id=UINT64_C(0x0100111122223000);
    IzLibraryEntry g={.title_id=id,.switch1=true}, nup={.nup=true,.title_id=id,.switch2_edition=true};
    cfg=(IzLayeredSettings){.mode=IZ_DONOR_TITLE,.donor=id+0x2000,.method=IZ_LAYERED_ENABLED,.slot=2};
    IzGameCardDetails d=read_card(nup);assert(strstr(d.route,"Direct") && strstr(d.route,"Slot 4") && d.slot==4 && d.direct && !reads && !lookups);
    assert(!strcmp(d.mods,"Mods: Translation, Textures") && strstr(d.profile,"Story") && !d.mod_warning);
    assert(!rename("data/mods/Textures","data/mods/Moved"));
    d=read_card(nup);
    assert(d.mod_warning && !strcmp(d.mods,"Missing mod folder  /  Textures") && d.slot==4);
    assert(!rename("data/mods/Moved","data/mods/Textures"));
    assert(!rename("data/profiles/selection.txt","data/profiles/original"));
    assert(!mkdir("data/profiles/selection.txt",0777));
    d=read_card(nup);
    assert(d.mod_warning && strstr(d.mods,"unavailable") && d.slot==4 && d.direct);
    assert(!rmdir("data/profiles/selection.txt"));
    assert(!rename("data/profiles/original","data/profiles/selection.txt"));
    d=read_card(g);assert(strstr(d.route,"slot 7") && strstr(d.route,"binding") && strstr(d.profile,"Story"));
    assert(strstr(d.mods,"Translation") && strstr(d.accounts,"Alex") && strstr(d.accounts,"bbbbbbbb") && lookups==1);
    nup.switch2_edition=false;
    d=read_card(nup);assert(!d.direct && d.slot==7 && strstr(d.route,"LayeredFS"));
    nup.switch2_edition=true;
    prefer_layered=true;
    d=read_card(nup);assert(!d.direct && d.slot==7 && strstr(d.route,"LayeredFS"));
    cfg.method=IZ_LAYERED_DIRECT;
    d=read_card(nup);assert(!d.direct && strstr(d.route,"slot 7"));
    cfg.method=IZ_LAYERED_ENABLED;
    pref_unavailable=true;
    d=read_card(nup);assert(!d.direct && !d.slot && strstr(d.route,"unavailable"));
    pref_unavailable=false;

    cfg.donor=id;cfg.self_slot=0;d=read_card(g); assert(strstr(d.route,"system save") && !*d.accounts);
    cfg.self_slot=3;d=read_card(g);assert(strstr(d.route,"self slot 3") && strstr(d.accounts,"No SD profiles"));
    cfg.mode=IZ_DONOR_AUTO;cfg.self=true;d=read_card(g);assert(strstr(d.route,"Donor slot 7") && strstr(d.route,"own game: slot 3"));
    assert(!mkdir("data/saves/slot-7/cccccccccccccccccccccccccccccccc",0777));
    d=read_card(g);assert(strstr(d.accounts,"slot 7: 3"));
    g.switch1=false;cfg.method=IZ_LAYERED_DIRECT;d=read_card(g);assert(strstr(d.route,"Direct") && d.slot==4 && strstr(d.profile,"Story"));
    cfg.method=IZ_LAYERED_AUTO;d=read_card(g);assert(strstr(d.route,"Auto") && strstr(d.route,"Direct slot 4"));
    selected_direct=0;d=read_card(g);
    assert(strstr(d.route,"Direct slot unavailable") && !strstr(d.route,"slot 0") && d.slot==7);
    selected_direct=4;
    g.switch1=true;cfg.mode=IZ_DONOR_CURRENT;d=read_card(g);assert(!strstr(d.route,"Own installed game"));
    const IzLibraryEntry edition={.title_id=UINT64_C(0x0400111122223000),.layered_only=true};
    cfg.method=IZ_LAYERED_ENABLED;d=read_card(edition);
    assert(strstr(d.route,"Donor slot 7") && strstr(d.route,"own game: slot 3"));
    cfg.mode=IZ_DONOR_TITLE;cfg.donor=edition.title_id;d=read_card(edition);
    assert(strstr(d.route,"Own installed game") && strstr(d.route,"self slot 3"));
    assert(!unlink("data/profiles/selection.txt"));saved=false;
    d=read_card(g);assert(strstr(d.route,"slot 6") && !*d.profile && strstr(d.mods,"none selected"));
    assert(!mkdir("data/layered.cfg",0777));d=read_card(g);assert(strstr(d.route,"unavailable"));
    accessible=false;d=read_card(g);assert(strstr(d.route,"unavailable"));
    g.title_id=0;d=read_card(g);assert(strstr(d.route,"game ID"));
}
