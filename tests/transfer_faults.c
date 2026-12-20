#include "transfer.c"
#include <assert.h>

static int socket_faults, file_reads, fail_read, fail_close, read_fd=-1, fail_sync, fail_write, fail_listing;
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
    if (fail_listing == 2) { errno=EIO; return NULL; }
    struct dirent *entry = __real_readdir(dir);
    if (fail_listing && entry && !strcmp(entry->d_name,"original")) fail_listing=2;
    return entry;
}

// Minimal one-entry PFS0. The first read checks the checkpoint, the second checks the archive.
static const unsigned char data[53] = {
    'P','F','S','0',1,0,0,0,9,[24]=4,[40]='m','a','i','n','.','n','c','a',0,'N','C','A','0'
};
static IzTransfer transfer = {.directory="."};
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
    assert(reserve(&path_case,1)==-1 && errno==EINVAL);
    path_case.staging[max]='b';
    assert(!staged_path(&path_case,0,guarded) && !*guarded && errno==ENAMETOOLONG);
    assert(reserve(&path_case,0)==-1 && errno==ENAMETOOLONG);
    int pair[2]; char value;
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    assert(send(pair[1],"x",1,0)==1);
    socket_faults=2;
    assert(receive(&transfer,pair[0],&value,1,monotonic_ms()+500,0)==1 && value=='x');
    assert(!close(pair[1]));
    assert(receive(&transfer,pair[0],&value,1,monotonic_ms()+500,0)==0);
    assert(!close(pair[0]));
    for (int i=1;i<=5;i++) check_retry(i);
    puts("Transfer faults: transient socket errors, disconnect, read/close, directory I/O, full disk, sync and exact retry passed.");
}
