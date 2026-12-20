// SPDX-License-Identifier: GPL-2.0-only
typedef struct { PadPointer pad; BrMouse cursor; bool ready; } BrPointer;

static u64 pointer_input(BrPointer *p, Browser *b, const PadState *pad, NavigationPage page,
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
    if (hit->type==BR_HIT_LANGUAGE) {
        // Do not change a setting by moving across it.
        if (!a.click) return 0;
        if (b->dialog==DIALOG_LANGUAGE) b->settings.language=hit->value;
        else if (b->dialog==DIALOG_GLOBAL_LANGUAGE) b->global_settings.language=hit->value;
        else return 0;
        return HidNpadButton_A;
    }
    switch (b->dialog) {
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
                if (a.click && !card_tools.reset_order) {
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
    return a.click ? HidNpadButton_A : 0;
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
