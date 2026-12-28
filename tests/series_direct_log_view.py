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
    IzDiagnosticLog ldn={.text=strdup("[ipc] ldn:u (handle 820) type 4 command 3: kernel 0, result c2cb, from sdk+38\n")};
    assert(iz_wireless_note(&ldn));
    assert(iz_wireless_report(&ldn,0x444,0x987,"1.2.3"));
    assert(strstr(ldn.text,"2203-0097") && strstr(ldn.text,"0000000000000987") &&
           strstr(ldn.text,"1.2.3") && !strstr(ldn.text,"handle"));
    free(ldn.text);
    ldn=(IzDiagnosticLog){.text="[ipc] test (handle 404) type 4 command 9: kernel 0, result c2cb, from sdk\n"
        "[ipc] ldn:u (handle 824) type 4 command 2: kernel 0, result c2cb0, from sdk\n"
        "[applet] the SDK reports why the game ends (result c2cb)"};
    assert(!iz_wireless_note(&ldn));
    ldn.text="[applet] the SDK reports why the game ends (result C2CB): end\n";
    assert(iz_wireless_note(&ldn));
    ldn.tail_unavailable=true;
    assert(!iz_wireless_note(&ldn));
    ldn=(IzDiagnosticLog){0};
    assert(iz_wireless_report(&ldn,0,0,"\nFake") && strstr(ldn.text,"No readable") && !strstr(ldn.text,"Fake"));
    free(ldn.text);
    char trace[512]="[call] _ZN5movie12VideoDecoder\n[call] _ZN2nn5audio19OpenDefaultAudioOut\n"
        "[call] _ZN2nn5audio20AppendAudioOutBuffer\n[nvn] 256 pictures shown in 4300 ms\n";
    IzDiagnosticLog media={.text=trace,.cropped=true};
    assert(!iz_direct_media_note(&media));
    strcat(trace,"[nvn] 256 pictures shown in 4300 ms\n");
    assert(iz_direct_media_note(&media));
    media.tail_unavailable=true;
    assert(!iz_direct_media_note(&media));
    media.tail_unavailable=false;
    strcat(trace,"[call] _ZN2nn5audio13StartAudioOut\n");
    assert(!iz_direct_media_note(&media));
    media.text="[movie] VP9 SDK output FA66F\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"Retry Direct"));
    media.text="[movie] VP9 SDK RAM selected\n[movie] VP9 SDK output FA66F\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"software decoding"));
    media.text="[movie] VP9 software retry after hardware FA66F\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"LayeredFS"));
    char both[384]="[movie] VP9 transfer failed at setup rc=200f3, restoring SDK\n"
                   "[movie] VP9 SDK output FA66F\n[media] state=no-start\n";
    media.text=both;
    assert(strstr(iz_direct_media_note(&media),"200F3, FA66F") && strstr(iz_direct_media_note(&media),"Switch 1 host"));
    strcat(both,"[media] state=read-error\n");
    assert(strstr(iz_direct_media_note(&media),"RomFS"));
    strcat(both,"[media] state=released\n");
    assert(!iz_direct_media_note(&media));
    strcat(both,"[movie] VP9 format=3 mode=2 methods=7ff transfer=0\n[movie] VP9 SDK output FA66F\n[media] state=no-start\n");
    assert(strstr(iz_direct_media_note(&media),"Retry Direct"));
    media.text="[movie] VP9 transfer failed at setup\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"hardware transfer"));
    media.text="[movie] VP9 transfer failed at setup\n[media] state=read-error\n";
    assert(strstr(iz_direct_media_note(&media),"RomFS"));
    media.text="[movie] VP9 transfer failed at setup\n[media] state=released\n";
    assert(!iz_direct_media_note(&media));
    media.text="[movie] VP9 transfer texture delivered\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"reached the player"));
    char failed[]="[video] VP9 first output failed rc=fa66f action=end-of-stream\n"
                  "[media] state=no-start\n";
    media.text=failed;
    assert(strstr(iz_direct_media_note(&media),"FA66F"));
    media.text="[video] VP9 first output failed rc=fa66f action=end-of-stream";
    assert(!iz_direct_media_note(&media));
    media.text="[video] VP9 first output failed rc=fa66f action=end-of-stream\n[media] state=read-error\n";
    assert(strstr(iz_direct_media_note(&media),"RomFS"));
    media.text="[movie] VP9 first frame copied to player\n[media] state=no-start\n";
    assert(strstr(iz_direct_media_note(&media),"reached the player"));
    media.text="[movie] VP9 failed at packet after 1 frames\n";
    assert(strstr(iz_direct_media_note(&media),"decoding failed"));
    media.text="[movie] VP9 failed at packet after 1 frames\n[media] state=read-error\n";
    assert(strstr(iz_direct_media_note(&media),"RomFS"));
    if (!strcmp(argv[1], "profile")) {
        IzDiagnosticLog view = {0};
        const char *error = NULL;
        assert(iz_read_diagnostic_log(argv[2], &view, &error));
        assert(!view.tail_unavailable && view.cropped == (argv[3][0] == '1'));
        printf("%d\n", iz_diagnostic_profile_failure(&view));
        view.tail_unavailable = true;
        assert(!iz_diagnostic_profile_failure(&view));
        free(view.text);
        return 0;
    }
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

