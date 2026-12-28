// SPDX-License-Identifier: GPL-2.0-only
// Gallery draws directly from the existing SD library. The same selection
// drives the dock, controller actions, folder filters and cover requests.
// Interpolate two RGBA pixels, operating on two channels at a time.
static inline uint32_t gallery_mix(uint32_t a,uint32_t b,unsigned weight) {
    const uint32_t rb=0x00ff00ffu;
    return ((((a&rb)*(256-weight)+(b&rb)*weight)>>8)&rb) |
        ((((a>>8)&rb)*(256-weight)+((b>>8)&rb)*weight)&~rb);
}

#include "library_marquee.inc"

static int gallery_sample(int p,int n,int source) {
    int q=((2*p+1)*source*128)/n-128;
    return q<0 ? 0 : q>(source-1)*256 ? (source-1)*256 : q;
}

static inline uint32_t gallery_pair(const unsigned char *p,int offset,int step,unsigned fraction) {
    uint32_t left,right;
    memcpy(&left,p+offset,4);
    memcpy(&right,p+offset+step,4);
    return gallery_mix(left,right,fraction);
}

// Sample at pixel centers. The last tap clamps to the source edge.
static void gallery_image(const Cover *c,int x,int y,int w,int h) {
    if (w<1 || h<1 || w>WIDTH || x<0 || x+w>pixel_width) return;
    if (w==c->width && h==c->height) { cover_pixels(x,y,w,h,c); return; }
    int xs[WIDTH];
    if (w>(int)(sizeof xs/sizeof *xs)) return;
    for (int i=0;i<w;i++) xs[i]=gallery_sample(i,w,c->width);
    for (int j=0;j<h;j++) {
        if (y+j<clip_top || y+j>=clip_bottom) continue;
        const int v=gallery_sample(j,h,c->height);
        const unsigned char *a=c->pixels+(v>>8)*c->width*4;
        const unsigned char *b=a+((v&255)?c->width*4:0);
        uint32_t *dst=pixels+(y+j)*pixel_width+x;
        for (int i=0;i<w;i++) {
            const int u=xs[i],off=(u>>8)*4,step=(u&255)?4:0;
            const uint32_t p=gallery_mix(gallery_pair(a,off,step,u&255),
                                         gallery_pair(b,off,step,u&255),v&255);
            const unsigned alpha=p>>24;
            dst[i]=alpha==255?p:gallery_mix(dst[i],p,alpha)|0xff000000u;
        }
    }
}

// Preserve the exact background pixels behind a rounded frame, including
// the selection ring. Only the small corner regions need antialiasing.
static void gallery_corners(int x,int y,int w,int h,int r,int surround) {
    for (int j=0;j<r;++j) for (int i=0;i<r;++i) {
        float a=r-i-.5f,b=r-j-.5f;
        float d=sqrtf(a*a+b*b)-r+.5f;
        if (d<=0) break;
        unsigned weight=d>=1?256:(unsigned)(256*d);
        for (int side=0;side<2;side++) {
            int row=y+(side?h-j-1:j);
            if (row<clip_top || row>=clip_bottom) continue;
            uint32_t bg=rgba(surround>=0?(unsigned)surround:blend_color(br_palette->top,BG,row*255u/(HEIGHT-1)));
            uint32_t *line=pixels+row*pixel_width+x;
            line[i]=gallery_mix(line[i],bg,weight);
            line[w-1-i]=gallery_mix(line[w-1-i],bg,weight);
        }
    }
}

static unsigned gallery_tint(const Cover *c,const Entry *e) {
    if (!c || !c->pixels || c->width<1 || c->height<1) return tile_color(e);
    unsigned red=0,green=0,blue=0,total=0;
    for (int j=0;j<8;j++) for (int i=0;i<8;i++) {
        int x=(2*i+1)*c->width/16,y=(2*j+1)*c->height/16;
        const unsigned char *p=c->pixels+4*(y*c->width+x);
        unsigned weight=8+abs(p[0]-p[1])+abs(p[1]-p[2])+abs(p[2]-p[0]);
        red+=p[0]*weight; green+=p[1]*weight; blue+=p[2]*weight; total+=weight;
    }
    return (red/total<<16)|(green/total<<8)|(blue/total);
}

