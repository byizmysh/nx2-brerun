// SPDX-License-Identifier: GPL-2.0-only
// The receiver stays in the foreground. Its target and the selected game cannot
// change until the receiver thread has released USB and any open files.
#include "art_inbox.h"
static bool import_usb_content(void *ctx,const char *path,char *message,size_t room) {
    NetworkTransfer *net=ctx;
    if (net->receiver.usb==BR_RX_IPS)
        return iz_ips_import(net->mod_data,path,message,room);
    if (net->receiver.usb==BR_RX_SAVE) {
        if (iz_accept_save_zip(net->mod_program,path,&net->receiver.stop)) return true;
        snprintf(message,room,"Check the game ID, backup manifest and free space.");
        return false;
    }
    if (net->receiver.usb==BR_RX_ART) {
        const char *leaf=strrchr(path,'/');
        if (!leaf) return false;
        const char *why=br_art_inbox_import(net->app,path,leaf+1);
        if (!why) return true;
        snprintf(message,room,"%s",why);
    }
    return false;
}

static void choose_receiver(Browser *b,BrReceive kind) {
    b->receive_parent=b->dialog;
    b->receive_kind=kind;
    b->receive_row=0;
    b->receive_error=NULL;
    b->dialog=DIALOG_TRANSPORT;
}

#include "usb_hint.inc"

static bool open_usb_inbox(NetworkTransfer *net,Browser *b,const char *self,BrReceive kind) {
    const bool mods=kind==BR_RX_MODS;
    if (usb_busy(b,net) || kind<BR_RX_GAMES || kind>BR_RX_ART) return false;
    if ((kind==BR_RX_IPS || kind==BR_RX_SAVE) && !b->options_game.title_id) return false;
    const char *data=mods ? b->layered.data : kind==BR_RX_IPS ? ips_menu.data : "";
    if (((mods || kind==BR_RX_IPS) && !*data) || strlen(data)>=sizeof net->mod_data) return false;
    strcpy(net->mod_data,data);
    net->app=self;
    net->mod_program=mods ? (b->layered.home_catalog ? b->layered.home_revision.program : b->layered.id) :
        kind==BR_RX_SAVE ? home_save_title(b) : b->options_game.title_id;
    int n=mods ? snprintf(net->directory,sizeof net->directory,"%s/downloads",data) :
        snprintf(net->directory,sizeof net->directory,"%s",kind==BR_RX_GAMES ? "sdmc:/Games" : "sdmc:/.brerun-inbox");
    if (n<=0 || (size_t)n>=sizeof net->directory ||
        !br_transfer_usb_open(&net->receiver,kind,net->directory,iz_transfer_split(self),randomGet64())) return false;
    net->receiver.install_context=net;
    if (mods) net->receiver.install_mod=install_transferred_mod;
    if (kind>=BR_RX_IPS) net->receiver.accept_file=import_usb_content;
    Result rc=threadCreate(&net->worker,br_transfer_usb_run,&net->receiver,NULL,1024*1024,0x2c,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&net->worker);
        if (R_FAILED(rc)) threadClose(&net->worker);
    }
    if (R_FAILED(rc)) { iz_transfer_close(&net->receiver); return false; }
    bool disabled;
    net->restore_sleep=R_SUCCEEDED(appletIsAutoSleepDisabled(&disabled)) && !disabled &&
        R_SUCCEEDED(appletSetAutoSleepDisabled(true));
    net->active=true;
    if (b->dialog!=DIALOG_TRANSPORT) b->receive_parent=b->dialog;
    b->receive_kind=kind;
    b->transfer_mods=mods;
    b->transfer_status=IZ_TRANSFER_READY;
    b->transfer_check=false;
    b->transfer_check_message[0]=b->transfer_name[0]=b->transfer_install_message[0]=0;
    b->received=b->total=b->transfer_speed=b->transfer_redraw_ms=0;
    b->transfer_pending=b->transfer_completed=b->transfer_job=0;
    b->transfer_visit=b->transfer_visit_start=(IzTransferTotals){0};
    b->transfer_eta=UINT64_MAX;
    memset(&b->transfer_queue,0,sizeof b->transfer_queue);
    b->transfer_queue_revision=b->transfer_queue_page=0;
    b->usb_ended=false;
    b->usb_note[0]=0;
    const char *title=kind==BR_RX_GAMES ? "Game files" : mods ? b->layered.name :
        kind==BR_RX_ART ? "Local artwork" : display_name(&b->options_game);
    snprintf(b->transfer_game,sizeof b->transfer_game,"%.124s",title);
    const char *dest=kind==BR_RX_GAMES ? "SD:/Games/   ·   NUP, NSP, NSZ or XCI" :
        mods ? "RomFS mods   ·   ZIP or 7z   ·   Installs after verification" :
        kind==BR_RX_IPS ? "Direct patches   ·   IPS, IPS32 or PCHTXT   ·   Imported disabled" :
        kind==BR_RX_SAVE ? "BreRun backup ZIP   ·   Review before copying to a free slot" :
        "Local covers   ·   JPG or PNG up to 1 MiB   ·   Preview before applying";
    snprintf(b->transfer_directory,sizeof b->transfer_directory,"%s",dest);
    b->dialog=DIALOG_USB_TRANSFER;
    return true;
}

static bool transport_input(Browser *b,NetworkTransfer *net,const char *self,u64 keys) {
    if (b->dialog==DIALOG_TRANSPORT) {
        if (keys&HidNpadButton_B) b->dialog=b->receive_parent;
        else if (keys&(grid_up|grid_down)) {
            b->receive_row^=1;
            b->receive_error=NULL;
        } else if (keys==HidNpadButton_A) {
            if (b->receive_row) {
                if (!open_usb_inbox(net,b,self,b->receive_kind)) b->receive_error=net->active ?
                    "Stop the Wi-Fi receiver in Transfers before using USB-C." :
                    usb_busy(b,net) ? "Finish recovery or other transfers before using USB-C." :
                    "Could not start USB. Check the SD card.";
            } else if (b->receive_kind==BR_RX_SAVE) {
                b->dialog=b->receive_parent;
                return home_input(b,self,HidNpadButton_ZR);
            } else if (!start_transfer(net,b,self,false))
                b->receive_error="Could not start the receiver. Check Wi-Fi and the SD card.";
        } else return false;
        return true;
    }
    if ((keys&grid_down) && (b->transfer_queue_page+1)*3<b->transfer_queue.count) ++b->transfer_queue_page;
    else if ((keys&grid_up) && b->transfer_queue_page) --b->transfer_queue_page;
    else if (keys&HidNpadButton_B) return request_receiver_stop(net,b,BR_STOP_USB);
    else return false;
    return true;
}
