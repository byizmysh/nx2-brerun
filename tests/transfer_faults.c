#define BR_MTP_TEST 1
#include "transfer.c"
#include <assert.h>

static int socket_faults, file_reads, fail_read, fail_close, read_fd=-1, fail_sync, fail_write, fail_listing;
static IzTransfer transfer = {.directory="."};
static bool cancel_on_final_scan;
ssize_t __real_recv(int, void *, size_t, int);
ssize_t __wrap_recv(int fd, void *b, size_t n, int flags) {
    if (socket_faults) {
        errno = --socket_faults ? EINTR : EAGAIN;
        return -1;
    }
    return __real_recv(fd, b, n, flags);
}
ssize_t __real_read(int, void *, size_t);
ssize_t __wrap_read(int fd, void *b, size_t n) {
    read_fd = fd;
    if (++file_reads == fail_read) { errno=EIO; return -1; }
    return __real_read(fd, b, n);
}
int __real_close(int);
int __wrap_close(int fd) {
    int result = __real_close(fd);
    if (fd == read_fd) {
        read_fd=-1;
        if (file_reads == fail_close) { errno=EIO; return -1; }
    }
    return result;
}
int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (fail_sync && !--fail_sync) { errno=EIO; return -1; }
    return __real_fsync(fd);
}
ssize_t __real_write(int, const void *, size_t);
ssize_t __wrap_write(int fd, const void *b, size_t n) {
    if (fail_write) { errno=ENOSPC; return -1; }
    return __real_write(fd, b, n);
}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    // The final destination check scans the library after the archive was read.
    if (cancel_on_final_scan && file_reads) {
        cancel_on_final_scan=false;
        if (transfer.usb) atomic_store(&transfer.stop,true);
        else iz_transfer_request(&transfer,atomic_load(&transfer.job),IZ_TRANSFER_CANCEL);
    }
    if (fail_listing == 2) { errno=EIO; return NULL; }
    struct dirent *entry = __real_readdir(dir);
    if (fail_listing && entry && !strcmp(entry->d_name,"original")) fail_listing=2;
    return entry;
}

// Minimal one-entry PFS0. The first read checks the checkpoint, the second checks the archive.
static const unsigned char data[53] = {
    'P','F','S','0',1,0,0,0,9,[24]=4,[40]='m','a','i','n','.','n','c','a',0,'N','C','A','0'
};
static Upload job = {.name="game.nsp",.key="0123456789abcdef01234567",.size=sizeof data,.length=sizeof data};

