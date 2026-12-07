"""Exercise the shared C/C++ NUP layout validator without archive payloads."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
code = r'''
#include "nup_toc_layout.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    IzNupTocLayout out = {0, 0, 0, 0};
    assert(iz_nup_toc_layout(136, 1, 1, 0, 136, 0, &out));
    assert(out.dirs_at == 112 && out.files_at == 136 && out.children_at == 136 && !out.children_count);
    assert(iz_nup_toc_layout(223, 1, 1, 1, 220, 3, &out));
    assert(out.children_at == 216 && out.children_count == 1);
    const uint64_t bad[] = {NUP_NODE_LIMIT + 1, UINT32_MAX, UINT64_MAX};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        assert(!iz_nup_toc_layout(NUP_TOC_LIMIT, 1, bad[i], 0, 1000, 0, NULL));
        assert(!iz_nup_toc_layout(NUP_TOC_LIMIT, 1, 1, bad[i], 1000, 0, NULL));
        assert(!iz_nup_toc_layout(NUP_TOC_LIMIT, 1, 1, 0, bad[i], UINT64_MAX, NULL));
    }
    assert(!iz_nup_toc_layout(136, 0, 1, 0, 136, 0, NULL));
    assert(!iz_nup_toc_layout(136, NUP_PACKAGE_LIMIT + 1, 1, 0, 136, 0, NULL));
    assert(!iz_nup_toc_layout(136, 1, 0, 0, 136, 0, NULL));
    assert(!iz_nup_toc_layout(136, 1, 1, 0, 135, 0, NULL));
    assert(!iz_nup_toc_layout(140, 1, 1, 0, 137, 0, NULL));
    assert(!iz_nup_toc_layout(136, 1, 1, 0, 136, 1, NULL));
    assert(!iz_nup_toc_layout(NUP_TOC_LIMIT + 1, 1, 1, 0, 136, 0, NULL));
    assert(!iz_nup_toc_layout(47, 1, 1, 0, 136, 0, NULL));
    assert(iz_nup_toc_layout(NUP_TOC_LIMIT, NUP_PACKAGE_LIMIT, NUP_NODE_LIMIT, 0,
           48 + NUP_PACKAGE_LIMIT * 64 + NUP_NODE_LIMIT * 24, 0, NULL));
    assert(!iz_nup_toc_layout(NUP_TOC_LIMIT, 1, 1, 0, 136 + (2 * NUP_NODE_LIMIT + 1) * 4, 0, NULL));
    puts("NUP layout: valid boundaries, counts, name pool, child alignment, limits and rejected ranges passed.");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-nup-layout-") as temporary:
    work = Path(temporary)
    for compiler, suffix, standard in (("cc", "c", "c17"), ("c++", "cpp", "c++17")):
        source = work / ("check." + suffix)
        source.write_text(code)
        subprocess.run([compiler, "-std=" + standard, "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-omit-frame-pointer", "-no-pie", "-Isrc", source, "-o", work / "check"], cwd=repo, check=True)
        subprocess.run([work / "check"], check=True,
                       env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
