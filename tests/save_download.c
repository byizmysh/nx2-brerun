// SPDX-License-Identifier: GPL-2.0-only
#include "save_backup.h"
#include "save_history.h"
#include "br_mtp.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static atomic_bool stop;
static IzSaveDownload server;
static IzSaveFolder folder;
static bool ok;
static bool disconnect, cancel_flush, fail_flush;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (cancel_flush) atomic_store(&stop,true);
    if (fail_flush) { errno=ENOSPC; return -1; }
    return __real_fsync(fd);
}
bool br_mtp_share(void *ctx,const char *path,const char *name,const atomic_bool *cancel,BrMtpNote note) {
    assert(!atomic_load(cancel) && strstr(path,"/.usb-out-") && strstr(path,name));
    assert(!strchr(name,'/') && strstr(name,".zip"));
    if (disconnect) return false;
    FILE *src=fopen(path,"rb"),*dest=fopen("received.zip","wb");
    assert(src && dest);
    int c;
    while ((c=fgetc(src))!=EOF) assert(fputc(c,dest)==c);
    assert(!ferror(src) && !fclose(src) && !fclose(dest));
    note(ctx,"Backup sent. Press B to close USB.");
    return true;
}

static void *send_zip(void *unused) {
    (void)unused;
    ok=iz_download_export(&server,&folder,&stop);
    return NULL;
}

int main(int argc,char **argv) {
    uint64_t title=UINT64_C(0x0400001234567000);
    assert(argc==3);
    if (!strcmp(argv[1],"receive")) {
        return iz_accept_save_zip(title,argv[2],&stop) ? 0 : 2;
    }
    if (!strcmp(argv[1],"send")) {
        char output[IZ_HISTORY_PATH];
        assert(iz_save_history_export("sdmc:/contents/0400001234567000/saves/slot-6",title,6,output)==IZ_SAVE_BACKUP_DONE);
    }
    assert(iz_folder_select(&folder,title,0));
    strcpy(folder.root,"sdmc:/contents/0400001234567000");
    folder.slot=2;
    assert(iz_folder_inspect(&folder,4096));
    folder.slot=0; // a full console can still download
    if (!strcmp(argv[1],"usb")) {
        fail_flush=true;
        assert(!iz_share_export_usb(&server,&folder,&stop) && !atomic_load(&server.state));
        fail_flush=false;
        cancel_flush=true;
        assert(!iz_share_export_usb(&server,&folder,&stop) && atomic_load(&stop) && !atomic_load(&server.state));
        cancel_flush=false;
        atomic_store(&stop,false);
        assert(iz_share_export_usb(&server,&folder,&stop) && atomic_load(&server.state)==2);
        disconnect=true;
        assert(!iz_share_export_usb(&server,&folder,&stop));
        atomic_store(&stop,true);
        assert(!iz_share_export_usb(&server,&folder,&stop));
        return 0;
    }
    server.address=htonl(INADDR_LOOPBACK);
    server.token=UINT64_C(0x123456789abcdef0);
    server.port=atoi(argv[2]);
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,send_zip,NULL));
    for (unsigned i=0;i<1000 && !atomic_load(&server.state);++i) usleep(5000);
    assert(atomic_load(&server.state));
    puts(server.url); fflush(stdout);
    bool cancel=!strcmp(argv[1],"cancel");
    if (cancel) atomic_store(&stop,true);
    assert(!pthread_join(thread,NULL));
    assert(cancel!=ok);
    return 0;
}