static void check_retry(int fault) {
    Output out={0};
    assert(load_job(&out,&job,".")==JOB_NEW);
    file_reads=0; fail_read=fault==1?2:0; fail_close=fault==2?2:0;
    fail_write=fault==3; fail_sync=fault==4 ? 2 : fault==5 ? 1 : 0;
    IzTransferStatus result=write_upload(&transfer,-1,&job,&out,JOB_NEW,0,data,sizeof data);
    assert(result==(fault==3?IZ_TRANSFER_NO_SPACE:fault>=4?IZ_TRANSFER_DISK_ERROR:IZ_TRANSFER_READ_ERROR));
    assert(access(job.name,F_OK) && !atomic_load(&transfer.completed));
    fail_read=fail_close=fail_write=fail_sync=0;
    if (fault<=2) {
        Output unavailable={0};
        fail_read=file_reads+1;
        assert(load_job(&unavailable,&job,".")==JOB_IO_ERROR);
        fail_read=0;
    }
    Output retry={0};
    JobState state=load_job(&retry,&job,".");
    assert(state==(fault==5?JOB_NEW:JOB_SAVED));
    assert(retry.offset==(fault<=2?sizeof data:0));
    if (fault==1) {
        fail_listing=1;
        assert(!remove_job(&retry));
        fail_listing=0;
        char path[PATH_CAP]; staged_path(&retry,0,path);
        assert(!access(path,F_OK));
    }
    Upload rest=job;
    rest.offset=retry.offset; rest.length=rest.size-rest.offset;
    assert(write_upload(&transfer,-1,&rest,&retry,state,0,data+rest.offset,rest.length)==IZ_TRANSFER_DONE);
    assert(atomic_load(&transfer.completed)==1 && !atomic_load(&transfer.pending));
    FILE *f=fopen(job.name,"rb"); unsigned char actual[sizeof data+1];
    assert(f && fread(actual,1,sizeof actual,f)==sizeof data && !memcmp(data,actual,sizeof data));
    assert(!fclose(f) && !unlink(job.name));
    atomic_store(&transfer.completed,0);
}
static void check_cancel_before_publish(void) {
    Output out={0};
    assert(load_job(&out,&job,".")==JOB_NEW);
    SelectedJob selection={0};
    select_job(&transfer,&selection,out.staging);
    file_reads=0;
    cancel_on_final_scan=true;
    IzTransferStatus result=write_upload(&transfer,-1,&job,&out,JOB_NEW,selection.id,data,sizeof data);
    assert(!cancel_on_final_scan && result==IZ_TRANSFER_INTERRUPTED);
    assert(access(job.name,F_OK) && !atomic_load(&transfer.completed));
    assert(take_command(&transfer,&selection)==IZ_TRANSFER_CANCEL);
    assert(cancel_job(&transfer,&selection,&out)==IZ_TRANSFER_CANCELLED);
    assert(access(out.staging,F_OK) && !atomic_load(&transfer.pending));
}
static int usb_read_sample(void *ctx, void *buf, size_t count) {
    size_t *offset=ctx;
    assert(count<=sizeof data-*offset);
    memcpy(buf,data+*offset,count);
    *offset+=count;
    return (int)count;
}
static void check_usb_stop_before_publish(void) {
    receiver_init(&transfer,".",0,42,-1);
    transfer.usb=BR_RX_GAMES;
    file_reads=0;
    cancel_on_final_scan=true;
    size_t offset=0;
    assert(usb_accept(&transfer,job.name,job.size,usb_read_sample,&offset)==BR_MTP_ERROR);
    assert(offset==job.size && !cancel_on_final_scan);
    assert(atomic_load(&transfer.status)==IZ_TRANSFER_CANCELLED);
    assert(transfer.queue_draft.count==1 && transfer.queue_draft.items[0].state==IZ_QUEUE_CANCELLED);
    assert(access(job.name,F_OK) && !iz_transfer_totals(&transfer).files);
}
static bool fail_table;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n) {
    if (fail_table && n==33) { fail_table=false; errno=ENOMEM; return NULL; }
    return __real_malloc(n);
}
static void split_failure(int fault) {
    receiver_init(&transfer,".",0,42,-1);
    transfer.part_size=49;
    Output out={0};
    assert(load_job(&out,&job,".")==JOB_NEW);
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    close(pair[1]);
    size_t sent=fault==2 ? 49 : 51;
    assert(write_upload(&transfer,pair[0],&job,&out,JOB_NEW,0,data,sent)==IZ_TRANSFER_INTERRUPTED);
    close(pair[0]);
    Output saved={0};
    assert(load_job(&saved,&job,".")==JOB_SAVED && saved.offset==sent);
    char path[PATH_CAP];assert(staged_path(&saved,1,path));
    if (fault==1) assert(!unlink(path)); // disappeared after preflight
    if (fault==2) { // power loss after creating the next part, before allocation
        int fd=open(path,O_CREAT|O_EXCL|O_RDWR,0600);assert(fd>=0 && !close(fd));
    }
    if (fault==3) { // stale third part after a two-part image
        assert(staged_path(&saved,2,path));
        int fd=open(path,O_CREAT|O_EXCL|O_RDWR,0600);assert(fd>=0 && !close(fd));
    }
    Upload rest=job;rest.offset=sent;rest.length=sizeof data-sent;
    IzTransferStatus result=write_upload(&transfer,-1,&rest,&saved,JOB_SAVED,0,data+sent,rest.length);
    fprintf(stderr,"case %d: published=%d, partial=%d, status=%d\n",fault,!access(job.name,F_OK),!access(saved.staging,F_OK),result);
    if (fault==2) {
        assert(result==IZ_TRANSFER_SPLIT && !access(job.name,F_OK));
        FILE *f=fopen("game.nsp/game.nsp.002","rb");
        unsigned char block[5];
        assert(f && fread(block,1,sizeof block,f)==4 && !memcmp(block,data+49,4) && !fclose(f));
        assert(!unlink("game.nsp/game.nsp.001") && !unlink("game.nsp/game.nsp.002") && !rmdir(job.name));
    } else {
        assert(access(job.name,F_OK) && !atomic_load(&transfer.completed));
        assert(access(path,F_OK)==(fault==1?-1:0));
        assert(remove_job(&saved));
    }
}
static void incomplete_listing(void) {
    receiver_init(&transfer,".",0,42,-1);
    Output out={0};SelectedJob sel={0};
    assert(load_job(&out,&job,".")==JOB_NEW);
    assert(prepare_job(&transfer,&job,&out)==IZ_TRANSFER_READY);
    update_pending(&transfer,&sel);
    assert(atomic_load(&transfer.pending)==1 && sel.id && !strcmp(out.staging,sel.staging));
    fail_listing=2;
    update_pending(&transfer,&sel);
    fail_listing=0;
    assert(atomic_load(&transfer.pending)==1 && !strcmp(out.staging,sel.staging));
    assert(cancel_job(&transfer,&sel,&out)==IZ_TRANSFER_CANCELLED && !atomic_load(&transfer.pending));
}

