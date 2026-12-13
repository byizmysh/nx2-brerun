#!/usr/bin/env python3
"""Run the production donor Loader helpers with mocked IPC/file reads on host."""
import os
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src/layered/upstream/lfs_donor.h").read_text()


def function(name):
    start = SOURCE.rfind("\n", 0, SOURCE.index(name + "(")) + 1
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


PREAMBLE = r'''
#define _DEFAULT_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include "layered/upstream/donor_snapshot.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
typedef u32 Result;
typedef u32 Handle;
typedef struct { Handle handle; bool own_handle; } Service;
typedef struct { Service s; } FsFileSystem;
typedef struct { int unused; } FsFile;
enum { INVALID_HANDLE=0, Module_Libnx=345, LibnxError_NotInitialized=1,
    SfOutHandleAttr_HipcCopy=1, SfBufferAttr_HipcMapAlias=2, SfBufferAttr_Out=4,
    FsOpenMode_Read=1, FsReadOption_None=0,
    NcmStorageId_BuiltInUser=4, NcmStorageId_SdCard=5, NcmStorageId_GameCard=2 };
#define R_FAILED(rc) ((rc)!=0)
#define R_SUCCEEDED(rc) ((rc)==0)
#define MAKERESULT(module,desc) ((module) | ((desc)<<9))
#define R_VALUE(rc) ((rc)&0x3fffffu)
#define ROOT "sdmc:/nx2"
typedef struct {
    bool in_send_pid;
    unsigned out_handle_attrs[1];
    Handle *out_handles;
    unsigned buffer_attrs[1];
    struct { void *ptr; size_t size; } buffers[1];
    unsigned out_num_objects;
    Service *out_objects;
} Params;
static Handle override_handle;
static Result hen_result, clone_result, normal_init_result;
static bool hen_invalid, clone_invalid, normal_open_fail, clone_open_fail;
static bool file_open_fail, file_size_fail, file_read_fail, file_read_short;
static unsigned blocked_storage;
static unsigned ro_calls, hen_calls, normal_opens, clone_opens, fs_opens, fs_closes, file_closes, normal_exits;
static unsigned closed[64], snapshots;
static char log_text[8192];
static u8 input[0x10000], donor_image[0x10000];
static size_t input_size, live_donor_bytes;
static u64 npdm_id_now;
static DonorRevision npdm_revision_now;
static u32 npdm_srs_last, npdm_stack_last;
static u8 npdm_prio_last, npdm_core_last;
static char npdm_sac_last[1024];
static Service normal={3,true};
static void say(const char *fmt,...) {
    va_list ap;va_start(ap,fmt);size_t n=strlen(log_text);
    vsnprintf(log_text+n,sizeof log_text-n,fmt,ap);va_end(ap);
}
static u64 smEncodeName(const char *name) { assert(!strcmp(name,"ldr:ro"));return 1; }
static Handle smGetServiceOverride(u64 name) { assert(name==1);return override_handle; }
static void serviceCreate(Service *s,Handle h) { assert(h && h<64);*s=(Service){h,true}; }
static void serviceClose(Service *s) {
    assert(s->own_handle && s->handle && s->handle<64 && s->handle!=7);
    closed[s->handle]++;s->handle=0;s->own_handle=false;
}
static Result dispatch(Service *s,u32 command,const void *in,size_t bytes,Params p) {
    assert(command==65004 || command==23 || command==0); // never SetCurrentProcess
    if(command==65004) {
        assert(s->handle==7 && !s->own_handle && bytes==8 && *(const u64*)in==0);
        assert(p.in_send_pid && p.out_handle_attrs[0]==SfOutHandleAttr_HipcCopy);
        ro_calls++;if(hen_result)return hen_result;
        *p.out_handles=hen_invalid?0:11;return 0;
    }
    if(command==23) {
        assert(s->handle==11 && s->own_handle && !in && !bytes);
        assert(p.out_handle_attrs[0]==SfOutHandleAttr_HipcCopy);
        hen_calls++;if(clone_result)return clone_result;
        *p.out_handles=clone_invalid?0:22;return 0;
    }
    assert((s->handle==3 || s->handle==22) && bytes==16);
    assert(((const u8*)in)[1]==2 || ((const u8*)in)[1]==4 || ((const u8*)in)[1]==5);
    assert(*(const u64*)((const u8*)in+8)==npdm_id_now);
    assert(p.out_num_objects==1 && p.buffers[0].size==0x1a4);
    if(blocked_storage && (s->handle==3 || clone_open_fail)) {
        const u8 *request=in;
        if(s->handle==3)normal_opens++;else clone_opens++;
        if(request[1]!=blocked_storage)return 0xf0000408u;
        return request[0]?(s->handle==3?0xef87d802u:0xf107d802u):0xefdfb402u;
    }
    if(s->handle==3) {normal_opens++;if(normal_open_fail)return 0x408;}
    else {
        clone_opens++;
        if(clone_open_fail) {
            const u8 *request = in;
            const unsigned storage_result = request[1] == 4 ? 0x1420 : request[1] == 5 ? 0x2420 : 0x408;
            return storage_result + (request[1] == 2 ? 0 : request[0]);
        }
    }
    *p.out_objects=(Service){40,true};fs_opens++;return 0;
}
#define serviceDispatchIn(s,c,in,...) dispatch((s),(c),&(in),sizeof(in),(Params){__VA_ARGS__})
#define serviceDispatch(s,c,...) dispatch((s),(c),NULL,0,(Params){__VA_ARGS__})
static Result fsldrInitialize(void) {return normal_init_result;}
static Service *fsldrGetServiceSession(void) {return &normal;}
static void fsldrExit(void) {normal_exits++;}
static void fsFsClose(FsFileSystem *fs) {fs_closes++;serviceClose(&fs->s);}
static Result fsFsOpenFile(FsFileSystem *fs,const char *path,unsigned mode,FsFile *file) {
    (void)file;assert(fs->s.handle==40 && !strcmp(path,"/main.npdm") && mode==FsOpenMode_Read);
    return file_open_fail?0x202:0;
}
static Result fsFileGetSize(FsFile *file,s64 *size) {(void)file;*size=input_size;return file_size_fail?0x202:0;}
static Result fsFileRead(FsFile *file,u64 offset,void *data,size_t size,unsigned option,u64 *got) {
    (void)file;assert(!offset && option==FsReadOption_None && size==input_size);
    if(file_read_fail)return 0x202;
    *got=size-(file_read_short?1:0);memcpy(data,input,*got);return 0;
}
static void fsFileClose(FsFile *file) {(void)file;file_closes++;}
static int mock_mkdir(const char *path,mode_t mode) {(void)path;(void)mode;return 0;}
#define mkdir mock_mkdir
static void snapshot(const char *path,const u8 *data,size_t size,u64 title,DonorRevision revision) {
    assert(!strcmp(path,"sdmc:/nx2/.npdm/0100b04011742000.npdm"));
    assert(donor_snapshot_valid(data,size,title));assert(revision.base==1 && revision.patch==2);snapshots++;
}
#define donor_save_snapshot snapshot
'''

