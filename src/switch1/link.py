from pathlib import Path
import hashlib
import json
import os
import shutil
import subprocess
import sys


source, build, toolchain, shared_atlas = map(Path, sys.argv[1:])
common = Path(__file__).resolve().parent.parent
snapshot = build / "r129"
shutil.copytree(source, snapshot, ignore=shutil.ignore_patterns("__pycache__", "dist", ".git"))
# Both frontends link the same glyph table. Generate matching offsets and
# coverage for the embedded Switch 1 frontend as well.
shutil.copyfile(common.parent / "font.py", snapshot / "font.py")
shutil.copyfile(common / "switch1/archive_preview.h", snapshot / "src/iz_switch_archive_preview.h")
for header in ("switch_archive.h", "switch_archive_internal.h", "nsp_convert.h"):
    shutil.copyfile(common / header, snapshot / "src" / header)
subprocess.run(["patch", "--batch", "-p1", "-i", str(common / "switch1/archive-import.patch")],
               cwd=snapshot, check=True)


def replace(path, old, new):
    file = snapshot / path
    text = file.read_text()
    if text.count(old) != 1:
        raise SystemExit(f"Unexpected NX BreRun r129 source in {path}")
    file.write_text(text.replace(old, new))


# Covers and catalog scans may open archives concurrently. Derive the
# vendor's fixed inverse lookup at build time so both readers see immutable data.
reader_source = "vendor/seedswap-dump/crypto.c"
table = (snapshot / reader_source).read_text().split("static const uint8_t SBOX[256] = {", 1)[1].split("}", 1)[0]
forward = [int(value.strip(), 16) for value in table.split(",") if value.strip()]
if sorted(forward) != list(range(256)):
    raise SystemExit("Unexpected archive reader lookup table")
inverse = [forward.index(value) for value in range(256)]
rows = [", ".join(f"0x{value:02x}" for value in inverse[start:start + 16]) for start in range(0, 256, 16)]
replace(reader_source, "static uint8_t INV[256];\nstatic bool inv_ready;",
        "static const uint8_t INV[256] = {\n    " + ",\n    ".join(rows) + "\n};")
replace(reader_source,
        "    if (!inv_ready) {\n        for (int i = 0; i < 256; i++) INV[SBOX[i]] = (uint8_t)i;\n"
        "        inv_ready = true;\n    }\n", "")


# Keep the original NACP so native LayeredFS can reject unsupported save types
# before a donor is staged. Existing imports obtain it through archive preview.
replace("vendor/seedswap-dump/pkg.h", "    size_t icon_size;",
        "    size_t icon_size;\n    uint8_t control[0x4000];")
replace("vendor/seedswap-dump/pkg.c", "    out->save_user = rd64(nacp + 0x3080);",
        "    memcpy(out->control, nacp, sizeof out->control);\n"
        "    out->save_user = rd64(nacp + 0x3080);")
shutil.copyfile(common / "switch1/dlc_import.inc", snapshot / "src/dlc_import.inc")
shutil.copyfile(common / "switch1/import_estimate.h", snapshot / "src/import_estimate.h")
shutil.copyfile(common / "switch1/nsp_package.inc", snapshot / "src/nsp_package.inc")
replace("src/nsz_import.c", "static bool import_dump(IzNszImport *job) {",
        '#include "dlc_import.inc"\n#include "import_estimate.h"\n#include "nsp_package.inc"\n\nstatic bool import_dump(IzNszImport *job) {')
replace("src/nsz_import.c", "    if (!stage_exefs(patch_pkg ? &patch : &base, program.program_id, &exefs, job->error, sizeof job->error)) goto done;",
        """    if (job->measure) {
        Nca *active = patch_pkg ? &patch : &base;
        NcaSection code, data;
        if (nca_section(active, 1, 3, &code) && code.end >= code.start &&
            nca_section(active, 0, patch_pkg ? 4 : 3, &data) &&
            iz_import_estimate(code.fs, code.end-code.start, data.fs, &job->required_bytes, &job->exefs_bytes)) {
            job->program_flags = 0xff; // Not read. Only an actual import establishes architecture.
            ok = !atomic_load_explicit(&job->cancelled, memory_order_relaxed);
            goto done;
        }
    }
    if (!stage_exefs(patch_pkg ? &patch : &base, program.program_id, &exefs, job->error, sizeof job->error)) goto done;""")
