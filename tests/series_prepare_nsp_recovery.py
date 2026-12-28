"""Exercise production archive preparation with generated plaintext NSP/XCI fixtures.
The host AES shim copies bytes, so this fixture is not a real encrypted retail dump.
"""
from pathlib import Path
import ast
import hashlib
import os
import struct
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
stb = Path(os.environ.get("IZ2S_STB_INCLUDE", repo.parents[1] /
                          "modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"))
source = ast.parse((repo / 'tests/series_prepare_nup_extract.py').read_text())
switch = next(ast.literal_eval(n.value) for n in source.body if isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'switch' for t in n.targets))
switch = switch.replace('static inline void aes128XtsDecrypt(Aes128XtsContext*, void*, const void*, size_t) {}',
                        'static inline void aes128XtsDecrypt(Aes128XtsContext*, void* dst, const void* src, size_t n) { memcpy(dst, src, n); }')
switch = switch.replace('#include <stdlib.h>', '#include <stdlib.h>\n#include <string.h>')
TITLE = 0x0100000000010000


def pfs0(files):
    names = bytearray()
    table = bytearray()
    payload = bytearray()
    for name, data in files:
        name_at = len(names)
        names += name.encode() + b'\0'
        table += struct.pack('<QQII', len(payload), len(data), name_at, 0)
        payload += data
    return b'PFS0' + struct.pack('<III', len(files), len(names), 0) + table + names + payload