profile_unavailable = b"[ipc] appletOE (handle 4181f6) type 6 command 1: kernel 0, result 480, from sdk+1a5520\n"
try_profile = b"[call] _ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE, from main+12030f0\n"
try_nickname = b"[call] _ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE, from main+3c35a4c\n"
account_unavailable = b"[ipc] acc:u0 (handle 6001c4) type 6 command 5: kernel 0, result 60a, from sdk+1a5520\n"
terminal_result = b"[applet] the SDK reports why the game ends (result 60a): kept from the system\n"
terminal_break = b"[svc] Break: the result given is 60a\n"
body = profile_unavailable + try_profile + try_nickname + account_unavailable + terminal_result + terminal_break
applet_success = profile_unavailable.replace(b"result 480", b"result 0")
fallback_success = b"[applet] restored the verified launch profile after result 0x480\n"
padding = b"[svc] Earlier diagnostic line from the same run\n" * 1800

profile_cases = {
    "legacy": (body, True, False),
    "cropped": (padding + body, True, True),
    "cropped-away-proof": (profile_unavailable + try_profile + padding +
                           try_nickname + account_unavailable + terminal_result + terminal_break, False, True),
    "crlf": (body.replace(b"\n", b"\r\n"), True, False),
    "call-before-reply": (try_profile + profile_unavailable + body[len(profile_unavailable + try_profile):], True, False),
    "successful-reply": (body.replace(try_nickname, applet_success + try_nickname), False, False),
    "verified-fallback": (body.replace(try_nickname, fallback_success + try_nickname), False, False),
    "no-account-query": (body.replace(try_profile, b""), False, False),
    "unrelated-account-query": (body.replace(try_profile, b"[svc] Other request\n" * 12 + try_profile), False, False),
    "no-applet-error": (body.replace(profile_unavailable, b""), False, False),
    "lookalike-applet-code": (body.replace(b"result 480,", b"result 4800,"), False, False),
    "wrong-applet-opcode": (body.replace(b"command 1:", b"command 2:"), False, False),
    "wrong-account-service": (body.replace(b"acc:u0", b"acc:u1"), False, False),
    "wrong-account-opcode": (body.replace(b"command 5:", b"command 4:"), False, False),
    "kernel-error": (body.replace(b"kernel 0, result 480", b"kernel 480, result 480"), False, False),
    "out-of-order": (account_unavailable + body.replace(account_unavailable, b""), False, False),
    "out-of-order-terminal": (terminal_break + body.replace(terminal_break, b""), False, False),
    "no-terminal-abort": (body.replace(terminal_break, b""), False, False),
    "wrong-terminal-result": (body.replace(terminal_result, terminal_result.replace(b"60a", b"480")), False, False),
    "unrelated-abort": (body.replace(terminal_break, terminal_break.replace(b"60a", b"402")), False, False),
}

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

        crash = data / "crash.txt"
        for label, (report, hint, cropped) in profile_cases.items():
            crash.write_bytes(report)
            run = subprocess.run(
                [binary, "profile", crash, str(int(cropped))], capture_output=True, text=True,
                env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "UBSAN_OPTIONS": "halt_on_error=1"},
            )
            assert run.returncode == 0 and run.stdout.strip() == str(int(hint)), (layout, label, run)
            assert crash.read_bytes() == report

print("Previous direct game log lookup, bounded view and full export passed for both SD layouts.")
print("Direct crash profile hint checks the ordered service and abort evidence within the bounded report in both layouts.")
