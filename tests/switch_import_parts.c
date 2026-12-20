// SPDX-License-Identifier: GPL-2.0-only
// Exercise the actual importer's file layout on sparse files. No game needed.
#include <assert.h>
#include <sys/statvfs.h>
#include "switch1/direct_romfs.h"

static int large_card(const char *path, struct statvfs *v) {
    (void)path;
    *v=(struct statvfs){.f_frsize=4096, .f_bavail=UINT32_MAX};
    return 0;
}
#define statvfs(path,space) large_card(path,space)
#include "nsz_import.c"
#undef statvfs

static void roundtrip(uint64_t bytes,unsigned count) {
    IzNszImport job={0};
    ImportParts p={.job=&job,.folder="split"};
    assert(!mkdir("split",0700));
    assert(parts_begin(&p,bytes) && p.count==count && p.created==count);
    assert(p.split_created==(count>1));
    const unsigned char marker[]={1,5,7,10,9,13,16,19};
    for (unsigned i=1;i<count;i++)
        assert(parts_write(&p,p.width*i-4,marker,sizeof marker));
    assert(parts_write(&p,bytes-1,marker,1));
    assert(finish_writes(&p));
    for (unsigned i=1;i<count;i++) {
        unsigned char actual[sizeof marker];
        assert(parts_read(&p,p.width*i-4,actual,sizeof actual));
        assert(!memcmp(actual,marker,sizeof marker));
    }
    assert(parts_close(&p,true));
    char path[512];
    uint64_t expected;
    bool directory;
    assert(br_direct_romfs("split",path,sizeof path,&expected,&directory));
    assert(expected==bytes && directory==(count>1) && !strcmp(path,"split/romfs.bin"));
    assert(access("split/romfs.bin.00",F_OK) && errno==ENOENT);
    if (count>1) {
        ImportParts collision={.job=&job,.folder="split"};
        assert(!parts_begin(&collision,bytes) && !collision.split_created && !collision.created);
        assert(!rename("split/romfs.bin/01","split/missing"));
        assert(!br_direct_romfs("split",path,sizeof path,&expected,&directory) || expected!=bytes);
        assert(!rename("split/missing","split/romfs.bin/01"));
    }
    for (unsigned i=0;i<count;i++) {
        assert(part_path(&p,i,path));
        assert(!unlink(path));
    }
    if (count>1) assert(!rmdir("split/romfs.bin"));
    assert(!rmdir("split"));
}

int main(void) {
    roundtrip(80,1);
    roundtrip(UINT32_MAX,1);
    roundtrip(UINT64_C(1)<<32,2);
    roundtrip((UINT64_C(1)<<32)+32768,3);
    roundtrip(16*PART_BYTES,16);
    puts("PASS shared RomFS path, 4 GiB boundary, 2/3/16 parts, cross-part readback, missing part and collision");
}
