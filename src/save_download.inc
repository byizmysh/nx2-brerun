// SPDX-License-Identifier: GPL-2.0-only
// Stream an uncompressed ZIP32 with data descriptors. Only the reviewed
// export is readable, with no temporary archive or HTTP file browser.
#include <arpa/inet.h>
#include <sys/socket.h>
#include <poll.h>
#include "br_mtp.h"
#include "checked_file_io.h"
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct {
    int fd;
    const atomic_bool *stop;
    FILE *archive;
    Digest *archive_digest;
} SavePeer;

static bool save_nonblock(int fd) {
    int flags=fcntl(fd,F_GETFL);
    return flags>=0 && !fcntl(fd,F_SETFL,flags|O_NONBLOCK);
}

static bool save_send(SavePeer *peer,const void *buffer,size_t size) {
    if (peer->archive) return !atomic_load(peer->stop) &&
        (!peer->archive_digest || digest_add(peer->archive_digest,buffer,size)) &&
        fwrite(buffer,1,size,peer->archive)==size;
    const unsigned char *p=buffer;
    unsigned idle=0;
    while (size && !atomic_load(peer->stop)) {
        ssize_t n=send(peer->fd,p,size,MSG_NOSIGNAL);
        if (n>0) { p+=n; size-=(size_t)n; idle=0; continue; }
        if (!n || ++idle>150 || (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)) return false;
        struct pollfd wait={.fd=peer->fd,.events=POLLOUT};
        if (poll(&wait,1,100)<0 && errno!=EINTR) return false;
    }
    return !size;
}

static bool save_request(SavePeer *peer,const char *key) {
    char req[4096]={0};
    size_t used=0;
    for (unsigned i=0;i<40 && !atomic_load(peer->stop);++i) {
        struct pollfd wait={.fd=peer->fd,.events=POLLIN};
        int rc=poll(&wait,1,100);
        if (rc<0 && errno!=EINTR) return false;
        if (rc<=0) continue;
        ssize_t n=recv(peer->fd,req+used,sizeof req-used-1,0);
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) continue;
        if (n<=0 || memchr(req+used,0,n)) return false;
        used+=n;
        if (strstr(req,"\r\n\r\n")) {
            char *line=strstr(req,"\r\n");
            *line=0;
            return !strncmp(req,key,strlen(key)) &&
                (!strcmp(req+strlen(key)," HTTP/1.1") || !strcmp(req+strlen(key)," HTTP/1.0"));
        }
    }
    return false;
}

static void save_le(unsigned char *p,uint32_t v,unsigned count) {
    for (unsigned i=0;i<count;++i) { *p++=v&255; v>>=8; }
}

typedef struct { uint32_t offset,crc; } ZipEntry;

static bool save_zip_source(const IzSaveFolder *f,char root[PATH_SIZE],char layout[PATH_SIZE],
                            const atomic_bool *stop) {
    if (atomic_load(stop)) return false;
    if (f->direct) {
        return !f->external && direct_dav_path(f,false,root,layout) && direct_matches(root,f->digest);
    }
    IzSaveFolder check=*f;
    if (!check.slot) check.slot=1;
    return folder_source(f,root) && iz_game_slot_path(f->root,check.slot,layout,PATH_SIZE) &&
        inspect_tagged_folder(&check,1,root,stop) && !strcmp(check.digest,f->digest);
}

