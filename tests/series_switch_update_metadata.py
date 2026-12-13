"""Exercise patched metadata selection with synthetic decoded NACP records.

Package selection, patch/base provenance, preview copying and update preferences
are production code. Only NCA decryption is replaced with decoded test records.
"""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = Path(os.environ.get("IZ_SWITCH1_SOURCE", repo.parent / "nx-brerun-baseline-0.1.92/candidate-r129/source"))


def section(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


with tempfile.TemporaryDirectory(prefix='brerun-update-metadata-') as name:
    work = Path(name)
    for leaf in ['src/nsz_import.c', 'src/nsz_import.h', 'src/nsz_cache.c',
                 'vendor/seedswap-dump/dump_sections.c', 'vendor/seedswap-dump/pkg.h',
                 'vendor/seedswap-dump/pkg.c']:
        target = work / leaf
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / leaf, target)
    shutil.copyfile(repo / 'src/switch1/archive_preview.h', work / 'src/iz_switch_archive_preview.h')
    subprocess.run(['patch', '--batch', '-p1', '-i', str(repo / 'src/switch1/archive-import.patch')],
                   cwd=work, check=True, stdout=subprocess.DEVNULL)
    package = (work / 'vendor/seedswap-dump/pkg.c').read_text()
    importer = (work / 'src/nsz_import.c').read_text()
    launch = (repo / 'src/switch1/launch.inc').read_text()
    code = r'''
#include "nsz_import.h"
#include "pkg.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
static bool ends_with(const char *s, const char *suffix) {
    return strlen(s)>=strlen(suffix) && !strcasecmp(s+strlen(s)-strlen(suffix),suffix);
}
static bool read_control(Pkg *p, int entry, PkgControl *out) {
    assert(entry==0);
    if (!p->user) return false;
    memset(out,0,sizeof *out);
    memcpy(out->display_version,p->user,sizeof out->display_version);
    out->save_user=8192;out->save_user_journal=4096;
    return true;
}
'''
    code += section(package, 'static bool rd(', 'static void gb(')
    code += section(package, 'static bool add_entry(', 'static bool read_pfs0(')
    code += section(package, '// HFS0:', 'static void parse_ticket(')
    code += section(package, 'const PkgMeta *pkg_meta(', '// ---- control data')
    code += section(package, 'bool pkg_control(', 'void pkg_control_free(')
    code += 'void pkg_control_free(PkgControl *c) { free(c->icon); c->icon=NULL; }\n'
    code += section(importer, 'static void read_archive_preview(', 'static bool import_dump(')
    selection = section(importer, '    const int update_status =', '    if (update_status < 0)')
    code += 'static int selected_update(IzNszImport *job, char update[512]) {\n' + selection + 'return update_status;\n}\n'
    code += r'''
#define IZ_HAS_SWITCH1
static bool saw_all_updates, saw_cover;
void r129_iz_nsz_import(void *arg) {
    IzNszImport *job=arg;saw_all_updates=job->preview->inspect_updates;saw_cover=job->preview_cover;
    job->succeeded=true;
}
'''
    code += section(launch, 'static bool switch1_archive_preview(', 'bool iz_queue_switch1(')
    code += r'''
static void init_pkg(Pkg *p, int type, char *version) {
    memset(p,0,sizeof *p);p->meta_count=p->count=1;p->user=version;
    p->metas[0]=(PkgMeta){.type=type,.title_id=0x0100000000010000ULL+(type==META_PATCH?0x800:0),
        .other_id=0x0100000000010000ULL,.version=type==META_PATCH?196608:0,.count=1};
    p->metas[0].contents[0].type=CONTENT_CONTROL;
    strcpy(p->entries[0].name,"00000000000000000000000000000000.nca");
}
static IzSwitchArchivePreview inspect(Pkg *base, Pkg *patch, bool separate) {
    IzSwitchArchivePreview info={0};IzNszImport job={.preview=&info};
    read_archive_preview(&job,base,patch,&base->metas[0],patch?&patch->metas[0]:NULL,separate);
    return info;
}
static int archive_read(void *ctx,uint64_t off,void *data,size_t bytes) {
    return iz_archive_read(ctx,off,data,bytes) ? 0 : -1;
}
static int card(const char *path, bool sample) {
    IzSwitchArchive *archive=iz_archive_create(path);
    assert(archive);
    Pkg *p=calloc(1,sizeof *p);assert(p);
    p->user=archive;p->read=archive_read;p->size=iz_archive_size(archive);
    char err[256]={0};
    const bool ok=read_xci(p,err,sizeof err);
    if (ok && sample) {
        char bytes[4];
        assert(p->count==1 && !strcmp(p->entries[0].name,"main.nca") && p->entries[0].size==4);
        assert(!archive_read(archive,p->entries[0].offset,bytes,sizeof bytes) && !memcmp(bytes,"DATA",4));
    }
    int count=ok?p->count:0;
    free(p);
    iz_archive_destroy(archive);
    return count;
}
int main(void) {
    assert(card("whole.xci",true)==1);
    assert(card("prefix.xci.001",true)==1);
    assert(!card("truncated.xci",false));
    assert(!card("duplicate.xci",false));
    const char *local=getenv("BRERUN_TEST_XCI");
    if (local) {
        const int count=card(local,false);
        assert(count>0);
        printf("Switch 1 importer: %d secure entries in local XCI.\n",count);
    }
    Pkg base,patch;char base_version[32]="1.0.0",patch_version[32]="1.3.0";
    init_pkg(&base,META_APPLICATION,base_version);init_pkg(&patch,META_PATCH,patch_version);
    IzSwitchArchivePreview info=inspect(&base,&patch,true);
    assert(info.update_version==196608 && !info.embedded_update);
    assert(!strcmp(info.update_display_version,"1.3.0"));
    info=inspect(&base,&patch,false);
    assert(info.embedded_update && !strcmp(info.update_display_version,"1.3.0"));
    info=inspect(&base,NULL,false);
    assert(!info.update_version && !info.update_display_version[0]);
    // Missing, unreadable or foreign patch control must never label the base as the patch.
    patch.user=NULL;info=inspect(&base,&patch,true);assert(!info.update_display_version[0]);
    patch.user=patch_version;patch.metas[0].count=0;
    info=inspect(&base,&patch,true);assert(!info.update_display_version[0]);
    patch.metas[0].count=1;patch.metas[0].other_id++;
    info=inspect(&base,&patch,true);assert(!info.update_display_version[0]);
    patch.metas[0].other_id--;
    patch_version[0]=0;info=inspect(&base,&patch,true);assert(!info.update_display_version[0]);
    strcpy(patch_version,"1.3\nwrong");info=inspect(&base,&patch,true);assert(!info.update_display_version[0]);
    memset(patch_version,'9',sizeof patch_version);info=inspect(&base,&patch,true);
    assert(strlen(info.update_display_version)==16 && info.update_display_version[16]==0);
    assert(info.save_size==8192 && info.save_journal==4096);
    // Inspecting an off update must not change its saved preference or the launch selection.
    assert(!mkdir("games",0700));FILE *f=fopen("games/title.nsp.update.nsp","wb");assert(f);fputs("PFS0",f);assert(!fclose(f));
    const char *path="games/title.nsp";assert(iz_archive_set_updates_enabled(path,false));
    IzNszImport job={0};strcpy(job.source,path);char found[512];
    assert(selected_update(&job,found)==0);
    info=(IzSwitchArchivePreview){0};job.preview=&info;
    assert(selected_update(&job,found)==0);
    info.inspect_updates=true;assert(selected_update(&job,found)==1);
    assert(!strcmp(found,"games/title.nsp.update.nsp"));
    bool enabled=true;assert(iz_archive_updates_enabled(path,&enabled)&&!enabled);
    job.preview=NULL;assert(selected_update(&job,found)==0);
    assert(iz_switch1_update_preview("sdmc:/Games/title.nsp","keys",&info) && saw_all_updates && !saw_cover);
    assert(iz_switch1_archive_preview("sdmc:/Games/title.nsp","keys",true,&info) && !saw_all_updates && saw_cover);
    assert(!iz_switch1_update_preview("sdmc:/Games/title.nsp","",&info));
    puts("Patch display version, package revision, embedded/separate updates, missing/corrupt/foreign control, bounded strings, read-only off-update inspection and unchanged launch selection passed.");
}
'''
    c, executable = work / 'test.c', work / 'test'
    c.write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-no-pie',
                    '-ffunction-sections', '-fdata-sections', '-I'+str(work/'src'),
                    '-I'+str(work/'vendor/seedswap-dump'), '-I'+str(source/'vendor/seedswap-dump'),
                    '-I'+str(repo/'src'), c, repo/'src/switch_archive.c', repo/'src/nup_parts.c',
                    repo/'src/nup.c', '-Wl,--gc-sections', '-lzstd', '-o', executable], check=True)
    def hfs(files):
        names, entries, payload = b'', b'', b''
        for name, body in files:
            entries += struct.pack('<QQI44x', len(payload), len(body), len(names))
            names += name + b'\0'
            payload += body
        return struct.pack('<4sII4x', b'HFS0', len(files), len(names)) + entries + names + payload
    header = bytearray(512)
    header[256:260] = b'HEAD'
    struct.pack_into('<Q', header, 0x130, len(header))
    entry = (b'main.nca', b'DATA')
    whole = bytes(header) + hfs([(b'secure', hfs([entry]))])
    (work / 'whole.xci').write_bytes(whole)
    (work / 'prefix.xci.001').write_bytes(bytes(4096) + whole[:258])
    (work / 'prefix.xci.02').write_bytes(whole[258:])
    (work / 'truncated.xci').write_bytes(whole[:-1])
    (work / 'duplicate.xci').write_bytes(bytes(header) + hfs([(b'secure', hfs([entry, entry]))]))
    subprocess.run([executable], cwd=work, check=True)
