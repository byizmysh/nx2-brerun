/* Adjacent NSP/NSZ updates default to enabled. Source archives are never renamed. */
static bool update_config_path(const char *source, uint64_t member, char path[IZ_ARCHIVE_PATH_CAP]) {
    size_t base = 0;
    const IzArchiveKind kind = iz_archive_kind(source, &base);
    if (kind != IZ_ARCHIVE_NSP && kind != IZ_ARCHIVE_NSZ && kind != IZ_ARCHIVE_XCI) return false;
    if (member && (kind != IZ_ARCHIVE_XCI || member >> 56 != 1 || (member & 0xfff))) return false;
    const int n = member ? snprintf(path, IZ_ARCHIVE_PATH_CAP, "%.*s.%016llx.update.cfg", (int)base, source,
                                    (unsigned long long)member) :
                           snprintf(path, IZ_ARCHIVE_PATH_CAP, "%.*s.update.cfg", (int)base, source);
    return n > 0 && n < IZ_ARCHIVE_PATH_CAP;
}

// Records are comparisons against discovered files, never paths to open.
// Store only exceptions so newly added updates inherit the user's default.
typedef struct {
    bool default_on;
    unsigned count;
    char exceptions[IZ_UPDATE_LIMIT][IZ_ARCHIVE_PATH_CAP];
} UpdatePreferences;

static bool read_update_preferences(const char *source, uint64_t member, UpdatePreferences *prefs) {
    char path[IZ_ARCHIVE_PATH_CAP + 16];
    prefs->default_on = true;
    prefs->count = 0;
    if (!update_config_path(source, member, path)) return false;
    struct stat st;
    if (lstat(path, &st)) {
        if (errno != ENOENT) return false;
        strcat(path, ".previous");
        if (lstat(path, &st)) return errno == ENOENT;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 1 ||
        st.st_size > 80 + IZ_UPDATE_LIMIT * (IZ_ARCHIVE_PATH_CAP + 1)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char line[IZ_ARCHIVE_PATH_CAP + 1];
    bool ok = fgets(line, sizeof line, f) != NULL;
    const bool legacy = ok && !strcmp(line, "BreRun adjacent update v1\n");
    ok = ok && (legacy || !strcmp(line,"BreRun updates v2\n")) && fgets(line,sizeof line,f) &&
        (!strcmp(line,"Enabled: 1\n") || !strcmp(line,"Enabled: 0\n"));
    if (ok) prefs->default_on = line[9] == '1';
    if (ok && !legacy) {
        unsigned count;
        char tail;
        ok = fgets(line,sizeof line,f) && sscanf(line,"Exceptions: %3u%c",&count,&tail)==2 &&
            tail=='\n' && count<=IZ_UPDATE_LIMIT;
        while (ok && prefs->count < count) {
            if (!fgets(line,sizeof line,f)) { ok=false; break; }
            size_t n=strcspn(line,"\r\n");
            if (!n || line[n]!='\n') { ok=false; break; }
            line[n]=0;
            for (unsigned i=0; i<prefs->count; ++i)
                if (!strcasecmp(line,prefs->exceptions[i])) ok=false;
            strcpy(prefs->exceptions[prefs->count++],line);
        }
    }
    ok = ok && ftell(f)==st.st_size && !ferror(f);
    return !fclose(f) && ok;
}

static unsigned preference_index(const UpdatePreferences *prefs, const char *path) {
    for (unsigned i=0; i<prefs->count; ++i)
        if (!strcasecmp(path,prefs->exceptions[i])) return i;
    return prefs->count;
}

static bool write_update_preferences(const char *source, uint64_t member, const UpdatePreferences *prefs) {
    char path[IZ_ARCHIVE_PATH_CAP], temporary[IZ_ARCHIVE_PATH_CAP + 16], previous[sizeof temporary];
    if (!update_config_path(source, member, path)) return false;
    snprintf(temporary, sizeof temporary, "%s.tmp", path);
    snprintf(previous, sizeof previous, "%s.previous", path);
    struct stat st;
    const int status = lstat(path, &st);
    if ((!status && !S_ISREG(st.st_mode)) || (status && errno != ENOENT)) return false;
    const bool active = !status;
    if (!lstat(temporary, &st)) {
        if (!S_ISREG(st.st_mode) || unlink(temporary)) return false;
    } else if (errno != ENOENT) return false;
    const int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); unlink(temporary); return false; }
    bool ok = fprintf(f,"BreRun updates v2\nEnabled: %d\nExceptions: %u\n",
                      prefs->default_on ? 1 : 0,prefs->count) > 0;
    for (unsigned i=0; ok && i<prefs->count; ++i)
        ok = !strpbrk(prefs->exceptions[i],"\r\n") && fprintf(f,"%s\n",prefs->exceptions[i]) > 0;
    ok = ok && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(previous) || errno == ENOENT) && !rename(path, previous);
        ok = moved;
    }
    if (ok) ok = !rename(temporary, path);
    if (!ok && moved && lstat(path, &st) && errno == ENOENT) rename(previous, path);
    unlink(ok ? previous : temporary);
    return ok;
}