// Break on word boundaries wherever possible. Prefer two lines,
// falling back to three tighter lines before truncating a long name.
static int gallery_lines(const char *name,int scale,int width,char parts[][512],int limit) {
    int lines=0;
    while (*name && lines<limit) {
        const char *p=name,*fit=name,*gap=NULL;
        int used=0;
        while (*p && p-name<507) {
            const char *here=p;
            unsigned cp=next_utf8(&p);
            const unsigned char *glyph=font_find(cp,scale);
            if (cp==' ' && here>name) gap=here;
            if (glyph) used+=glyph[12];
            if (used>width) break;
            fit=p;
        }
        if (*fit && gap) fit=gap;
        if (fit==name) return limit+1;
        memcpy(parts[lines],name,fit-name);
        parts[lines++][fit-name]=0;
        name=fit;
        while (*name==' ') name++;
    }
    return *name?limit+1:lines;
}

static void gallery_caption(int x,int y,int w,int h,const char *name) {
    char parts[7][512];
    int limit=h>180?7:3;
    int scale=w<170?DETAIL_TEXT:BODY_TEXT;
    int count=gallery_lines(name,scale,w,parts,limit);
    if (scale!=DETAIL_TEXT && count>limit-1) {
        scale=DETAIL_TEXT;
        count=gallery_lines(name,scale,w,parts,limit);
    }
    if (count>limit) {
        // Keep the distinguishing suffix of games with a shared series name.
        const char *p=name+strlen(name);
        int room=w-text_width("…",scale);
        while (p>name) {
            const char *q=p-1;
            while (q>name && (*q&0xc0)==0x80) --q;
            if (text_width(q,scale)>room) break;
            p=q;
        }
        const char *gap=strchr(p,' ');
        if (gap && gap[1] && text_width(gap+1,scale)>room/2) p=gap+1;
        snprintf(parts[limit-1],sizeof parts[0],"…%.508s",p);
        count=limit;
    }
    int step=scale==DETAIL_TEXT?24:29;
    y+=(h-step*count)/2-1;
    for (int i=0;i<count;i++) {
        int len=text_width(parts[i],scale);
        text(x+(w-len)/2,y+i*step,parts[i],TEXT,BG,scale,len);
    }
}

static void gallery_art(const Entry *e,const Cover *c,int x,int y,int width,int height) {
    unsigned tone=gallery_tint(c,e);
    unsigned base=blend_color(BG,tone,96);
    for (int j=0;j<height;j++)
        rect(x,y+j,width,1,blend_color(base,BG,j*125u/height));
    if (!c || !c->pixels || c->width<1 || c->height<1) {
        const int inset=width<190?58:90;
        menu_icon(x+(width-48)/2,y+inset-52,MENU_ICON_PACKAGE_OPEN,48,TEAL);
        gallery_caption(x+10,y+inset,width-20,height-inset-10,display_name(e));
        return;
    }
    int h=width*c->height/c->width;
    if (h>height-70) {
        int w=h>height?height*c->width/c->height:width;
        gallery_image(c,x+(width-w)/2,y,w>0?w:1,h>height?height:h);
        return;
    }
    gallery_image(c,x,y,width,h);
    int fade=h/6;
    for (int j=0;j<fade;j++) {
        int row=y+h-1-j;
        if (row<clip_top || row>=clip_bottom) continue;
        uint32_t *line=pixels+row*pixel_width+x;
        uint32_t shade=rgba(blend_color(base,BG,(h-j-1)*125u/height));
        for (int i=0;i<width;i++) line[i]=gallery_mix(line[i],shade,256u*(fade-j)*(fade-j)/(fade*fade));
    }
    gallery_caption(x+9,y+h-4,width-18,height-h+4,display_name(e));
}

