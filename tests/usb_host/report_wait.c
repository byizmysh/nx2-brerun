// Exercise the read-only reader's real report ring and teardown with a virtual
// clock. Each event represents reports delivered by the USB service.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef unsigned Result;

#define HS_MAX_URB 4
#define REPORT_SLOT 0x18
#define WAIT_CANCEL_NS 2000
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
#define INVALID_HANDLE 0
typedef struct {
    bool outstanding, tm_made, bound;
    unsigned s, event, tm, pending_reports, xfer_id;
    u8 *data, *ring;
} Endpoint;
static Endpoint ep;
static u64 ticks;
static unsigned ev_count, ev_index, frees, waits;
static unsigned cancel_result;
static struct { u64 at; unsigned reports; } events[8];
static _Alignas(8) u8 ring[HS_MAX_URB * REPORT_SLOT], buffer[16];
static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, sizeof v); return v; }
static u64 rd64(const u8 *p) { u64 v; memcpy(&v, p, sizeof v); return v; }
static u64 armGetSystemTick(void) { return ticks; }
static u64 armTicksToNs(u64 n) { return n; }
static void deliver(unsigned reports) {
    for (unsigned i = 0; i < reports; ++i) {
        u32 id = 1;
        u64 bytes = 4096;
        memcpy(ring + i * REPORT_SLOT, &id, sizeof id);
        memcpy(ring + i * REPORT_SLOT + 16, &bytes, sizeof bytes);
    }
}
static Result svcWaitSynchronizationSingle(unsigned event, u64 remaining) {
    assert(event == 3 && remaining);
    ++waits;
    if (ev_index == ev_count || events[ev_index].at - ticks > remaining) {
        ticks += remaining;
        return 1;
    }
    ticks = events[ev_index].at;
    deliver(events[ev_index++].reports);
    return 0;
}
static void svcResetSignal(unsigned event) { assert(event == 3); }
static bool serviceIsActive(unsigned *s) { return *s != 0; }
static Result serviceDispatchIn(unsigned *s, unsigned cmd, u32 id) {
    assert(*s == 1 && cmd == 3 && id == 17);
    return cancel_result;
}
static void serviceClose(unsigned *s) { *s = 0; }
static void tmemClose(unsigned *tm) { assert(*tm == 2); *tm = 0; }
static void svcCloseHandle(unsigned event) { assert(event == 3); }
static void count_free(void *p) { assert(p == buffer || p == ring); ++frees; }

#define free count_free
#include "usb_report_functions.inc"
#undef free

static void begin(unsigned count) {
    ep = (Endpoint){.outstanding=true, .bound=true, .tm_made=true, .pending_reports=count,
                    .xfer_id=17, .s=1, .tm=2, .event=3, .data=buffer, .ring=ring};
    ticks = waits = frees = ev_count = ev_index = cancel_result = 0;
    memset(ring, 0, sizeof ring);
}
static void at(u64 when, unsigned reports) {
    assert(ev_count < 8);
    events[ev_count].at = when;
    events[ev_count++].reports = reports;
}
int main(void) {
    u32 bad = 0;
    u64 bytes = 0;
    begin(4);
    at(3000, 0); at(4000, 1); at(7000, 2); at(9500, 1);
    assert(finish_reports(&ep, 10000, &bad, &bytes));
    assert(!bad && bytes == 16384 && ticks == 9500 && !ep.outstanding);
    ep_release(&ep);
    assert(frees == 2);

    // Timeouts retain partial progress. The two remaining reports arrive
    // separately during Cancel. Both pages must become reusable.
    begin(4); bytes = 0;
    at(5000, 1); at(9500, 1); at(10500, 1); at(11500, 1);
    assert(!finish_reports(&ep, 10000, &bad, &bytes));
    assert(ticks == 10000 && bytes == 8192 && ep.pending_reports == 2 && ep.outstanding);
    ep_release(&ep);
    assert(ticks == 11500 && frees == 2 && !ep.outstanding);

    begin(3);
    at(1600, 1); at(2500, 1);
    ep_release(&ep);
    assert(ticks == WAIT_CANCEL_NS && ep.outstanding && ep.pending_reports == 2);
    assert(!frees && !ep.data && !ep.ring && !ep.s && !ep.tm && !ep.event);

    begin(1);
    cancel_result = 1;
    deliver(1);
    ep_release(&ep);
    assert(!waits && !ep.outstanding && frees == 2);

    begin(1);
    cancel_result = 1;
    ep_release(&ep);
    assert(!waits && ep.outstanding && !frees);
}
