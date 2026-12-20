// From nx2-layered (MIT; layered/lfs_core.h of its development, e4708f5), shared with it: changes made here go there too, and
// back. The caller supplies the complete save slot directory.
//
// What a game's direct program (launcher.c) and the program that puts everything back (restore.c) share: the state of a game in a
// donor's place (/nx2/.layered) and how it is undone, the copies of saves between the console and the card, and a title's
// name from its control data. Included once by each (static functions: one program each).
//
// Two hooks, both NULL in launcher.c: lfs_said gets each line written to the log, lfs_copied each file a copy is at (restore.c
// shows them on screen).
#pragma once
#pragma GCC diagnostic ignored "-Wunused-function"  // (each program uses some of these)
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <switch.h>
#include "lfs_run.h"
#include "../../sd_rename.h"
#include "../file_return.h"
#include "../recovery_paths.h"

#define ROOT "sdmc:/nx2"                    // (the games' folders, their saves, the donors' saves, the state)
#define STATE ROOT "/.layered"
#define OLD_ROOT "sdmc:/nx2-relink"            // (where these were before nx2-layered was its own tool: a state left there is put
#define OLD_STATE OLD_ROOT "/.layered"         // back too)
#define CONTENTS "sdmc:/kaihen/contents"

static void *lfs_progress_context;
static void (*lfs_said)(void *context, const char *line);
static void (*lfs_copied)(void *context, const char *path);

static FILE *log_file;

static void say(const char *fmt, ...) {
    char line[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    if (log_file) fputs(line, log_file), fflush(log_file);
    if (lfs_said) lfs_said(lfs_progress_context, line);
}

static int exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}
static u64 folder_of(u64 id) { return id & ~0xFFFull; }

