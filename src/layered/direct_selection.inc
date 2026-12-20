// SPDX-License-Identifier: GPL-2.0-or-later
// Immutable menu identities. A switch schedules a marker update, never a
// write to a running module. The SDK's input thread performs no file I/O.
#include "../direct_ips.h"
#include <atomic>
namespace {
struct ChoiceRow {
    string marker, key, id, label, file, digest, follow;
    std::vector<Range> spans;
    IzIpsResult result;
};
struct DirectSelection {
    string data;
    std::vector<ChoiceRow> rows;
    std::vector<string> builds;
    std::atomic<unsigned> enabled{0}, version{0};
    std::atomic<int> request{-1}, failed{-1};
    bool loading=false;
} direct;
void clear_direct(const char *data) {
    direct.rows.clear();
    direct.builds.clear();
    direct.data=data?data:"";
    while (!direct.data.empty() && direct.data.back()=='/') direct.data.pop_back();
    direct.enabled=0;direct.version=0;direct.request=-1;direct.failed=-1;
    direct.loading=false;
}
bool direct_index(int i) {return i>=0 && (size_t)i<direct.rows.size();}
void add_choice(const Patch &p, IzIpsResult result=IZ_IPS_UNKNOWN) {
    if (direct.rows.size()>=IZ_IPS_LIMIT || !p.valid || p.ranges.empty() || p.digest.empty() || p.marker.empty()) return;
    for(const auto &item:direct.rows) if(item.marker==p.marker) return;
    string label=p.name.substr(0,p.name.find('/'));
    if(p.name.find('/')!=string::npos) {
        for(auto &old:direct.rows) if(old.label==label && old.id!=p.id) {
            old.label+=" "+old.id.substr(0,8);
            label+=" "+p.id.substr(0,8);
            break;
        }
    }
    const auto at=direct.rows.size();
    direct.rows.push_back({p.marker,p.key,p.id,label,p.path,p.digest,p.follow,p.ranges,result});
    if(!p.held) direct.enabled.fetch_or(1u<<at);
}
bool direct_safe() {
    if(direct.data.empty() || kind(direct.data)!=Kind::dir) return false;
    for(const char *path:{IZ_LFS_RECORDS}) if(kind(path)!=Kind::missing) return false;
    return true;
}
bool change_choice(int i) {
    if(!direct_index(i) || !direct_safe()) return false;
    const auto &selected=direct.rows[i];
    unsigned state=direct.enabled.load();
    const bool turn_on=!(state&(1u<<i));
    // Revalidate the identity and the group's previous selection on disk.
    // A changed file never inherits consent from its previous contents.
    incomplete=false;
    entries=range_count=read_bytes=0;
    patches.clear();modules.clear();
    direct_variants(direct.data);
    if(incomplete) return false;
    const auto found=std::find_if(patches.begin(),patches.end(),[&](const Patch &p){return
        p.marker==selected.marker && p.path==selected.file && p.valid && p.held==turn_on;});
    if(found==patches.end()) return false;
    for(const auto &p:patches) {
        if(p.held || p.id!=selected.id) continue;
        if(p.key==selected.key) {
            bool known=false;
            for(size_t j=0;j<direct.rows.size();++j)
                if(direct.rows[j].marker==p.marker && (state&(1u<<j))) known=true;
            if(!known) return false;
        } else if(turn_on && overlaps(p.ranges,selected.spans)) return false;
    }
    if(!switch_variant(direct.data,*found)) return false;
    VariantMap saved;
    if(!variant_markers(direct.data+DirectFlags,saved) ||
       (turn_on ? saved[selected.key]!=selected.marker : saved.count(selected.key)!=0)) return false;
    for(size_t j=0;j<direct.rows.size();++j)
        if(direct.rows[j].key==selected.key) state&=~(1u<<j);
    direct.enabled=turn_on?state|(1u<<i):state;
    return true;
}
}
void iz_ips_begin(const char *data) {
    clear_direct(data);
    direct.loading=!direct.data.empty() && kind(direct.data+"/direct_patches")==Kind::dir;
}
int iz_ips_count(void) {return (int)direct.rows.size();}
const char *iz_ips_name(int i) {return direct_index(i)?direct.rows[i].label.c_str():"";}
const char *iz_ips_build(int i) {return direct_index(i)?direct.rows[i].id.c_str():"";}
bool iz_ips_on(int i) {return direct_index(i) && (direct.enabled.load() & (1u<<i));}
IzIpsResult iz_ips_result(int i) {
    if(!direct_index(i)) return IZ_IPS_UNKNOWN;
    if(direct.loading && !direct.rows[i].follow.empty() && !iz_ips_on(i)) return IZ_IPS_WAITING;
    return direct.rows[i].result;
}
bool iz_ips_applied(int i) {
    const auto result=iz_ips_result(i);
    return result==IZ_IPS_APPLIED || result==IZ_IPS_MATCHED;
}
bool iz_ips_busy(int i) {return i>=0 && direct.request==i;}
bool iz_ips_failed(int i) {return i>=0 && direct.failed==i;}
unsigned iz_ips_revision(void) {return direct.version.load();}
bool iz_ips_request(int i) {
    int empty=-1;
    if(!direct_index(i) || !direct.rows[i].follow.empty() || !direct.request.compare_exchange_strong(empty,i)) return false;
    ++direct.version;
    return true;
}
int iz_ips_flush(void) {
    const int i=direct.request.load();
    if(i<0) return 0;
    const bool ok=change_choice(i);
    direct.failed=ok?-1:i;
    direct.request=-1;
    ++direct.version;
    return ok?1:-1;
}