replace("src/nsz_import.c", "    if (job->member || pkg_meta(pkg, META_APPLICATION, 1)) {",
        "    if (job->preview && job->preview->conversion) {\n"
        "        ok = br_nsp_package(job, pkg, &input) && same_input(&input, identity);\n"
        "        goto done;\n"
        "    }\n"
        "    if (job->preview && job->preview->dlc) {\n"
        "        ok = import_addon(job, pkg) && same_input(&input, identity);\n"
        "        goto done;\n"
        "    }\n"
        "    if (job->member || pkg_meta(pkg, META_APPLICATION, 1)) {")
replace("src/nsz_import.c", "    preview->title = application->title_id;",
        "    preview->title = application->title_id;\n    preview->base_version = application->version;")
replace("src/nsz_import.c", '        const uint64_t allocation[] = {ctl.save_user, ctl.save_user_journal};',
        '        write_file(folder, "control.nacp", ctl.control, sizeof ctl.control);\n'
        '        const uint64_t allocation[] = {ctl.save_user, ctl.save_user_journal};')
replace("src/nsz_import.c", "        preview->save_size = ctl.save_user;",
        "        memcpy(preview->control, ctl.control, sizeof preview->control);\n"
        "        preview->control_known = true;\n"
        "        preview->save_size = ctl.save_user;")


shutil.copyfile(common / "game_layout.h", snapshot / "src/game_layout.h")
replace("src/settings.h", '#define IZ_SAVE_SUFFIX "/save"',
        '#include "game_layout.h"\n#define IZ_SAVE_SUFFIX IZ_GAME_SAVE_SUFFIX')
replace("src/boot.c", '    strcat(iz_dir, "/");',
        '    if (!iz_game_layout_prepare(iz_dir)) return false;\n    strcat(iz_dir, "/");')
replace("src/boot.c", '    snprintf(iz_save_dir, sizeof(iz_save_dir), "%s" IZ_SAVE_SUFFIX, iz_home);',
        '    char save[FS_MAX_PATH];\n'
        '    extern bool iz_switch1_save_source(const char *, uint64_t, char *, size_t);\n'
        '    if (!iz_switch1_save_source(self, id, save, sizeof save)) {\n'
        '        *error = "Could not open the direct save slot.";\n        return false;\n    }\n'
        '    snprintf(iz_save_dir, sizeof iz_save_dir, "%s", save + 5);')
settings = (snapshot / "src/settings.c").read_text()
save_path = settings[settings.index("bool iz_game_save_path("):settings.index("static bool save_component(")]
replace("src/settings.c", save_path,
        """extern bool iz_switch1_save_source(const char *, uint64_t, char *, size_t);
bool iz_game_save_path(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_switch1_save_source(self, title, out, capacity);
}

""")
data_path = settings[settings.index("bool iz_game_data_path("):settings.index("bool iz_game_save_path(")]
replace("src/settings.c", data_path,
        """extern bool iz_switch1_data_path(const char *, uint64_t, char *, size_t);

bool iz_game_data_path(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_switch1_data_path(self, title, out, capacity);
}

""")
replace("src/boot.c", '"The folder containing the " IZ_NUP_TITLE " NRO is too long."',
        '"Could not prepare the Switch game data beside the NRO. Check free space and the data folder."')
replace("src/boot.c", "    const IzGameLanguage language = iz_game_language(self, id);",
        "    extern IzGameLanguage iz_switch1_game_language(const char *, uint64_t);\n"
        "    const IzGameLanguage language = iz_switch1_game_language(self, id);")
replace("src/library_cache.c", "/.library-cache", "/.switch1-library-cache")
replace("src/settings.h", "bool iz_sibling_path(const char *self, const char *leaf, char *, size_t);",
        "bool iz_sibling_path(const char *self, const char *leaf, char *, size_t);\n"
        "bool iz_find_import_keys(const char *self, char *, size_t);")
