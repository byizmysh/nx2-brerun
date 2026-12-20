// SPDX-License-Identifier: MIT
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { const char *path; } Nx2Patch;
static void folder_of(const Nx2Patch *p, char *out, size_t cap) {
    assert(strlen(p->path)<cap);
    strcpy(out,p->path);
}
static int patch_file(const char *s) {
    if (!strcmp(s,"game.ips.off")) return 2;
    return !strcmp(s,"game.ips");
}
static int fail_move, fail_stat;
static int move_file(const char *src, const char *dst) {
    if (fail_move && !strcmp(src, "./game.ips")) { errno=EIO; return -1; }
    return rename(src, dst);
}
static int check_stat(const char *s, struct stat *st) {
    if (fail_stat && strstr(s,".prev")) { errno=EIO; return -1; }
    return stat(s,st);
}
#define rename move_file
#define stat(path,st) check_stat(path,st)
#include "switch1/patch_storage.h"
#undef rename
#undef stat
static void save(const char *name,int val) {
    FILE *f=fopen(name,"wbx");
    assert(f && fputc(val,f)==val && !fclose(f));
}
static void check(const char *name,int val) {
    FILE *f=fopen(name,"rb");
    assert(f && fgetc(f)==val && fgetc(f)==EOF && !fclose(f));
}
static void prev(char *name,int n) {
    if (n==1) strcpy(name,"game.ips.off.prev");
    else snprintf(name,64,"game.ips.off.prev%d",n);
}
int main(void) {
    Nx2Patch patch={"."};
    char name[64];
    save("game.ips",131);
    assert(!switch_files(&patch,0));
    check("game.ips.off",131);
    assert(!switch_files(&patch,1));
    save("game.ips.off",132);
    assert(!switch_files(&patch,1));
    fail_move=1;
    assert(switch_files(&patch,0)<0);
    fail_move=0;
    check("game.ips",131);
    check("game.ips.off",132);
    fail_stat=1;
    assert(switch_files(&patch,0)<0);
    fail_stat=0;
    for (int i=1;i<=99;++i) {prev(name,i);save(name,i);}
    assert(switch_files(&patch,0)<0);
    check("game.ips",131);
    check("game.ips.off",132);
    for (int i=1;i<=99;++i) {prev(name,i);check(name,i);}
    prev(name,47);
    assert(!unlink(name));
    assert(!switch_files(&patch,0));
    check("game.ips.off",131);
    check(name,132);
    assert(!switch_files(&patch,1));
    check("game.ips",131);
    check(name,132);
    puts("PASS IPS toggles, all backup names occupied, read failures, move rollback and gap reuse");
}
