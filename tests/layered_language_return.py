#!/usr/bin/env python3
"""Exercise the production language rollback and manual return paths on host."""

from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LAYOUTS = ("switch/nx2-brerun", "iz2s/modules/nx2-brerun")
MODULES = ("sdk", "main")
ORIGINAL = b"original module\x00\x01"
PATCHED = b"language-patched module\x00\x02"
PENDING = b"partial replacement module\x00\x03"
FOREIGN = b"foreign module\x00\x04"
INTERRUPTED = 80

PROBE = r"""
#include "layered/language.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *fault, *from, *to;
static bool reached;
int __real_rename(const char *old_path, const char *new_path);
int __real_renameat2(int old_dir, const char *old_path, int new_dir, const char *new_path, unsigned flags);
int __real_fsync(int fd);

static bool rename_fault(const char *source, const char *target) {
    if (!from || !to || strcmp(source, from) || strcmp(target, to)) return false;
    if (!strcmp(fault, "sync")) return false;
    reached = true;
    if (!strcmp(fault, "before")) _exit(80);
    if (!strcmp(fault, "collision")) {
        static const char foreign[] = "foreign module\0\4";
        const int fd = open(target, O_WRONLY | O_CREAT | O_EXCL, 0666);
        assert(fd >= 0 && write(fd, foreign, sizeof foreign - 1) == (ssize_t)(sizeof foreign - 1) && !close(fd));
    }
    return !strcmp(fault, "after");
}

int __wrap_rename(const char *source, const char *target) {
    const bool cut = rename_fault(source, target);
    const int result = __real_rename(source, target);
    if (!result && cut) _exit(80);
    return result;
}

int __wrap_renameat2(int old_dir, const char *source, int new_dir, const char *target, unsigned flags) {
    assert(old_dir == AT_FDCWD && new_dir == AT_FDCWD && flags == RENAME_NOREPLACE);
    const bool cut = rename_fault(source, target);
    const int result = __real_renameat2(old_dir, source, new_dir, target, flags);
    if (!result && cut) _exit(80);
    return result;
}

int __wrap_fsync(int fd) {
    if (fault && !strcmp(fault, "sync") && access(from, F_OK) && !access(to, F_OK) && !reached) {
        reached = true;
        errno = ENOSPC;
        return -1;
    }
    return __real_fsync(fd);
}

int main(int argc, char **argv) {
    assert(argc == 4 || argc == 7);
    if (argc == 7) {
        fault = argv[4];
        from = argv[5];
        to = argv[6];
    }
    const bool result = !strcmp(argv[1], "manual") ? iz_layered_return_game_sdk(argv[2], argv[3]) :
                         iz_layered_restore_game_sdk(argv[2]);
    if (fault) assert(reached);
    return result ? 0 : 1;
}
"""


def build_probe(folder):
    # Only the restoration entry points remain after section GC. The two
    # stand-ins let the unrelated Switch runtime types parse on the host.
    (folder / "switch.h").write_text(
        "#include <stddef.h>\nvoid sha256CalculateHash(void *, const void *, size_t);\n"
    )
    (folder / "nx2.h").write_text(
        "#include <stdint.h>\n"
        "typedef struct { uint64_t end; } Nx2Module;\n"
        "typedef struct { uint64_t image_size, prefix; } Nx2Image;\n"
    )
    source = folder / "probe.c"
    source.write_text(PROBE)
    probe = folder / "probe"
    subprocess.run([
        "cc", "-D_GNU_SOURCE", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-ffunction-sections",
        "-fdata-sections", "-I", str(folder), "-I", str(ROOT / "src"),
        str(source), str(ROOT / "src/layered/game_language.c"), str(ROOT / "src/layered/file_return.c"),
        "-Wl,--gc-sections", "-Wl,--wrap=rename", "-Wl,--wrap=renameat2", "-Wl,--wrap=fsync",
        "-lcrypto", "-o", str(probe),
    ], check=True)
    return probe


class Fixture:
    def __init__(self, base, probe, layout):
        self.base = base
        self.probe = probe
        home = Path("sdmc:") / layout / "Game"
        self.claim_path = home / ".brerun-return-0100000000001000-0"
        self.exefs_path = self.claim_path / "exefs"
        self.claim = base / self.claim_path
        self.exefs = base / self.exefs_path
        self.exefs.mkdir(parents=True)
        (self.exefs / "unrelated").write_bytes(FOREIGN)
        self.save = base / home / "save-lfs-1" / "account" / "progress"
        self.save.parent.mkdir(parents=True)
        self.save.write_bytes(b"account progress")

    def populate(self, module):
        (self.exefs / module).write_bytes(PATCHED)
        (self.exefs / (module + ".brerun-original")).write_bytes(ORIGINAL)
        (self.exefs / (module + ".brerun-pending")).write_bytes(PENDING)

    def run(self, *fault, mode="manual", expect=0):
        result = subprocess.run([self.probe, mode, self.exefs_path, self.claim_path, *fault], cwd=self.base)
        assert result.returncode == expect, (self.base.name, fault, result.returncode)
        assert (self.exefs / "unrelated").read_bytes() == FOREIGN
        assert self.save.read_bytes() == b"account progress"

    def verify_original(self, module, pending=True):
        assert (self.exefs / module).read_bytes() == ORIGINAL
        assert not (self.exefs / (module + ".brerun-original")).exists()
        assert not (self.exefs / (module + ".brerun-pending")).exists()
        assert (self.claim / (".retained-language-" + module)).read_bytes() == PATCHED
        if pending:
            assert (self.claim / (".retained-language-" + module + ".brerun-pending")).read_bytes() == PENDING


