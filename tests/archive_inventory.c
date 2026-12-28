#define _GNU_SOURCE
#include "archive_inventory.h"
#include "duplicate_review.h"
#include "archive_actions.h"
#include "install_layout.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* v3 through v5 stored fixed 712-byte records after the 24-byte header.
   Strip the v6 digest and padding from each record to exercise real old files. */
static void make_v4_index(const char *path, size_t count) {
  enum { HEADER = 24, OLD_RECORD = 712 };
  FILE *file = fopen(path, "r+b");
  assert(file && !fseek(file, 0, SEEK_END));
  const long length = ftell(file);
  assert(length > HEADER && (length - HEADER) % (long)count == 0);
  const long stride = (length - HEADER) / (long)count;
  assert(stride >= OLD_RECORD + NUP_INDEX_HEX_SIZE);
  for (size_t i = 0; i < count; ++i) {
    unsigned char record[OLD_RECORD];
    assert(!fseek(file, HEADER + (long)i * stride, SEEK_SET) && fread(record, sizeof record, 1, file) == 1);
    assert(!fseek(file, HEADER + (long)i * OLD_RECORD, SEEK_SET) && fwrite(record, sizeof record, 1, file) == 1);
  }
  assert(!fseek(file, 0, SEEK_SET) && fwrite("BRERIDX4", 8, 1, file) == 1 && !fflush(file));
  assert(!ftruncate(fileno(file), HEADER + (long)count * OLD_RECORD) && !fclose(file));
}

static void test_update_cannot_hide_base(void) {
  const char *names[] = {
    "Games/Switch1/Astral Chain [01007300020FA000].nsp.update.nsp",
    "Games/Switch1/Astral Chain [01007300020FA800][v123].nsp",
    "Games/Switch1/Astral Chain [01007300020FA000].nsp.update.nsz.001",
  };
  const uint64_t id=UINT64_C(0x01007300020FA000);
  for(unsigned n=0; n<3; ++n) for (unsigned order=0;order<2;++order) for(unsigned off=0;off<2;++off) {
    IzLibraryEntry base = {.switch1=true, .title_id=id, .bytes=10344357116ULL,
      .name="Games/Switch1/Astral Chain [01007300020FA000].nsp", .needs_exefs=off};
    IzLibraryEntry patch = {.switch1=true, .bytes=197324560, .title_id=iz_library_archive_tag(names[n])};
    strcpy(patch.name,names[n]);
    IzLibraryEntry cards[2]; cards[order]=base; cards[1-order]=patch;
    IzLibraryEntry sources[2]={cards[0],cards[1]};
    assert(iz_library_filter_switch1(cards,2)==1);
    assert(!strcmp(cards[0].name,base.name) && cards[0].needs_exefs==off);
    IzArchiveExcluded excluded;
    assert(iz_archive_inventory_excluded(sources,2,cards,1,&excluded,1)==1);
    assert(excluded.reason==IZ_ARCHIVE_EXCLUDED_UPDATE && !strcmp(excluded.entry.name,patch.name));
  }
}

