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
 put(DATA "/loader.cfg","language=ru\nroom=512\ncustom_setting=keep\n");
 bool layered;
 assert(iz_read_game_layered_launch(APP,ID,&layered) && !layered);
 assert(iz_set_game_layered_launch(APP,ID,true));
 assert(iz_read_game_layered_launch(APP,ID,&layered) && layered);
 assert(iz_read_game_layered_launch(APP,OTHER,&layered) && !layered);
 assert(iz_game_dlc(APP,ID) && iz_set_game_dlc(APP,ID,false) && !iz_game_dlc(APP,ID));
 same(DATA "/loader.cfg","language=ru\nroom=512\ncustom_setting=keep\n\nlayered_launch=on\n\ndlc=off\n");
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
 parser("language=ru\n direct_slot = 9 # comment\r\ndirect_slot=3",3);
 parser("direct_slot",0);
 parser("direct_slot=10\n",0);parser("direct_slot=1x\n",0);parser("direct_slot=\n",0);parser("direct_slot=0\ndirect_slot=7\n",7);parser("custom_direct_slot=2\n",1);
 puts("All 9 Direct slots: selected path, per-title isolation, settings preservation, backup source, empty slot, atomic write failure, malformed selection, flat-layout and symlink refusal passed.");
}
