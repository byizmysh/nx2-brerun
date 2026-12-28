// SPDX-License-Identifier: GPL-2.0-only
static bool card_text(const char *prompt,const char *initial,char *out,size_t cap,size_t length) {
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard,0))) { card_tools.status="Cannot open the keyboard."; return false; }
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard,prompt);
    swkbdConfigSetStringLenMax(&keyboard,length);
    swkbdConfigSetInitialText(&keyboard,initial);
    char input[512]={0};
    Result rc=swkbdShow(&keyboard,input,sizeof input);
    swkbdClose(&keyboard);
    if (R_FAILED(rc)) return false;
    char *start=input;
    while (*start==' ') start++;
    size_t n=strlen(start);
    while (n && start[n-1]==' ') start[--n]=0;
    if (!n || n>=cap || !br_card_label(start,n+1)) {
        card_tools.status="Check the length and characters and try again.";
        return false;
    }
    memcpy(out,start,n+1);
    return true;
}

static void card_reselect(Browser *b) {
    if (!b->count) return;
    Entry selected=b->items[b->selected];
    uint32_t offset=library_focus_offset(b);
    apply_card_list(b);
    size_t shown=br_card_visible(b->items,b->count);
    const Entry *next=find_member(b->items,shown,selected.name,selected.collection ? selected.title_id : 0);
    position_library_card(b,next ? (size_t)(next-b->items) : 0,next ? offset : 0);
}

#include "library_arrange.inc"

static void card_edit_done(Browser *b,uint64_t id);

static void card_save(Browser *b,const BrCard *row) {
    if (!br_card_put(&br_cards,row)) { card_tools.status="Not saved. Check the SD card and reopen BreRun."; return; }
    card_edit_done(b,row->id);
    b->shortcuts_refresh_pending=true;
}

static bool card_already_present(const BrArtBatch *job,const Entry *e) {
    if (iz_library_cover_exists(job->cache,e->art_key)) return true;
    char path[512];
    struct stat status;
    if (!join_path(path,sd_root,e->name) || lstat(path,&status)) return true;
    Cover picture={0};
    bool found=read_game_cover(job->source,e,path,&picture);
    cover_clear(&picture);
    return found;
}

static void card_batch_release(void) {
    BrArtBatch *job=&card_tools.batch;
    free(job->items);
    job->items=NULL;
    br_cards_close(&job->catalog);
}

static void card_finish_request(void) {
    if (!card_tools.running) return;
    atomic_store(&card_tools.request.cancel,true);
    threadWaitForExit(&card_tools.thread);
    threadClose(&card_tools.thread);
    if (!card_tools.request.local) iz_network_release();
    card_tools.running=false;
    BrArtBatch *job=card_tools.request.batch;
    if (job) {
        if (job->catalog.dir[0] && job->generation==br_cards.generation &&
            job->catalog.generation>job->generation) {
            free(br_cards.rows);
            br_cards.rows=job->catalog.rows;
            br_cards.count=job->catalog.count;
            br_cards.ordered=job->catalog.ordered;
            br_cards.generation=job->catalog.generation;
            job->catalog.rows=NULL;
        }
        card_batch_release();
    }
}