// The UI owns a page of baked artwork. Selection, badges and antialiased
// corners are drawn after the copy, so neither focus nor warnings go stale.
typedef struct {
    uint32_t *data;
    uint64_t revision,key,title;
    const BrLibraryTheme *theme;
    int w,h;
    char label[512];
} BrBakedTile;
static BrBakedTile baked[BR_GALLERY_PAGE];
static size_t baked_bytes;
static void clear_baked_tiles(void) {
    for (unsigned i=0;i<BR_GALLERY_PAGE;i++) free(baked[i].data);
    memset(baked,0,sizeof baked);
    baked_bytes=0;
}
static void gallery_cached_art(const Entry *e,const CoverSlot *slot,size_t index,
                               int x,int y,int w,int h) {
    const Cover *image=slot ? &slot->image : NULL;
    const char *title=display_name(e);
    BrBakedTile *t=&baked[index%BR_GALLERY_PAGE];
    // While a cover is pending (or missing), the gradient, icon and wrapped
    // caption are stable too. Revision zero is reserved for that placeholder.
    const bool ready=image && image->pixels;
    const uint64_t revision=ready?slot->revision:0;
    const uint64_t key=ready?slot->key:tile_color(e);
    if ((ready && !revision) || w<1 || w>304 || h<1 || h>456 ||
        x<0 || x+w>pixel_width || y<0 || y+h>HEIGHT || strlen(title)>=sizeof t->label) {
        gallery_art(e,image,x,y,w,h);
        return;
    }
    if (t->data && t->revision==revision && t->key==key &&
        t->title==e->title_id && t->w==w && t->h==h && t->theme==br_palette && !strcmp(t->label,title)) {
        for (int j=0;j<h;j++) if (y+j>=clip_top && y+j<clip_bottom)
            memcpy(pixels+(y+j)*pixel_width+x,t->data+j*w,w*sizeof(uint32_t));
        return;
    }
    gallery_art(e,image,x,y,w,h);
    if (y<clip_top || y+h>clip_bottom) return;
    size_t size=(size_t)w*h*sizeof(uint32_t);
    if (t->w!=w || t->h!=h) {
        baked_bytes-=(size_t)t->w*t->h*sizeof(uint32_t);
        free(t->data);
        *t=(BrBakedTile){0};
        if (baked_bytes+size>4*1024*1024) clear_baked_tiles();
        if (!(t->data=malloc(size))) return;
        baked_bytes+=size;
        t->w=w;
        t->h=h;
    }
    t->theme=br_palette;
    t->revision=revision;
    t->key=key;
    t->title=e->title_id;
    strcpy(t->label,title);
    for (int j=0;j<h;j++) memcpy(t->data+j*w,pixels+(y+j)*pixel_width+x,w*sizeof(uint32_t));
}

static void gallery_tile(const Browser *b,size_t index,int x,int y,int width,int height) {
    const Entry *e=b->items+index;
    const bool blocked=library_needs_details(b,e);
    const CoverSlot *slot=find_cover(b,e);
    // Let a real portrait determine its frame rather than adding side bars.
    if (slot && slot->image.pixels && slot->image.height>0 && slot->image.width>0) {
        const int fit=height*slot->image.width/slot->image.height;
        if (fit>=width*3/4 && fit<width) { x+=(width-fit)/2; width=fit; }
        else if (fit>width && width*slot->image.height/slot->image.width>height-70) {
            const int h=width*slot->image.height/slot->image.width;
            y+=(height-h)/2;
            height=h;
        }
    }
    if (index==b->selected) {
        rect(x-9,y-9,width+18,height+18,blocked?GOLD:TEAL);
        rect(x-4,y-4,width+8,height+8,BG);
    }
    gallery_cached_art(e,slot,index,x,y,width,height);
    gallery_corners(x,y,width,height,17,index==b->selected?(int)BG:-1);
    if (index==b->selected) {
        gallery_corners(x-4,y-4,width+8,height+8,21,blocked?GOLD:TEAL);
        gallery_corners(x-9,y-9,width+18,height+18,26,-1);
    }
    if (e->favorite) {
        const int left=x+width-45;
        rounded_panel(left,y+9,36,36,18,BG,BG);
        rect(left+11,y+17,14,13,GOLD);
        for (int i=0;i<7;++i) {
            rect(left+11,y+30+i,7-i,1,GOLD);
            rect(left+18+i,y+30+i,7-i,1,GOLD);
        }
    }
    if (blocked) {
        rounded_panel(x+9,y+9,38,38,19,HOST_WARNING_BG,HOST_WARNING_BG);
        menu_icon(x+12,y+12,host_blocks_game(b,e)?MENU_ICON_GAMEPAD_2:MENU_ICON_FILE_SEARCH,32,GOLD);
    }
#ifdef BR_POINTER_UI
    br_bind(&hit_map,x,y,width,height,BR_HIT_ENTRY,index);
#endif
}

