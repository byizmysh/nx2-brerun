"""Check the real patch catalog against small inert module and metadata fixtures."""
from pathlib import Path
import struct
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    card = Path(work)
    exe = card / "catalog"
    harness = card / "test.cpp"
    production = (repo/"src/layered/upstream/lfs_run.c").read_text()
    start = production.index("static int mods_errors, mods_files;")
    copy_function = production[start:production.index("static int move_back(",start)]
    harness.write_text('''
#include "patch_catalog.h"
#include "modsets.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#define FS_MAX_PATH 0x300
static unsigned char buf[8192];
static bool is_dir(const char *p) { struct stat s{}; return !lstat(p,&s) && S_ISDIR(s.st_mode); }
static void (*lfs_copied)(void *,const char *);
static void *lfs_progress_context;
static void say(const char *,...) {}
'''+copy_function+'''
int main(int argc, char **argv) {
    if (argc>1 && !std::strcmp(argv[1],"stage")) {
        if (!iz_patch_prepare_selection("game-data","prepared")) return 5;
        if (mkdir("generated",0777)) return 4;
        copy_tree("game-data/exefs_patches","generated",false,0,true);
        return mods_errors ? 3 : 0;
    }
    iz_patch_catalog_scan("game-data","prepared");
    if (argc==3) {
        for (int i=0;i<iz_patch_catalog_count();++i) if (!std::strcmp(argv[2],iz_patch_catalog_name(i))) {
            if (!std::strcmp(argv[1],"change-between")) {
                FILE *f=std::fopen("game-data/exefs_patches/9876.ips","ab"); if (!f) return 7;
                std::fputc(0,f); std::fclose(f);
            }
            char message[300];
            const bool ok=iz_patch_catalog_toggle("game-data","prepared",i,message,sizeof message);
            std::puts(message); return ok ? 0 : 1;
        }
        return 2;
    }
    std::puts(iz_patch_catalog_summary());
    for (int i=0; i<iz_patch_catalog_count(); ++i)
        std::printf("%s\\t%s\\t%s\\n",iz_patch_catalog_name(i),iz_patch_catalog_status(i),iz_patch_catalog_detail(i));
}
''')
    subprocess.run(["c++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-I"+str(repo/"src/layered"), str(harness),
                    str(repo/"src/layered/patch_catalog.cpp"), "-lcrypto", "-o", str(exe)],check=True)
    local=card/"game-data/exefs_patches"
    global_nso=card/"sdmc:/kaihen/exefs_patches"
    global_nro=card/"sdmc:/kaihen/nro_patches"
    home=card/"prepared"
    def put(path, data):
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(data)
    def nso(identifier, flags=0):
        data=bytearray(0x500)
        data[:4]=b"NSO0"; data[0x40:0x42]=bytes.fromhex(identifier)
        struct.pack_into("<4I",data,12,flags,0x100,0,0x400)
        struct.pack_into("<I",data,0x60,0x400)
        return data
    def package(payload):
        name=b"main\0"
        return (b"PFS0"+struct.pack("<3I",1,len(name),0)+struct.pack("<QQII",0,len(payload),0,0)
                +name+payload)
    def patch(position,width=3,run=False,count=3):
        data=bytearray(b"PATCH" if width==3 else b"IPS32")
        data+=position.to_bytes(width,'big')
        data+=(b"\x00\x00"+count.to_bytes(2,'big')+b"0" if run else count.to_bytes(2,'big')+b"0"*count)
        return data+(b"EOF" if width==3 else b"EEOF")
    def scan():
        output=subprocess.check_output([exe],cwd=card,text=True).splitlines()
        return output[0],{r[0]:(r[1],r[2]) for r in (line.split("\t") for line in output[1:])}
    put(home/"exefs.nsp",package(nso("abcd")))
    put(local/"abcd.ips",patch(0x110))
    put(local/"9876.ips",patch(0x111))
    put(global_nso/"overlap/ABCD.ips32",patch(0x111,4,True))
    put(global_nso/"adjacent/abCD.ips",patch(0x114))
    put(global_nso/"oversized/abcd.ips",patch(0x501))
    put(global_nso/"header/abcd.ips",patch(1))
    put(global_nso/"other/9876.ips",patch(0x115))
    put(global_nso/"invalid/ab.IPS",patch(0x116))
    put(global_nso/"invalid/zz.ips",patch(0x116))
    put(global_nso/"bad/abcd.ips",b"PATCHabc\x00\x10\x00EOF")
    put(global_nso/"trail/abcd.ips",patch(0x200)+b"12")
    put(global_nso/"optional/abcd.ips",patch(0x202)+bytes(3))
    put(global_nso/"empty/abcd.ips",b"")
    put(global_nso/"rle/abcd.ips",b"PATCH"+bytes([0,2,0,0,0,0,1]))
    put(global_nro/"nro/abcd.ips",patch(0x110))
    put(global_nro/"othernro/0102.ips",patch(0x110))
    nr=bytearray(0x500); nr[0x10:0x14]=b"NRO0"
    struct.pack_into("<I",nr,0x18,len(nr));nr[0x40:0x42]=bytes.fromhex("abcd")
    put(home/"romfs/ui/preview.nro",nr)
    note,rows=scan()
    assert "2 module IDs" in note and "incomplete" not in note
    assert "overlap" in rows["abcd.ips"][0] and "overlap/ABCD.ips32" in rows["abcd.ips"][1]
    assert rows["9876.ips"][0]=="Different prepared build"
    assert rows["other/9876.ips"][0]=="Other build or title"
    assert rows["adjacent/abCD.ips"][0]=="Build ID matches"
    assert "outside module" in rows["oversized/abcd.ips"][0].lower()
    assert rows["header/abcd.ips"][0]=="No effective records"
    assert "Unmatched in loose NROs"==rows["othernro/0102.ips"][0]
    assert rows["nro/abcd.ips"][0]=="Build ID matches" and "ui/preview.nro" in rows["nro/abcd.ips"][1]
    for name in ("invalid/ab.IPS","invalid/zz.ips"):
        assert "Invalid Build ID" in rows[name][0]
    for name in ("bad/abcd.ips","trail/abcd.ips","rle/abcd.ips"):
        assert "Invalid IPS" in rows[name][0]
    assert "Truncated" in rows["empty/abcd.ips"][0]
    assert rows["optional/abcd.ips"][0]=="Build ID matches"
    put(home/"exefs/main",nso("9876"))
    note,rows=scan()
    assert rows["abcd.ips"][0].startswith("Different prepared build")
    assert rows["9876.ips"][0].startswith("ID matches · loose ExeFS")
    put(home/"exefs/main",nso("9876",0x81))
    assert scan()[1]["9876.ips"][0]=="ZBIC module"
    (home/"exefs/main").unlink()
    put(home/"exefs/main.stub",b"")
    assert "unverified" in scan()[1]["abcd.ips"][0].lower()
    (home/"exefs/main.stub").unlink()
    put(home/"exefs.nsp",package(nso("9876"))[:76])
    assert "inventory incomplete" in scan()[0]
    assert scan()[1]["abcd.ips"][0].startswith("Build unverified")
    (home/"exefs.nsp").unlink()
    (home/"exefs.nsp").symlink_to(card/"external")
    put(card/"external",package(nso("abcd")))
    assert "inventory incomplete" in scan()[0]
    # Switch to an intact package for local selection and real filesystem staging.
    (home/"exefs.nsp").unlink()
    put(home/"exefs.nsp",package(nso("9876")))
    original=(local/"9876.ips").read_bytes()
    def choose(name, result=0, action="toggle"):
        r=subprocess.run([exe,action,name],cwd=card,capture_output=True,text=True)
        assert r.returncode==result,(name,result,r.returncode,r.stdout)
    def staged(expected, code=0):
        import shutil
        target=card/"generated"
        shutil.rmtree(target,ignore_errors=True)
        result=subprocess.run([exe,"stage"],cwd=card)
        assert result.returncode==code
        files=list(target.glob("*.brerun-part"))
        assert not files
        assert (target/"9876.ips").exists()==expected
    choose("other/9876.ips",1)
    choose("abcd.ips",1)
    pending=card/"sdmc:/nx2-flow/.layered.previous"
    put(pending,b"pending"); choose("9876.ips",1); pending.unlink()
    choose("9876.ips",1,"change-between")
    put(local/"9876.ips",original)
    choose("9876.ips"); staged(False)
    assert (local/"9876.ips").read_bytes()==original and "paused" in scan()[1]["9876.ips"][0]
    put(local/"9876.ips",patch(0x230)); staged(False); choose("9876.ips",1)
    put(local/"9876.ips",original)
    collision=global_nso/"overlap-current/9876.ips"
    put(collision,original); choose("9876.ips",1); collision.unlink()
    choose("9876.ips"); staged(True)
    assert (card/"generated/9876.ips").read_bytes()==original
    put(local/"9876.ips",patch(0x265)); staged(False)
    put(local/"9876.ips",original); put(home/"exefs.nsp",package(nso("8888"))); staged(False)
    put(home/"exefs.nsp",package(nso("9876"))); staged(True)
    marker=next((card/"game-data/.brerun-paused-ips").glob("*.on.*"))
    put(marker/"foreign",b"owner"); choose("9876.ips",1); staged(False)
    assert (marker/"foreign").read_bytes()==b"owner"
    (marker/"foreign").unlink()
    choose("9876.ips"); staged(False)
    assert (global_nso/"other/9876.ips").read_bytes()==patch(0x115)
print("IPS and IPS32 catalog: prepared and loose IDs, changed builds, overlap, headers, malformed files, bounds, partial inventory, change detection and reversible game-local selection through real staging passed.")
