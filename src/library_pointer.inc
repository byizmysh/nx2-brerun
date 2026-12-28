// SPDX-License-Identifier: GPL-2.0-only
static u64 pointer_menu_hit(Browser *b,const BrHit *hit,bool click,bool *dirty) {
    if (hit->type==BR_HIT_LANGUAGE) {
        // Do not change a setting by moving across it.
        if (!click) return 0;
        if (b->dialog==DIALOG_LANGUAGE) b->settings.language=hit->value;
        else if (b->dialog==DIALOG_GLOBAL_LANGUAGE) b->global_settings.language=hit->value;
        else return 0;
        return HidNpadButton_A;
    }
    switch (b->dialog) {
        case DIALOG_STORAGE:
            // Selection only. Never forward a synthetic A to cleanup or restore.
            if (click && !b->storage_scan && !b->storage_verifying && !b->storage_confirm &&
                b->storage_review && hit->value<b->storage_review->count) {
                b->storage_review->cursor=hit->value;
                *dirty=true;
            }
            return 0;
        case DIALOG_SWITCH_SAVES:
            if (!click || b->switch_saves_loading || hit->value>=b->switch_save_count ||
                b->slot_removal.phase!=SLOT_IDLE) return 0;
            b->switch_save_cursor=hit->value;
            break;
        case DIALOG_SAVE_HISTORY:
            if (!click || b->history_job!=HISTORY_NO_ACTION || b->history_menu || b->history_policy ||
                b->history_target || b->history_loading || b->history_list_loading || b->history_list_failed)
                return 0;
            if (b->history_details) {
                if (hit->value<b->history_profiles.count) {
                    b->history_profile=hit->value;
                    *dirty=true;
                }
                return 0;
            }
            if (hit->value>=b->history.count) return 0;
            b->history_cursor=hit->value;
            break;
        case DIALOG_GAME_FOLDER:
            if (folder_select.busy || hit->value>=folder_select.list.count) return 0;
            folder_focus((unsigned)hit->value);
            break;
        case DIALOG_TRANSPORT:
            if (hit->value>1) return 0;
            b->receive_row=hit->value;
            break;
        case DIALOG_PERFORMANCE:
            // The list scrolls relative to its cursor. Hover must not shift
            // another setting underneath the pointer before a click.
            if (!click || hit->value>=hit_map.global_row) return 0;
            b->perf_cursor=hit->value;
            break;
        case DIALOG_CONFIRM_GLOBAL: case DIALOG_CONFIRM_SETTINGS:
            if (!click || hit->value>1 || b->settings_exit ||
                (b->dialog==DIALOG_CONFIRM_GLOBAL && b->draft_paths!=b->session_paths)) return 0;
            b->settings_discard=hit->value!=0;
            break;
        case DIALOG_OPTIONS: b->game_option=hit->value; break;
        case DIALOG_SETTINGS: b->game_setting=hit->value; break;
        case DIALOG_GLOBAL_SETTINGS:
            if (release_ui.opened) {
                if (release_ui.confirm || release_ui.running || release_ui.installed || hit->value>=3) return 0;
                if (release_ui.row!=hit->value) release_ui.message[0]=0;
                release_ui.row=hit->value;
            } else b->global_setting=hit->value;
            break;
        case DIALOG_CARDS:
            if (card_tools.running || hit->value>=card_row_count()) return 0;
#ifdef BR_CARD_UI
            if (card_tools.page==CARD_ARRANGE) {
                if (click && !card_tools.reset_order) {
                    br_card_order_move(&card_tools.order,hit->value);
                    *dirty=true;
                }
                return 0;
            }
#endif
            card_tools.row=hit->value;
            break;
        default: return 0;
    }
    return click ? HidNpadButton_A : 0;
}

#if defined(__SWITCH2__) || defined(BR_TOUCH_TEST)
#include "library_touch.inc"
#endif
typedef struct {
    PadPointer pad;
    BrMouse cursor;
    bool ready;
#if defined(__SWITCH2__) || defined(BR_TOUCH_TEST)
    BrLibraryTouch touch;
#endif
} BrPointer;