// Directory listings can still show content held open by kaiHEN when stat fails.
// A read error must never be treated as confirmation that a file is absent.
static int listed_in(const char *dir, const char *name) {
    DIR *d = opendir(dir);
    if (!d) return name && errno == ENOENT ? 0 : -1;
    int found = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(d);
        if (!entry) {
            if (errno) found = -1;
            break;
        }
        if (name ? !strcmp(entry->d_name, name) :
            strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

static int listed_path(const char *path) {
    char dir[FS_MAX_PATH];
    if (snprintf(dir, sizeof dir, "%s", path) >= (int)sizeof dir) return -1;
    char *slash = strrchr(dir, '/');
    if (!slash) return -1;
    *slash = 0;
    return listed_in(dir, slash + 1);
}

static bool clear_state(const char *path) {
    return !remove(path) || errno == ENOENT;
}

static int legacy_state_donor(const char *state, u64 *donor) {
    FILE *f = fopen(state, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    char game[64];
    unsigned long long folder;
    const int fields = fscanf(f, "%63s %llx", game, &folder);
    fclose(f);
    if (fields != 2 || !folder) return -1;
    *donor = folder_of(folder);
    return 1;
}

// ---------------------------------------------------------------- what an earlier start moved, put back
static int swap_out(u64 donor_folder, const char *game, int slot, const char *root);  // (the saves: below)
// A game's saves on the card, one of nine slots (Donor options): slot 1 is /nx2/<game>/save-lfs, slot N save-lfs-N.
static void slot_dir_at(char *out, size_t size, const char *root, const char *game, int slot) {
    if (slot <= 1 || slot > 9) snprintf(out, size, "%s/%s/save-lfs", root, game);
    else snprintf(out, size, "%s/%s/save-lfs-%d", root, game, slot);
}
static void slot_dir(char *out, size_t size, const char *game, int slot) { slot_dir_at(out, size, ROOT, game, slot); }
// A copy already present at home can safely replace the active file only if both are complete and equal.
static bool same_recovery_file(const char *left, const char *right) {
    FILE *a = fopen(left, "rb");
    if (!a) return false;
    FILE *b = fopen(right, "rb");
    bool same = b != NULL;
    if (b) {
        unsigned char one[1024], two[1024];
        while (same) {
            const size_t n = fread(one, 1, sizeof one, a), m = fread(two, 1, sizeof two, b);
            same = n == m && !memcmp(one, two, n) && !ferror(a) && !ferror(b);
            if (n != sizeof one) {
                same = same && feof(a) && feof(b);
                break;
            }
        }
        if (fclose(b)) same = false;
    }
    return fclose(a) == 0 && same;
}

// The launcher's additions taken out of a game's code in kaiHEN's folder, before the code goes back to the game's folder (home):
// the sdk with the name filter needing no service (the launcher moved it in from home/ngc-sdk.nso and set the game's own aside as
// sdk.nx2): it goes back to home, and the game's own back in place. The main.npdm.srs.<hex> mark (the system resource size, for
// the modified kaiHEN), which the launcher makes anew at each start, is removed. And from the first try at the filter (a module
// in a subsdk slot whose stub was set aside as <slot>.stub.nx2), the module removed and the stub given back. Nothing else.
static bool move_stand_in_file(const char *from, const char *to, const char *claim) {
    return claim ? iz_return_move_file(from, to) : iz_sd_rename_no_replace(from, to, false);
}
static bool retire_stand_in_file(const char *path, const char *claim) {
    return claim ? iz_return_retain_file(path, claim, "stand-in") : !unlink(path);
}
static bool stand_in_recover(const char *exefs, const char *home, const char *claim) {
    char sdk[400], aside[400], kept[400];
    if (snprintf(sdk, sizeof sdk, "%s/sdk", exefs) >= (int)sizeof sdk ||
        snprintf(aside, sizeof aside, "%s/sdk.nx2", exefs) >= (int)sizeof aside ||
        snprintf(kept, sizeof kept, "%s/ngc-sdk.nso", home) >= (int)sizeof kept) return false;
    const int original = listed_path(aside);
    if (original < 0) return false;
    if (original) {
        const int active = listed_path(sdk), saved = listed_path(kept);
        struct stat st;
        if (active < 0 || saved < 0 || lstat(aside, &st) || !S_ISREG(st.st_mode) ||
            (active && (lstat(sdk, &st) || !S_ISREG(st.st_mode))) ||
            (saved && (lstat(kept, &st) || !S_ISREG(st.st_mode)))) return false;
        if (active && saved && !same_recovery_file(sdk, kept)) return false;
        if (active && !(saved ? retire_stand_in_file(sdk, claim) : move_stand_in_file(sdk, kept, claim))) return false;
        if (!move_stand_in_file(aside, sdk, claim)) return false;
    }
    // Old imports can contain more than one temporary file. Close the directory before changing it on FAT.
    for (;;) {
        DIR *d = opendir(exefs);
        if (!d) return errno == ENOENT && listed_path(exefs) == 0;
        char from[FS_MAX_PATH], restored[FS_MAX_PATH], active[FS_MAX_PATH];
        bool marker = false, found = false, ok = true;
        for (;;) {
            errno = 0;
            struct dirent *entry = readdir(d);
            if (!entry) {
                if (errno) ok = false;
                break;
            }
            const char *name = entry->d_name;
            const size_t len = strlen(name);
            marker = len == 22 && !strncmp(name, "main.npdm.srs.", 14) &&
                strspn(name + 14, "0123456789abcdefABCDEF") == 8;
            const bool stub = len == 16 && !strncmp(name, "subsdk", 6) && name[6] >= '0' && name[6] <= '9' &&
                !strcmp(name + 7, ".stub.nx2");
            if (!marker && !stub) continue;
            found = true;
            ok = snprintf(from, sizeof from, "%s/%s", exefs, name) < (int)sizeof from;
            if (!marker) {
                ok = ok && snprintf(active, sizeof active, "%s/%.*s", exefs, (int)len - 9, name) < (int)sizeof active &&
                    snprintf(restored, sizeof restored, "%s/%.*s", exefs, (int)len - 4, name) < (int)sizeof restored;
            }
            break;
        }
        if (closedir(d) || !ok) return false;
        if (!found) return true;
        struct stat st;
        if (lstat(from, &st) || !S_ISREG(st.st_mode) || st.st_size) return false;
        if (marker) {
            if (!retire_stand_in_file(from, claim)) return false;
        } else {
            const int temp = listed_path(active);
            if (temp < 0 || listed_path(restored) != 0 || (temp && !retire_stand_in_file(active, claim)) ||
                !move_stand_in_file(from, restored, claim)) return false;
        }
    }
}
static bool stand_in_out(const char *exefs, const char *home) {
    return stand_in_recover(exefs, home, NULL);
}
static const char legacy_return_tag[] = "!BreRun legacy donor return v1 ";
enum { LEGACY_RETURN_PROOF_SIZE = sizeof legacy_return_tag + 64 };
static bool legacy_kept_digest(const char *tree, unsigned char digest[32]);

static bool legacy_home_ready(const char *home) {
    char code[300], package[300], image[300], loose[300];
    snprintf(code, sizeof code, "%s/exefs/main", home);
    snprintf(package, sizeof package, "%s/exefs.nsp", home);
    snprintf(image, sizeof image, "%s/romfs.bin", home);
    snprintf(loose, sizeof loose, "%s/romfs", home);
    return (exists(code) || exists(package)) && (exists(image) || is_dir(loose));
}

static FILE *legacy_open_regular(const char *path, const struct stat *expected, bool append) {
    if (!S_ISREG(expected->st_mode)) return NULL;
    int flags = append ? O_RDWR | O_APPEND : O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) return NULL;
    struct stat st;
    FILE *file = NULL;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_dev == expected->st_dev &&
        st.st_ino == expected->st_ino && st.st_size == expected->st_size)
        file = fdopen(fd, append ? "a+b" : "rb");
    if (!file) close(fd);
    return file;
}

/* Preserve the original three fields. Old readers stop their optional donor
 * field at '!'. A partial append can be finished only while .kept is present. */
static bool legacy_return_proof(const char *state, const char *game, unsigned long long folder,
                                const char *tree, bool prepare) {
    struct stat expected;
    if (lstat(state, &expected)) return false;
    FILE *file = legacy_open_regular(state, &expected, prepare);
    if (!file) return false;
    char label[64], prior[LEGACY_RETURN_PROOF_SIZE + 1], proof[LEGACY_RETURN_PROOF_SIZE];
    unsigned long long id;
    int kept;
    bool ok = !fseek(file, 0, SEEK_SET) && fscanf(file, "%63s %llx %d ", label, &id, &kept) == 3 &&
              !strcmp(game, label) && id == folder && kept == 1;
    const size_t size = ok ? fread(prior, 1, sizeof prior, file) : 0;
    ok = ok && feof(file) && !ferror(file) && size <= sizeof proof && (prepare || size == sizeof proof);
    unsigned char tree_hash[32], digest[32];
    if (ok) ok = legacy_kept_digest(tree, tree_hash);
    if (ok) {
        Sha256Context sha;
        sha256ContextCreate(&sha);
        sha256ContextUpdate(&sha, state, strlen(state) + 1);
        sha256ContextUpdate(&sha, game, strlen(game) + 1);
        sha256ContextUpdate(&sha, &folder, sizeof folder);
        sha256ContextUpdate(&sha, tree_hash, sizeof tree_hash);
        sha256ContextGetHash(&sha, digest);
        const char hex[] = "0123456789abcdef";
        const size_t start = sizeof legacy_return_tag - 1;
        memcpy(proof, legacy_return_tag, start);
        for (size_t i = 0; i < sizeof digest; ++i) {
            proof[start + i * 2] = hex[digest[i] >> 4];
            proof[start + i * 2 + 1] = hex[digest[i] & 15];
        }
        proof[sizeof proof - 1] = '\n';
        ok = !memcmp(proof, prior, size);
    }
    if (ok && prepare) {
        ok = !fseek(file, 0, SEEK_END) && (size || fputc('\n', file) != EOF) &&
             fwrite(proof + size, 1, sizeof proof - size, file) == sizeof proof - size &&
             !fflush(file) && !fsync(fileno(file));
    }
    if (fclose(file)) ok = false;
    return ok && (!prepare || R_SUCCEEDED(fsdevCommitDevice("sdmc")));
}

static int legacy_return_donor(const char *state, const char *game, unsigned long long folder,
                               const char *home, const char *from, const char *to) {
    if (!legacy_home_ready(home) || !legacy_return_proof(state, game, folder, from, true)) {
        say("%s: could not record the donor's original folder; the backup and journal were kept\n", game);
        return -1;
    }
    if (listed_path(to) != 0 || rename(from, to)) {
        say("  the donor's own mods, %s, not put back as %s\n", from, to);
        return -1;
    }
    return R_SUCCEEDED(fsdevCommitDevice("sdmc")) && clear_state(state) ? 0 : -1;
}

static int put_back_at(const char *state, const char *root) {
    FILE *f = fopen(state, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    char game[64] = {0};
    unsigned long long folder = 0, donor = 0;
    int kept = 0, saves = 0, slot = 1;
    // (game, its folder in kaiHEN's, the donor's mods set aside, the donor, saves swapped, the save slot; the last three and the
    // last one were added later: a state without them is read as no saves, and slot 1)
    const int got = fscanf(f, "%63s %16llx %1d %16llx %1d %1d", game, &folder, &kept, &donor, &saves, &slot);
    int end;
    do { end=fgetc(f); } while (end==' ' || end=='\t' || end=='\n' || end=='\r');
    const bool proof_started = got == 3 && kept == 1 && end == '!';
    const bool failed = ferror(f);
    const int closed=fclose(f);
    if (failed || closed || (end!=EOF && !proof_started) || !folder || !*game ||
        strpbrk(game, "/\\:") || !strcmp(game,".") || !strcmp(game,"..") || strlen(root)>128 ||
        (got != 3 && got != 5 && got != 6) || (kept != 0 && kept != 1) ||
        (saves != 0 && saves != 1) || (saves && !donor) || slot < 1 || slot > 9) {
        say("the state file %s can't be read: left as it is\n", state);
        return -1;
    }
    if (got == 3) donor = folder, saves = 0;  // (a state written before saves were swapped)
    const bool prove_return = got == 3 && kept && folder && folder == folder_of(folder) &&
                              !strpbrk(game, "/\\:") && strcmp(game, ".") && strcmp(game, "..");
    char at[256], home[256], from[300], to[300];
    snprintf(at, sizeof at, CONTENTS "/%016llx", folder);
    snprintf(home, sizeof home, "%s/%s", root, game);
    const int present = listed_path(at);
    snprintf(from, sizeof from, "%s.kept", at);
    const int saved_mods = kept ? listed_path(from) : 0;
    if (present < 0 || saved_mods < 0) return -1;
    if (!present && !saved_mods && (kept || saves)) {
        say("%s: the legacy journal still records donor files or saves; recovery cannot be confirmed\n", game);
        return -1;
    }
    if (!present && !saved_mods) {
        if (!legacy_home_ready(home)) return -1;
        say("%s: the game's files are home and the legacy journal records no save swap\n", game);
        return clear_state(state) ? 0 : -1;
    }
    if (kept && present && !saved_mods) {
        if (prove_return && legacy_home_ready(home) && legacy_return_proof(state, game, folder, at, false)) {
            if (R_FAILED(fsdevCommitDevice("sdmc"))) return -1;
            say("%s: verified the donor's returned folder\n", game);
            return clear_state(state) ? 0 : -1;
        }
        say("%s: could not verify which files belong to the donor; leaving files and saves in place\n", game);
        return -1;
    }
    if (prove_return && proof_started && saved_mods) {
        if (present) {
            say("%s: the donor's destination was occupied during recovery; retaining the original backup\n", game);
            return -1;
        }
        return legacy_return_donor(state, game, folder, home, from, at);
    }
    int bad = 0;
    say("%s: restoring ExeFS and RomFS\n", game);
    snprintf(from, sizeof from, "%s/exefs", at), snprintf(to, sizeof to, "%s/exefs", home);
    if (!stand_in_out(from, home)) {
        say("could not restore the original files in %s; retaining the recovery journal\n", from);
        return -1;
    }
    if (exists(from) && rename(from, to)) say("  %s not moved back to %s\n", from, to), bad = 1;
    snprintf(from, sizeof from, "%s/exefs.nsp", at), snprintf(to, sizeof to, "%s/exefs.nsp", home);
    if (exists(from) && rename(from, to)) say("  %s not moved back to %s\n", from, to), bad = 1;
    snprintf(from, sizeof from, "%s/romfs.bin", at), snprintf(to, sizeof to, "%s/romfs.bin", home);
    if (exists(from) && rename(from, to)) say("  %s not moved back to %s\n", from, to), bad = 1;
    snprintf(from, sizeof from, "%s/romfs.whole", at), snprintf(to, sizeof to, "%s/romfs.whole", home);  // (its mark, when it has one)
    // (an empty mark: when the game's folder has one already, the one in kaiHEN's folder is only taken out. Moved over it, the
    // rename failed and the mark stayed in the title's place, to be set aside as that title's own mods at the next start)
    if (exists(from) && (exists(to) ? remove(from) : rename(from, to))) say("  %s not moved back to %s\n", from, to), bad = 1;
    snprintf(from, sizeof from, "%s/romfs.layer.bin", at), snprintf(to, sizeof to, "%s/romfs.layer.bin", home);  // (its layer)
    if (exists(from) && rename(from, to)) say("  %s not moved back to %s\n", from, to), bad = 1;
    snprintf(from, sizeof from, "%s/romfs", at), snprintf(to, sizeof to, "%s/romfs", home);  // (its loose files)
    if (is_dir(from) && rename(from, to)) say("  %s not moved back to %s\n", from, to), bad = 1;
    if (present && listed_in(at, NULL) != 0) bad = 1;
    say("%s's code and files %s from the place of %016llx\n", game, bad ? "NOT all moved back" : "moved back", folder);
    // (the game's saves, played in the donor's: copied to the card, and the donor's own put back. If that fails the state stays,
    // and the next start tries again: the donor's own saves are never left lost)
    if (bad) {
        say("saves: left in place until the donor folder is clear\n");
        return -1;
    }
    if (saves && swap_out(donor, game, slot, root) < 0) return -1;
    if (rmdir(at) && errno != ENOENT) return -1;
    if (saved_mods) {
        snprintf(from, sizeof from, "%s.kept", at);
        if (prove_return) return legacy_return_donor(state, game, folder, home, from, at);
        if (rename(from, at)) {
            say("  the donor's own mods, %s, not put back as %s\n", from, at);
            return -1;
        }
    }
    return clear_state(state) ? 0 : -1;
}
// what an earlier start moved, put back: its state, and one left in the old place by an earlier version
static int put_back(void) {
    const int a = put_back_at(STATE, ROOT);
    const int b = put_back_at(OLD_STATE, OLD_ROOT);
    return a < 0 || b < 0 ? -1 : 0;
}
// A pending donor exchange temporarily changes which game owns these saves.
// Wait for BreRun to finish recovery before reading or moving them.
#define BR_LFS_STATE IZ_LFS_JOURNAL
static int br_lfs_busy(void) {
    const char *paths[] = {IZ_LFS_RECORDS};
    struct stat status;
    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++)
        if (!lstat(paths[i], &status) || errno != ENOENT) return 1;
    return 0;
}

static NsApplicationControlData *ctl;
static const size_t ctl_size = 0x4000 + (4u << 20);  // (a Switch 2 title's is larger than a Switch's: runtime/control.c)
static int control_of(u64 id, NsApplicationControlSource src) {
    if (!ctl && !(ctl = malloc(ctl_size))) return 0;
    u64 size = 0;
    u32 unknown = 0;
    Result rc = nsGetApplicationControlData2(src, id, ctl, ctl_size, 0, 1, &size, &unknown);  // (the Switch 2 Edition's first)
    if (R_FAILED(rc) || size < sizeof ctl->nacp) size = 0, rc = nsGetApplicationControlData2(src, id, ctl, ctl_size, 0, 0, &size, &unknown);
    if (R_FAILED(rc) || size < sizeof ctl->nacp) size = 0, rc = nsGetApplicationControlData(src, id, ctl, ctl_size, &size);
    return R_SUCCEEDED(rc) && size >= sizeof ctl->nacp;
}

// Raw DEFLATE (RFC 1951), only to read a game's name: a newer game keeps its names in its control data compressed so
// (TitlesDataFormat 1). After Mark Adler's puff.
typedef struct {
    const u8 *in;
    size_t inlen, inpos;
    u32 bitbuf, bitcnt;
    u8 *out;
    size_t outlen, outpos;
    int err;
} Inf;
typedef struct {
    short count[16], symbol[288];
} Huff;
static int inf_bits(Inf *s, u32 need) {
    u32 val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) return s->err = 1, 0;
        val |= (u32)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need, s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1));
}
static int inf_construct(Huff *h, const short *length, int n) {
    short offs[16];
    for (int len = 0; len < 16; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1, left -= h->count[len];
        if (left < 0) return left;
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h->count[len];
    for (int sym = 0; sym < n; sym++)
        if (length[sym]) h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}
static int inf_decode(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= inf_bits(s, 1);
        const int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count, first += count, first <<= 1, code <<= 1;
    }
    return s->err = 1, -1;
}
static int inf_codes(Inf *s, const Huff *lencode, const Huff *distcode) {
    static const short lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                    6145, 8193, 12289, 16385, 24577};
    static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int sym = inf_decode(s, lencode);
        if (s->err || sym < 0) return -1;
        if (sym < 256) {
            if (s->outpos >= s->outlen) return -1;
            s->out[s->outpos++] = (u8)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            const int len = lbase[sym] + inf_bits(s, lext[sym]);
            const int dsym = inf_decode(s, distcode);
            if (s->err || dsym < 0 || dsym >= 30) return -1;
            const size_t dist = (size_t)(dbase[dsym] + inf_bits(s, dext[dsym]));
            if (s->err || dist > s->outpos || s->outpos + (size_t)len > s->outlen) return -1;
            for (int k = 0; k < len; k++, s->outpos++) s->out[s->outpos] = s->out[s->outpos - dist];
        }
    }
}
static int inflate_raw(const u8 *in, size_t inlen, u8 *out, size_t outlen) {
    Inf s = {in, inlen, 0, 0, 0, out, outlen, 0, 0};
    static Huff lencode, distcode;
    static short lengths[320];
    int last;
    do {
        last = inf_bits(&s, 1);
        const int type = inf_bits(&s, 2);
        if (s.err) return -1;
        if (type == 0) {  // stored
            s.bitbuf = 0, s.bitcnt = 0;
            if (s.inpos + 4 > s.inlen) return -1;
            const u32 len = s.in[s.inpos] | (u32)s.in[s.inpos + 1] << 8;
            s.inpos += 4;
            if (s.inpos + len > s.inlen || s.outpos + len > s.outlen) return -1;
            memcpy(s.out + s.outpos, s.in + s.inpos, len);
            s.inpos += len, s.outpos += len;
        } else if (type == 1) {  // fixed codes
            int k = 0;
            for (; k < 144; k++) lengths[k] = 8;
            for (; k < 256; k++) lengths[k] = 9;
            for (; k < 280; k++) lengths[k] = 7;
            for (; k < 288; k++) lengths[k] = 8;
            inf_construct(&lencode, lengths, 288);
            for (k = 0; k < 30; k++) lengths[k] = 5;
            inf_construct(&distcode, lengths, 30);
            if (inf_codes(&s, &lencode, &distcode)) return -1;
        } else if (type == 2) {  // dynamic codes
            static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int nlen = inf_bits(&s, 5) + 257, ndist = inf_bits(&s, 5) + 1, ncode = inf_bits(&s, 4) + 4;
            if (s.err || nlen > 286 || ndist > 30) return -1;
            int k = 0;
            for (; k < ncode; k++) lengths[order[k]] = (short)inf_bits(&s, 3);
            for (; k < 19; k++) lengths[order[k]] = 0;
            if (inf_construct(&lencode, lengths, 19) != 0) return -1;
            for (k = 0; k < nlen + ndist;) {
                int sym = inf_decode(&s, &lencode);
                if (s.err || sym < 0) return -1;
                if (sym < 16) {
                    lengths[k++] = (short)sym;
                } else {
                    int len = 0;
                    if (sym == 16) {
                        if (!k) return -1;
                        len = lengths[k - 1], sym = 3 + inf_bits(&s, 2);
                    } else if (sym == 17) {
                        sym = 3 + inf_bits(&s, 3);
                    } else {
                        sym = 11 + inf_bits(&s, 7);
                    }
                    if (k + sym > nlen + ndist) return -1;
                    while (sym--) lengths[k++] = (short)len;
                }
            }
            if (lengths[256] == 0) return -1;
            if (inf_construct(&lencode, lengths, nlen) < 0 || inf_construct(&distcode, lengths + nlen, ndist) < 0) return -1;
            if (inf_codes(&s, &lencode, &distcode)) return -1;
        } else {
            return -1;
        }
    } while (!last);
    return (int)s.outpos;
}

