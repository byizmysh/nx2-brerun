// Named attachments have first priority. A tagged revision is a sorting hint
// only. The package importer validates the actual game ID and revision.
static uint32_t revision_hint(const char *path) {
    const char *leaf=strrchr(path,'/');
    for (const char *p=leaf ? leaf+1 : path; (p=strchr(p,'[')); ++p) {
        if (p[1]!='v' && p[1]!='V') continue;
        size_t n=strspn(p+2,"0123456789");
        if (!n || n>10 || p[n+2]!=']') continue;
        uint64_t value=strtoull(p+2,NULL,10);
        if (value<=UINT32_MAX) return (uint32_t)value;
    }
    return 0;
}

static int update_order(const void *a,const void *b) {
    const IzUpdateRow *x=a, *y=b;
    if (x->incomplete!=y->incomplete) return x->incomplete ? 1 : -1;
    if (x->priority!=y->priority) return x->priority>y->priority ? -1 : 1;
    if (x->revision_hint!=y->revision_hint) return x->revision_hint>y->revision_hint ? -1 : 1;
    return strcasecmp(x->path,y->path);
}

static bool add_update(IzUpdateList *list, const char *path, unsigned priority, bool incomplete) {
    if (strpbrk(path,"\r\n")) return false;
    for (unsigned i=0;i<list->count;++i)
        if (!strcasecmp(list->rows[i].path,path)) return true;
    if (list->count==IZ_UPDATE_LIMIT) { errno=EOVERFLOW; return false; }
    IzUpdateRow *row=&list->rows[list->count++];
    strcpy(row->path,path);
    row->incomplete=incomplete;
    row->priority=priority;
    row->revision_hint=revision_hint(path);
    return true;
}

static bool tagged_updates(IzUpdateList *list, const char *directory, uint64_t id) {
    DIR *dir=opendir(directory);
    if (!dir) return errno==ENOENT || errno==ENOTDIR;
    bool ok=true;
    while (ok) {
        errno=0;
        const struct dirent *entry=readdir(dir);
        if (!entry) { ok=!errno; break; }
        const char *name=entry->d_name;
        size_t length;
        IzArchiveKind kind=iz_archive_kind(name,&length);
        if (*name=='.' || (kind!=IZ_ARCHIVE_NSZ && kind!=IZ_ARCHIVE_NSP) ||
            iz_archive_title_tag(name)!=id || strpbrk(name,":\\/\r\n")) continue;
        char full[IZ_ARCHIVE_PATH_CAP], path[IZ_ARCHIVE_PATH_CAP];
        int n=snprintf(full,sizeof full,"%s/%.*s",directory,(int)length,name);
        if (n<0 || (size_t)n>=sizeof full) { ok=false; break; }
        bool known=false;
        for (unsigned i=0;i<list->count;++i) {
            size_t base;
            if (iz_archive_kind(list->rows[i].path,&base) && base==(size_t)n &&
                !strncasecmp(full,list->rows[i].path,base)) { known=true; break; }
        }
        if (known) continue;
        int result=iz_archive_find(full,path);
        if (result<0 && errno==EINVAL) ok=add_update(list,full,0,true);
        else ok=result==1 && add_update(list,path,0,false);
    }
    return !closedir(dir) && ok;
}

static bool package_updates(IzUpdateList *list, const char *root,const char *leaf,uint64_t id) {
    char dir[IZ_ARCHIVE_PATH_CAP];
    int n=snprintf(dir,sizeof dir,"%s/.packages",root);
    if (n<0 || (size_t)n>=sizeof dir) return true;
    if (!tagged_updates(list,dir,id)) return false;
    size_t length=strcspn(leaf,"[");
    while (length && leaf[length-1]==' ') --length;
    if (!length || *leaf=='.' || length+(size_t)n+2>sizeof dir ||
        memchr(leaf,':',length) || memchr(leaf,'\\',length)) return true;
    dir[n]='/';
    memcpy(dir+n+1,leaf,length);
    dir[n+1+length]=0;
    return tagged_updates(list,dir,id);
}