#include "direct_report.inc"

#ifndef IZ_IPS_ENGINE
namespace {
std::vector<string> link_options;
}
const char *iz_ips_linked(int i) { return direct_index(i) ? direct.rows[i].follow.c_str() : ""; }
const char *iz_ips_pack(unsigned i) { return i<link_options.size() ? link_options[i].c_str() : ""; }

int iz_ips_packs(void) {
    link_options.clear();
    if (!direct_safe()) return -1;
    const auto dir = direct.data + "/mods";
    entries=0;
    incomplete=false;
    list_directory(dir,[&](const string &name) {
        if (name.size()>70 || kind(dir+"/"+name)!=Kind::dir) return;
        if (link_options.size()>=1024) { incomplete=true; return; }
        link_options.push_back(name);
    });
    if (incomplete) { link_options.clear(); return -1; }
    std::sort(link_options.begin(),link_options.end());
    return (int)link_options.size();
}

// Consent still belongs to the exact variant. One rename adds the RomFS
// condition without editing another profile or enabling an imported patch.
bool iz_ips_follow(int i, const char *name) {
    if (!name || !direct_index(i) || !direct_safe() || direct.request.load()!=-1) return false;
    const auto &row = direct.rows[i];
    const string pack(name);
    const auto flags = direct.data + DirectFlags;
    const auto previous = row.marker + (row.follow.empty() ? "" : "."+row.follow);
    VariantMap markers;
    incomplete=false; entries=range_count=read_bytes=0;
    if (!variant_markers(flags,markers) || markers[row.key]!=previous) return false;
    if (pack.empty()) return !row.follow.empty() && !rmdir((flags+"/"+previous).c_str());
    if (pack.size()>70 || !component(pack) || kind(direct.data+"/mods")!=Kind::dir ||
        kind(direct.data+"/mods/"+pack)!=Kind::dir ||
        std::find(link_options.begin(),link_options.end(),pack)==link_options.end()) return false;
    patches.clear(); modules.clear();
    direct_variants(direct.data);
    if (incomplete || std::none_of(patches.begin(),patches.end(),[&](const Patch &p) {
            return p.valid && p.marker==row.marker && p.path==row.file && p.follow==row.follow;
        })) return false;
    const auto next = row.marker+"."+pack;
    return previous==next || (card_spelling(flags,next) && move_new(flags+"/"+previous,flags+"/"+next));
}

int iz_ips_library(const char *data) {
    clear_direct(data);
    if(direct.data.empty() || kind(direct.data)!=Kind::dir) return -1;
    incomplete=unknown_nso=false;
    entries=range_count=read_bytes=0;
    patches.clear();modules.clear();
    direct_variants(direct.data);
    if(incomplete) return -1;
    std::sort(patches.begin(),patches.end(),[](auto &a,auto &b){return a.name<b.name;});
    for(const auto &p:patches) add_choice(p);
    if (!direct.rows.empty()) read_direct_report();
    return patches.size()==direct.rows.size() ? 0 : 1;
}
#endif

#ifndef IZ_IPS_ENGINE
#include "ipswitch.inc"
// The file picker accepts standalone patch files. A copy is always
// imported disabled. Never move an author's file or overwrite an older mod.
namespace {
struct IpsSource {string name; bool folder;};
std::vector<IpsSource> ips_sources;
bool sd_directory(const string &path) {
    if(path=="sdmc:/") return true;
    if(path.compare(0,6,"sdmc:/") || path.size()>700 || path.back()=='/') return false;
    size_t i=6;
    do {
        size_t first=i==6?6:i+1;
        i=path.find('/',first);
        if(!component(path.substr(first,i-first))) return false;
        if(kind(path.substr(0,i))!=Kind::dir) return false;
    } while(i!=string::npos);
    return true;
}
}
const char *iz_ips_source(int i,bool *dir) {
    if(i<0 || (size_t)i>=ips_sources.size()) return nullptr;
    if(dir) *dir=ips_sources[i].folder;
    return ips_sources[i].name.c_str();
}
int iz_ips_list(const char *folder) {
    ips_sources.clear();
    if(!folder || !sd_directory(folder)) return -1;
    const string base=folder;
    incomplete=false; entries=0;
    list_directory(base,[&](const string &name) {
        if(!component(name)) return;
        const auto path=base+(base.back()=='/'?"":"/")+name;
        const auto type=kind(path);
        if(type!=Kind::dir && (type!=Kind::file || (!ends(fold(name),".ips") && !ends(fold(name),".ips32") && !ends(fold(name),".pchtxt")))) return;
        if(ips_sources.size()>=1024) {incomplete=true;return;}
        ips_sources.push_back({name,type==Kind::dir});
    });
    if(incomplete) { ips_sources.clear();return -1; }
    std::sort(ips_sources.begin(),ips_sources.end(),[](auto &a,auto &b){
        return a.folder!=b.folder?a.folder:fold(a.name)<fold(b.name);
    });
    return (int)ips_sources.size();
}