// a title's name as the console keeps it (its cached control data), or empty
static void name_and_user_of(u64 id, char *out, size_t size, LfsStartupUser *user) {
    out[0] = 0;
    if (user) *user = (LfsStartupUser){0};
    if (!control_of(id, NsApplicationControlSource_CacheOnly) && !control_of(id, NsApplicationControlSource_Storage)) return;
    if (user) *user = (LfsStartupUser){.read = 1, .mode = ctl->nacp.startup_user_account,
        .options = ctl->nacp.startup_user_account_option, .switch_lock = ctl->nacp.user_account_switch_lock,
        .logo = br_logo_policy(ctl->nacp.logo_handling)};
    static NacpLanguageEntry names[32];
    const NacpLanguageEntry *list = ctl->nacp.lang_data.lang;
    int count = 16;
    if (ctl->nacp.titles_data_format == 1) {
        const u32 packed = ctl->nacp.lang_data.compressed_data.buffer_size;
        if (packed > sizeof ctl->nacp.lang_data.compressed_data.buffer) return;
        const int got = inflate_raw(ctl->nacp.lang_data.compressed_data.buffer, packed, (u8 *)names, sizeof names);
        if (got < (int)sizeof(NacpLanguageEntry)) return;
        list = names, count = got / (int)sizeof(NacpLanguageEntry);
    }
    for (int k = 0; k < count; k++)
        if (list[k].name[0]) {
            snprintf(out, size, "%.*s", (int)sizeof list[k].name, list[k].name);
            return;
        }
}

