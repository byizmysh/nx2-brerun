"""Exclude the upstream crash reporter's self-test from installed builds."""
from hashlib import sha256
from pathlib import Path


def remove_fault_test(loader):
    """Edit a generated source copy only. Keep the actual fault handler."""
    text = loader.read_text()
    if "faulttest" not in text:
        return
    start = text.index('        FILE *test = fopen(NX2_F("faulttest")')
    end = text.index('\n        }\n', start) + len('\n        }\n')
    digest = sha256(text[start:end].encode()).hexdigest()
    clean = text[:start] + text[end:]
    if digest != '31b1e88dceeefe47466aab148b9066bdd0278b68eeb8d8150c82f68c23fb2441' or 'faulttest' in clean:
        raise ValueError(f"{loader}: unexpected runtime self-test, check before packaging")
    loader.write_text(clean)


def protect_host_thumbnail(runtime):
    path = runtime / "svc.c"
    text = path.read_text()
    keep = "static int session_kept(const char *n) {"
    dispatch = "    const char *who = session_name(h);"
    if text.count(keep) != 1 or text.count(dispatch) != 1:
        raise ValueError(f"{path}: review host thumbnail protection before packaging")
    header = Path(__file__).resolve().parents[1] / "src/host_thumbnail.h"
    (runtime / header.name).write_bytes(header.read_bytes())
    text = text.replace(keep, '#include "host_thumbnail.h"\n' + keep +
                        '\n    if (br_picture_service(n)) return 1;')
    path.write_text(text.replace(dispatch, dispatch + '\n    if (br_keep_host_picture(who, m, 256)) { r[0] = 0; return; }'))


def add_startup_detail(runtime):
    """Same opt-in, bounded startup timeline for both Direct loaders."""
    for name in ("direct_detail.h", "direct_detail.inc"):
        (runtime/name).write_bytes((Path(__file__).resolve().parents[1]/"src"/name).read_bytes())
    main = runtime / "main.c"
    text = main.read_text()
    for anchor, insert in (
        ('#include "nx2.h"', '#include "direct_detail.inc"'),
        ('    nx2_log_start();', '''    br_detail_on = br_detail_consume(NX2_F(BR_DETAIL_NAME));
    if (br_detail_on) br_detail_begin = armGetSystemTick();
    br_detail_sample("Loader", heap_host, heap_given);'''),
        ('    nx2_log("[nx2] the game\'s heap is ready\\n");', '    br_detail_sample("Heap ready", heap_host, heap_given);'),
        ('    if (nx2_ownapplet) {', None),
        ('    nx2_host_capture();', '    br_detail_sample("Display handoff", heap_host, heap_given);'),
    ):
        if anchor not in text:
            raise ValueError(f"Missing startup phase in {main}: {anchor}")
        if insert is None:
            text = text.replace(anchor, '    br_detail_sample("Modules ready", heap_host, heap_given);\n' + anchor, 1)
        else:
            text = text.replace(anchor, anchor + '\n' + insert, 1)
    main.write_text(text)


def guard_exit_report(runtime):
    """Use only the current frame and keep the original termination calls."""
    path = runtime / "hostend.c"
    header = Path(__file__).resolve().parents[1] / "src/direct_exit_report.inc"
    text = path.read_text()
    begin = text.index("static void said(")
    end = text.index("Result __real_svcBreak(", begin)
    argument = "size == 4 && address ? *(const u32 *)address : address"
    if text.count(argument) != 1 or text.count('__builtin_frame_address(1)') != 1:
        raise ValueError(f"{path}: review host exit reporting before packaging")
    (runtime / header.name).write_bytes(header.read_bytes())
    text = text[:begin] + '#include "direct_exit_report.inc"\n\n' + text[end:]
    path.write_text(text.replace(argument, "address"))