// Controls and status chips share a vertical axis at y=80.
static void gallery_page_key(int x,const char *key,bool enabled) {
    rounded_panel(x,61,44,38,10,CONTROL,CONTROL);
    key_mark(x+22,80,key,enabled?TEXT:MUTED,CONTROL,DETAIL_TEXT);
#ifdef BR_POINTER_UI
    if (enabled) br_bind(&hit_map,x-7,49,58,62,BR_HIT_KEY,*key=='L'?HidNpadButton_L:HidNpadButton_R);
#endif
}

static bool gallery_memory_risk(const Browser *b,const Entry *game) {
    if (!b->host_graphics || b->scanning || !b->card_ready || !b->card_details.direct ||
        library_needs_details(b,game) || game->arm32 ||
        (switch1_can_direct(game) && b->original_global_settings.layered1)) return false;
    const BrGraphicsHistory *h=&b->card_details.graphics;
    return h->observed>b->host_graphics || h->requested>b->host_graphics ||
           (h->exhausted && h->recorded_limit>=b->host_graphics);
}

static void gallery_header(const Browser *b,size_t count,size_t first) {
    const size_t per_page=b->original_global_settings.focus?BR_FOCUS_PAGE:BR_GALLERY_PAGE;
    const bool one=b->host_platform==IZ_HOST_SWITCH1,two=b->host_platform==IZ_HOST_SWITCH2;
    const unsigned ink=one ? 0x9acbff : two ? 0xcbb1ff : MUTED;
    const unsigned fill=blend_color(PANEL,ink,36);
    rect(1578,49,278,62,fill);
    gallery_corners(1578,49,278,62,17,-1);
    menu_icon(1602,64,MENU_ICON_GAMEPAD_2,32,ink);
    text(1650,cap_y(80,BODY_TEXT),one?"Switch 1 host":two?"Switch 2 host":"Host unknown",ink,fill,BODY_TEXT,202);

    // The measured host limit is neither free memory nor game usage.
    const bool low=b->selected<count && gallery_memory_risk(b,b->items+b->selected);
    const unsigned accent=low?GOLD:TEAL;
    const unsigned memory_bg=blend_color(PANEL,accent,23);
    rect(1180,49,380,62,memory_bg);
    gallery_corners(1180,49,380,62,17,-1);
    menu_icon(1204,64,MENU_ICON_MEMORY_STICK,32,accent);
    text(1248,cap_y(80,BODY_TEXT),"Graphics limit",TEXT,memory_bg,BODY_TEXT,181);
    char limit[32];
    if (b->host_graphics) snprintf(limit,sizeof limit,"%u MiB",b->host_graphics);
    else strcpy(limit,"N/A");
    const int scale=text_width(limit,BODY_TEXT)>128?DETAIL_TEXT:BODY_TEXT;
    const int width=text_width(limit,scale);
    text(1540-(width>130?130:width),cap_y(80,scale),limit,b->host_graphics?accent:MUTED,memory_bg,scale,130);

    if (b->recovery_retry) {
        rounded_panel(550,49,610,62,17,HOST_WARNING_BG,HOST_WARNING_BG);
        text(573,cap_y(80,FOOTER_TEXT),br_recovery_title(&b->recovery_hint),GOLD,HOST_WARNING_BG,FOOTER_TEXT,336);
        rounded_panel(925,61,53,38,10,CONTROL,CONTROL);
        key_mark(951,80,"ZL",TEXT,CONTROL,DETAIL_TEXT);
        text(990,cap_y(80,FOOTER_TEXT),"Recovery",TEXT,HOST_WARNING_BG,FOOTER_TEXT,159);
#ifdef BR_POINTER_UI
        br_bind(&hit_map,550,49,610,62,BR_HIT_KEY,HidNpadButton_ZL);
#endif
        return;
    }
    // X always opens the Library menu, even in a filtered view.
    const bool paged=count>per_page;
    const int left=538,right=paged?900:945;
    char view[144];
    if (b->scanning) strcpy(view,"Refreshing…");
    else if (card_view.type==BR_ALL) snprintf(view,sizeof view,"%zu game%s",count,count==1?"":"s");
    else snprintf(view,sizeof view,"%s · %zu",card_view.type==BR_RECENT?"Recent":card_view_name(),count);
    rounded_panel(left,49,right-left,62,17,PANEL,PANEL);
    rounded_panel(left+14,61,38,38,19,TEAL,TEAL);
    key_mark(left+33,80,"X",BG,TEAL,BODY_TEXT);
    text(left+65,cap_y(80,BODY_TEXT),"Library",TEXT,PANEL,BODY_TEXT,104);
    rect(left+172,66,2,28,OUTLINE);
    text(left+192,cap_y(80,FOOTER_TEXT),view,TEAL,PANEL,FOOTER_TEXT,right-left-204);
#ifdef BR_POINTER_UI
    br_bind(&hit_map,left,49,right-left,62,BR_HIT_KEY,HidNpadButton_X);
#endif
    if (count>per_page) {
        char page[48];
        snprintf(page,sizeof page,"%zu / %zu",first/per_page+1,(count-1)/per_page+1);
        gallery_page_key(917,"L",first!=0);
        gallery_page_key(1100,"R",first+per_page<count);
        int w=text_width(page,DETAIL_TEXT);
        text(1031-(w>132?132:w)/2,cap_y(80,DETAIL_TEXT),page,TEXT,BG,DETAIL_TEXT,132);
    }
}