static bool save_stream_zip(SavePeer *peer,const IzSaveFolder *f) {
    char root[PATH_SIZE],layout[PATH_SIZE],path[PATH_SIZE],name[PATH_SIZE],parent[PATH_SIZE],prefix[128];
    if (!save_zip_source(f,root,layout,peer->stop)) return false;
    if (f->direct) snprintf(prefix,sizeof prefix,"%016" PRIX64 "-%s-%s",f->title,f->leaf,f->digest);
    else strcpy(prefix,f->leaf);
    ExportInventory list={0};
    ZipEntry *items=NULL;
    unsigned char *buf=NULL;
    bool ok=false;
    if (!capture_export_inventory(&list,root,f->direct ? NULL : layout) || list.count>BR_ZIP_FILES-(f->direct?0:2)) goto done;
    const char *meta[]={"BreRun-slot.txt","BreRun-files.tsv"};
    for (unsigned i=0;!f->direct && i<2;++i) {
        struct stat st;
        if (!join(path,root,meta[i]) || lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<0 ||
            !add_export_entry(&list,meta[i],&st)) goto done;
    }
    uint64_t size=22;
    for (size_t i=0;i<list.count;++i) {
        const ExportEntry *e=list.entries+i;
        size_t len=strlen(prefix)+1+strlen(e->relative)+e->directory;
        if (len>=sizeof name || (uint64_t)e->size>UINT32_MAX) goto done;
        size+=30+16+46+2*len+(uint64_t)e->size;
        if (size>UINT32_MAX) goto done;
    }
    items=calloc(list.count,sizeof *items);
    buf=malloc(BUFFER_SIZE);
    if (!items || !buf) goto done;
    int len=snprintf(path,sizeof path,"HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\n"
        "Content-Disposition: attachment; filename=\"%016" PRIX64 "-%s.zip\"\r\nContent-Length: %" PRIu64
        "\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n\r\n",f->title,f->leaf,size);
    if (peer->archive) {
        struct statvfs space;
        if (statvfs("sdmc:/",&space)) goto done;
        uint64_t block=space.f_frsize ? space.f_frsize : space.f_bsize;
        if (!block || size/block+2>space.f_bavail || size>UINT32_MAX-13) goto done;
    } else if (len<1 || len>=(int)sizeof path || !save_send(peer,path,len)) goto done;
    uint32_t position=0,central=0;
    for (int index=0;index<2;++index) {
        if (index) {
            if (!save_zip_source(f,root,layout,peer->stop)) goto done;
            central=position;
        }
        for (size_t i=0;i<list.count;++i) {
            const ExportEntry *e=list.entries+i;
            len=snprintf(name,sizeof name,"%s/%s%s",prefix,e->relative,e->directory?"/":"");
            if (len<=0 || len>=(int)sizeof name) goto done;
            unsigned char header[46]={0};
            unsigned char *h=header+(index ? 6 : 4);
            unsigned bytes=index ? 46 : 30;
            save_le(header,index ? 0x02014b50 : 0x04034b50,4);
            save_le(h,20,2); save_le(h+2,0x808,2); save_le(h+8,33,2);
            save_le(h+22,(uint32_t)len,2);
            if (index) {
                save_le(header+4,20,2);
                save_le(h+10,items[i].crc,4);
                save_le(h+14,e->size,4);
                save_le(h+18,e->size,4);
                save_le(header+38,e->directory ? 16 : 0,4);
                save_le(header+42,items[i].offset,4);
            } else items[i].offset=position;
            if (!save_send(peer,header,bytes) || !save_send(peer,name,len)) goto done;
            position+=bytes+(uint32_t)len;
            if (index) continue;
            if (!e->directory) {
                int n=snprintf(path,sizeof path,"%s/%s",root,e->relative);
                if (n<=0 || n>=(int)sizeof path || !return_parent(path,parent)) goto done;
                FILE *in=snapshot_open_read(path);
                if (!in) goto done;
                uint32_t left=e->size;
                while (left) {
                    unsigned chunk=left>BUFFER_SIZE ? BUFFER_SIZE : left;
                    if (fread(buf,1,chunk,in)!=chunk || !save_send(peer,buf,chunk)) break;
                    items[i].crc=crc32(items[i].crc,buf,chunk);
                    left-=chunk;
                }
                bool complete=!left && fgetc(in)==EOF && !ferror(in);
                if (fclose(in) || !complete) goto done;
            }
            unsigned char descriptor[16];
            save_le(descriptor,0x08074b50,4); save_le(descriptor+4,items[i].crc,4);
            save_le(descriptor+8,e->size,4); save_le(descriptor+12,e->size,4);
            if (!save_send(peer,descriptor,sizeof descriptor)) goto done;
            position+=(uint32_t)e->size+sizeof descriptor;
        }
    }
    unsigned char end[22]={0};
    save_le(end,0x06054b50,4); save_le(end+8,list.count,2); save_le(end+10,list.count,2);
    save_le(end+12,position-central,4); save_le(end+16,central,4);
    ok=position+sizeof end==size && save_send(peer,end,sizeof end);
done:
    free_export_inventory(&list);
    free(buf);
    free(items);
    return ok;
}

