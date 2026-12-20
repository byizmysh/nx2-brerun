// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include "save_backup.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define ROOT "sdmc:/switch/nx2-brerun/contents/0100000000010000"
#define SAVES ROOT "/saves"
#define USER "0123456789abcdef0123456789abcdef"
#define TARGET SAVES "/slot-2"

static const char *fault, *scan;
static DIR *active;
static int hit;

DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path) {
    if (strcmp(path,scan) || hit || active) return __real_opendir(path);
    if (!strcmp(fault,"open")) { ++hit;errno=EIO;return NULL; }
    active=__real_opendir(path);
    assert(active);
    return active;
}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *d) {
    if (active==d && !hit) {
        if (!strcmp(fault,"short") || !strcmp(fault,"read")) {
            ++hit;errno=strcmp(fault,"short")? EIO:0;return NULL;
        }
        if (!strcmp(fault,"end")) {
            struct dirent *entry=__real_readdir(d);
            if (!entry) { ++hit;errno=EIO; }
            return entry;
        }
    }
    return __real_readdir(d);
}
int __real_closedir(DIR *);
int __wrap_closedir(DIR *d) {
    const int watched=d==active;
    if (watched) active=NULL;
    int result=__real_closedir(d);
    if (watched && !strcmp(fault,"close")) { ++hit;errno=EIO;return -1; }
    return result;
}
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __wrap_renameat2(int a,const char *from,int b,const char *to,unsigned flags) {
    if (!strcmp(fault,"prepare") && !strcmp(to,TARGET)) { ++hit;errno=EIO;return -1; }
    return __real_renameat2(a,from,b,to,flags);
}
int main(int argc,char **argv) {
    assert(argc==3);
    const int importing=!strcmp(argv[1],"import");
    const char users[][33]={USER};
    scan=importing?SAVES:ROOT;
    fault=argv[2];
    IzSaveBackupResult result=importing?
        iz_import_save_slot(SAVES "/direct/slot-1",TARGET,users,1):
        iz_copy_save_accounts_new(SAVES "/slot-1",ROOT,"slot-2",true,NULL);
    if (strcmp(fault,"retry") && hit!=1) {
        fprintf(stderr,"%s %s fault hit %d times, status %d\n",argv[1],fault,hit,result);
        return 2;
    }
    const int expected=strcmp(fault,"retry") ? IZ_SAVE_BACKUP_ERROR:IZ_SAVE_BACKUP_DONE;
    if ((int)result!=expected || active) {
        fprintf(stderr,"%s %s result %d expected %d\n",argv[1],fault,result,expected);
        return 3;
    }
    return 0;
}
