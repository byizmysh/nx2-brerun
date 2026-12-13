// Filesystem double for the large donor return. Every successful commit is
// an interruption point. The Python driver resumes only committed trees.
typedef FILE *FsFile;
typedef DIR *FsDir;
typedef struct { char name[FS_MAX_PATH]; unsigned type; } FsDirectoryEntry;
typedef struct { s64 journal_size; } FsSaveDataExtraData;
static unsigned commits, requests, stop_at, fail_at;
static u64 capacity, dirty;
static bool corrupt, refuse_publish, refuse_commit;

static Result fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(FsSaveDataExtraData *out, size_t size,
                                                               FsSaveDataSpaceId space, u64 id) {
    assert(space == FsSaveDataSpaceId_User && size == sizeof *out && id);
    out->journal_size = capacity;
    return 0;
}
static const char *local(const char *path) {
    assert(*path == '/' && !strstr(path, ".."));
    static char slots[2][FS_MAX_PATH+16];
    static unsigned i;
    char *result = slots[i++ % 2];
    assert(snprintf(result, sizeof slots[0], "tree%s", path) < (int)sizeof slots[0]);
    return result;
}
static Result fsFsOpenDirectory(FsFileSystem *fs, const char *path, unsigned mode, FsDir *dir) {
    (void)fs;
    assert(mode == (FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles));
    *dir = opendir(local(path));
    return !*dir;
}
static Result fsDirRead(FsDir *dir, s64 *count, s64 max, FsDirectoryEntry *entries) {
    *count = 0;
    while (*count < max) {
        struct dirent *e = readdir(*dir);
        if (!e) break;
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        entries[*count].type = e->d_type == DT_DIR ? FsDirEntryType_Dir : FsDirEntryType_File;
        strcpy(entries[(*count)++].name,e->d_name);
    }
    return 0;
}
static Result fsDirGetEntryCount(FsDir *dir, s64 *count) {
    *count = 0;
    struct dirent *entry;
    while ((entry = readdir(*dir))) *count += strcmp(entry->d_name,".") && strcmp(entry->d_name,"..");
    rewinddir(*dir);
    return 0;
}
static void fsDirClose(FsDir *dir) { assert(!closedir(*dir)); }
static Result fsFsCleanDirectoryRecursively(FsFileSystem *fs, const char *path) {
    FsDir dir;
    s64 count;
    assert(!fsFsOpenDirectory(fs,path,3,&dir));
    assert(!fsDirGetEntryCount(&dir,&count) && count == 0);
    fsDirClose(&dir);
    return 0;
}
static Result fsFsCreateDirectory(FsFileSystem *fs, const char *path) {
    (void)fs;
    return mkdir(local(path),0700) != 0;
}
static Result fsFsDeleteDirectory(FsFileSystem *fs, const char *path) {
    (void)fs;
    assert(!strcmp(path,"/.brerun-return"));
    return rmdir(local(path)) != 0;
}
static Result fsFsRenameFile(FsFileSystem *fs, const char *from, const char *to) {
    (void)fs;
    if (refuse_publish) return 0x777;
    assert(access(local(to),F_OK) != 0);
    const char *src = local(from);
    return rename(src,local(to)) != 0;
}
#define fsFsRenameDirectory fsFsRenameFile
static Result fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, unsigned flags) {
    (void)fs;
    assert(size>=0 && !flags);
    FILE *f = fopen(local(path),"wbx");
    return !f || fclose(f);
}
static Result fsFsOpenFile(FsFileSystem *fs, const char *path, unsigned mode, FsFile *file) {
    (void)fs;
    *file = fopen(local(path),mode == FsOpenMode_Write ? "r+b" : "rb");
    return !*file;
}
static Result fsFileGetSize(FsFile *file, s64 *size) {
    struct stat s;
    if (fstat(fileno(*file), &s)) return 1;
    *size = s.st_size;
    return 0;
}
static Result fsFileRead(FsFile *file, s64 at, void *bytes, u64 count, unsigned flags, u64 *read) {
    assert(flags == FsReadOption_None && !fseeko(*file, at, SEEK_SET));
    *read = fread(bytes, 1, count, *file);
    return ferror(*file);
}
static Result fsFileWrite(FsFile *file, s64 at, const void *bytes, size_t n, unsigned flags) {
    assert(flags == FsWriteOption_None && ftello(*file) == at);
    if (++requests == fail_at) return 0x1234;
    if (dirty+n > capacity) return 0x5555;
    dirty += n;
    if (fwrite(bytes,1,n,*file) != n) return 1;
    if (corrupt && requests == 1) assert(!fseeko(*file,0,SEEK_SET) && fputc(0x56,*file) >= 0 && !fseeko(*file,0,SEEK_END));
    return 0;
}
static void fsFileClose(FsFile *file) { assert(!fclose(*file)); *file = NULL; }
static Result fsFsCommit(FsFileSystem *fs) {
    (void)fs;
    if (refuse_commit) return 0x6666;
    printf("COMMIT %u %llu bytes %u writes\n", ++commits, (unsigned long long)dirty, requests);
    fflush(stdout);
    if (commits == stop_at) _exit(81);
    dirty = 0;
    return 0;
}
