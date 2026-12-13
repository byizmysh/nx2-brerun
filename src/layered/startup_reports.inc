// Native LayeredFS only. Use the same read-only report interface as the
// runtime, with a separate time filter and no assumption about the error family.
// Only numeric codes and seconds relative to the request may leave this reader.
#include <stdio.h>
#include <stdlib.h>

enum { ReportRows = 50, ReportStride = 0x70, ReportHeader = 4096, ReportReads = 8 };
typedef struct {
    uint8_t list[8 + ReportRows * ReportStride];
    uint8_t header[ReportHeader];
} StartupBuffers;

// ErrorCode is a nine-character MessagePack string. Accept fixed and
// length-prefixed strings, never an arbitrary substring from a longer value.
static size_t report_string9(const uint8_t *p, size_t n) {
    if (n >= 10 && p[0] == 0xa9) return 1;
    if (n >= 11 && p[0] == 0xd9 && p[1] == 9) return 2;
    if (n >= 12 && p[0] == 0xda && !p[1] && p[2] == 9) return 3;
    return 0;
}

static bool startup_code(const uint8_t *p, size_t got, char code[10]) {
    if (!p || got > ReportHeader) return false;
    for (size_t i = 0; i + 19 <= got; ++i) {
        size_t key = report_string9(p+i, got-i);
        // A raw key may also begin the record or follow zero padding.
        if (!key && i && p[i-1]) continue;
        if (memcmp(p+i+key, "ErrorCode", 9)) continue;
        size_t off = i+key+9;
        size_t prefix = report_string9(p+off, got-off);
        if (!prefix) continue;
        const uint8_t *value = p+off+prefix;
        bool valid = value[0] != '0' && value[4] == '-';
        for (size_t j = 0; j < 9; ++j)
            if (j != 4 && (value[j] < '0' || value[j] > '9')) valid = false;
        if (!valid) continue;
        memcpy(code, value, 9);
        code[9] = 0;
        return true;
    }
    return false;
}

static bool read_startup_header(Service *reports, const uint8_t *row, StartupBuffers *buf, char code[10]) {
    Service entry = {0};
    if (R_FAILED(serviceDispatch(reports, 0, .out_num_objects = 1, .out_objects = &entry))) return false;
    struct { uint8_t id[20]; } request;
    memcpy(request.id, row+4, sizeof request.id);
    bool found = false;
    if (R_SUCCEEDED(serviceDispatchIn(&entry, 0, request))) {
        uint32_t got = 0;
        memset(buf->header, 0, sizeof buf->header);
        if (R_SUCCEEDED(serviceDispatchOut(&entry, 1, got,
                .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                .buffers = {{buf->header, sizeof buf->header}})))
            found = startup_code(buf->header, got, code);
        serviceDispatch(&entry, 4);
    }
    serviceClose(&entry);
    return found;
}

static int startup_summary(Service *reports, StartupBuffers *buf, char *text, size_t room,
                           int64_t first, int64_t last) {
    uint32_t count;
    memcpy(&count, buf->list, sizeof count);
    if (count > ReportRows) return -1;
    unsigned matched = 0, missing = 0, codes = 0, undated = 0;
    char values[72] = "";
    size_t used = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *row = buf->list + 8 + i*ReportStride;
        int64_t when;
        memcpy(&when, row+0x40, sizeof when);
        if (when <= 0) { ++undated; continue; }
        if (when < first || when > last) continue;
        if (++matched > ReportReads) continue;
        char code[10];
        if (!read_startup_header(reports, row, buf, code)) { ++missing; continue; }
        if (++codes > 3) continue;
        int n = snprintf(values+used, sizeof values-used, "%s%s (+%us)",
                         used ? ", " : "", code, (unsigned)(when-first));
        if (n < 0 || (size_t)n >= sizeof values-used) return -1;
        used += (size_t)n;
    }
    int n;
    if (codes)
        n = snprintf(text, room, "%s. %u reports in window%s.", values, matched,
                     codes > 3 || missing || matched > ReportReads || undated ? " (partial)" : "");
    else if (matched)
        n = snprintf(text, room, "%u reports in window. No readable code in %u headers.", matched, missing);
    else if (undated)
        n = snprintf(text, room, "No dated match. %u of %u reports lack a usable time.", undated, count);
    else
        n = snprintf(text, room, "No report in the first %us among %u recent entries.", (unsigned)(last-first), count);
    return n < 0 || (size_t)n >= room ? -1 : codes ? IZ_REPORT_CODE : IZ_REPORT_COVERAGE;
}

int iz_read_startup_fault(char *text, size_t room, int64_t first, int64_t last) {
    if (!text || !room) return -1;
    *text = 0;
    if (first <= 0 || last < first || last-first > 120) return -1;
    StartupBuffers *buf = calloc(1, sizeof *buf);
    if (!buf) return -1;
    Service reports = {0}, manager = {0};
    int result = -1;
    if (R_SUCCEEDED(smGetService(&reports, "erpt:r"))) {
        if (R_SUCCEEDED(serviceDispatch(&reports, 1, .out_num_objects = 1, .out_objects = &manager))) {
            const uint32_t type = 2;
            if (R_SUCCEEDED(serviceDispatchIn(&manager, 0, type,
                .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                .buffers = {{buf->list, sizeof buf->list}})))
                result = startup_summary(&reports, buf, text, room, first, last);
            serviceClose(&manager);
        }
        serviceClose(&reports);
    }
    free(buf);
    if (result < 0) *text = 0;
    return result;
}
