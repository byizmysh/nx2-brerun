/* Render the real card menus against the same sample scene as the grid benchmark. */
#define BR_CARD_UI 1
typedef int Thread;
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
    if (argc>2 && !strcmp(argv[1],"theme")) {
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
    draw(b);
    printf("P6\n%d %d\n255\n",WIDTH,HEIGHT);
    for (int i=0;i<WIDTH*HEIGHT;++i) fwrite(pixels+i,1,3,stdout);
    return 0;
}
