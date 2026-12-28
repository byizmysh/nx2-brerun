// SPDX-License-Identifier: GPL-2.0-only
// Workers share one fixed set of roots per session. A settings change is
// staged separately so a scan or donor recovery cannot change roots midway.
enum { EXTRA_INDEX = sizeof iz_library_roots / sizeof *iz_library_roots - 2,
       EXTRA_PATH = 224 };
static char extra_active[EXTRA_PATH], extra_choice[EXTRA_PATH];
static bool extra_missing;

const char *br_library_extra_root(void) { return extra_choice; }
bool br_library_extra_missing(void) { return extra_missing; }

static bool extra_under(const char *path, const char *ancestor) {
    const size_t n = strlen(ancestor);
    return !strncasecmp(path, ancestor, n) && (!path[n] || path[n] == '/');
}

static const char *validate_extra(const char *relative) {
    if (!*relative || strlen(relative) >= EXTRA_PATH)
        return "Select a shorter folder path on microSD.";
    for (size_t i = 0; i < EXTRA_INDEX; ++i)
        if (extra_under(relative, iz_library_roots[i]) || extra_under(iz_library_roots[i], relative))
            return "This folder overlaps a built-in library location.";
    static const char *const reserved[] = {
        "Nintendo", "Nintendo Switch 2", "emuMMC", "atmosphere", "kaihen", "iz2s", "switch",
        "nx2-brerun", "nx2-brerun-test", "config", "bootloader"
    };
    for (size_t i = 0; i < sizeof reserved / sizeof *reserved; ++i)
        if (extra_under(relative,reserved[i])) return "Choose a folder outside system and application data.";

    char folder[EXTRA_PATH + 6] = "sdmc:/";
    size_t used = 6;
    for (const char *p = relative; ; ) {
        const size_t n = strcspn(p, "/");
        if (!n || p[0] == '.' || p[n-1] == '.' || p[n-1] == ' ' || strcspn(p,"\\:*?\"<>|") < n)
            return "Invalid folder name.";
        for (size_t i = 0; i < n; ++i)
            if ((unsigned char)p[i] < 32 || p[i] == 127) return "Invalid folder name.";
        memcpy(folder + used, p, n);
        folder[used+n] = 0;
        const char *leaf = folder + used;
        const char pending[] = ".brerun-pending";
        if (!strcasecmp(leaf, "saves") || !strcasecmp(leaf, "backups") || !strcasecmp(leaf, "mods") ||
            !strcasecmp(leaf, "exefs") || !strcasecmp(leaf, "romfs") || !strcasecmp(leaf, "romfs.bin") ||
            iz_library_switch1_import_dir(leaf) ||
            (n >= sizeof pending-1 && !strcasecmp(leaf+n-(sizeof pending-1),pending)))
            return "Choose a game library outside saves, backups, mods and prepared files.";
        struct stat st;
        if (lstat(folder, &st) || !S_ISDIR(st.st_mode)) return "The selected folder is not available on microSD.";
        if (!p[n]) break;
        used += n;
        folder[used++] = '/';
        p += n+1;
    }
    return NULL;
}

static bool extra_paths(const char *self, char path[768], char previous[800]) {
    if (self && strncmp(self,"sdmc:/",6)) self = NULL;
    if (!iz_app_data_path(self, "library-folder.cfg", path, 768)) return false;
    snprintf(previous,800,"%s.previous",path);
    return true;
}

bool br_library_extra_load(const char *self) {
    iz_library_roots[EXTRA_INDEX] = NULL;
    extra_active[0] = extra_choice[0] = 0;
    extra_missing = true;
    char path[768], previous[800], bytes[EXTRA_PATH + 6];
    if (!extra_paths(self,path,previous)) return false;
    const char *source = path;
    struct stat st;
    if (lstat(source,&st)) {
        if (errno != ENOENT) return false;
        source = previous;
        if (lstat(source,&st)) {
            extra_missing = errno != ENOENT;
            return !extra_missing;
        }
    }
    if (!S_ISREG(st.st_mode)) return false;
    FILE *f = fopen(source,"rb");
    if (!f) return false;
    const size_t n = fread(bytes,1,sizeof bytes,f);
    bool ok = !ferror(f) && feof(f);
    if (fclose(f) || !ok || n < 6 || n >= sizeof bytes || memcmp(bytes,"BRF1\n",5) ||
        bytes[n-1] != '\n' || memchr(bytes,0,n) || memchr(bytes+5,'\n',n-6)) return false;
    bytes[n-1] = 0;
    if (n > 6) {
        memcpy(extra_choice,bytes+5,n-5);
        if (validate_extra(extra_choice)) return false;
        strcpy(extra_active,extra_choice);
        iz_library_roots[EXTRA_INDEX] = extra_active;
    }
    extra_missing = false;
    return true;
}

const char *br_library_extra_check(const char *path) {
    if (!path) return "Select a folder on microSD.";
    if (!strncmp(path,"sdmc:/",6)) {
        path += 6;
        if (!*path) return "Select a folder below the microSD root.";
    }
    return *path ? validate_extra(path) : NULL;
}

const char *br_library_extra_save(const char *self, const char *path) {
    const char *error=br_library_extra_check(path);
    if (error) return error;
    if (!strncmp(path,"sdmc:/",6)) path+=6;
    const char *failed = "Could not save the library folder. Check microSD and try again.";
    if (self && strncmp(self,"sdmc:/",6)) self = NULL;
    char config[768], previous[800], tmp[800];
    if (!iz_app_data_prepare(self) || !extra_paths(self,config,previous)) return failed;
    snprintf(tmp,sizeof tmp,"%s.tmp",config);
    struct stat st;
    const bool active = !lstat(config,&st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return failed;
    if (!lstat(previous,&st) ? !S_ISREG(st.st_mode) : errno != ENOENT) return failed;
    if (!lstat(tmp,&st) ? !S_ISREG(st.st_mode) : errno != ENOENT) return failed;
    FILE *f = fopen(tmp,"wb");
    if (!f) return failed;
    bool ok = fprintf(f,"BRF1\n%s\n",path) == (int)strlen(path)+6 && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    if (!iz_finish_config(config,previous,tmp,active,ok)) return failed;
    memmove(extra_choice,path,strlen(path)+1);
    extra_missing = false;
    return NULL;
}
