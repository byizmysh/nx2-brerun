#include "game_activity.h"
#include "direct_trace.h"
#include <assert.h>
#include <unistd.h>

int main(void) {
    BrActivitySession s;
    BrActivityPage p={0};
    const uint64_t user[]={7,42}, another[]={44,6}, own[]={0,0};
    assert(!mkdir("title",0700));
    br_activity_begin(&s,"title",1,user,100);
    assert(s.ready && !br_activity_save(&s,"title",0));
    br_activity_poll(&s,2100);
    assert(br_activity_save(&s,"title",1800));
    br_activity_poll(&s,90100); // suspended
    br_activity_poll(&s,92100);
    assert(br_activity_save(&s,"title",3800));
    assert(br_activity_read("title",1,&p.book));
    assert(p.book.rows[1].observed_ms==4000 && p.book.rows[1].sessions==1);
    assert(!br_activity_read("title",2,&p.book) && !p.book.serial);
    br_activity_begin(&s,"title",1,another,0);
    br_activity_poll(&s,2700);
    assert(br_activity_save(&s,"title",1400));
    br_activity_begin(&s,"title",1,own,0);
    br_activity_poll(&s,700);
    assert(br_activity_save(&s,"title",0));
    assert(br_activity_read("title",1,&p.book) && p.book.count==3);
    assert(br_activity_total(&p) && p.total.sessions==3 && p.total.observed_ms==7400 && p.total.presented_ms==5200);
    assert(p.book.rows[0].sessions==1 && p.book.rows[2].uid[1]==6);
    // Truncation recovers a complete previous record. Never follow a link
    // from an activity path or alter the data it points to.
    assert(!truncate("title/activity-v1.0",5));
    assert(!br_activity_read("title",1,&p.book) && p.book.serial==3);
    assert(!unlink("title/activity-v1.0") && !symlink("activity-v1.1","title/activity-v1.0"));
    br_activity_begin(&s,"title",1,user,0);
    assert(!br_activity_save(&s,"title",5500));
    assert(!br_activity_read("title",1,&p.book) && p.book.serial==3);
    p.book.rows[1].presented_ms=UINT64_MAX;
    p.book.checksum=br_activity_sum(&p.book);
    assert(!br_activity_valid(&p.book,1,1));
    assert(!truncate("title/activity-v1.1",5));
    br_activity_begin(&s,"title",1,own,0);
    assert(!s.ready);
    br_trace_begin(0,0);
    br_trace_present(5);
    br_trace_present(10);
    assert(!br_activity_frames());
    br_trace_return();
    br_trace_present(30); br_trace_return();
    br_trace_present(9030); br_trace_return(); // loading
    br_trace_present(9040); br_trace_return();
    assert(br_activity_frames()==30);
    br_trace_begin(10000,0);
    assert(!br_activity_frames());
    puts("PASS per-profile Direct activity, frame returns, sleep, repeated checkpoints, corrupt peers and symlinks");
}