// Preserve all other revisions. Leave the compressed version of the
// converted patch off so turning its NSP off really disables that update.
bool iz_archive_copy_update_settings(const char *from,const char *to,const char *old_patch,const char *new_patch) {
    return iz_archive_copy_update_settings_for(0,from,to,old_patch,new_patch);
}

bool iz_archive_copy_update_settings_for(uint64_t member,const char *from,const char *to,const char *old_patch,const char *new_patch) {
    char path[IZ_ARCHIVE_PATH_CAP];
    struct stat st;
    if (strcmp(from,to) && (!update_config_path(to,member,path) || !lstat(path,&st) || errno!=ENOENT)) return false;
    UpdatePreferences *prefs=malloc(sizeof *prefs);
    if (!prefs) return false;
    bool ok=read_update_preferences(from,member,prefs);
    if (ok && *old_patch && strcmp(old_patch,new_patch)) {
        const char *selected=prefs->default_on ? new_patch : old_patch;
        const char *other=prefs->default_on ? old_patch : new_patch;
        unsigned i=preference_index(prefs,selected);
        if (i<prefs->count) {
            --prefs->count;
            if (i<prefs->count) strcpy(prefs->exceptions[i],prefs->exceptions[prefs->count]);
        }
        if (preference_index(prefs,other)==prefs->count) {
            if (prefs->count==IZ_UPDATE_LIMIT) ok=false;
            else strcpy(prefs->exceptions[prefs->count++],other);
        }
    }
    if (ok && (!prefs->default_on || prefs->count)) ok=write_update_preferences(to,member,prefs);
    free(prefs);
    return ok;
}

bool iz_archive_set_updates_enabled(const char *source, bool enabled) {
    UpdatePreferences *prefs=calloc(1,sizeof *prefs);
    if (!prefs) return false;
    prefs->default_on=enabled;
    bool ok=write_update_preferences(source,0,prefs);
    free(prefs);
    return ok;
}

// A revision may have both a converted NSP and its source NSZ. A single
// preferences transaction prevents a disabled revision falling back to its twin.
bool iz_archive_toggle_group(const char *source,const IzUpdateList *list,uint64_t mask,bool only) {
    if (!mask || list->count>64 || (list->count<64 && mask>>list->count)) return false;
    UpdatePreferences *prefs=malloc(sizeof *prefs);
    if (!prefs) return false;
    bool ok=read_update_preferences(source,list->member,prefs), any=false;
    const char *selected=NULL;
    for (unsigned i=0;ok && i<list->count;++i) {
        if (!(mask & (UINT64_C(1)<<i))) continue;
        const IzUpdateRow *row=list->rows+i;
        unsigned j=preference_index(prefs,row->path);
        if ((prefs->default_on != (j<prefs->count))!=row->enabled) ok=false;
        if (!selected || (row->enabled && !any)) selected=row->path;
        any |= row->enabled;
    }
    if (ok && only) {
        prefs->default_on=false;
        prefs->count=1;
        strcpy(prefs->exceptions[0],selected);
    } else for (unsigned i=0;ok && i<list->count;++i) {
        if (!(mask & (UINT64_C(1)<<i))) continue;
        const IzUpdateRow *row=list->rows+i;
        const bool enable=!any && row->path==selected;
        if (row->enabled==enable) continue;
        unsigned j=preference_index(prefs,row->path);
        if (j<prefs->count) {
            --prefs->count;
            if (j<prefs->count) strcpy(prefs->exceptions[j],prefs->exceptions[prefs->count]);
        } else if (prefs->count==IZ_UPDATE_LIMIT) ok=false;
        else strcpy(prefs->exceptions[prefs->count++],row->path);
    }
    ok=ok && write_update_preferences(source,list->member,prefs);
    free(prefs);
    return ok;
}

bool iz_archive_toggle_update(const char *source,const IzUpdateList *list,unsigned row,bool only) {
    return row<64 && iz_archive_toggle_group(source,list,UINT64_C(1)<<row,only);
}
