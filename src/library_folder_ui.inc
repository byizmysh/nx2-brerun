// SPDX-License-Identifier: GPL-2.0-only
// The running library scan keeps its current roots. Only global Save can
// publish the draft, and the new root is loaded on the next start.
typedef struct {
    char **dirs;
    unsigned count;
    bool limited;
    const char *error;
} FolderListing;
static struct {
    char path[230];
    FolderListing list;
    unsigned row, preferred;
    bool busy;
    const char *message;
} folder_select;

#ifndef IZ_PREVIEW
// Only the worker writes 'next'. B can leave the picker or queue a parent
// while a slow read is outstanding, without touching the worker's storage.
static struct {
    Thread thread;
    char path[sizeof folder_select.path];
    FolderListing next;
    atomic_bool stop, done;
    bool active;
} folder_reader;

static int folder_compare(const void *a,const void *b) {
    const char *x=*(char *const *)a, *y=*(char *const *)b;
    const int cmp=strcasecmp(x,y);
    return cmp ? cmp : strcmp(x,y);
}
static void folder_clear(FolderListing *list) {
    for (unsigned i=0;i<list->count;++i) free(list->dirs[i]);
    free(list->dirs);
    *list=(FolderListing){0};
}
static void folder_scan(void *unused) {
    (void)unused;
    FolderListing *out=&folder_reader.next;
    DIR *dir=opendir(folder_reader.path);
    if (!dir) out->error="Cannot read this folder. Check microSD.";
    unsigned capacity=0;
    while (dir && !atomic_load(&folder_reader.stop)) {
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) {
            if (errno) out->error="Folder read failed. Check microSD.";
            break;
        }
        if (*e->d_name=='.') continue;
#ifdef DT_REG
        if (e->d_type==DT_REG) continue;
#endif
        char path[sizeof folder_reader.path];
        int n=snprintf(path,sizeof path,"%s%s%s",folder_reader.path,strlen(folder_reader.path)>6?"/":"",e->d_name);
        if (n<=0 || (size_t)n>=sizeof path) { out->limited=true;continue; }
        struct stat st;
        if (lstat(path,&st)) { out->error="Some items could not be read. Check microSD.";break; }
        if (!S_ISDIR(st.st_mode)) continue;
        if (out->count==capacity) {
            unsigned next=capacity ? capacity*2u : 64u;
            char **p=next>capacity && next<=UINT32_MAX/sizeof *p ? realloc(out->dirs,next*sizeof *p) : NULL;
            if (!p) { out->error="Not enough memory to list this folder.";break; }
            out->dirs=p;
            capacity=next;
        }
        char *name=strdup(e->d_name);
        if (!name) { out->error="Not enough memory to list this folder.";break; }
        out->dirs[out->count++]=name;
    }
    if (dir && closedir(dir)) out->error="Could not finish reading the folder.";
    if (!atomic_load(&folder_reader.stop) && !out->error && out->count>1)
        qsort(out->dirs,out->count,sizeof *out->dirs,folder_compare);
    atomic_store(&folder_reader.done,true);
}
static void folder_start(void) {
    strcpy(folder_reader.path,folder_select.path);
    atomic_store(&folder_reader.done,false);
    atomic_store(&folder_reader.stop,false);
    Result rc=threadCreate(&folder_reader.thread,folder_scan,NULL,NULL,0x10000,0x32,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&folder_reader.thread);
        if (R_FAILED(rc)) threadClose(&folder_reader.thread);
    }
    folder_reader.active=R_SUCCEEDED(rc);
    if (!folder_reader.active) {
        folder_select.busy=false;
        folder_select.list.error="Cannot start the folder reader. Go back and retry.";
    }
}
static void folder_read(void) {
    folder_clear(&folder_select.list);
    folder_select.row=folder_select.preferred=0;
    folder_select.message=NULL;
    folder_select.busy=true;
    if (folder_reader.active) atomic_store(&folder_reader.stop,true);
    else folder_start();
}
static void folder_cancel(void) {
    folder_select.busy=false;
    folder_clear(&folder_select.list);
    if (folder_reader.active) atomic_store(&folder_reader.stop,true);
}
static bool folder_poll(void) {
    if (!folder_reader.active || !atomic_load(&folder_reader.done)) return false;
    threadWaitForExit(&folder_reader.thread);
    threadClose(&folder_reader.thread);
    folder_reader.active=false;
    if (atomic_load(&folder_reader.stop)) {
        folder_clear(&folder_reader.next);
        if (folder_select.busy) folder_start();
    } else {
        folder_select.list=folder_reader.next;
        folder_reader.next=(FolderListing){0};
        folder_select.busy=false;
        if (folder_select.list.error) {
            const char *error=folder_select.list.error;
            folder_clear(&folder_select.list);
            folder_select.list.error=error;
        }
    }
    return true;
}
static void folder_finish(void) {
    folder_cancel();
    if (folder_reader.active) {
        threadWaitForExit(&folder_reader.thread);
        threadClose(&folder_reader.thread);
        folder_reader.active=false;
        folder_clear(&folder_reader.next);
    }
}
static void folder_focus(unsigned row) {
    folder_select.row=row;
    folder_select.preferred=row%8;
}
static bool folder_input(Browser *b,u64 keys) {
    unsigned count=folder_select.list.count;
    if (keys==HidNpadButton_X || keys==HidNpadButton_Y) {
        if (keys==HidNpadButton_X) {
            if (folder_select.busy || folder_select.list.error) return false;
            folder_select.message=br_library_extra_check(folder_select.path);
            if (folder_select.message) return true;
        }
        strcpy(b->draft_folder,keys==HidNpadButton_X ? folder_select.path+6 : "");
        b->folder_changed=strcmp(b->draft_folder,br_library_extra_root())!=0 ||
            (br_library_extra_missing() && !b->draft_folder[0]);
        folder_cancel();
        b->dialog=DIALOG_GLOBAL_SETTINGS;
    } else if (keys&HidNpadButton_B) {
        if (strlen(folder_select.path)==6) {
            folder_cancel();
            b->dialog=DIALOG_GLOBAL_SETTINGS;
        } else {
            char *slash=strrchr(folder_select.path,'/');
            slash[slash==folder_select.path+5]=0;
            folder_read();
        }
    } else if (count && keys==HidNpadButton_A) {
        const char *name=folder_select.list.dirs[folder_select.row];
        size_t n=strlen(folder_select.path);
        if (n+(n>6)+strlen(name)>=sizeof folder_select.path) return false;
        if (n>6) folder_select.path[n++]='/';
        strcpy(folder_select.path+n,name);
        folder_read();
    } else if (count && (keys&(HidNpadButton_L|HidNpadButton_R))) {
        unsigned first=folder_select.row/8*8;
        if (keys&HidNpadButton_L) {
            if (!first) return false;
            first-=8;
        } else {
            if (first+8>=count) return false;
            first+=8;
        }
        unsigned row=first+folder_select.preferred;
        folder_select.row=row<count ? row : count-1;
    } else if (count && folder_select.row && (keys&(HidNpadButton_Up|HidNpadButton_StickLUp))) {
        folder_focus(folder_select.row-1);
    } else if (folder_select.row+1<count && (keys&(HidNpadButton_Down|HidNpadButton_StickLDown))) {
        folder_focus(folder_select.row+1);
    } else return false;
    return true;
}
#endif
static void folder_draw(void) {
    FolderListing *list=&folder_select.list;
    char title[80]="Additional games folder";
    if (list->count>8) snprintf(title,sizeof title,"Additional games folder   %u/%u",
                               folder_select.row/8+1,(list->count-1)/8+1);
    game_menu_page(title,folder_select.path,MENU_ICON_FOLDER_OPEN);
    const char *hint=list->error ? list->error : folder_select.message ? folder_select.message :
        folder_select.busy ? "Reading folders…  B to go back" :
        list->limited ? "Some paths are too long for the library." :
        "Choose with X, then save in Global settings. Applies on restart.";
    text(GAME_MENU_X,GAME_MENU_CONTEXT_Y,hint,list->error || folder_select.message ? GOLD:TEAL,PANEL,DETAIL_TEXT,GAME_MENU_WIDTH);
    unsigned first=folder_select.row/8*8;
    if (!list->count && !folder_select.busy && !list->error)
        text(GAME_MENU_X,GAME_MENU_BODY_Y,"No subfolders",MUTED,PANEL,BODY_TEXT,GAME_MENU_WIDTH);
    for (unsigned i=first;i<first+8 && i<list->count;++i) {
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,GAME_MENU_BODY_Y+(int)(i-first)*GAME_MENU_ROW_STEP,
                GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        game_menu_icon_row(GAME_MENU_BODY_Y+(int)(i-first)*GAME_MENU_ROW_STEP,
            list->dirs[i],"Open folder",i==folder_select.row,false,MENU_ICON_FOLDER_OPEN);
    }
}
