#define _GNU_SOURCE
#include "archive_inventory.h"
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

int main(void) {
  IzLibraryEntry list[9] = {0};
  const char *names[] = {"Games/a.nup", "nx2-relink/b.nup", "iz2s/modules/" IZ_INSTALL_FOLDER "/c.nup", "nx2-flow/games/d.nup", IZ_INSTALL_FOLDER "/games/e.nup", "nx2/f.nup", "switch/" IZ_INSTALL_FOLDER "/g.nup", "switch/nx2-relink/h.nup"};
  for(int i=0;i<8;i++){ strcpy(list[i].name,names[i]); list[i].nup=true; list[i].parts=i+1; list[i].bytes=4096; assert(iz_archive_inventory_root(list[i].name)==i); }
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
  strcpy(scanned[1].name,"nx2-flow/games/B [0100AABBCCDD0000].nsp");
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
  char dir[]="/tmp/brerun-archives-XXXXXX";assert(mkdtemp(dir));
  strcpy(list[7].nup_index, "36b2ac21354eed14976a4ce3a31cab4c0dc68f1bbbf4d55adef031319f318bc5");
  uint64_t generation=0;assert(iz_library_cache_write(dir,list,8,&generation));
  IzLibraryEntry *restored=NULL;size_t count=0;uint64_t loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && loaded==generation && restored[7].parts==8 && !strcmp(restored[7].nup_index,list[7].nup_index));
  free(restored);
  char path[512];snprintf(path,sizeof path,"%s/index.1",dir);
  make_v4_index(path, count);
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && restored[7].parts==8 && restored[7].nup_addons==NUP_ADDONS_UNKNOWN && !restored[7].nup_index[0]);
  free(restored);
  FILE *file=fopen(path,"r+b");assert(file);assert(fwrite("BRERIDX3",8,1,file)==1);fclose(file);
  restored=NULL;count=0;loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && restored[7].parts==0 && restored[7].nup_addons==NUP_ADDONS_UNKNOWN);
  free(restored);remove(path);
  list[0].nup_addons=NUP_ADDONS_PRESENT;
  list[1].nup_addons=NUP_ADDONS_NONE;
  assert(iz_library_cache_write(dir,list,8,&generation));
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(restored[0].nup_addons==NUP_ADDONS_PRESENT && restored[1].nup_addons==NUP_ADDONS_NONE);
  free(restored);snprintf(path,sizeof path,"%s/index.0",dir);remove(path);rmdir(dir);
  puts("archive inventory passed");
}
