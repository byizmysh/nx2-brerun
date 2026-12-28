// SPDX-License-Identifier: GPL-2.0-only
#ifndef BR_DIRECT_ENGINE_H
#define BR_DIRECT_ENGINE_H
#include "../settings.h"
#include <stdlib.h>
#include <unistd.h>

static bool br_engine_matches(const char *path, const unsigned char *image, size_t size) {
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != size) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char *buffer = malloc(32768);
    bool ok = buffer != NULL;
    for (size_t pos = 0; ok && pos < size;) {
        const size_t count = size - pos < 32768 ? size - pos : 32768;
        ok = fread(buffer, 1, count, f) == count && !memcmp(buffer, image + pos, count);
        pos += count;
    }
    free(buffer);
    ok = ok && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

// Content-addressed names let an older menu and a newer menu coexist. A
// failed write leaves only the unique staging file, never a partial NRO.
static bool br_engine_prepare(const char *self, const unsigned char *image, size_t size,
                              const char *sha, char *path, size_t room) {
    char dir[512], stage[544];
    if (size < 0x80 || size > 8*1024*1024 || memcmp(image + 16, "NRO0", 4) ||
        strlen(sha) != 64 || strspn(sha, "0123456789abcdef") != 64 ||
        !iz_app_data_prepare(self) || !iz_app_data_path(self, ".runtime", dir, sizeof dir)) return false;
    struct stat st;
    if ((mkdir(dir, 0777) && errno != EEXIST) || lstat(dir,&st) || !S_ISDIR(st.st_mode)) return false;
    int n = snprintf(path, room, "%s/switch1-%.16s.nro", dir, sha);
    if (n < 0 || (size_t)n >= room) return false;
    if (!lstat(path, &st)) return br_engine_matches(path, image, size);
    if (errno != ENOENT) return false;
    snprintf(stage, sizeof stage, "%s/.direct-XXXXXX", dir);
    int fd = mkstemp(stage);
    if (fd < 0) return false;
    bool ok = true;
    for (size_t pos = 0; pos < size;) {
        ssize_t written = write(fd, image + pos, size - pos);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) { ok = false; break; }
        pos += (size_t)written;
    }
    ok = ok && !fsync(fd);
    if (close(fd)) ok = false;
    if (!ok || !br_engine_matches(stage, image, size) || !lstat(path, &st) || errno != ENOENT ||
        rename(stage, path)) {
        unlink(stage);
        return false;
    }
    return br_engine_matches(path, image, size);
}

#include "direct_modules.h"

static bool br_argument_ok(const char *arg) {
    if (!arg || !*arg) return false;
    for (const unsigned char *p = (const unsigned char *)arg; *p; ++p)
        if (*p < 32 || *p == 127 || *p == '"' || *p == '\\') return false;
    return true;
}

// Ephemeral, title-bound handoff. No on-disk flag can survive a crash.
static inline bool br_safe_arg(char *args,size_t size,uint64_t requested,uint64_t title) {
    if (!requested || requested!=title) return true;
    static const char flag[]=" safe=once";
    size_t n=strlen(args);
    if (n>=size || size-n<sizeof flag) return false;
    memcpy(args+n,flag,sizeof flag);
    return true;
}

static bool br_direct_patch(char *args, size_t room, const char *path) {
    if (!*path) return true;
    if (!br_argument_ok(path) || strncmp(path,"sdmc:/",6) || strchr(path,'#')) return false;
    size_t n=strlen(args);
    if (n>=room) return false;
    int m=snprintf(args+n,room-n," \"patch=%s\"",path);
    return m>0 && (size_t)m<room-n;
}

static bool br_direct_args(char *args, size_t room, const char *engine, const char *self,
                           const char *path, uint64_t title, bool archive, bool updates, const char *pc) {
    const bool remote = !strncmp(path,"net:/",5);
    if (remote != (pc && *pc) || (remote && (strlen(pc) >= 22 || strspn(pc,"0123456789.:") != strlen(pc))))
        return false;
    if (!br_argument_ok(engine) || !br_argument_ok(self) || !br_argument_ok(path) ||
        strncmp(engine,"sdmc:/",6) || strncmp(self,"sdmc:/",6) ||
        (!remote && strncmp(path,"sdmc:/",6) && strncmp(path,"usb:/",5)) ||
        strchr(path,'#') || (title >> 56) != 1 || (title & 0xfff)) return false;
    char selector[20] = "";
    if (archive) snprintf(selector,sizeof selector,"#%016llx",(unsigned long long)title);
    int n = snprintf(args,room,"\"%s\" \"%s%s\" \"menu=%s\" \"by=NX2 BreRun %s\" title=%016llx updates=%s%s%s",
                     engine,path,selector,self,IZ_NUP_VERSION,(unsigned long long)title,updates?"on":"off", remote ? " pc=" : "", remote ? pc : "");
    return n > 0 && (size_t)n < room;
}
#endif
