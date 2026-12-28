// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

// Remember which journals were actually checked. Never silently change to
// a previous recovery phase if the live record disappears mid-operation.
enum {
    BR_RECORD_ACTIVE = 1, BR_RECORD_PREVIOUS = 2,
    BR_RECORD_LAYERED = 4, BR_RECORD_OLD = 8
};
typedef struct {
    int records;
    uLong checksum;
    const char *failed_step; // transient, never serialized
} BrRecoverySelection;

// Keep an independent expected copy until the file actually on SD has been
// read back. Comparing only the phase and donor cannot protect a changed path.
typedef struct {
    char text[4096];
    size_t size;
    bool failed;
} BrJournalText;

static inline bool br_journal_field(const char *text, size_t room) {
    return memchr(text,0,room) && !strpbrk(text,"\t\r\n");
}

static inline void br_journal_add(BrJournalText *record, const char *format, ...)
    __attribute__((format(printf,2,3)));
static inline void br_journal_add(BrJournalText *record, const char *format, ...) {
    if (record->failed) return;
    const size_t room=sizeof record->text-record->size;
    va_list args;
    va_start(args,format);
    const int n=vsnprintf(record->text+record->size,room,format,args);
    va_end(args);
    if (n<0 || (size_t)n>=room) record->failed=true;
    else record->size+=(size_t)n;
}

// Keep report-only metadata optional on a file return. During a save swap
// the attempt also identifies rollback receipts and must be covered.
static inline void br_journal_seal(BrJournalText *record, size_t report_at, size_t report_end, int saves) {
    char last[32];
    int n=snprintf(last,sizeof last,"saves\t%d\n",saves);
    if (record->failed || report_at>report_end || report_end>record->size ||
        n<=0 || (size_t)n>=sizeof last) {
        record->failed=true;
        return;
    }
    if (saves) report_end=report_at;
    uLong sum=crc32(0,(const Bytef *)record->text,(uInt)report_at);
    sum=crc32(sum,(const Bytef *)record->text+report_end,(uInt)(record->size-report_end));
    sum=crc32(sum,(const Bytef *)last,(uInt)n);
    br_journal_add(record,"record_crc32\t%08lx\n%s",sum,last);
}

static inline bool br_journal_stage(const char *tmp, const BrJournalText *record) {
    if (record->failed || !record->size || record->size>=sizeof record->text) return false;
    struct stat status;
    if (!lstat(tmp,&status) ? !S_ISREG(status.st_mode) : errno!=ENOENT) return false;
    FILE *f=fopen(tmp,"wb");
    if (!f) return false;
    bool ok=fwrite(record->text,1,record->size,f)==record->size &&
        !ferror(f) && !fflush(f) && !fsync(fileno(f));
    if (fclose(f) || !ok) return false;
    if (lstat(tmp,&status) || !S_ISREG(status.st_mode) || status.st_size!=(off_t)record->size) return false;
    f=fopen(tmp,"rb");
    if (!f) return false;
    char bytes[512];
    for (size_t at=0;ok && at<record->size;) {
        size_t n=record->size-at;
        if (n>sizeof bytes) n=sizeof bytes;
        ok=fread(bytes,1,n,f)==n && !memcmp(bytes,record->text+at,n);
        at+=n;
    }
    ok=ok && fgetc(f)==EOF && feof(f) && !ferror(f);
    return !fclose(f) && ok;
}
