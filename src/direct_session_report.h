// SPDX-License-Identifier: GPL-2.0-only
#ifndef BR_SESSION_REPORT_H
#define BR_SESSION_REPORT_H
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>

// Two bounded checkpoints per title. Paths are derived locally, never read from a report.
typedef struct {
    uint64_t title, host, serial;
    uint32_t format, seconds, calls, size, samples, timing, peak_kib, limit_kib;
    uint32_t profile, display, requested, active, render, fsr, classic, state;
    uint32_t settings, room_hint; // 64-bit ABI: previously padding before read_bytes.
    uint64_t read_bytes, read_us, revision;
    uint32_t hz, vrr;
    uint32_t reads, pauses, worst_ms, read_errors, hits, misses;
    uint32_t previous_p95, previous_worst, previous_hits, previous_misses;
    uint32_t checksum;
    uint32_t power; // Four bytes of unused tail padding in the original 176-byte report.
} BrRun;
enum { BR_RUN_MAGIC=0x32524e42, BR_RUN_CHECKPOINT, BR_RUN_END, BR_RUN_FAULT, BR_RUN_POWER_MAGIC=0x33524e42 };
enum { BR_RUN_CHARGING=1, BR_RUN_RESTART=2 };
static inline uint32_t br_run_sum(const BrRun *r) {
    uint32_t sum=2166136261u;
    for (size_t i=0;i<offsetof(BrRun,checksum);++i)
        sum=(sum^((const unsigned char *)r)[i])*16777619u;
    return r->format==BR_RUN_POWER_MAGIC ? (sum^r->power)*16777619u : sum;
}
static inline bool br_run_valid(const BrRun *r) {
    return (r->format==BR_RUN_MAGIC || (r->format==BR_RUN_POWER_MAGIC &&
        !(r->power&~(BR_RUN_CHARGING|BR_RUN_RESTART)))) && r->serial && r->title && r->profile<4 &&
        r->display<=2 && r->classic<=1 && r->requested<=120 && r->active<=121 &&
        r->render<=2160 && (r->fsr&255)<8 && (r->fsr>>8)<=1200 && r->samples<=1536 && (r->timing&65535)<=256 &&
        (r->timing>>16)<=1536 && r->peak_kib<=r->limit_kib && r->limit_kib<=16777216 &&
        r->revision<=UINT64_C(0x100000000) && r->hz<=240 && r->vrr<=1 && r->pauses<=r->reads && r->previous_p95<=256 && r->state>=BR_RUN_CHECKPOINT && r->state<=BR_RUN_FAULT &&
        r->checksum==br_run_sum(r);
}
static inline bool br_run_path(char *file,size_t cap,const char *data,unsigned slot) {
    int n=snprintf(file,cap,"%s/direct-run.%u",data,slot);
    return n>0 && (size_t)n<cap;
}
// A single intact checkpoint suffices for diagnostics. A missing or broken
// peer could be a newer fault report, so do not authorize a smaller heap
// from that fallback. Check both serials in the existing two-file pass.
static inline BrRun br_run_read_checked(const char *data,uint64_t title,bool classic,bool *consecutive) {
    BrRun best; memset(&best,0,sizeof best);
    uint64_t serial[2] = {0};
    for (unsigned i=0;i<2;++i) {
        char path[832];
        struct stat st;
        if (!br_run_path(path,sizeof path,data,i) || lstat(path,&st) ||
            !S_ISREG(st.st_mode) || st.st_size!=(off_t)sizeof best) continue;
        FILE *f=fopen(path,"rb");
        if (!f) continue;
        BrRun r;
        bool ok=fread(&r,1,sizeof r,f)==sizeof r && !ferror(f);
        if (ok && r.format==BR_RUN_MAGIC) r.power=0; // Legacy padding was never checksummed.
        if (!fclose(f) && ok && br_run_valid(&r) && r.title==title && r.classic==classic &&
            (r.serial&1)==i) {
            serial[i]=r.serial;
            if (r.serial>best.serial) best=r;
        }
    }
    if (consecutive)
        *consecutive = best.serial > 1 && serial[(best.serial&1)^1] == best.serial-1;
    return best;
}
static inline BrRun br_run_read(const char *data,uint64_t title,bool classic) {
    return br_run_read_checked(data,title,classic,NULL);
}
static inline bool br_run_save(const char *data,BrRun *r) {
    BrRun next=*r;
    ++next.serial;
    next.format=next.power ? BR_RUN_POWER_MAGIC : BR_RUN_MAGIC;
    next.checksum=br_run_sum(&next);
    char path[832];
    struct stat st;
    if (!br_run_valid(&next) || !br_run_path(path,sizeof path,data,next.serial&1) ||
        (lstat(path,&st) ? errno!=ENOENT : !S_ISREG(st.st_mode))) return false;
    FILE *f=fopen(path,"wb");
    if (!f) return false;
    bool ok=fwrite(&next,1,sizeof next,f)==sizeof next && !fflush(f);
    if (fclose(f) || !ok) return false;
    *r=next;
    return true;
}
#endif
