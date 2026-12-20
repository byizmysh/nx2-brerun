// SPDX-License-Identifier: GPL-2.0-only
// Only the UI owns the thread handle and the network lease.
static void finish_release(void) {
    if (!release_ui.running) return;
    Thread *t=&release_ui.thread;
    atomic_store(&release_ui.request.cancel,true);
    threadWaitForExit(t);
    threadClose(t);
    release_ui.running=false;
    if (release_ui.network) iz_network_release();
    release_ui.network=false;
}

static bool release_input(u64 keys,const char *self,bool recovery) {
    BrReleaseRequest *r=&release_ui.request;
    char *message=release_ui.message;
    const size_t size=sizeof release_ui.message;
    if (release_ui.running) {
        const int phase=atomic_load(&r->phase);
        const uint64_t mib=atomic_load(&r->done)>>20;
        bool cancel=(keys&HidNpadButton_B) && phase<BR_SWITCHING;
        if (cancel) atomic_store(&r->cancel,true);
        if (!atomic_load(&r->finished)) {
            bool redraw=cancel || phase!=release_ui.phase || mib!=release_ui.mib;
            release_ui.phase=phase;
            release_ui.mib=mib;
            return redraw;
        }
        bool aborted=atomic_load(&r->cancel) && atomic_load(&r->phase)<BR_SWITCHING;
        finish_release();
        if (aborted) snprintf(message,size,"Canceled.");
        else if (r->failure) snprintf(message,size,"%s",r->failure);
        else if (r->task==BR_QUERY || r->task==BR_PREVIEW) {
            if (r->offer.bytes) release_ui.confirm=true;
            else snprintf(message,size,"Latest %s   %s%s",r->task==BR_QUERY?"stable release":"preview",
                r->tag,br_release_newer(r->tag,IZ_NUP_VERSION)?"   ·   Try the SD package":"   ·   No update needed");
        } else if (r->task==BR_INSPECT) release_ui.confirm=true;
        else if (atomic_load(&r->phase)==BR_COMMITTED) release_ui.installed=true;
        else snprintf(message,size,"Could not verify the installation.");
        return true;
    }
    if (!release_ui.opened) {
        if (keys!=HidNpadButton_Y) return false;
        release_ui.opened=true;
        release_ui.row=0;
        message[0]=0;
        return true;
    }
    if (keys&HidNpadButton_B) {
        if (release_ui.confirm) release_ui.confirm=false;
        else release_ui.opened=false;
        message[0]=0;
        return true;
    }
    if (release_ui.installed) return false;
    if (!release_ui.confirm && (keys&(grid_up|grid_down))) {
        release_ui.row=(release_ui.row+((keys&grid_up)?2:1))%3;
        message[0]=0;
        return true;
    }
    if (keys!=HidNpadButton_A) return false;
    if (release_ui.confirm) r->task=release_ui.row==1?BR_INSTALL:BR_FETCH;
    else r->task=release_ui.row==1?BR_INSPECT:release_ui.row==2?BR_PREVIEW:BR_QUERY;
    release_ui.confirm=false;
    bool online=r->task==BR_QUERY || r->task==BR_PREVIEW || r->task==BR_FETCH;
    if (!online || r->task==BR_FETCH) {
        if (!self || strcmp(self,BR_ACTIVE_NRO) || recovery) {
            snprintf(message,size,"%s",recovery?"Finish donor recovery before updating.":
                     "Open SD:/switch/nx2-brerun/nx2-brerun.nro to update.");
            return true;
        }
    }
    if (online) {
        if (!iz_network_acquire()) {
            snprintf(message,size,"Network unavailable. Check Wi-Fi.");
            return true;
        }
        release_ui.network=true;
    }
    atomic_init(&r->cancel,false);
    atomic_init(&r->finished,false);
    atomic_init(&r->phase,BR_READING);
    atomic_init(&r->done,0);
    r->tag[0]=0;
    r->failure=NULL;
    release_ui.phase=BR_READING;
    release_ui.mib=0;
    Result rc=threadCreate(&release_ui.thread,online?br_update_online:br_update_local,r,NULL,0x80000,0x32,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&release_ui.thread);
        if (R_FAILED(rc)) threadClose(&release_ui.thread);
    }
    if (R_FAILED(rc)) {
        if (release_ui.network) iz_network_release();
        release_ui.network=false;
        snprintf(message,size,"Could not start the update check.");
    } else {
        release_ui.running=true;
        message[0]=0;
    }
    return true;
}