static void name_of(u64 id, char *out, size_t size) {
    name_and_user_of(id, out, size, NULL);
}

// ---------------------------------------------------------------- the donor's saves, copied read-only
static u8 buf[1 << 20];
static int copy_errors;  // (counted by the copies below: a copy with any is not trusted)

/* 1: a directory, 0: absent, -1: unreadable or the wrong type. */
static int save_directory(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISDIR(st.st_mode) ? 1 : -1;
}

static bool sync_close(FILE *file) {
    const bool ok = !ferror(file) && !fflush(file) && !fsync(fileno(file));
    return !fclose(file) && ok;
}

enum { SAVE_DIGEST_SIZE = 32,
    SAVE_PROFILE_LIMIT = 16,
    SAVE_ROSTER_WITH_DIGESTS = 3,
    SAVE_ROSTER_VERIFIED_EXPORTS = 4,
    SAVE_ROSTER_RETURN_RECEIPTS = 5,
    SAVE_ROSTER_VERIFIED_PREPARATION = 6,
    SAVE_RESTORE_CHANGED = -2
};
typedef enum {
    SAVE_RESTORE_DONOR, SAVE_LEGACY_EXPORT, SAVE_PREPARE_EXPORTS, SAVE_RESTORE_AFTER_EXPORTS
} SaveRecoveryMode;

typedef struct {
    size_t count, capacity;
    unsigned char (*entries)[SAVE_DIGEST_SIZE];
} SaveContents;

static bool save_contents_add(SaveContents *contents, const char *path, Sha256Context *file) {
    if (contents->count == contents->capacity) {
        if (contents->capacity > SIZE_MAX / 2 / sizeof *contents->entries) return false;
        const size_t capacity = contents->capacity ? contents->capacity * 2 : 32;
        void *entries = realloc(contents->entries, capacity * sizeof *contents->entries);
        if (!entries) return false;
        contents->entries = entries;
        contents->capacity = capacity;
    }
    const unsigned char kind = file != NULL;
    Sha256Context sha;
    sha256ContextCreate(&sha);
    sha256ContextUpdate(&sha, &kind, sizeof kind);
    sha256ContextUpdate(&sha, path, strlen(path) + 1);
    if (file) {
        unsigned char digest[SAVE_DIGEST_SIZE];
        sha256ContextGetHash(file, digest);
        sha256ContextUpdate(&sha, digest, sizeof digest);
    }
    sha256ContextGetHash(&sha, contents->entries[contents->count++]);
    return true;
}

static int save_entry_compare(const void *a, const void *b) {
    return memcmp(a, b, SAVE_DIGEST_SIZE);
}

static void save_contents_finish(SaveContents *contents, unsigned char digest[SAVE_DIGEST_SIZE]) {
    // The native save and the SD card can list the same entries in different orders.
    if (contents->count > 1)
        qsort(contents->entries, contents->count, sizeof *contents->entries, save_entry_compare);
    Sha256Context sha;
    sha256ContextCreate(&sha);
    if (contents->count)
        sha256ContextUpdate(&sha, contents->entries, contents->count * sizeof *contents->entries);
    sha256ContextGetHash(&sha, digest);
    free(contents->entries);
}

static bool legacy_digest_file(const char *path, const struct stat *expected, Sha256Context *sha) {
    FILE *file = legacy_open_regular(path, expected, false);
    if (!file) return false;
    sha256ContextCreate(sha);
    off_t left = expected->st_size;
    bool ok = left >= 0;
    while (ok && left > 0) {
        const size_t size = (uint64_t)left < sizeof buf ? (size_t)left : sizeof buf;
        ok = fread(buf, 1, size, file) == size;
        if (ok) sha256ContextUpdate(sha, buf, size);
        left -= (off_t)size;
    }
    ok = ok && fgetc(file) == EOF && !ferror(file);
    return !fclose(file) && ok;
}

static bool legacy_digest_entries(char path[FS_MAX_PATH], size_t root, SaveContents *contents) {
    const size_t length = strlen(path);
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(path, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        const int size = snprintf(path + length, FS_MAX_PATH - length, "/%s", entry->d_name);
        struct stat status;
        if (size < 0 || (size_t)size >= FS_MAX_PATH - length || lstat(path, &status)) ok = false;
        else if (S_ISDIR(status.st_mode))
            ok = save_contents_add(contents, path + root, NULL) && legacy_digest_entries(path, root, contents);
        else {
            Sha256Context sha;
            ok = S_ISREG(status.st_mode) && legacy_digest_file(path, &status, &sha) &&
                 save_contents_add(contents, path + root, &sha);
        }
        path[length] = 0;
    }
    return !closedir(dir) && ok;
}

static bool legacy_kept_digest(const char *tree, unsigned char digest[32]) {
    char path[FS_MAX_PATH];
    const size_t length = strlen(tree);
    if (length >= sizeof path || save_directory(tree) != 1) return false;
    strcpy(path, tree);
    SaveContents contents = {0};
    const bool ok = legacy_digest_entries(path, length, &contents);
    save_contents_finish(&contents, digest);
    return ok;
}

// With no destination, read the same native tree for verification without touching the SD card.
static void copy_dir(FsFileSystem *fs, const char *from, const char *to, int depth, SaveContents *contents) {
    if (depth > 16 || (to && mkdir(to, 0777) && (errno != EEXIST || !is_dir(to)))) {
        copy_errors++;
        return;
    }
    FsDir d;
    if (R_FAILED(fsFsOpenDirectory(fs, from, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &d))) {
        copy_errors++;
        return;
    }
    s64 remaining = 0;
    if (contents && (R_FAILED(fsDirGetEntryCount(&d, &remaining)) || remaining < 0)) {
        fsDirClose(&d);
        copy_errors++;
        return;
    }
    FsDirectoryEntry entries[8];
    s64 n;
    Result result;
    while (R_SUCCEEDED(result = fsDirRead(&d, &n, 8, entries)) && n > 0) {
        if (n > 8 || (contents && n > remaining)) {
            copy_errors++;
            break;
        }
        if (contents) remaining -= n;
        for (s64 k = 0; k < n && !copy_errors; k++) {
            const FsDirectoryEntry *entry = &entries[k];
            char src[FS_MAX_PATH], dst[FS_MAX_PATH];
            const int a = snprintf(src, sizeof src, "%s%s%s", from, from[strlen(from) - 1] == '/' ? "" : "/", entry->name);
            const int b = to ? snprintf(dst, sizeof dst, "%s/%s", to, entry->name) : 0;
            if (a < 0 || a >= (int)sizeof src || b < 0 || b >= (int)sizeof dst) {
                copy_errors++;
                break;
            }
            if (entry->type == FsDirEntryType_Dir) {
                if (contents && !save_contents_add(contents, src, NULL)) copy_errors++;
                if (!copy_errors) copy_dir(fs, src, to ? dst : NULL, depth + 1, contents);
                continue;
            }
            if (to && lfs_copied) lfs_copied(lfs_progress_context, src);
            FsFile f;
            if (R_FAILED(fsFsOpenFile(fs, src, FsOpenMode_Read, &f))) {
                copy_errors++;
                break;
            }
            FILE *out = to ? fopen(dst, "wb") : NULL;
            s64 size = 0, at = 0;
            Sha256Context sha;
            if (contents) sha256ContextCreate(&sha);
            if (R_FAILED(fsFileGetSize(&f, &size)) || (to && !out)) copy_errors++;
            while (!copy_errors && at < size) {
                u64 got = 0;
                const u64 take = (u64)(size - at) < sizeof buf ? (u64)(size - at) : sizeof buf;
                if (R_FAILED(fsFileRead(&f, at, buf, take, FsReadOption_None, &got)) || !got || got > take) break;
                if (out && fwrite(buf, 1, got, out) != got) break;
                if (contents) sha256ContextUpdate(&sha, buf, got);
                at += (s64)got;
            }
            if (at != size) copy_errors++;
            if (out && !sync_close(out)) copy_errors++;
            if (!copy_errors && contents && !save_contents_add(contents, src, &sha)) copy_errors++;
            fsFileClose(&f);
        }
        if (copy_errors) break;
    }
    fsDirClose(&d);
    if (R_FAILED(result) || n < 0 || remaining) copy_errors++;
}