bool iz_ips_import(const char *data,const char *path,char *msg,unsigned room) {
    const auto report=[&](const char *why,bool success=false){
        if(msg && room) std::snprintf(msg,room,"%s",why);
        return success;
    };
    if(!data || !path || direct.data!=data || !direct_safe())
        return report("Finish recovery and check the SD card before importing.");
    const string source=path;
    size_t sep=source.rfind('/');
    if(sep==string::npos || sep<5) return report("Select an IPS file on the SD card.");
    const string parent=source.substr(0,sep==5?6:sep);
    string name=source.substr(sep+1);
    string id;
    const bool text=ends(fold(name),".pchtxt");
    if(!sd_directory(parent) || !component(name) || (!text && !file_build_id(fold(name),id)))
        return report("Use the original hex Build ID filename ending in .ips or .ips32.");
    if(direct.rows.size()>=IZ_IPS_LIMIT) return report("This game already has 32 Direct patches.");
    Patch file{};file.scope=Scope::direct;file.path=source;
    read_bytes=0; std::vector<unsigned char> bytes;
    if(text) {
        unsigned line=0;
        if(!convert_ipswitch(source,name,bytes,line) || !file_build_id(name,id)) {
            if(msg && room) std::snprintf(msg,room,line?"Unsupported IPSwitch syntax or no active records at line %u.":"Unreadable IPSwitch file or over 512 KiB.",line);
            return false;
        }
        file.digest=fingerprint(bytes);
        if(!records(file,bytes)) return report("Converted patch failed validation.");
    } else if(!read_patch(file,&bytes)) return report("The IPS file is incomplete or invalid.");
    if(file.ranges.empty() || file.digest.empty())
        return report("The IPS file is incomplete or invalid.");
    for(const auto &row:direct.rows)
        if(row.id==id && row.digest==file.digest) return report("This patch is already in the list.");
    string label=parent.substr(parent.rfind('/')+1);
    if(fold(label)=="exefs" && parent.size()>11) {
        const auto pack=parent.substr(0,parent.rfind('/'));label=pack.substr(pack.rfind('/')+1);
    }
    if(!component(label) || fold(label)=="downloads" || fold(label)=="ips" || fold(label)=="exefs_patches")
        label="Imported "+file.digest.substr(0,8);
    if (text && (fold(label)=="exefs" || label.find("Imported ")==0))
        label=source.substr(sep+1,source.size()-sep-8);
    if (!component(label)) label="Imported "+file.digest.substr(0,8);
    const string base=direct.data+"/direct_patches";
    if(!ensure(base)) return report("Could not open the Direct patch folder.");
    if(kind(base+"/"+label)!=Kind::missing || !card_spelling(base,label))
        label=label.substr(0,160)+" "+file.digest.substr(0,8);
    const string target=base+"/"+label, temp=base+"/.import-"+file.digest.substr(0,16);
    const auto group=variant_group(target,label);
    VariantMap markers;
    incomplete=false;entries=0;
    if(!component(label) || target.size()+name.size()+2>=768 ||
        kind(target)!=Kind::missing || !card_spelling(base,label) || group.empty() ||
        !variant_markers(direct.data+DirectFlags,markers))
        return report("The name is in use or the patch folder needs review.");
    const auto key=variant_hash(group+"/"+id);
    if(markers[key]==key+"."+variant_hash(label+"/"+name+"/"+file.digest))
        return report("An older selection exists for this file. Review the patch folder.");
    if(mkdir(temp.c_str(),0777)) return report("Cannot stage this import. Check free space and previous imports.");
    const string staged=temp+"/"+name;
    int fd=open(staged.c_str(),O_WRONLY|O_CREAT|O_EXCL,0666);
    bool ok=fd>=0;
    if(ok) {
        ok=write(fd,bytes.data(),bytes.size())==(ssize_t)bytes.size() && !fsync(fd);
        if(close(fd)) ok=false;
    }
    Patch check{};check.scope=Scope::direct;check.path=staged;
    if(!ok || !read_patch(check) || check.digest!=file.digest || !move_new(temp,target)) {
        if(fd>=0) unlink(staged.c_str());
        rmdir(temp.c_str());
        return report("Could not verify or store this patch. Original file kept.");
    }
    return report("Imported and left off. Choose a patch to enable it.",true);
}
#endif