static void gallery_actions(const Browser *b,const Entry *e) {
    const bool details=library_needs_details(b,e);
    const LibraryAlternative alt=library_alternative(b,e);
    const bool direct=alt==PLAY_LAYERED1 || alt==PLAY_LAYERED2;
    const bool other=direct || alt==PLAY_DIRECT1 || alt==PLAY_DIRECT2;
    const bool focus=b->original_global_settings.focus;
    const int mid=focus?250:1678, cy=focus?541:859;
    const int second=focus?573:mid, line=focus?cy:925;
    const unsigned fill=details ? GOLD : TEAL;
    const char *label=details?"Details":"Play";
    const int left=mid-(40+14+text_width(label,BODY_TEXT))/2;
    rect(mid-148,cy-35,296,70,fill);
    gallery_corners(mid-148,cy-35,296,70,17,PANEL);
    rect(left,cy-20,40,40,BG);
    gallery_corners(left,cy-20,40,40,20,fill);
    key_mark(left+20,cy,"A",fill,BG,BODY_TEXT);
    text(left+54,cap_y(cy,BODY_TEXT),label,BG,fill,BODY_TEXT,128);
#ifdef BR_POINTER_UI
    br_bind(&hit_map,mid-148,cy-35,296,70,BR_HIT_KEY,HidNpadButton_A);
#endif
    if (other) {
        const char *once=direct?"LayeredFS once":"Direct once";
        const int start=second-(60+text_width(once,FOOTER_TEXT))/2;
        rounded_panel(start,line-17,48,34,9,CONTROL,CONTROL);
        key_mark(start+24,line,"ZL",TEXT,CONTROL,DETAIL_TEXT);
        text(start+60,cap_y(line,FOOTER_TEXT),once,TEXT,PANEL,FOOTER_TEXT,210);
#ifdef BR_POINTER_UI
        br_bind(&hit_map,second-148,line-26,296,54,BR_HIT_KEY,HidNpadButton_ZL);
#endif
    }
}