static void low_memory(void) {
    receiver_init(&transfer,".",0,42,-1);
    Output out={0};assert(load_job(&out,&job,".")==JOB_NEW);
    fail_table=true;
    IzTransferStatus result=write_upload(&transfer,-1,&job,&out,JOB_NEW,0,data,sizeof data);
    fprintf(stderr,"low memory: partial=%d status=%d\n",!access(out.staging,F_OK),result);
    assert(!fail_table && result==IZ_TRANSFER_READ_ERROR && access(job.name,F_OK));
    Output retry={0}; assert(load_job(&retry,&job,".")==JOB_SAVED && retry.offset==sizeof data);
    Upload rest=job;rest.offset=rest.size;rest.length=0;
    assert(write_upload(&transfer,-1,&rest,&retry,JOB_SAVED,0,data,0)==IZ_TRANSFER_DONE);
    assert(!unlink(job.name));
}
int main(void) {
    Output path_case={0};
    path_case.saved.size=4096;
    path_case.saved.part_size=4096;
    strcpy(path_case.saved.name,"A very long game title on the SD card.nsp");
    char guarded[PATH_CAP];
    size_t max=sizeof guarded-sizeof "/data/.001"-strlen(path_case.saved.name);
    assert(max+1<sizeof path_case.staging);
    memset(path_case.staging,'a',max);
    assert(staged_path(&path_case,0,guarded) && strlen(guarded)==PATH_CAP-1);
    assert(!staged_path(&path_case,NUP_PART_LIMIT,guarded) && !*guarded);
    assert(reserve(&path_case,1,0)==-1 && errno==EINVAL);
    path_case.staging[max]='b';
    assert(!staged_path(&path_case,0,guarded) && !*guarded && errno==ENAMETOOLONG);
    assert(reserve(&path_case,0,0)==-1 && errno==ENAMETOOLONG);
    int pair[2]; char value;
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    assert(send(pair[1],"x",1,0)==1);
    socket_faults=2;
    assert(receive(&transfer,pair[0],&value,1,monotonic_ms()+500,0)==1 && value=='x');
    assert(!close(pair[1]));
    assert(receive(&transfer,pair[0],&value,1,monotonic_ms()+500,0)==0);
    assert(!close(pair[0]));
    for (int i=1;i<=5;i++) check_retry(i);
    check_cancel_before_publish();
    check_usb_stop_before_publish();
    incomplete_listing();
    low_memory();
    for(int i=1;i<=3;i++) split_failure(i);
    puts("Transfer faults: late cancellation, transient socket errors, disconnect, read/close, directory I/O, full disk, sync and exact retry passed.");
}