TEST = r'''
static void reset(void) {
    blocked_storage=0;
    override_handle=7;hen_result=clone_result=0;normal_init_result=0x615;
    hen_invalid=clone_invalid=normal_open_fail=clone_open_fail=false;
    file_open_fail=file_size_fail=file_read_fail=file_read_short=false;
    ro_calls=hen_calls=normal_opens=clone_opens=fs_opens=fs_closes=file_closes=normal_exits=snapshots=0;
    memset(closed,0,sizeof closed);memset(log_text,0,sizeof log_text);
    npdm_id_now=0x0100b04011742000ULL;npdm_revision_now=(DonorRevision){1,2};
    input_size=0x200;memset(input,0,sizeof input);
    memcpy(input,"META",4);input[0xc]=1;
    const u32 aci=0x80,len=0x80,acid=0x100,alen=0x100,sac=0x40,sac_size=7;
    memcpy(input+0x70,&aci,4);memcpy(input+0x74,&len,4);memcpy(input+0x78,&acid,4);memcpy(input+0x7c,&alen,4);
    memcpy(input+aci,"ACI0",4);memcpy(input+aci+0x10,&npdm_id_now,8);
    memcpy(input+aci+0x28,&sac,4);memcpy(input+aci+0x2c,&sac_size,4);
    input[aci+sac]=5;memcpy(input+aci+sac+1,"ldr:ro",6);
    assert(donor_snapshot_valid(input,input_size,npdm_id_now));
}
static void closed_clean(void) {assert(!closed[7] && fs_opens==fs_closes);}
int main(void) {
    Service loader;
    IzDonorAccess access;
    reset();override_handle=0;assert(R_FAILED(donor_loader_root(&loader)));assert(!ro_calls && !loader.handle);
    reset();hen_result=0x123;assert(donor_loader_root(&loader)==hen_result);assert(ro_calls==1 && !hen_calls && !closed[11]);
    reset();hen_invalid=true;assert(R_FAILED(donor_loader_root(&loader)));assert(!hen_calls && !closed[11]);
    reset();clone_result=0x456;assert(donor_loader_root(&loader)==clone_result);assert(closed[11]==1 && !closed[22]);
    reset();clone_invalid=true;assert(R_FAILED(donor_loader_root(&loader)));assert(closed[11]==1 && !closed[22]);
    reset();assert(!donor_loader_root(&loader));assert(loader.handle==22 && loader.own_handle && closed[11]==1);
    serviceClose(&loader);assert(closed[22]==1);closed_clean();
    reset();assert(npdm_by_loader(npdm_id_now,&access)==1);assert(ro_calls==1 && hen_calls==1 && clone_opens==1);
    assert(!normal_exits && closed[11]==1 && closed[22]==1 && snapshots==1 && live_donor_bytes==input_size);
    assert(!strcmp(npdm_sac_last,"ldr:ro "));closed_clean();
    reset();normal_init_result=0;assert(npdm_by_loader(npdm_id_now,&access)==1);
    assert(normal_opens==1 && normal_exits==1 && !ro_calls && !closed[22]);closed_clean();
    reset();normal_init_result=0;normal_open_fail=true;assert(npdm_by_loader(npdm_id_now,&access)==1);
    assert(normal_opens==6 && normal_exits==1 && clone_opens==1 && closed[22]==1);closed_clean();
    reset();clone_open_fail=true;assert(npdm_by_loader(npdm_id_now,&access)<0);
    assert(clone_opens==6 && closed[11]==1 && closed[22]==1 && !snapshots);closed_clean();
    assert(strstr(log_text, "HEN Loader clone. OpenCodeFileSystem: "
                            "NAND [attr 1=00001421, 0=00001420], microSD [attr 1=00002421, 0=00002420], "
                            "game card [attr 0=00000408, 1=00000408]"));
    assert(!access.opened && !access.unavailable_storages);
    // Replay both raw OpenCodeFileSystem results from the 040012F028BC2000 log.
    for(unsigned storage=4;storage<=5;storage++) {
        reset();normal_init_result=0;blocked_storage=storage;clone_open_fail=true;
        live_donor_bytes=99;
        assert(npdm_by_loader(npdm_id_now,&access)<0 && !access.opened);
        assert(access.unavailable_storages==(1u<<storage) && !live_donor_bytes && !snapshots);
        assert(normal_opens==6 && clone_opens==6 && !fs_opens);closed_clean();
        clone_open_fail=false;file_read_short=true;
        assert(npdm_by_loader(npdm_id_now,&access)<0 && access.opened && !live_donor_bytes);
        assert(access.unavailable_storages==(1u<<storage));closed_clean();
        blocked_storage=0;file_read_short=false;
        assert(npdm_by_loader(npdm_id_now,&access)==1 && access.opened && !access.unavailable_storages);
        assert(live_donor_bytes==input_size);closed_clean();
    }
    for(unsigned failure=0;failure<8;++failure) {
        reset();
        live_donor_bytes=99;strcpy(npdm_sac_last,"stale-service ");
        if(failure==0)file_open_fail=true;
        if(failure==1)file_size_fail=true;
        if(failure==2)file_read_fail=true;
        if(failure==3)file_read_short=true;
        if(failure==4)input[0]^=1;
        if(failure==5)input[0x90]^=1; // wrong donor identity
        if(failure==6)input[0xac]=0xff; // out-of-bounds SAC
        if(failure==7)input_size=0x20; // header alone is never live metadata
        assert(npdm_by_loader(npdm_id_now,&access)<0);
        assert(!snapshots && !live_donor_bytes && !npdm_sac_last[0]);
        assert(clone_opens==6 && closed[22]==1);closed_clean();
    }
    // A transient complete-read failure remains a failure, allowing a later retry.
    reset();file_read_short=true;assert(npdm_by_loader(npdm_id_now,&access)<0);assert(!live_donor_bytes && !snapshots);
    file_read_short=false;assert(npdm_by_loader(npdm_id_now,&access)==1);assert(snapshots==1 && !strcmp(npdm_sac_last,"ldr:ro "));
    closed_clean();
    puts("donor Loader fallback: lifecycle, failure paths and complete metadata validation passed");
}
'''


def main():
    names = ("npdm_services", "donor_header", "donor_snapshot_path", "npdm_in",
             "donor_loader_root", "npdm_from_loader", "npdm_by_loader")
    with tempfile.TemporaryDirectory(prefix="brerun-loader-check-") as temp:
        folder = pathlib.Path(temp)
        src = folder / "test.c"
        src.write_text(PREAMBLE + "\n".join(function(n) for n in names) + TEST)
        subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-fsanitize=address,undefined", "-I" + str(ROOT / "src"), str(src), "-o", str(folder / "test")], check=True)
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1")
        subprocess.run([str(folder / "test")], cwd=folder, env=env, check=True)


if __name__ == "__main__":
    main()
