// SPDX-License-Identifier: GPL-2.0-only
// MTP is push-only. There is no resume negotiation, host path or shared SD tree.
bool br_transfer_usb_open(IzTransfer *t,BrReceive kind,const char *directory,unsigned split,uint64_t nonce) {
    if (kind<BR_RX_GAMES || kind>BR_RX_ART || !directory || strlen(directory)>=STAGING_CAP-80 ||
        split>IZ_SPLIT_MAX_MIB) return false;
    struct stat st;
    if (kind==BR_RX_MODS) {
        char parent[PATH_CAP]; strcpy(parent,directory);
        char *leaf=strrchr(parent,'/');
        if (!leaf || strcmp(leaf,"/downloads")) return false;
        *leaf=0;
        if (!iz_game_layout_prepare(parent) || lstat(parent,&st) || !S_ISDIR(st.st_mode)) return false;
    }
    if ((mkdir(directory,0777) && errno!=EEXIST) || lstat(directory,&st) || !S_ISDIR(st.st_mode)) return false;
    receiver_init(t,directory,kind==BR_RX_GAMES ? split : 0,nonce,-1);
    t->usb=kind;
    t->mods=kind==BR_RX_MODS;
    return true;
}

static void usb_note(void *ctx,const char *message) {
    IzTransfer *t=ctx;
    size_t i=0;
    for (;message[i] && i+1<sizeof t->usb_note;++i) atomic_store(&t->usb_note[i],(unsigned char)message[i]);
    atomic_store(&t->usb_note[i],0);
}

static bool usb_allowed(IzTransfer *t,const char *name,uint64_t size) {
    if (!name || !*name || !size || size>INT64_MAX || strlen(name)>=NAME_CAP ||
        *name=='.' || *name==' ' || name[strlen(name)-1]==' ' || name[strlen(name)-1]=='.') return false;
    for (const unsigned char *s=(const unsigned char *)name;*s;++s)
        if (*s<32 || *s==127 || strchr("/\\:*?\"<>|",*s)) return false;
    if (t->usb==BR_RX_GAMES || t->usb==BR_RX_MODS) return allowed_for_receiver(t,name,size);
    const char *ext=strrchr(name,'.');
    if (!ext || !t->accept_file) return false;
    if (t->usb==BR_RX_SAVE) return size<=UINT32_MAX && !strcasecmp(ext,".zip");
    if (t->usb==BR_RX_ART) return size<=1048576 && (!strcasecmp(ext,".jpg") ||
        !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".png"));
    if (t->usb!=BR_RX_IPS) return false;
    if (!strcasecmp(ext,".pchtxt")) return size<=512*1024;
    const size_t n=(size_t)(ext-name);
    return size<=16*1024*1024 && (!strcasecmp(ext,".ips") || !strcasecmp(ext,".ips32")) &&
        n>=2 && n<=64 && !(n%2) && strspn(name,"0123456789abcdefABCDEF")==n && strspn(name,"0")!=n;
}

// Only pass a complete, closed file to the game's existing importer. The temporary
// folder is created exclusively. No path chosen by the computer can replace a save.
static IzTransferStatus usb_import(IzTransfer *t,const Upload *u,char reason[256]) {
    char stage[PATH_CAP],path[PATH_CAP];
    int n=snprintf(stage,sizeof stage,"%s/.usb-%016" PRIx64,t->directory,++t->usb_nonce);
    if (n<=0 || (size_t)n>=sizeof stage) return IZ_TRANSFER_DISK_ERROR;
    n=snprintf(path,sizeof path,"%s/%s",stage,u->name);
    if (n<=0 || (size_t)n>=sizeof path || mkdir(stage,0700)) return IZ_TRANSFER_DISK_ERROR;
    int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
    bool created=fd>=0;
    uint8_t *buf=malloc(CHUNK);
    uint64_t done=0,begin=monotonic_ms();
    IzTransferStatus result=IZ_TRANSFER_DISK_ERROR;
    while (fd>=0 && buf && done<u->size && !stopped(t)) {
        size_t want=u->size-done<CHUNK ? (size_t)(u->size-done) : CHUNK;
        int got=t->usb_read(t->usb_source,buf,want);
        if (got<=0 || (size_t)got>want) { result=IZ_TRANSFER_CANCELLED; break; }
        int offset=0;
        while (offset<got) {
            ssize_t wrote=write(fd,buf+offset,(size_t)(got-offset));
            if (wrote<0 && errno==EINTR) continue;
            if (wrote<=0) { if (errno==ENOSPC) result=IZ_TRANSFER_NO_SPACE; goto cleanup; }
            offset+=(int)wrote;
        }
        done+=(unsigned)got;
        atomic_store(&t->received,done);
        uint64_t now=monotonic_ms(),rate=done*1000/(now-begin+1);
        atomic_store(&t->bytes_per_second,rate);
        atomic_store(&t->rate_updated_ms,now);
        if (rate) atomic_store(&t->seconds_left,(u->size-done+rate-1)/rate);
    }
    if (stopped(t)) result=IZ_TRANSFER_CANCELLED;
    else if (done==u->size && flush_part(&fd)) {
        // A stop can arrive during the final SD flush. Do not begin importing then.
        if (stopped(t)) { result=IZ_TRANSFER_CANCELLED; goto cleanup; }
        atomic_store(&t->status,IZ_TRANSFER_INSTALLING);
        queue_state(t,u->name,u->size,IZ_QUEUE_INSTALLING,IZ_TRANSFER_INSTALLING);
        result=t->accept_file(t->install_context,path,reason,256) ? IZ_TRANSFER_DONE : IZ_TRANSFER_INSTALL_ERROR;
        if (result==IZ_TRANSFER_DONE) {
            IzTransferTotals prev=iz_transfer_totals(t);
            atomic_store(&t->completed_bytes[(prev.files+1)&1],prev.bytes+done);
            atomic_store(&t->completed,prev.files+1);
        }
    }
cleanup:
    free(buf);
    if (fd>=0) close(fd);
    if (created) unlink(path);
    rmdir(stage);
    return result;
}

