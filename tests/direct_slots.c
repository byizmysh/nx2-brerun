#define _GNU_SOURCE
#include "settings.h"
#include "save_backup.h"
#include "install_layout.h"
#include "direct_slot_config.h"
#include "save_guest_path.h"
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>
#define ID UINT64_C(0x0400486024dec000)
#define OTHER UINT64_C(0x040041e0212ae000)
#define APP KAIHEN_APP_ROOT "/nx2-brerun-test.nro"
#define DATA KAIHEN_APP_ROOT "/contents/0400486024DEC000"
static void dirs(const char *p) {
 char a[1024];strcpy(a,p);
 for(char *s=a+1;;++s){if(*s&&*s!='/')continue;char c=*s;*s=0;assert(!mkdir(a,0700)||errno==EEXIST);*s=c;if(!c)break;}
}
static void put(const char *p,const char *s){char a[1024];strcpy(a,p);*strrchr(a,'/')=0;dirs(a);FILE*f=fopen(p,"wb");assert(f&&fwrite(s,1,strlen(s),f)==strlen(s)&&!fclose(f));}
static void same(const char *p,const char*s){char b[128];FILE*f=fopen(p,"rb");assert(f);size_t n=fread(b,1,sizeof b,f);assert(!fclose(f)&&n==strlen(s)&&!memcmp(b,s,n));}
static void parser(const char *data,unsigned expected){
 for(size_t chunk=1;chunk<=strlen(data)+1;++chunk){IzDirectSlotConfig c={.slot=1};size_t n=strlen(data);for(size_t i=0;i<n;i+=chunk)iz_direct_slot_config_feed(&c,data+i,n-i<chunk?n-i:chunk);assert(iz_direct_slot_config_finish(&c)==expected);}
}
void check_direct_backup_faults(const char *self, uint64_t id, const char *data,
                                const char *source, const char *backups);
static void check_guest_paths(void) {
    const char *allowed[] = {"/", "/name..sav1", "/nested/a..b/file", "/.hidden", "/file...", "/dir//save"};
    const char *refused[] = {"", "../escape", "/../file", "/./file", "/dir/ .. /file", "/dir\\..\\file", "/dir/..."};
    for (size_t i = 0; i < sizeof allowed / sizeof *allowed; ++i)
        assert(iz_save_guest_path_valid(allowed[i], strlen(allowed[i]) + 1));
    for (size_t i = 0; i < sizeof refused / sizeof *refused; ++i)
        assert(!iz_save_guest_path_valid(refused[i], strlen(refused[i]) + 1));
    const char bounded[] = {'/', 'a', '.', '.'};
    assert(iz_save_guest_path_valid(bounded, sizeof bounded));
    assert(!iz_save_guest_path_valid(NULL, 1));
    assert(!iz_save_guest_path_valid(bounded, 0));
}

