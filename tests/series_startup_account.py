"""Check automatic startup-user metadata selection with bounded reads."""
from pathlib import Path
import os
import subprocess
import tempfile
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-startup-account-") as temporary:
    work = Path(temporary)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-ffunction-sections", "-fdata-sections",
                    "tests/startup_account.c", "src/nup.c", "src/nup_lz4b.c", "-lzstd",
                    "-Wl,--gc-sections", "-o", work / "check"], cwd=repo, check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    boot = (repo / "src/boot.c").read_text()
    start = boot.index("int iz_probe_startup_account(")
    probe = boot[start:boot.index("\n}\n", start) + 2]
    (work / "loose.c").write_text(r'''
#include "game_account.h"
#include "nup_parts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
typedef struct { NupParts parts; } SdNup;
static bool open_nup(SdNup *file, const char *path) { (void)file; (void)path; return false; }
static void close_nup(SdNup *file) { (void)file; }
''' + probe + r'''
int main(int argc, char **argv) {
    assert(argc == 3);
    assert(iz_probe_startup_account(argv[1]) == atoi(argv[2]));
}
''')
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-ffunction-sections", "-fdata-sections",
                    work / "loose.c", "src/nup.c", "src/nup_parts.c", "src/nup_lz4b.c", "-lzstd",
                    "-Wl,--gc-sections", "-o", work / "loose"], cwd=repo, check=True)
    folder = work / "prepared"
    folder.mkdir()
    control = folder / "control.nacp"
    def run(expected):
        subprocess.run([work / "loose", folder, str(expected)], check=True,
                       env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    run(-1)
    for mode in (0, 1, 2, 255):
        data = bytearray(0x4000)
        data[0x3025] = mode
        control.write_bytes(data)
        run(mode if mode < 3 else -1)
        assert control.read_bytes() == data
    for length in (0x3026, 0x4001):
        control.write_bytes(bytes(length))
        run(-1)
    control.unlink()
    original = work / "external.nacp"
    original.write_bytes(bytes(0x4000))
    control.symlink_to(original)
    run(-1)
    assert original.read_bytes() == bytes(0x4000)
    print("Prepared-game policy: all modes, missing/short/oversized control and symlink rejection passed.")
    core = (repo / "src/layered/upstream/lfs_core.h").read_text()
    reader = core[core.index('static void name_and_user_of('):core.index('static void name_of(')]
    (work / "donor.c").write_text(r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layered/upstream/lfs_run.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef unsigned char u8;
typedef struct { char name[64]; } NacpLanguageEntry;
static struct {
    struct {
        u8 startup_user_account, startup_user_account_option, user_account_switch_lock, titles_data_format, logo_handling;
        struct {
            NacpLanguageEntry lang[16];
            struct { u32 buffer_size; u8 buffer[256]; } compressed_data;
        } lang_data;
    } nacp;
} data, *ctl = &data;
enum { NsApplicationControlSource_CacheOnly, NsApplicationControlSource_Storage };
static int source, reads;
static int control_of(u64 id, int src) { assert(id==7); ++reads; return source==src; }
static int inflate_raw(const u8 *p, u32 n, u8 *o, size_t cap) {
    (void)p;(void)n;(void)o;(void)cap;return -1;
}
''' + reader + r'''
int main(void) {
    LfsStartupUser user = {0};
    char name[80];
    strcpy(ctl->nacp.lang_data.lang[0].name,"Donor");
    const char *labels[]={"No startup user required","User required","Linked user required","Startup user unknown"};
    for (unsigned i=0;i<4;i++) {
        reads=0;
        source=i%2;
        ctl->nacp.startup_user_account=i==3?255:i;
        ctl->nacp.startup_user_account_option=0x40;
        ctl->nacp.user_account_switch_lock=1;
        ctl->nacp.logo_handling=i;
        name_and_user_of(7,name,sizeof name,&user);
        assert(!strcmp(name,"Donor") && reads==source+1 && user.read);
        assert(user.logo==br_logo_policy(i));
        assert(user.options==0x40 && user.switch_lock==1 && !strcmp(lfs_startup_user_label(user),labels[i]));
    }
    ctl->nacp.titles_data_format=1;
    ctl->nacp.startup_user_account=1;
    name_and_user_of(7,name,sizeof name,&user);
    assert(!name[0] && user.read && user.mode==1);
    source=-1;
    name_and_user_of(7,name,sizeof name,&user);
    assert(!name[0] && !user.read && !strcmp(lfs_startup_user_label(user),labels[3]));
    name_and_user_of(7,name,sizeof name,NULL);
}
''')
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", work / "donor.c", "-o", work / "donor"],
                   cwd=repo, check=True)
    subprocess.run([work / "donor"], check=True)
    print("Donor policy: cached and storage reads, invalid mode, malformed title and stale user reset passed.")
