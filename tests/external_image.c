// SPDX-License-Identifier: GPL-2.0-or-later
#include "layered/external_image.h"
#include <assert.h>
#include <errno.h>
#include <string.h>

static int simulated = -1;
static LfsSupport live;
static unsigned queries, expire;
void lfs_support(LfsSupport *out) {
    *out = live;
    if (++queries == expire) ++out->ready_host_pid;
}
int __real_iz_external_image_check(IzPathHost *);
int __wrap_iz_external_image_check(IzPathHost *grant) {
    return simulated == -1 ? __real_iz_external_image_check(grant) : simulated;
}
typedef struct { bool dir; int list_rc, read_rc; const char *additional; unsigned reads; } Media;
static int list(void *ctx, const char *path, IzExternalVisit visit, void *u) {
    assert(!strcmp(path,"/Games/An image"));
    Media *m = ctx;
    if (m->list_rc) return m->list_rc;
    if (!visit("romfs.bin", m->dir, m->dir ? 0 : 4096, u)) return ECANCELED;
    if (m->additional && !visit(m->additional, false, 40, u)) return ECANCELED;
    return 0;
}
static int read_at(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t n) {
    assert(!strcmp(path,"/Games/An image/romfs.bin") && expected == 4096 && !offset && n == 1 && out);
    Media *m = ctx;
    ++m->reads;
    return m->read_rc;
}
static void layout_and_keys(void) {
    IzRomfsPaths plan = {0};
    IzPathHost grant = {4321,14};
    IzExternalGame game = {.folder = "/Games/An image",.image_bytes = 4096,.npdm_bytes = 128,.title = 19};
    Media media = {0};
    IzExternalSource src = {&media,list,read_at};
    assert(!iz_external_image_layout(&src,&game,false));
    media.list_rc = EIO;
    assert(iz_external_image_layout(&src,&game,false) == EIO);
    media.list_rc = 0;
    const char *names[] = {"RoMfS.LAYER.bin","romfs","exefs_patches","ngc-sdk.nso","exefs.nsp","ROMFS.BIN"};
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) {
        media.additional = names[i];
        assert(iz_external_image_layout(&src,&game,true) != 0);
    }
    media.additional = NULL;
    media.dir = true;
    assert(iz_external_image_layout(&src,&game,false) == ESTALE);
    game.parts = 2;
    assert(!iz_external_image_layout(&src,&game,false) && !media.reads);
    media.read_rc = EIO;
    assert(iz_external_image_layout(&src,&game,true) == EIO && media.reads == 1);
    media.read_rc = 0;
    assert(!iz_external_image_layout(&src,&game,true) && media.reads == 2);
    simulated = ENOTSUP;
    iz_paths_init(&plan,57);
    assert(iz_external_image_plan(&plan,&grant,&game,NULL) == ENOTSUP && plan.fallback && !strstr(plan.text,"image = "));
    simulated = 0;
    const char *header = "; NX2 BreRun RomFS 0000000000000039\n[romfs]\n";
    iz_paths_init(&plan,57);
    assert(!iz_external_image_plan(&plan,&grant,&game,NULL));
    assert(!strncmp(plan.text,header,strlen(header)));
    assert(!strcmp(plan.text+strlen(header),
                   "image = usb:/Games/An image/romfs.bin\nreplace = 1\nusb_urb = 4096\nusb_urbs = 4\n"));
    assert(iz_external_image_plan(&plan,&grant,&game,NULL) == EINVAL && plan.fallback);
    iz_paths_init(&plan,57);
    assert(!iz_external_image_plan(&plan,&grant,&game,"192.168.10.2"));
    assert(!strcmp(plan.text+strlen(header),
                   "image = net:/Games/An image/romfs.bin\nreplace = 1\nnet_host = 192.168.10.2:28380\n"));
    strcpy(game.folder,"/");
    iz_paths_init(&plan,57);
    assert(!iz_external_image_plan(&plan,&grant,&game,"10.0.0.4:6000") && strstr(plan.text,"net:/romfs.bin\n"));
    const char *bad_hosts[] = {"","host.local","1.1.1.1","127.0.0.1:12","10.0.0.4:65536","10.0.0.4:0",
                               "10.0.0.4:2\nlayer = /evil","10.0.0.1;#"};
    for (unsigned i = 0; i < sizeof bad_hosts / sizeof *bad_hosts; ++i) {
        iz_paths_init(&plan,57);
        assert(iz_external_image_plan(&plan,&grant,&game,bad_hosts[i]) == EINVAL && plan.fallback);
    }
    const char *bad_paths[] = {"Games", "usb:/Games","//","/a/","/x/..","/a/./b","/a//b","/a /b","/a;","/a=b","/a#b",
                               "/a\rb","/x\nreplace = 0","/a\\b","/a\x7f"};
    for (unsigned i = 0; i < sizeof bad_paths / sizeof *bad_paths; ++i) {
        iz_paths_init(&plan,57);
        strcpy(game.folder,bad_paths[i]);
        assert(iz_external_image_plan(&plan,&grant,&game,NULL) == EINVAL && plan.fallback);
    }
    memset(game.folder,'x',sizeof game.folder);
    game.folder[0] = '/'; game.folder[190] = '/'; game.folder[287] = 0;
    iz_paths_init(&plan,57);
    assert(iz_external_image_plan(&plan,&grant,&game,NULL) == ENAMETOOLONG && plan.fallback);
    game.parts = 0;
    iz_paths_init(&plan,57);
    assert(!iz_external_image_plan(&plan,&grant,&game,NULL));
    game.parts = 65;
    iz_paths_init(&plan,57);
    assert(iz_external_image_plan(&plan,&grant,&game,NULL) == EINVAL && plan.fallback);
    simulated = -1;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    layout_and_keys();
    IzPathHost grant = {99,14};
    live = (LfsSupport){.answered=1,.protocol=14,.phase=10,.usable=1,.ready_host_pid=99};
    IzPathHost observed = {123,14};
    bool fast7 = true;
    if (!strcmp(argv[1],"unknown") || !strcmp(argv[1],"fast7")) {
        assert(iz_external_image_probe(&observed, &fast7) == ENOTSUP && !observed.pid);
        assert(fast7 == !strcmp(argv[1],"fast7"));
        assert(iz_external_image_check(&grant) == ENOTSUP);
        expire = queries + 2;
        assert(iz_external_image_probe(&observed, &fast7) == ESTALE && !observed.pid && !fast7);
        return 0;
    }
    assert(!strcmp(argv[1],"known"));
    assert(!iz_external_image_probe(&observed, &fast7) && iz_path_same_host(observed,grant) && !fast7);
    expire = queries + 2;
    assert(iz_external_image_probe(&observed, &fast7) == ESTALE && !observed.pid && !fast7);
    expire = 0;
    assert(!iz_external_image_check(&grant));
    live.protocol = 15; grant.protocol = 15;
    assert(iz_external_image_check(&grant) == ENOTSUP);
    live.protocol = 14; grant.protocol = 14;
    expire = queries + 2;
    assert(iz_external_image_check(&grant) == EACCES && grant.pid == 0);
    expire = 0;
    assert(iz_external_image_check(&grant) == EACCES);
    grant = (IzPathHost){99,14}; live.usable = 0;
    assert(iz_external_image_check(&grant) == EACCES && grant.pid == 0);
}