static bool cancel_comparison(void *user) { return --*(int*)user<=0; }
static void test_kept_source(void) {
    IzLibraryEntry base={.switch1=true,.title_id=UINT64_C(0x0100000012345000),.bytes=4,.name="Games/test.nsp"};
    assert(br_archive_actions(&base,false,false)==(BR_PREPARE|BR_PARTS));
    assert(!br_archive_actions(&base,true,false) && !br_archive_actions(&base,false,true));
    IzArchiveExcluded other={.entry=base,.reason=IZ_ARCHIVE_EXCLUDED_DUPLICATE};
    Duplicate d;
    const char *extensions[]={"nsp","xci","nsz"};
    for (unsigned i=0;i<3;i++) {
        snprintf(base.name,sizeof base.name,"Games/game.%s",extensions[i]);
        snprintf(other.entry.name,sizeof other.entry.name,"Games/old.%s",extensions[i]);
        assert(br_review_list(&d,1,&base,1,&other,1)==1 && !strcmp(d.keep,base.name));
        other.entry.collection=true;
        assert(!br_review_list(&d,1,&base,1,&other,1));
        other.entry.collection=false;
        other.entry.split=true;
        assert(!br_review_list(&d,1,&base,1,&other,1));
        other.entry.split=false;
    }
    strcpy(other.entry.name,"Games/game.update.nsz");
    assert(!br_review_list(&d,1,&base,1,&other,1));
    strcpy(other.entry.name,"Games/old.nsz");
    assert(br_archive_actions(&base,false,false)==(BR_PREPARE|BR_PARTS|BR_CONVERT));
    base.collection=true;
    assert(br_archive_actions(&base,false,false)==BR_PREPARE);
    base.collection=false;
    other.reason=IZ_ARCHIVE_EXCLUDED_DLC;
    assert(!br_review_list(&d,1,&base,1,&other,1));
    other.reason=IZ_ARCHIVE_EXCLUDED_DUPLICATE;
    assert(!br_review_list(&d,1,NULL,0,&other,1));
    assert(!br_review_list(&d,1,&base,SIZE_MAX,&other,1));
    char temp[]="/tmp/brerun-match-XXXXXX",cwd[4096];
    assert(getcwd(cwd,sizeof cwd) && mkdtemp(temp) && !chdir(temp));
    assert(!mkdir("sdmc:",0700));
    const char *a="sdmc:/one.xci",*b="sdmc:/two.xci";
    for (int i=0;i<2;i++) {
        FILE *f=fopen(i?b:a,"wb"); assert(f && fwrite("abcd",1,4,f)==4 && !fclose(f));
    }
    int checks=10;
    assert(br_review_match(a,b,4,cancel_comparison,NULL,&checks));
    checks=2;assert(!br_review_match(a,b,4,cancel_comparison,NULL,&checks));
    checks=10;assert(!br_review_match(a,a,4,cancel_comparison,NULL,&checks));
    FILE *f=fopen(b,"wb");assert(f && fwrite("abce",1,4,f)==4 && !fclose(f));
    assert(!br_review_match(a,b,4,cancel_comparison,NULL,&checks));
    assert(!br_review_match(a,b,3,cancel_comparison,NULL,&checks));
    assert(!unlink(b) && !symlink("one.xci",b));
    assert(!br_review_match(a,b,4,cancel_comparison,NULL,&checks));
    assert(!unlink(b) && !unlink(a) && !rmdir("sdmc:") && !chdir(cwd) && !rmdir(temp));
    puts("PASS kept source, exact comparison, cancellation, mismatch, link, shared XCI and DLC");
}
int main(void) {
  test_kept_source();
  IzLibraryEntry candidate={.title_id=1,.nup=true,.layered_prepared=true,.nup_addons=NUP_ADDONS_NONE,
      .bytes=20,.name="Games/test.nup",.nup_index="abc"};
  IzArchiveExcluded other[6];
  for (int i=0;i<6;i++) other[i]=(IzArchiveExcluded){.entry=candidate,.reason=IZ_ARCHIVE_EXCLUDED_DUPLICATE};
  strcpy(other[0].entry.name,"games/TEST.nup"); // same file on FAT
  for (int i=1;i<6;i++) other[i].entry.name[6]+=i;
  other[1].entry.nup_addons=NUP_ADDONS_UNKNOWN;
  other[2].entry.incomplete=true;
  other[3].reason=IZ_ARCHIVE_EXCLUDED_UPDATE;
  other[4].entry.layered_prepared=false;
  other[5].entry.bytes=21;
  Duplicate choices[7];
  assert(br_review_list(choices,7,&candidate,1,other,6)==2);
  assert(br_review_bytes(choices,2,false)==41 && br_review_bytes(choices,2,true)==0);
  choices[1].marked=true;
  assert(br_review_bytes(choices,2,true)==21);
  choices[1].game.bytes=UINT64_MAX;
  assert(br_review_bytes(choices,2,false)==UINT64_MAX);
  test_update_cannot_hide_base();
  IzLibraryEntry mixed[]={
    {.name="Games/Blasphemous [0100698009C6E000].nsz",.switch1=true},
    {.name="Games/Blasphemous [DLC The Golden Burden] [0100698009C6F001][v0].nsp",.switch1=true}
  };
  IzLibraryEntry copy[2]={mixed[0],mixed[1]};
  IzArchiveExcluded addon;
  assert(iz_library_filter_switch1(mixed,2)==1 && !strcmp(mixed[0].name,copy[0].name));
  assert(iz_archive_inventory_excluded(copy,2,mixed,1,&addon,1)==1 && addon.reason==IZ_ARCHIVE_EXCLUDED_DLC);
  IzLibraryEntry list[9] = {0};
  const char *names[] = {"Games/a.nup", "nx2-relink/b.nup", "iz2s/modules/" IZ_INSTALL_FOLDER "/c.nup", IZ_INSTALL_FOLDER "/games/e.nup", "nx2/f.nup", "switch/" IZ_INSTALL_FOLDER "/g.nup", "switch/nx2-relink/h.nup"};
  for(int i=0;i<7;i++){ strcpy(list[i].name,names[i]); list[i].nup=true; list[i].parts=i+1; list[i].bytes=4096; assert(iz_archive_inventory_root(list[i].name)==i); }
  strcpy(list[7].name,"Games/d.nup");list[7].nup=true;list[7].parts=8;list[7].bytes=4096;
  strcpy(list[8].name,"Games/loose");list[8].loose=true;
  size_t indices[9];assert(iz_archive_inventory_collect(list,9,indices,9)==8);
  for(int i=0;i<8;i++)assert(indices[i]==(size_t)i);
  assert(!strcmp(iz_archive_inventory_format(&list[0]),"NUP"));
  list[0].incomplete=true;assert(iz_archive_inventory_state(&list[0])==IZ_ARCHIVE_INCOMPLETE);
  list[0].incomplete=false;list[0].layered_prepared=true;assert(iz_archive_inventory_state(&list[0])==IZ_ARCHIVE_PREPARED);
  list[0].layered_prepared=false;list[0].needs_exefs=true;assert(iz_archive_inventory_state(&list[0])==IZ_ARCHIVE_NEEDS_IMPORT);
  assert(iz_archive_inventory_move(0,8,-1)==0);
  assert(iz_archive_inventory_move(0,8,7)==7);
  assert(iz_archive_inventory_move(7,8,7)==7);
  assert(iz_archive_inventory_move(7,8,-7)==0);
  assert(iz_archive_inventory_move(3,8,1)==4);
  assert(iz_archive_inventory_move(3,0,1)==0);
  assert(iz_archive_inventory_root("nx2-bad/z.nup")==-1);
  IzLibraryEntry scanned[4] = {0}, visible[4] = {0};
  strcpy(scanned[0].name,"Games/A [0100AABBCCDD0000].nsp");
  scanned[0].switch1=true;scanned[0].bytes=100;scanned[0].title_id=UINT64_C(0x0100AABBCCDD0000);
  strcpy(scanned[1].name,IZ_INSTALL_FOLDER "/games/B [0100AABBCCDD0000].nsp");
  scanned[1].switch1=true;scanned[1].bytes=100;scanned[1].title_id=scanned[0].title_id;
  strcpy(scanned[2].name,"switch/" IZ_INSTALL_FOLDER "/Game.update.nsp");
  scanned[2].switch1=true;scanned[2].bytes=50;
  strcpy(scanned[3].name,"nx2/test.nup");scanned[3].nup=true;scanned[3].bytes=75;
  memcpy(visible,scanned,sizeof(scanned));
  size_t launchable=iz_library_filter_switch1(visible,4);
  assert(launchable==2 && !strcmp(visible[0].name,scanned[0].name) && !strcmp(visible[1].name,scanned[3].name));
  IzArchiveExcluded excluded[4] = {0};
  assert(iz_archive_inventory_excluded(scanned,4,visible,launchable,excluded,4)==2);
  assert(!strcmp(excluded[0].entry.name,scanned[1].name) && excluded[0].reason==IZ_ARCHIVE_EXCLUDED_DUPLICATE);
  assert(!strcmp(excluded[1].entry.name,scanned[2].name) && excluded[1].reason==IZ_ARCHIVE_EXCLUDED_UPDATE);
  assert(iz_archive_inventory_excluded(scanned,4,visible,launchable,NULL,0)==2);
  IzLibraryEntry usb_romfs[2] = {scanned[0], {.title_id=scanned[0].title_id, .loose=true, .layered_only=true}};
  strcpy(usb_romfs[1].name,"Games/Switch1/USB Imports/A - RomFS");
  assert(iz_library_filter_switch1(usb_romfs,2)==2);
  /* A background refresh can reorder visible games and excluded rows while
     the archive dialog is open. Its selected path must survive that swap. */
  size_t refreshed_indices[] = {0,1,2,3};
  assert(iz_archive_inventory_find(visible,launchable,excluded,2,refreshed_indices,4,
                                   scanned[2].name,0)==3);
  assert(iz_archive_inventory_find(visible,launchable,excluded,2,refreshed_indices,4,
                                   "Games/removed.nsp",8)==3);
  assert(iz_archive_inventory_find(visible,launchable,excluded,2,NULL,0,
                                   scanned[2].name,0)==0);
  IzLibraryEntry content[6] = {
    {.nup=true,.title_id=1,.nup_addons=NUP_ADDONS_PRESENT}, {.loose=true,.title_id=2}, {.switch1=true,.title_id=3},
    {.nup=true,.title_id=4,.incomplete=true}, {.nup=true}, {.title_id=5}
  };
  size_t content_indices[6];
  assert(iz_content_inventory_collect(content,6,content_indices,6)==3);
  assert(content_indices[0]==0 && content_indices[1]==1 && content_indices[2]==2);
  assert(iz_content_inventory_collect(content,6,content_indices,1)==1);
  assert(iz_content_inventory_collect(content,6,NULL,0)==0);
  content[0].nup_addons=NUP_ADDONS_NONE;
  assert(iz_content_inventory_collect(content,6,content_indices,6)==2 && content_indices[0]==1);
  content[0].nup_addons=NUP_ADDONS_UNKNOWN;
  assert(iz_content_inventory_collect(content,6,content_indices,6)==2);
  IzLibraryEntry untagged[] = {
    {.switch1=true, .name="Games/Title.nsz", .needs_exefs=true},
    {.switch1=true, .name="Games/Title.nsz.update.nsp"},
    {.switch1=true, .name="Games/Title [0100AABBCCDD0800].nsz"},
    {.switch1=true, .name="Games/Other.nsz.001", .incomplete=true},
  };
  assert(iz_content_inventory_collect(untagged,4,content_indices,6)==1 && content_indices[0]==0);
  char dir[]="/tmp/brerun-archives-XXXXXX";assert(mkdtemp(dir));
  strcpy(list[7].nup_index, "36b2ac21354eed14976a4ce3a31cab4c0dc68f1bbbf4d55adef031319f318bc5");
  list[3].title_id=UINT64_C(0x0100000000100000);
  list[4].title_id=UINT64_C(0x0400000000100000);
  list[4].switch2_edition=true; list[4].source_key=817;
  uint64_t generation=0;assert(iz_library_cache_write(dir,list,8,&generation));
  IzLibraryEntry *restored=NULL;size_t count=0;uint64_t loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && loaded==generation && restored[7].parts==8 && !strcmp(restored[7].nup_index,list[7].nup_index));
  assert(!br_second_generation(&restored[3]) && restored[3].nup && !restored[3].switch1);
  assert(br_second_generation(&restored[4]) && restored[4].switch2_edition && restored[4].source_key==817);
  free(restored);
  char path[512];snprintf(path,sizeof path,"%s/index.1",dir);
  FILE *v8=fopen(path,"r+b");assert(v8 && fwrite("BRERIDX8",8,1,v8)==1 && !fclose(v8));
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && !restored[4].source_key && restored[4].title_id==list[4].title_id);
  free(restored);
  make_v4_index(path, count);
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && restored[7].parts==8 && restored[7].nup_addons==NUP_ADDONS_UNKNOWN && !restored[7].nup_index[0]);
  free(restored);
  FILE *file=fopen(path,"r+b");assert(file);assert(fwrite("BRERIDX3",8,1,file)==1);fclose(file);
  restored=NULL;count=0;loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && restored[7].parts==0 && restored[7].nup_addons==NUP_ADDONS_UNKNOWN);
  free(restored);remove(path);
  char title[8];
  assert(br_display_copy(title,sizeof title,"日本語")==6 && !strcmp(title,"日本"));
  assert(br_display_copy(title,sizeof title,"game 🧭")==5 && !strcmp(title,"game "));
  char fixed[16]; memcpy(fixed,"1234567890123456",sizeof fixed);
  assert(br_display_copy_n(list[7].display_version,sizeof list[7].display_version,fixed,sizeof fixed)==16);
  list[0].nup_addons=NUP_ADDONS_PRESENT;
  list[1].nup_addons=NUP_ADDONS_NONE;
  assert(iz_library_cache_write(dir,list,8,&generation));
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(!strcmp(restored[7].display_version,"1234567890123456"));
  memset(list[7].title,'x',sizeof list[7].title);
  assert(!iz_library_cache_write(dir,list,8,&generation) && generation==loaded);
  list[7].title[0]=0;
  memset(list[7].display_version,'y',sizeof list[7].display_version);
  assert(!iz_library_cache_write(dir,list,8,&generation) && generation==loaded);
  assert(restored[0].nup_addons==NUP_ADDONS_PRESENT && restored[1].nup_addons==NUP_ADDONS_NONE);
  free(restored);snprintf(path,sizeof path,"%s/index.0",dir);remove(path);rmdir(dir);
  puts("archive inventory passed");
}
