#include "direct_slot_config.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint64_t u64;
typedef uint8_t u8;
typedef unsigned Result;
typedef struct {int dummy;} FsFile,FsFileSystem;
#define FS_MAX_PATH 769
#define R_SUCCEEDED(r) (!(r))
#define R_FAILED(r) (!!(r))
enum {FsOpenMode_Read=1,FsReadOption_None=0};
static const char *SAVE_UP,*config;
static u8 ipc[0x100];
static u8 *armGetTls(void){return ipc;}
static FsFileSystem card,*save_card=&card;
static bool missing,previous,fail_read,fail_open;
static Result fsFsOpenFile(FsFileSystem *fs,const char *path,unsigned mode,FsFile *file){
 assert(fs==save_card&&mode==1);(void)file;memset(ipc,0x33,sizeof ipc);
 assert(strstr(path,"/contents/0400ABCD00002000/loader.cfg"));
 if(fail_open)return 0x402;
 return missing || (previous&&!strstr(path,".previous")) ? 0x202 : 0;
}
static Result fsFileRead(FsFile *f,u64 offset,char *out,size_t cap,unsigned opt,u64 *size){
 (void)f;(void)opt;assert(cap>=7);memset(ipc,0x44,sizeof ipc);
 if(fail_read)return 0x402;
 size_t remaining=strlen(config)-offset;*size=remaining<7?remaining:7;memcpy(out,config+offset,*size);return 0;
}
static void fsFileClose(FsFile *file){(void)file;memset(ipc,0x55,sizeof ipc);}
/* ACTUAL_RUNTIME */
static void check(unsigned slot){
 char path[FS_MAX_PATH],expected[FS_MAX_PATH];memset(ipc,0x77,sizeof ipc);
 bool ok=foreign_save_path(UINT64_C(0x0400abcd00002000),path);assert(ok==(slot!=0));
 for(size_t i=0;i<sizeof ipc;++i)assert(ipc[i]==0x77);
 if(slot){snprintf(expected,sizeof expected,"/iz2s/modules/nx2-brerun-test/contents/0400ABCD00002000/saves/direct/slot-%u",slot);assert(!strcmp(path,expected));}
}
int main(void){
 SAVE_UP="/iz2s/modules/nx2-brerun-test/contents/0400000000001000";
 config="language=ru\ndirect_slot=3\n direct_slot = 8 # last";check(8);
 previous=true;check(8);previous=false;
 config="direct_slot=0";check(0);config="direct_slot=2garbage";check(0);
 config="direct_slot=4";fail_read=true;check(0);fail_read=false;
 fail_open=true;check(0);fail_open=false;
 missing=true;check(1);missing=false;
 char path[FS_MAX_PATH];SAVE_UP="/iz2s/modules/nx2-brerun-test/nup-0400000000001000";
 assert(!foreign_save_path(UINT64_C(0x0400abcd00002000),path)&&!foreign_save_path(0,path));
 puts("Foreign save selector: streamed config, previous transaction, error handling, selected slot and IPC/TLS preservation passed.");
}
