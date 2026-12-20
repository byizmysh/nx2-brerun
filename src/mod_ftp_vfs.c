// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#define FTP_VFS_HEADER "mod_ftp_vfs.h"
#include "vendor/ftpsrv/ftpsrv_vfs.h"
#include "mod_ftp.h"
#include "direct_ips.h"
#include <stdatomic.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static char roots[3][IZ_MOD_FTP_PATH], transactions[IZ_MOD_FTP_PATH];
static const char *const mod_names[] = {"mods", "downloads", "atmosphere"};
static const char *const ips_names[] = {"ips"};
static const char *const *names;
static int root_count;
static bool ips_only;
static char received_ips[IZ_IPS_LIMIT][768];
static atomic_uint completed;
unsigned iz_ips_ftp_count(void) { return atomic_load(&completed); }
const char *iz_ips_ftp_path(unsigned i) { return i<iz_ips_ftp_count() ? received_ips[i] : NULL; }
static size_t ips_file_limit(const char *path) {
    const char *name=strrchr(path,'/');
    if (!name || strlen(path)>=sizeof received_ips[0]) return 0;
    ++name;
    const char *ext=strrchr(name,'.');
    if (!ext || ext==name) return 0;
    if (!strcasecmp(ext,".pchtxt")) return 512u*1024;
    if (strcasecmp(ext,".ips") && strcasecmp(ext,".ips32")) return 0;
    const size_t n=(size_t)(ext-name);
    if (n<2 || n>64 || n%2 || strspn(name,"0123456789abcdefABCDEF")!=n || strspn(name,"0")==n) return 0;
    return 16u*1024*1024;
}
static unsigned generation;
static struct FtpVfsFile *writers[4];
static void release_writer(struct FtpVfsFile *f) { for (unsigned i=0;i<4;++i) if(writers[i]==f) writers[i]=NULL; }
static bool writers_active(void) { for(unsigned i=0;i<4;++i) if(writers[i]) return true; return false; }
static bool join(char *out, const char *root, const char *leaf) {
    const int n = snprintf(out, IZ_MOD_FTP_PATH, "%s/%s", root, leaf);
    if (n < 0 || n >= IZ_MOD_FTP_PATH) { errno = ENAMETOOLONG; return false; }
    return true;
}
static bool visible(const char *name) { return strncmp(name, ".brerun-", 8) && strncmp(name, ".ftp-", 5); }
static bool component(const char *name, size_t n) {
    if (!n || n > 255 || (n == 1 && *name == '.') || (n == 2 && !memcmp(name, "..", 2))) return false;
    if (!visible(name)) return false;
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)name[i] < 32 || (unsigned char)name[i] == 127 || strchr("\\:*?\"<>|", name[i])) return false;
    return name[n-1] != '.' && name[n-1] != ' ';
}
// Check every existing parent, including on POSIX test cards. Never follow links.
static bool directory_path(const char *path, bool create) {
    char part[IZ_MOD_FTP_PATH];
    if (!path || !*path || strlen(path) >= sizeof part) return false;
    strcpy(part, path);
    for (char *p = part + 1;; ++p) {
        if (*p && *p != '/') continue;
        char saved = *p; *p = 0;
        struct stat st;
        int rc = lstat(part, &st);
        if (rc && errno == ENOENT && create) { rc = mkdir(part, 0777); if (!rc) rc = lstat(part, &st); }
        if (rc) return false;
        if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return false; }
        *p = saved;
        if (!saved) return true;
    }
}
static int mapping(const char *path, char out[IZ_MOD_FTP_PATH], bool modifying, bool make_root) {
    if (!path || *path != '/' || strlen(path) >= IZ_MOD_FTP_PATH) goto invalid;
    if (!path[1]) { if (modifying) goto invalid; out[0] = 0; return 3; }
    const char *leaf = path + 1;
    size_t n = strcspn(leaf, "/");
    int which;
    for (which = 0; which < root_count; ++which)
        if (n == strlen(names[which]) && !strncasecmp(leaf, names[which], n)) break;
    if (which == root_count || !roots[which][0]) goto invalid;
    leaf += n; if (*leaf == '/') ++leaf;
    if (modifying && !*leaf) goto invalid;
    strcpy(out, roots[which]);
    if (make_root && !directory_path(out, true)) return -1;
    // Existing roots are validated even for reads; absent aliases are empty virtual directories.
    if (!directory_path(out, false) && errno != ENOENT) goto invalid;
    for (const char *p = leaf; *p;) {
        n = strcspn(p, "/");
        if (!component(p, n)) goto invalid;
        size_t used = strlen(out);
        if (used + 1 + n >= IZ_MOD_FTP_PATH) goto invalid;
        out[used] = '/'; memcpy(out + used + 1, p, n); out[used + n + 1] = 0;
        struct stat st;
        if (!lstat(out, &st)) { if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) goto invalid; }
        else if (errno != ENOENT) return -1;
        p += n; if (*p == '/') ++p;
    }
    return (int)which;