static int native_save_tree_digest(FsFileSystem *fs, unsigned char digest[SAVE_DIGEST_SIZE]) {
    SaveContents contents = {0};
    copy_errors = 0;
    copy_dir(fs, "/", NULL, 0, &contents);
    save_contents_finish(&contents, digest);
    return copy_errors;
}

// ---------------------------------------------------------------- the game's saves, kept on the card (EXPERIMENTAL)
// LayeredFS serves a game's code and files, not its saves: the console knows the game as the donor, and the game saves into the
// donor's saves. So, around each run in a donor's place (never when the game runs in its own: its saves are its own):
//   before: the donor's saves, user by user, copied to the card (.donor-saves/<donor>/current/), and only if every copy is whole,
//           each one emptied and given the game's saves from /nx2/<game>/save-lfs/<user>/ (empty: the game starts anew);
//   after (the next start of any of these programs, put_back): each donor save copied to the game's folder on the card (to a new
//           folder, which then takes the old one's place), and the donor's own put back from .donor-saves/<donor>/current/.
// A user with no save of the donor's yet gets one when the game makes it. Files are committed as a verified tree.
// Large Switch 2 returns to an empty account can stage in bounded transactions.
// <folder>/nosaveswap disables the exchange.
static bool rm_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT && listed_path(path) == 0;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    // Do not change a FAT directory while reading it. Stop at the first failed removal.
    for (;;) {
        DIR *d = opendir(path);
        if (!d) return false;
        char next[FS_MAX_PATH] = {0};
        struct dirent *entry;
        errno = 0;
        while ((entry = readdir(d))) {
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            break;
        }
        bool ok = entry != NULL || errno == 0;
        if (entry && snprintf(next, sizeof next, "%s/%s", path, entry->d_name) >= (int)sizeof next) ok = false;
        if (closedir(d) || !ok) return false;
        if (!next[0]) return rmdir(path) == 0;
        if (!rm_tree(next)) return false;
    }
}
// Only the generated directory is owned by this transaction.
static bool remove_generated_dir(const char *path) {
    const int present = listed_path(path);
    if (!present) return true;
    return present > 0 && save_directory(path) == 1 && rm_tree(path) && listed_path(path) == 0;
}
static void copy_in(FsFileSystem *fs, const char *from, const char *to, int depth, SaveContents *contents) {
    if (depth > 16) {
        copy_errors++;
        return;
    }
    uint64_t remaining;
    DIR *d = iz_open_save_directory(from, &remaining);
    if (!d) {
        copy_errors++;
        return;
    }
    bool complete = true;
    while (!copy_errors) {
        const struct dirent *e = iz_next_save_entry(d, &remaining, &complete);
        if (!e) break;
        char src[FS_MAX_PATH], dst[FS_MAX_PATH];
        const int a = snprintf(src, sizeof src, "%s/%s", from, e->d_name);
        const int b = snprintf(dst, sizeof dst, "%s%s%s", to, to[strlen(to) - 1] == '/' ? "" : "/", e->d_name);
        struct stat st;
        if (a < 0 || a >= (int)sizeof src || b < 0 || b >= (int)sizeof dst || lstat(src, &st)) {
            copy_errors++;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (contents && !save_contents_add(contents, dst, NULL)) copy_errors++;
            if (fs && !copy_errors) {
                const Result rc = fsFsCreateDirectory(fs, dst);
                if (R_FAILED(rc)) {
                    say("saves: create system directory failed, result 0x%08x, depth %d\n", (unsigned)rc, depth);
                    copy_errors++;
                }
            }
            if (!copy_errors) copy_in(fs, src, dst, depth + 1, contents);
            continue;
        }
        if (fs && lfs_copied) lfs_copied(lfs_progress_context, src);
        FILE *in = S_ISREG(st.st_mode) ? fopen(src, "rb") : NULL;
        FsFile f = {0};
        if (!in) {
            say("saves: cannot open SD save file, errno %d\n", S_ISREG(st.st_mode) ? errno : EINVAL);
            copy_errors++;
            continue;
        }
        if (fs) {
            Result rc = fsFsCreateFile(fs, dst, st.st_size, 0);
            const bool created = R_SUCCEEDED(rc);
            if (created) rc = fsFsOpenFile(fs, dst, FsOpenMode_Write, &f);
            if (R_FAILED(rc)) {
                say("saves: %s system file failed, result 0x%08x, size %lld\n",
                    created ? "open" : "create", (unsigned)rc, (long long)st.st_size);
                copy_errors++;
                fclose(in);
                continue;
            }
        }
        s64 at = 0;
        size_t n;
        Sha256Context sha;
        if (contents) sha256ContextCreate(&sha);
        while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
            const Result rc = fs ? fsFileWrite(&f, at, buf, n, FsWriteOption_None) : 0;
            if (R_FAILED(rc)) {
                say("saves: system write failed, result 0x%08x, offset %lld, chunk %zu, size %lld\n",
                    (unsigned)rc, (long long)at, n, (long long)st.st_size);
                copy_errors++;
                break;
            }
            if (contents) sha256ContextUpdate(&sha, buf, n);
            at += (s64)n;
        }
        // A failed native write also leaves a short file. Count the cause once.
        if (!copy_errors && (at != st.st_size || ferror(in))) {
            say("saves: SD read incomplete, offset %lld, expected %lld, errno %d\n",
                (long long)at, (long long)st.st_size, ferror(in) ? errno : 0);
            copy_errors++;
        }
        if (fs) fsFileClose(&f);
        if (fclose(in)) {
            say("saves: SD file close failed, errno %d\n", errno);
            copy_errors++;
        }
        if (!copy_errors && contents && !save_contents_add(contents, dst, &sha)) copy_errors++;
    }
    if (closedir(d) || !complete) copy_errors++;
}

static int save_tree_digest(FsFileSystem *target, const char *path, unsigned char digest[SAVE_DIGEST_SIZE]) {
    SaveContents contents = {0};
    copy_errors = 0;
    if (save_directory(path) == 1) copy_in(target, path, "/", 0, &contents);
    else copy_errors++;
    save_contents_finish(&contents, digest);
    return copy_errors;
}

