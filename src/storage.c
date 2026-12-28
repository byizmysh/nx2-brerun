#include "install_layout.h"
#include "storage.h"
#include "duplicate_compare.h"
#include "layered/bridge.h"
#include "nup_parts.h"
#include "save_history.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

typedef struct { bool (*stop)(void *); void *context; } StorageWatch;
static bool stopping(const StorageWatch *w) {
    return w->stop && w->stop(w->context);
}

static bool storage_path(char out[512], const char *root, const char *leaf) {
    if (!root || !*root || !leaf || !*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, "/\\:"))
        return false;
    const int n = snprintf(out, 512, "%s/%s", root, leaf);
    return n > 0 && n < 512;
}

static bool storage_tree(const StorageWatch *watch, const char *path, unsigned left, IzStorageUsage *usage, bool optional) {
    if (stopping(watch)) return false;
    struct stat st;
    if (lstat(path, &st)) return optional && errno == ENOENT;
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || (uint64_t)st.st_size > UINT64_MAX - usage->bytes || usage->files == UINT64_MAX) return false;
        usage->bytes += st.st_size;
        ++usage->files;
        return true;
    }
    if (!left || !S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool ok = true;
    for (;;) {
        if (stopping(watch)) { closedir(dir); return false; }
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) ok = false; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char child[512];
        if (!storage_path(child, path, entry->d_name) || !storage_tree(watch, child, left - 1, usage, false)) ok = false;
    }
    return !closedir(dir) && ok;
}

static void add_usage(const StorageWatch *watch, IzStorageUsage *usage, const char *root, const char *leaf) {
    char path[512];
    if (!storage_path(path, root, leaf) || !storage_tree(watch, path, 64, usage, true)) usage->incomplete = true;
}

static void source_usage(const StorageWatch *watch, const char *source, IzStorageUsage *usage) {
    if (!source || !*source) { usage->incomplete = true; return; }
    NupPartName layout;
    if (!nup_part_start(source, &layout)) {
        usage->incomplete = !storage_tree(watch, source, 64, usage, false);
        return;
    }
    bool gap = false;
    unsigned parts = layout.limit - layout.first;
    if (parts > NUP_PART_LIMIT) parts = NUP_PART_LIMIT;
    for (unsigned i = 0; i < parts; ++i) {
        if (stopping(watch)) { usage->incomplete = true; return; }
        char part[512];
        struct stat st;
        if (!nup_part_path(source, &layout, i, part, sizeof part)) { usage->incomplete = true; break; }
        if (lstat(part, &st)) {
            if (errno != ENOENT || !i) usage->incomplete = true;
            gap = true;
            continue;
        }
        if (gap || !S_ISREG(st.st_mode)) usage->incomplete = true;
        if (!storage_tree(watch, part, 64, usage, false)) usage->incomplete = true;
    }
}

// A game opened from its prepared folder is already in Selected game files.
// Match the same path on FAT, including a possible trailing separator.
static bool storage_same_path(const char *path, const char *other) {
    if (!other || !*other) return false;
    size_t len = strlen(path), n = strlen(other);
    while (len && path[len - 1] == '/') --len;
    while (n && other[n - 1] == '/') --n;
    return len == n && !strncasecmp(path, other, n);
}

static bool storage_copy_name(const char *name, const char *id, bool switch1) {
    if (strncasecmp(name, id, 16)) return false;
    if (!switch1 && !name[16]) return true;
    const size_t digits = switch1 ? 16 : 64;
    return name[16] == '-' && strlen(name + 17) == digits &&
           strspn(name + 17, "0123456789abcdefABCDEF") == digits;
}

static void prepared_sizes(const StorageWatch *watch, const char *id, bool switch1, const char *source,
                           const char *imported, IzStorageUsage *usage) {
    const char *root = switch1 ? IZ_SWITCH_STAGE_ROOT : IZ_SHARED_DATA "/games";
    if (stopping(watch)) { usage->incomplete = true; return; }
    DIR *dir = opendir(root);
    if (!dir) { if (errno != ENOENT) usage->incomplete = true; return; }
    for (;;) {
        if (stopping(watch)) { usage->incomplete = true; break; }
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) usage->incomplete = true; break; }
        if (!storage_copy_name(entry->d_name, id, switch1)) continue;
        char path[512];
        struct stat st;
        if (!storage_path(path, root, entry->d_name) || lstat(path, &st) || !S_ISDIR(st.st_mode)) {
            usage->incomplete = true;
            continue;
        }
        if (storage_same_path(path, source) || storage_same_path(path, imported)) continue;
        if (!storage_tree(watch, path, 64, usage, false)) usage->incomplete = true;
    }
    if (closedir(dir)) usage->incomplete = true;
}