bool iz_download_export(IzSaveDownload *http,const IzSaveFolder *f,const atomic_bool *stop) {
    if (!f || f->external || f->direct || !f->digest[0] || !http->address ||
        http->address==INADDR_NONE || !http->token) return false;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(http->port),.sin_addr.s_addr=http->address};
    int server=socket(AF_INET,SOCK_STREAM,0);
    if (server<0) return false;
    int one=1;
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
    char ip[INET_ADDRSTRLEN],key[40];
    bool ok=false;
    if (!inet_ntop(AF_INET,&addr.sin_addr,ip,sizeof ip) || !save_nonblock(server) ||
        bind(server,(struct sockaddr *)&addr,sizeof addr) || listen(server,1)) goto done;
    snprintf(key,sizeof key,"GET /%016" PRIx64,http->token);
    snprintf(http->url,sizeof http->url,"http://%s:%u%s",ip,(unsigned)http->port,key+4);
    atomic_store(&http->state,1);
    const time_t start=time(NULL);
    for (unsigned i=0;i<1200 && !atomic_load(stop) && difftime(time(NULL),start)<120.;++i) {
        struct pollfd wait={.fd=server,.events=POLLIN};
        int rc=poll(&wait,1,100);
        if (rc<0 && errno!=EINTR) break;
        if (rc<=0) continue;
        SavePeer peer={.fd=accept(server,NULL,NULL),.stop=stop};
        if (peer.fd<0) continue;
        if (save_nonblock(peer.fd) && save_request(&peer,key)) {
            close(server);
            atomic_store(&http->state,2);
            ok=save_stream_zip(&peer,f);
            close(peer.fd);
            return ok;
        }
        close(peer.fd);
    }
done:
    close(server);
    return ok;
}

// A private immutable ZIP gives the MTP host a seekable object without
// exposing the export directory or allowing any writes to the card.
static void save_usb_note(void *context,const char *message) {
    IzSaveDownload *view=context;
    if (!strncmp(message,"Backup sent.",12)) atomic_store(&view->state,2);
    else if (!strncmp(message,"Backup data sent.",17)) atomic_store(&view->state,3);
}

bool iz_share_export_usb(IzSaveDownload *view,const IzSaveFolder *f,const atomic_bool *stop) {
    if (!f || f->external || f->direct || !f->digest[0] || atomic_load(stop)) return false;
    char root[PATH_SIZE],stage[PATH_SIZE],path[PATH_SIZE];
    if (!folder_root(root,f->title) || !folder_leaf(f->leaf) ||
        !create_staging_directory(stage,root,".usb-out-")) return false;
    int n=snprintf(view->url,sizeof view->url,"%016" PRIX64 "-%s.zip",f->title,f->leaf);
    FILE *out=n>0 && n<(int)sizeof view->url && join(path,stage,view->url) ? fopen(path,"wbx") : NULL;
    if (!out) { rmdir(stage); return false; }
    SavePeer peer={.fd=-1,.stop=stop,.archive=out};
    bool ready=save_stream_zip(&peer,f) && !fflush(out) && !fsync(fileno(out));
    if (fclose(out) || atomic_load(stop)) ready=false;
    if (ready) {
        atomic_store(&view->state,1);
        ready=br_mtp_share(view,path,view->url,stop,save_usb_note);
    }
    bool clean=!unlink(path) && !rmdir(stage);
    return ready && clean;
}
