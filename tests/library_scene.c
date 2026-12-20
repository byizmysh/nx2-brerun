/* Compile with the real preview renderer, once per revision. Only the test
 * fixture's covers and clock are synthetic; draw() paints the whole scene. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdlib.h>
#include <time.h>
static void *scene_malloc(size_t size);
#define malloc scene_malloc
#define main unused_preview_main
#include "browser.c"
#undef main
#undef malloc

#ifndef ORIGINAL_RENDERER
// This fixture opens only the library. It has no SD patch catalog.
#include "direct_ips.h"
const char *iz_ips_source(int i, bool *dir) { (void)i; *dir=false; return NULL; }
const char *iz_ips_pack(unsigned i) { (void)i; return "Forest"; }
const char *iz_ips_linked(int i) { (void)i; return ""; }
const char *iz_ips_build(int i) { (void)i; return ""; }
const char *iz_ips_name(int i) { (void)i; return ""; }
bool iz_ips_on(int i) { (void)i; return false; }
IzIpsResult iz_ips_result(int i) { (void)i; return IZ_IPS_UNKNOWN; }
#endif

#define VIEW_API __attribute__((visibility("default")))
enum { SCENE_GAMES = 36 };
typedef struct {
    Browser browser;
    Entry entries[SCENE_GAMES];
    const Cover *display_brand;
    uint32_t *output;
    unsigned char *screen;
    unsigned width, height, stride;
    int fail;
} Fixture;
static bool deny_tile_allocation;
static unsigned cache_allocations;

static void *scene_malloc(size_t size) {
#ifndef ORIGINAL_RENDERER
    if (size == sizeof(TileCache)) {
        ++cache_allocations;
        if (deny_tile_allocation) return NULL;
    }
#endif
    return malloc(size);
}

#ifndef BR_PREVIEW_ART
void cover_clear(Cover *cover) {
    free(cover->pixels);
    *cover = (Cover){0};
}
#endif

static void set_cover(Fixture *f, unsigned slot, unsigned index, unsigned version, bool reuse) {
    CoverSlot *s = &f->browser.covers[slot];
    const Entry *entry = &f->entries[index];
    if (!reuse) {
        cover_clear(&s->image);
        const int widths[] = {257, 65, 509, 180, 95};
        const int heights[] = {249, 311, 34, 180, 161};
        s->image.width = widths[index % 5];
        s->image.height = heights[index % 5];
        s->image.pixels = malloc(4u * s->image.width * s->image.height);
        if (!s->image.pixels) abort();
    }
    for (int i = 0; i < s->image.width * s->image.height; ++i) {
        unsigned char *p = s->image.pixels + 4*i;
        p[0] = (unsigned char)(i*11 + version*19);
        p[1] = (unsigned char)(i/73 + version*31);
        p[2] = (unsigned char)(i/17 - version*7);
        p[3] = index % 4 ? 255 : (i % 5 == 0 ? 0 : (i % 3 == 0 ? 147 : 255));
    }
    s->used = true;
    s->key = entry->art_key;
    strcpy(s->name, entry->name);
#ifndef ORIGINAL_RENDERER
    s->revision = ++f->browser.next_cover;
#endif
}

VIEW_API void *scene_new(int fail, unsigned width, unsigned height, unsigned stride) {
    Fixture *f = calloc(1,sizeof *f);
    if (!f) abort();
    Browser *b = &f->browser;
    b->items = f->entries;
    b->count = SCENE_GAMES;
    b->view = VIEW_LIBRARY;
    b->card_details = iz_direct_card();
    b->card_ready = true;
    b->host_platform = IZ_HOST_SWITCH1;
    f->fail = fail;
    f->width = width; f->height = height; f->stride = stride;
    f->screen = malloc((size_t)height*stride);
    if (!f->screen) abort();
    memset(f->screen, 0x7d, (size_t)height*stride);
    b->brand.width = width == WIDTH ? BRAND_SIZE : 47;
    b->brand.height = b->brand.width;
    const size_t brand_bytes = (size_t)b->brand.width*b->brand.height*4;
    b->brand.pixels = malloc(brand_bytes);
    if (!b->brand.pixels) abort();
    for (size_t i=0; i<brand_bytes; ++i) b->brand.pixels[i] = i%4==3 ? 255 : (unsigned char)(i*11);
    f->output = malloc((size_t)WIDTH*HEIGHT*sizeof *f->output);
    if (!f->output) abort();
    for (unsigned i = 0; i < SCENE_GAMES; ++i) {
        Entry *e = &f->entries[i];
        snprintf(e->name,sizeof e->name,"Games/Library fixture game %02u.%s",i,i%3 ? "nup" : "xci");
        snprintf(e->title,sizeof e->title,"Game %02u — Story ★ and adventures",i);
        e->title_id=(i%3 ? UINT64_C(0x0400000000010000) : UINT64_C(0x0100000000010000)) + 4096*i;
        e->nup = i%3 != 0;
        e->switch1 = !e->nup;
        e->art_key = 42+i;
        e->bytes = 1000000000ull + 43213*i;
        e->incomplete = i == 7;
        e->needs_exefs = i == 3;
        e->layered_prepared = i%5 != 0;
        if (i < 16 && i%6 != 1) set_cover(f,i,i,1,false);
    }
    return f;
}

static void advance(Fixture *f, unsigned frame) {
    Browser *b = &f->browser;
    b->scroll = frame < 60 ? 0 : frame < 150 ? (frame-60)*11.25 : (240-frame)*11.25;
    const unsigned row = (unsigned)b->scroll / TILE_STRIDE;
    const bool next_row = (unsigned)b->scroll % TILE_STRIDE > TILE_HEIGHT/2 || frame%21 < 9;
    b->selected = (row + (unsigned)next_row) * GAME_COLUMNS + frame/3 % GAME_COLUMNS;
    if (frame == 10) set_cover(f,1,1,2,false);           // asynchronous arrival
    if (frame == 18) set_cover(f,0,0,3,true);            // changed bytes at the same address
    if (frame == 24) set_cover(f,3,17,4,false);          // eviction from a reused cover slot
    if (frame == 32) clear_covers(b);
    if (frame >= 33 && frame < 49) set_cover(f,frame-33,frame-33,5,false);
    if (frame == 52) {
        strcpy(f->entries[2].title,"Updated name — Café");
        f->entries[2].bytes *= 8;
        f->entries[3].layered_prepared = !f->entries[3].layered_prepared;
        f->entries[6].directory = true;
    }
    if (frame == 55) {
        Entry e=f->entries[0]; f->entries[0]=f->entries[6]; f->entries[6]=e;
    }
    b->scanning = frame < 5;
    b->host_platform = frame < 90 ? IZ_HOST_SWITCH1 : IZ_HOST_SWITCH2;
    b->view = frame == 126 ? VIEW_FILES : VIEW_LIBRARY;
    // Keep an unchanged modal in the reference scene to exercise repaint on both sides of it.
    b->dialog = frame == 132 ? DIALOG_DELETE : DIALOG_NONE;
    b->card_ready = frame % 17 != 0;
    b->count = frame == 157 ? 0 : frame == 158 ? 2 : SCENE_GAMES;
    if (b->count && b->selected >= b->count) b->selected=b->count-1;
    snprintf(b->notice,sizeof b->notice,"%s",frame >= 90 && frame < 100 ? "Fixture status" : "");
}

static unsigned long long cpu_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)) abort();
    return (unsigned long long)t.tv_sec*1000000000 + t.tv_nsec;
}

VIEW_API unsigned long long scene_frame(Fixture *f, unsigned frame) {
    advance(f,frame);
    deny_tile_allocation = f->fail;
    pixels = f->output;
    // A freshly acquired backbuffer can contain unrelated pixels. Repaint
    // over a changing pattern as well as over previously rendered frames.
    if (!(frame % 23)) memset(pixels, (int)(0xa1 ^ frame), (size_t)WIDTH*HEIGHT*sizeof *pixels);
    const unsigned long long start = cpu_ns();
#ifdef SCENE_BRAND_RESULT
    f->display_brand = draw(&f->browser);
#else
    draw(&f->browser);
    f->display_brand = &f->browser.brand;
#endif
    return cpu_ns()-start;
}

VIEW_API void *scene_pixels(Fixture *f) { return f->output; }
VIEW_API unsigned scene_allocations(void) { return cache_allocations; }
#ifndef LEGACY_PRESENT
#include "frame_copy.h"
#endif
VIEW_API void *scene_present(Fixture *f) {
    const int width = (int)f->width, height = (int)f->height, stride = (int)f->stride;
    const bool direct = width == WIDTH && stride == WIDTH*4;
    unsigned char *output = f->screen;
    uint16_t screen_x[WIDTH];
    for (int x=0; x<width; ++x) screen_x[x]=x*WIDTH/width;
    pixels=f->output;
    // The following branch is extracted from this revision's actual presenter,
    // including the compact brand overlay and the output's byte stride.
#ifdef LEGACY_PRESENT
    const struct { Cover brand; } b = {.brand = f->browser.brand};
    #include "scene_present.inc"
#else
    if (!direct) copy_frame(output,stride,width,height,pixels,screen_x,f->display_brand);
#endif
    return direct ? (void*)pixels : (void*)f->screen;
}

VIEW_API void scene_free(Fixture *f) {
    clear_covers(&f->browser);
#ifndef ORIGINAL_RENDERER
    free(f->browser.tiles);
#endif
    cover_clear(&f->browser.brand);
    free(f->screen);
    free(f->output);
    free(f);
}