// A target receives the same byte stream that is verified, prior to commit.
static int copy_verified_save(FsFileSystem *target, const char *path, const unsigned char expected[SAVE_DIGEST_SIZE]) {
    unsigned char digest[SAVE_DIGEST_SIZE];
    const int errors = save_tree_digest(target, path, digest);
    return errors ? errors : memcmp(digest, expected, sizeof digest) != 0;
}
// the donor's account saves (one per user), or how many there are
static int donor_saves(u64 donor_folder, FsSaveDataInfo *out, int max) {
    FsSaveDataInfoReader reader;
    if (R_FAILED(fsOpenSaveDataInfoReader(&reader, FsSaveDataSpaceId_User))) return -1;
    FsSaveDataInfo info[32];
    int found = 0;
    bool ok = true;
    for (;;) {
        s64 n = 0;
        if (R_FAILED(fsSaveDataInfoReaderRead(&reader, info, 32, &n)) || n < 0 || n > 32) {
            ok = false;
            break;
        }
        if (n <= 0) break;
        for (s64 k = 0; k < n; k++) {
            if (folder_of(info[k].application_id) != folder_of(donor_folder) ||
                info[k].save_data_type != FsSaveDataType_Account) continue;
            // The on-card backup uses a single directory per account.
            for (int i = 0; i < found; ++i)
                if (!memcmp(&out[i].uid, &info[k].uid, sizeof(AccountUid))) ok = false;
            if (found < max) out[found++] = info[k];
            else ok = false;
        }
    }
    fsSaveDataInfoReaderClose(&reader);
    return ok ? found : -1;
}
static FsSaveDataAttribute account_save_attributes(const FsSaveDataInfo *i) {
    return (FsSaveDataAttribute){.application_id=i->application_id, .uid=i->uid, .save_data_type=FsSaveDataType_Account,
                                 .save_data_rank=FsSaveDataRank_Primary, .save_data_index=i->save_data_index};
}

static Result open_save(const FsSaveDataInfo *i, int writable, FsFileSystem *fs) {
    const FsSaveDataAttribute attr = account_save_attributes(i);
    return writable ? fsOpenSaveDataFileSystem(fs, FsSaveDataSpaceId_User, &attr) : fsOpenReadOnlySaveDataFileSystem(fs, FsSaveDataSpaceId_User, &attr);
}

static bool supported_account_save(const FsSaveDataInfo *i) {
    return i->save_data_id && i->application_id && (i->uid.uid[0] || i->uid.uid[1]) &&
        i->save_data_space_id == FsSaveDataSpaceId_User && i->save_data_type == FsSaveDataType_Account &&
        i->save_data_rank == FsSaveDataRank_Primary && !i->system_save_data_id;
}

static bool account_save_current(const FsSaveDataInfo *i) {
    if (!supported_account_save(i)) return false;
    const FsSaveDataFilter filter = {.filter_by_application_id=true, .filter_by_save_data_type=true,
        .filter_by_user_id=true, .filter_by_index=true, .save_data_rank=FsSaveDataRank_Primary,
        .attr=account_save_attributes(i)};
    FsSaveDataInfoReader reader;
    if (R_FAILED(fsOpenSaveDataInfoReaderWithFilter(&reader, FsSaveDataSpaceId_User, &filter))) return false;
    FsSaveDataInfo current, extra;
    s64 count = 0, remaining = 0;
    const bool match = !R_FAILED(fsSaveDataInfoReaderRead(&reader, &current, 1, &count)) && count == 1 &&
        supported_account_save(&current) && current.save_data_id == i->save_data_id &&
        current.application_id == i->application_id && current.save_data_index == i->save_data_index &&
        !memcmp(&current.uid, &i->uid, sizeof i->uid) &&
        !R_FAILED(fsSaveDataInfoReaderRead(&reader, &extra, 1, &remaining)) && remaining == 0;
    fsSaveDataInfoReaderClose(&reader);
    return match;
}

static bool open_verified_account_save(const FsSaveDataInfo *i, bool writable, FsFileSystem *fs) {
    // Account save handles open by attributes. Verify the allocation ID both sides of that open.
    if (!account_save_current(i) || R_FAILED(open_save(i, writable, fs))) return false;
    if (account_save_current(i)) return true;
    fsFsClose(fs);
    return false;
}

static bool user_dir(char *out, size_t size, const char *base, const FsSaveDataInfo *i) {
    // All 32 digits must fit. Losing even one can select another profile.
    size_t n=strlen(base);
    if (size<34 || n>size-34) return false;
    memcpy(out,base,n);
    return snprintf(out+n,size-n,"/%016llx%016llx",(unsigned long long)i->uid.uid[1],
                    (unsigned long long)i->uid.uid[0])==33;
}

// after the run (from put_back): the game's saves to the card, the donor's own back
static int swap_out_dir(u64 donor_folder, const char *home, const char *root);
static int swap_out(u64 donor_folder, const char *game, int slot, const char *root) {
    char home[256];
    slot_dir_at(home, sizeof home, root, game, slot);
    return swap_out_dir(donor_folder, home, root);
}

typedef struct {
    char magic[8];
    AccountUid users[16];
    unsigned count;
} LegacySaveRoster;

typedef struct {
    AccountUid uid;
    u64 application, allocation, index;
} SaveAllocation;

typedef struct {
    char magic[8];
    u64 count;
    SaveAllocation users[SAVE_PROFILE_LIMIT];
    unsigned char digests[SAVE_PROFILE_LIMIT][SAVE_DIGEST_SIZE];
    unsigned char prepared[SAVE_PROFILE_LIMIT][SAVE_DIGEST_SIZE];
} SaveRoster;

_Static_assert(sizeof(LegacySaveRoster) == 272 && sizeof(SaveAllocation) == 40 &&
               offsetof(SaveRoster, digests) == 656 && offsetof(SaveRoster, prepared) == 1168 && sizeof(SaveRoster) == 1680,
               "On-card save roster sizes");

static bool save_roster_write(const char *directory, const SaveRoster *roster) {
    char path[272];
    snprintf(path, sizeof path, "%s/users", directory);
    FILE *file = fopen(path, "wx");
    if (!file) return false;
    const bool written = fwrite(roster, sizeof *roster, 1, file) == 1;
    return sync_close(file) && written;
}

static bool save_roster_read(const char *directory, SaveRoster *roster, unsigned version) {
    char path[272];
    snprintf(path, sizeof path, "%s/users", directory);
    struct stat status;
    // A genuinely old swap has no roster file. The missing journal field
    // cannot downgrade an exchange whose roster is present.
    if (lstat(path, &status)) return !version && errno == ENOENT;
    if (!version || version > SAVE_ROSTER_VERIFIED_PREPARATION || !S_ISREG(status.st_mode)) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool ok;
    if (version >= 2) {
        const size_t size = version >= SAVE_ROSTER_VERIFIED_PREPARATION ? sizeof *roster :
            version >= SAVE_ROSTER_WITH_DIGESTS ? offsetof(SaveRoster, prepared) : offsetof(SaveRoster, digests);
        static const char magic[][8] = {"BRSAVE2", "BRSAVE3", "BRSAVE4", "BRSAVE5", "BRSAVE6"};
        ok = fread(roster, size, 1, file) == 1 && !memcmp(roster->magic, magic[version - 2], 8) &&
             roster->count <= SAVE_PROFILE_LIMIT;
    } else {
        LegacySaveRoster legacy;
        ok = fread(&legacy, sizeof legacy, 1, file) == 1 && !memcmp(legacy.magic, "BRSAVE1", 8) && legacy.count <= 16;
        if (ok) {
            *roster = (SaveRoster){.count=legacy.count};
            for (unsigned i = 0; i < legacy.count; ++i) roster->users[i].uid = legacy.users[i];
        }
    }
    ok = ok && fgetc(file) == EOF && !ferror(file);
    return !fclose(file) && ok;
}

// Every original account must still match. V1 had no saved allocation ID.
static bool roster_present(const SaveRoster *roster, const FsSaveDataInfo *users, int count, bool exact) {
    for (unsigned i = 0; i < roster->count; ++i) {
        const SaveAllocation *saved = &roster->users[i];
        for (unsigned j = 0; j < i; ++j)
            if (!memcmp(&saved->uid, &roster->users[j].uid, sizeof saved->uid) ||
                (exact && saved->allocation == roster->users[j].allocation)) return false;
        int j = 0;
        while (j < count && memcmp(&saved->uid, &users[j].uid, sizeof saved->uid)) ++j;
        if (j == count) return false;
        if (exact && (saved->application != users[j].application_id || saved->allocation != users[j].save_data_id ||
                      saved->index != users[j].save_data_index)) return false;
    }
    return true;
}