int main(void){
 check_guest_paths();
 dirs("sdmc:");assert(iz_app_data_prepare(APP));
 char path[704],data[704];
 assert(iz_game_save_path(APP,ID,path,sizeof path)&&!strcmp(path,DATA "/saves/direct/slot-1"));
 assert(iz_game_data_path(APP,ID,data,sizeof data)&&iz_game_layout_prepare(data));
 put(DATA "/saves/direct/slot-1/account.sav","account");
 put(DATA "/saves/direct/slot-1/slot_00/progress.sav","first playthrough");
 put(DATA "/saves/slot-1/0123456789abcdef0123456789abcdef/progress","layered");
 bool enabled=false;
 assert(iz_read_game_dlc(APP,ID,&enabled) && enabled);
 assert(!mkdir(DATA "/loader.cfg",0700));
 assert(!iz_read_game_dlc(APP,ID,&enabled));
 assert(!rmdir(DATA "/loader.cfg"));
 put(DATA "/loader.cfg","dlc=off\ndlc=unknown\n");
 assert(!iz_read_game_dlc(APP,ID,&enabled) && !enabled);
 put(DATA "/loader.cfg","dlc=unknown\ndlc=on\n");
 assert(iz_read_game_dlc(APP,ID,&enabled) && enabled);
 // A damaged file must not rotate out the last good backup when a different setting changes.
 char damaged[560];
 memset(damaged,'a',512);
 strcpy(damaged+512,"\ndirect_slot=8\ndlc=off\n");
 put(DATA "/loader.cfg.previous","direct_slot=2\n");
 put(DATA "/loader.cfg",damaged);
 assert(!iz_game_direct_slot(APP,ID) && !iz_read_game_dlc(APP,ID,&enabled));
 assert(!iz_set_game_dlc(APP,ID,true));
 same(DATA "/loader.cfg.previous","direct_slot=2\n");
 assert(access(DATA "/loader.cfg.tmp",F_OK)!=0);
 assert(!unlink(DATA "/loader.cfg.previous"));
 // Exactly 511 characters plus a newline fit the slot reader.
 damaged[1]='#'; put(DATA "/loader.cfg",damaged+1);
 assert(iz_game_direct_slot(APP,ID)==8 && iz_read_game_dlc(APP,ID,&enabled) && !enabled);

 put(DATA "/loader.cfg","language=ru\nroom=512\ncustom_setting=keep\n");
 bool layered;
 assert(iz_read_game_layered_launch(APP,ID,&layered) && !layered);
 IzLibrarySettings defaults=iz_load_library_settings();
 assert(defaults.gallery && !defaults.focus && !defaults.layered1 && !defaults.layered2 && !defaults.route_error && !defaults.iz2s_all);
 // Explicit Classic survives upgrades. Resetting the layout returns to Gallery.
 put(KAIHEN_APP_ROOT "/library.cfg","gallery=off\nfocus=off\n");
 assert(!iz_load_library_settings().gallery && !iz_load_library_settings().focus);
 put(KAIHEN_APP_ROOT "/library.cfg","gallery=off\ngallery=default\n");
 assert(iz_load_library_settings().gallery && !iz_load_library_settings().focus);
 // Pinning is opt-in on older installations and must survive unrelated changes.
 put(KAIHEN_APP_ROOT "/library.cfg","save_slot=4\n");
 defaults=iz_load_library_settings();
 assert(!defaults.usb_hint && defaults.save_slot==4 && !defaults.iz2s_all && defaults.gallery && !defaults.focus);
 defaults.usb_hint=true;
 defaults.iz2s_all=true;
 defaults.layered2=true;
 assert(iz_save_library_settings(&defaults));
 defaults=iz_load_library_settings();
 assert(defaults.usb_hint && defaults.gallery && defaults.iz2s_all && defaults.layered2 && defaults.save_slot==4);
 bool custom;
 assert(iz_read_nup_launch(APP,ID,&layered,&custom) && layered && !custom);
 assert(iz_set_game_layered_launch(APP,ID,false));
 assert(iz_read_nup_launch(APP,ID,&layered,&custom) && !layered && custom);
 assert(iz_read_game_layered_launch(APP,OTHER,&layered) && layered);
 assert(iz_reset_nup_launch(APP,ID));
 assert(iz_read_nup_launch(APP,ID,&layered,&custom) && layered && !custom);
 defaults.layered1=true;defaults.layered2=false;
 assert(iz_save_library_settings(&defaults));
 assert(iz_load_library_settings().layered1 && iz_read_game_layered_launch(APP,ID,&layered) && !layered);
 assert(iz_load_library_settings().iz2s_all);
 assert(iz_load_library_settings().usb_hint);
 defaults.usb_hint=false;
 defaults.iz2s_all=false;
 assert(iz_load_library_settings().gallery && !iz_load_library_settings().focus);
 defaults.focus=true;
 assert(iz_save_library_settings(&defaults) && iz_load_library_settings().focus);
 assert(!iz_load_library_settings().usb_hint);
 defaults.gallery=false;
 assert(iz_save_library_settings(&defaults) && !iz_load_library_settings().iz2s_all);
 assert(!iz_load_library_settings().gallery && !iz_load_library_settings().focus);
 put(KAIHEN_APP_ROOT "/library.cfg","iz2s_pin_all=on\niz2s_pin_all=default\n");
 assert(!iz_load_library_settings().iz2s_all);
 put(KAIHEN_APP_ROOT "/library.cfg","iz2s_pin_all=broken\n");
 assert(!iz_load_library_settings().iz2s_all);
 put(KAIHEN_APP_ROOT "/library.cfg","switch2_layered=broken\n");
 assert(!iz_read_game_layered_launch(APP,ID,&layered) && !iz_reset_nup_launch(APP,ID));
 assert(iz_load_library_settings().route_error);
 assert(!iz_save_library_settings(&(IzLibrarySettings){.save_slot=1,.route_error=true}));
 same(KAIHEN_APP_ROOT "/library.cfg","switch2_layered=broken\n");
 assert(iz_save_library_settings(&defaults));
 assert(iz_set_game_layered_launch(APP,ID,true));
 assert(iz_read_game_layered_launch(APP,ID,&layered) && layered);
 assert(iz_read_game_layered_launch(APP,OTHER,&layered) && !layered);
 assert(iz_game_dlc(APP,ID) && iz_set_game_dlc(APP,ID,false) && !iz_game_dlc(APP,ID));
 same(DATA "/loader.cfg","language=ru\nroom=512\ncustom_setting=keep\n\nlayered_launch=off\n\nlayered_launch=default\n\nlayered_launch=on\n\ndlc=off\n");
 assert(!mkdir(DATA "/loader.cfg.tmp",0700));
 assert(!iz_set_game_layered_launch(APP,ID,false));
 assert(iz_read_game_layered_launch(APP,ID,&layered) && layered);
 assert(!iz_set_game_dlc(APP,ID,true) && !iz_game_dlc(APP,ID));
 assert(!rmdir(DATA "/loader.cfg.tmp"));
 assert(iz_set_game_dlc(APP,ID,true) && iz_game_dlc(APP,ID));
 assert(iz_read_game_layered_launch(APP,ID,&layered) && layered);
 assert(iz_set_game_layered_launch(APP,ID,false));
 assert(iz_read_game_layered_launch(APP,ID,&layered) && !layered && iz_game_dlc(APP,ID));
 for(unsigned slot=1;slot<=9;++slot){
  assert(iz_select_direct_slot(APP,ID,slot)&&iz_game_direct_slot(APP,ID)==slot);
  assert(iz_game_save_path(APP,ID,path,sizeof path));char suffix[40];snprintf(suffix,sizeof suffix,"/saves/direct/slot-%u",slot);assert(strstr(path,suffix));
  assert(iz_switch1_save_source(APP,ID,path,sizeof path)&&strstr(path,suffix));
  assert(iz_load_game_settings(APP,ID,false).room==512 && iz_load_game_settings(APP,ID,false).language==IZ_LANGUAGE_RUSSIAN);
 }
 assert(iz_game_direct_slot(APP,OTHER)==1);
 const uint64_t classic=UINT64_C(0x0100000000300000);
 #define CLASSIC KAIHEN_APP_ROOT "/contents/0100000000300000"
 dirs(CLASSIC "/saves/slot-1");
 put(CLASSIC "/saves/slot-1/progress","old");
 dirs(CLASSIC "/backups/slot-2");
 dirs(IZ2S_APP_ROOT "/contents/0100000000300000/saves/slot-3");
 assert(iz_game_direct_slot(APP,classic)==4);
 put(CLASSIC "/loader.cfg","direct_slot=1\n");
 assert(iz_game_direct_slot(APP,classic)==4);
 assert(!iz_select_direct_slot(APP,classic,1));
 assert(!iz_select_direct_slot(APP,classic,2));
 assert(!iz_select_direct_slot(APP,classic,3));
 unsigned reserved=0;
 assert(iz_switch1_reserved_slots(APP,classic,&reserved) && reserved==14);
 for(unsigned i=4;i<=9;++i){snprintf(path,sizeof path,CLASSIC "/saves/slot-%u",i);dirs(path);}
 assert(!iz_game_direct_slot(APP,classic));
 assert(!rmdir(CLASSIC "/saves/slot-4"));
 assert(iz_game_direct_slot(APP,classic)==4);
 dirs(CLASSIC "/saves/direct/slot-4");
 assert(iz_select_direct_slot(APP,classic,4));
 assert(iz_game_direct_slot(APP,classic)==4);
 assert(iz_game_save_path(APP,classic,path,sizeof path) && !strcmp(path,CLASSIC "/saves/direct/slot-4"));
 put(CLASSIC "/saves/direct/slot-4/player","fresh");
 assert(iz_backup_saves(APP,classic,(char[IZ_SAVE_BACKUP_LABEL_SIZE]){0})==IZ_SAVE_BACKUP_DONE);
 IzDirectBackups classic_list={0};
 assert(iz_direct_list(APP,classic,&classic_list)==IZ_SAVE_BACKUP_DONE && classic_list.count && classic_list.target==0);
 assert(!rmdir(CLASSIC "/saves/slot-6"));
 assert(iz_direct_list(APP,classic,&classic_list)==IZ_SAVE_BACKUP_DONE && classic_list.target==6);
 assert(iz_direct_restore(APP,classic,classic_list.items,1)==IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
 assert(iz_direct_restore(APP,classic,classic_list.items,6)==IZ_SAVE_BACKUP_DONE);
 assert(iz_game_direct_slot(APP,classic)==4);
 same(CLASSIC "/saves/direct/slot-6/player","fresh");
 free(classic_list.items);
 same(CLASSIC "/saves/slot-1/progress","old");
 const uint64_t balatro=UINT64_C(0x0100cd801ce5e000);
 assert(iz_select_direct_slot(APP,balatro,4));
 same(KAIHEN_APP_ROOT "/contents/0100CD801CE5E000/loader.cfg","\ndirect_slot=4\n");
 assert(iz_load_game_settings(APP,balatro,true).room==544);
 assert(!iz_select_direct_slot(APP,ID,0)&&!iz_select_direct_slot(APP,ID,10));
 assert(iz_game_direct_slot(APP,ID)==9);
 assert(iz_backup_saves(APP,ID,(char[IZ_SAVE_BACKUP_LABEL_SIZE]){0})==IZ_SAVE_BACKUP_EMPTY);
 put(DATA "/saves/direct/slot-9/progress.sav","ninth playthrough");
 char label[IZ_SAVE_BACKUP_LABEL_SIZE];assert(iz_backup_saves(APP,ID,label)==IZ_SAVE_BACKUP_DONE);
 check_direct_backup_faults(APP,ID,DATA,DATA "/saves/direct/slot-9",DATA "/backups/direct/slot-9");
 assert(strstr(label,"direct/slot-9/"));snprintf(path,sizeof path,DATA "/backups/%s/progress.sav",label);same(path,"ninth playthrough");
 IzDirectBackups list = {0};
 assert(iz_direct_list(APP,ID,&list)==IZ_SAVE_BACKUP_DONE && list.count && list.target==2);
 IzDirectBackup chosen = { .slot=9 };
 strcpy(chosen.stamp, strrchr(label,'/')+1);
 assert(iz_direct_restore(APP,ID,&chosen,1)!=IZ_SAVE_BACKUP_DONE);
 assert(iz_direct_restore(APP,ID,&chosen,9)!=IZ_SAVE_BACKUP_DONE);
 assert(iz_direct_restore(APP,ID,&chosen,2)==IZ_SAVE_BACKUP_DONE);
 same(DATA "/saves/direct/slot-2/progress.sav","ninth playthrough");
 assert(iz_game_direct_slot(APP,ID)==9 && iz_direct_restore(APP,ID,&chosen,2)!=IZ_SAVE_BACKUP_DONE);
 same(path,"ninth playthrough");
 strcpy(chosen.stamp, "../not-a-backup");
 assert(iz_direct_restore(APP,ID,&chosen,3)==IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
 assert(!unlink(DATA "/saves/direct/slot-2/progress.sav") && !rmdir(DATA "/saves/direct/slot-2"));
 free(list.items);
 assert(iz_select_direct_slot(APP,ID,1));same(DATA "/saves/direct/slot-1/slot_00/progress.sav","first playthrough");
 same(DATA "/saves/slot-1/0123456789abcdef0123456789abcdef/progress","layered");
 assert(!mkdir(DATA "/loader.cfg.tmp",0700));assert(!iz_select_direct_slot(APP,ID,2)&&iz_game_direct_slot(APP,ID)==1);assert(!rmdir(DATA "/loader.cfg.tmp"));
 put(DATA "/loader.cfg","layered_launch=on\nlayered_launch=invalid\n");
 assert(!iz_read_game_layered_launch(APP,ID,&layered));
 put(DATA "/loader.cfg","direct_slot=0\n");assert(!iz_game_save_path(APP,ID,path,sizeof path));
 put(DATA "/loader.cfg","direct_slot=2garbage\n");assert(!iz_game_direct_slot(APP,ID));
 put(DATA "/loader.cfg.previous","direct_slot=8\n");assert(!unlink(DATA "/loader.cfg"));assert(iz_game_direct_slot(APP,ID)==8);
 assert(!rename(DATA "/loader.cfg.previous",DATA "/loader.cfg"));
 put(DATA "/saves/direct/flat.sav","obsolete");assert(!iz_game_save_path(APP,ID,path,sizeof path));same(DATA "/saves/direct/flat.sav","obsolete");assert(!unlink(DATA "/saves/direct/flat.sav"));
 assert(!symlink("slot-1",DATA "/saves/direct/slot-2"));assert(!iz_game_save_path(APP,ID,path,sizeof path));assert(!unlink(DATA "/saves/direct/slot-2"));
 assert(iz_select_direct_slot(APP,ID,1));
 #define OTHER_DATA KAIHEN_APP_ROOT "/contents/040041E0212AE000"
 #define A1 "0123456789abcdef0123456789abcdef"
 #define A2 "123456789abcdef0123456789abcdef0"
 put(OTHER_DATA "/saves/slot-2/" A1 "/main","one");
 put(OTHER_DATA "/saves/slot-2/" A2 "/main","two");
 put(OTHER_DATA "/saves/slot-2/device/main","shared");
 IzDirectBackups first={.include_layered=true,.offer=true};
 assert(iz_direct_list(APP,OTHER,&first)==IZ_SAVE_BACKUP_DONE && first.count==2 && first.target==1);
 IzDirectBackup second=first.items[1];assert(!strcmp(second.profile,A2)&&second.device);
 assert(iz_direct_restore(APP,OTHER,&second,1)==IZ_SAVE_BACKUP_ERROR);
 assert(access(OTHER_DATA "/saves/direct/slot-1",F_OK));
 assert(!rename(OTHER_DATA "/saves/slot-2/device/main",OTHER_DATA "/saves/slot-2/device/common"));
 assert(iz_direct_list(APP,OTHER,&first)==IZ_SAVE_BACKUP_DONE);
 second=first.items[1];
 second.profile[0]='.';
 assert(iz_direct_restore(APP,OTHER,&second,1)==IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
 second=first.items[1];
 assert(iz_direct_restore(APP,OTHER,&second,1)==IZ_SAVE_BACKUP_DONE);
 assert(iz_direct_restore(APP,OTHER,&second,1)!=IZ_SAVE_BACKUP_DONE);
 same(OTHER_DATA "/saves/direct/slot-1/main","two");
 same(OTHER_DATA "/saves/direct/slot-1/common","shared");
 same(OTHER_DATA "/saves/slot-2/" A1 "/main","one");
 same(OTHER_DATA "/saves/slot-2/" A2 "/main","two");
 same(OTHER_DATA "/saves/slot-2/device/common","shared");
 assert(iz_direct_list(APP,OTHER,&first)==IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
 first.offer=false;
 put(OTHER_DATA "/saves/slot-3/device/only","device");
 put(OTHER_DATA "/saves/slot-4/" A1 "/main","pending");
 put(OTHER_DATA "/saves/slot-4/.brerun-import-publication","incomplete");
 assert(iz_direct_list(APP,OTHER,&first)==IZ_SAVE_BACKUP_DONE && first.count==3);
 for(unsigned i=0;i<first.count;i++) if (first.items[i].slot==3) {
     assert(!strcmp(first.items[i].profile,"device"));
     assert(iz_direct_restore(APP,OTHER,&first.items[i],first.target)==IZ_SAVE_BACKUP_DONE);
 }
 same(OTHER_DATA "/saves/direct/slot-2/only","device");
 free(first.items);
 unsigned duplicated=0;
 assert(iz_direct_duplicate(APP,OTHER,1,&duplicated)==IZ_SAVE_BACKUP_DONE && duplicated==5);
 same(OTHER_DATA "/saves/direct/slot-5/main","two");
 same(OTHER_DATA "/saves/direct/slot-5/common","shared");
 assert(iz_game_direct_slot(APP,OTHER)==1);
 assert(iz_direct_duplicate(APP,OTHER,0,&duplicated)==IZ_SAVE_BACKUP_ERROR && !duplicated);
 assert(iz_direct_duplicate(APP,OTHER,9,&duplicated)==IZ_SAVE_BACKUP_ERROR && !duplicated);
 put(OTHER_DATA "/backups/direct/slot-6/keep","safe");
 put(OTHER_DATA "/saves/direct/slot-7/existing","existing");
 put(OTHER_DATA "/saves/slot-8/device/keep","keep");
 put(OTHER_DATA "/backups/slot-9/keep","keep");
 assert(iz_direct_duplicate(APP,OTHER,1,&duplicated)==IZ_SAVE_BACKUP_NO_SLOT && !duplicated);
 same(OTHER_DATA "/backups/direct/slot-6/keep","safe");
 same(OTHER_DATA "/saves/direct/slot-7/existing","existing");
 same(OTHER_DATA "/saves/direct/slot-1/main","two");
 puts("PASS LayeredFS to Direct: explicit profiles, original retained, device-only and shared trees, collision, active slot, pending and stale requests");
 parser("language=ru\n direct_slot = 9 # comment\r\ndirect_slot=3",3);
 parser("direct_slot",0);
 parser("direct_slot=10\n",0);parser("direct_slot=1x\n",0);parser("direct_slot=\n",0);parser("direct_slot=0\ndirect_slot=7\n",7);parser("custom_direct_slot=2\n",1);
 puts("All 9 Direct slots: selected path, per-title isolation, settings preservation, backup source, empty slot, atomic write failure, malformed selection, flat-layout and symlink refusal passed.");
}
