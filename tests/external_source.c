#include "external_source.h"
#include "empty_romfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
enum { OK, HOLE, BAD_ID, DISCONNECT, TRUNCATED, TOO_MANY, CANCEL };
static int scenario, seen;
static uint8_t meta[192], image[256];
static void word(uint8_t *p, uint64_t value) { memcpy(p, &value, sizeof value); }
static bool cancelled(void *ctx) { (void)ctx; return scenario == CANCEL; }
static int list(void *ctx, const char *path, IzExternalVisit visit, void *u) {
    (void)ctx;
    if (!strcmp(path, "/")) {
        assert(visit("../outside", true, 0, u));
        assert(visit("bad#name", true, 0, u));
        if (scenario == TOO_MANY) {
            for (int i=0; i<4096; ++i) {
                char name[16]; snprintf(name,sizeof name,"folder%d",i);
                if (!visit(name,true,0,u)) return ECANCELED;
            }
        }
        assert(visit("group",true,0,u));
    } else if (!strcmp(path, "/group")) {
        assert(visit("Game",true,0,u)); assert(visit("Split",true,0,u));
    } else if (!strcmp(path, "/group/Game") || !strcmp(path, "/group/Split")) {
        assert(visit("exefs",true,0,u));
        assert(visit("romfs.bin",strstr(path,"Split")!=NULL,sizeof image,u));
    } else if (strstr(path,"/exefs")) {
        assert(visit("main",false,32,u)); assert(visit("main.npdm",false,sizeof meta,u));
    } else {
        assert(!strcmp(path,"/group/Split/romfs.bin"));
        assert(visit(scenario == HOLE ? "02" : "01",false,sizeof image-32,u));
        assert(visit("00",false,32,u));
    }
    return 0;
}
static int read_file(void *ctx, const char *path, uint64_t expected, uint64_t off, void *out, size_t n) {
    (void)ctx;
    if (strstr(path,"main.npdm")) {
        assert(expected==sizeof meta && off+n<=expected);
        if (off && scenario == DISCONNECT) return EIO;
        memcpy(out,meta+off,n);
    } else {
        size_t start = strstr(path,"/01") ? 32 : 0;
        assert(expected == (strstr(path,"/00") ? 32 : sizeof image-start) && off+n <= expected);
        if (scenario == TRUNCATED) return ESTALE;
        memcpy(out,image+off+start,n);
    }
    return 0;
}
static bool found(const IzExternalGame *g, void *u) {
    (void)u;
    assert(g->title==UINT64_C(0x0400000000001000) && g->kind==2 && g->image_bytes==sizeof image);
    assert(g->parts == (strstr(g->folder,"Split") ? 2u : 0u));
    ++seen;
    return true;
}
int main(void) {
    IzExternalSource src = {NULL,list,read_file};
    memcpy(meta,"META",4); meta[12]=1; meta[0x70]=128; meta[0x74]=64;
    memcpy(meta+128,"ACI0",4); word(meta+144,UINT64_C(0x0400000000001000));
    write_empty_romfs(image);
    unsigned invalid;
    assert(!iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid) && !invalid && seen==2);
    // Both layouts are valid. An empty tree has no file payload.
    word(image+72,80);
    seen=0;
    assert(!iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid) && !invalid && seen==2);
    const unsigned fields[] = {32, 40, 16, 48, 64};
    const uint64_t invalid_values[] = {0, 84, 5, UINT64_MAX, 8};
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
        write_empty_romfs(image);
        word(image+fields[i], invalid_values[i]);
        seen=0;
        assert(!iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid) && invalid==2 && !seen);
    }
    write_empty_romfs(image);
    seen=0; scenario=HOLE;
    assert(!iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid) && invalid==1 && seen==1);
    seen=0; scenario=BAD_ID; meta[128]='x';
    assert(!iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid) && invalid==2 && !seen);
    meta[128]='A'; scenario=DISCONNECT; assert(iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid)==EIO && !seen);
    scenario=TRUNCATED; assert(iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid)==ESTALE && !seen);
    scenario=TOO_MANY; assert(iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid)==E2BIG && !seen);
    scenario=CANCEL; assert(iz_external_scan(&src,cancelled,found,NULL,NULL,&invalid)==ECANCELED && !seen);
    puts("External game scan: regular/split files, invalid folders, disconnection, changed size, cancellation and directory bounds passed.");
}
