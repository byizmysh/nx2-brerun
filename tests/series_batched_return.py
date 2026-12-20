"""Verify interrupted donor return with a simulated finite native save journal."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess as sp
import tempfile
from layered_stage_errors import ROOT, CORE, function, section


def compile_return(root):
    common = (ROOT/'tests/donor_save_identity.c').read_text()
    source = common[:common.index('typedef FsFileSystem *FsFile;')]
    source += section(common, 'enum { FsDirEntryType_Dir', 'static const u64 donor')
    source += function(common, 'static void say(')
    source += (ROOT/'tests/batched_return.c').read_text()
    source += r"""
static int copy_errors;
static unsigned char buf[1<<20];
static void *lfs_progress_context;
static void (*lfs_copied)(void *, const char *);
static FsFileSystem fs;
static bool sd_error;
static bool account_save_current(const FsSaveDataInfo *user) { return user->save_data_id == 555; }
static bool open_verified_account_save(const FsSaveDataInfo *u,bool writable,FsFileSystem *out){
    (void)out;return writable && account_save_current(u);
}
static void fsFsClose(FsFileSystem *file) {(void)file;}
static Result fsdevCommitDevice(const char *name) { assert(!strcmp(name,"sdmc"));return sd_error; }
"""
    for name in ('int is_dir','int listed_in','int listed_path','int save_directory','bool sync_close','FILE *legacy_open_regular'):
        source += function(CORE,'static '+name+'(')
    source += section(CORE,'enum { SAVE_DIGEST_SIZE','static bool legacy_digest_entries(')
    for name in ('void copy_dir','int native_save_tree_digest','void copy_in','int save_tree_digest','int copy_verified_save'):
        source += function(CORE,'static '+name+'(')
    source += section(CORE, 'typedef struct {\n    AccountUid uid;\n    u64 application, allocation, index;', 'typedef struct {\n    char magic[8];\n    u64 count;')
    source += section(CORE,'typedef struct {\n    char magic[8], profile[256];','static bool capture_guest_tree(')
    source += section(CORE,'static bool restore_account_contents(', '// Restore to the selected slot directory.')
    source += r"""
int main(int argc, char **argv){
    assert(argc==5);
    capacity=strtoull(argv[1],NULL,10);
    stop_at=atoi(argv[2]);fail_at=atoi(argv[3]);
    const char *mode=argv[4];
    sd_error=!strcmp(mode,"sd");
    corrupt=!strcmp(mode,"corrupt");
    refuse_publish=!strcmp(mode,"rename");
    refuse_commit=!strcmp(mode,"commit");
    FsSaveDataInfo user={.save_data_id=555,.application_id=0x0400000000001000ULL,.uid={{1,2}}};
    if (!strcmp(mode,"switch1")) user.application_id=0x0100000000001000ULL;
    const char *profile="sdmc:/switch/nx2-brerun/contents/0400000000002000/saves/slot-1/u";
    unsigned char want[32], guest[32];
    assert(!save_tree_digest(NULL,"./backup",want));
    save_contents_finish(&(SaveContents){0},guest);
    if (!strcmp(mode,"nonempty")) guest[0]^=1;
    if (!strcmp(mode,"old")) return !restore_account_contents(&fs,"./backup",true,want);
    return restore_verified_donor(&user,profile,"./backup",want,guest,true,strcmp(mode,"unverified")!=0)<0;
}
"""
    src = root/'return.c'
    exe = root/'return'
    src.write_text(source)
    sp.run([os.environ.get('CC','cc'),'-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
            '-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-no-pie','-Isrc',
            '-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-format-truncation',
            str(src),'src/save_backup.c','src/settings.c','-Wl,--gc-sections','-lcrypto','-o',exe],cwd=ROOT,check=True)
    return exe


def tree(path):
    return {str(p.relative_to(path)):hashlib.sha256(p.read_bytes()).digest() if p.is_file() else None
            for p in path.rglob('*')}


def exercise(work, backup, budget):
    exe=compile_return(work)
    expected=tree(backup)
    active=work/'tree'
    receipt=work/'backup.staging'
    returned=work/'backup.returned'
    def reset():
        if active.exists():shutil.rmtree(active)
        active.mkdir()
        receipt.unlink(missing_ok=True)
        returned.unlink(missing_ok=True)
    def run(mode='normal', stop=0, fail=0, status=0):
        proc=sp.run([exe,str(budget),str(stop),str(fail),mode],cwd=work,capture_output=True,text=True,
                    env=dict(os.environ,ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",UBSAN_OPTIONS="halt_on_error=1"))
        assert proc.returncode==status,(mode,stop,fail,proc.returncode,proc.stdout,proc.stderr)
        assert tree(backup)==expected
        return proc.stdout
    for mode in ('old','switch1','unverified'):
        reset()
        assert '0x00005555' in run(mode,status=1)
        assert not receipt.exists()
    reset()
    print('Single-transaction writer reached the simulated journal limit. No staged return for Switch 1 or unverified saves.')
    output=run()
    records=[s.split() for s in output.splitlines() if s.startswith('COMMIT ')]
    assert len(records)>=3 and int(records[-1][2])==0 and all(int(s[2])<=budget//2 for s in records)
    assert returned.exists() and tree(active)==expected
    print(output.strip())
    for i in range(1,len(records)+1):
        reset()
        run(stop=i,status=81)
        assert not returned.exists()
        if i<len(records):
            assert [p.name for p in active.iterdir()]==['.brerun-return']
        else:
            assert tree(active)==expected
        run()
        assert returned.exists() and tree(active)==expected
    print('Every committed prefix including the publication cut resumed with the correct digest.')
    for mode in ('nonempty','commit','sd','corrupt','rename'):
        reset()
        output=run(mode,status=1)
        assert not returned.exists()
        if mode!='rename':assert 'COMMIT ' not in output
        if mode=='sd':
            assert receipt.exists() and not tree(active)
            run()
            assert returned.exists() and tree(active)==expected
    calls = int(records[-1][-2])
    for point in (1, calls//2, calls):
        reset()
        assert '0x00001234' in run(fail=point,status=1)
        assert not returned.exists()
    for fault in ('missing','invalid','extra','changed','outside','different-profile'):
        reset()
        run(stop=1,status=81)
        stage=active/'.brerun-return'
        if fault=='missing':receipt.unlink()
        if fault=='invalid':receipt.write_bytes(b'bad')
        if fault=='extra':(stage/'unrelated').write_bytes(b'new')
        if fault=='outside':(active/'progress').write_bytes(b'after')
        if fault=='changed':next(p for p in stage.rglob('*') if p.is_file()).write_bytes(b'changed')
        if fault=='different-profile':
            data=bytearray(receipt.read_bytes())
            data[10]^=1
            receipt.write_bytes(data)
        before=tree(active)
        assert 'COMMIT ' not in run(status=1) and tree(active)==before and not returned.exists()
    print('Readback corruption, I/O errors, changed saves, foreign files, missing and unrelated receipts retained recovery.')


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as name:
        work=Path(name)
        backup=work/'backup'
        (backup/'one/sub').mkdir(parents=True)
        (backup/'two').mkdir()
        (backup/'root').write_bytes(b'')
        for n in range(17):
            (backup/'one/sub'/f'file-{n}').write_bytes(bytes([n])*3100)
        exercise(work,backup,16384)
