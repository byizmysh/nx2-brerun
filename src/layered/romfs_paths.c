#include "romfs_paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static bool path_value(IzRomfsPaths *p, const char *key, const char *path) {
    if (p->fallback) return false;
    const char *relative = !strncmp(path, "sdmc:", 5) ? path + 5 : path;
    size_t n = strlen(relative);
    if (n < 2 || n >= 0x301 || relative[0] != '/' || relative[n - 1] == ' ' ||
        relative[n - 1] == '/' || strpbrk(relative, "\\:;#=\r\n\t") || strstr(relative, "//") ||
        strstr(relative, "/./") || strstr(relative, "/../") || !strcmp(relative + n - 2, "/.") ||
        (n >= 3 && !strcmp(relative + n - 3, "/.."))) {
        p->fallback = "the SD path cannot be represented in nx2.ini";
        return false;
    }
    const size_t room = sizeof p->text - p->size;
    int written = snprintf(p->text + p->size, room, "%s = %s\n", key, relative);
    if (written < 0 || (size_t)written >= room) {
        p->fallback = "the path list exceeds the nx2.ini size limit";
        return false;
    }
    p->size += (size_t)written;
    return true;
}

void iz_paths_init(IzRomfsPaths *p, uint64_t attempt) {
    p->size = (size_t)snprintf(p->text, sizeof p->text,
        "; NX2 BreRun RomFS %016llx\n[romfs]\n", (unsigned long long)attempt);
    p->dirs = 0;
    p->fallback = NULL;
}

void iz_paths_image(IzRomfsPaths *p, const char *image, const char *layer, bool replace) {
    if (!path_value(p, "image", image)) return;
    const char *mode = replace ? "replace = 1\n" : "replace = 0\n";
    if (sizeof p->text - p->size <= strlen(mode)) {
        p->fallback = "the path list exceeds the nx2.ini size limit";
        return;
    }
    strcpy(p->text + p->size, mode);
    p->size += strlen(mode);
    if (layer) path_value(p, "layer", layer);
}

bool iz_paths_directory(void *context, const char *path, bool flat_mods) {
    IzRomfsPaths *p = context;
    if (p->fallback) return true;
    if (p->dirs == 5) {
        p->fallback = "nx2.ini supports at most five loose directories";
        return true;
    }
    if (flat_mods) {
        DIR *d = opendir(path);
        if (!d) return false;
        int error = 0;
        for (;;) {
            errno = 0;
            struct dirent *entry = readdir(d);
            if (!entry) { error = errno; break; }
            if (!strcasecmp(entry->d_name, "Code") || !strcasecmp(entry->d_name, "exefs") ||
                !strcasecmp(entry->d_name, "exefs_patches")) {
                p->fallback = "the flat mod directory contains files excluded from RomFS";
                break;
            }
        }
        if (closedir(d) || error) return false;
    }
    if (path_value(p, "dir", path)) ++p->dirs;
    return true;
}

// The attempt in the file header distinguishes identical paths used in different launches.
// This checksum is for recovery ownership and detecting accidental modifications.
uint64_t iz_paths_fingerprint(const void *data, size_t size) {
    const unsigned char *bytes = data;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash ? hash : 1;
}

static void temp_name(char out[96], uint64_t fingerprint) {
    snprintf(out, 96, "sdmc:/nx2-flow/.brerun-romfs-%016llx.tmp", (unsigned long long)fingerprint);
}

bool iz_paths_temp_available(uint64_t fingerprint) {
    char temp[96];
    struct stat st;
    temp_name(temp, fingerprint);
    return lstat(temp, &st) < 0 && errno == ENOENT;
}

bool iz_paths_install(const IzRomfsPaths *p, const char *at, uint64_t fingerprint) {
    char dest[320], temp[96];
    if (p->fallback || !p->size || !fingerprint ||
        snprintf(dest, sizeof dest, "%s/nx2.ini", at) >= (int)sizeof dest) return false;
    temp_name(temp, fingerprint);
    struct stat st;
    if (!lstat(dest, &st) || errno != ENOENT) return false;
    const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    size_t offset = 0;
    while (offset < p->size) {
        ssize_t n = write(fd, p->text + offset, p->size - offset);
        if (n <= 0) break;
        offset += (size_t)n;
    }
    const bool ready = offset == p->size && !fsync(fd);
    if (close(fd) || !ready || !lstat(dest, &st) || errno != ENOENT) return false;
    return rename(temp, dest) == 0;
}

bool iz_paths_cleanup(const char *at, uint64_t fingerprint) {
    char dest[320], temp[96];
    if (!fingerprint || snprintf(dest, sizeof dest, "%s/nx2.ini", at) >= (int)sizeof dest) return false;
    struct stat st;
    if (!lstat(dest, &st)) {
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 8192) return false;
        FILE *f = fopen(dest, "rb");
        if (!f) return false;
        char bytes[8192];
        size_t n = fread(bytes, 1, (size_t)st.st_size, f);
        bool ours = n == (size_t)st.st_size && fgetc(f) == EOF && !ferror(f) &&
                    iz_paths_fingerprint(bytes, n) == fingerprint;
        if (fclose(f) || !ours || unlink(dest)) return false;
    } else if (errno != ENOENT) return false;
    // The temp lives in BreRun's shared journal directory, unique to this attempt.
    temp_name(temp, fingerprint);
    if (lstat(temp, &st)) return errno == ENOENT;
    return S_ISREG(st.st_mode) && !unlink(temp);
}
