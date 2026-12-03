#!/usr/bin/env python3
import os
from pathlib import Path
import subprocess
import tempfile


project = Path(__file__).resolve().parents[1]
browser = (project / "src/browser.c").read_text()
open_log = browser.split("static void open_diagnostic_log(", 1)[1].split("static bool check_switch_image(", 1)[0]
previous = open_log.split("} else if (b->diagnostic == DIAG_PREVIOUS_GAME_LOG) {", 1)[1].split("} else if", 1)[0]
assert "diagnostic_available(game, DIAG_PREVIOUS_GAME_LOG)" in previous
assert "iz_game_data_path(self, game->title_id" in previous
assert "iz_diagnostic_previous_log_path(path, sizeof(b->log_path))" in previous
assert "iz_read_diagnostic_log(path, &b->log, &error)" in open_log

harness = r"""
#include "diagnostic_log.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    assert(argc == 4);
    char source[512];
    assert(strlen(argv[1]) < sizeof source);
    strcpy(source, argv[1]);
    if (!iz_diagnostic_previous_log_path(source, sizeof source)) return 1;

    char compact[512];
    strcpy(compact, argv[1]);
    assert(!iz_diagnostic_previous_log_path(compact, strlen(compact) + sizeof("/log.prev.txt") - 1));
    assert(!strcmp(compact, argv[1]));
    assert(iz_diagnostic_previous_log_path(compact, strlen(compact) + sizeof("/log.prev.txt")));
    assert(!strcmp(compact, source));

    IzDiagnosticLog view;
    const char *error = NULL;
    assert(iz_read_diagnostic_log(source, &view, &error));
    assert(view.cropped && !view.tail_unavailable);
    assert(strstr(view.text, "Completed frame"));
    assert(!strstr(view.text, "Beginning of the previous run"));
    free(view.text);

    char export_name[IZ_LOG_EXPORT_NAME_CAP];
    assert(iz_export_diagnostic_log(source, argv[2], "Fixture Game", argv[3], export_name));
    puts(export_name);
}
"""

with tempfile.TemporaryDirectory(prefix="brerun-previous-log-") as directory:
    root = Path(directory)
    test = root / "reader.c"
    test.write_text(harness)
    binary = root / "reader"
    subprocess.run(
        [
            "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1",
            "-fsanitize=address,undefined", "-no-pie", "-I", project / "src",
            test, project / "src/diagnostic_log.c", "-o", binary,
        ],
        check=True,
    )
    expected = b"Beginning of the previous run\n" + b"Completed frame\n" * 5500
    for layout in ("switch/nx2-brerun", "iz2s/modules/nx2-brerun"):
        data = root / "sdmc:" / layout / "nup-0400486024dec000"
        data.mkdir(parents=True)
        canonical = data / "log.prev.txt"
        export = data.parent / "nx2-brerun-logs"
        current = data / "log.txt"
        current.write_bytes(expected.replace(b"previous run", b"current run"))
        (data / "log.prev.hold").write_bytes(expected.replace(b"previous run", b"held run"))
        (data / "log.prev.hold.owner").write_bytes(b"NX2-BRERUN-LOG-ROTATION-V1\n")

        def verify(return_code):
            run = subprocess.run(
                [binary, data, export, "Previous game log"], capture_output=True, text=True,
                env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "UBSAN_OPTIONS": "halt_on_error=1"},
            )
            assert run.returncode == return_code, (layout, run.returncode, run.stderr)
            if return_code == 0:
                exported = export / run.stdout.strip()
                assert "Previous game log" in exported.name
                assert exported.read_bytes() == expected

        verify(1)  # Current and held logs are never returned by the canonical view.
        canonical.write_bytes(b"")
        verify(1)
        canonical.unlink()
        canonical.mkdir()
        verify(1)
        canonical.rmdir()
        canonical.symlink_to(current)
        verify(1)
        canonical.unlink()
        canonical.write_bytes(expected)
        verify(0)
        assert canonical.read_bytes() == expected

print("Previous direct game log lookup, bounded view and full export passed for both SD layouts.")
