// SPDX-License-Identifier: GPL-2.0-only
// Only the name moves. Keep the current gradient row to erase the old glyphs
// without re-reading or resampling covers. All coordinates are in UI pixels.
typedef struct {
    char name[512];
    uint64_t start, now, next;
    int x, y, width, scale, distance, offset;
    bool cached;
    uint32_t background[1000];
} BrMarquee;
static BrMarquee title_scroll;

static int title_offset(int distance, uint64_t elapsed) {
    if (distance<=0) return 0;
    const uint64_t pause=1200, travel=((uint64_t)distance*1000+71)/72;
    const uint64_t half=pause+travel;
    uint64_t t=(elapsed/1000000)%(2*half);
    bool back=t>=half;
    if (back) t-=half;
    int move=t<=pause ? 0 : (int)((t-pause)*72/1000);
    return back ? distance-move : move;
}

static bool title_tick(BrMarquee *m,uint64_t now) {
    m->now=now;
    if (!m->distance || now<m->next) return false;
    int pos=title_offset(m->distance,now-m->start);
    m->next=now+32000000;
    if (pos==m->offset) return false;
    m->offset=pos;
    return true;
}

static void title_strip(const BrMarquee *m) {
    const int left=m->x,right=left+m->width;
    int x=left-m->offset;
    const char *s=m->name;
    while (*s && x<right) {
        const unsigned char *g=font_find(next_utf8(&s),m->scale);
        if (!g) continue;
        if (x+(int8_t)g[8]+g[10]>left)
            glyph_clipped(x,m->y,g,TEXT,m->scale,left,right);
        x+=g[12];
    }
    const int top=m->y-16, bottom=m->y+(m->scale==5?90:66);
    for (int y=top;y<bottom;y++) {
        if (y<clip_top || y>=clip_bottom) continue;
        uint32_t *row=pixels+y*pixel_width+left;
        for (int i=0;i<22;i++) {
            const int j=m->width-i-1;
            if (m->offset) row[i]=gallery_mix(m->background[i],row[i],i*256/22);
            if (m->offset<m->distance) row[j]=gallery_mix(m->background[j],row[j],i*256/22);
        }
    }
}

static void library_title(int x,int y,int width,int scale,const char *name) {
    BrMarquee *m=&title_scroll;
    const int distance=text_width(name,scale)-width;
    if (distance<=0 || width<48 || width>1000 || strlen(name)>=sizeof m->name) {
        m->distance=0;
        text(x,y,name,TEXT,PANEL,scale,width);
        return;
    }
    if (m->distance!=distance || m->x!=x || m->y!=y || m->scale!=scale || strcmp(name,m->name)) {
        m->x=x; m->y=y; m->width=width; m->scale=scale;
        strcpy(m->name,name);
        m->distance=distance;
        m->offset=0;
        m->start=m->now;
        m->next=m->now+1200000000;
    }
    memcpy(m->background,pixels+y*pixel_width+x,width*sizeof(uint32_t));
    title_strip(m);
}

static void redraw_title(void) {
    const BrMarquee *m=&title_scroll;
    for (int y=m->y-16;y<m->y+(m->scale==5?90:66);y++)
        memcpy(pixels+y*pixel_width+m->x,m->background,m->width*sizeof(uint32_t));
#ifdef BR_GALLERY_FONTS
    gallery_face=true;
#endif
    title_strip(m);
#ifdef BR_GALLERY_FONTS
    gallery_face=false;
#endif
}
