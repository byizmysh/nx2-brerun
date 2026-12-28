// SPDX-License-Identifier: GPL-2.0-only
// The same selection, worker and launch actions as Gallery. No SD reads here.
static void focus_title(const char *label) {
#ifdef BR_FOCUS_FONT
    int scale=BR_FOCUS_FONT;
    // Avoid mixing large Latin and smaller fallback glyphs on the same line.
    for (const char *p=label; *p;)
        if (next_utf8(&p)>=0x3000) { scale=TITLE_TEXT; break; }
#else
    int scale=TITLE_TEXT;
#endif
    library_title(102,cap_y(287,scale),858,scale,label);
}

// Cache only the resampled artwork. Text, actions and badges stay live.
// The nine regular covers share a bounded budget with the current wide banner.
typedef struct {
    uint32_t *data;
    uint64_t title, revision, key;
    unsigned tint;
    const BrLibraryTheme *palette;
    int w,h;
} BrFocusArt;
#define BR_FOCUS_CACHE 1
static BrFocusArt focus_art[BR_FOCUS_PAGE+1];
static size_t focus_bytes;
static void clear_focus_art(void) {
    for (unsigned i=0;i<=BR_FOCUS_PAGE;++i) free(focus_art[i].data);
    memset(focus_art,0,sizeof focus_art);
    focus_bytes=0;
}

static void focus_image(const Cover *image,int x,int y,int w,int h,const CoverSlot *slot,
                        uint64_t id,unsigned index,unsigned tint) {
    const bool banner=index==BR_FOCUS_PAGE;
    if (w<=0 || h<=0 || x<0 || x+w>pixel_width) return;
    if ((!banner && (!slot || !slot->revision)) || y<clip_top || y+h>clip_bottom) {
        gallery_image(image,x,y,w,h);
        return;
    }
    BrFocusArt *cache=focus_art+index;
    const uint64_t revision=slot?slot->revision:0, key=slot?slot->key:0;
    const size_t row=(size_t)w*sizeof(uint32_t);
    if (cache->data && cache->w==w && cache->h==h && cache->revision==revision &&
        cache->key==key && cache->title==id && cache->palette==br_palette && cache->tint==tint) {
        for (int j=0;j<h;++j)
            memcpy(pixels+(y+j)*pixel_width+x,cache->data+j*w,row);
        return;
    }
    gallery_image(image,x,y,w,h);
    if (cache->w!=w || cache->h!=h) {
        focus_bytes-=(size_t)cache->w*cache->h*sizeof(uint32_t);
        free(cache->data);
        *cache=(BrFocusArt){0};
        if (focus_bytes+row*h>8u*1024*1024) clear_focus_art();
        cache->data=malloc(row*h);
        if (!cache->data) return;
        cache->w=w; cache->h=h;
        focus_bytes+=row*h;
    }
    cache->revision=revision; cache->key=key; cache->title=id;
    cache->palette=br_palette; cache->tint=tint;
    for (int j=0;j<h;++j)
        memcpy(cache->data+j*w,pixels+(y+j)*pixel_width+x,row);
}

static void focus_backdrop(const Entry *game,const CoverSlot *slot,const Cover *wide,unsigned index) {
    const Cover *c=slot?&slot->image:NULL;
    const unsigned tint=gallery_tint(c,game);
    const unsigned edge=blend_color(PANEL,tint,126);
    uint32_t gradient[1792];
    for (int i=0;i<1792;i++) {
        int dist=abs(1480-i);
        unsigned amount=dist>=1400?0:(1400-dist)*255/1400;
        gradient[i]=rgba(blend_color(PANEL,edge,amount*amount/255));
    }
    for (int y=143;y<609;y++)
        if (y>=clip_top && y<clip_bottom) memcpy(pixels+y*pixel_width+64,gradient,sizeof gradient);
    if (wide && wide->pixels && wide->height>0 && wide->width>0) {
        // Fit the full height, then soften the transition towards the text.
        int width=466*wide->width/wide->height;
        if (width>1792) width=1792;
        int x=1856-width;
        focus_image(wide,x,143,width,466,slot,game->title_id,BR_FOCUS_PAGE,tint);
        const int left=x>960?x:960;
        int edge=x+240;
        if (edge<1380) edge=1380;
        if (edge>1856) edge=1856;
        unsigned weights[1792];
        for (int i=x;i<edge;++i) {
            unsigned alpha=i<=left?0:(i-left)*256/(edge-left);
            weights[i-x]=alpha*alpha/256;
        }
        for (int y=143;y<609;y++) if (y>=clip_top && y<clip_bottom) {
            uint32_t *row=pixels+y*pixel_width;
            for (int i=x;i<edge;i++) {
                row[i]=gallery_mix(gradient[i-64],row[i],weights[i-x]);
            }
        }
    } else if (c && c->pixels && c->width>0 && c->height>0) {
        int h=408,w=h*c->width/c->height;
        if (w>600) { w=600; h=w*c->height/c->width; }
        if (w>0 && h>0) {
            const int x=1538-w/2,y=376-h/2;
            focus_image(c,x,y,w,h,slot,game->title_id,index,tint);
            if (w>46 && h>46) gallery_corners(x,y,w,h,22,blend_color(PANEL,edge,200));
        }
    } else menu_icon(1514,352,MENU_ICON_PACKAGE_OPEN,48,TEAL);
    gallery_corners(64,143,1792,466,26,-1);
}