def nca_fixture(romfs_size=1 << 20, usb=False):
    main = bytearray(0x104)
    main[:4] = b'NSO0'
    struct.pack_into('<I', main, 0x10, 0x100)
    struct.pack_into('<I', main, 0x60, 4)
    struct.pack_into('<I', main, 0x100, 1)
    entries = [('main', main)]
    if usb:
        npdm = bytearray(192)
        npdm[:4] = b'META'
        npdm[12] = 1
        struct.pack_into('<II', npdm, 0x70, 128, 64)
        npdm[128:132] = b'ACI0'
        struct.pack_into('<Q', npdm, 144, TITLE)
        entries.append(('main.npdm', npdm))
    inner = pfs0(entries)
    first = 0xC00
    second = (first + len(inner) + 0x1FF) & ~0x1FF
    end = (second + romfs_size + 0x1FF) & ~0x1FF
    nca = bytearray(end)
    nca[0x200:0x204] = b'NCA3'
    nca[0x205] = 0
    struct.pack_into('<Q', nca, 0x210, TITLE)
    struct.pack_into('<II', nca, 0x240, first // 0x200, second // 0x200)
    struct.pack_into('<II', nca, 0x250, second // 0x200, end // 0x200)
    for index, content_size, fs in ((0, len(inner), 1), (1, romfs_size, 0)):
        offset = 0x400 + 0x200 * index
        nca[offset + 2] = fs
        nca[offset + 3] = 2  # hierarchical SHA-256 section descriptor
        nca[offset + 4] = 1  # plaintext
        struct.pack_into('<QQ', nca, offset + 0x40, 0, content_size)
    nca[first:first + len(inner)] = inner
    nca[second:second + romfs_size] = b'ROMFS' + b'R' * (romfs_size - 5)
    if usb:
        struct.pack_into('<10Q', nca, second, 80, 80, 4, 84, 24, 108, 4, 112, 0, 112)
        nca[second + 80:second + 112] = bytes(8) + b'\xff' * 16 + bytes(4) + b'\xff' * 4
    return bytes(nca)


def hfs0(files):
    names = bytearray()
    table = bytearray()
    payload = bytearray()
    for name, data in files:
        name_at = len(names)
        names += name.encode() + b'\0'
        table += struct.pack('<QQI', len(payload), len(data), name_at) + bytes(0x40 - 20)
        payload += data
    return b'HFS0' + struct.pack('<III', len(files), len(names), 0) + table + names + payload


def xci_fixture(program=None):
    secure = hfs0([('program.nca', program if program else nca_fixture())])
    root = hfs0([('secure', secure)])
    head = bytearray(0x200)
    head[0x100:0x104] = b'HEAD'
    struct.pack_into('<Q', head, 0x130, 0x200)
    return bytes(head) + root


runner = r'''
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "layered/bridge.h"
#include "layered/upstream/extract.h"
extern "C" {
#include "usb_prepare.h"
#include "usb_source.h"
int iz_usb_preparation_open(IzExternalSource*) { return 0; }
int iz_usb_preparation_close(IzExternalSource*) { return 0; }
bool iz_usb_preparation_commit(void) { return true; }
}
extern "C" int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }
extern "C" int lfs_in_place(void) { return 0; }
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd) {
    char p[512]{};
    char link[64]{};
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n=readlink(link, p, sizeof p-1);
    if (n>0) p[n]=0;
    int rc=__real_fsync(fd);
    if (getenv("BRERUN_TEST_CUT_ROMFS") && strstr(p, "/romfs.bin")) _Exit(77);
    if (getenv("BRERUN_TEST_CORRUPT_ROMFS") && strstr(p, "/.usb-importing-") && strstr(p, "/romfs.bin")) {
        assert(pwrite(fd, "!", 1, 200) == 1);
        assert(!__real_fsync(fd));
    }
    if (getenv("BRERUN_TEST_USB_SD_IO_ERROR") && strstr(p, "/.usb-importing-") && strstr(p, "/romfs.bin")) {
        errno = EIO;
        return -1;
    }
    return rc;
}
extern "C" int __real_renameat2(int,const char*,int,const char*,unsigned);
extern "C" int __wrap_renameat2(int a,const char* from,int b,const char* to,unsigned flags) {
    const char* collide=getenv("BRERUN_TEST_COLLIDE_PUBLISH");
    const bool retain_collision = getenv("BRERUN_TEST_COLLIDE_RETAIN") && strstr(to, "/.brerun-archive-recovered-");
    if ((collide && !strcmp(to,collide)) || retain_collision) {
        assert(!mkdir(to, 0700));
        std::string proof=std::string(to)+"/foreign";
        int fd=open(proof.c_str(), O_WRONLY|O_CREAT|O_EXCL, 0600);
        assert(fd>=0 && write(fd,"FOREIGN",7)==7 && close(fd)==0);
        return __real_renameat2(a,from,b,to,flags);
    }
    int rc=__real_renameat2(a,from,b,to,flags);
    const char* cut=getenv("BRERUN_TEST_CUT_PUBLISH");
    if (!rc && cut && !strcmp(to,cut)) _Exit(78);
    return rc;
}
int main(int argc, char** argv) {
    assert(argc == 6);
    uint64_t title = 0x0100000000010000ULL;
    if (!strcmp(argv[4], "delete")) {
        return iz_usb_remove_unfinished(argv[1], argv[2], nullptr, nullptr) ? 5 : 0;
    }
    if (!strcmp(argv[4], "usb-matches")) {
        return iz_layered_usb_archive_ready(argv[1], argv[2], title) ? 0 : 6;
    }
    if (!strcmp(argv[4], "ready")) {
        IzLayeredMetadata metadata{};
        puts(iz_layered_folder(argv[2], &metadata) && metadata.title == title ? "ready" : "blocked");
        return 0;
    }
    char error[512]{};
    bool started;
    if (!strcmp(argv[4], "copy-usb")) {
        IzLayeredMetadata metadata{};
        started = iz_layered_folder(argv[1], &metadata) &&
            iz_layered_copy_usb_romfs(argv[1], argv[2], &metadata, error, sizeof error);
    } else started = !strcmp(argv[4],"recover")
        ? iz_layered_recover_archive(argv[1], argv[2], argv[3], title, argv[5], error, sizeof error)
        : iz_layered_unpack(argv[1], argv[2], argv[3], title, error, sizeof error);
    if (!started) { fprintf(stderr, "start: %s\n", error); return 2; }
    for (unsigned i=0; i<5000; ++i) {
        IzLayeredProgress progress{};
        iz_layered_poll(&progress);
        if (progress.finished) {
            if (*progress.error) {
                fprintf(stderr, "finish: %s\n", progress.error);
                if (*progress.recovery) printf("recovery:%s\n", progress.recovery);
                iz_layered_clear();
                return 3;
            }
            iz_layered_clear();
            puts("ready");
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    iz_layered_stop();
    return 4;
}
'''

with tempfile.TemporaryDirectory(prefix='brerun-nsp-integration-') as tmp:
    root = Path(tmp)
    (root / 'switch.h').write_text(switch)
    (root / 'runner.cpp').write_text(runner)
    exe = root / 'runner'
    objects = []
    for source in ('src/switch_archive.c', 'src/nup.c', 'src/nup_parts.c', 'src/nup_lz4b.c', 'src/layered/direct_metadata.c', 'src/external_source.c', 'src/virtual_romfs.c', 'src/usb_prepare.c'):
        obj = root / (Path(source).stem + '.o')
        subprocess.run(['cc', '-std=gnu11', '-O1', '-ffunction-sections', '-fdata-sections', '-Isrc', '-Itests/usb_host', '-c', source, '-o', str(obj)], check=True, cwd=repo)
        objects.append(str(obj))
    subprocess.run(['g++', '-std=gnu++20', '-O1', '-Wno-deprecated-declarations', '-ffunction-sections', '-fdata-sections', '-I'+str(root), '-Isrc', '-I'+str(stb), str(root / 'runner.cpp'), 'src/layered/bridge.cpp', 'src/layered/prepared_exefs.cpp', 'src/layered/upstream/extract.cpp', 'src/layered/upstream/nup.cpp', *objects, '-Wl,--gc-sections', '-lzstd', '-lcrypto', '-pthread', '-Wl,--wrap=fsync', '-Wl,--wrap=renameat2', '-o', str(exe)], check=True, cwd=repo)
    card = root / 'card'
    (card / 'Games').mkdir(parents=True)
    (card / 'prepared').mkdir()
    archive = pfs0([('program.nca', nca_fixture())])
    (card / 'Games/test.nsp').write_bytes(archive)
    (card / 'Games/test.xci').write_bytes(xci_fixture())
    prefixed = bytes(4096) + xci_fixture()
    (card / 'Games/prefix.xci').write_bytes(prefixed)
    (card / 'Games/parts.xci.001').write_bytes(prefixed[:0x1102])
    (card / 'Games/parts.xci.02').write_bytes(prefixed[0x1102:])
    (card / 'Games/split.nsp.001').write_bytes(archive[:1234])
    (card / 'Games/split.nsp.02').write_bytes(archive[1234:])
    (card / 'prod.keys').write_text('header_key=' + '00'*32 + '\nkey_area_key_application_00=' + '00'*16 + '\n')
    for index, label in enumerate(('ExeFS', 'RomFS')):
        sparse = bytearray(nca_fixture())
        sparse[0x400 + index * 0x200 + 0x148] = 1
        for ext, data in [('nsp', pfs0([('program.nca', sparse)])), ('xci', xci_fixture(sparse))]:
            image = 'Games/sparse.' + ext
            (card / image).write_bytes(data)
            before = list((card / 'prepared').iterdir())
            rejected = subprocess.run([str(exe), image, 'prepared/sparse', 'prod.keys', 'normal', 'unused'],
                                      cwd=card, capture_output=True, text=True)
            assert rejected.returncode == 3 and 'sparse '+label in rejected.stderr, (rejected.stderr,rejected.stdout)
            assert list((card / 'prepared').iterdir()) == before and (card / image).read_bytes() == data
    print('NSP/XCI sparse ExeFS and RomFS stopped before work creation, source retained.')
    result = subprocess.run([str(exe), 'Games/test.nsp', 'prepared/game', 'prod.keys', 'normal', 'unused'], cwd=card, capture_output=True, text=True)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    assert (card / 'prepared/game/exefs/main').read_bytes()[:4] == b'NSO0'
    assert (card / 'prepared/game/romfs.bin').read_bytes()[:5] == b'ROMFS'
    assert (card / 'prepared/game/.brerun-ready-v2').exists()
    legacy_receipt = card / 'prepared/game/.brerun-archive-intent'
    assert legacy_receipt.is_file()
    legacy_receipt.unlink()
    legacy = subprocess.run([str(exe), 'Games/test.nsp', 'prepared/game', 'prod.keys', 'ready', 'unused'],
                            cwd=card, capture_output=True, text=True)
    assert legacy.returncode == 0 and legacy.stdout.strip() == 'ready', (legacy.returncode, legacy.stdout, legacy.stderr)
    for source, target in [('Games/test.xci', 'prepared/xci'), ('Games/split.nsp.001', 'prepared/split'),
                           ('Games/prefix.xci', 'prepared/prefix'), ('Games/parts.xci.001', 'prepared/parts')]:
        r = subprocess.run([str(exe), source, target, 'prod.keys', 'normal', 'unused'], cwd=card, capture_output=True, text=True)
        assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
        for item in ('exefs/main', 'romfs.bin'):
            assert (card / target / item).read_bytes() == (card / 'prepared/game' / item).read_bytes()
        assert (card / target / '.brerun-ready-v2').exists()
    # A cut after romfs fsync leaves owned work. The retry must report its exact path.
    def run(source='Games/test.nsp', dest='prepared/game', mode='normal', confirmed='unused', env=None):
        return subprocess.run([str(exe), source, dest, 'prod.keys', mode, confirmed],
                              cwd=card, env=env, capture_output=True, text=True)

    # A complete-looking NCA outside the declared secure partition must not be used.
    damaged = bytearray(xci_fixture())
    struct.pack_into('<Q', damaged, 0x218, 16)
    (card / 'Games/broken.xci').write_bytes(damaged)
    assert run('Games/broken.xci', 'prepared/bad').returncode != 0
    assert not (card / 'prepared/bad/.brerun-ready-v2').exists()

    work_target = 'prepared/interrupted'
    env = os.environ.copy(); env['BRERUN_TEST_CUT_ROMFS'] = '1'
    r = run(dest=work_target, env=env)
    assert r.returncode == 77
    pending = list((card / 'prepared').glob('.unpacking-archive-*'))
    assert len(pending) == 1 and not (card / work_target).exists()
    assert (pending[0] / 'romfs.bin').exists()
    assert (pending[0] / '.brerun-archive-intent').is_file()
    recorded = str(pending[0].relative_to(card))
    r = run(dest=work_target)
    assert r.returncode == 3 and r.stdout.strip() == f'recovery:{recorded}', (r.returncode, r.stdout, r.stderr)
    # A source byte changed at the same path and size must not match the saved receipt.
    source_path = card / 'Games/test.nsp'
    original = source_path.read_bytes()
    modified = bytearray(original); modified[-1] ^= 0x11
    source_path.write_bytes(modified)
    r = run(dest=work_target)
    assert r.returncode == 3 and not r.stdout.strip().startswith('recovery:'), (r.returncode, r.stdout, r.stderr)
    assert pending[0].is_dir()
    source_path.write_bytes(original)
    # A foreign directory at the destination must remain intact and block recovery.
    foreign = card / work_target
    foreign.mkdir()
    (foreign / 'foreign').write_bytes(b'FOREIGN')
    r = run(dest=work_target, mode='recover', confirmed=recorded)
    assert r.returncode == 3 and (foreign / 'foreign').read_bytes() == b'FOREIGN'
    (foreign / 'foreign').unlink(); foreign.rmdir()
    r = run(dest=work_target, mode='recover', confirmed=recorded)
    assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
    assert (card / work_target / '.brerun-ready-v2').is_file()
    assert not pending[0].exists()
    retained = list((card / 'prepared').glob('.brerun-archive-recovered-*'))
    assert len(retained) == 1 and (retained[0] / 'romfs.bin').is_file()

    # A cut after the destination rename but before the ready record needs the same recovery route.
    published_target = 'prepared/published'
    env = os.environ.copy(); env['BRERUN_TEST_CUT_PUBLISH'] = published_target
    r = run(dest=published_target, env=env)
    assert r.returncode == 78
    published = card / published_target
    assert published.is_dir() and not (published / '.brerun-ready-v2').exists()
    r = run(dest=published_target)
    assert r.returncode == 3 and r.stdout.strip() == f'recovery:{published_target}', (r.returncode, r.stdout, r.stderr)
    r = run(dest=published_target, mode='recover', confirmed=published_target)
    assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
    assert (published / '.brerun-ready-v2').is_file()
    assert len(list((card / 'prepared').glob('.brerun-archive-recovered-*'))) == 2

    # Simulate an FTP directory appearing precisely at the no-replace publish operation.
    collision_target = 'prepared/collision'
    env = os.environ.copy(); env['BRERUN_TEST_COLLIDE_PUBLISH'] = collision_target
    r = run(dest=collision_target, env=env)
    assert r.returncode == 3, (r.returncode, r.stdout, r.stderr)
    assert (card / collision_target / 'foreign').read_bytes() == b'FOREIGN'
    collision_work = [p for p in (card / 'prepared').glob('.unpacking-archive-*') if p.is_dir()]
    assert len(collision_work) == 1 and (collision_work[0] / '.brerun-archive-intent').is_file()
    (card / collision_target / 'foreign').unlink(); (card / collision_target).rmdir()
    r = run(dest=collision_target)
    assert r.returncode == 3 and r.stdout.strip().startswith('recovery:'), (r.returncode, r.stdout, r.stderr)
    r = run(dest=collision_target, mode='recover', confirmed=str(collision_work[0].relative_to(card)))
    assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
    assert (card / collision_target / '.brerun-ready-v2').is_file()
    (card / 'Games/base.nsp').write_bytes(original)
    update_path = card / 'Games/base.nsp.update.nsp'
    update_path.write_bytes(original)
    update_target = 'prepared/updated'
    env = {**os.environ, 'BRERUN_TEST_CUT_ROMFS': '1'}
    r = run(source='Games/base.nsp', dest=update_target, env=env)
    assert r.returncode == 77
    update_work = list((card / 'prepared').glob('.unpacking-archive-*'))
    assert len(update_work) == 1
    update_confirmed = str(update_work[0].relative_to(card))
    changed_update = bytearray(original)
    changed_update[-1] ^= 0x22
    update_path.write_bytes(changed_update)
    r = run(source='Games/base.nsp', dest=update_target)
    assert r.returncode == 3 and not r.stdout.strip().startswith('recovery:'), (r.returncode, r.stdout, r.stderr)
    update_path.write_bytes(original)
    r = run(source='Games/base.nsp', dest=update_target)
    assert r.returncode == 3 and r.stdout.strip() == f'recovery:{update_confirmed}', (r.returncode, r.stdout, r.stderr)
    r = run(source='Games/base.nsp', dest=update_target, mode='recover', confirmed=update_confirmed)
    assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
    assert (card / update_target / '.brerun-ready-v2').is_file()
    retain_target = 'prepared/retaincollision'
    env = {**os.environ, 'BRERUN_TEST_CUT_ROMFS': '1'}
    r = run(dest=retain_target, env=env)
    assert r.returncode == 77
    retain_work = list((card / 'prepared').glob('.unpacking-archive-*'))
    assert len(retain_work) == 1
    retain_confirmed = str(retain_work[0].relative_to(card))
    prior_retained = set((card / 'prepared').glob('.brerun-archive-recovered-*'))
    env = {**os.environ, 'BRERUN_TEST_COLLIDE_RETAIN': '1'}
    r = run(dest=retain_target, mode='recover', confirmed=retain_confirmed, env=env)
    assert r.returncode == 3 and retain_work[0].exists(), (r.returncode, r.stdout, r.stderr)
    foreign_retained = set((card / 'prepared').glob('.brerun-archive-recovered-*')) - prior_retained
    assert len(foreign_retained) == 1
    foreign_marker = next(iter(foreign_retained)) / 'foreign'
    assert foreign_marker.read_bytes() == b'FOREIGN'
    r = run(dest=retain_target, mode='recover', confirmed=retain_confirmed)
    assert r.returncode == 0 and (card / retain_target / '.brerun-ready-v2').exists(), (r.returncode, r.stdout, r.stderr)
    assert foreign_marker.read_bytes() == b'FOREIGN'
    usb = card / 'brusb:'
    (usb / 'Games/Switch1').mkdir(parents=True)
    usb_source = 'brusb:/Switch1.nsp'
    usb_target = 'brusb:/Games/Switch1/Prepared'
    original_usb = pfs0([('program.nca', nca_fixture(romfs_size=3 << 20, usb=True))])
    (card / usb_source).write_bytes(original_usb)
    fault = {**os.environ, 'BRERUN_TEST_CUT_ROMFS': '1'}
    first = run(source=usb_source, dest=usb_target, env=fault)
    assert first.returncode == 77 and not (card / usb_target).exists()
    usb_games = usb / 'Games/Switch1'
    scratch = list(usb_games.glob('.unpacking-archive-*'))
    assert len(scratch) == 1 and (scratch[0] / 'romfs.bin').exists()
    early_cut = usb_games / ('.unpacking-archive-' + hashlib.sha256(usb_target.encode()).hexdigest()[:16] + '-1')
    early_cut.mkdir()
    (early_cut / 'orphan').write_bytes(b'data from an interrupted USB write')
    # A missing receipt and multiple stale work directories must not block fresh scratch space.
    done = run(source=usb_source, dest=usb_target)
    assert done.returncode == 0, (done.returncode, done.stdout, done.stderr)
    assert scratch[0].is_dir() and early_cut.is_dir()
    # Explicit cleanup is confined to the selected staging folder.
    for path in scratch + [early_cut]:
        assert run(source='/Games/Switch1', dest=path.name, mode='delete').returncode == 0
        assert not path.exists()
    assert run(source='/Games/Switch1', dest='Prepared', mode='delete').returncode == 5
    assert run(source='/', dest=early_cut.name, mode='delete').returncode == 5
    assert run(source='/Games/Switch1', dest='../../Switch1.nsp', mode='delete').returncode == 5
    assert run(source=usb_source, dest=usb_target, mode='usb-matches').returncode == 0
    modified_usb = bytearray(original_usb)
    modified_usb[-1] ^= 0x31
    (card / usb_source).write_bytes(modified_usb)
    assert run(source=usb_source, dest=usb_target, mode='usb-matches').returncode == 6
    (card / usb_source).write_bytes(original_usb)
    marker = card / usb_target / '.brerun-ready-v2'
    record = marker.read_bytes()
    marker.unlink()
    assert run(source=usb_source, dest=usb_target, mode='usb-matches').returncode == 6
    marker.write_bytes(record)
    assert (card / usb_target / 'exefs/main.npdm').read_bytes()[:4] == b'META'
    assert (card / usb_target / 'romfs.bin').read_bytes()[:8] == struct.pack('<Q', 80)
    after_publish = 'brusb:/Games/Switch1/PublishCut'
    cut = run(source=usb_source, dest=after_publish, env={**os.environ, 'BRERUN_TEST_CUT_PUBLISH': after_publish})
    assert cut.returncode == 78 and (card / after_publish / '.brerun-ready-v2').exists()
    assert (card / usb_source).read_bytes() == original_usb
    imports = 'sdmc:/Games/Switch1/USB Imports'
    (card / imports).mkdir(parents=True)
    extracted = f'{imports}/From archive - RomFS'
    done = run(source=usb_source, dest=extracted)
    assert done.returncode == 0, (done.returncode, done.stdout, done.stderr)
    image = (card / usb_target / 'romfs.bin').read_bytes()
    assert (card / extracted / 'romfs.bin').read_bytes() == image
    ready = f'{imports}/From prepared folder - RomFS'
    input_image = card / usb_target / 'romfs.bin'
    input_image.unlink()
    input_image.mkdir()
    (input_image / '00').write_bytes(image[:37])
    (input_image / '01').write_bytes(image[37:])
    for fault in ('BRERUN_TEST_CORRUPT_ROMFS', 'BRERUN_TEST_USB_SD_IO_ERROR'):
        attempt = run(source=usb_target, dest=ready, mode='copy-usb', env={**os.environ, fault: '1'})
        assert attempt.returncode == 3 and not (card / ready).exists(), (attempt.returncode, attempt.stderr)
        assert not list((card / imports).glob('.usb-importing-*'))
    done = run(source=usb_target, dest=ready, mode='copy-usb')
    assert done.returncode == 0 and (card / ready / 'romfs.bin').read_bytes() == image, (done.returncode, done.stderr)
    assert (card / ready / '.brerun-ready-v2').exists()
    assert run(dest=ready, mode='ready').stdout.strip() == 'ready'
    collision = run(source=usb_target, dest=ready, mode='copy-usb')
    assert collision.returncode == 3 and (card / ready / 'romfs.bin').read_bytes() == image
    assert (input_image / '00').read_bytes() + (input_image / '01').read_bytes() == image
    assert (card / usb_source).read_bytes() == original_usb
    print('USB to microSD: direct archive preparation, split RomFS import, corrupt readback and failed sync passed')
    print('USB destination: ExeFS and RomFS published together, interrupted preparation preserved, archive unchanged')
    print('NSP/XCI/split, scratch/published recovery, base/update source change and FTP collisions passed')