static BrMtpResult usb_accept(void *ctx,const char *name,uint64_t size,BrMtpRead read,void *source) {
    IzTransfer *t=ctx;
    if (stopped(t) || !usb_allowed(t,name,size)) return BR_MTP_INVALID;
    Upload u={.size=size,.length=size};
    strcpy(u.name,name);
    Output out={0};
    const bool ordinary=t->usb==BR_RX_GAMES || t->usb==BR_RX_MODS;
    if (ordinary) {
        snprintf(u.key,sizeof u.key,"%016" PRIx64 "00000000",t->usb_nonce);
        if (!stage_path(&out,t->directory,name,size,u.key) || !path_available(out.staging)) return BR_MTP_ERROR;
        IzTransferStatus d=new_destination(t,&u,&out);
        if (d!=IZ_TRANSFER_READY) return d==IZ_TRANSFER_EXISTS ? BR_MTP_EXISTS :
            d==IZ_TRANSFER_NO_SPACE ? BR_MTP_FULL : d==IZ_TRANSFER_FILE_LIMIT ? BR_MTP_INVALID : BR_MTP_ERROR;
    }
    if (!read) {
        struct statvfs space;
        if (!statvfs(t->directory,&space)) {
            uint64_t unit=space.f_frsize?space.f_frsize:space.f_bsize;
            if (unit && (size-1)/unit>=space.f_bavail) return BR_MTP_FULL;
        }
        return BR_MTP_OK;
    }
    usb_note(t,"");
    set_filename(t,name);
    atomic_store(&t->received,0);
    atomic_store(&t->total,size);
    atomic_store(&t->status,IZ_TRANSFER_RECEIVING);
    queue_state(t,name,size,IZ_QUEUE_RECEIVING,IZ_TRANSFER_RECEIVING);
    t->usb_read=read;
    t->usb_source=source;
    char reason[256]="";
    IzTransferStatus result=ordinary ?
        write_upload(t,-1,&u,&out,JOB_NEW,0,(const unsigned char *)"",0) : usb_import(t,&u,reason);
    t->usb_read=NULL;
    t->usb_source=NULL;
    if (ordinary && result!=IZ_TRANSFER_DONE && result!=IZ_TRANSFER_SPLIT) {
        // Only discard this attempt's newly-created checkpoint. HTTP jobs are untouched.
        if (out.staging[0] && !path_available(out.staging)) remove_job(&out);
        if (result==IZ_TRANSFER_INTERRUPTED) result=IZ_TRANSFER_CANCELLED;
    }
    if (ordinary) ++t->usb_nonce;
    if (t->mods && result==IZ_TRANSFER_DONE && t->install_mod && !stopped(t)) {
        atomic_store(&t->status,IZ_TRANSFER_INSTALLING);
        queue_state(t,name,size,IZ_QUEUE_INSTALLING,IZ_TRANSFER_INSTALLING);
        result=t->install_mod(t->install_context,name,reason,sizeof reason) ?
            IZ_TRANSFER_INSTALLED : IZ_TRANSFER_INSTALL_ERROR;
    }
    for (size_t i=0;i<sizeof reason;++i) atomic_store(&t->install_message[i],(unsigned char)reason[i]);
    queue_result(t,&u,result);
    atomic_store(&t->seconds_left,UINT64_MAX);
    atomic_store(&t->bytes_per_second,0);
    atomic_store(&t->status,result);
    if (result==IZ_TRANSFER_DONE || result==IZ_TRANSFER_INSTALLED || result==IZ_TRANSFER_SPLIT) return BR_MTP_OK;
    return result==IZ_TRANSFER_NO_SPACE ? BR_MTP_FULL : result==IZ_TRANSFER_INVALID ? BR_MTP_INVALID : BR_MTP_ERROR;
}

void br_transfer_usb_run(void *ctx) {
    IzTransfer *t=ctx;
    static const char *const labels[]={"","Games","Mods","IPS","Save backups","Artwork"};
    bool ok=br_mtp_run(t,labels[t->usb],&t->stop,usb_accept,usb_note);
    if (!ok && !stopped(t)) {
        if (!atomic_load(&t->usb_note[0])) usb_note(t,"USB connection ended. Reopen USB-C to try again.");
        atomic_store(&t->usb_ended,true);
    }
}