static void card_request(Browser *b,const Entry *e,int operation,const char *subdir) {
    BrArtRequest *r=&card_tools.request;
    memset(r,0,sizeof *r);
    atomic_init(&r->finished,false);
    atomic_init(&r->cancel,false);
    r->id=e->title_id;
    r->preferences=card_prefs;
    strcpy(r->dir,br_cards.dir);
    r->local=operation;
    if (operation) {
        r->picker=&card_tools.picker;
        r->selected=card_tools.row;
        if (subdir) strcpy(r->subdir,subdir);
    } else if (card_tools.row==CARD_MISSING) {
        const size_t count=br_card_visible(b->items,b->count);
        if (!count || count>8192 || b->scanning || !*br_cards.dir) {
            card_tools.status="Wait for the library scan or choose a smaller view.";
            return;
        }
        BrArtBatch *job=&card_tools.batch;
        *job=(BrArtBatch){.generation=br_cards.generation,.has_cover=card_already_present,.count=(unsigned)count};
        job->items=malloc(sizeof *job->items*count);
        if (!job->items) { card_tools.status="Not enough memory. Choose a smaller view."; return; }
        memcpy(job->items,b->items,sizeof *job->items*count);
        strcpy(job->cache,b->cache_dir);
        strcpy(job->source,b->switch_keys);
        atomic_init(&job->examined,0);
        atomic_init(&job->saved,0);
        card_tools.last_examined=0;
        r->batch=job;
    } else if (card_tools.row==CARD_BY_CODE) {
        char code[12];
        if (!card_text("GameTDB code (five characters)","",code,sizeof code,5)) return;
        if (!br_card_code(r->code,code)) { card_tools.status="Enter five letters or digits."; return; }
    } else if (!r->local) {
        const char *title=br_card_lookup_title(e);
        if (!*title || strlen(title)>=sizeof r->title) {
            card_tools.status="Enter the GameTDB code to find this cover.";
            return;
        }
        strcpy(r->title,title);
    }
    if (!r->local && !iz_network_acquire()) {
        if (r->batch) card_batch_release();
        card_tools.status="Check your network connection.";
        return;
    }
    Result rc=threadCreate(&card_tools.thread,br_art_download,r,NULL,0x80000,0x32,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&card_tools.thread);
        if (R_FAILED(rc)) threadClose(&card_tools.thread);
    }
    if (R_FAILED(rc)) {
        if (!r->local) iz_network_release();
        if (r->batch) card_batch_release();
        card_tools.status="Could not start the cover reader.";
    } else card_tools.running=true;
}

#include "library_groups.inc"

#include "library_shelf_input.inc"

static void card_preferences_input(u64 keys) {
    BrLibraryPrefs *p=&card_tools.draft;
    if (keys & HidNpadButton_B) {
        br_preferences_track(p,&card_view);
        if (!br_preferences_equal(p,&card_prefs)) {
            if (br_preferences_commit(br_cards.dir,*p,&card_prefs)) card_prefs=*p;
            else card_tools.status="Library settings not saved. Check the SD card and reopen BreRun.";
        }
        card_tools.row=card_tools.previous_row;
        card_tools.page=CARD_MAIN;
    } else if (keys & HidNpadButton_X) *p=(BrLibraryPrefs){0};
    else if (keys & grid_up) card_tools.row=(card_tools.row+PREF_COUNT-1)%PREF_COUNT;
    else if (keys & grid_down) card_tools.row=(card_tools.row+1)%PREF_COUNT;
    else {
        const u64 left=HidNpadButton_Left|HidNpadButton_StickLLeft;
        const u64 right=HidNpadButton_Right|HidNpadButton_StickLRight|HidNpadButton_A;
        if (!(keys & (left|right))) return;
        if (card_tools.row==PREF_LAYOUT) { br_layout_step(p,br_dynamic_view(card_view.type) ? BR_ALL : card_view.type,(keys & left)!=0); return; }
        if (card_tools.row==PREF_REMEMBER) { p->remember=!p->remember; return; }
        if (card_tools.row==PREF_THEME) {
            p->theme=(p->theme+((keys & left) ? BR_THEME_COUNT-1 : 1))%BR_THEME_COUNT;
            return;
        }
        if (card_tools.row==PREF_SOUNDS) {
            p->sounds=(p->sounds+((keys & left) ? BR_SOUND_LEVELS-1 : 1))%BR_SOUND_LEVELS;
            return;
        }
        if (card_tools.row==PREF_SCREEN) { br_style_target^=1; return; }
        if (card_tools.row==PREF_TEXT) { p->large[br_style_target]^=1; return; }
        if (card_tools.row==PREF_SPACING) {
            unsigned char *gap=&p->gap[br_style_target];
            *gap=(*gap+((keys&left)?2:1))%3;
            return;
        }
        bool region=card_tools.row==PREF_REGION;
        unsigned *value=region ? &p->region : &p->quality;
        unsigned count=region ? BR_ART_REGIONS : BR_ART_QUALITIES;
        *value=(*value+((keys & left) ? count-1 : 1))%count;
    }
}

