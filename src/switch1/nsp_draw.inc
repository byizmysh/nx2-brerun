// SPDX-License-Identifier: GPL-2.0-only
#ifdef IZ_DIRECT_ENGINE
// Use the same label column and row metrics as Game content. These are
// read-only rows, so keep the actions in the footer.
static int nsp_amount(int y, IzMenuIcon icon, const char *label, uint64_t amount) {
    char value[48];
    bytes_label(value,sizeof value,amount);
    game_menu_icon_row_with_action(y,label,value,false,false,icon,false);
    return y + GAME_MENU_ROW_STEP;
}

static void draw_nsp_dialog(const BrNspPlan *p,const Entry *entry) {
    const bool game=br_nsp_original(&p->game), update=br_nsp_original(&p->update);
    const char *question=game && update ? "Keep both original NSZ files?" :
        update ? "Keep the update NSZ?" : "Keep the game NSZ?";
    game_menu_page(p->finished ? question : "Create NSP on microSD",display_name(entry),
                   p->finished ? MENU_ICON_CHECK : MENU_ICON_PACKAGE_OPEN);
    int y=GAME_MENU_BODY_Y;
    if (p->finished) {
        game_menu_context(game && update ? "Game and update NSPs verified" :
            update ? "Update NSP verified" : "Game NSP verified",TEAL,NULL);
        if (game && update) {
            y=nsp_amount(y,MENU_ICON_ARCHIVE,"Original game NSZ",p->game.size);
            y=nsp_amount(y,MENU_ICON_ARCHIVE,"Original update NSZ",p->update.size);
        } else {
            const BrNspFile *f=update ? &p->update : &p->game;
            y=nsp_amount(y,MENU_ICON_ARCHIVE,update ? "Original update NSZ" : "Original game NSZ",f->size);
            y=nsp_amount(y,MENU_ICON_CHECK,update ? "Verified update NSP" : "Verified game NSP",f->package.bytes);
        }
        wrapped_title(GAME_MENU_X,y+GAME_MENU_SECTION_GAP,game && update ?
            "X deletes the original game and update NSZ files. Both NSPs, other updates and saves will stay on the card." :
            update ? "X deletes only the original update NSZ. The game, update NSP and saves will stay on the card." :
            "X deletes only the original game NSZ. The game NSP, updates and saves will stay on the card.",FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    const bool short_space=p->space_known && p->available<p->required;
    game_menu_context(!p->space_known ? "Cannot read free space. Check the microSD card." :
        short_space ? "Not enough space on microSD" : "Game files",short_space || !p->space_known ? GOLD : TEAL,NULL);
    if (p->game.target[0])
        y=nsp_amount(y,MENU_ICON_GAMEPAD_2,p->game.existing ? "Game NSP already on card" : "Game NSP",p->game.package.bytes);
    else {
        game_menu_icon_row_with_action(y,"Game","Game stays in place",false,false,MENU_ICON_GAMEPAD_2,false);
        y+=GAME_MENU_ROW_STEP;
    }
    if (p->update.target[0])
        y=nsp_amount(y,MENU_ICON_DOWNLOAD,p->update.existing ? "Update NSP already on card" : "Update NSP",p->update.package.bytes);
    else {
        game_menu_icon_row_with_action(y,"Update",p->update.first[0] ? "Using existing update" :
                                      "No separate update",false,false,MENU_ICON_DOWNLOAD,false);
        y+=GAME_MENU_ROW_STEP;
    }
    y=menu_section(y+GAME_MENU_GROUP_GAP,"MICROSD");
    y=nsp_amount(y,MENU_ICON_FILES,"Additional space needed",p->required);
    if (p->space_known) {
        y=nsp_amount(y,MENU_ICON_HARD_DRIVE,"Free on microSD",p->available);
        if (short_space) {
            char value[48];
            bytes_label(value,sizeof value,p->required-p->available);
            menu_row_status(y,"Free up at least",value,false,false,MENU_ICON_HARD_DRIVE,false,"Required",GOLD);
            y+=GAME_MENU_ROW_STEP;
        } else y=nsp_amount(y,MENU_ICON_CHECK,"Estimated free after conversion",p->available-p->required);
    }
    wrapped_title(GAME_MENU_X,y+GAME_MENU_SECTION_GAP,p->game.split || p->update.split ?
        "Large NSP files will use numbered parts. Originals stay until you choose to delete them." :
        "BreRun will write and verify the NSP beside the original archive.",FOOTER_TEXT,GAME_MENU_WIDTH);
}
#endif