static u64 mouse_input(BrPointer *p, Browser *b, const PadState *pad, NavigationPage page,
                         bool enabled,uint64_t now, u64 *held,u64 *pressed,
                         HidAnalogStickState *left,HidAnalogStickState *right,bool *dirty) {
    if (!p->ready) return 0;
    padPointerUpdate(&p->pad,pad);
    const PadPointer *q=&p->pad;
    BrMouseSample sample={q->x,q->y,q->delta_x,q->delta_y,q->wheel_delta_y,q->side,
        padPointerGetButtons(q),enabled && q->active};
    BrPointerAction a=br_pointer_read(&p->cursor,sample,now,WIDTH,HEIGHT);
    if (a.redraw) *dirty=true;
    if (!p->cursor.visible) return 0;
    bool l=q->side==PadPointerSide_Left;
    u64 drop=l ? HidNpadButton_L|HidNpadButton_ZL|HidNpadButton_StickLUp|HidNpadButton_StickLDown|
        HidNpadButton_StickLLeft|HidNpadButton_StickLRight :
        HidNpadButton_R|HidNpadButton_ZR|HidNpadButton_StickRUp|HidNpadButton_StickRDown|
        HidNpadButton_StickRLeft|HidNpadButton_StickRRight;
    *(l ? left : right)=(HidAnalogStickState){0};
    *pressed&=~drop;
    *held&=~drop;
    if (*pressed || hit_map.dialog!=page.dialog || hit_map.page!=page.page ||
        (page.dialog==DIALOG_NONE && (b->items!=hit_map.entries || b->count!=hit_map.entry_count))) return 0;
    if (a.step && (page.axes & HidNpadButton_Up)) return a.step<0 ? HidNpadButton_Up : HidNpadButton_Down;
    if (!a.moved && !a.click && !a.back) return 0;
    const BrHit *hit=br_target(&hit_map,p->cursor.x,p->cursor.y);
    if (a.back && (!hit || hit->type!=BR_HIT_ENTRY || b->view!=VIEW_LIBRARY)) return HidNpadButton_B;
    if (!hit) return 0;
    if (hit->type==BR_HIT_KEY) return a.click ? hit->value : 0;
    if (hit->type==BR_HIT_ENTRY) {
        if (b->dialog!=DIALOG_NONE || hit->value>=b->count || b->items[hit->value].hidden) return 0;
        if (b->view==VIEW_LIBRARY) {
            if (b->scroll!=b->scroll_to) return 0;
            b->library_column=hit->value%GAME_COLUMNS;
            b->launch_focus.path[0]=0;
        }
        select_entry(b,hit->value);
        return a.back ? HidNpadButton_Y : a.click ? HidNpadButton_A : 0;
    }
    return pointer_menu_hit(b,hit,a.click,dirty);
}

static u64 pointer_input(BrPointer *p, Browser *b, const PadState *pad, NavigationPage page,
                         bool enabled,uint64_t now, u64 *held,u64 *pressed,
                         HidAnalogStickState *left,HidAnalogStickState *right,bool *dirty) {
    u64 key=mouse_input(p,b,pad,page,enabled,now,held,pressed,left,right,dirty);
#if defined(__SWITCH2__) || defined(BR_TOUCH_TEST)
    u64 touch=library_touch_input(&p->touch,b,enabled && !key && !*held && !*pressed &&
                                 page.page==hit_map.page && page.dialog==hit_map.dialog &&
                                 !p->cursor.visible,now,dirty);
    if(!key) key=touch;
#endif
    return key;
}

static void paint_pointer(const BrMouse *p) {
    if (!p->visible) return;
    for (int j=-10;j<=10;j++) {
        int span=0;
        while ((span+1)*(span+1)+j*j<=100) ++span;
        int x=p->x-span,y=p->y+j;
        if (y<0 || y>=HEIGHT) continue;
        for (int i=0;i<2*span+1;i++) {
            if (x+i<0 || x+i>=WIDTH) continue;
            const int d=(i-span)*(i-span)+j*j;
            pixels[y*WIDTH+x+i]=rgba(d>64 ? BG : d>16 ? TEAL : TEXT);
        }
    }
}
