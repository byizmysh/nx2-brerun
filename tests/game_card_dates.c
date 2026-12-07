#include "game_card.h"
#include "save_backup.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#define KAI "sdmc:/switch/nx2-brerun"
#define IZ "sdmc:/iz2s/modules/nx2-brerun"
#define GAME "/contents/0100000000001000"
#define SLOT GAME "/saves/slot-2"
#define BACKUPS GAME "/backups/slot-2"
#define UID "/0123456789abcdef0123456789abcdef"
#define MARK "sdmc:/iz2s/iz2sciv-sd-manifest.json"
static const IzLibraryEntry game = {.switch1 = true, .title_id = UINT64_C(0x0100000000001000)};
static bool bounded(void *p) { return --*(int *)p > 0; }

static IzCardTimes times_for(const char *self, const char *expected) {
    char dir[IZ_HISTORY_PATH];
    IzGameCardDetails card = {.slot = 2};
    assert(iz_title_data_path(self,game.title_id,"nsz-","-layeredfs",true,dir,sizeof dir));
    assert(snprintf(card.slot_path,sizeof card.slot_path,"%s/saves/slot-2",dir)<(int)sizeof card.slot_path);
    assert(!strcmp(card.slot_path,expected));
    IzCardTimes dates;
    iz_game_card_times(self,&game,&card,NULL,NULL,&dates);
    return dates;
}
static void publish(const char *slot,const char *name,const char *suffix,time_t when) {
    char backup[512],marker[544];
    assert(iz_snapshot_layered_saves(slot,name,backup,sizeof backup)==IZ_SAVE_BACKUP_DONE);
    assert(snprintf(marker,sizeof marker,"%s%s",backup,suffix)<(int)sizeof marker);
    assert(!utime(marker,&(struct utimbuf){when,when}));
}

int main(void) {
    IzCardTimes dates = times_for(KAI "/loader.nro",KAI SLOT);
    assert(dates.modified.state==IZ_CARD_TIME_FOUND && dates.modified.when==100);
    assert(dates.snapshot.state==IZ_CARD_TIME_EMPTY);
    assert(!mkdir(KAI BACKUPS "/unmarked-000",0777));
    dates=times_for(KAI "/loader.nro",KAI SLOT); assert(dates.snapshot.state==IZ_CARD_TIME_UNCONFIRMED);
    publish(KAI SLOT,"0011223344556677",".managed",16500);
    publish(IZ SLOT,"manual-0000000000000055",".verified",17500);
    dates=times_for(KAI "/loader.nro",KAI SLOT);
    assert(dates.modified.when==100 && dates.snapshot.state==IZ_CARD_TIME_FOUND && dates.snapshot.when==17500);
    FILE *f=fopen(MARK,"wb");
    assert(f && fputs("{\"format\":\"iz2sciv.sd.v1\"}",f)>=0 && !fclose(f));
    dates=times_for(IZ "/launcher.nro",IZ SLOT);
    assert(dates.modified.state==IZ_CARD_TIME_FOUND && dates.modified.when==200 && dates.snapshot.when==17500);
    assert(!symlink("missing",IZ SLOT UID "/child/broken"));
    dates=times_for(IZ "/launcher.nro",IZ SLOT);
    assert(dates.modified.state==IZ_CARD_TIME_UNKNOWN && dates.modified.when==0 && dates.snapshot.when==17500);
    int left=4;time_t latest=1;
    assert(!iz_save_slot_modified(KAI SLOT,&latest,bounded,&left) && !latest && left==0);
    left=32;
    assert(!iz_save_slot_modified(KAI GAME "/saves/slot-8",&latest,bounded,&left) && !latest && left==0);
    char receipt[] = IZ BACKUPS "/manual-0000000000000055-000.verified";
    assert(!unlink(receipt));
    f=fopen(receipt,"wb"); assert(f && fputs("incomplete",f)>=0 && !fclose(f));
    dates=times_for(IZ "/launcher.nro",IZ SLOT);
    assert(dates.snapshot.state==IZ_CARD_TIME_UNKNOWN && !dates.snapshot.when);
    assert(iz_save_slot_modified(KAI GAME "/saves/slot-6",&latest,NULL,NULL) && !latest);
    assert(!unlink(IZ SLOT UID "/child/broken"));
    assert(!unlink(IZ SLOT UID "/child/progress"));
    dates=times_for(IZ "/launcher.nro",IZ SLOT);
    assert(dates.modified.state==IZ_CARD_TIME_EMPTY);
    puts("Slot data uses file mtimes; verified automatic and manual snapshots span both installs. Pending, partial, orphan and unmarked generations, cancellation, unreadable and empty slots passed.");
}