static bool capture_swapped_save(const FsSaveDataInfo *user, const char *to, const char *was, FsFileSystem *verified) {
    char fresh[272], captured[272];
    snprintf(fresh, sizeof fresh, "%s.new", to);
    snprintf(captured, sizeof captured, "%s.captured", was);
    struct stat marker;
    const int marked = lstat(captured, &marker);
    if ((!marked && !S_ISREG(marker.st_mode)) || (marked && errno != ENOENT)) {
        say("saves: could not verify the export marker at %s\n", captured);
        return false;
    }
    if (!marked) {
        if (save_directory(to) == 1) return true;
        say("saves: the previously exported game save couldn't be verified at %s\n", to);
        return false;
    }
    if (!remove_generated_dir(fresh)) {
        say("saves: could not clear the unfinished export at %s; retaining the live save\n", fresh);
        return false;
    }
    copy_errors = 0;
    FsFileSystem read_only;
    if (verified) copy_dir(verified, "/", fresh, 0, NULL);
    else if (R_FAILED(open_save(user, 0, &read_only))) copy_errors++;
    else copy_dir(&read_only, "/", fresh, 0, NULL), fsFsClose(&read_only);
    if (copy_errors) {
        say("saves: the game's save of a user couldn't be copied out whole: kept in the donor's for now\n");
        rm_tree(fresh);
        return false;
    }
    // Keep the previous game save until its replacement is complete.
    char prev[280];
    snprintf(prev, sizeof prev, "%s.prev", to);
    const int old = save_directory(to);
    if (old == 1) rm_tree(prev);
    if (old < 0 || (old == 1 && rename(to, prev))) {
        say("saves: %s couldn't be set aside as %s\n", to, prev);
        rm_tree(fresh);
        return false;
    }
    if (rename(fresh, to)) {
        say("saves: %s couldn't take the place of %s\n", fresh, to);
        if (exists(prev)) rename(prev, to);
        rm_tree(fresh);
        return false;
    }
    FILE *mark = fopen(captured, "wb");
    return mark && sync_close(mark);
}

typedef struct {
    char magic[8], profile[256];
    SaveAllocation account;
    unsigned char digest[SAVE_DIGEST_SIZE];
} SaveTreeReceipt;

_Static_assert(sizeof(SaveTreeReceipt) == 336, "On-card save receipt size");

/* 1: a verified receipt, 0: absent, -1: unreadable or unrelated. */
static int read_save_receipt(const char *path, const char *profile, const FsSaveDataInfo *user,
                             const char magic[8], SaveTreeReceipt *receipt) {
    struct stat status;
    if (lstat(path, &status)) return errno == ENOENT && listed_path(path) == 0 ? 0 : -1;
    if (!S_ISREG(status.st_mode) || strlen(profile) >= sizeof receipt->profile) return -1;
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    const bool ok = fread(receipt, sizeof *receipt, 1, file) == 1 && fgetc(file) == EOF && !ferror(file);
    if (fclose(file) || !ok || memcmp(receipt->magic, magic, 8) ||
        memcmp(receipt->profile, profile, strlen(profile) + 1) ||
        memcmp(&receipt->account.uid, &user->uid, sizeof user->uid) ||
        receipt->account.application != user->application_id || receipt->account.allocation != user->save_data_id ||
        receipt->account.index != user->save_data_index)
        return -1;
    return 1;
}

static bool write_save_receipt(const char *path, const SaveTreeReceipt *receipt) {
    char pending[280];
    const int size = snprintf(pending, sizeof pending, "%s.tmp", path);
    if (size < 0 || size >= (int)sizeof pending) return false;
    struct stat status;
    if (lstat(pending, &status) ? errno != ENOENT : (!S_ISREG(status.st_mode) || unlink(pending))) return false;
    FILE *file = fopen(pending, "wx");
    if (!file) return false;
    const bool wrote = fwrite(receipt, sizeof *receipt, 1, file) == 1;
    if (sync_close(file) && wrote && !rename(pending, path)) return true;
    unlink(pending);
    return false;
}

static bool capture_guest_tree(const FsSaveDataInfo *user, const char *profile, const char *fresh,
                               const char *marker, SaveTreeReceipt *receipt) {
    if (!remove_generated_dir(fresh)) return false;
    FsFileSystem source;
    if (!open_verified_account_save(user, false, &source)) return false;
    SaveContents contents = {0};
    copy_errors = 0;
    copy_dir(&source, "/", fresh, 0, &contents);
    fsFsClose(&source);
    *receipt = (SaveTreeReceipt){.magic = "BREXPT1",
        .account = {user->uid, user->application_id, user->save_data_id, user->save_data_index}};
    strcpy(receipt->profile, profile);
    save_contents_finish(&contents, receipt->digest);
    return !copy_errors && !copy_verified_save(NULL, fresh, receipt->digest) && write_save_receipt(marker, receipt);
}

static bool verified_guest_export(const FsSaveDataInfo *user, const char *to, const char *was, bool prepare,
                                  unsigned char published_digest[SAVE_DIGEST_SIZE]) {
    char fresh[272], previous[272], marker[272];
    snprintf(fresh, sizeof fresh, "%s.new", to);
    snprintf(previous, sizeof previous, "%s.prev", to);
    snprintf(marker, sizeof marker, "%s.captured", was);
    SaveTreeReceipt receipt;
    const int marked = read_save_receipt(marker, to, user, "BREXPT1", &receipt);
    if (!prepare) {
        if (marked != 1 || copy_verified_save(NULL, to, receipt.digest)) return false;
        memcpy(published_digest, receipt.digest, sizeof receipt.digest);
        return true;
    }
    if (marked < 0 || (!marked && !capture_guest_tree(user, to, fresh, marker, &receipt))) return false;

    // The receipt precedes both renames. A matching live tree was already
    // published, so a retry must not rotate the previous generation again.
    const int active = save_directory(to);
    if (active < 0) return false;
    if (active) {
        unsigned char digest[SAVE_DIGEST_SIZE];
        if (save_tree_digest(NULL, to, digest)) return false;
        if (!memcmp(digest, receipt.digest, sizeof digest)) return remove_generated_dir(fresh);
    }
    if ((marked && copy_verified_save(NULL, fresh, receipt.digest)) ||
        (active && (!remove_generated_dir(previous) || rename(to, previous))) ||
        rename(fresh, to))
        return false;
    return !copy_verified_save(NULL, to, receipt.digest);
}

static bool restore_account_contents(FsFileSystem *fs, const char *backup, bool original, const unsigned char *expected) {
    copy_errors = 0;
    const Result clean = fsFsCleanDirectoryRecursively(fs, "/");
    if (R_FAILED(clean)) {
        say("saves: system save preparation failed, result 0x%08x\n", (unsigned)clean);
        copy_errors++;
    }
    if (!copy_errors && original) {
        if (expected) copy_errors = copy_verified_save(fs, backup, expected);
        else copy_in(fs, backup, "/", 0, NULL);
    }
    if (!copy_errors) {
        const Result commit = fsFsCommit(fs);
        if (R_FAILED(commit)) {
            say("saves: system save commit failed, result 0x%08x\n", (unsigned)commit);
            copy_errors++;
        }
    }
    if (copy_errors)
        say("saves: donor save restoration incomplete (%d error%s). Backup kept at %s\n",
            copy_errors, copy_errors == 1 ? "" : "s", backup);
    return copy_errors == 0;
}

#include "layered/batched_return.h"