replace("src/browser.c", "    const unsigned char *alpha = iz_font + font_u32(entry + 4);",
        "    extern const unsigned char *br_font_pixels(const unsigned char *entry);\n"
        "    const unsigned char *alpha = br_font_pixels(entry);\n    if (!alpha) return;")
replace("src/browser.c", "    IzNszImport job;\n    Thread thread;",
        "    IzNszImport job;\n    char keys_path[IZ_IMPORT_PATH_CAP];\n    Thread thread;")
replace("src/browser.c", '        task->job.keys_path = "sdmc:/switch/prod.keys";',
        """        if (!iz_find_import_keys(self, task->keys_path, sizeof(task->keys_path))) {
            report->reason = "Could not find prod.keys. Put it beside nx2-brerun.nro or in SD:/switch/.";
            b->dialog = DIALOG_LAUNCH_ERROR;
            return true;
        }
        task->job.keys_path = task->keys_path;""")
replace("src/nsz_import.c", "Your console's prod.keys file is missing or unreadable at SD:/switch/prod.keys.",
        "Could not read prod.keys. Check the key file in the BreRun installation folder or in SD:/switch/.")
replace("src/browser.c", '        text(524, 294, "Importing NSZ", TEXT, PANEL, TITLE_TEXT, 872);',
        '        text(524, 294, "Importing Switch game", TEXT, PANEL, TITLE_TEXT, 872);')
replace("src/browser.c", "#ifndef IZ_PREVIEW\nstatic bool has_extension(",
        "#ifndef IZ_PREVIEW\nextern bool iz_library_update_file(const char *path);\n\nstatic bool has_extension(")
replace("src/browser.c", '    const bool nsz = !directory && size >= 16 && has_extension(row->name, ".nsz") &&\n'
        '        !has_extension(row->name, ".nsz.update.nsz");',
        '    const bool nsz = !directory && size >= 16 && iz_switch_dump_extension(row->name) &&\n'
        '        !iz_library_update_file(row->name);')
replace("src/browser.c",
        "    if (!iz_library_cache_read(b->cache_dir, &entries, &count, &b->cache_generation)) return;\n"
        "    free(b->items);",
        "    if (!iz_library_cache_read(b->cache_dir, &entries, &count, &b->cache_generation)) return;\n"
        "    size_t kept = 0;\n"
        "    for (size_t i = 0; i < count; ++i) {\n"
        "        if (iz_library_update_file(entries[i].name)) continue;\n"
        "        if (kept != i) entries[kept] = entries[i];\n"
        "        ++kept;\n"
        "    }\n"
        "    if (kept != count) iz_library_cache_write(b->cache_dir, entries, kept, &b->cache_generation);\n"
        "    count = kept;\n"
        "    free(b->items);")
replace("src/browser.c", "        b.launch_error = *error;\n        b.dialog = DIALOG_LAUNCH_ERROR;",
        "        b.launch_error = *error;\n"
        '        b.dialog = error->path[0] && error->stage && !strcmp(error->stage, "NSZ import")\n'
        "            ? DIALOG_IMPORT : DIALOG_LAUNCH_ERROR;")
replace("src/browser.c", "        text(524, 401, display_name(current), MUTED, PANEL, BODY_TEXT, 872);",
        "        const char *name = strrchr(b->launch_error.path, '/');\n"
        "        text(524, 401, name ? name + 1 : b->launch_error.path, MUTED, PANEL, BODY_TEXT, 872);")

# Castle Crashers faults during the driver format-list query. ES 3.2
# and KHR_texture_compression_astc_ldr each define the same 28 LDR formats.
shutil.copyfile(common / "switch1/astc.inc", snapshot / "src/iz_astc_profile.inc")
shutil.copyfile(common / "switch1/renderer.inc", snapshot / "src/iz_renderer.inc")
shutil.copyfile(common / "switch1/shader_worker.inc", snapshot / "src/iz_shader_worker.inc")
replace("src/nvn_native_shader.inc", "static u64 shader_key(const u8 *data, u32 size);",
        'static u64 shader_key(const u8 *data, u32 size);\n#include "iz_shader_worker.inc"')
replace("src/nvn_native_shader.inc", "rc = nxbr_maxwell_to_gles(snapshot, size, end, stage, source, error, error_size);",
        "rc = compile_draw_on_host(snapshot, size, end, stage, source, error, error_size);")
