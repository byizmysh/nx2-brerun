#define _GNU_SOURCE
#include "archive_inventory.h"
#include "install_layout.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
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
  char dir[]="/tmp/brerun-archives-XXXXXX";assert(mkdtemp(dir));
  uint64_t generation=0;assert(iz_library_cache_write(dir,list,8,&generation));
  IzLibraryEntry *restored=NULL;size_t count=0;uint64_t loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && loaded==generation && restored[7].parts==8);
  free(restored);
  char path[512];snprintf(path,sizeof path,"%s/index.1",dir);
  FILE *file=fopen(path,"r+b");assert(file);assert(fwrite("BRERIDX3",8,1,file)==1);fclose(file);
  restored=NULL;count=0;loaded=0;
  assert(iz_library_cache_read(dir,&restored,&count,&loaded));
  assert(count==8 && restored[7].parts==0);
  free(restored);remove(path);rmdir(dir);
  puts("archive inventory passed");
}