void iz_storage_measure(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report, bool (*stop)(void *), void *context) {
    const StorageWatch control = {stop, context}, *watch = &control;
    *report = (IzStorageReport){0};
    struct statvfs space;
    if (!statvfs("sdmc:/", &space)) {
        uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
        if (block && space.f_bavail <= UINT64_MAX / block) {
            report->available = space.f_bavail * block;
            report->free_known = true;
        }
    }
    char id[17], roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    snprintf(id, sizeof id, "%016llx", (unsigned long long)(title & ~UINT64_C(0xfff)));
    source_usage(watch, source, &report->groups[IZ_STORAGE_SOURCE]);
    if (imported && *imported && !storage_same_path(imported, source))
        report->groups[IZ_STORAGE_IMPORT].incomplete = !storage_tree(watch, imported, 64, &report->groups[IZ_STORAGE_IMPORT], false);
    prepared_sizes(watch, id, switch1, source, imported, &report->groups[IZ_STORAGE_PREPARED]);
    add_usage(watch, &report->groups[IZ_STORAGE_EXPORTS], "sdmc:/BreRun/exports", id);
    if (stopping(watch) || !iz_save_history_roots(self, title, switch1, roots, &count)) {
        for (size_t j = IZ_STORAGE_MODS; j <= IZ_STORAGE_BACKUPS; ++j) report->groups[j].incomplete = true;
        report->groups[IZ_STORAGE_CACHE].incomplete = true;
        return;
    }
    for (size_t r = 0; r < count; ++r) {
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "mods");
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "downloads");
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "romfs");
        add_usage(watch, &report->groups[IZ_STORAGE_CACHE], roots[r], "cache");
        add_usage(watch, &report->groups[IZ_STORAGE_LIVE], roots[r], "saves");
        add_usage(watch, &report->groups[IZ_STORAGE_BACKUPS], roots[r], "backups");
    }
}

void iz_storage_inspect(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report) {
    iz_storage_measure(self, title, switch1, source, imported, report, NULL, NULL);
}

// One explicit, read-only review. Never walk arbitrary subfolders in Games,
// claim an interrupted import, or add staging bytes to reclaimable space.
static bool storage_resume_name(const char *name) {
    const char prefix[]=".brerun-resume-";
    const char *hex="0123456789ABCDEFabcdef";
    if (strncmp(name,prefix,sizeof prefix-1)) return false;
    const char *p=name+sizeof prefix-1;
    if (strspn(p,hex)!=8 || p[8]!='-') return false;
    p+=9;
    size_t digits=strspn(p,"0123456789");
    return digits && digits<=20 && p[digits]=='-' &&
        strlen(p+digits+1)==24 && strspn(p+digits+1,hex)==24;
}

static void storage_append_jobs(BrFileReview *list,bool (*stop)(void *),void *context) {
    const StorageWatch watch={stop,context};
    const char root[]="sdmc:/Games";
    const char pending[]=".brerun-pending";
    if (stopping(&watch)) { list->incomplete=true; return; }
    struct stat st;
    if (lstat(root,&st)) { if (errno!=ENOENT) list->incomplete=true; return; }
    if (!S_ISDIR(st.st_mode)) { list->incomplete=true; return; }
    DIR *dir=opendir(root);
    if (!dir) { list->incomplete=true; return; }
    for (;;) {
        if (stopping(&watch)) { list->incomplete=true; break; }
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) { if (errno) list->incomplete=true; break; }
        const char *leaf=e->d_name;
        const size_t n=strlen(leaf);
        bool transfer=storage_resume_name(leaf);
        if (!transfer && (n<sizeof pending || strcasecmp(leaf+n-(sizeof pending-1),pending))) continue;
        if (list->count>=BR_FILE_LIMIT) { list->incomplete=true; break; }
        BrStorageItem *r=&list->rows[list->count];
        if (!storage_path(r->path,root,leaf) || lstat(r->path,&st) ||
            !(S_ISDIR(st.st_mode) || (!transfer && S_ISREG(st.st_mode)))) {
            list->incomplete=true;
            continue;
        }
        IzStorageUsage usage={0};
        r->modified=st.st_mtime;
        r->kind=transfer ? BR_SOURCE_TRANSFER : BR_SOURCE_PENDING;
        r->incomplete=!storage_tree(&watch,r->path,3,&usage,false);
        r->bytes=usage.bytes;
        ++list->count;
    }
    if (closedir(dir)) list->incomplete=true;
}

void iz_storage_inspect_inbox(BrFileReview *list,bool (*stop)(void *),void *context) {
    if (!list) return;
    if (list->archive_count>list->count || list->count>BR_FILE_LIMIT || (stop && stop(context))) {
        list->incomplete=true;
        return;
    }
    // Rescan only the pending jobs. Keep the indexed rows and restore selection
    // by path, including when the filesystem returns entries in another order.
    char selected[512]={0};
    if (list->cursor<list->count)
        memcpy(selected,list->rows[br_review_index(list,list->cursor)].path,sizeof selected);
    list->first_pick=list->second_pick=0;
    list->pair=BR_PAIR_NONE;
    for (unsigned i=0;i<list->archive_count;i++) {
        if (stop && stop(context)) { list->incomplete=true; return; }
        BrStorageItem *r=&list->rows[i];
        struct stat st;
        char file[512];
        int n=snprintf(file,sizeof file,"sdmc:/%s",r->path);
        r->modified=n>0 && (size_t)n<sizeof file && !lstat(file,&st) && S_ISREG(st.st_mode) ? st.st_mtime : 0;
    }
    list->count=list->archive_count;
    list->incomplete=list->index_incomplete;
    memset(list->rows+list->count,0,(BR_FILE_LIMIT-list->count)*sizeof list->rows[0]);
    storage_append_jobs(list,stop,context);
    list->cursor=0;
    br_files_sort(list,list->sort);
    for (unsigned i=0; i<list->count; ++i) {
        if (!strncmp(selected,list->rows[br_review_index(list,i)].path,sizeof selected)) {
            list->cursor=i;
            break;
        }
    }
}