shutil.copyfile(common.parent / "tools/runtime_safety.py", snapshot / "runtime_safety.py")
replace("src/boot.c", '"farthunks", "faulttest", "font.ttf"', '"farthunks", "font.ttf"')
shutil.copyfile(common / "switch1/legacy_tables.inc", snapshot / "legacy_tables.inc")
with (snapshot / "adapt_runtime.py").open("a") as adapter:
    adapter.write(r'''
from runtime_safety import remove_fault_test
remove_fault_test(output / "loader.c")
replace("glvk.c", "static Tex texs[TEXS];", "")
replace("glvk.c", "static Prog progs[PROGS];",
        Path(__file__).with_name("legacy_tables.inc").read_text())
replace("main.c", "    size = reserve_guest_mappings(addr, size);",
        """    extern int br_claim_legacy_tables(uint8_t **, uint64_t *);
    if (br_claim_legacy_tables(&addr, &size))
        size = reserve_guest_mappings(addr, size);""")
replace("nvn2.c", "static u32 driver_astc_formats(void) {",
        '#include "iz_astc_profile.inc"\nstatic u32 driver_astc_formats(void) {')
replace("nvn2.c", "    const u32 astc_supported = ok ? driver_astc_formats() : 0;",
        """    u32 astc_supported = 0;
    if (ok && iz_castle_shaders) {
        astc_supported = astc_formats_from_profile(extensions, (const char *)glGetString(GL_VERSION));
        nx2_log("[nvn] Castle Crashers ASTC formats from the OpenGL ES profile: %x\\n", (u64)astc_supported);
        nx2_log_flush();
    } else if (ok) astc_supported = driver_astc_formats();""")

nvn_source = (output / "nvn2.c").read_text()
start = nvn_source.index("    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);", nvn_source.index("static void h_start("))
end = nvn_source.index("    gl_w = w, gl_h = h;", nvn_source.index("    const EGLBoolean ok = eglMakeCurrent(", start))
replace("nvn2.c", nvn_source[start:end], """    EGLint major = 0, minor = 0, count = 0;
    const EGLBoolean ok = create_renderer_window(w, h, &major, &minor, &count);
    if (!ok) return false;
    const EGLContext context = renderer_context;
""")
replace("nvn2.c", "static void h_start(int w, int h) {\n    if (started) return;\n    started = 1;",
        '#include "iz_renderer.inc"\nstatic bool start_renderer(int w, int h) {')
replace("nvn2.c", "glViewport(0, 0, w, h);\n        return;", "glViewport(0, 0, w, h);\n        return true;")
replace("nvn2.c", "    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);\n}", "    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);\n    return true;\n}")
replace("nvn2.c", "static void (*host_start)(int, int);", "static u64 (*host_start)(int, int);")
replace("nvn2.c", "(void (*)(int, int))nx2_through_host(h_start)", "(u64 (*)(int, int))nx2_through_host(h_start)")
replace("nvn2.c", "if (i) textures[i - 1].window = 1, pw =", "if (i) pw =")
replace("nvn2.c", "    host_start(pw, ph);\n    return 1;", """    if (!host_start(pw, ph)) {
        w->magic = w->count = w->active = 0;
        return 0;
    }
    for (u32 k = 0; k < w->count; ++k)
        if (w->tex[k]) textures[w->tex[k] - 1].window = 1;
    return 1;""")

# Sampler tables use the host allocator. The NVN entry points run with the
# game's TLS, while the asynchronous queue already runs on a host thread.
replace("nvn2.c", "static u64 sampler_pool_initialize(",
        """static u64 (*host_sampler_table_create)(const Pool *, s64, int);
static void (*host_sampler_table_end)(u64);

static u64 sampler_pool_initialize(""")
replace("nvn2.c", "const u64 token = sampler_table_create(memory, offset, count);",
        "const u64 token = host_sampler_table_create(memory, offset, count);")
replace("nvn2.c", "    if (!token) { *pool = (DescriptorPool){0}; return 0; }", """    if (!token) {
        *pool = (DescriptorPool){0};
        nx2_log("[nvn] could not create a sampler pool of %d descriptors at offset %x\\n", (s64)count, (u64)offset);
        return 0;
    }""")
replace("nvn2.c", "    else sampler_table_end(token);", "    else host_sampler_table_end(token);")
replace("nvn2.c", "        host_texture_ended = (void (*)(u32))nx2_through_host(texture_ended);", """        host_texture_ended = (void (*)(u32))nx2_through_host(texture_ended);
        host_sampler_table_create = (u64 (*)(const Pool *, s64, int))nx2_through_host(sampler_table_create);
        host_sampler_table_end = (void (*)(u64))nx2_through_host(sampler_table_end);""")
replace("nvn2.c", "    if (!host_sync || !host_texture_write || !host_texture_ended) return NULL;",
        """    if (!host_sync || !host_texture_write || !host_texture_ended ||
        !host_sampler_table_create || !host_sampler_table_end) return NULL;""")
''')

