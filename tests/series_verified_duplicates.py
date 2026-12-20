"""Exercise the browser's final safeguards for verified duplicate deletion."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/layered/input.inc").read_text()
worker = source[source.index("static void delete_verified_duplicates("):source.index("static void run_layered_work(")]
test = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { NUP_ADDONS_NONE, NUP_ADDONS_PRESENT };
typedef struct {
    uint64_t title_id, bytes;
    bool nup; unsigned nup_addons, package_version;
    char name[64], nup_index[65];
} Entry;
typedef struct { Entry game; bool marked; char keep[512]; } Duplicate;
static bool br_base_source(const Entry *e) { (void)e; return false; }
static bool iz_library_game_path(const char *p){ (void)p;return true; }
static bool iz_delete_switch_archive(const char *s,uint64_t n,bool v,unsigned *r){ (void)s;(void)n;(void)v;(void)r;assert(0);return false; }
#define br_review_match(a,b,c,d,e,f) false
typedef struct { bool cancelled; } LayeredWork;
typedef struct { bool finished, cancelled; char error[64]; } IzLayeredProgress;
typedef struct {
    uint64_t title_id;
    bool incomplete;
    unsigned addons, package_version;
    char index_digest[65];
} NupPreview;
typedef struct {
    LayeredWork layered_work;
    struct { char message[128]; } layered;
    Duplicate *duplicates;
    size_t duplicate_count, duplicate_marked;
} Browser;

#define NUP_PREPARED_ROOT "prepared"
static const char sd_root[] = ".";
static const char original[] = "./original.nup";
static unsigned starts, deletes;
static bool corrupt_copy, missing_copy, pending_donor, replace_source, cancel_verify;
static unsigned observed_addons;
static bool stop_image_work(LayeredWork *work) { return work->cancelled; }
static bool join_path(char *out, const char *root, const char *leaf) {
    return snprintf(out, 512, "%s/%s", root, leaf) < 512;
}
static bool iz_layered_verify_nup_duplicate(const char *path, const char *root, uint64_t title, const char *index) {
    assert(!strcmp(path, original) && !strcmp(root, NUP_PREPARED_ROOT) && title == 1 && !strcmp(index, "index"));
    ++starts;
    return true;
}
static const char *display_name(const Entry *game) { return game->name; }
static void layered_progress_line(LayeredWork *work, const char *line) { assert(work && *line); }
static void iz_layered_cancel(void) {}
static void svcSleepThread(int delay) { (void)delay; assert(false); }
static bool donor_during_check;
static void iz_layered_poll(IzLayeredProgress *progress) {
    if (donor_during_check) pending_donor=true;
    *progress = (IzLayeredProgress){.finished=true,.cancelled=cancel_verify};
    if (corrupt_copy) strcpy(progress->error, "RomFS mismatch");
    if (replace_source) assert(!rename("replacement.nup", original));
}
static void iz_layered_clear(void) {}
static bool lfs_in_place(void) { return pending_donor; }
static bool lfs_language_pending(void) { return false; }
static bool iz_return_pending(void) { return false; }
static bool iz_layered_duplicate(uint64_t title, const char *index) {
    assert(title == 1 && !strcmp(index, "index"));
    return !missing_copy;
}
static bool iz_probe_nup(const char *path, NupPreview *preview) {
    assert(!strcmp(path, original));
    *preview = (NupPreview){.title_id=1,.package_version=1,.addons=observed_addons,.index_digest="index"};
    return true;
}
static bool iz_delete_game_image(const char *path, bool loose, uint64_t bytes, uint64_t title, unsigned *removed) {
    assert(!strcmp(path, original) && !loose && bytes == 4 && title == 1);
    ++deletes;
    *removed = 1;
    return !unlink(path);
}
''' + worker + r'''
static void put(const char *path) {
    FILE *file = fopen(path, "wb");
    assert(file && fwrite("data", 1, 4, file) == 4 && !fclose(file));
}

int main(void) {
    Duplicate item = {.game={.title_id=1,.bytes=4,.package_version=1,.name="original.nup",.nup_index="index"},.marked=true};
    Browser browser = {.duplicates=&item,.duplicate_count=1,.duplicate_marked=1};
    put(original);
    item.game.nup_addons=NUP_ADDONS_PRESENT;
    delete_verified_duplicates(&browser);
    assert(starts==0 && deletes==0 && !access(original,F_OK));
    item.game.nup_addons=NUP_ADDONS_NONE;
    corrupt_copy=true;
    delete_verified_duplicates(&browser);
    assert(starts==1 && deletes==0 && !access(original,F_OK));
    corrupt_copy=false;
    cancel_verify=true;
    delete_verified_duplicates(&browser);
    assert(starts==2 && deletes==0 && !access(original,F_OK));
    cancel_verify=false;
    missing_copy=true;
    delete_verified_duplicates(&browser);
    assert(starts==3 && deletes==0 && !access(original,F_OK));
    missing_copy=false;
    observed_addons=NUP_ADDONS_PRESENT;
    delete_verified_duplicates(&browser);
    assert(starts==4 && deletes==0 && !access(original,F_OK));
    observed_addons=NUP_ADDONS_NONE;
    pending_donor=true;
    delete_verified_duplicates(&browser);
    assert(starts==4 && deletes==0 && !access(original,F_OK)); // preflight does not start reading game data
    pending_donor=false; donor_during_check=true;
    delete_verified_duplicates(&browser);
    assert(starts==5 && deletes==0 && !access(original,F_OK));
    donor_during_check=false;
    pending_donor=false;
    put("replacement.nup");
    replace_source=true;
    delete_verified_duplicates(&browser);
    assert(starts==6 && deletes==0 && !access(original,F_OK));
    replace_source=false;
    delete_verified_duplicates(&browser);
    assert(starts==7 && deletes==1 && access(original,F_OK));
    puts("Verified duplicate deletion: corruption, cancellation, missing copy, DLC, donor recovery and replaced originals preserve the source.");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-duplicates-") as directory:
    work = Path(directory)
    source_file = work / "duplicate.c"
    source_file.write_text(test)
    binary = work / "duplicate"
    subprocess.run(["cc", "-std=c17", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror",
                    source_file, "-o", binary], check=True)
    subprocess.run([binary], cwd=work, check=True)