static inline void br_refresh_picker_after_usb(Browser *b) {
    if (card_tools.page!=CARD_COVERS || card_tools.running || card_tools.picker.data ||
        b->selected>=b->count || b->items[b->selected].title_id!=card_tools.picker.title) return;
    card_request(b,b->items+b->selected,BR_LOCAL_SCAN,"");
}

static void card_discard_preview(void) {
    BrArtPicker *p=&card_tools.picker;
    free(p->data);
    p->data=NULL;
    p->wide=false;
    p->size=0;
    cover_clear(&p->preview);
}

static void card_end_picker(void) {
    br_art_clear(&card_tools.picker);
    card_tools.page=CARD_MAIN;
    card_tools.row=CARD_LOCAL;
}

static void card_pick_input(Browser *b,u64 keys) {
    BrArtPicker *p=&card_tools.picker;
    if (b->selected>=b->count || b->items[b->selected].title_id!=p->title) {
        card_end_picker();
        card_tools.status="The selected game changed. Choose it again.";
        return;
    }
    const Entry *e=b->items+b->selected;
    if (keys&HidNpadButton_B) {
        if (p->data) card_discard_preview();
        else if (*p->subdir) {
            char parent[512];
            strcpy(parent,p->subdir);
            char *end=strrchr(parent,'/');
            if (end) *end=0;
            else *parent=0;
            card_request(b,e,BR_LOCAL_SCAN,parent);
        } else card_end_picker();
    } else if (p->data) {
        if (keys==HidNpadButton_A) card_request(b,e,BR_LOCAL_APPLY,NULL);
        else if (keys==HidNpadButton_Y && p->wide) card_request(b,e,BR_LOCAL_BACKGROUND,NULL);
    } else if (p->count) {
        unsigned n=p->count;
        if (keys&grid_up) card_tools.row=(card_tools.row+n-1)%n;
        else if (keys&grid_down) card_tools.row=(card_tools.row+1)%n;
        else if (keys==HidNpadButton_R) card_tools.row=card_tools.row+CARD_LIST_ROWS<n ? card_tools.row+CARD_LIST_ROWS : n-1;
        else if (keys==HidNpadButton_L) card_tools.row=card_tools.row>CARD_LIST_ROWS ? card_tools.row-CARD_LIST_ROWS : 0;
        else if (keys==HidNpadButton_A) {
            BrArtFile *file=&p->files[card_tools.row];
            if (!file->folder) card_request(b,e,BR_LOCAL_PREVIEW,NULL);
            else {
                char sub[512];
                int length=snprintf(sub,sizeof sub,"%s%s%s",p->subdir,*p->subdir ? "/" : "",file->name);
                if (length>0 && length<(int)sizeof sub) card_request(b,e,BR_LOCAL_SCAN,sub);
            }
        }
    }
}

