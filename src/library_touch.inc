// SPDX-License-Identifier: GPL-2.0-only
#include "library_touch.h"

typedef struct {
    BrGesture gesture;
    bool initialized,ready;
    size_t selected;
    const void *entries;
    size_t count;
    unsigned dialog,page;
    BrHit target;
} BrLibraryTouch;

static bool library_touch_start(void) {
    // hidInitializeTouchScreen calls diagAbort on a service error. Touch is
    // optional, so use its checked ActivateTouchScreen request instead.
    if(!hidGetSharedmemAddr()) return false;
    u64 aruid=appletGetAppletResourceUserId();
    return R_SUCCEEDED(serviceDispatchIn(hidGetServiceSession(),11,aruid,.in_send_pid=true));
}

static u64 library_touch_input(BrLibraryTouch *touch,Browser *b,bool enabled,u64 now,bool *dirty) {
    const bool library=b->dialog==DIALOG_NONE;
    if (library)
        enabled=enabled && b->view==VIEW_LIBRARY && !b->scanning && (!b->count || b->selected<b->count) &&
            b->scroll==b->scroll_to && hit_map.page==VIEW_LIBRARY && hit_map.entries==b->items &&
            hit_map.entry_count==b->count;
    else switch (b->dialog) {
        case DIALOG_STORAGE:
            enabled=enabled && hit_map.page<2 && !b->storage_verifying && !b->storage_scan && !b->storage_confirm;
            break;
        case DIALOG_SWITCH_SAVES:
            enabled=enabled && b->slot_removal.phase==SLOT_IDLE;
            break;
        case DIALOG_SAVE_HISTORY:
            enabled=enabled && (hit_map.page==5 || hit_map.page==6);
            break;
        case DIALOG_CARDS: case DIALOG_LANGUAGE: case DIALOG_GLOBAL_LANGUAGE:
        case DIALOG_OPTIONS: case DIALOG_GAME_FOLDER: case DIALOG_TRANSPORT:
        case DIALOG_SETTINGS: case DIALOG_GLOBAL_SETTINGS: case DIALOG_PERFORMANCE:
        case DIALOG_CONFIRM_GLOBAL: case DIALOG_CONFIRM_SETTINGS:
        case DIALOG_TRANSFER: case DIALOG_USB_TRANSFER: break;
        default: enabled=false; break;
    }
    if(!enabled || hit_map.dialog!=b->dialog || (touch->gesture.active &&
       (hit_map.dialog!=touch->dialog || hit_map.page!=touch->page || b->selected!=touch->selected ||
        b->items!=touch->entries || b->count!=touch->count))) {
        touch->gesture=(BrGesture){0};
        return 0;
    }
    if(!touch->initialized) {
        touch->initialized=true;
        touch->ready=library_touch_start();
    }
    if(!touch->ready) return 0;
    HidTouchScreenState sample={0};
    if(!hidGetTouchScreenStates(&sample,1)) return 0;
    // Default HID touch range is independent of the current framebuffer.
    const HidTouchState *t=&sample.touches[0];
    int x=t->x<1280?(int)t->x*WIDTH/1280:-1, y=t->y<720?(int)t->y*HEIGHT/720:-1;
    BrGesture *g=&touch->gesture;
    BrTouchAction action=br_touch_read(g,true,sample.count,t->finger_id,x,y,now);
    if(action==BR_TOUCH_START) {
        const BrHit *hit=br_target(&hit_map,x,y);
        touch->target=hit?*hit:(BrHit){0};
        touch->selected=b->selected;
        touch->dialog=hit_map.dialog;
        touch->page=hit_map.page;
        touch->entries=b->items;
        touch->count=b->count;
        return 0;
    }
    // Swiping across a button never activates it. Reuse the context-specific
    // page keys for Classic Grid/List, Gallery and Focus.
    if(action==BR_TOUCH_NEXT || action==BR_TOUCH_PREV) {
        if(touch->target.type==BR_HIT_KEY) return 0;
        bool next=action==BR_TOUCH_NEXT;
        if (b->dialog==DIALOG_STORAGE)
            return hit_map.page==1 ? (next?HidNpadButton_R:HidNpadButton_L) : 0;
        if (b->dialog==DIALOG_SAVE_HISTORY || b->dialog==DIALOG_SWITCH_SAVES) {
            int dx=g->dx<0?-g->dx:g->dx, dy=g->dy<0?-g->dy:g->dy;
            if (dx>dy)
                return b->dialog==DIALOG_SAVE_HISTORY && hit_map.page==6 ?
                    (next?HidNpadButton_R:HidNpadButton_L):0;
            return next?HidNpadButton_Down:HidNpadButton_Up;
        }
        if (library || b->dialog==DIALOG_GAME_FOLDER) return next?HidNpadButton_R:HidNpadButton_L;
        if (b->dialog==DIALOG_GLOBAL_SETTINGS || b->dialog==DIALOG_PERFORMANCE ||
            b->dialog==DIALOG_USB_TRANSFER || b->dialog==DIALOG_TRANSFER)
            return next?HidNpadButton_Down:HidNpadButton_Up;
        return 0;
    }
    if(action!=BR_TOUCH_TAP) return 0;
    const BrHit *hit=br_target(&hit_map,g->x+g->dx,g->y+g->dy);
    if(!hit || hit->type!=touch->target.type || hit->value!=touch->target.value ||
        hit->x!=touch->target.x || hit->y!=touch->target.y ||
        hit->w!=touch->target.w || hit->h!=touch->target.h) return 0;
    // Keys are bound by the renderer's per-dialog allowlist. In particular,
    // no delete, restore or transfer-discard confirmation is touch-enabled.
    if(hit->type==BR_HIT_KEY) return hit->value;
    if(!library) return pointer_menu_hit(b,hit,true,dirty);
    if(hit->type==BR_HIT_ENTRY && hit->value<b->count && !b->items[hit->value].hidden) {
        b->library_column=hit->value%GAME_COLUMNS;
        b->launch_focus.path[0]=0;
        select_entry(b,hit->value);
        *dirty=true;
    }
    return 0;
}
