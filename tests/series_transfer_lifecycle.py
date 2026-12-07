"""Execute production UI start/stop/return routing and network ownership with platform stubs."""
from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
browser=(repo/'src/browser.c').read_text();network=(repo/'src/mod_ftp.c').read_text()
def section(s,a,b):
    i=s.index(a);return s[i:s.index(b,i)]
source=r'''
#define __SWITCH__ 1
#include "transfer.h"
#include "layered/modimport.h"
#include <arpa/inet.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
typedef int Result;
typedef struct { int tcp_rx_buf_size,tcp_rx_buf_max_size; } SocketInitConfig;
typedef struct { IzTransfer *receiver; } Thread;
#define R_FAILED(x) ((x)!=0)
#define R_SUCCEEDED(x) ((x)==0)
static unsigned network_owners, inits, exits, opened, closed, starts, joins, threads;
static int fail_init,fail_open,fail_create,fail_start;
static bool asleep;
static SocketInitConfig config;
static const SocketInitConfig *socketGetDefaultInitConfig(void) { return &config; }
static int socketInitialize(const SocketInitConfig *cfg) { assert(cfg->tcp_rx_buf_size==256*1024); ++inits;return fail_init; }
static int socketInitializeDefault(void) { ++inits;return fail_init; }
static void socketExit(void) { ++exits; }
'''+section(network,'bool iz_network_acquire(void) {','bool iz_mod_ftp_open(')+r'''
enum {DIALOG_NONE,DIALOG_TRANSFER,DIALOG_LAYERED,DIALOG_CANCEL_TRANSFER};
enum {IZ_LFS_MODZIP,IZ_LFS_MODSETS,LAYERED_MOD_INBOX,LAYERED_MOD_SETS,LAYERED_HOME_PACKS};
enum {HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_L=4,HidNpadButton_Y=8,HidNpadButton_X=16,HidNpadButton_R=32,HidNpadButton_Up=64,HidNpadButton_Down=128,HidNpadButton_StickLUp=256,HidNpadButton_StickLDown=512};
typedef struct {
    struct {char data[256],name[128];int screen;bool home_catalog;uint64_t id;struct {uint64_t program;} home_revision;} layered;
    char address[80],code[5],transfer_game[128],transfer_name[201],cancel_transfer_name[201];
    unsigned transfer_pending,transfer_completed,transfer_job,cancel_transfer_job;
    IzTransferStatus transfer_status;uint64_t received,total;IzTransferTotals transfer_visit_start, transfer_visit;
    char transfer_install_message[256];char transfer_directory[512];uint64_t transfer_speed,transfer_eta,transfer_redraw_ms;
    IzTransferQueue transfer_queue;unsigned transfer_queue_revision,transfer_queue_page;
    bool transfer_mods;int dialog;
} Browser;
static const unsigned char iz_brand[1],iz_brand_end[1];
#define gethostid() ((long)htonl(INADDR_LOOPBACK))
static unsigned iz_transfer_split(const char *self) { (void)self;return 4095; }
static uint64_t randomGet64(void) {return 42;}
bool iz_transfer_open(IzTransfer *t,const char *dir,uint32_t ip,uint16_t port,unsigned split,uint64_t random) {
    assert(ip==htonl(INADDR_LOOPBACK)&&port==38617&&random==42);
    (void)split;if(fail_open)return false;
    t->directory=dir;t->mods=false;t->listener=123;strcpy(t->code,"0042");atomic_store(&t->stop,false);++opened;return true;
}
bool iz_transfer_open_mods(IzTransfer *t,const char *dir,const char *game,uint32_t ip,uint16_t port,uint64_t random) {
    assert(strstr(dir,"/downloads")&&game[0]);
    if(!iz_transfer_open(t,dir,ip,port,0,random))return false;t->mods=true;return true;
}
int iz_modarchive_auto(const char *data,const char *archive,uint64_t program,bool uploaded,bool (*stop)(void*),void (*progress)(void*,const char*),void *ctx,char *message,size_t room) {
    (void)progress;(void)message;(void)room;assert(uploaded && !strcmp(data,"sdmc:/game1") && !strcmp(archive,"mod.zip") && program==7 && !stop(ctx));return 1;
}
void iz_transfer_run(void *p) {(void)p;}
void iz_transfer_close(IzTransfer *t) {assert(t->listener==123);t->listener=-1;++closed;}
void iz_transfer_request(IzTransfer *t,unsigned job,IzTransferCommand command) {(void)t;(void)job;(void)command;}
static int threadCreate(Thread *t,void (*run)(void *),void *p,void *stack,size_t size,int priority,int cpu) {
    (void)run;(void)stack;(void)size;(void)priority;(void)cpu;
    if(fail_create)return 1;t->receiver=p;++threads;return 0;
}
static int threadStart(Thread *t) {(void)t;if(fail_start)return 1;++starts;return 0;}
static void threadClose(Thread *t) {(void)t;assert(threads);--threads;}
static void threadWaitForExit(Thread *t) {assert(atomic_load(&t->receiver->stop));assert(closed<opened);++joins;}
static int appletIsAutoSleepDisabled(bool *v) {*v=asleep;return 0;}
static int appletSetAutoSleepDisabled(bool v) {asleep=v;return 0;}
'''+section(browser,'typedef struct {\n    IzTransfer receiver;','static bool poll_transfer(')+r'''
static unsigned refreshed;
static void start_layered_work(Browser *b,const char *self,unsigned kind) {(void)self;assert(b->dialog==DIALOG_LAYERED);refreshed=kind;}
static bool buttons(NetworkTransfer *network,Browser *b,unsigned keys) { const char *self="test";
'''+section(browser[browser.index('static bool update_dialog('):],'    if (b->dialog == DIALOG_TRANSFER) {','\n    if (b->dialog == DIALOG_STORAGE)')+r'''
return false;}
int main(void) {
    NetworkTransfer owner={0};Browser b={0};strcpy(b.layered.data,"sdmc:/game1");strcpy(b.layered.name,"Game one");b.layered.id=7;
    fail_init=1;assert(!start_transfer(&owner,&b,"test",false)&&!network_owners);fail_init=0;
    fail_open=1;assert(!start_transfer(&owner,&b,"test",false)&&!network_owners);fail_open=0;
    fail_create=1;assert(!start_transfer(&owner,&b,"test",false)&&!network_owners&&opened==closed&&!threads);fail_create=0;
    fail_start=1;assert(!start_transfer(&owner,&b,"test",false)&&!network_owners&&opened==closed&&!threads);fail_start=0;
    assert(iz_network_acquire());unsigned init_before=inits,exit_before=exits;
    assert(start_transfer(&owner,&b,"test",false)&&network_owners==2&&inits==init_before);
    assert(buttons(&owner,&b,HidNpadButton_B)&&owner.active&&b.dialog==DIALOG_NONE); // ROM hide
    atomic_store(&owner.receiver.completed_bytes[0], 800);
    atomic_store(&owner.receiver.completed, 2);
    b.transfer_visit=(IzTransferTotals){1,300};
    assert(start_transfer(&owner,&b,"test",false)&&network_owners==2);
    assert(b.transfer_visit_start.files==2 && b.transfer_visit_start.bytes==800);
    assert(!b.transfer_visit.files && !b.transfer_visit.bytes);
    unsigned old_joins=joins;
    assert(start_transfer(&owner,&b,"test",true)&&joins==old_joins+1&&network_owners==2&&exits==exit_before);
    assert(b.transfer_mods&&!strcmp(owner.directory,"sdmc:/game1/downloads")&&!strcmp(b.code,"0042"));
    char message[256];assert(owner.receiver.install_mod(owner.receiver.install_context,"mod.zip",message,sizeof message));
    strcpy(b.layered.data,"sdmc:/game2");assert(start_transfer(&owner,&b,"test",true));
    assert(!strcmp(owner.directory,"sdmc:/game2/downloads"));
    b.transfer_queue.count=7;
    assert(buttons(&owner,&b,HidNpadButton_Down) && b.transfer_queue_page==1);
    assert(buttons(&owner,&b,HidNpadButton_Down) && b.transfer_queue_page==2);
    assert(!buttons(&owner,&b,HidNpadButton_Down) && b.transfer_queue_page==2);
    assert(buttons(&owner,&b,HidNpadButton_Up) && b.transfer_queue_page==1);
    b.layered.screen=IZ_LFS_MODSETS;assert(buttons(&owner,&b,HidNpadButton_A)&&refreshed==LAYERED_MOD_SETS&&!owner.active);
    assert(network_owners==1&&exits==exit_before);iz_network_release();assert(!network_owners&&exits==exit_before+1);
    // Reverse shutdown order: release the FTP owner while HTTP still holds the network.
    assert(iz_network_acquire());exit_before=exits;
    assert(start_transfer(&owner,&b,"test",false)&&network_owners==2);
    iz_network_release();assert(network_owners==1&&exits==exit_before);
    stop_transfer(&owner);assert(!network_owners&&exits==exit_before+1);
    assert(start_transfer(&owner,&b,"test",true));assert(buttons(&owner,&b,HidNpadButton_B)&&refreshed==LAYERED_MOD_SETS);
    b.layered.screen=IZ_LFS_MODZIP;assert(start_transfer(&owner,&b,"test",true));assert(buttons(&owner,&b,HidNpadButton_B)&&refreshed==LAYERED_MOD_SETS);
    b.layered.home_catalog=true;b.layered.home_revision.program=8;assert(start_transfer(&owner,&b,"test",true));assert(owner.mod_program==8 && buttons(&owner,&b,HidNpadButton_A) && refreshed==LAYERED_HOME_PACKS);
    stop_transfer(&owner);iz_network_release();assert(!network_owners&&opened==closed&&!threads&&!asleep);
    puts("Shared transfer UI: start failures, join before destination change, one receiver, ROM hide, mod return/import and network owner lifetime passed.");
}
'''
with tempfile.TemporaryDirectory() as work:
    p=Path(work);(p/'check.c').write_text(source)
    subprocess.run(['cc','-std=gnu17','-O1','-g','-fsanitize=undefined','-I'+str(repo/'src'),p/'check.c','-o',p/'check'],check=True)
    subprocess.run([p/'check'],check=True)
