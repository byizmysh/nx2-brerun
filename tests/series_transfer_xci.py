"""Exercise the production XCI transfer recognizer against whole and split card dumps."""
from pathlib import Path
import ast
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = r'''
#include "transfer.c"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void u32(unsigned char *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}
static void u64(unsigned char *p, uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) p[i] = (unsigned char)(v >> (8 * i));
}
static void file(const char *path, const unsigned char *data, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, size, f) == size && fclose(f) == 0);
}
static void sample(unsigned char data[0x300]) {
    memset(data, 0, 0x300);
    memcpy(data + 0x100, "HEAD", 4);
    u64(data + 0x130, 0x200);
    memcpy(data + 0x200, "HFS0", 4);
    u32(data + 0x204, 1);
    u32(data + 0x208, 7);
    u64(data + 0x210 + 8, 0x60);
    memcpy(data + 0x250, "secure", 7);
    const unsigned secure = 0x257;
    memcpy(data + secure, "HFS0", 4);
    u32(data + secure + 4, 1);
    u32(data + secure + 8, 9);
    u64(data + secure + 16 + 8, 4);
    memcpy(data + secure + 16 + 64, "main.nca", 9);
    memcpy(data + secure + 16 + 64 + 9, "NCA0", 4);
}
int main(void) {
    assert(upload_name_allowed("game.xci"));
    assert(upload_name_allowed("game.XCI"));
    assert(upload_name_allowed("game.nsp") && upload_name_allowed("game.nsz") && upload_name_allowed("game.nup"));
    assert(!upload_name_allowed("game.xci.001"));
    assert(upload_header_size("game.xci") == 0x138);
    assert(upload_header_size("game.nsp") == 16);
    assert(upload_header_size("game.nup") == 128);
    assert(mkdir("data", 0777) == 0);
    unsigned char data[0x300];
    sample(data);
    Output whole = {0};
    strcpy(whole.staging, ".");
    whole.saved.size = sizeof data;
    file("data/original", data, sizeof data);
    assert(check_xci(&whole));
    data[0x100] = 'B';
    file("data/original", data, sizeof data);
    assert(!check_xci(&whole));
    sample(data);
    data[0x250] = 'S';
    file("data/original", data, sizeof data);
    assert(!check_xci(&whole));
    sample(data);
    u64(data + 0x210 + 8, 0x1000);
    file("data/original", data, sizeof data);
    assert(!check_xci(&whole));
    sample(data);
    Output split = whole;
    strcpy(split.saved.name, "game.xci");
    split.saved.part_size = 0x180;
    file("data/game.xci.001", data, 0x180);
    file("data/game.xci.002", data + 0x180, 0x180);
    assert(check_xci(&split));
    assert(unlink("data/game.xci.002") == 0);
    assert(!check_xci(&split));
    IzTransfer transfer = {.directory = "."};
    Upload upload = {.size = sizeof data, .length = sizeof data};
    strcpy(upload.name, "whole.xci");
    strcpy(upload.key, "0123456789abcdef01234567");
    Output out = {0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    assert(write_upload(&transfer, -1, &upload, &out, JOB_NEW, 0, data, sizeof data) == IZ_TRANSFER_DONE);
    FILE *f = fopen("whole.xci", "rb");
    assert(f && fseek(f, 0, SEEK_END) == 0 && ftell(f) == sizeof data && fclose(f) == 0);
    strcpy(upload.name, "split.xci");
    transfer.part_size = 0x180;
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    assert(write_upload(&transfer, -1, &upload, &out, JOB_NEW, 0, data, sizeof data) == IZ_TRANSFER_SPLIT);
    assert(iz_archive_find("split.xci", (char[IZ_ARCHIVE_PATH_CAP]){0}) == 1);
    strcpy(upload.name, "resume.xci");
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    int pair[2];
    assert(pipe(pair) == 0);
    close(pair[1]);
    assert(write_upload(&transfer, pair[0], &upload, &out, JOB_NEW, 0, data, 0x220) == IZ_TRANSFER_INTERRUPTED);
    close(pair[0]);
    Output restored = {0};
    assert(load_job(&restored, &upload, ".") == JOB_SAVED && restored.offset == 0x220);
    upload.offset = restored.offset;
    upload.length = upload.size - upload.offset;
    assert(write_upload(&transfer, -1, &upload, &restored, JOB_SAVED, 0,
                        data + upload.offset, upload.length) == IZ_TRANSFER_SPLIT);
    assert(iz_archive_find("resume.xci", (char[IZ_ARCHIVE_PATH_CAP]){0}) == 1);
    strcpy(upload.name, "broken.xci");
    upload.offset = 0;
    upload.length = upload.size;
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    data[0x100] = 'B';
    assert(write_upload(&transfer, -1, &upload, &out, JOB_NEW, 0, data, sizeof data) == IZ_TRANSFER_INVALID);
    assert(path_available("broken.xci"));
    // A card reader may prepend 4096 bytes. All HFS0 offsets are image-relative.
    unsigned char prefixed[0x1300] = {0};
    sample(prefixed + 0x1000);
    strcpy(upload.name, "prefix.xci");
    upload.size = upload.length = sizeof prefixed;
    transfer.part_size = 0x1102;
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(write(pair[1], prefixed + 0x138, sizeof prefixed - 0x138) == sizeof prefixed - 0x138);
    close(pair[1]);
    assert(write_upload(&transfer, pair[0], &upload, &out, JOB_NEW, 0, prefixed, 0x138) == IZ_TRANSFER_SPLIT);
    close(pair[0]);
    assert(iz_archive_find("prefix.xci", (char[IZ_ARCHIVE_PATH_CAP]){0}) == 1);
    transfer.part_size = 0;
    strcpy(upload.name, "prefixed-whole.xci");
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    assert(write_upload(&transfer, -1, &upload, &out, JOB_NEW, 0, prefixed, sizeof prefixed) == IZ_TRANSFER_DONE);
    u64(prefixed + 0x1130, UINT64_MAX - 0xfff);
    strcpy(upload.name, "invalid-root.xci");
    out = (Output){0};
    assert(stage_path(&out, ".", upload.name, upload.size, upload.key));
    assert(write_upload(&transfer, -1, &upload, &out, JOB_NEW, 0, prefixed, sizeof prefixed) == IZ_TRANSFER_INVALID);
    assert(path_available("invalid-root.xci"));
    puts("XCI transfer: ordinary/prefixed, whole, split, resumed split, wrong header, bad root, missing secure, bad span, missing part OK");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-transfer-xci-") as temp:
    temp = Path(temp)
    (temp / "test.c").write_text(source)
    subprocess.run([
        "cc", "-std=c11", "-D_GNU_SOURCE", "-O1", "-g", "-ffunction-sections", "-fdata-sections", "-Isrc",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-sanitize-recover=all", "-no-pie",
        "-Wl,--gc-sections", str(temp / "test.c"), "src/switch_archive.c",
        "src/nup_parts.c", "src/nup.c", "src/nup_lz4b.c", "-lzstd", "-lz", "-o", str(temp / "test"),
    ], check=True, cwd=repo)
    subprocess.run([str(temp / "test")], check=True, cwd=temp)

page = "".join(ast.literal_eval(line.strip().rstrip(";")) for line in
               (repo / "src/transfer_page.inc").read_text().splitlines()
               if line.lstrip().startswith('"'))
selector = page[page.index("function selectedUploads(){"):page.index("async function hash(")]
javascript = """
const assert=require('node:assert/strict');
class File { constructor(parts,name){this.parts=parts;this.name=name;this.size=parts.reduce((s,p)=>s+p.size,0)} }
let mods=false; const n={files:[]};
""" + selector + """
n.files=[{name:'game.xci.001',size:3},{name:'game.xci.02',size:4}];
assert.deepEqual(selectedUploads().map(f=>[f.name,f.size]),[['game.xci',7]]);
n.files=[{name:'game.xci.part1',size:3},{name:'game.xci.002',size:4}];
assert.deepEqual(selectedUploads().map(f=>[f.name,f.size]),[['game.xci',7]]);
n.files=[{name:'game.xci.001',size:3},{name:'game.xci.01',size:4}];
assert.throws(selectedUploads,/consecutively numbered/);
n.files=[{name:'game.xci.001',size:3},{name:'game.xci.003',size:4}];
assert.throws(selectedUploads,/consecutively numbered/);
mods=true;
n.files=[{name:'translation.zip',size:100},{name:'textures.ZIP',size:200}];
assert.equal(selectedUploads().length,2);
n.files=[{name:'translation.7z',size:100},{name:'textures.7Z',size:200}];assert.equal(selectedUploads().length,2);
n.files=[{name:'pack.7z.001',size:100}];assert.throws(selectedUploads,/ZIP or 7z mod/);
n.files=[{name:'pack.rar',size:100}];assert.throws(selectedUploads,/ZIP or 7z mod/);
n.files=[{name:'game.xci',size:10}];assert.throws(selectedUploads,/ZIP or 7z mod/);
n.files=[{name:'pack.zip',size:536870913},{name:'huge.zip',size:5368709120}];assert.equal(selectedUploads().length,2);
n.files=[{name:'pack.zip',size:100},{name:'PACK.ZIP',size:100}];assert.throws(selectedUploads,/only once/);
console.log('XCI and ZIP/7z mod browser selection: mixed suffixes accepted; duplicate and gaps rejected');
"""
subprocess.run(["node", "-e", javascript], check=True, cwd=repo)