# Both frontends call the shared NUP reader. Compile r129 against the same
# NupPreview and NupRomSet layouts whenever the shared metadata grows.
nup_header = snapshot / "src/nup.h"
if hashlib.sha256(nup_header.read_bytes()).hexdigest() != "7d85f43f07adbc8ccc9e43a2a42ec6d0d79e5f8999fab5c2b5c9f39710beac92":
    raise SystemExit("Unexpected NX BreRun r129 source in src/nup.h")
rom_header = snapshot / "src/virtual_romfs.h"
if hashlib.sha256(rom_header.read_bytes()).hexdigest() != "997a579d44a499c4ec09b7a51be49ab80e6a891569b1a206edd2492df5f5cecf":
    raise SystemExit("Unexpected NX BreRun r129 source in src/virtual_romfs.h")
shutil.copyfile(common / "virtual_romfs.h", rom_header)
shutil.copyfile(common / "nup.h", nup_header)
shutil.copyfile(common / "nup_limits.h", snapshot / "src/nup_limits.h")
for unit in ("nup", "nup_parts", "virtual_romfs", "zbic", "cover"):
    for suffix in ((".h",) if unit in ("nup", "virtual_romfs") else (".c", ".h")):
        name = unit + suffix
        if (snapshot / "src" / name).read_bytes() != (common / name).read_bytes():
            raise SystemExit(f"The pinned runtime's shared source differs: {name}")
    (snapshot / "src" / f"{unit}.c").unlink()

font_source = snapshot / "src/font_atlas.s"
font = font_source.read_text()
font_source.write_text(font[font.index("    .section .rodata.iz_game_font"):])

script = snapshot / "build.sh"
if 'version=0.1.92-r129\n' not in script.read_text():
    raise SystemExit("NX BreRun 0.1.92-r129 sources are required")
replace("build.sh", '"$compiler" "${common[@]}" -g -o "$build/library.elf"',
        'cmp "$atlas" "$IZ_SHARED_ATLAS"\n'
        '"$DEVKITA64/bin/aarch64-none-elf-ld" -r -o "$output/r129.o" "${objects[@]}" "$build/native_shader_abi.o"\n'
        'exit 0\n"$compiler" "${common[@]}" -g -o "$build/library.elf"')
# Only the pinned r129 subprocess uses its original environment variable.
classic = json.loads((common.parent/"tools/runtime-sources.json").read_text())["classic"]
default = common.parent.parent.parent/"modules"/classic["directory"]
classic_source = os.environ.get("NXBR_CLASSIC_SOURCE") or os.environ.get(classic["variable"]) or str(default)
subprocess.run(["bash", script, "--release", build], check=True,
               env={**os.environ, classic["variable"]: classic_source, "IZ_SHARED_ATLAS": str(shared_atlas)})

def tool(name):
    return toolchain / "bin" / f"aarch64-none-elf-{name}"


obj = build / "r129.o"
symbols = subprocess.check_output([tool("nm"), "-g", "--defined-only", "-P", obj], text=True)
mapping = build / "r129.symbols"
mapping.write_text("".join(f"{name} r129_{name}\n" for name in (line.split()[0] for line in symbols.splitlines())))
subprocess.run([tool("objcopy"), "--redefine-syms", mapping, obj], check=True)