// Keep advisory messages distinct from blockers. Never infer a failed
// launch from the host class or an earlier memory high-water mark.
static const char *gallery_hint(const Browser *b,const Entry *e,char budget[96]) {
    if (host_blocks_game(b,e)) return "Switch 2 host required";
    if (library_needs_details(b,e)) return card_source(e);
    const char *issue=br_library_issue(b,e);
    if (issue) return issue;
    if (e->arm32) return "LayeredFS requires a matching 32-bit donor";
    if (gallery_memory_risk(b,e)) {
        const BrGraphicsHistory *h=&b->card_details.graphics;
        if (h->requested>b->host_graphics)
            snprintf(budget,96,"Direct requested %u MiB. Try another host",h->requested);
        else if (h->observed>b->host_graphics)
            snprintf(budget,96,"Direct used %u MiB. Try another host",h->observed);
        else snprintf(budget,96,"Direct hit its %u MiB limit. Try another host",h->recorded_limit);
        return budget;
    }
    if (b->card_ready && !b->scanning && b->card_details.direct && !library_needs_details(b,e) &&
        (game_is_switch2(e) || (switch1_can_direct(e) && !b->original_global_settings.layered1)) &&
        b->host_graphics && b->card_details.graphics.stalled_limit>=b->host_graphics)
        return "Video stalled. Try a higher graphics limit";
    if (suggest_switch1_host(b,e) && !b->original_global_settings.layered1) return "Switch 1 host recommended";
    if (e->archive && !e->layered_prepared) return "Import needed";
    if (e->switch1 && !e->layered_prepared && (!switch1_can_direct(e) || b->original_global_settings.layered1))
        return "LayeredFS files need preparation";
    return NULL;
}

static const char *library_mod_label(const Browser *b) {
    if (!b->card_ready) return "";
    const char *mods=b->card_details.mods;
    if (!*mods) return "Mods unavailable";
    return !strcmp(mods,"Mods: none selected") ? "No mods selected" : mods;
}

