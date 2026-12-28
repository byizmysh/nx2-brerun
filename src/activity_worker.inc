// SPDX-License-Identifier: GPL-2.0-only
static void br_activity_load(Browser *b) {
    char dir[704];
    BrActivityPage *p=&b->activity;
    const uint64_t title=b->options_game.title_id;
    memset(p,0,sizeof *p);
    p->partial=!iz_game_data_path(b->storage_app,title,dir,sizeof dir) ||
               !br_activity_read(dir,title,&p->book);
    if (!p->book.serial || storage_cancelled(b)) return;
    if (!br_activity_total(p)) { p->partial=true; p->book.serial=0; return; }
    if (p->book.count<2) return;
    IzSaveProfile names[BR_ACTIVITY_PROFILES]={0};
    for (unsigned i=1;i<p->book.count;i++)
        snprintf(names[i].uid,sizeof names[i].uid,"%016llx%016llx",
            (unsigned long long)p->book.rows[i].uid[1],(unsigned long long)p->book.rows[i].uid[0]);
    IzSaveProfiles profiles={.items=names+1,.count=p->book.count-1};
    history_profile_names(&profiles);
    for (unsigned i=1;i<p->book.count;i++) strcpy(p->names[i],names[i].nickname);
}