static bool card_input(Browser *b,u64 keys) {
    if (card_tools.running) {
        BrArtRequest *r=&card_tools.request;
        if (keys & HidNpadButton_B) atomic_store(&r->cancel,true);
        if (!atomic_load(&r->finished)) {
            if (r->batch) {
                unsigned progress=atomic_load(&r->batch->examined);
                if (progress!=card_tools.last_examined) { card_tools.last_examined=progress; return true; }
            }
            return keys!=0;
        }
        bool canceled=atomic_load(&r->cancel);
        card_finish_request();
        if (r->batch) {
            unsigned saved=atomic_load(&r->batch->saved);
            if (saved) {
                card_reselect(b);
                b->shortcuts_refresh_pending=true;
            }
            snprintf(card_tools.summary,sizeof card_tools.summary,"%s  Saved %u  ·  Checked %u of %u",
                     canceled ? "Canceled." : r->status ? r->status : "Done.",saved,
                     atomic_load(&r->batch->examined),r->batch->count);
            card_tools.status=card_tools.summary;
            return true;
        }
        card_tools.status=canceled ? "Canceled." : r->status;
        if (r->local==BR_LOCAL_SCAN) {
            if (canceled || (r->status && card_tools.page==CARD_COVERS) || !card_tools.picker.files)
                card_end_picker();
            else { card_tools.page=CARD_COVERS; card_tools.row=0; }
            return true;
        }
        if (r->local==BR_LOCAL_BACKGROUND) {
            if (r->result) {
                card_end_picker();
                card_tools.status=r->status;
                b->banner_id=0;
                ++b->cover_worker.epoch;
            }
            return true;
        }
        if (r->local==BR_LOCAL_PREVIEW && canceled) card_discard_preview();
        if (r->local==BR_LOCAL_APPLY && r->result && !canceled) card_end_picker();
        if (!canceled && r->result && b->selected<b->count && b->items[b->selected].title_id==r->id) {
            BrCard row=br_card_get(&br_cards,r->id);
            row.cover=r->result;
            card_save(b,&row);
        }
        return true;
    }
    if (!keys) return false;
    card_tools.status=NULL;
    if (card_tools.page==CARD_COVERS) { card_pick_input(b,keys); return true; }
    if (card_group_input(b,keys)) return true;
    if (card_tools.page==CARD_VIEWS) { card_shelf_input(b,keys); return true; }
    if (card_tools.page==CARD_PREFERENCES) { card_preferences_input(keys); return true; }
    if (card_tools.page==CARD_ARRANGE) { card_move_input(b,keys); return true; }
    if (card_tools.page==CARD_MAIN && keys==HidNpadButton_R) { card_choose_view(b,BR_SEARCH); return true; }
    if (card_tools.page==CARD_MAIN && keys==HidNpadButton_X) { card_begin_move(b); return true; }
    if (card_tools.page==CARD_MAIN && (keys&HidNpadButton_Y) && !(keys&HidNpadButton_B)) {
        br_style_target=br_tv_ui;
        card_tools.draft=card_prefs;
        card_tools.previous_row=card_tools.row;
        card_tools.row=0;
        card_tools.page=CARD_PREFERENCES;
        return true;
    }
    if (keys & HidNpadButton_B) {
        if (card_tools.page) card_submenu(b,CARD_MAIN);
        else b->dialog=DIALOG_NONE;
        return true;
    }
    unsigned count=card_row_count();
    if (keys & grid_up) card_tools.row=(card_tools.row+count-1)%count;
    else if (keys & grid_down) card_tools.row=(card_tools.row+1)%count;
    else if (keys & HidNpadButton_A) {
        if (!card_tools.page && card_tools.row==CARD_VIEW) { card_tools.from_library=false; card_submenu(b,CARD_VIEWS); return true; }
        if (b->selected>=b->count) return true;
        const Entry *e=&b->items[b->selected];
        if (!*br_cards.dir || (!e->title_id && (card_tools.page || card_tools.row!=CARD_MISSING))) return true;
        BrCard row=br_card_get(&br_cards,e->title_id);
        if (card_tools.page==CARD_GROUPS) {
            card_assign_group(b,e->title_id);
            return true;
        } else switch (card_tools.row) {
            case CARD_COLLECTION: card_submenu(b,CARD_GROUPS); return true;
            case CARD_FAVORITE: row.favorite=!row.favorite; break;
            case CARD_NAME:
                if (!card_text("Name this card",display_name(e),row.alias,sizeof row.alias,80)) return true;
                break;
            case CARD_ORIGINAL: row.alias[0]=0; break;
            case CARD_RESET: row.cover=0; break;
            case CARD_LOCAL: card_request(b,e,BR_LOCAL_SCAN,""); return true;
            default: card_request(b,e,0,NULL); return true;
        }
        card_save(b,&row);
    }
    return true;
}
