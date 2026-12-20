// SPDX-License-Identifier: GPL-2.0-only
#ifdef IZ_DIRECT_ENGINE
static void nsp_amount(int x,int y,const char *label,uint64_t amount,unsigned color) {
    char value[48];
    bytes_label(value,sizeof value,amount);
    text(x,y,label,MUTED,PANEL,FOOTER_TEXT,442);
    text(x,y+36,value,color,PANEL,BODY_TEXT,442);
}

static void draw_nsp_dialog(const BrNspPlan *p,const Entry *entry) {
    const int x=474;
    const bool game=br_nsp_original(&p->game), update=br_nsp_original(&p->update);
    const char *question=game && update ? "Keep both original NSZ files?" :
        update ? "Keep the update NSZ?" : "Keep the game NSZ?";
    rounded_panel(x-60,172,1092,726,24,PANEL,0x111a2a);
    text(x,218,p->finished ? question : "Create NSP on microSD",TEXT,PANEL,TITLE_TEXT,972);
    text(x,304,display_name(entry),TEAL,PANEL,BODY_TEXT,972);
    rect(x,372,972,1,OUTLINE);
    if (p->finished) {
        text(x,416,game && update ? "Game and update NSPs verified." :
            update ? "Update NSP verified." : "Game NSP verified.",TEAL,PANEL,BODY_TEXT,972);
        if (game && update) {
            nsp_amount(x,507,"Original game NSZ",p->game.size,TEXT);
            nsp_amount(x+496,507,"Original update NSZ",p->update.size,TEXT);
        } else {
            const BrNspFile *f=update ? &p->update : &p->game;
            nsp_amount(x,507,update ? "Original update NSZ" : "Original game NSZ",f->size,TEXT);
            nsp_amount(x+496,507,update ? "Verified update NSP" : "Verified game NSP",f->package.bytes,TEAL);
        }
        wrapped_title(x,652,game && update ?
            "X deletes the original game and update NSZ files. Both NSPs, other updates and saves will stay on the card." :
            update ? "X deletes only the original update NSZ. The game, update NSP and saves will stay on the card." :
            "X deletes only the original game NSZ. The game NSP, updates and saves will stay on the card.",BODY_TEXT,972);
        return;
    }
    if (p->game.target[0])
        nsp_amount(x,412,p->game.existing ? "Game NSP already on card" : "Game NSP",p->game.package.bytes,TEXT);
    else text(x,412,"Game stays in place",MUTED,PANEL,FOOTER_TEXT,442);
    if (p->update.target[0])
        nsp_amount(x+496,412,p->update.existing ? "Update NSP already on card" : "Update NSP",p->update.package.bytes,TEXT);
    else text(x+496,412,p->update.first[0] ? "Using existing update" : "No separate update",MUTED,PANEL,FOOTER_TEXT,442);
    nsp_amount(x,531,"Additional space needed",p->required,TEAL);
    if (p->space_known) {
        nsp_amount(x+496,531,"Free on microSD",p->available,TEXT);
        if (p->available<p->required)
            nsp_amount(x,647,"Free up at least",p->required-p->available,0xf2bb85);
        else nsp_amount(x,647,"Estimated free after conversion",p->available-p->required,TEXT);
    } else text(x,647,"Cannot read free space. Check the microSD card.",TEXT,PANEL,BODY_TEXT,972);
    wrapped_title(x,766,p->game.split || p->update.split ?
        "Large NSP files will use numbered parts. Originals stay until you choose to delete them." :
        "BreRun will write and verify the NSP beside the original archive.",BODY_TEXT,972);
}
#endif