// Sort only the display projection, preserving ownership of catalog vs pending
// rows and the highlighted path across a rescan.
static int br_file_order(const BrStorageItem *a,const BrStorageItem *b,unsigned mode) {
    if (mode==BR_FILES_SIZE && a->bytes!=b->bytes) return a->bytes>b->bytes ? -1:1;
    if (mode==BR_FILES_DATE && a->modified!=b->modified) return a->modified>b->modified ? -1:1;
    const char *x=strrchr(a->path,'/'),*y=strrchr(b->path,'/');
    int order=strcasecmp(x?x+1:a->path,y?y+1:b->path);
    return order ? order : strcasecmp(a->path,b->path);
}
void br_files_sort(BrFileReview *list,unsigned sort) {
    if (!list || list->count>BR_FILE_LIMIT || sort>=BR_FILES_SORTS) return;
    unsigned keep=list->cursor<list->count ? br_review_index(list,list->cursor) : 0;
    list->sort=sort;
    for (unsigned i=0;i<list->count;i++) {
        unsigned j=i;
        while (sort && j && br_file_order(list->rows+i,list->rows+list->order[j-1],sort)<0) {
            list->order[j]=list->order[j-1];
            --j;
        }
        list->order[j]=i;
    }
    list->cursor=0;
    while (list->cursor<list->count && list->order[list->cursor]!=keep) list->cursor++;
    if (list->cursor==list->count) list->cursor=0;
}

void br_files_compare(BrFileReview *list,bool (*stop)(void *),void *context) {
    list->pair=BR_PAIR_OTHER;
    if (!stop || !list->first_pick || !list->second_pick || list->first_pick==list->second_pick ||
        list->first_pick>list->archive_count || list->second_pick>list->archive_count ||
        list->archive_count>list->count || list->count>BR_FILE_LIMIT) return;
    const BrStorageItem *a=list->rows+list->first_pick-1,*b=list->rows+list->second_pick-1;
    if (a->kind!=b->kind || a->shared || b->shared || a->split || b->split ||
        a->incomplete || b->incomplete || !a->bytes || a->bytes!=b->bytes) return;
    char left[512],right[512];
    int n=snprintf(left,sizeof left,"sdmc:/%s",a->path);
    int m=snprintf(right,sizeof right,"sdmc:/%s",b->path);
    if (n>0 && m>0 && (size_t)n<sizeof left && (size_t)m<sizeof right &&
        br_review_match(left,right,a->bytes,stop,NULL,context)) list->pair=BR_PAIR_MATCH;
}

void br_files_usage(const BrFileReview *list,IzStorageReport *storage,const char *source,
                    bool (*stop)(void *),void *context) {
    StorageWatch watch={stop,context};
    if (!list || list->incomplete || list->archive_count>list->count || list->count>BR_FILE_LIMIT)
        storage->groups[IZ_STORAGE_UPDATES].incomplete=storage->groups[IZ_STORAGE_DLC].incomplete=true;
    if (!list || list->archive_count>list->count || list->count>BR_FILE_LIMIT) return;
    for (unsigned i=0;i<list->archive_count;i++) {
        const BrStorageItem *r=&list->rows[i];
        if (r->kind!=BR_SOURCE_UPDATE && r->kind!=BR_SOURCE_DLC) continue;
        IzStorageUsage *group=&storage->groups[r->kind==BR_SOURCE_DLC?IZ_STORAGE_DLC:IZ_STORAGE_UPDATES];
        char path[512];
        int n=snprintf(path,sizeof path,"sdmc:/%s",r->path);
        if (n<=0 || (size_t)n>=sizeof path || stopping(&watch)) { group->incomplete=true; continue; }
        if (storage_same_path(path,source)) continue;
        if (r->shared) { group->incomplete=true; continue; }
        IzStorageUsage extra={0};
        source_usage(&watch,path,&extra);
        if (extra.bytes<=UINT64_MAX-group->bytes && extra.files<=UINT64_MAX-group->files) {
            group->bytes+=extra.bytes;
            group->files+=extra.files;
        } else group->incomplete=true;
        if (extra.incomplete || r->incomplete || extra.bytes!=r->bytes) group->incomplete=true;
    }
}