static void draw_focus(const Browser *b) {
    const size_t count=br_card_visible(b->items,b->count);
    if (!count || b->selected>=count) {
        draw_gallery(b);
        if (b->notice[0]) draw_notice(b,814);
        return;
    }
    const size_t first=b->selected-b->selected%BR_FOCUS_PAGE;
    gallery_header(b,count,first);
    const Entry *e=&b->items[b->selected];
    const CoverSlot *slot=find_cover(b,e);
    bool current_banner=e->title_id && b->banner_id==e->title_id;
#ifndef IZ_PREVIEW
    current_banner=current_banner && b->banner_epoch==b->cover_worker.epoch;
#endif
    focus_backdrop(e,slot,current_banner?&b->banner:NULL,b->selected%BR_FOCUS_PAGE);
    const IzGameCardDetails *info=&b->card_details;
    char version[36]="",size[40]="",meta[192],budget[96];
    if (b->card_ready && info->active_version[0]) strcpy(version,info->active_version);
    else card_version(e,version,sizeof version);
    if (e->bytes && !e->directory) bytes_label(size,sizeof size,e->bytes);
    const char *platform=e->switch2_edition?"Switch 2 Edition":game_is_switch2(e)?"Switch 2":
        (e->switch1 || e->title_id>>56==1)?"Switch 1":"Unknown";
    snprintf(meta,sizeof meta,"%s    ·    %s%s%s%s%s",platform,entry_type(e),
        *size?"    ·    ":"",size,*version?"    ·    ":"",version);
    menu_icon(102,174,MENU_ICON_GAMEPAD_2,32,TEAL);
    text(148,cap_y(190,br_info_text(BODY_TEXT)),meta,TEAL,PANEL,br_info_text(BODY_TEXT),925);
    focus_title(display_name(e));
    const char *route=b->card_ready && *info->route?info->route:"";
    const char *mods=library_mod_label(b);
    const bool warning=b->card_ready && info->mod_warning;
    if (b->card_ready) {
        menu_icon(102,385,MENU_ICON_SAVE,32,TEAL);
        text(148,cap_y(401,br_info_text(BODY_TEXT)),route,TEXT,PANEL,br_info_text(BODY_TEXT),494);
        menu_icon(664,385,MENU_ICON_PUZZLE,32,warning?GOLD:TEAL);
        text(710,cap_y(401,br_info_text(FOOTER_TEXT)),mods,warning?GOLD:TEXT,PANEL,br_info_text(FOOTER_TEXT),416);
    }
    const char *hint=gallery_hint(b,e,budget);
    char report[96];
    const char *outcome=hint ? NULL : br_card_report(b,e,report);
    if (hint || outcome) text(102,440,hint?hint:outcome,hint?GOLD:TEAL,PANEL,br_info_text(FOOTER_TEXT),1030);
    else if (b->card_ready && info->profile[0]) text(102,440,info->profile,MUTED,PANEL,br_info_text(FOOTER_TEXT),1030);
    gallery_actions(b,e);
    if (b->notice[0]) draw_notice(b,411);
    text(76,cap_y(645,BODY_TEXT),card_view_name(),TEXT,BG,BODY_TEXT,900);
    const char *help="↑  Library     ↓  Game options";
    text(1844-text_width(help,FOOTER_TEXT),cap_y(645,FOOTER_TEXT),help,MUTED,BG,FOOTER_TEXT,520);
    const int n=(int)(count-first<BR_FOCUS_PAGE?count-first:BR_FOCUS_PAGE);
    const int gap=24+br_spacing(), tile=174-br_spacing();
    const int left=(WIDTH-n*tile-(n-1)*gap)/2;
    for (int i=0;i<n;i++) gallery_tile(b,first+i,left+i*(tile+gap),688+br_spacing()*3/4,tile,tile*3/2);
}
