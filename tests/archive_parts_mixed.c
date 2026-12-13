#include "switch_archive_internal.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *data) {
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fwrite(data, 1, strlen(data), file) == strlen(data));
    assert(!fclose(file));
}

static void valid(const char *path, const char *wanted) {
    IzSwitchArchive archive;
    assert(iz_archive_open(&archive, path));
    assert(iz_archive_size(&archive) == strlen(wanted));
    char content[32] = {0};
    assert(strlen(wanted) < sizeof content);
    assert(iz_archive_read(&archive, 0, content, strlen(wanted)));
    assert(!strcmp(content, wanted));
    iz_archive_close(&archive);
}

static void invalid(const char *path) {
    IzSwitchArchive archive;
    errno = 0;
    assert(!iz_archive_open(&archive, path));
    assert(errno == EINVAL || errno == ENOENT);
    iz_archive_close(&archive);
}

int main(void) {
    char directory[] = "/tmp/brerun-archive-parts.XXXXXX";
    assert(mkdtemp(directory));
    assert(!chdir(directory));

    put("mixed.nsp.001", "AB");
    put("mixed.nsp.02", "CD");
    put("mixed.nsp.part003", "EF");
    valid("mixed.nsp.001", "ABCDEF");
    put("mixed.nsp.2", "duplicate");
    invalid("mixed.nsp.001");
    assert(!unlink("mixed.nsp.2"));

    put("gap.xci.00", "AB");
    put("gap.xci.002", "EF");
    invalid("gap.xci.00");
    put("gap.xci.01", "CD");
    valid("gap.xci.00", "ABCDEF");
    put("gap.xci", "whole");
    valid("gap.xci", "whole");
    valid("gap.xci.00", "ABCDEF");

    put("other.nsz.part001", "AB");
    put("other.nsz.part02", "CD");
    valid("other.nsz.part001", "ABCD");
    put("other.nsz.000", "wrong start");
    invalid("other.nsz.part001");

    put("bad.nsp.1", "AB");
    put("bad.nsp.101", "out of range");
    invalid("bad.nsp.1");

    put("empty.nsp.001", "AB");
    put("empty.nsp.002", "");
    invalid("empty.nsp.001");

    puts("Mixed-width parts, duplicate numbers, gaps, start ambiguity, range and empty parts passed.");
    return 0;
}
