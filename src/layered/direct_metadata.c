#include "direct_metadata.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static bool decimal(const char *text, uint64_t limit, uint64_t *out) {
    if (*text < '0' || *text > '9') return false;
    char *end;
    errno = 0;
    unsigned long long value = strtoull(text, &end, 10);
    if (*end || errno == ERANGE || value > limit) return false;
    *out = value;
    return true;
}

static void read_services(const char *value, char *out, size_t capacity) {
    if (strlen(value) >= capacity) return;
    size_t name_length = 0;
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        if (*p == ' ') name_length = 0;
        else if (*p < 33 || *p > 126 || ++name_length > 8) return;
    }
    strcpy(out, value);
}

void iz_read_direct_requirements(FILE *file, IzDirectRequirements *out) {
    *out = (IzDirectRequirements){.flags = -1, .aspace = -1};
    char line[1200];
    while (fgets(line, sizeof line, file)) {
        const size_t length = strlen(line);
        if (!length || (line[length - 1] != '\n' && !feof(file))) {
            int c;
            while ((c = fgetc(file)) != '\n' && c != EOF) {}
            continue;
        }
        line[strcspn(line, "\r\n")] = 0;
        char *value = strpbrk(line, " \t");
        if (!value) continue;
        *value++ = 0;
        value += strspn(value, " \t");
        size_t end = strlen(value);
        while (end && (value[end - 1] == ' ' || value[end - 1] == '\t')) value[--end] = 0;
        uint64_t number;
        if (!strcmp(line, "save")) {
            char *journal = strpbrk(value, " \t");
            if (!journal) continue;
            *journal++ = 0;
            journal += strspn(journal, " \t");
            uint64_t data_bytes, journal_bytes;
            if (decimal(value, UINT64_MAX, &data_bytes) && decimal(journal, UINT64_MAX, &journal_bytes)) {
                out->save_bytes = data_bytes;
                out->journal_bytes = journal_bytes;
            }
        } else if (!strcmp(line, "srs") && decimal(value, UINT32_MAX, &number)) {
            out->resource_bytes = (uint32_t)number;
            out->resource_known = true;
        } else if (!strcmp(line, "stack") && decimal(value, UINT32_MAX, &number)) {
            out->stack_bytes = (uint32_t)number;
            out->stack_known = true;
        } else if (!strcmp(line, "gpu") && decimal(value, UINT32_MAX, &number) && !(number % 4096)) {
            out->gpu_bytes = (uint32_t)number;
            out->gpu_known = true;
        } else if (!strcmp(line, "flags") && decimal(value, UINT8_MAX, &number)) out->flags = (int)number;
        else if (!strcmp(line, "aspace") && decimal(value, 7, &number)) out->aspace = (int)number;
        else if (!strcmp(line, "services")) read_services(value, out->services, sizeof out->services);
    }
    if (out->flags >= 0 && !(out->flags & 1)) out->aspace = (out->flags >> 1) & 7;
}
