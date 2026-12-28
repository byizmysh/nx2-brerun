// SPDX-License-Identifier: GPL-2.0-only
// Both transports publish to the same library. Resolve the displayed file
// against the completed queue, never against a name alone.
static bool check_received_image(Browser *b) {
    char path[512];
    if (b->image_busy || !br_received_nup(&b->transfer_queue,b->transfer_name,path)) return false;
    b->diagnostic=DIAG_IMAGE;
    b->direct_error_log=false;
    b->transfer_check_message[0]=0;
    strcpy(b->transfer_checked_name,b->transfer_name);
    start_image_check(b,path,0,true);
    b->transfer_check=b->image_busy;
    if (!b->image_busy && b->diagnostic_status)
        snprintf(b->transfer_check_message,sizeof b->transfer_check_message,"%s",b->diagnostic_status);
    return true;
}

// Poll the kernel signal, not the cancellation flag. MTP can still be waiting
// for an endpoint and HTTP can be flushing its resumable upload checkpoint.
static bool finish_receiver_stop(NetworkTransfer *net,Browser *b,const char *self,
                                 uint64_t now,bool *launcher) {
    if (net->after==BR_STOP_NONE || !net->active) return false;
    if (R_FAILED(svcWaitSynchronizationSingle(net->worker.handle,0))) {
        if (!net->stop_started) net->stop_started=now;
        unsigned seconds=(unsigned)((now-net->stop_started)/1000000000ULL);
        if (seconds==b->transfer_stop_seconds) return false;
        b->transfer_stop_seconds=seconds;
        return true;
    }

    const enum BrReceiverAction after=net->after;
    stop_transfer(net);
    net->after=BR_STOP_NONE;
    b->dialog=net->previous;
    b->transfer_status=IZ_TRANSFER_READY;
    b->transfer_name[0]=0;
    b->transfer_check_message[0]=0;
    // A publish may have completed after the last regular poll.
    const unsigned files=iz_transfer_totals(&net->receiver).files;
    if (files!=b->transfer_completed && !net->receiver.mods && net->receiver.usb<=BR_RX_GAMES)
        b->transfer_refresh=true;
    switch (after) {
        case BR_STOP_USB:
            b->dialog=b->receive_parent;
            if (b->receive_kind==BR_RX_MODS) {
                if (b->layered.screen==IZ_LFS_MOD_UPLOAD) iz_layered_back(&b->layered);
                start_layered_work(b,self,b->layered.home_catalog ? LAYERED_HOME_PACKS : LAYERED_MOD_SETS);
            } else if (b->receive_kind==BR_RX_IPS) {
                ips_menu.action=IPS_SCAN;
                start_layered_work(b,self,LAYERED_IPS);
            } else if (b->receive_kind==BR_RX_SAVE && files) home_input(b,self,HidNpadButton_ZR);
            else if (b->receive_kind==BR_RX_ART && files) br_refresh_picker_after_usb(b);
            break;
        case BR_STOP_WIFI:
            b->dialog=DIALOG_NONE;
            break;
        case BR_REFRESH_MODS:
            b->dialog=DIALOG_LAYERED;
            start_layered_work(b,self,b->layered.home_catalog ? LAYERED_HOME_PACKS : LAYERED_MOD_SETS);
            break;
        case BR_PICK_MODS:
            open_usb_mod_picker(b,net);
            break;
        case BR_START_MODS:
        case BR_START_GAMES:
            if (!start_transfer(net,b,self,after==BR_START_MODS))
                notice(b,"Could not start Transfers. Check Wi-Fi and the SD card.");
            break;
        case BR_START_USB:
            b->dialog=b->transfer_mods ? DIALOG_LAYERED : DIALOG_NONE;
            if (!open_usb_inbox(net,b,self,b->transfer_mods ? BR_RX_MODS : BR_RX_GAMES))
                notice(b,"Cannot start USB-C. Check microSD.");
            break;
        case BR_STOP_LAUNCHER:
            *launcher=true;
            break;
        case BR_STOP_NONE: break;
    }
    return true;
}
