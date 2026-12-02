"""Verify the installed save-module lookup with ordinary files in both SD layouts."""
from pathlib import Path
import subprocess
import tempfile


project = Path(__file__).resolve().parents[1]
check = r'''
#include "install_layout.h"
#include "settings.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *io_error_path;
int __real_lstat(const char *path, struct stat *info);
int __wrap_lstat(const char *path, struct stat *info) {
    if (io_error_path && !strcmp(path, io_error_path)) {
        errno = EIO;
        return -1;
    }
    return __real_lstat(path, info);
}

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    assert(file && fputs(text, file) >= 0 && !fclose(file));
}

static void found(const char *expected, uint64_t expected_size) {
    char path[512];
    uint64_t size;
    assert(iz_save_module_path(path, sizeof path, &size));
    assert(!strcmp(path, expected) && size == expected_size);
}

static void rejected(int problem) {
    char path[512];
    assert(!iz_save_module_path(path, sizeof path, NULL));
    assert(errno == problem);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const bool iz2s = !strcmp(argv[1], "iz2s");
    const char *preferred = iz2s ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
    const char *alternate = iz2s ? KAIHEN_APP_ROOT : IZ2S_APP_ROOT;
    assert(!strcmp(iz_install_root(), preferred));
    char active[512], other[512], data[512];
    snprintf(active, sizeof active, "%s/standin.nso", preferred);
    snprintf(other, sizeof other, "%s/standin.nso", alternate);
    assert(iz_app_data_path(NULL, "nup-test/save", data, sizeof data));
    rejected(ENOENT);  // The other edition's installed modules are separate.

    assert(!mkdir(alternate, 0700));
    write_file(other, "backup layout");
    found(other, 13);
    assert(!mkdir(preferred, 0700));
    found(other, 13);
    write_file(active, "current");
    found(active, 7);
    write_file(active, "");
    found(active, 0);  // The loader will reject it without trying another file.

    io_error_path = active;
    rejected(EIO);
    io_error_path = preferred;
    rejected(EIO);
    io_error_path = NULL;
    assert(!unlink(active));
    assert(!mkdir(active, 0700));
    rejected(EINVAL);
    assert(!rmdir(active));
    assert(!mkfifo(active, 0600));
    rejected(EINVAL);
    assert(!unlink(active));
    assert(!symlink("missing-file", active));
    rejected(EINVAL);
    assert(!unlink(active));
    assert(!rmdir(preferred));
    write_file(preferred, "wrong folder type");
    rejected(ENOTDIR);
    assert(!unlink(preferred));
    assert(!symlink("missing-folder", preferred));
    rejected(ENOTDIR);
    assert(!unlink(preferred));

    char too_short[2];
    assert(!iz_save_module_path(too_short, sizeof too_short, NULL) && errno == ENAMETOOLONG);
    found(other, 13);
    char final_data[512];
    assert(!strcmp(iz_install_root(), preferred));
    assert(iz_app_data_path(NULL, "nup-test/save", final_data, sizeof final_data));
    assert(!strcmp(data, final_data));
    assert(!unlink(other));
    assert(!mkdir(other, 0700));
    rejected(EINVAL);
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-save-module-path-") as directory:
    scratch = Path(directory)
    test_source = scratch / "check.c"
    test_source.write_text(check)
    for build in ("regular", "test"):
        edition = ["-DIZ_BRERUN_TEST_INSTALL"] if build == "test" else []
        executable = scratch / build
        subprocess.run(["cc", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-D__SWITCH__", *edition, "-ffunction-sections", "-fdata-sections", "-Isrc",
                        test_source, "src/settings.c", "-Wl,--gc-sections", "-Wl,--wrap=lstat",
                        "-o", executable], cwd=project, check=True)
        for layout in ("kaihen", "iz2s"):
            card = scratch / (build + "-" + layout)
            sd = card / "sdmc:"
            other_edition = "nx2-brerun-test" if build == "regular" else "nx2-brerun"
            for folder in (sd / "switch", sd / "iz2s/modules"):
                installed = folder / other_edition
                installed.mkdir(parents=True)
                (installed / "standin.nso").write_bytes(b"belongs to the other edition")
            if layout == "iz2s":
                (sd / "iz2s/iz2sciv-sd-manifest.json").write_text('{"format":"iz2sciv.sd.v1"}')
            subprocess.run([executable, layout], cwd=card, check=True, timeout=10)

print("Save-module path: both layouts and editions passed absence, wrong types, I/O errors, and data-root isolation.")
