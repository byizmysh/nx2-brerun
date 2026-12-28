// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/transfer.h"
#include "../src/mod_ftp.h"

enum { VIEW_LIBRARY, VIEW_FILES, DIALOG_NONE, DIALOG_TRANSPORT,
       HOME_RUNNING, BR_STOP_NONE, AppletFocusState_InFocus };
typedef struct {
    int view,dialog;
    bool recovery_retry,ips_ftp,shortcut_launch,scanning,library_scan_complete,image_busy,transfer_refresh;
    struct {bool usb_hint;} original_global_settings;
    struct {bool active;} layered_work;
    struct {void *job;} external;
    char notice[200];
    BrReceive receive_kind;
    int receive_row;
} Browser;
typedef struct {bool active; int after;} NetworkTransfer;
static struct {int screen;} home_ui;
static IzModFtpStatus ftp;
static int focus=AppletFocusState_InFocus;
static BrUsbLink link;
static unsigned polls,closed;
#define BR_USB_HINT_TEXT "USB host connected"
static int appletGetFocusState(void) { return focus; }
IzModFtpStatus iz_mod_ftp_status(void) { return ftp; }
BrUsbLink br_usb_link_poll(void) { ++polls; return link; }
void br_usb_link_close(void) { ++closed; }
static void notice(Browser *b,const char *s) { strcpy(b->notice,s?s:""); }
static void choose_receiver(Browser *b,BrReceive kind) {
    b->dialog=DIALOG_TRANSPORT;
    b->receive_kind=kind;
    b->receive_row=0;
}
#include "../src/usb_hint.inc"

int main(void) {
    Browser b={.dialog=DIALOG_NONE,.library_scan_complete=true};
    NetworkTransfer net={.after=BR_STOP_NONE};
    BrUsbHint h={0};
    uint64_t now=0;
#define tick() usb_hint_tick(&h,&b,&net,now+=1000000000ULL,true)
    link=BR_USB_HOST;
    assert(!tick());
    b.original_global_settings.usb_hint=true;
    b.recovery_retry=true; assert(!tick()); b.recovery_retry=false;
    net.active=true; assert(!tick()); net.active=false;
    net.after=1; assert(!tick()); net.after=BR_STOP_NONE;
    b.layered_work.active=true; assert(!tick()); b.layered_work.active=false;
    home_ui.screen=HOME_RUNNING; assert(!tick()); home_ui.screen=0;
    ftp.running=true; assert(!tick()); ftp.running=false;
    b.external.job=&b; assert(!tick()); b.external.job=NULL;
    b.view=VIEW_FILES; assert(!tick()); b.view=VIEW_LIBRARY;
    focus=0; assert(!tick()); focus=AppletFocusState_InFocus;
    assert(!usb_hint_tick(&h,&b,&net,now,false) && !polls && !closed && !b.notice[0]);
    link=BR_USB_UNKNOWN;
    assert(!tick() && polls==1);
    assert(!usb_hint_tick(&h,&b,&net,now+1,true) && polls==1);
    notice(&b,"Existing error");
    link=BR_USB_HOST;
    assert(!tick() && !strcmp(b.notice,"Existing error"));
    notice(&b,NULL);
    assert(tick() && b.dialog==DIALOG_NONE && !net.active && !strcmp(b.notice,BR_USB_HINT_TEXT));
    choose_game_receiver(&b);
    assert(b.dialog==DIALOG_TRANSPORT && b.receive_row==1 && b.receive_kind==BR_RX_GAMES);
    assert(tick() && closed==1 && !b.notice[0] && !net.active);
    b.dialog=DIALOG_NONE;
    assert(!tick() && !b.notice[0]);
    link=BR_USB_DETACHED;
    assert(!tick()); assert(!tick());
    link=BR_USB_HOST;
    assert(tick() && b.notice[0]);
    for (int i=0;i<7;i++) assert(!tick());
    assert(tick() && !b.notice[0]);
    assert(!tick() && !b.notice[0]);
    link=BR_USB_DETACHED;
    assert(!tick()); assert(!tick());
    link=BR_USB_HOST;
    assert(tick());
    b.recovery_retry=true;
    assert(tick() && !b.notice[0] && closed==2);
    b.original_global_settings.usb_hint=false;
    choose_game_receiver(&b);
    assert(b.receive_row==0 && b.receive_kind==BR_RX_GAMES);
    puts("PASS opt-in USB hint, busy/recovery suppression, expiry, reconnect and manual game inbox selection");
}