def tree(folder):
    return {path.relative_to(folder): path.read_bytes() if path.is_file() else None for path in folder.rglob("*")}


def check_layout(folder, probe, layout):
    clean = Fixture(folder / "complete", probe, layout)
    for module in MODULES:
        clean.populate(module)
    clean.run()
    for module in MODULES:
        clean.verify_original(module)
    before = tree(clean.claim)
    clean.run()
    assert tree(clean.claim) == before

    normal = Fixture(folder / "normal", probe, layout)
    for module in MODULES:
        normal.populate(module)
    normal.run(mode="normal")
    assert sorted(p.name for p in normal.exefs.iterdir()) == ["main", "sdk", "unrelated"]
    assert list(normal.claim.iterdir()) == [normal.exefs]
    assert all((normal.exefs / module).read_bytes() == ORIGINAL for module in MODULES)

    for module in MODULES:
        pending = module + ".brerun-pending"
        original = module + ".brerun-original"
        active_archive = ".retained-language-" + module
        pending_archive = ".retained-language-" + pending
        ordinary = Fixture(folder / (module + "-normal-promotion-race"), probe, layout)
        ordinary.populate(module)
        ordinary.run("collision", ordinary.exefs_path / original, ordinary.exefs_path / module,
                     mode="normal", expect=1)
        assert (ordinary.exefs / module).read_bytes() == FOREIGN
        assert (ordinary.exefs / original).read_bytes() == ORIGINAL
        assert list(ordinary.claim.iterdir()) == [ordinary.exefs]

        partial = Fixture(folder / (module + "-pending-only"), probe, layout)
        (partial.exefs / module).write_bytes(ORIGINAL)
        (partial.exefs / pending).write_bytes(PENDING)
        partial.run()
        assert (partial.exefs / module).read_bytes() == ORIGINAL
        assert (partial.claim / pending_archive).read_bytes() == PENDING
        assert not (partial.claim / active_archive).exists()

        occupied = Fixture(folder / (module + "-preexisting-archive"), probe, layout)
        occupied.populate(module)
        (occupied.claim / pending_archive).write_bytes(FOREIGN)
        before = tree(occupied.claim)
        occupied.run(expect=1)
        assert tree(occupied.claim) == before

        occupied = Fixture(folder / (module + "-active-directory"), probe, layout)
        (occupied.exefs / original).write_bytes(ORIGINAL)
        (occupied.exefs / module).mkdir()
        (occupied.exefs / module / "foreign").write_bytes(FOREIGN)
        before = tree(occupied.claim)
        occupied.run(expect=1)
        assert tree(occupied.claim) == before

        future = Fixture(folder / (module + "-promotion-race"), probe, layout)
        future.populate(module)
        future.run("collision", future.exefs_path / original, future.exefs_path / module, expect=1)
        assert (future.exefs / module).read_bytes() == FOREIGN
        assert (future.claim / active_archive).read_bytes() == PATCHED
        assert (future.exefs / original).read_bytes() == ORIGINAL
        before = tree(future.claim)
        future.run(expect=1)
        assert tree(future.claim) == before
        (future.exefs / module).rename(future.base / "external-copy")
        future.run()
        future.verify_original(module)
        assert (future.base / "external-copy").read_bytes() == FOREIGN

        for suffix, source, destination in (
            ("pending", pending, pending_archive),
            ("retirement", module, active_archive),
            ("promotion", original, "exefs/" + module),
        ):
            for cut in ("before", "after", "sync"):
                crash = Fixture(folder / f"{module}-{suffix}-{cut}", probe, layout)
                crash.populate(module)
                crash.run(cut, crash.exefs_path / source, crash.claim_path / destination,
                          expect=1 if cut == "sync" else INTERRUPTED)
                if cut == "before":
                    assert (crash.exefs / source).is_file() and not (crash.claim / destination).exists()
                else:
                    assert not (crash.exefs / source).exists() and (crash.claim / destination).is_file()
                crash.run()
                crash.verify_original(module)


def main():
    with tempfile.TemporaryDirectory(prefix="brerun-language-return-") as temp:
        folder = Path(temp)
        probe = build_probe(folder)
        for index, layout in enumerate(LAYOUTS):
            check_layout(folder / str(index), probe, layout)
    print("Language module return: both layouts and both modules, occupied files, collision, process cuts, sync faults and normal rollback passed.")


if __name__ == "__main__":
    main()
