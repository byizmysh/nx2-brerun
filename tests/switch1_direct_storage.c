#include "settings.h"
#include "graphics_record.h"
#include "install_layout.h"
#include <assert.h>
#include <unistd.h>
#define IZ_NUP_VERSION "test"
#include "switch1/direct_engine.h"
#include "switch1/direct_external.h"
static bool stopped(void *ctx) { return *(bool *)ctx; }
static int read_image(void *ctx, const char *path, uint64_t size, uint64_t pos, void *dst, size_t count) {
    assert(!strcmp(path,"/Card.xci"));
    if (*(bool*)ctx || size != 6 || pos+count > size) return EIO;
    memcpy(dst,"abcdef"+pos,count);
    return 0;
}
static void check_stream(void) {
    bool cancel=false, unplugged=false;
    IzExternalSource src={.ctx=&unplugged,.read=read_image};
    BrImage image={&src,"/Card.xci",6,stopped,&cancel,false};
    IzSwitchArchive stream;
    assert(br_image_stream(&stream,&image));
    char buf[5];
    assert(nup_parts_read(&stream.parts,1,buf,5) && !memcmp(buf,"bcdef",5));
    assert(!nup_parts_read(&stream.parts,2,buf,5));
    unplugged=true;
    assert(!nup_parts_read(&stream.parts,0,buf,5) && image.failed);
    unplugged=false;
    assert(!nup_parts_read(&stream.parts,0,buf,5));
    image.failed=false; cancel=true;
    assert(!nup_parts_read(&stream.parts,0,buf,5) && image.failed);
}
extern const char *br_menu;
extern FILE *br_open_direct_defaults(void);
extern uint64_t br_expected;
int br_filter_game_language(uint32_t mask);
char nx2_game_language[8];
static unsigned language_reports;
static void nx2_log(const char *fmt,const char *lang) {
    assert(strstr(fmt,"GetDesiredLanguage") && !strcmp(lang,nx2_game_language));
    ++language_reports;
}
#include "switch1/direct_language.inc"
const char *br_direct_setting(const char *);
bool br_addon_enabled(uint64_t, uint64_t);
bool br_storage(uint64_t, char *, size_t, char *, size_t);
#include "switch1_mod_reader.inc"
static void put(const char *file, const char *data, size_t size) {
    FILE *f = fopen(file,"wb");
    assert(f && fwrite(data,1,size,f)==size && !fclose(f));
}
#define WRITE(path, text) put(path, text, sizeof(text)-1)
static void expect_language(const char *tag) {
    char home[72], slot[80], expected[8]={0};
    assert(br_storage(br_expected+0x800,home,sizeof home,slot,sizeof slot));
    assert(!strcmp(slot,"saves/direct/slot-3"));
    strcpy(expected,tag);
    assert(!memcmp(nx2_game_language,expected,8));
    assert(!br_language_binding("_ZN2nn2oe18GetDesiredLanguageEvX"));
    uint64_t (*desired)(void)=br_language_binding("_ZN2nn2oe18GetDesiredLanguageEv");
    if (!tag[0]) { assert(!desired); return; }
    assert(desired);
    uint64_t actual=desired();
    assert(!memcmp(&actual,expected,sizeof actual));
}
// Synthetic module headers let the test interrupt setup between files.
extern int br_select_modules(const char *);
extern const char *br_selected_modules(void);
static int setup_error, setup_calls;
int compat_look(const char *file, uint8_t id[32], uint64_t *size) {
    FILE *f=fopen(file,"rb");
    if (!f) return 1;
    int c=fgetc(f); fclose(f);
    if (c<'0' || c>'2') return 2;
    memset(id,c,32); *size=1024;
    return 0;
}
int br_install_modules(const char *stage) {
    ++setup_calls;
    if (setup_error==1) return 1;
    for (unsigned i=0; i<3; ++i) {
        char file[192], value='0'+i;
        snprintf(file,sizeof file,"%s/compat%u.nso.zst",stage,i);
        put(file,&value,1);
        if (setup_error==2 && i==1) return 2;
    }
    return 0;
}
static void check_direct_setup(void) {
    unsigned index=BR_MODULE_ROOTS;
    char args[128]="start";
    assert(!br_modules_find(&index));
    setup_error=1;
    assert(strstr(br_modules_prepare(&index),"hold R"));
    setup_error=2;
    assert(br_modules_prepare(&index));
    assert(access(KAIHEN_APP_ROOT "/compat",F_OK) && access(KAIHEN_APP_ROOT "/compat-setup-00",F_OK));
    assert(!mkdir(KAIHEN_APP_ROOT "/compat-setup-00",0700));
    WRITE(KAIHEN_APP_ROOT "/compat-setup-00/keep","interrupted");
    setup_error=0;
    assert(!br_modules_prepare(&index) && index==BR_KAIHEN);
    assert(!br_modules_prepare(&index) && setup_calls==3);
    assert(!access(KAIHEN_APP_ROOT "/compat-setup-00/keep",F_OK));
    WRITE(KAIHEN_APP_ROOT "/compat/compat2.nso.zst","1");
    assert(!br_modules_find(&index)); // duplicated module
    WRITE(KAIHEN_APP_ROOT "/compat/compat2.nso.zst","bad");
    assert(!mkdir(IZ_SHARED_DATA,0700) && !mkdir(IZ_SHARED_DATA "/compat",0700));
    WRITE(IZ_SHARED_DATA "/compat/compat2.nso.zst","2");
    assert(!br_modules_find(&index)); // no mixing
    WRITE(IZ_SHARED_DATA "/compat/compat1.nso.zst","1");
    WRITE(IZ_SHARED_DATA "/compat/compat0.nso.zst","0");
    assert(!br_modules_prepare(&index) && index==BR_SHARED && setup_calls==3);
    assert(br_direct_modules(args,sizeof args,index) && !strcmp(args,"start modules=2"));
    assert(br_select_modules(strchr(args,'=')+1) && !strcmp(br_selected_modules(),br_module_root(index)));
    assert(!br_select_modules("../") && !br_select_modules("02") && !br_select_modules("9") && !br_selected_modules());
    assert(!br_direct_modules(args,2,index) && !br_direct_modules(args,sizeof args,BR_MODULE_ROOTS));
    assert(!unlink(IZ_SHARED_DATA "/compat/compat1.nso.zst"));
    assert(!br_modules_prepare(&index) && index==BR_KAIHEN_LOCAL && setup_calls==4);
    assert(!br_modules_valid(KAIHEN_APP_ROOT "/compat"));
    assert(!access(IZ_SHARED_DATA "/compat/compat2.nso.zst",F_OK));
}
int main(void) {
    check_stream();
    assert(!mkdir("sdmc:",0700));
    br_menu=KAIHEN_APP_ROOT "/" IZ_INSTALL_FOLDER ".nro";
    br_expected=UINT64_C(0x0100000000300000);
    char home[72], slot[80], data[704];
    Rom mods;
    assert(!br_storage(br_expected+0x1000,home,sizeof home,slot,sizeof slot));
    assert(!br_storage(UINT64_C(0x0400000000001000),home,sizeof home,slot,sizeof slot));
    assert(access(KAIHEN_APP_ROOT,F_OK));
    assert(iz_app_data_prepare(br_menu));
    assert(!br_open_direct_defaults());
    WRITE(KAIHEN_APP_ROOT "/direct-defaults.cfg","x");
    FILE *defaults=br_open_direct_defaults();
    assert(defaults && fgetc(defaults)=='x' && !fclose(defaults));
    assert(iz_game_data_path(br_menu,br_expected,data,sizeof data) && iz_game_layout_prepare(data));
    assert(!chdir(data));
    assert(!mkdir("saves/slot-1",0700));
    WRITE("saves/slot-1/progress","old");
    assert(!mkdir("backups/slot-2",0700));
    assert(!chdir("../../../../.."));
    assert(br_storage(br_expected+0x800,home,sizeof home,slot,sizeof slot));
    assert(!strcmp(home,data+5) && !strcmp(slot,"saves/direct/slot-3"));
    assert(read_mods(&mods)==0);
    #define ROOT KAIHEN_APP_ROOT "/contents/0100000000300000/"
    WRITE(ROOT "saves/direct/slot-3/player","new");
    expect_language("");
    WRITE(ROOT "game.cfg","language=de\n");
    WRITE(KAIHEN_APP_ROOT "/library.cfg","language=ru\n");
    expect_language("ru"); // direct_slot alone in loader.cfg, like the console
    // The title only declares US English, Japanese and a subset of EU and Asian languages.
    assert(br_filter_game_language(0x13fd));
    assert(!memcmp(nx2_game_language,"en-US\0\0",8));
    assert(br_desired_language()==iz_game_language_code(IZ_LANGUAGE_ENGLISH_US));
    expect_language("ru"); // no writeback, and no fallback carried over
    assert(!br_filter_game_language(0x13fd | (1u << 11)));
    assert(!br_filter_game_language(0) && !br_filter_game_language(1u<<31));
    assert(br_filter_game_language(6) && !strcmp(nx2_game_language,"en-GB"));
    assert(br_filter_game_language(4) && !strcmp(nx2_game_language,"ja"));
    assert(!br_filter_game_language(1u<<11) && !strcmp(nx2_game_language,"ru"));
    assert(iz_supported_language(IZ_LANGUAGE_SYSTEM,0,1)==IZ_LANGUAGE_SYSTEM);
    assert(iz_supported_language(IZ_LANGUAGE_SYSTEM,0x1234,1)==IZ_LANGUAGE_SYSTEM);
    for (IzGameLanguage lang=IZ_LANGUAGE_JAPANESE;lang<IZ_LANGUAGE_DEFAULT;++lang) {
        uint64_t sys=iz_game_language_code(lang);
        unsigned bit=1u<<iz_game_application_language(lang);
        assert(iz_supported_language(lang,0,bit|1)==lang);
        assert(iz_supported_language(IZ_LANGUAGE_SYSTEM,sys,bit|1)==IZ_LANGUAGE_SYSTEM);
        for (IzGameLanguage only=IZ_LANGUAGE_JAPANESE;only<IZ_LANGUAGE_DEFAULT;++only) {
            unsigned mask=1u<<iz_game_application_language(only);
            assert(iz_supported_language(lang,0,mask)==only);
            assert(iz_supported_language(IZ_LANGUAGE_SYSTEM,sys,mask)==(only==lang?IZ_LANGUAGE_SYSTEM:only));
        }
    }
    IzGameSettings locale=iz_load_game_settings(br_menu,br_expected,true);
    locale.language=IZ_LANGUAGE_CHINESE_TRADITIONAL;
    assert(iz_save_game_settings(br_menu,br_expected,true,&locale));
    expect_language("zh-Hant");
    assert(br_filter_game_language(1) && !memcmp(nx2_game_language,"en-US\0\0",8));
    locale.language=IZ_LANGUAGE_SYSTEM;
    assert(iz_save_game_settings(br_menu,br_expected,true,&locale));
    expect_language(""); // explicit System overrides the library and clears all bytes
    locale.language=IZ_LANGUAGE_DEFAULT;
    assert(iz_save_game_settings(br_menu,br_expected,true,&locale));
    expect_language("ru");
    WRITE(KAIHEN_APP_ROOT "/library.cfg","language=es-419\n");
    expect_language("es-419");
    WRITE(KAIHEN_APP_ROOT "/library.cfg","language=invalid\n");
    expect_language("");
    assert(language_reports==1);
    FILE *progress=fopen(ROOT "saves/direct/slot-3/player","rb");
    char saved[4]={0};
    assert(progress && fread(saved,1,4,progress)==3 && !strcmp(saved,"new") && !fclose(progress));
    assert(br_addon_enabled(br_expected,br_expected+0x1001));
    assert(!br_addon_enabled(br_expected,br_expected+0x2001));
    assert(!mkdir(ROOT "dlc",0700) && !mkdir(ROOT "dlc/aoc",0700));
    assert(!mkdir(ROOT "dlc/aoc/0100000000301001.off",0700));
    assert(!br_addon_enabled(br_expected,br_expected+0x1001));
    assert(br_addon_enabled(br_expected,br_expected+0x1002));
    assert(!strcmp(br_direct_setting("dlc"), "on"));
    assert(iz_set_game_dlc(br_menu,br_expected,false));
    IzGameSettings settings=iz_load_game_settings(br_menu,br_expected,true);
    assert(!settings.dlc_enabled && iz_save_game_settings(br_menu,br_expected,true,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot) && !strcmp(slot,"saves/direct/slot-3"));
    assert(!strcmp(br_direct_setting("dlc"), "off"));
    assert(iz_game_dlc(br_menu,br_expected+0x1000));
    assert(iz_set_game_dlc(br_menu,br_expected,true));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!strcmp(br_direct_setting("dlc"), "on"));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot) && !strcmp(slot,"saves/direct/slot-3"));
    assert(!access(ROOT "saves/direct/slot-3/player",F_OK) && !access(ROOT "saves/slot-1/progress",F_OK));
    #define ATM "sdmc:/atmosphere/contents/0100000000300000/"
    assert(!mkdir("sdmc:/atmosphere",0700) && !mkdir("sdmc:/atmosphere/contents",0700));
    assert(!mkdir(ATM,0700) && !mkdir(ATM "romfs",0700) && !mkdir(ATM "romfs/sub",0700));
    WRITE(ATM "romfs/common","global");WRITE(ATM "romfs/sub/extra","extra");
    WRITE(ATM "romfs.bin","ignored");
    assert(read_mods(&mods)==1 && mods.nested==1 && !strcmp(mods.winner,ATM "romfs/common"+5));
    fail_read=1;assert(read_mods(&mods)<0);fail_read=0;
    assert(iz_atmosphere_set_enabled(data,false) && read_mods(&mods)==0);
    assert(iz_atmosphere_set_enabled(data,true) && !mkdir(ATM "flags",0700));
    WRITE(ATM "flags/fsmitm_disable.flag","");
    assert(read_mods(&mods)==0 && !unlink(ATM "flags/fsmitm_disable.flag"));
    assert(!mkdir(ROOT "romfs",0700));WRITE(ROOT "romfs/common","local");
    assert(read_mods(&mods)==2 && mods.nested && !strcmp(mods.winner,ROOT "romfs/common"+5));
    assert(!mkdir(ROOT "mods/Texture",0700) && !mkdir(ROOT "mods/Texture/romfs",0700));
    assert(!mkdir(ROOT "mods/Color 2",0700));
    WRITE(ROOT "mods/Texture/romfs/common","texture");WRITE(ROOT "mods/Color 2/common","color");
    WRITE(ROOT "mods/Color 2/about.txt","metadata");
    assert(!mkdir(ROOT "mods/Texture/aoc",0700) && !mkdir(ROOT "mods/Texture/aoc/0007",0700));
    assert(!mkdir(ROOT "mods/Color 2/aoc",0700) && !mkdir(ROOT "mods/Color 2/aoc/0007",0700));
    WRITE(ROOT "mods/Texture/aoc/0007/common","extra1");
    WRITE(ROOT "mods/Color 2/aoc/0007/common","extra2");
    assert(br_addon_number("0010.romfs",".romfs")==10);
    assert(br_addon_number("4095.romfs",".romfs")==4095);
    assert(!br_addon_number("4096.romfs",".romfs") && !br_addon_number("0000",""));
    assert(!br_addon_number("0001.romfs.tmp",".romfs") && !br_addon_number("12",""));
    WRITE(ROOT "profiles/selection.txt","/slot=1\r\nTexture\nColor 2");
    assert(read_mods(&mods)==4 && mods.added==5 && !strcmp(mods.winner,ROOT "mods/Color 2/common"+5));
    read_dlc_mods();
    WRITE(ROOT "profiles/selection.txt","Color 2\nTexture");
    assert(read_mods(&mods)==4 && !strcmp(mods.winner,ROOT "mods/Texture/romfs/common"+5));
    assert(iz_atmosphere_set_enabled(data,false) && read_mods(&mods)==3 && !mods.nested);
    WRITE(ROOT "profiles/selection.txt","x\0y\n");
    assert(read_mods(&mods)<0 && !mods.added);
    WRITE(ROOT "profiles/selection.txt","../other\n");
    assert(read_mods(&mods)<0 && !mods.added);
    unsigned char image[65000]={0};
    memcpy(image+16,"NRO0",4);
    char path[512], args[1792];
    const char *sha="0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    assert(br_engine_prepare(br_menu,image,sizeof image,sha,path,sizeof path));
    assert(br_engine_prepare(br_menu,image,sizeof image,sha,path,sizeof path));
    assert(br_direct_args(args,sizeof args,path,br_menu,"sdmc:/Games/My card.xci",br_expected,true,false,NULL));
    assert(strstr(args,"My card.xci#0100000000300000") && strstr(args,"updates=off"));
    assert(br_direct_patch(args,sizeof args,"sdmc:/Games/.packages/Patch 1.3.0.nsp"));
    assert(strstr(args,"\"patch=sdmc:/Games/.packages/Patch 1.3.0.nsp\""));
    assert(!br_direct_patch(args,32,"sdmc:/Games/Patch.nsp"));
    assert(!br_direct_patch(args,sizeof args,"sdmc:/Games/Bad\"name.nsp"));
    assert(!br_direct_patch(args,sizeof args,"usb:/Games/Patch.nsp"));
    assert(!br_direct_args(args,32,path,br_menu,"sdmc:/a.nsp",br_expected,true,true,NULL));
    assert(!br_direct_args(args,sizeof args,path,br_menu,"sdmc:/a#.xci",br_expected,true,true,NULL));
    assert(!br_direct_args(args,sizeof args,path,br_menu,"sdmc:/a.nsp",0,true,true,NULL));
    assert(br_direct_args(args,sizeof args,path,br_menu,"net:/My Game.nsp",br_expected,true,true,"192.168.1.2:28380"));
    assert(strstr(args," pc=192.168.1.2:28380") && strstr(args,"My Game.nsp#0100000000300000"));
    assert(!br_direct_args(args,sizeof args,path,br_menu,"net:/a.xci",br_expected,true,true,NULL));
    assert(!br_direct_args(args,sizeof args,path,br_menu,"net:/a.xci",br_expected,true,true,"host other"));
    assert(br_direct_args(args,sizeof args,path,br_menu,"usb:/Test",br_expected,false,true,NULL));
    assert(!strstr(args," pc=") && !strchr(args,'#'));
    image[60000]=1;
    assert(!br_engine_prepare(br_menu,image,sizeof image,sha,path,sizeof path));
    image[60000]=0;
    assert(br_engine_matches(path,image,sizeof image));
    WRITE(path,"interrupted");
    assert(!br_engine_prepare(br_menu,image,sizeof image,sha,path,sizeof path));
    settings=iz_load_game_settings(br_menu,br_expected,false);
    assert(settings.hud==0 && settings.direct_slot==3);
    extern int br_menu_enabled,br_show_panel;
    extern bool br_panel_required(void);
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(br_menu_enabled && !br_show_panel && br_panel_required());
    for(unsigned mask=0;mask<4;mask++){
        settings.menu_override=(mask&1)?IZ_FORCE_ON:IZ_FORCE_OFF;
        settings.hud_override=(mask&2)?IZ_FORCE_ON:IZ_FORCE_OFF;
        assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
        assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
        assert(br_menu_enabled==!!(mask&1) && br_show_panel==!!(mask&2));
        assert(br_panel_required()==!!mask);
    }
    settings.menu_override=settings.hud_override=IZ_FORCE_OFF;
    settings.performance.value[BR_PROFILE]=BR_CUSTOM;
    settings.performance.value[BR_PACING]=2;
    settings.performance.value[BR_PORTABLE_CAP]=1;
    settings.performance.value[BR_TV_CAP]=3;
    settings.performance.value[BR_CHARGE_CAP]=2;
    settings.performance.value[BR_CHARGE_RENDER]=7;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(!br_performance_changed(iz_game_performance(br_menu,br_expected),settings.performance));
    settings.performance.value[BR_CHARGE_CAP]=settings.performance.value[BR_CHARGE_RENDER]=0;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!br_menu_enabled && !br_show_panel && br_panel_required());
    extern void br_display_changed(unsigned);
    extern int br_screen_limit(int);
    assert(br_screen_limit(40)==40);
    extern bool br_power_poll(uint64_t);
    br_display_changed(0);
    assert(!br_power_poll(0) && br_screen_limit(40)==40);
    assert(br_power_poll(2000) && br_screen_limit(40)==30);
    br_display_changed(1);
    assert(!br_power_poll(4000) && br_screen_limit(40)==30);
    assert(br_power_poll(6000) && br_screen_limit(40)==60);
    br_display_changed(20);assert(br_screen_limit(40)==60);
    br_display_changed(0);
    assert(!br_power_poll(8000) && br_screen_limit(40)==60);
    assert(br_power_poll(10000) && br_screen_limit(40)==30);
    settings.performance.value[BR_PORTABLE_CAP]=settings.performance.value[BR_TV_CAP]=0;
    settings.performance.value[BR_PACING]=0;
    settings.performance.value[BR_CHARGE_CAP]=2;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot) && br_panel_required());
    settings.performance.value[BR_CHARGE_CAP]=0;
    settings.menu_override=settings.hud_override=IZ_INHERIT;
    settings.hud=3;
    settings.performance.value[BR_CORES]=1;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(iz_game_performance(br_menu,br_expected).value[BR_CORES]==1);
    assert(iz_game_hud(br_menu,br_expected)==3 && iz_game_direct_slot(br_menu,br_expected)==3);
    extern int br_overlay_tuning(const char *const *,const char (*)[32],const char (*)[32],unsigned);
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    extern int br_safe_once;
    char handoff[64]="test";
    assert(br_safe_arg(handoff,sizeof handoff,br_expected+0x1000,br_expected) && !strcmp(handoff,"test"));
    assert(!br_safe_arg(handoff,8,br_expected,br_expected) && !strcmp(handoff,"test"));
    assert(br_safe_arg(handoff,sizeof handoff,br_expected,br_expected) && !strcmp(handoff,"test safe=once"));
    br_safe_once=1;
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!br_panel_required() && !*br_direct_setting("cores") && !strcmp(slot,"saves/direct/slot-3"));
    assert(iz_game_performance(br_menu,br_expected).value[BR_CORES]==1);
    br_safe_once=0;
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot) && !strcmp(br_direct_setting("cores"),"wide"));
    const char *names[]={"framerate","vrr","fsr","opacity"};
    char initial[4][32]={{0}}, chosen[4][32]={"unlocked","on","sharper","60"};
    assert(!br_overlay_tuning(names,initial,chosen,4));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    IzGameSettings updated=iz_load_game_settings(br_menu,br_expected,false);
    assert(updated.performance.value[BR_PACING]==1 && updated.performance.value[BR_FSR]==2 &&
           updated.performance.value[BR_VRR]==1 && updated.performance.value[BR_CORES]==1);
    assert(updated.hud==3 && updated.direct_slot==3 && updated.language==settings.language &&
           updated.dlc_enabled==settings.dlc_enabled);
    strcpy(initial[0],"bad");
    assert(br_overlay_tuning(names,chosen,initial,4));
    assert(iz_game_performance(br_menu,br_expected).value[BR_PACING]==1);
    initial[0][0]=0;
    assert(!br_overlay_tuning(names,chosen,initial,4));
    assert(iz_game_performance(br_menu,br_expected).value[BR_PACING]==0);
    const char *display[]={"panel","panelshown","refresh","framerate"};
    char first[4][32]={"graphs","","",""}, second[4][32]={"full","","120","40"};
    assert(!br_overlay_tuning(display,first,second,4));
    updated=iz_load_game_settings(br_menu,br_expected,false);
    assert(updated.hud==4 && updated.performance.value[BR_PACING]==3 &&
           updated.performance.value[BR_REFRESH]==2 && updated.direct_slot==3);
    second[1][0]=0;
    strcpy(first[1],"off");
    assert(!br_overlay_tuning(display+1,second+1,first+1,1) && iz_game_hud(br_menu,br_expected)==4);
    assert(!br_overlay_tuning(display,second,first,2) && iz_game_hud(br_menu,br_expected)==3);
    second[0][0]=0;
    assert(!br_overlay_tuning(display,first,second,2) && iz_game_hud(br_menu,br_expected)==5);
    // A preset masks an existing Custom configuration. A live overlay edit
    // must neither erase that configuration nor reactivate its forced clocks.
    const char *live_keys[]={"panel","fsr"};
    char live_before[2][32]={"graphs",""}, live_after[2][32]={"full","on"};
    settings.hud=3;
    settings.performance=(BrPerformance){.value={[BR_RENDER]=2,[BR_FORCE_FPS]=3,
        [BR_TV_CAP]=3,[BR_PORTABLE_CAP]=1,[BR_BOOST]=1}};
    for (unsigned preset=BR_AUTO;preset<=BR_FAST;preset++) {
        settings.performance.value[BR_PROFILE]=preset;
        assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
        assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
        assert(!br_overlay_tuning(live_keys,live_before,live_after,2));
        assert(!strcmp(br_direct_setting("fsr"),"on") && !*br_direct_setting("forcefps"));
        updated=iz_load_game_settings(br_menu,br_expected,false);
        assert(!br_performance_changed(updated.performance,settings.performance));
        assert(updated.hud==4 && updated.direct_slot==3);
        struct stat old,new;
        assert(!stat(ROOT "loader.cfg",&old));
        assert(!br_overlay_tuning(live_keys+1,live_after+1,live_before+1,1));
        assert(!stat(ROOT "loader.cfg",&new) && old.st_size==new.st_size);
        assert(!br_overlay_tuning(live_keys+1,live_before+1,live_after+1,1));
        assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
        assert(!strcmp(br_direct_setting("fsr"),"none") && !*br_direct_setting("forcefps"));
    }
    settings.performance.value[BR_PROFILE]=BR_CUSTOM;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!strcmp(br_direct_setting("forcefps"),"120"));
    assert(!br_overlay_tuning(live_keys+1,live_before+1,live_after+1,1));
    settings.performance.value[BR_FSR]=1;
    assert(!br_performance_changed(iz_game_performance(br_menu,br_expected),settings.performance));
    settings.performance=(BrPerformance){0};
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!br_overlay_tuning(live_keys+1,live_before+1,live_after+1,1));
    updated=iz_load_game_settings(br_menu,br_expected,false);
    assert(updated.performance.value[BR_PROFILE]==BR_CUSTOM && updated.performance.value[BR_FSR]==1);
    puts("Preset overlay edits preserve dormant Custom fields and persist only the HUD. Clean Auto and Custom retain edits.");
    // A full pool without a confirmed refusal must not change Auto.
    extern unsigned br_auto_graphics(const char *,uint64_t);
    BrGraphicsRecord record={.version=1,.title=br_expected,.build="0123456789abcdef",
        .limit_kib=128*1024,.peak_kib=128*1024};
    const uint64_t unit=1024*1024;
    settings.performance=(BrPerformance){0};
    settings.menu_override=settings.hud_override=IZ_FORCE_OFF;
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!br_auto_graphics(record.build,128*unit));
    assert(br_graphics_publish(data,&record));
    assert(!br_auto_graphics(record.build,128*unit));
    record.video_stalled=1;
    record.peak_kib=100*1024;
    assert(!br_graphics_publish(data,&record));
    record.peak_kib=125*1024;
    assert(br_graphics_publish(data,&record));
    assert(!br_auto_graphics(record.build,64*unit) && !br_auto_graphics(record.build,256*unit));
    assert(br_auto_graphics(record.build,128*unit)==128*1024);
    assert(!strcmp(br_direct_setting("mode"),"handheld"));
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    record.video_stalled=0;
    record.peak_kib=record.limit_kib;
    record.failed=1;
    assert(br_graphics_publish(data,&record));
    assert(!br_auto_graphics(record.build,0));
    assert(!br_auto_graphics(record.build,128*unit-1));
    assert(!br_auto_graphics(record.build,256*unit));
    assert(!br_auto_graphics(NULL,128*unit));
    assert(!br_auto_graphics("0123456789ABCDEE",128*unit));
    assert(!*br_direct_setting("mode"));
    assert(br_auto_graphics("0123456789ABCDEF",128*unit)==128*1024);
    assert(!br_panel_required() && !strcmp(br_direct_setting("mode"),"handheld"));
    assert(!*br_direct_setting("resolution") && !*br_direct_setting("boost"));
    assert(!br_overlay_tuning(live_keys+1,live_before+1,live_after+1,1));
    assert(!br_performance_changed(iz_game_performance(br_menu,br_expected),settings.performance));
    settings.performance.value[BR_MODE]=2;
    settings.performance.value[BR_BOOST]=1;
    for (unsigned preset=BR_AUTO;preset<=BR_CUSTOM;++preset) {
        settings.performance.value[BR_PROFILE]=preset;
        assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
        assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
        assert(!!br_auto_graphics(record.build,64*unit)==(preset==BR_AUTO));
        assert(!strcmp(br_direct_setting("mode"),preset==BR_AUTO ? "handheld" : preset==BR_CUSTOM ? "docked" : ""));
        assert(!br_performance_changed(iz_game_performance(br_menu,br_expected),settings.performance));
    }
    settings.performance=(BrPerformance){0};
    assert(iz_save_game_settings(br_menu,br_expected,false,&settings));
    br_safe_once=1;
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    assert(!br_auto_graphics(record.build,128*unit));
    br_safe_once=0;
    assert(br_storage(br_expected,home,sizeof home,slot,sizeof slot));
    record.title+=0x1000;
    assert(br_graphics_publish(data,&record));
    assert(br_graphics_publish(data,&record));
    assert(!br_auto_graphics(record.build,128*unit));
    record.title=br_expected;
    assert(br_graphics_publish(data,&record));
    record.failed=0;
    assert(br_graphics_publish(data,&record));
    assert(!br_auto_graphics(record.build,128*unit));
    WRITE(ROOT "direct-graphics.0","short");
    WRITE(ROOT "direct-graphics.1","short");
    assert(!br_auto_graphics(record.build,128*unit));
    puts("Auto graphics: title, build, budget, safe retry, transient changes and Custom override passed.");
    WRITE(ROOT "loader.cfg","direct_hud=9\n");
    assert(!iz_game_hud(br_menu,br_expected));
    assert(!access(ROOT "loader.cfg",F_OK) && access(IZ_SHARED_DATA,F_OK));
    check_direct_setup();
    puts("Switch 1 Direct: validated title, automatic slot 3, repeat use, ordered mods and invalid selections passed.");
}