invalid: errno = EACCES; return -1;
}
static int kind(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) ? 1 : S_ISDIR(st.st_mode) ? 2 : -1;
}
static bool remove_transaction(const char *dir) {
    char path[IZ_MOD_FTP_PATH];
    for (const char **n = (const char *[]) {"payload", "backup", "target", NULL}; *n; ++n) {
        if (!join(path, dir, *n)) return false;
        const int type = kind(path);
        if (type && (type != 1 || unlink(path))) return false;
    }
    return !rmdir(dir);
}
// A cut after moving the original restores it; a published upload stays published.
static bool transaction_layout(const char *dir) {
    DIR *d = opendir(dir); if (!d) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) { if (errno) ok = false; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[IZ_MOD_FTP_PATH];
        if ((strcmp(e->d_name,"target") && strcmp(e->d_name,"backup") && strcmp(e->d_name,"payload")) ||
            !join(p,dir,e->d_name) || kind(p) != 1) { ok=false; break; }
    }
    if (closedir(d)) ok=false;
    return ok;
}
static bool recover_transaction(const char *dir) {
    if (!transaction_layout(dir)) return false;
    char record[IZ_MOD_FTP_PATH], payload[IZ_MOD_FTP_PATH], backup[IZ_MOD_FTP_PATH], target[IZ_MOD_FTP_PATH];
    if (!join(record, dir, "target") || !join(payload, dir, "payload") || !join(backup, dir, "backup")) return false;
    if (!kind(record)) {
        if (kind(backup)) return false;
        return remove_transaction(dir);
    }
    if (kind(record) != 1) return false;
    char virtual_path[IZ_MOD_FTP_PATH];
    FILE *f = fopen(record, "rb"); if (!f) return false;
    size_t n = fread(virtual_path, 1, sizeof virtual_path - 1, f);
    bool ok = !ferror(f) && feof(f); if (fclose(f)) ok = false;
    virtual_path[n] = 0;
    if (!ok || strlen(virtual_path) != n || mapping(virtual_path, target, true, false) < 0) return false;
    int old = kind(backup), current = kind(target), pending = kind(payload);
    if (old < 0 || current < 0 || pending < 0 || old == 2 || pending == 2 || current == 2) return false;
    if (old) {
        if (!current) { if (rename(backup, target)) return false; }
        else if (pending) return false; // unexpected target; preserve both copies
    }
    return remove_transaction(dir);
}
bool iz_mod_ftp_vfs_open(const char *data, const char *atmosphere) {
    if (!data || !*data || writers_active()) return false;
    ips_only = atmosphere == NULL;
    names = ips_only ? ips_names : mod_names;
    root_count = ips_only ? 1 : 3;
    atomic_store(&completed,0);
    if (ips_only) {
        if (!join(roots[0], data, "downloads/ips") ||
            !join(transactions, data, ".brerun-ips-upload-v1")) return false;
    } else {
        if (!*atmosphere || strlen(atmosphere) >= sizeof roots[2] ||
            !join(roots[0], data, names[0]) || !join(roots[1], data, names[1]) ||
            !join(transactions, data, ".brerun-mod-upload-v1") || !directory_path(roots[1],true)) return false;
        strcpy(roots[2], atmosphere);
    }
    if (!directory_path(roots[0], true) || !directory_path(transactions, true)) return false;
    DIR *d = opendir(transactions); if (!d) return false;
    bool ok = true;
    for (;;) {
        errno = 0; struct dirent *e = readdir(d);
        if (!e) { if (errno) ok=false; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char path[IZ_MOD_FTP_PATH];
        bool hex = strlen(e->d_name) == 9;
        for (size_t i=1; hex && i<9; ++i) hex = isxdigit((unsigned char)e->d_name[i]) != 0;
        if (e->d_name[0] != 'u' || !hex || !join(path, transactions, e->d_name) || kind(path) != 2 || !recover_transaction(path)) { ok = false; break; }
    }
    if (closedir(d)) ok = false;
    return ok;
}
int ftp_vfs_open(struct FtpVfsFile *file, const char *path, enum FtpVfsOpenMode mode) {
    file->fd = NULL; file->transaction[0] = 0;
    if (mapping(path, file->target, mode != FtpVfsOpenMode_READ, mode != FtpVfsOpenMode_READ) < 0 || !file->target[0]) return -1;
    if (mode == FtpVfsOpenMode_READ) { file->fd = fopen(file->target, "rb"); return file->fd ? 0 : -1; }
    if (mode != FtpVfsOpenMode_WRITE) { errno = ENOTSUP; return -1; }
    const int existing = kind(file->target);
    if (existing < 0 || existing == 2) return -1;
    unsigned slot = 4;
    for (unsigned i=0;i<4;++i) {
        if (writers[i] && !strcasecmp(writers[i]->target,file->target)) { errno=EBUSY; return -1; }
        if (!writers[i]) slot=i;
    }
    if (slot==4) { errno=EBUSY; return -1; }
    if (ips_only) {
        unsigned reserved=iz_ips_ftp_count();
        for (unsigned i=0;i<4;++i) reserved+=writers[i]!=NULL;
        file->remaining=ips_file_limit(file->target);
        if (!file->remaining || existing || reserved>=IZ_IPS_LIMIT) { errno=EACCES; return -1; }
    }
    writers[slot]=file;
    char record[IZ_MOD_FTP_PATH], payload[IZ_MOD_FTP_PATH];
    for (unsigned i = 0; i < 4096; ++i) {
        char leaf[20]; snprintf(leaf, sizeof leaf, "u%08x", ++generation);
        if (!join(file->transaction, transactions, leaf)) { release_writer(file); return -1; }
        if (mkdir(file->transaction, 0700)) {
            file->transaction[0]=0;
            if (errno == EEXIST) continue;
            release_writer(file); return -1;
        }
        if (!join(record, file->transaction, "target") || !join(payload, file->transaction, "payload")) break;
        FILE *f = fopen(record, "wb");
        if (!f) break;
        bool ok = fwrite(path, 1, strlen(path), f) == strlen(path) && !fflush(f) && !fsync(fileno(f));
        if (fclose(f)) ok = false;
        if (ok) file->fd = fopen(payload, "wb");
        if (file->fd) return 0;
        break;
    }
    if (file->transaction[0]) remove_transaction(file->transaction);
    file->transaction[0] = 0;
    release_writer(file);
    return -1;
}
int ftp_vfs_read(struct FtpVfsFile *f, void *b, size_t n) { size_t got = fread(b, 1, n, f->fd); return ferror(f->fd) ? -1 : (int)got; }
int ftp_vfs_write(struct FtpVfsFile *f, const void *b, size_t n) {
    if (ips_only && n>f->remaining) { errno=EFBIG; return -1; }
    if (fwrite(b,1,n,f->fd)!=n) return -1;
    if (ips_only) f->remaining-=n;
    return (int)n;
}
int ftp_vfs_seek(struct FtpVfsFile *f, const void *b, size_t n, size_t off) {
    (void)b; (void)n;
    if (f->transaction[0]) { errno = ENOTSUP; return -1; }
    return fseeko(f->fd, (off_t)off, SEEK_SET);
}
int ftp_vfs_close(struct FtpVfsFile *f) {
    int rc = f->fd ? fclose(f->fd) : 0; f->fd = NULL;
    release_writer(f);
    if (f->transaction[0]) { if (!recover_transaction(f->transaction)) rc = -1; f->transaction[0] = 0; }
    return rc;
}
int ftp_vfs_finish(struct FtpVfsFile *f) {
    if (!f->fd || !f->transaction[0]) return -1;
    bool ok = !fflush(f->fd) && !fsync(fileno(f->fd));
    if (fclose(f->fd)) ok = false;
    f->fd = NULL;
    char backup[IZ_MOD_FTP_PATH], payload[IZ_MOD_FTP_PATH];
    if (!ok || !join(backup, f->transaction, "backup") || !join(payload, f->transaction, "payload")) return -1;
    int old = kind(f->target);
    if (ips_only && (old || iz_ips_ftp_count()>=IZ_IPS_LIMIT || f->remaining==ips_file_limit(f->target))) return -1;
    if (old < 0 || old == 2 || (old && rename(f->target, backup))) return -1;
    if (rename(payload, f->target)) { if (old) rename(backup, f->target); return -1; }
    if (!remove_transaction(f->transaction)) return -1;
    if (ips_only) {
        unsigned i=iz_ips_ftp_count();
        strcpy(received_ips[i],f->target);
        atomic_store(&completed,i+1);
    }
    f->transaction[0] = 0;
    release_writer(f);
    return 0;
}
int ftp_vfs_isfile_open(struct FtpVfsFile *f) { return f->fd != NULL; }
static void virtual_dir(struct stat *st) { memset(st, 0, sizeof *st); st->st_mode = S_IFDIR | 0755; st->st_nlink = 1; }
int ftp_vfs_lstat(const char *path, struct stat *st) {
    char name[IZ_MOD_FTP_PATH]; int root = mapping(path, name, false, false); if (root < 0) return -1;
    if (root == 3) { virtual_dir(st); return 0; }
    const int rc = lstat(name, st);
    if (rc && errno == ENOENT && !strcmp(name, roots[root])) { virtual_dir(st); return 0; }
    return rc;
}
int ftp_vfs_stat(const char *p, struct stat *s) { return ftp_vfs_lstat(p, s); }
int ftp_vfs_opendir(struct FtpVfsDir *d, const char *path) {
    char name[IZ_MOD_FTP_PATH]; int root = mapping(path, name, false, false); if (root < 0) return -1;
    d->fd = NULL; d->synthetic = -1;
    if (root == 3) { d->synthetic = 0; return 0; }
    d->fd = opendir(name);
    if (!d->fd && errno == ENOENT && !strcmp(name, roots[root])) { d->synthetic = 3; return 0; }
    return d->fd ? 0 : -1;
}
const char *ftp_vfs_readdir(struct FtpVfsDir *d, struct FtpVfsDirEntry *e) {
    if (d->synthetic >= 0) return d->synthetic < root_count ? names[d->synthetic++] : NULL;
    while ((e->entry = readdir(d->fd))) {
        const char *n = e->entry->d_name;
        if (strcmp(n, ".") && strcmp(n, "..") && visible(n)) return n;
    }
    return NULL;
}
int ftp_vfs_closedir(struct FtpVfsDir *d) { int rc = d->fd ? closedir(d->fd) : 0; d->fd = NULL; d->synthetic = -1; return rc; }
int ftp_vfs_isdir_open(struct FtpVfsDir *d) { return d->fd != NULL || d->synthetic >= 0; }
int ftp_vfs_dirlstat(struct FtpVfsDir *d, const struct FtpVfsDirEntry *e, const char *p, struct stat *s) { (void)d; (void)e; return ftp_vfs_lstat(p,s); }
int ftp_vfs_mkdir(const char *p) { char n[IZ_MOD_FTP_PATH]; return mapping(p,n,true,true) < 0 ? -1 : mkdir(n,0777); }
int ftp_vfs_unlink(const char *p) { if(ips_only || writers_active()){errno=EBUSY;return -1;} char n[IZ_MOD_FTP_PATH]; return mapping(p,n,true,false) < 0 ? -1 : unlink(n); }
int ftp_vfs_rmdir(const char *p) { if(ips_only || writers_active()){errno=EBUSY;return -1;} char n[IZ_MOD_FTP_PATH]; return mapping(p,n,true,false) < 0 ? -1 : rmdir(n); }
int ftp_vfs_rename(const char *a, const char *b) {
    if(ips_only || writers_active()){errno=EBUSY;return -1;}
    char x[IZ_MOD_FTP_PATH], y[IZ_MOD_FTP_PATH];
    if (mapping(a,x,true,false) < 0 || mapping(b,y,true,true) < 0 || kind(y) != 0) { errno = EEXIST; return -1; }
    return rename(x,y);
}
int ftp_vfs_readlink(const char *p, char *b, size_t n) { (void)p; (void)b; (void)n; errno = ENOTSUP; return -1; }
const char *ftp_vfs_getpwuid(const struct stat *s) { (void)s; return "brerun"; }
const char *ftp_vfs_getgrgid(const struct stat *s) { (void)s; return "brerun"; }
