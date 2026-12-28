// Exercise the actual IPS input handler with a synchronous menu worker.
#include "mod_ftp.h"
#include "direct_ips.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_L=8,
       HidNpadButton_R=16, grid_up=32, grid_down=64, LAYERED_IPS=128, HidNpadButton_Y=256 };
typedef struct {
    int content_return,dialog;
    struct { u64 title_id; } options_game;
    bool ips_ftp;
} Browser;
#include "ips_menu_state.h"
static int selected=-1,imported,closed;
static bool linked;
const char *iz_ips_linked(int i) { (void)i; return linked ? "Forest" : ""; }
bool iz_ips_on(int i) { return i==4; }
int iz_ips_packs(void) { return 1; }
const char *iz_ips_pack(unsigned i) { assert(i==0); return "Forest"; }
bool iz_ips_follow(int i,const char *name) {
    assert(i==4 && (!*name || !strcmp(name,"Forest"))); linked=*name!=0; return true;
}
static bool iz_app_data_prepare(const char *self) {return self!=NULL;}
static bool iz_game_data_path(const char *self,u64 id,char *data,size_t room) {
    assert(self && id==42 && room>=5);strcpy(data,"game");return true;
}
static bool iz_game_layout_prepare(const char *data) {return !strcmp(data,"game");}
bool iz_ips_request(int i) {selected=i;return true;}
int iz_ips_flush(void) {return 1;}
int iz_ips_count(void) {return 3+imported;}
int iz_ips_library(const char *data) {assert(!strcmp(data,"game"));return 0;}
int iz_ips_list(const char *folder) {assert(!strcmp(folder,"sdmc:/"));return 1;}
const char *iz_ips_source(int i,bool *dir) {assert(!i);*dir=false;return "0001.ips";}
bool iz_mod_ftp_start(const char *d,const char *a,char *url,size_t n) {
    assert(!strcmp(d,"game") && !a && url && n);return true;
}
void iz_mod_ftp_close(void) {++closed;}
IzModFtpStatus iz_mod_ftp_status(void) {return (IzModFtpStatus){.running=true,.clients=1};}
unsigned iz_ips_ftp_count(void) {return 2;}
const char *iz_ips_ftp_path(unsigned i) {assert(closed && i<2);return i?"bad":"good";}
bool iz_ips_import(const char *d,const char *path,char *msg,unsigned n) {
    assert(!strcmp(d,"game"));
    if (!strcmp(path,"bad")) {snprintf(msg,n,"Bad patch");return false;}
    assert(!strcmp(path,"good") || !strcmp(path,"sdmc:/0001.ips"));
    ++imported;return true;
}
static void start_layered_work(Browser *b,const char *self,int action);
#include "ips_input.inc"
static void start_layered_work(Browser *b,const char *self,int action) {
    assert(action==LAYERED_IPS && !b->ips_ftp);ips_work(b,self);
}
int main(void) {
    Browser b={.options_game.title_id=42};
    open_ips(&b,"self");
    assert(ips_input(&b,"self",HidNpadButton_A) && ips_menu.browsing);
    assert(ips_input(&b,"self",HidNpadButton_A) && !ips_menu.browsing && imported==1);
    assert(ips_input(&b,"self",grid_down) && ips_input(&b,"self",HidNpadButton_A) && b.ips_ftp);
    assert(ips_input(&b,"self",0) && ips_menu.completed==2);
    assert(!ips_input(&b,"self",HidNpadButton_A) && selected==-1);
    assert(ips_input(&b,"self",HidNpadButton_B) && closed==1 && imported==2 && !b.ips_ftp);
    assert(ips_menu.failed && strstr(ips_menu.message,"1/2 imported") && selected==-1);
    assert(ips_input(&b,"self",grid_down) && ips_menu.cursor==2 && selected==-1); // USB inbox row
    for(int i=0;i<5;++i){
        assert(ips_input(&b,"self",grid_down) && ips_input(&b,"self",HidNpadButton_A));
        assert(selected==i);
    }
    assert(ips_input(&b,"self",HidNpadButton_Y) && ips_menu.linking);
    assert(ips_input(&b,"self",HidNpadButton_B) && !ips_menu.linking && !linked);
    assert(ips_input(&b,"self",HidNpadButton_Y) && ips_input(&b,"self",grid_down));
    assert(ips_input(&b,"self",HidNpadButton_A) && linked && !ips_menu.linking);
    assert(ips_input(&b,"self",HidNpadButton_A) && ips_menu.linking && ips_menu.which==1);
    assert(ips_input(&b,"self",grid_up) && ips_input(&b,"self",HidNpadButton_A) && !linked);
}
