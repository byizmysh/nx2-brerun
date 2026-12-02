// SPDX-License-Identifier: GPL-2.0-or-later
#include "patch_catalog.h"
#include "resource_io.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <vector>

namespace {
using namespace brerun_resources;
using std::string;
constexpr size_t MaxPatches = 512, MaxRecords = 8192, MaxRanges = 65536;
constexpr uint64_t MaxBytes = 16 * 1024 * 1024;
enum class Scope { game, nso, nro };
struct Module { string name, id; uint64_t end; bool nro, loose, compressed; };
struct Range { uint64_t start, end; };
struct Patch {
    Scope scope;
    string name, path, id, status, detail;
    std::vector<Range> ranges;
    size_t records = 0, peers = 0;
    string peer;
    bool valid = false;
};
std::vector<Module> modules;
std::vector<Patch> patches;
string summary;
bool incomplete, unknown_nso;
size_t entries, range_count;
uint64_t read_bytes;
uint32_t le32(const unsigned char *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint64_t le64(const unsigned char *p) { return le32(p) | uint64_t(le32(p+4)) << 32; }
uint32_t big(const unsigned char *p, size_t count) {
    uint32_t result = 0;
    for (size_t i = 0; i < count; ++i) result = (result << 8) | p[i];
    return result;
}
string hex_bytes(const unsigned char *p, size_t n) {
    constexpr char digits[] = "0123456789abcdef";
    string out;
    out.reserve(2*n);
    for (size_t i = 0; i < n; ++i) { out += digits[p[i] >> 4]; out += digits[p[i] & 15]; }
    return out;
}
bool ends(const string &s, const char *suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && !s.compare(s.size()-n,n,suffix);
}
bool nso_name(const string &name) {
    return name == "main" || name == "rtld" || name == "sdk" ||
           (name.size() == 7 && !name.compare(0,6,"subsdk") && name[6] >= '0' && name[6] <= '9');
}
bool module_header(FILE *file, uint64_t start, uint64_t size, const string &name, bool nro, bool loose) {
    unsigned char h[0x100] = {};
    const size_t header_size = nro ? 0x80 : sizeof h;
    if (header_size > size || fseeko(file,static_cast<off_t>(start),SEEK_SET) ||
        std::fread(h,1,header_size,file) != header_size) return false;
    uint64_t end = 0;
    bool zbic = false;
    if (nro) {
        end = le32(h+0x18);
        if (std::memcmp(h+0x10,"NRO0",4) || end < 0x80 || end > size) return false;
    } else {
        if (std::memcmp(h,"NSO0",4)) return false;
        const uint32_t flags = le32(h+12);
        zbic = (flags & 0x80) && (flags & 7);
        for (size_t i=0; i<3; ++i) {
            const unsigned char *seg = h+0x10+i*0x10;
            const uint64_t offset=le32(seg), memory=le32(seg+4), raw=le32(seg+8);
            const uint64_t stored=(flags & (1u<<i)) ? le32(h+0x60+i*4) : raw;
            if (raw && (!stored || offset<0x100 || offset>size || stored>size-offset)) return false;
            end = std::max(end, memory + raw);
        }
        if (!end) return false;
        end += 0x100;
    }
    const string id=hex_bytes(h+0x40,32);
    if (id.find_first_not_of('0')==string::npos) return false;
    modules.push_back({name,id,end,nro,loose,zbic});
    return true;
}
bool loose_header(const string &path, const string &name, bool nro) {
    struct stat st{};
    if (lstat(path.c_str(),&st) || !S_ISREG(st.st_mode) || st.st_size<0) return false;
    FILE *f=std::fopen(path.c_str(),"rb");
    if (!f) return false;
    const bool ok=module_header(f,0,static_cast<uint64_t>(st.st_size),name,nro,true);
    return !std::fclose(f) && ok;
}
template<class F> void list_directory(const string &path, F visit) {
    const auto k=kind(path);
    if (k==Kind::missing) return;
    if (k!=Kind::dir) { incomplete=true; return; }
    DIR *d=opendir(path.c_str());
    if (!d) { incomplete=true; return; }
    for (;;) {
        errno=0;
        const dirent *e=readdir(d);
        if (!e) { if (errno) incomplete=true; break; }
        const string name=e->d_name;
        if (name=="." || name=="..") continue;
        if (++entries>40000) { incomplete=true; break; }
        if (!component(name)) continue;
        visit(name);
    }
    if (closedir(d)) incomplete=true;
}
bool packed_nso(const string &path, const std::set<string> &overrides) {
    if (kind(path)==Kind::missing) return true;
    struct stat st{};
    if (lstat(path.c_str(),&st) || !S_ISREG(st.st_mode) || st.st_size<16) return false;
    const uint64_t size=static_cast<uint64_t>(st.st_size);
    FILE *f=std::fopen(path.c_str(),"rb");
    if (!f) return false;
    unsigned char h[16]={};
    bool ok=std::fread(h,1,sizeof h,f)==sizeof h && !std::memcmp(h,"PFS0",4);
    const uint32_t n=le32(h+4), strings=le32(h+8);
    const uint64_t tables=uint64_t(n)*24 + strings, base=16+tables;
    std::vector<unsigned char> table;
    if (ok) ok=n<=4096 && strings<=1024*1024 && base<=size;
    if (ok) { table.resize(static_cast<size_t>(tables)); ok=std::fread(table.data(),1,table.size(),f)==table.size(); }
    const size_t old_count=modules.size();
    std::set<string> seen;
    for (uint32_t i=0; ok && i<n; ++i) {
        const auto *v=table.data()+i*24;
        const uint64_t at=le64(v), bytes=le64(v+8);
        const uint32_t idx=le32(v+16);
        if (idx>=strings || at>size-base || bytes>size-base-at) { ok=false; break; }
        const char *name=reinterpret_cast<const char*>(table.data()+n*24+idx);
        if (!std::memchr(name,0,std::min<uint32_t>(strings-idx,256)) || !seen.insert(name).second) { ok=false; break; }
        if (nso_name(name) && !overrides.count(name)) ok=module_header(f,base+at,bytes,name,false,false);
    }
    if (std::fclose(f)) ok=false;
    if (!ok) modules.resize(old_count);
    return ok;
}
void loose_nros(const string &path, const string &relative, unsigned depth) {
    if (depth>20 || path.size()>0x300 || modules.size()>=2048) { incomplete=true; return; }
    list_directory(path,[&](const string &name) {
        const string next=path+"/"+name, label=relative+name;
        const auto k=kind(next);
        if (k==Kind::dir) loose_nros(next,label+"/",depth+1);
        else if (ends(fold(name),".nro") && (k!=Kind::file || modules.size()>=2048 ||
                 !loose_header(next,label,true))) incomplete=true;
    });
}
void read_modules(const string &home) {
    if (home.empty() || kind(home)!=Kind::dir) { unknown_nso=true; return; }
    std::set<string> overrides;
    list_directory(home+"/exefs",[&](const string &name) {
        if (ends(name,".stub") && nso_name(name.substr(0,name.size()-5))) {
            overrides.insert(name.substr(0,name.size()-5));
        } else if (nso_name(name)) {
            overrides.insert(name);
            if (!loose_header(home+"/exefs/"+name,name,false)) unknown_nso=true;
        }
    });
    if (!packed_nso(home+"/exefs.nsp",overrides)) unknown_nso=true;
    if (modules.empty() || incomplete) unknown_nso=true;
    loose_nros(home+"/romfs","",0);
}
bool file_build_id(const string &name, string &id) {
    const auto dot=name.rfind('.');
    if (dot==string::npos || !(name.substr(dot)==".ips" || name.substr(dot)==".ips32") ||
        dot<2 || dot>64 || dot%2) return false;
    id=fold(name.substr(0,dot));
    if (id.find_first_not_of("0123456789abcdef")!=string::npos) return false;
    id.resize(64,'0');
    return id.find_first_not_of('0')!=string::npos;
}
bool records(Patch &p, const std::vector<unsigned char> &bytes) {
    if (bytes.size()<8) return false;
    const bool wide=!std::memcmp(bytes.data(),"IPS32",5);
    if (!wide && std::memcmp(bytes.data(),"PATCH",5)) return false;
    const size_t width=wide?4:3;
    const unsigned char *at=bytes.data()+5, *end=bytes.data()+bytes.size();
    while (size_t(end-at)>=width) {
        if (!std::memcmp(at,wide?"EEOF":"EOF",width)) {
            at+=width;
            return end==at || size_t(end-at)==width;
        }
        const uint64_t start=big(at,width);
        at+=width;
        if (end-at<2) return false;
        uint64_t length=big(at,2);
        at+=2;
        if (!length) {
            if (end-at<3) return false;
            length=big(at,2); at+=3;
        } else {
            if (length>size_t(end-at)) return false;
            at+=length;
        }
        if (++p.records>MaxRecords) return false;
        const uint64_t protected_size=p.scope==Scope::nro ? 0x80 : 0x100;
        if (length && start+length>protected_size)
            p.ranges.push_back({std::max(start,protected_size),start+length});
    }
    return false;
}
bool read_patch(Patch &p) {
    struct stat st{};
    if (lstat(p.path.c_str(),&st) || !S_ISREG(st.st_mode)) { p.status="Unreadable patch file"; return false; }
    if (st.st_size<8) { p.status="Truncated IPS file"; return false; }
    const auto length=static_cast<uint64_t>(st.st_size);
    if (length>MaxBytes) { p.status="Patch exceeds 16 MiB"; return false; }
    if (length>128 * 1024 * 1024u-read_bytes) { incomplete=true; p.status="Catalog scan limit"; return false; }
    read_bytes+=length;
    FILE *f=std::fopen(p.path.c_str(),"rb");
    if (!f) { p.status="Could not open patch"; return false; }
    std::vector<unsigned char> bytes(static_cast<size_t>(length));
    bool ok=std::fread(bytes.data(),1,bytes.size(),f)==bytes.size() && std::fgetc(f)==EOF && !std::ferror(f);
    if (std::fclose(f)) ok=false;
    if (!ok) { p.status="Incomplete patch read"; return false; }
    if (!records(p,bytes)) {
        p.status=p.records>MaxRecords?"Patch record limit exceeded":"Invalid IPS records or terminator";
        p.ranges.clear();
        return false;
    }
    return true;
}
const char *scope_name(Scope scope) {
    return scope==Scope::game?"Game folder":scope==Scope::nso?"kaiHEN NSO":"kaiHEN NRO";
}
void inspect(Scope scope, const string &directory, const string &folder, const string &name) {
    const string lower=fold(name);
    if (!ends(lower,".ips") && !ends(lower,".ips32")) return;
    if (patches.size()>=MaxPatches) { incomplete=true; return; }
    patches.emplace_back();
    auto &p=patches.back(); p.scope=scope; p.name=folder.empty()?name:folder+"/"+name; p.path=directory+"/"+name;
    p.detail=string(scope_name(scope))+" · "+p.path;
    if (!file_build_id(name,p.id)) { p.status="Invalid Build ID filename"; return; }
    if (!read_patch(p)) return;
    if (p.ranges.size()>MaxRanges-range_count) { incomplete=true; p.status="Catalog scan limit"; p.ranges.clear(); return; }
    range_count+=p.ranges.size();
    std::sort(p.ranges.begin(),p.ranges.end(),[](auto a,auto b){return a.start<b.start;});
    std::vector<Range> merged;
    for (const auto &span:p.ranges) {
        if (merged.empty() || merged.back().end<span.start) merged.push_back(span);
        else merged.back().end=std::max(merged.back().end,span.end);
    }
    p.ranges.swap(merged); p.valid=true;
    bool match=false, supported=false, fits=false, loose=false;
    for (const Module &m:modules) {
        if (m.nro!=(scope==Scope::nro) || m.id!=p.id) continue;
        match=true; p.detail+=" · "+m.name;
        if (m.compressed) continue;
        supported=true;
        if (!p.ranges.empty() && p.ranges.back().end>m.end) continue;
        fits=true; loose|=m.loose && !m.nro;
    }
    if (!match) {
        if (scope==Scope::game && !unknown_nso) p.status="Different prepared build";
        else if (scope==Scope::nro) p.status="Unmatched in loose NROs";
        else p.status=unknown_nso?"Build unverified":"Other build or title";
    } else if (!supported) p.status="ZBIC module";
    else if (!fits) p.status="Outside module range";
    else if (p.ranges.empty()) p.status="No effective records";
    else if (loose) p.status="ID matches · loose ExeFS takes priority";
    else p.status="Build ID matches";
    p.detail+=" · Build ID "+p.id+" · "+std::to_string(p.records)+" records";
}
void global_packs(Scope scope, const string &root) {
    list_directory(root,[&](const string &pack) {
        const string dir=root+"/"+pack;
        if (kind(dir)==Kind::dir) list_directory(dir,[&](const string &name) { inspect(scope,dir,pack,name); });
    });
}
bool overlaps(const std::vector<Range> &a,const std::vector<Range> &b) {
    size_t i=0,j=0;
    while (i<a.size() && j<b.size()) {
        if (a[i].end<=b[j].start) ++i;
        else if (b[j].end<=a[i].start) ++j;
        else return true;
    }
    return false;
}
void conflict(Patch &p,const Patch &other) {
    if (!p.peers++) p.peer=string(scope_name(other.scope))+" / "+other.name;
}
const Patch *row(int i) { return i>=0 && size_t(i)<patches.size()?&patches[i]:nullptr; }
}
void iz_patch_catalog_scan(const char *data, const char *prepared) {
    modules.clear(); patches.clear(); incomplete=unknown_nso=false; entries=range_count=0; read_bytes=0;
    read_modules(prepared?prepared:"");
    if (data && *data && kind(data)==Kind::dir) {
        const string dir=string(data)+"/exefs_patches";
        list_directory(dir,[&](const string &name){inspect(Scope::game,dir,"",name);});
    }
    global_packs(Scope::nso,"sdmc:/kaihen/exefs_patches");
    global_packs(Scope::nro,"sdmc:/kaihen/nro_patches");
    std::sort(patches.begin(),patches.end(),[](const auto &a,const auto &b) {
        return a.scope!=b.scope ? a.scope<b.scope : a.name<b.name;
    });
    for (size_t i=0; i<patches.size(); ++i) {
        auto &a=patches[i];
        if (!a.valid) continue;
        for (size_t j=0; j<i; ++j) {
            auto &b=patches[j];
            if (b.valid && a.id==b.id && (a.scope==Scope::nro)==(b.scope==Scope::nro) && overlaps(a.ranges,b.ranges)) {
                conflict(a,b); conflict(b,a);
            }
        }
    }
    for (auto &p:patches) if (p.peers) {
        p.detail+=" · Overlap with "+p.peer;
        if (p.peers>1) p.detail+=" and "+std::to_string(p.peers-1)+" more";
        p.status+=" · overlap";
    }
    summary=std::to_string(modules.size())+" module IDs, "+std::to_string(patches.size())+" patch files.";
    if (unknown_nso) summary+=" Prepared NSO inventory incomplete.";
    if (incomplete) summary+=" Some files could not be reviewed.";
}
int iz_patch_catalog_count(void) { return static_cast<int>(patches.size()); }
const char *iz_patch_catalog_summary(void) { return summary.c_str(); }
const char *iz_patch_catalog_name(int i) { const auto *p=row(i); return p?p->name.c_str():""; }
const char *iz_patch_catalog_status(int i) { const auto *p=row(i); return p?p->status.c_str():""; }
const char *iz_patch_catalog_detail(int i) { const auto *p=row(i); return p?p->detail.c_str():""; }
