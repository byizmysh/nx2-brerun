#include "storage_review.h"
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
typedef uint64_t u64;
enum {HidNpadButton_A=64,HidNpadButton_Y=256,HidNpadButton_B=1,HidNpadButton_X=2,HidNpadButton_L=4,HidNpadButton_R=8,
      grid_up=16,grid_down=32,STORAGE_SCAN=8};
typedef struct {
    IzLibraryEntry options_game,*items;
    IzArchiveExcluded *archive_excluded;
    size_t count,archive_excluded_count;
    BrFileReview *storage_review;
    int storage_action;
    bool storage_scan;
} Browser;
static bool not_cancelled(void *p) { (void)p; return false; }
static void storage_begin_worker(Browser *b) {
    assert(b->storage_scan && b->storage_action==STORAGE_SCAN);
    if (b->storage_review->pair==BR_PAIR_BUSY) {
        br_files_compare(b->storage_review,not_cancelled,NULL);
    } else iz_storage_inspect_inbox(b->storage_review,NULL,NULL);
    b->storage_scan=false;
}
#include "storage_review.inc"
static bool cancelled(void *p) { (void)p; return true; }
static void put(const char *name) {
    FILE *f=fopen(name,"wb"); assert(f && fputs("abc",f)>=0 && !fclose(f));
}
int main(void) {
    const uint64_t id=UINT64_C(0x0100000000020000);
    IzLibraryEntry base={.title_id=id,.bytes=112,.name="Games/Base.nsp",.switch1=true};
    IzArchiveExcluded items[6]={0};
    for (unsigned i=0;i<6;i++) items[i].entry=base;
    items[0].entry.title_id=id+0x800;
    items[1].entry.title_id=id+0x800;
    items[1].entry.bytes=92;
    assert(!br_source_revision("Games/[v4294967296].nsp") && !br_source_revision("Games/[v777]/[v1.2].nsp"));
    items[2].entry.title_id=id+0x1001;
    items[3].entry.title_id=id+0x2002;
    strcpy(items[0].entry.name,"Games/A [0100000000020800][v65536].nsp");
    strcpy(items[1].entry.name,"Games/B [0100000000020800][v65536].nsz");
    strcpy(items[2].entry.name,"Games/D [0100000000021001].nsz");
    strcpy(items[3].entry.name,"Games/D [0100000000022002].nsz");
    strcpy(items[4].entry.name,"Games/B.nsp");
    items[4].entry.collection=true;
    assert(!mkdir("sdmc:",0700) && !mkdir("sdmc:/Games",0700));
    put("sdmc:/Games/random.txt");
    put("sdmc:/Games/X.nsp.brerun-pending");
    put("sdmc:/Games/.brerun-resume-a");
    const char resume[]="sdmc:/Games/.brerun-resume-1234abcd-500-abcdef012345abcdef012345";
    assert(!mkdir(resume,0700));
    put("sdmc:/Games/.brerun-resume-1234abcd-500-abcdef012345abcdef012345/info");
    assert(!symlink("random.txt","sdmc:/Games/X.brerun-pending"));
    Browser b={.options_game=base,.items=&base,.count=1,.archive_excluded=items,.archive_excluded_count=6};
    assert(br_review_input(&b,HidNpadButton_L));
    BrFileReview *r=b.storage_review;
    assert(r->archive_count==5 && r->count==7 && r->incomplete);
    assert(!r->rows[0].possible_copy && r->rows[1].possible_copy && r->rows[2].possible_copy);
    assert(r->rows[3].kind==BR_SOURCE_DLC && r->rows[4].shared && !r->rows[4].possible_copy);
    assert(r->rows[5].bytes==3 && r->rows[6].bytes==3);
    assert(!br_review_input(&b,128));
    assert(!br_review_input(&b,HidNpadButton_R) && !r->cursor);
    assert(br_review_input(&b,grid_down) && r->cursor==1);
    assert(!br_review_input(&b,HidNpadButton_L) && r->cursor==1);
    put("sdmc:/Games/Y.nsp.brerun-pending");
    assert(br_review_input(&b,HidNpadButton_X) && r->count==8 && r->cursor==1);
    assert(br_review_input(&b,HidNpadButton_R) && r->cursor==7);
    char current[512];
    strcpy(current,r->rows[7].path);
    assert(br_review_input(&b,HidNpadButton_X) && r->count==8 && !strcmp(current,r->rows[r->cursor].path));
    assert(br_review_input(&b,HidNpadButton_L) && !r->cursor);
    assert(!br_review_input(&b,grid_up) && !r->cursor);
    assert(br_review_input(&b,HidNpadButton_B) && !b.storage_review);
    assert(!access("sdmc:/Games/X.nsp.brerun-pending",F_OK));
    r->incomplete=false;
    iz_storage_inspect_inbox(r,cancelled,NULL);
    assert(r->incomplete && r->count==8);
    assert(!mkdir("sdmc:/Games/Other",0700));
    put("sdmc:/Games/Base.nsp");
    put("sdmc:/Games/Other/Base.nsp");
    put("sdmc:/Games/A [0100000000020800][v65536].nsp");
    put("sdmc:/Games/D [0100000000021001].nsz");
    base.bytes=3;
    items[0].entry.bytes=3;
    items[1].entry=base;
    strcpy(items[1].entry.name,"Games/Other/Base.nsp");
    items[2].entry.bytes=3;
    b.archive_excluded_count=3;
    assert(br_review_input(&b,HidNpadButton_L));
    assert(r->archive_count==4 && r->rows[0].same_name && r->rows[2].same_name);
    assert(r->rows[0].modified && r->pair==BR_PAIR_NONE);
    r->rows[2].modified=1;
    r->rows[1].bytes=6;
    assert(br_review_input(&b,HidNpadButton_Y) && r->sort==BR_FILES_SIZE && r->order[0]==1);
    assert(br_review_index(r,r->cursor)==0);
    assert(br_review_input(&b,HidNpadButton_Y) && r->sort==BR_FILES_DATE && r->order[r->count-1]==2);
    assert(br_review_input(&b,HidNpadButton_X) && br_review_index(r,r->cursor)==0 && r->sort==BR_FILES_DATE);
    assert(br_review_input(&b,HidNpadButton_A) && r->first_pick==1);
    while (br_review_index(r,r->cursor)!=2) r->cursor=(r->cursor+1)%r->count;
    assert(br_review_input(&b,HidNpadButton_A) && r->pair==BR_PAIR_MATCH);
    assert(br_review_input(&b,HidNpadButton_Y) && r->sort==BR_FILES_NAME && br_review_index(r,r->cursor)==2);
    br_files_compare(r,cancelled,NULL);assert(r->pair==BR_PAIR_OTHER);
    FILE *different=fopen("sdmc:/Games/Base.nsp","wb");
    assert(different && fputs("xyz",different)>=0 && !fclose(different));
    br_files_compare(r,not_cancelled,NULL);assert(r->pair==BR_PAIR_OTHER);
    assert(br_review_input(&b,HidNpadButton_B) && b.storage_review && !r->first_pick);
    assert(br_review_input(&b,HidNpadButton_B) && !b.storage_review);
    r->rows[1].bytes=3;
    r->incomplete=false;
    IzStorageReport report={0};
    br_files_usage(r,&report,"sdmc:/Games/Base.nsp",not_cancelled,NULL);
    assert(report.groups[IZ_STORAGE_UPDATES].bytes==3 && !report.groups[IZ_STORAGE_UPDATES].incomplete);
    assert(report.groups[IZ_STORAGE_DLC].bytes==3 && !report.groups[IZ_STORAGE_DLC].incomplete);
    assert(!access("sdmc:/Games/Base.nsp",F_OK) && !access("sdmc:/Games/Other/Base.nsp",F_OK));
    puts("PASS size/date/name ordering, pair selection, changed content, cancellation and separate update/DLC accounting");
    puts("PASS storage review, game and DLC association, copy hints, incomplete folders, symlinks and cancellation");
}
