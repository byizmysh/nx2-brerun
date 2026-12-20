// SPDX-License-Identifier: GPL-2.0-only
static void draw_slot_removal(const Browser *b) {
    const SaveSlotRemoval *r = &b->slot_removal;
    const char *name = b->save_title;
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_LAYERED) name = b->layered.name;
#endif
    const int x = GAME_MENU_X, y = GAME_MENU_BODY_Y, w = GAME_MENU_WIDTH;
    game_menu_page(r->phase == SLOT_CHECK ? "Checking slot…" :
                   r->phase == SLOT_DELETE ? "Deleting slot…" :
                   r->phase == SLOT_FAILED ? "Check saved data" : "Delete save slot?", name, MENU_ICON_TRASH);
    char label[80];
    snprintf(label, sizeof label, "%s  ·  Slot %u%s", r->direct ? "Direct" : "LayeredFS", r->number,
             r->direct && r->number == b->direct_slot ? "  ·  Active" : "");
    const char *leaf = strstr(r->path, "/saves/");
    game_menu_icon_row_with_action(y,label,leaf ? leaf+1 : "",true,r->phase == SLOT_CONFIRM,MENU_ICON_SAVE,false);
    if (r->phase == SLOT_FAILED) {
        wrapped_title(x,y+100,r->problem,FOOTER_TEXT,w);
    } else if (r->phase == SLOT_CONFIRM) {
        wrapped_title(x,y+98,"All player profiles and shared progress in this slot will be permanently deleted.",BODY_TEXT,w);
        wrapped_title(x,y+214,"Other slots, backups and snapshots will stay on the SD card.",FOOTER_TEXT,w);
        wrapped_title(x,y+307,"Using this slot again starts a new playthrough.",FOOTER_TEXT,w);
        text(x,796,"This cannot be undone.",GOLD,PANEL,FOOTER_TEXT,w);
    }
}