static bool discover_updates(const char *source, IzUpdateList *list) {
    size_t logical;
    const IzArchiveKind kind=iz_archive_kind(source,&logical);
    if (!kind || logical>=IZ_ARCHIVE_PATH_CAP) return false;
    // A bare .update.nsp beside a collection does not identify a game.
    for (unsigned i=0; !list->member && i<2; ++i) {
        const char *suffix=((kind==IZ_ARCHIVE_NSZ) != (i!=0)) ? ".update.nsz" : ".update.nsp";
        char path[IZ_ARCHIVE_PATH_CAP];
        const int found=archive_find_update_suffix(source,suffix,path);
        if (found<0) {
            if (errno!=EINVAL || logical+strlen(suffix)>=sizeof path) return false;
            memcpy(path,source,logical);
            strcpy(path+logical,suffix);
        }
        if (found && !add_update(list,path,2-i,found<0)) return false;
    }
    const char *slash=strrchr(source,'/');
    const char *leaf=slash ? slash+1 : source;
    const uint64_t title=list->member ? list->member : iz_archive_title_tag(leaf);
    if (title>>56!=1 || (title & 0xfff)) return true;
    size_t base=logical-(size_t)(leaf-source);
    size_t length=slash ? (size_t)(slash-source) : 0;
    if (slash && leaf[base]) {
        const char *parent=slash;
        while (parent>source && parent[-1]!='/') --parent;
        if ((size_t)(slash-parent)==base && !strncasecmp(parent,leaf,base))
            length=parent>source ? (size_t)(parent-source-1) : 0;
    }
    char root[IZ_ARCHIVE_PATH_CAP];
    if (!length) strcpy(root,slash==source ? "/" : ".");
    else { memcpy(root,source,length); root[length]=0; }
    static const char shared[]="sdmc:/Games/Switch1";
    const uint64_t patch=title|0x800;
    return tagged_updates(list,root,patch) && package_updates(list,root,leaf,patch) &&
        (strncmp(source,"sdmc:/",6) || !strcasecmp(root,shared) || package_updates(list,shared,leaf,patch));
}

bool iz_archive_updates(const char *source,IzUpdateList *list) {
    return iz_archive_updates_for(source,0,list);
}

bool iz_archive_updates_for(const char *source,uint64_t member,IzUpdateList *list) {
    list->member=member;
    list->count=list->active=0;
    UpdatePreferences *prefs=malloc(sizeof *prefs);
    if (!prefs) return false;
    bool ok=read_update_preferences(source,member,prefs) && discover_updates(source,list);
    if (ok) {
        list->default_on=prefs->default_on;
        qsort(list->rows,list->count,sizeof list->rows[0],update_order);
        for (unsigned i=0;i<list->count;++i) {
            IzUpdateRow *row=&list->rows[i];
            row->enabled=prefs->default_on != (preference_index(prefs,row->path)<prefs->count);
            if (row->enabled && !list->active) list->active=i+1;
        }
    } else list->count=0;
    free(prefs);
    return ok;
}

bool iz_archive_updates_enabled(const char *source,bool *enabled) {
    *enabled=true;
    if (!iz_archive_kind(source,NULL)) return true;
    IzUpdateList *list=malloc(sizeof *list);
    if (!list) return false;
    bool ok=iz_archive_updates(source,list);
    if (ok) *enabled=list->count ? list->active!=0 : list->default_on;
    free(list);
    return ok;
}

int iz_archive_resolve_for(const char *source,uint64_t member,char path[IZ_ARCHIVE_PATH_CAP],bool inspect,bool *enabled) {
    if (enabled) *enabled=false;
    *path=0;
    IzUpdateList *list=malloc(sizeof *list);
    if (!list) return -1;
    int result=0;
    if (!iz_archive_updates_for(source,member,list)) { errno=EIO; result=-1; }
    else if (list->active || (inspect && list->count)) {
        const IzUpdateRow *row=&list->rows[list->active ? list->active-1 : 0];
        if (row->incomplete) { errno=EINVAL; result=-1; }
        else { strcpy(path,row->path); result=1; }
    }
    if (result>=0 && enabled) *enabled=list->count ? list->active!=0 : list->default_on;
    free(list);
    return result;
}

int iz_archive_find_update_source(const char *source,char path[IZ_ARCHIVE_PATH_CAP]) {
    return iz_archive_resolve_for(source,0,path,true,NULL);
}

int iz_archive_inspect_update(const char *source,const char *selected,char path[IZ_ARCHIVE_PATH_CAP]) {
    if (!selected) return iz_archive_find_update_source(source,path);
    if (!*selected || strlen(selected)>=IZ_ARCHIVE_PATH_CAP) { *path=0; errno=EINVAL; return -1; }
    strcpy(path,selected);
    return 1;
}

int iz_archive_find_update(const char *source,char path[IZ_ARCHIVE_PATH_CAP]) {
    return iz_archive_resolve_for(source,0,path,false,NULL);
}
