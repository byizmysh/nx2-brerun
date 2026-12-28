#include "layered/modsets.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <cerrno>
#include <cstring>
namespace fs = std::filesystem;
static bool fail_sync, fail_publish;
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd) {
    if (fail_sync) { errno=ENOSPC; return -1; }
    return __real_fsync(fd);
}
extern "C" int __real_rename(const char *,const char *);
extern "C" int __wrap_rename(const char *from,const char *to) {
    if (fail_publish && std::strstr(from,"atmosphere.cfg.tmp")) { errno=EIO; return -1; }
    return __real_rename(from,to);
}
static void put(const fs::path &p, const std::string &text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p); f << text; assert(f.good());
}
static std::string read(const fs::path &p) {
    std::ifstream f(p); return {std::istreambuf_iterator<char>(f),{}};
}
struct Visits { std::vector<std::string> paths; std::string winner; bool fail=false; };
static bool visit(void *ctx, const char *path, bool flat) {
    auto &v=*static_cast<Visits*>(ctx);
    assert(!flat); v.paths.emplace_back(path); v.winner=read(fs::path(path)/"message.txt");
    return !v.fail;
}
int main() {
    const char *data="sdmc:/iz2s/modules/nx2-brerun-test/nsz-0100abcd00001000-layeredfs";
    const fs::path source="sdmc:/atmosphere/contents/0100ABCD00001000";
    fs::create_directories(data);
    IzAtmosphereMods a{};
    assert(iz_atmosphere_inspect(data,&a) && a.enabled && !a.present);
    put(source/"romfs/message.txt","atmosphere");
    put(source/"exefs/main","do not load or edit");
    put(source/"cheats/1234.txt","do not load");
    put(source/"romfs.bin","not a resource directory");
    put(source/"manual_html/index.html","not RomFS");
    assert(iz_atmosphere_inspect(data,&a) && a.program==0x0100abcd00001000ULL && a.present && a.romfs);
    assert(a.image && a.code && a.cheats && a.manual && !a.disabled_flag);
    assert(a.root==source.string());
    // Ignored components (including split images) must not prevent RomFS use.
    fs::remove(source/"romfs.bin");
    fs::create_directory(source/"romfs.bin");
    assert(iz_atmosphere_inspect(data,&a) && a.image && a.romfs);
    Visits v; char error[256]{};
    assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==1);
    assert(v.paths.size()==1 && v.paths[0]==(source/"romfs").string() && v.winner=="atmosphere");
    assert(iz_modsets_enabled(data)==1);
    IzModSummary summary{};
    assert(iz_modsets_summary(data,&summary) && summary.count==1 && std::string(summary.names)=="Atmosphere");
    char report[IZ_MOD_REPORT_CAP];
    iz_modsets_request_report(data,false,false,report);
    assert(std::string(report).find(source.string())!=std::string::npos);
    iz_modsets_request_report(data,true,false,report);
    assert(std::string(report)=="User mods skipped for this launch");
    put(fs::path(data)/"mods/Translation/romfs/message.txt","local");
    put(fs::path(data)/"profiles/selection.txt","Translation\n");
    v={};
    assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==2 && v.winner=="local");
    assert(v.paths[0]==(source/"romfs").string());
    assert(iz_modsets_summary(data,&summary) && summary.count==2 && std::string(summary.names)=="Atmosphere, Translation");
    assert(iz_atmosphere_set_enabled(data,false));
    assert(iz_atmosphere_inspect(data,&a) && !a.enabled && a.romfs);
    v={}; assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==1 && v.winner=="local");
    const auto pref=fs::path(data)/"atmosphere.cfg";
    const auto saved=read(pref);
    fail_sync=true;
    assert(!iz_atmosphere_set_enabled(data,true));
    fail_sync=false;
    assert(read(pref)==saved && iz_atmosphere_inspect(data,&a) && !a.enabled);
    fail_publish=true;
    assert(!iz_atmosphere_set_enabled(data,true));
    fail_publish=false;
    assert(read(pref)==saved && iz_atmosphere_inspect(data,&a) && !a.enabled);
    // Simulate power loss between parking the old config and publishing the new one.
    fs::rename(pref,pref.string()+".previous");
    put(pref.string()+".tmp","incomplete");
    assert(iz_atmosphere_inspect(data,&a) && !a.enabled);
    assert(iz_atmosphere_set_enabled(data,false));
    assert(read(pref)==saved && !fs::exists(pref.string()+".previous"));
    // The disabled preference is independent of mod profiles and save slots.
    assert(iz_modsets_edit(data) && iz_modprofile_save("Default",3,false));
    assert(iz_modprofile_apply(0) && iz_modsets_binding(data)==3);
    assert(iz_atmosphere_inspect(data,&a) && !a.enabled);
    assert(iz_atmosphere_set_enabled(data,true));
    put(source/"flags/fsmitm_disable.flag","");
    assert(iz_atmosphere_inspect(data,&a) && a.disabled_flag);
    v={}; assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==1);
    fs::remove(source/"flags/fsmitm_disable.flag");
    fs::remove(fs::path(data)/"profiles/selection.txt");
    fs::remove(fs::path(data)/"profiles/selection.txt.previous");
    put(fs::path(data)/"mods/romfs/message.txt","fallback");
    v={}; const auto fallback=(fs::path(data)/"mods").string();
    assert(iz_modsets_inspect_roots(data,fallback.c_str(),visit,&v,error,sizeof error)==1 && v.winner=="atmosphere");
    assert(iz_modsets_summary(data,&summary) && summary.count==1 && !summary.fallback);
    v={}; v.fail=true;
    assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==-1 && *error);
    // Different titles, 01/04 editions and malformed IDs never borrow resources.
    for (const char *name : {"nup-0400abcd00001000","nsz-0100abcd00002000-layeredfs","nup-0100abcd00001000-extra"}) {
        const std::string other=std::string("sdmc:/switch/nx2-brerun-test/")+name;
        assert(iz_atmosphere_inspect(other.c_str(),&a) && !a.present);
    }
    const char *nx2="sdmc:/switch/nx2-brerun-test/nup-0400abcd00001000";
    put("sdmc:/atmosphere/contents/0400abcd00001000/romfs/message.txt","Switch 2");
    v={}; assert(iz_modsets_inspect_roots(nx2,nullptr,visit,&v,error,sizeof error)==1 && v.winner=="Switch 2");
    // Corrupt preferences cannot silently re-enable a source. The UI can replace them.
    put(fs::path(data)/"atmosphere.cfg","corrupted");
    assert(!iz_atmosphere_inspect(data,&a));
    assert(iz_atmosphere_set_enabled(data,false) && iz_atmosphere_inspect(data,&a) && !a.enabled);
    assert(iz_atmosphere_set_enabled(data,true));
    fs::rename(source/"romfs",source/"resources");
    fs::create_directory_symlink("resources",source/"romfs");
    assert(!iz_atmosphere_inspect(data,&a));
    assert(iz_atmosphere_set_enabled(data,false) && iz_atmosphere_inspect(data,&a) && !a.enabled);
    v={}; assert(iz_modsets_inspect_roots(data,nullptr,visit,&v,error,sizeof error)==0);
    assert(read(source/"exefs/main")=="do not load or edit");
    assert(read(source/"resources/message.txt")=="atmosphere");
    assert(read(source/"cheats/1234.txt")=="do not load");
    assert(!fs::exists(source/"atmosphere.cfg"));
    // Canonical game data accepts ordinary Atmosphere resources in place.
    const char *canonical="sdmc:/switch/nx2-brerun-test/contents/0100ABCD00002000";
    const fs::path local=fs::path(canonical)/"romfs";
    put("sdmc:/atmosphere/contents/0100ABCD00002000/romfs/message.txt","external");
    put(local/"message.txt","game-local");
    assert(iz_atmosphere_inspect(canonical,&a) && a.program==0x0100abcd00002000ULL && a.romfs);
    v={}; assert(iz_modsets_inspect_roots(canonical,nullptr,visit,&v,error,sizeof error)==2 && v.winner=="game-local");
    assert(iz_modsets_enabled(canonical)==2);
    assert(iz_modsets_summary(canonical,&summary) && summary.count==2 && std::string(summary.names)=="Atmosphere, romfs/");
    put(fs::path(canonical)/"mods/Named/romfs/message.txt","named");
    put(fs::path(canonical)/"profiles/selection.txt","Named\n");
    v={}; assert(iz_modsets_inspect_roots(canonical,nullptr,visit,&v,error,sizeof error)==3 && v.winner=="named");
    assert(iz_modsets_summary(canonical,&summary) && summary.count==3 &&
           !summary.missing && std::string(summary.names)=="Atmosphere, romfs/");
    put(fs::path(canonical)/"profiles/selection.txt","Named\nMissing\n");
    assert(iz_modsets_summary(canonical,&summary) && summary.count==4 &&
           summary.missing && std::string(summary.names)=="Missing");
    put(fs::path(canonical)/"profiles/selection.txt","Named\n");
    put(fs::path(canonical)/"flags/fsmitm_disable.flag","");
    v={}; assert(iz_modsets_inspect_roots(canonical,nullptr,visit,&v,error,sizeof error)==2 && v.winner=="named");
    fs::remove(fs::path(canonical)/"flags/fsmitm_disable.flag");
    fs::rename(local,fs::path(canonical)/"kept");
    fs::create_directory_symlink("kept",local);
    v={}; assert(iz_modsets_inspect_roots(canonical,nullptr,visit,&v,error,sizeof error)==-1);
    assert(iz_modsets_enabled(canonical)==-1 && !iz_modsets_summary(canonical,&summary));
    assert(read(fs::path(canonical)/"kept/message.txt")=="game-local");
    std::cout << "Atmosphere: exact IDs, auto resources, local priority, toggle persistence, profile isolation, flags, corruption, source preservation and invalid entries passed.\n";
}
