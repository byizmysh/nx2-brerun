"""Run returned-slot recovery against ordinary files, including real process exits."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
NAME = 'return-0000000000000111-0000000000000222-000'
SEAL = '.brerun-return-v1'
READY = '.brerun-return-verified'
PAYLOAD = bytes(range(251)) * 1241

HARNESS = r'''
#define _GNU_SOURCE
#include "save_backup.h"
#include "game_layout.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int trigger(const char *s) { const char *fault=getenv("FAULT"); return fault && !strcmp(s,fault); }
static int fd_path(int fd, char path[2048]) {
    char link[64]; snprintf(link,sizeof link,"/proc/self/fd/%d",fd);
    ssize_t n=readlink(link,path,2047); if(n<0) return 0; path[n]=0; return 1;
}
static int ends(const char *path,const char *suffix) {
    size_t n=strlen(path),k=strlen(suffix); return n>=k && !strcmp(path+n-k,suffix);
}
char *__wrap_mkdtemp(char *path) {
    (void)path;
    errno=ENOSYS;
    return NULL;
}
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __wrap_renameat2(int a,const char *old,int b,const char *path,unsigned flags) {
    int result=__real_renameat2(a,old,b,path,flags);
    if (!result && ((trigger("claim") && strstr(path,"/.pending-return-")) ||
                   (trigger("published") && strstr(path,"/return-")))) _exit(84);
    return result;
}
int __real_mkdir(const char*,mode_t);
int __wrap_mkdir(const char *path,mode_t mode) {
    static int reserved;
    int rc=__real_mkdir(path,mode);
    if (!rc && trigger("claim-collision") && !reserved && strstr(path,"/.return-claim-")) {
        // A different session reserved this name first.
        reserved=1;
        errno=EEXIST;
        return -1;
    }
    if (!rc && trigger("sealed") && ends(path,"/.brerun-return-verified")) _exit(84);
    return rc;
}
ssize_t __real_write(int,const void*,size_t);
ssize_t __wrap_write(int fd,const void *bytes,size_t size) {
    char path[2048];
    if (fd_path(fd,path)) {
        if(trigger("unsealed-claim") && ends(path,"/.brerun-return-v1")) {
            __real_write(fd,bytes,size/2); _exit(84);
        }
        if(strstr(path,"/.pending-return-") && ends(path,"/progress.sav")) {
            if(trigger("partial") || trigger("full")) {
                __real_write(fd,bytes,size/2);
                if(trigger("partial")) _exit(84);
                errno=ENOSPC; return -1;
            }
        }
    }
    return __real_write(fd,bytes,size);
}
int __real_fsync(int);
int __wrap_fsync(int fd) {
    char path[2048];
    if (fd_path(fd,path)) {
        if(trigger("data") && ends(path,"/progress.sav") && strstr(path,"/.pending-return-")) _exit(84);
        if(trigger("parent-full") && ends(path,"/backups")) {errno=ENOSPC;return -1;}
        if(trigger("dir-full") && ends(path,"/backups/slot-3")) {errno=ENOSPC;return -1;}
    }
    return __real_fsync(fd);
}
int main(int argc,char **argv) {
    if(argc!=4) return 2;
    const uint64_t attempt=0x111,nonce=strtoull(argv[3],NULL,16);
    const char *slot=argv[2]; char path[1024]={0}, backups[512];
    if (!iz_game_slot_backups(slot,backups,sizeof backups)) return 2;
    if(!strcmp(argv[1],"published")) { printf("%d\n",iz_return_snapshot_published(slot,attempt,nonce)); return 0; }
    if(!strcmp(argv[1],"date")) {
        time_t t=-1; char name[64];
        snprintf(name,sizeof name,"return-0000000000000111-%016llx-000",(unsigned long long)nonce);
        snprintf(path,sizeof path,"%s/%s",backups,name);
        if (getenv("MANUAL")) {
            strcpy(name,"return-manual-001");
            snprintf(path,sizeof path,"%s/%s",backups,name);
        }
        int valid=iz_save_snapshot_publication(path,name,&t);
        printf("%d %lld\n",valid,(long long)t); return 0;
    }
    if(!strcmp(argv[1],"restore")) {
        snprintf(path,sizeof path,"%s/return-0000000000000111-%016llx-000",backups,(unsigned long long)nonce);
        return iz_copy_save_accounts_new(path,TEST_TITLE_ROOT,"slot-4",true,NULL)!=IZ_SAVE_BACKUP_DONE;
    }
    errno=ENOSPC;
    IzSaveBackupResult rc=iz_snapshot_returned_slot(slot,attempt,nonce,path,sizeof path);
    if(rc==IZ_SAVE_BACKUP_DONE) printf("done %s\n",path);
    else printf("%s\n",rc==IZ_SAVE_BACKUP_EMPTY?"empty":errno==ENOSPC?"full":"error");
}
'''


def exercise(tmp, title='0100000000010000', UID='0123456789abcdef0123456789abcdef'):
    TITLE_ROOT = Path('sdmc:/switch/nx2-brerun-test/contents') / title
    SLOT = TITLE_ROOT / 'saves/slot-3'
    RESTORED = TITLE_ROOT / 'saves/slot-4'
    FOLDER = TITLE_ROOT / 'backups/slot-3'
    TARGET = FOLDER / NAME
    STAGE = FOLDER / ('.pending-' + NAME)
    cc = ['cc', '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Isrc',
          '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections']
    src, exe = tmp/'test.c', tmp/'snapshot'
    src.write_text(HARNESS)
    subprocess.run([*cc, f'-DTEST_TITLE_ROOT="{TITLE_ROOT}"', src, 'src/save_backup.c', '-lcrypto', '-Wl,--wrap=fsync', '-Wl,--wrap=write',
                    '-Wl,--wrap=mkdir', '-Wl,--wrap=renameat2', '-Wl,--wrap=mkdtemp', '-o', exe],cwd=ROOT,check=True)
    for scenario in ('ordinary','unsealed-claim','claim','partial','data','sealed','published','full','dir-full','parent-full',
                     'foreign-target','foreign-stage','extra','mutated','missing','truncated-seal','altered-stage',
                     'changed-source','symlink','copied','empty','concurrent','claim-collision'):
        card=tmp/scenario
        source=card/SLOT/UID/'nested/progress.sav'
        source.parent.mkdir(parents=True)
        (card / TITLE_ROOT / 'backups').mkdir()
        if scenario!='empty': source.write_bytes(PAYLOAD)
        (card/SLOT/UID/'empty-directory').mkdir()
        (card/SLOT/'slot-local.txt').write_text('excluded')

        def run(action='save',fault='',code=0,slot=SLOT,nonce='222'):
            result=subprocess.run([exe,action,str(slot),nonce],cwd=card,capture_output=True,text=True,
                                  env={**os.environ,'FAULT':fault})
            assert result.returncode==code,(scenario,action,fault,result)
            return result.stdout.strip()

        done='done '+str(TARGET)
        if scenario in ('unsealed-claim','claim','partial','data','sealed','published'):
            run(fault=scenario,code=84)
            assert run('published')==('1' if scenario=='published' else '0')
            if scenario in ('sealed','published'): source.write_bytes(b'changed later')
            assert run()==done
        elif scenario=='empty':
            assert run()=='empty' and not (card/TARGET).exists()
            shutil.rmtree(card/SLOT)
            assert run()=='empty'
            continue
        elif scenario in ('foreign-target','foreign-stage'):
            foreign=card/(TARGET if scenario=='foreign-target' else STAGE)
            foreign.mkdir(parents=True); (foreign/'original').write_text('preserve me')
            assert run()=='error' and (foreign/'original').read_text()=='preserve me' and run('published')=='0'
            continue
        elif scenario=='symlink':
            (card/FOLDER).symlink_to(card/SLOT,target_is_directory=True)
            assert run()=='error' and run('published')=='0' and source.read_bytes()==PAYLOAD
            continue
        elif scenario=='full':
            assert run(fault='full')=='full' and run('published')=='0' and source.read_bytes()==PAYLOAD
            partial=card/STAGE/UID/'nested/progress.sav'
            assert 0<partial.stat().st_size<len(PAYLOAD)
            assert run()==done
        elif scenario=='parent-full':
            for _ in range(2):
                outcome = run(fault='parent-full')
                assert outcome == 'full', (scenario, outcome)
                assert not (card/TARGET).exists() and not (card/STAGE).exists()
                assert source.read_bytes() == PAYLOAD
            assert run() == done
        elif scenario=='changed-source':
            run(fault='partial',code=84)
            source.write_bytes(b'new state')
            assert run()=='error' and run('published')=='0'
            source.write_bytes(PAYLOAD)
            assert run()==done
        elif scenario=='altered-stage':
            run(fault='partial',code=84)
            foreign=card/STAGE/UID/'nested/progress.sav'
            foreign.write_bytes(b'foreign')
            assert run()=='error' and foreign.read_bytes()==b'foreign' and source.read_bytes()==PAYLOAD
            continue
        elif scenario=='claim-collision':
            assert run(fault=scenario)==done
            claim, = (card/FOLDER).glob('.return-claim-*')
            assert claim.is_dir() and not list(claim.iterdir())
        elif scenario=='concurrent':
            children=[subprocess.Popen([exe,'save',str(SLOT),'222'],cwd=card,stdout=subprocess.PIPE,text=True) for _ in range(3)]
            for child in children:
                output=child.communicate()[0].strip()
                assert child.returncode==0 and output in (done,'error'),output
            assert run()==done
        else:
            assert run()==done
        assert run('published')=='1'
        published=card/TARGET/UID/'nested/progress.sav'
        assert published.read_bytes()==PAYLOAD
        assert not (card/TARGET/'slot-local.txt').exists()
        assert (card/TARGET/UID/'empty-directory').is_dir()
        assert len([p for p in (card/FOLDER).iterdir() if p.name.startswith('return-')])==1
        if scenario=='dir-full':
            assert run(fault='dir-full')=='full' and run()==done
        if scenario in ('extra','mutated','missing','truncated-seal'):
            if scenario=='extra': (card/TARGET/'unexpected').touch()
            if scenario=='mutated': published.write_bytes(b'X'+PAYLOAD[1:])
            if scenario=='missing': published.unlink()
            if scenario=='truncated-seal': (card/TARGET/SEAL).write_text('incomplete')
            assert run()=='error'
            if scenario=='truncated-seal':
                (card/TARGET).with_name(NAME+'.verified').write_text('BreRun verified snapshot v1\n')
                assert run('published')=='0' and run('date')=='1 0'
                (card/FOLDER/'return-manual-001').mkdir()
                (card/FOLDER/'return-manual-001.verified').write_text('BreRun verified snapshot v1\n')
                result=subprocess.check_output([exe,'date',str(SLOT),'222'],cwd=card,text=True,env={**os.environ,'MANUAL':'1'})
                valid,when=result.split()
                assert valid=='1' and int(when)>0
        elif scenario=='copied':
            other_root=Path('sdmc:/iz2s/modules/nx2-brerun/contents')/title
            other=other_root/'saves/slot-3'
            shutil.copytree(card/SLOT,card/other)
            shutil.copytree(card/FOLDER,card/other_root/'backups/slot-3')
            assert run(slot=other)=='error' and run('published',slot=other)=='0'
        else:
            source.write_bytes(b'later progress')
            assert run()==done and published.read_bytes()==PAYLOAD
            valid,when=run('date').split()
            assert valid=='1' and int(when)>0
            run('restore')
            assert sorted(p.name for p in (card/RESTORED).iterdir())==[UID]
            assert (card/RESTORED/UID/'nested/progress.sav').read_bytes()==PAYLOAD
    print('23 returned-slot scenarios passed, including a claim collision, 6 process cuts, ENOSPC and History restore without mkdtemp.')


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as work:
        exercise(Path(work))
    with tempfile.TemporaryDirectory() as work:
        exercise(Path(work),'04008E001F098000','device')
