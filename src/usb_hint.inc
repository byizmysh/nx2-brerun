// SPDX-License-Identifier: GPL-2.0-only
// Called from the main loop after input, before drawing. Only the transport
// menu's explicit Open action may create an inbox.
typedef struct {
    uint64_t next_poll, expires, detached_since;
    bool shown, watching;
} BrUsbHint;

static bool usb_busy(const Browser *b,const NetworkTransfer *net) {
    return net->active || net->after!=BR_STOP_NONE || b->recovery_retry || b->layered_work.active ||
           b->ips_ftp || iz_mod_ftp_status().running || home_ui.screen==HOME_RUNNING || b->external.job;
}

static bool usb_hint_tick(BrUsbHint *h,Browser *b,const NetworkTransfer *net,uint64_t now,bool idle) {
    const bool enabled=b->original_global_settings.usb_hint;
    if (!enabled && !h->watching && !h->shown) return false;
    const bool visible=h->expires && !strcmp(b->notice,BR_USB_HINT_TEXT);
    bool hide=visible && now>=h->expires;
    if (!enabled || b->view!=VIEW_LIBRARY || b->dialog!=DIALOG_NONE || b->shortcut_launch ||
        b->scanning || !b->library_scan_complete || b->image_busy || b->transfer_refresh ||
        usb_busy(b,net) || appletGetFocusState()!=AppletFocusState_InFocus) {
        if (h->watching) br_usb_link_close();
        // Keep the one-shot latch across menus and after a manual USB session.
        *h=(BrUsbHint){.shown=enabled && h->shown,.next_poll=now+1000000000ULL};
        hide=visible;
    } else if (idle && now>=h->next_poll) {
        BrUsbLink link=br_usb_link_poll();
        h->watching=link!=BR_USB_UNAVAILABLE;
        h->next_poll=now+(h->watching ? 500000000ULL : 10000000000ULL);
        // A newly opened interface can briefly report Detached before the
        // host assigns an address. Avoid a second prompt on a menu round trip.
        if (link!=BR_USB_DETACHED) h->detached_since=0;
        else if (!h->detached_since) h->detached_since=now;
        else if (now-h->detached_since>=1000000000ULL) h->shown=false;
        if (link!=BR_USB_HOST) hide=visible;
        else if (!h->shown && !b->notice[0]) {
            h->shown=true;
            h->expires=now+8000000000ULL;
            notice(b,BR_USB_HINT_TEXT);
            return true;
        }
    }
    if (!hide) return false;
    h->expires=0;
    notice(b,NULL);
    return true;
}

static void choose_game_receiver(Browser *b) {
    const bool hinted=b->view==VIEW_LIBRARY && b->original_global_settings.usb_hint &&
        !strcmp(b->notice,BR_USB_HINT_TEXT);
    choose_receiver(b,BR_RX_GAMES);
    if (hinted) b->receive_row=1;
}