static void draw_gallery(const Browser *b) {
    const size_t count=br_card_visible(b->items,b->count);
    const size_t first=br_gallery_first(b->selected);
    gallery_header(b,count,first);
    if (!count || b->selected>=count) {
        const char *empty=b->scanning?"Searching the SD card…":"No games in this view";
        text((WIDTH-text_width(empty,BODY_TEXT))/2,492,empty,MUTED,BG,BODY_TEXT,960);
        return;
    }
    const size_t shown=count-first<BR_GALLERY_PAGE?count-first:BR_GALLERY_PAGE;
    int cols=(int)br_gallery_columns(shown);
    if (shown<(size_t)cols) cols=(int)shown;
    const bool single=shown<=(size_t)cols;
    // A short last shelf can give the art more room without shrinking the dock.
    const int gap=26+br_spacing();
    const int width=(single && cols<=5?304:single && cols==6?268:cols<=7?222:196)-br_spacing();
    const int height=single?width*3/2:(cols<=7?302:294)-br_spacing();
    const int top=single?471-height/2:471-height-14-br_spacing()/2;
    for (size_t i=0;i<shown;++i) {
        int col=(int)i%cols,row=(int)i/cols;
        int n=(int)shown-row*cols;
        if (n>cols) n=cols;
        const int x=(WIDTH-n*width-(n-1)*gap)/2+col*(width+gap);
        gallery_tile(b,first+i,x,top+row*(height+28+br_spacing()),width,height);
    }
    const Entry *e=b->items+b->selected;
    const IzGameCardDetails *info=&b->card_details;
    const char *platform=e->switch2_edition?"Switch 2 Edition":game_is_switch2(e)?"Switch 2":
        (e->switch1 || e->title_id>>56==1)?"Switch 1":"Unknown";
    char size[40]="",version[36]="",meta[128],budget[96];
    if (e->bytes && !e->directory) bytes_label(size,sizeof size,e->bytes);
    if (b->card_ready && *info->active_version) strcpy(version,info->active_version);
    else card_version(e,version,sizeof version);
    snprintf(meta,sizeof meta,"%s%s%s%s%s",entry_type(e),*size?"   ·   ":"",size,*version?"   ·   ":"",version);
    const char *hint=gallery_hint(b,e,budget);
    const int split=904;
    // The dock must not change colour when asynchronous artwork arrives.
    const unsigned tone=tile_color(e);
    uint32_t ramp[1792];
    for (int i=0;i<1792;++i) {
        int strength=94*(1792-i)/1792;
        ramp[i]=rgba(blend_color(PANEL,tone,strength*strength/128));
    }
    for (int y=810;y<960;y++) if (y>=clip_top && y<clip_bottom)
        memcpy(pixels+y*pixel_width+64,ramp,sizeof ramp);
    gallery_corners(64,810,1792,150,24,-1);
    library_title(96,cap_y(853,TITLE_TEXT),split-124,TITLE_TEXT,display_name(e));
    const int after=96+text_width(platform,br_info_text(BODY_TEXT))+26;
    text(96,cap_y(916,br_info_text(BODY_TEXT)),platform,TEAL,PANEL,br_info_text(BODY_TEXT),after-96);
    text(after,cap_y(916,br_info_text(FOOTER_TEXT)),meta,MUTED,PANEL,br_info_text(FOOTER_TEXT),split-after-22);
    rect(split,833,2,104,OUTLINE);

    const int x=split+30,room=(b->notice[0]?1260:1508)-x-44;
    const char *route=b->card_ready && info->route[0]?info->route:"";
    const char *mods=library_mod_label(b);
    const bool warning=b->card_ready && info->mod_warning;
    char timestamp[64], date[32];
    char report[96];
    const char *outcome=hint ? NULL : br_card_report(b,e,report);
    const char *note=hint ? hint : outcome;
    IzMenuIcon note_icon=MENU_ICON_USER_ROUND;
    if (outcome) note_icon=MENU_ICON_GAMEPAD_2;
    if (!note && b->card_ready) {
        if (*info->profile) note=info->profile;
        else if (info->times.modified.state==IZ_CARD_TIME_FOUND) {
            snprintf(timestamp,sizeof timestamp,"Slot updated  %s",card_time_text(info->times.modified,"",date));
            note=timestamp;
            note_icon=MENU_ICON_HARD_DRIVE;
        } else if (info->times.modified.state==IZ_CARD_TIME_EMPTY) {
            note="No saved files in this slot";
            note_icon=MENU_ICON_HARD_DRIVE;
        } else if (info->times.modified.state!=IZ_CARD_TIME_READING && *info->accounts) note=info->accounts;
    }
    const int save_y=843,mods_y=884;
    if (b->card_ready) {
        menu_icon(x,save_y-16,MENU_ICON_SAVE,32,TEAL);
        text(x+46,cap_y(save_y,br_info_text(BODY_TEXT)),route,TEXT,PANEL,br_info_text(BODY_TEXT),room);
        menu_icon(x,mods_y-16,MENU_ICON_PUZZLE,32,warning?GOLD:TEAL);
        text(x+46,cap_y(mods_y,br_info_text(FOOTER_TEXT)),mods,warning?GOLD:MUTED,PANEL,br_info_text(FOOTER_TEXT),room);
    }
    if (note) {
        const IzMenuIcon icon=!hint ? note_icon : hint==budget ? MENU_ICON_MEMORY_STICK :
            host_blocks_game(b,e) || suggest_switch1_host(b,e) ? MENU_ICON_GAMEPAD_2 : MENU_ICON_FILE_SEARCH;
        menu_icon(x,909,icon,32,hint?GOLD:MUTED);
        text(x+46,cap_y(925,br_info_text(FOOTER_TEXT)),note,hint?GOLD:outcome?TEAL:MUTED,PANEL,br_info_text(FOOTER_TEXT),room);
    }
    if (!b->notice[0]) gallery_actions(b,e);
}
