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
#include "../direct_ips.h"
#include <cassert>
#include <cstdarg>
#include "modsets.h"
#include "../sd_entry_count.h"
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
static FILE *log_file;
static void emit(const char *fmt,...) {
    va_list ap; va_start(ap,fmt);
    int n=std::vfprintf(log_file,fmt,ap);
    va_end(ap);
    assert(n>0 && n<512);
}
static void save_report() {
    log_file=std::fopen("target/log.txt","wb"); assert(log_file);
    iz_ips_report(emit);
    assert(!std::fclose(log_file));
}
'''+copy_function+'''
int main(int argc, char **argv) {
    if (argc==3 && !std::strcmp(argv[1],"import")) {
        assert(iz_ips_library("target")==0);
        char msg[160];
        bool ok=iz_ips_import("target",argv[2],msg,sizeof msg);
        std::puts(msg);return ok?0:1;
    }
    if (argc==2 && !std::strcmp(argv[1],"unverified")) {
        assert(!iz_ips_library("target") && iz_ips_count()==1);
        assert(iz_ips_result(0)==IZ_IPS_UNKNOWN && !iz_ips_applied(0));
        return 0;
    }
    if (argc==2 && !std::strcmp(argv[1],"live")) {
        assert(iz_ips_list("sdmc:/Incoming")==2);
        assert(iz_ips_list("sdmc:/Incoming/../Incoming")==-1);
        unsigned char data[256]={}, id[32]={0x98,0x76}, wrong[32]={0x12};
        iz_ips_begin("target/");
        assert(!iz_direct_patch_module("target",wrong,data,sizeof data) && !iz_ips_count());
        assert(!iz_direct_patch_module("target",id,data,sizeof data) && iz_ips_count()==1);
        assert(!iz_ips_on(0) && !iz_ips_request(1) && iz_ips_request(0));
        assert(iz_ips_busy(0) && !iz_ips_request(0));
        assert(iz_ips_flush()==1 && iz_ips_on(0) && !iz_ips_applied(0) && !data[32]);
        assert(!std::strcmp(iz_ips_live_value(0),"On next launch"));
        mkdir("target/mods",0777);
        mkdir("target/profiles",0777);
        assert(!mkdir("target/mods/Forest",0777));
        assert(iz_ips_packs()>=1);
        assert(!iz_ips_follow(0,"../Forest") && !iz_ips_follow(0,"missing"));
        assert(iz_ips_follow(0,"Forest"));
        assert(!iz_ips_library("target") && !iz_ips_on(0) && !strcmp(iz_ips_linked(0),"Forest"));
        assert(!iz_ips_request(0));
        iz_ips_begin("target");
        assert(!iz_direct_patch_module("target",id,data,sizeof data) && !data[32] && !iz_ips_applied(0));
        assert(!strcmp(iz_ips_live_value(0),"RomFS pack off"));
        FILE *profile=fopen("target/profiles/selection.txt","wb");
        assert(profile && fputs("/slot=2\\nForest\\n",profile)>=0 && !fclose(profile));
        iz_ips_begin("target");
        assert(iz_direct_patch_module("target",id,data,sizeof data)==1 && iz_ips_applied(0));
        memset(data,0,sizeof data);
        assert(!rmdir("target/mods/Forest"));
        assert(!iz_ips_library("target") && !iz_ips_on(0) && !strcmp(iz_ips_linked(0),"Forest"));
        assert(iz_ips_follow(0,""));
        assert(!iz_ips_library("target") && !iz_ips_on(0) && !*iz_ips_linked(0));
        assert(!unlink("target/profiles/selection.txt"));
        assert(iz_ips_request(0) && iz_ips_flush()==1);
        iz_ips_begin("target");
        assert(iz_direct_patch_module("target",id,data,sizeof data)==1);
        memset(data,0,sizeof data);
        assert(iz_ips_request(0) && iz_ips_flush()==1);
        iz_ips_begin("target");
        assert(!iz_direct_patch_module("target",id,data,sizeof data));
        assert(iz_ips_request(0) && iz_ips_flush()==1);
        save_report();
        assert(!iz_ips_library("target") && iz_ips_on(0) && iz_ips_result(0)==IZ_IPS_OFF);
        iz_ips_begin("target");
        assert(!iz_direct_patch_module("target",wrong,data,sizeof data));
        save_report();
        assert(!iz_ips_library("target") && iz_ips_on(0) && iz_ips_result(0)==IZ_IPS_WRONG_BUILD);
        iz_ips_begin("target");
        assert(iz_direct_patch_module("target",id,data,sizeof data)==1);
        assert(data[32]==0x55 && data[33]==0x66 && !data[35] && iz_ips_applied(0));
        assert(!std::strcmp(iz_ips_live_value(0),"Applied"));
        save_report();
        assert(!iz_ips_library("target") && iz_ips_result(0)==IZ_IPS_APPLIED);
        assert(!std::rename("target/log.txt","target/log.prev.txt"));
        assert(!iz_ips_library("target") && iz_ips_on(0) && !iz_ips_applied(0));
        iz_ips_begin("target");
        assert(iz_direct_patch_module("target",id,data,sizeof data)==1);
        assert(iz_ips_result(0)==IZ_IPS_MATCHED && iz_ips_applied(0));
        assert(!std::strcmp(iz_ips_live_value(0),"Already matched"));
        assert(iz_ips_request(0) && iz_ips_flush()==1 && !iz_ips_on(0) && data[32]==0x55);
        assert(!std::strcmp(iz_ips_live_value(0),"Off next launch"));
        save_report();
        assert(!iz_ips_library("target") && !iz_ips_on(0) && iz_ips_result(0)==IZ_IPS_MATCHED);
        return 0;
    }
    if (argc>1 && !std::strcmp(argv[1],"stage")) {
        if (!iz_patch_prepare_selection("game-data","prepared")) return 5;
        if (mkdir("generated",0777)) return 4;
        copy_tree("game-data/exefs_patches","generated",false,0,true);
        return mods_errors ? 3 : 0;
    }
    if (argc == 2 && !std::strcmp(argv[1],"apply")) {
        unsigned char build[32]={0x98,0x76}, dst[1024]={};
        const int n = iz_direct_patch_module("game-data",build,dst,sizeof dst);
        std::printf("%d %d %d %d",n,dst[16],dst[32],dst[48]);
        return 0;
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
    pending=card/"sdmc:/switch/nx2-brerun/.layered.previous"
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
    variants=card/"game-data/direct_patches"
    for name in ("Slow", "Fast"):
        put(variants/name/"group.txt", b"Frame Rate\r\n")
    put(variants/"Slow/9876.ips", patch(0x110))
    put(variants/"Fast/9876.ips32", patch(0x120,4,True))
    put(variants/"Other/9876.ips", patch(0x130))
    put(variants/"Conflict/9876.ips", patch(0x130))
    put(variants/"Large/9876.ips", patch(0x600))
    def applied():
        return subprocess.check_output([exe,"apply"],cwd=card,text=True)
    assert applied()=="0 0 0 0"
    choose("Slow/9876.ips")
    assert applied()=="1 48 0 0"
    choose("Fast/9876.ips32")
    assert applied()=="1 0 48 0"
    choose("Other/9876.ips")
    assert applied()=="2 0 48 48"
    choose("Conflict/9876.ips",1)
    choose("Large/9876.ips",1)
    put(variants/"Fast/9876.ips32",patch(0x110,4,True))
    assert applied()=="1 0 0 48"
    choose("Other/9876.ips")
    assert applied()=="0 0 0 0"
    (card/"target").mkdir()
    inbox=card/"sdmc:/Incoming"
    text=b"@nsobid-9876000000000000\r\n@flag offset_shift 0x100\n@enabled\n"
    def imported(file,ok=True):
        result=subprocess.run([exe,"import","sdmc:/Incoming/"+file],cwd=card,text=True,capture_output=True)
        assert result.returncode==(0 if ok else 1),result.stdout
        return result.stdout
    put(inbox/"Test.pchtxt",text+b"00000020 5566 // raw\n@disabled\n00000023 77\n@stop\n@author")
    put(inbox/"Wide.pchtxt",text+b"01000000 88\n")
    imported("Test.pchtxt")
    imported("Test.pchtxt",False)
    # Do not publish even a completely written file until its import is committed.
    interrupted=card/"target/direct_patches/.import-0011223344556677/9876.ips"
    put(interrupted,patch(0x120))
    subprocess.run([exe,"live"],cwd=card,check=True)
    interrupted.unlink()
    interrupted.parent.rmdir()
    report=card/"target/log.txt"
    old=(card/"target/log.prev.txt").read_bytes()
    assert b"[ips] Applied: " in old and b"[ips] Already matched: " in report.read_bytes()
    for incomplete in (old[:-1], old.split(b"[ips] Complete")[0],
                       old.replace(b"[ips] Applied:",b"[ips] Unknown:"), b"2 Direct IPS patches applied\n"):
        put(report,incomplete)
        subprocess.run([exe,"unverified"],cwd=card,check=True)
    put(report,old)
    original_ips=next((card/"target/direct_patches").rglob("*.ips"))
    original_bytes=original_ips.read_bytes()
    put(original_ips,original_bytes.replace(b"\x55\x66",b"\x55\x77"))
    subprocess.run([exe,"unverified"],cwd=card,check=True)
    put(original_ips,original_bytes)
    imported("Wide.pchtxt")
    generated=list((card/"target/direct_patches").rglob("*.ips32"))
    assert len(generated)==1 and generated[0].read_bytes()==b"IPS32\x01\0\x01\0\0\x01\x88EEOF"
    for payload in [b"@stop\n00000020 A1\n",b"@unknown\n",b"1234 55\n",b"00000022 5Z\n",b"ffffffff 0102\n",
                    b"@flag offset_shift -0x20\n00000010 22",b"00000001 AA\n@flag unsupported"]:
        put(inbox/"Bad.pchtxt",text+payload)
        assert "line" in imported("Bad.pchtxt",False)
    put(inbox/"Big.pchtxt",text+b" "*524288)
    imported("Big.pchtxt",False)
    put(inbox/"AABB.IPS",patch(0x110))
    imported("AABB.IPS")
    assert len(list((card/"target/direct_patches").iterdir()))==3
    put(inbox/"ips/1AFF.ips",patch(0x121))
    imported("ips/1AFF.ips")
    assert any(p.name.startswith("Imported ") and (p/"1AFF.ips").is_file() for p in (card/"target/direct_patches").iterdir())
    put(inbox/"ips/Example/1AFF.ips",patch(0x125))
    imported("ips/Example/1AFF.ips")
    assert (card/"target/direct_patches/Example/1AFF.ips").is_file()
    print("Direct IPS import, IPSwitch conversion, late errors, next launch and exact Build IDs passed.")
    print("Direct variant switching, digest binding, overlaps, ranges and deselection passed.")
print("IPS and IPS32 catalog: prepared and loose IDs, changed builds, overlap, headers, malformed files, bounds, partial inventory, change detection and reversible game-local selection through real staging passed.")
