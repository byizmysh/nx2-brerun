"""Use identical filesystem error handling in both generated Direct catalogues."""
from pathlib import Path


def check_mod_paths(runtime):
    path = runtime / "hook.c"
    text = path.read_text()
    multiple = 'nx2_mods_code[k]' in text
    folder = 'nx2_mods_code[k]' if multiple else 'nx2_mods_code'
    failure = 'continue' if multiple else 'return 0'
    edits = [
        ('#include <string.h>', '#include <string.h>\n#include "direct_mod_paths.h"'),
        (f'snprintf(path, sizeof path, "%s/%s", {folder}, name);',
         f'if (!br_mod_path(path, sizeof path, {folder}, name)) {failure};'),
        ('for (struct dirent *e; (e = readdir(d)) != NULL;) {',
         '''int incomplete = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            incomplete = errno != 0;
            break;
        }'''),
        ('    closedir(d);\n    qsort(names,',
         r'''    if (closedir(d) != 0 || incomplete) {
        nx2_log("[mods] Directory read failed. Skipping this folder.\n");
        return;
    }
    qsort(names,'''),
        ('snprintf(path, sizeof path, "%s/%s", folder, names[k]);',
         r'''if (!br_mod_path(path, sizeof path, folder, names[k])) {
            nx2_log("[mods] Invalid or oversized file path skipped.\n");
            continue;
        }'''),
        # The destination page, including this 21-byte field, is already zeroed.
        ('strncpy((char *)nro + 0x40 + 10, name, 21)',
         'memcpy((char *)nro + 0x40 + 10, name, strnlen(name, 21))'),
    ]
    if text.count('memset(nro, 0, page)') != 1:
        raise ValueError(f"{path}: review fixed-length filename padding")
    for before, after in edits:
        if text.count(before) != 1:
            raise ValueError(f"{path}: review directory handling near {before!r}")
        text = text.replace(before, after)
    header = Path(__file__).resolve().parents[1] / "src/direct_mod_paths.h"
    (runtime / header.name).write_bytes(header.read_bytes())
    path.write_text(text)