static int restore_verified_donor(const FsSaveDataInfo *user, const char *profile, const char *backup,
                                  const unsigned char *original, const unsigned char displaced[SAVE_DIGEST_SIZE],
                                  bool keep_receipt, bool verified_displacement) {
    char marker[272];
    snprintf(marker, sizeof marker, "%s.returned", backup);
    unsigned char empty[SAVE_DIGEST_SIZE];
    if (!original) {
        SaveContents blank = {0};
        save_contents_finish(&blank, empty);
    }
    const unsigned char *expected = original ? original : empty;
    static const char magic[8] = "BRRTN01";
    SaveTreeReceipt receipt;
    if (keep_receipt) {
        const int marked = read_save_receipt(marker, profile, user, magic, &receipt);
        if (marked < 0 || (marked && memcmp(receipt.digest, expected, sizeof receipt.digest))) {
            say("saves: could not verify the donor return receipt at %s; recovery remains pending\n", marker);
            return -1;
        }
        if (marked > 0) return 0;
    }

    const bool native_return = verified_displacement && keep_receipt && original &&
        (user->application_id >> 56) == 4 && strstr(profile, "/contents/04");
    const u64 journal = native_return ? return_journal(user) : 0;
    FsFileSystem fs;
    if (!open_verified_account_save(user, true, &fs)) {
        say("saves: could not reopen the recorded donor allocation; recovery remains pending\n");
        return -1;
    }
    unsigned char live[SAVE_DIGEST_SIZE];
    int status = 0;
    if (native_save_tree_digest(&fs, live)) {
        say("saves: could not verify the current system save; recovery remains pending\n");
        status = -1;
    } else if (memcmp(live, expected, sizeof live)) {
        const int staged = native_return ?
            return_large_save(&fs, user, profile, backup, original, displaced, live, journal) : 0;
        if (staged < 0) status = staged;
        else if (!staged) {
            if (memcmp(live, displaced, sizeof live)) status = SAVE_RESTORE_CHANGED;
            else if (!restore_account_contents(&fs, backup, original != NULL, original)) status = -1;
        }
    }
    fsFsClose(&fs);
    if (status || !keep_receipt) return status;

    receipt = (SaveTreeReceipt){.account = {user->uid, user->application_id, user->save_data_id, user->save_data_index}};
    memcpy(receipt.magic, magic, sizeof receipt.magic);
    strcpy(receipt.profile, profile);
    memcpy(receipt.digest, expected, sizeof receipt.digest);
    if (write_save_receipt(marker, &receipt) && R_SUCCEEDED(fsdevCommitDevice("sdmc"))) return 0;
    say("saves: could not commit the donor return receipt at %s; recovery remains pending\n", marker);
    return -1;
}

// Restore to the selected slot directory. The root holds .donor-saves/.
static int swap_out_dir_mode(u64 donor_folder, const char *home, const char *root, SaveRecoveryMode mode,
                             unsigned roster_version, unsigned started) {
    static FsSaveDataInfo users[SAVE_PROFILE_LIMIT];
    const int n = donor_saves(donor_folder, users, SAVE_PROFILE_LIMIT);
    if (n < 0) {
        say("saves: the system's list of saves can't be read: the swap stays, to be undone on the next start\n");
        return -1;
    }
    char cur[256];
    const int bytes=snprintf(cur, sizeof cur, "%s/.donor-saves/%016llx/current", root, (unsigned long long)folder_of(donor_folder));
    if (bytes<=0 || bytes>222 || strlen(home)>222) {
        say("saves: the full account path does not fit; leaving system saves and backups in place\n");
        return -1;
    }
    const bool exact = roster_version >= 2;
    const bool capture = mode != SAVE_RESTORE_DONOR;
    const bool verified_preparation = roster_version >= SAVE_ROSTER_VERIFIED_PREPARATION;
    const bool verified_rollback = verified_preparation && !capture;
    SaveRoster roster = {0};
    const int backup_directory = save_directory(cur);
    if (backup_directory < 0 || (roster_version && !backup_directory) ||
        !save_roster_read(cur, &roster, roster_version)) {
        say("saves: the backup user list couldn't be read; saves were left in place\n");
        return -1;
    }
    if (verified_preparation && (started > roster.count || (capture && started != roster.count))) {
        say("saves: the preparation record does not match the donor backup; recovery remains pending\n");
        return -1;
    }
    if (roster_version && !roster_present(&roster, users, n, exact)) {
        say(exact ? "saves: an original donor account allocation is missing or changed; recovery remains pending\n" :
                    "saves: could not match every backed-up account to a current donor save; recovery remains pending\n");
        return -1;
    }
    bool restore[SAVE_PROFILE_LIMIT];
    const unsigned char *expected[SAVE_PROFILE_LIMIT] = {0}, *prepared[SAVE_PROFILE_LIMIT] = {0};
    for (int k = 0; k < n; k++) {
        bool original = !roster_version;
        for (unsigned i = 0; i < roster.count; i++) {
            if (!memcmp(&roster.users[i].uid, &users[k].uid, sizeof(AccountUid))) {
                original = true;
                if (roster_version >= SAVE_ROSTER_WITH_DIGESTS) expected[k] = roster.digests[i];
                if (verified_rollback && i < started) prepared[k] = roster.prepared[i];
                break;
            }
        }
        char was[256];
        if (!user_dir(was, sizeof was, cur, &users[k])) return -1;
        const int backup = save_directory(was);
        if (backup < 0 || original != (backup == 1)) {
            say("saves: the expected donor backup couldn't be verified at %s; saves were left in place\n", was);
            return -1;
        }
        if (exact && (capture || original) && !account_save_current(&users[k])) {
            say("saves: a donor account allocation changed or could not be verified; recovery remains pending\n");
            return -1;
        }
        if (expected[k] && copy_verified_save(NULL, was, expected[k])) {
            say("saves: the donor backup does not match the recorded contents at %s; recovery remains pending\n", was);
            return -1;
        }
        restore[k] = verified_rollback ? prepared[k] != NULL : original;
    }
    mkdir(home, 0777);
    unsigned char guest_digests[SAVE_PROFILE_LIMIT][SAVE_DIGEST_SIZE];
    if (mode == SAVE_PREPARE_EXPORTS || mode == SAVE_RESTORE_AFTER_EXPORTS) {
        for (int k = 0; k < n; k++) {
            char to[256], was[256];
            if (!user_dir(to, sizeof to, home, &users[k])) return -1;
            if (!user_dir(was, sizeof was, cur, &users[k])) return -1;
            if (!verified_guest_export(&users[k], to, was, mode == SAVE_PREPARE_EXPORTS, guest_digests[k])) {
                say("saves: the game save export at %s could not be verified; system saves were left in place\n", to);
                return -1;
            }
        }
        if (mode == SAVE_PREPARE_EXPORTS) return 0;
    }
    // Keep the rollback or export phase durable before altering the separate system save store.
    if ((mode == SAVE_RESTORE_AFTER_EXPORTS || (verified_rollback && started)) && R_FAILED(fsdevCommitDevice("sdmc"))) {
        say("saves: could not flush the save recovery to microSD; system saves were left in place\n");
        return -1;
    }
    int bad = 0;
    for (int k = 0; k < n; k++) {
        if (!capture && !restore[k]) continue;
        char to[256], was[256];
        if (!user_dir(to, sizeof to, home, &users[k])) return -1;
        if (!user_dir(was, sizeof was, cur, &users[k])) return -1;
        if (mode == SAVE_RESTORE_AFTER_EXPORTS || verified_rollback) {
            const unsigned char *displaced = verified_rollback ? prepared[k] : guest_digests[k];
            const int restored = restore_verified_donor(&users[k], to, was, expected[k], displaced,
                                                         roster_version >= SAVE_ROSTER_RETURN_RECEIPTS,
                                                         verified_preparation && (verified_rollback || mode == SAVE_RESTORE_AFTER_EXPORTS));
            if (restored == SAVE_RESTORE_CHANGED)
                say("saves: a system save changed %s; the system save and the SD copy were kept\n",
                    verified_rollback ? "during preparation" : "after export");
            if (restored < 0) return restored;
            continue;
        }
        FsFileSystem fs;
        // Legacy exports use the same verified handle for capture and restore.
        if (exact && !open_verified_account_save(&users[k], true, &fs)) {
            say("saves: could not reopen the recorded donor allocation; recovery remains pending\n");
            return -1;
        }
        if (mode == SAVE_LEGACY_EXPORT && !capture_swapped_save(&users[k], to, was, exact ? &fs : NULL)) {
            if (exact) fsFsClose(&fs);
            bad = 1;
            continue;
        }
        // A profile created by the launched game had no original donor save.
        if (!exact && R_FAILED(open_save(&users[k], 1, &fs))) {
            say("saves: the donor's save of a user can't be opened to write: its own isn't put back yet\n");
            bad = 1;
            continue;
        }
        if (!restore_account_contents(&fs, was, restore[k], expected[k])) bad = 1;
        fsFsClose(&fs);
    }
    if (!capture) say("saves: donor rollback %s. No game saves exported.\n", bad ? "incomplete" : "complete");
    else say("saves: %s for %d user(s): the game's copied to %s, the donor's own put back\n", bad ? "NOT all done" : "done", n, home);
    return bad ? -1 : 0;
}

static int swap_out_dir(u64 donor_folder, const char *home, const char *root) {
    return swap_out_dir_mode(donor_folder, home, root, SAVE_LEGACY_EXPORT, 0, 0);
}
