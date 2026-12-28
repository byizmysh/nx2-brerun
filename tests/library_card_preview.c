/* Render the real card menus against the same sample scene as the grid benchmark. */
#define BR_CARD_UI 1
typedef int Thread;
// The host preview has no libnx input service. Only the renderer runs here.
typedef unsigned long long u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_Y=8,
       HidNpadButton_Up=16, HidNpadButton_Down=32, HidNpadButton_L=64, HidNpadButton_R=128,
       HidNpadButton_StickLUp=256, HidNpadButton_StickLDown=512 };
#include "art_download.h"
#include "library_cards.h"
#include "library_scene.c"
#include "layered/recovery_paths.h"
int main(int argc,char **argv) {
    Fixture *f=scene_new(0,WIDTH,HEIGHT,WIDTH*4);
    Browser *b=&f->browser;
    pixels=f->output;
    strcpy(br_cards.dir,"cards");
    BrCard example={.id=0x10000000002,.alias="Weekend adventure",.favorite=1,.collection="Family games"};
    br_cards.count=1;
    br_cards.rows=&example;
    b->items[0].title_id=example.id;
    br_card_apply(&br_cards,b->items);
    if (argc>1 && (!strcmp(argv[1],"gallery") || !strcmp(argv[1],"focus"))) {
        b->original_global_settings.focus=!strcmp(argv[1],"focus");
        const size_t page=b->original_global_settings.focus?BR_FOCUS_PAGE:BR_GALLERY_PAGE;
        b->original_global_settings.gallery=true;
        b->selected=argc>2 ? atoi(argv[2]) : 0;
        b->host_platform=IZ_HOST_SWITCH2;
        b->host_graphics=320;
        b->quick_layered=true;
        b->card_ready=true;
        b->card_details=iz_direct_card();
        b->card_details.times.modified=(IzCardTime){.state=IZ_CARD_TIME_EMPTY};
        strcpy(b->card_details.mods,"Mods: none selected");
        b->items[4].favorite=true;
        b->card_details.route_known=true;
        b->original_global_settings.save_slot=1;
        if (argc>3 && (!strcmp(argv[3],"settings") || !strcmp(argv[3],"backups"))) {
            b->global_settings=b->original_global_settings;
            b->dialog=DIALOG_GLOBAL_SETTINGS;
            b->global_setting=GLOBAL_GALLERY;
            if (!strcmp(argv[3],"backups")) {
                b->global_setting=GLOBAL_BACKUP;
                b->global_top=GLOBAL_BACKUP-GLOBAL_VISIBLE;
            }
        }
        if (argc>3 && !strcmp(argv[3],"options")) {
            b->dialog=DIALOG_OPTIONS;
            b->game_option=GAME_OPTION_SAVES;
        }
        if (argc>3 && !strcmp(argv[3],"recovery")) b->recovery_retry=true;
        if (argc>3 && !strcmp(argv[3],"memory")) b->card_details.graphics.observed=384;
        if (argc>3 && !strcmp(argv[3],"mods")) strcpy(b->card_details.mods,"Mods: Custom textures");
        if (argc>3 && !strcmp(argv[3],"blocked")) b->host_platform=IZ_HOST_SWITCH1;
#ifdef BR_PREVIEW_ART
        if (argc>5) {
            cover_clear(&b->brand);
            if (!cover_read_file(&b->brand,argv[5])) return 1;
        }
        if (argc>4 && !strcmp(argv[3],"cache")) {
            clear_covers(b);
            IzLibraryEntry *stored=NULL;
            size_t count=0;
            uint64_t generation=0;
            if (!iz_library_cache_read(argv[4],&stored,&count,&generation) ||
                !count || count>SCENE_GAMES || b->selected>=count) return 1;
            memcpy(b->items,stored,count*sizeof *stored);
            free(stored);
            b->count=count;
            b->host_graphics=128;
            size_t first=(b->selected-b->selected%page);
            for (size_t i=first;i<count && i<first+page;i++) {
                Entry *e=&b->items[i];
                CoverSlot *slot=&b->covers[i-first];
                strcpy(slot->name,e->name);
                slot->used=true;
                slot->key=e->art_key;
                iz_library_cover_read(argv[4],e->art_key,&slot->image);
            }
            strcpy(b->card_details.active_version,"Base 1.0.0");
        } else if (argc>4) {
            clear_covers(b);
            FILE *manifest=fopen(argv[4],"r");
            if (!manifest) return 1;
            char path[1024],title[128];
            b->count=0;
            while (b->count<SCENE_GAMES && fscanf(manifest,"%1023[^\t]\t%127[^\n]\n",path,title)==2) {
                const size_t i=b->count++;
                Entry *e=&b->items[i];
                e->needs_exefs=e->incomplete=false;
                e->nup=true; e->switch1=false;
                e->title_id=0x0400000000000000ull+i+1;
                e->switch2_edition=i==0;
                e->bytes=3006477107ULL;
                strcpy(e->display_version,"1.0.0");
                strcpy(e->title,title);
                e->alias[0]=0;
                if (i>=(b->selected-b->selected%page) && i<(b->selected-b->selected%page)+page) {
                    CoverSlot *slot=&b->covers[i%page];
                    strcpy(slot->name,e->name); slot->used=true; slot->key=e->art_key;
                    cover_read_file(&slot->image,path);
                }
            }
            fclose(manifest);
        }
#endif
        if (b->selected>=b->count) return 1;
        if (b->dialog==DIALOG_OPTIONS) b->options_game=b->items[b->selected];
#ifdef BR_PREVIEW_ART
        if (argc>6 && b->original_global_settings.focus) {
            b->banner_id=b->items[b->selected].title_id;
            if (!br_focus_read(argv[6],b->banner_id,&b->banner)) return 2;
        }
#endif
    } else if (argc>2 && !strcmp(argv[1],"theme")) {
        unsigned theme=(unsigned)atoi(argv[2]);
        if (argc>3 && !strcmp(argv[3],"settings")) {
            b->dialog=DIALOG_CARDS;
            card_tools.page=CARD_PREFERENCES;
            card_tools.row=PREF_THEME;
            card_tools.draft.theme=theme;
            if (argc>4 && !strcmp(argv[4],"sound")) {
                card_tools.row=PREF_SOUNDS;
                card_tools.draft.sounds=1;
            }
        } else {
            if (argc>3 && !strcmp(argv[3],"warm"))
                for (int j=0;j<5;j++) draw(b);
            card_prefs.theme=theme;
            card_prefs.list=argc>3 && !strcmp(argv[3],"list");
        }
    } else if (argc>1 && !strcmp(argv[1],"updates")) {
        b->dialog=DIALOG_GLOBAL_SETTINGS;
        release_ui.opened=true;
        release_ui.row=1;
        if (argc>2) {
            if (!strcmp(argv[2],"preview")) release_ui.row=2;
            if (!strcmp(argv[2],"stable")) release_ui.row=0;
            release_ui.confirm=!strcmp(argv[2],"confirm") || !strcmp(argv[2],"preview");
            if (!strcmp(argv[2],"download")) {
                release_ui.running=true;
                release_ui.phase=BR_DOWNLOADING;
                release_ui.request.task=BR_FETCH;
                release_ui.mib=22;
                atomic_store(&release_ui.request.done,22u<<20);
            }
            release_ui.installed=!strcmp(argv[2],"done");
            strcpy(release_ui.request.offer.version,"1.2");
            release_ui.request.offer.bytes=41500000;
        }
    } else if (argc>1 && !strcmp(argv[1],"recovery")) {
        b->dialog=DIALOG_DIAGNOSTICS;
        b->diagnostic=DIAG_RECOVERY;
        b->diagnostic_status=argc>2 ? IZ_MULTIPLE_LFS_NOTICE : IZ_EXTERNAL_LFS_NOTICE;
        if (text_width(b->diagnostic_status, FOOTER_TEXT)>1474-110) return 2;
    } else if (argc>1 && !strcmp(argv[1],"layouts")) {
        b->dialog=DIALOG_CARDS;
        card_tools.page=CARD_PREFERENCES;
        card_tools.row=PREF_LAYOUT;
        card_view.type=BR_FAVORITES;
        if (argc>2) br_layout_step(&card_tools.draft,card_view.type,true);
    } else if (argc>1 && !strncmp(argv[1],"order-",6)) {
        b->dialog=DIALOG_CARDS;
        card_view.type=BR_FAVORITES;
        card_tools.page=CARD_ARRANGE;
        static BrCardLocation positions[5];
        static const char *names[]={"Island explorer","Weekend adventure","Mountain trails","Night race","Pocket puzzle"};
        for (size_t i=0;i<5;i++) {
            positions[i]=(BrCardLocation){example.id+i,i};
            b->items[i].title_id=positions[i].id;
            b->items[i].favorite=true;
            strcpy(b->items[i].alias,names[i]);
        }
        b->selected=1;
        card_tools.order=(BrCardOrder){.rows=positions,.count=5,.cursor=1,.scope=BR_FAVORITES};
        card_tools.reset_order=!strcmp(argv[1],"order-reset");
    } else if (argc>1 && !strncmp(argv[1],"view-",5)) {
        static BrCards favorites;
        favorites.scope=BR_FAVORITES;
        favorites.rows=&example;
        favorites.count=1;
        br_cards.sections[BR_FAVORITES-1]=&favorites;
        b->dialog=DIALOG_CARDS;
        card_view.type=BR_FAVORITES;
        card_tools.scope=BR_FAVORITES;
        card_tools.groups[0]="Family games";
        card_tools.groups[1]="Weekend";
        card_tools.groups[2]="Co-op";
        card_tools.group_count=3;
        card_tools.counts[0]=(BrGroupCount){3,4};
        card_tools.counts[1]=(BrGroupCount){5,5};
        card_tools.counts[2]=(BrGroupCount){2,2};
#ifdef BR_PREVIEW_ART
        if (argc>2) {
            folder_page.scope=card_tools.scope;
            for (unsigned i=0;i<card_tools.group_count;i++) {
                BrFolderTile *tile=&folder_page.tiles[BR_GROUP+i];
                strcpy(tile->name,card_tools.groups[i]);
                br_folder_read(argv[2],card_tools.scope,tile->name,&tile->image);
            }
        }
#endif
        card_tools.page=!strcmp(argv[1],"view-shelf") ? CARD_VIEWS :
            !strcmp(argv[1],"view-assign") ? CARD_GROUPS : CARD_MAIN;
        card_tools.row=card_tools.page==CARD_VIEWS ? BR_GROUP : 2;
        if (!strcmp(argv[1],"view-empty")) {
            card_view.type=BR_ALL;
            card_tools.page=CARD_VIEWS;
            card_tools.row=BR_GROUP;
            for (unsigned i=0;i<card_tools.group_count;i++) card_tools.counts[i].present=0;
            card_tools.status="No games in this view. You can still manage its collections.";
        }
    } else if (argc>1 && !strcmp(argv[1],"shelf")) {
        b->dialog=DIALOG_CARDS;
        card_tools.page=CARD_VIEWS;
        const char *names[]={"Family games","Favorites for a rainy afternoon","Friends","Multiplayer",
            "New arrivals","Platformers","Racing","Travel"};
        card_tools.group_count=sizeof names/sizeof *names;
        card_tools.row=argc>2 ? atoi(argv[2]) : BR_GROUP;
        for (unsigned i=0;i<card_tools.group_count;i++) {
            card_tools.groups[i]=names[i];
            card_tools.counts[i]=(BrGroupCount){3+i,i ? 3+i : 5};
        }
#ifdef BR_PREVIEW_ART
        if (argc>3) {
            unsigned first=card_tools.row/BR_SHELF_SIZE*BR_SHELF_SIZE;
            for (unsigned i=0;i<BR_SHELF_SIZE;++i) {
                unsigned row=first+i;
                if (row<BR_GROUP || row-BR_GROUP>=card_tools.group_count) continue;
                BrFolderTile *tile=&folder_page.tiles[i];
                strcpy(tile->name,names[row-BR_GROUP]);
                br_folder_read(argv[3],BR_ALL,tile->name,&tile->image);
            }
        }
#endif
    } else if (argc>1) {
        b->dialog=DIALOG_CARDS;
        card_tools.page=atoi(argv[1]);
        if (card_tools.page==CARD_PREFERENCES) card_tools.draft.remember=true;
        card_tools.row=argc>2 ? atoi(argv[2]) : 0;
        card_tools.groups[0]=example.collection;
        card_tools.group_count=1;
        card_tools.counts[0]=(BrGroupCount){3,5};
    }
    if (getenv("BR_PREVIEW_STYLE")) {
        br_tv_ui=br_style_target=1;
        card_prefs.large[1]=1;
        card_prefs.gap[1]=atoi(getenv("BR_PREVIEW_STYLE"))==1 ? 1 : 2;
        card_tools.draft=card_prefs;
    }
    if (getenv("BR_PREVIEW_FILES")) {
        static BrFileReview example;
        b->storage_review=&example;
        b->dialog=DIALOG_STORAGE;
        b->options_game=b->items[b->selected];
        example.count=7; example.archive_count=6;
        for (unsigned i=0;i<7;i++) {
            BrStorageItem *r=&example.rows[i];
            r->kind=i==0?0:i<3?1:i<6?2:4;
            r->possible_copy=i==1 || i==2;
            snprintf(r->path,sizeof r->path,"Games/Weekend Adventure %u.%s",i,i==6?"nsp.brerun-pending":i==1?"nsz":"nsp");
            r->bytes=12456789*(i+1);
        }
    }
    if (getenv("BR_PREVIEW_LAST")) {
        b->dialog=DIALOG_PERFORMANCE;
        b->options_game=b->items[b->selected];
        b->options_game.switch1=true;
        b->host_program_id=0x0100000000002000ull;
        b->last_run=(BrRun){.classic=1,.serial=7,.host=b->host_program_id,.seconds=192,.display=2,
            .size=(1920<<16)|1080,.peak_kib=81234,.limit_kib=131072,.timing=(18<<16)|51,
            .samples=386,.active=61,.fsr=5|(71<<8),.state=BR_RUN_END};
        b->last_run.settings=br_profile_stamp(b->settings.performance);
        b->show_run=true;
        b->show_stream=getenv("BR_PREVIEW_STREAM")!=NULL;
        b->last_run.reads=1200; b->last_run.read_bytes=60000000;
        b->last_run.read_us=1100000; b->last_run.worst_ms=94; b->last_run.pauses=3;
        b->last_run.previous_worst=46; b->last_run.previous_hits=39; b->last_run.previous_misses=1;
        b->last_run.hits=22; b->last_run.misses=3; b->last_run.previous_p95=35;
        if (getenv("BR_PREVIEW_NO_IO")) {
            b->last_run.reads=b->last_run.read_bytes=b->last_run.read_us=0;
            b->last_run.worst_ms=b->last_run.pauses=0;
            b->last_run.hits=b->last_run.misses=0;
        }
    }
    if (getenv("BR_PREVIEW_REPORT")) {
        Entry *e=b->items+b->selected;
        e->title_id=UINT64_C(0x0400000000001000);
        e->switch1=e->arm32=e->incomplete=e->needs_exefs=e->directory=e->archive=false;
        e->nup=true;
        strcpy(e->display_version,"1.0.0");
        e->package_version=42;
        b->card_ready=true;
        b->host_platform=IZ_HOST_SWITCH2;
        b->card_details=iz_direct_card();
        uint64_t host=UINT64_C(0x0400000000002000);
        b->host_program_id=getenv("BR_OTHER_HOST") ? host+1 : host;
        char row[BR_TEST_ROW],line[96];
        if (!br_test_line(row,e->title_id,host,"Demo",e->display_version,e->package_version,
            true,"NUP","sample",false,6,1) || !br_play_parse(row,&br_reports.rows[0])) return 31;
        br_reports.count=1;
        const char *caption=br_card_report(b,e,line);
        if (!caption || !strstr(caption,"Reloaded") || !strstr(caption,"Direct") ||
            !strstr(caption,b->host_program_id==host ? "this host" : "0400000000002000")) return 32;
        e->package_version++;
        if (br_card_report(b,e,line)) return 33;
        e->package_version--;
        b->recovery_retry=true;
        if (br_library_issue(b,e)) return 34;
        b->card_details.direct=false;
        if (!br_library_issue(b,e) || br_card_report(b,e,line)) return 35;
        b->card_details.direct=true;
        b->recovery_retry=false;
    }
    if (getenv("BR_PREVIEW_MODS")) strcpy(b->card_details.mods,"Mods: HD textures + UI");
    draw(b);
    if (getenv("BR_CHECK_BAKED")) {
        static uint32_t reference[HEIGHT][WIDTH];
        for (unsigned i=0;i<12;i++) {
            b->selected=i%6;
            if (i==1) strcpy(b->items[1].alias,"New name while loading");
            if (i==2) set_cover(f,0,0,3,true);
            if (i==3) set_cover(f,1,1,2,false);
            if (i==4) b->items[4].favorite=!b->items[4].favorite;
            if (i==6) card_prefs.theme=2;
            if (i==8) b->count=5;
            if (i==11) b->selected=0;
            draw(b);
            memcpy(reference,pixels,sizeof reference);
            if (i<3 && (!baked[1].data || baked[1].revision)) return 12;
            if (i==3 && !baked[1].revision) return 13;
            if (!baked_bytes || baked_bytes>4*1024*1024) return 7;
            if (focus_bytes>8u*1024*1024) return 11;
            clear_focus_art();
            clear_baked_tiles();
            draw(b);
            if (memcmp(reference,pixels,sizeof reference)) return 8;
        }
        clear_covers(b);
        return baked_bytes!=0 || focus_bytes!=0;
    }
    if (getenv("BR_CHECK_DOCK")) {
        // A late cover may change pixels in the grid, never in the details panel.
        static uint32_t before[150][WIDTH];
        memcpy(before, pixels+810*WIDTH, sizeof before);
        clear_covers(b);
        set_cover(f,0,b->selected,3,false);
        if (!find_cover(b,b->items+b->selected)) return 4;
        draw(b);
        if (memcmp(before,pixels+810*WIDTH,sizeof before)) return 5;
        // Initial metadata may fill in, but the title, format and size stay put.
        b->card_ready=false;
        draw(b);
        for (int row=0;row<150;row++)
            if (memcmp(before[row],pixels+(810+row)*WIDTH,904*sizeof(uint32_t))) return 6;
        return 0;
    }
    if (getenv("BR_PREVIEW_SCROLL")) {
        if (!title_scroll.distance) return 3;
        int elapsed=atoi(getenv("BR_PREVIEW_SCROLL"));
        if (title_tick(&title_scroll,(uint64_t)elapsed*1000000)) redraw_title();
    }
    printf("P6\n%d %d\n255\n",WIDTH,HEIGHT);
    for (int i=0;i<WIDTH*HEIGHT;++i) fwrite(pixels+i,1,3,stdout);
    return 0;
}
