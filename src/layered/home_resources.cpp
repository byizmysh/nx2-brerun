// SPDX-License-Identifier: GPL-2.0-or-later
#include "home_resources.h"
#include "resource_io.hpp"
#include <algorithm>
#include <map>
#include <sys/statvfs.h>
#include <vector>
#ifdef __SWITCH__
extern "C" {
#include <switch/crypto/sha256.h>
}
#else
#include <openssl/evp.h>
#endif

namespace {
using namespace brerun_resources;
using std::string;
constexpr uint64_t Limit = INT64_MAX; // Filesystem offsets, not an archive-size quota.
struct Resource { string path, digest; uint64_t size; };
struct Plan { std::vector<Resource> files; uint64_t total = 0; };
struct Context { string state, target, source, pack; uint64_t id; char *msg; size_t room;
    bool fail(const char *s) const { if (msg && room) std::snprintf(msg,room,"%s",s); return false; }
};
enum class Intent { either, install, remove };
constexpr const char *changed_pack = "The HOME target or resource pack changed. Review it again.";
#ifdef IZ_HOME_TEST
extern "C" void iz_home_checkpoint(const char *);
void cut(const char *s) { iz_home_checkpoint(s); }
#else
void cut(const char *) {}
#endif
bool content(const string &path,const string *copy,string &digest,uint64_t &size) {
    if (kind(path) != Kind::file) return false;
    FILE *f = std::fopen(path.c_str(),"rb");
    if (!f) return false;
    const int dest = copy ? open(copy->c_str(),O_WRONLY|O_CREAT|O_EXCL,0666) : -1;
    bool ok = !copy || dest >= 0;
#ifdef __SWITCH__
    Sha256Context sha; sha256ContextCreate(&sha);
#else
    EVP_MD_CTX *sha = EVP_MD_CTX_new();
    if (!sha || EVP_DigestInit_ex(sha,EVP_sha256(),nullptr) != 1) ok=false;
#endif
    std::vector<unsigned char> bytes(64*1024); unsigned char hash[32];
    size = 0;
    for (size_t n; ok && (n=std::fread(bytes.data(),1,bytes.size(),f));) {
        if ((!size && code_signature(bytes.data(),n)) || n > Limit-size) { ok=false; break; }
        size += n;
        if (copy && !write_all(dest,bytes.data(),n)) { ok=false; break; }
#ifdef __SWITCH__
        sha256ContextUpdate(&sha,bytes.data(),n);
#else
        if (EVP_DigestUpdate(sha,bytes.data(),n) != 1) ok=false;
#endif
    }
    ok = ok && !std::ferror(f);
    std::fclose(f);
    if (dest >= 0) { if (ok && fsync(dest)) ok=false; if (close(dest)) ok=false; }
#ifdef __SWITCH__
    sha256ContextGetHash(&sha,hash);
#else
    unsigned n=0;
    if (ok && (EVP_DigestFinal_ex(sha,hash,&n)!=1 || n!=sizeof hash)) ok=false;
    EVP_MD_CTX_free(sha);
#endif
    if (ok) { digest.clear(); const char *digits="0123456789abcdef";
        for (auto v:hash) { digest += digits[v>>4]; digest += digits[v&15]; } }
    return ok;
}
bool matches(const string &path,const Resource &r) {
    string digest; uint64_t size;
    return content(path,nullptr,digest,size) && digest==r.digest && size==r.size;
}
bool tree(const Context &c,Plan &plan,const string &rel,unsigned depth,unsigned &nodes,std::set<string> &keys) {
    DIR *d=opendir((c.source+rel).c_str()); if (!d) return false;
    bool ok=true;
    for (;;) {
        errno=0; const dirent *entry=readdir(d);
        if (!entry) { ok=!errno; break; }
        const string n=entry->d_name;
        if (n=="." || n=="..") continue;
        const auto sub=rel+"/"+n, path=c.source+sub;
        if (!safe_path(sub.substr(1)) || depth>16 || ++nodes>4096 || c.target.size()+sub.size()>=0x300 ||
            !keys.insert(fold(sub)).second) { ok=false; break; }
        const auto k=kind(path);
        if (k==Kind::dir) { if (!tree(c,plan,sub,depth+1,nodes,keys)) { ok=false; break; } continue; }
        Resource r{sub.substr(1),{},0};
        if (k!=Kind::file || !content(path,nullptr,r.digest,r.size) || r.size>Limit-plan.total) { ok=false; break; }
        plan.total+=r.size; plan.files.push_back(std::move(r));
    }
    return !closedir(d) && ok;
}
string owner(const Context &c) { return "BreRun HOME resources 1\n"+hex(c.id)+"\n"+c.pack+"\n"; }
string encode(const Context &c,const Plan &p) {
    auto s=owner(c);
    for(const auto &r:p.files) s+=r.digest+" "+hex(r.size)+" "+r.path+"\n";
    return s;
}
bool read_plan(const Context &c,const string &file,Plan &p) {
    struct stat st{};
    if (lstat(file.c_str(),&st) || !S_ISREG(st.st_mode) || st.st_size<0 || st.st_size>2*1024*1024) return false;
    FILE *f=std::fopen(file.c_str(),"rb"); if (!f) return false;
    string s(static_cast<size_t>(st.st_size),'\0');
    bool ok=std::fread(s.data(),1,s.size(),f)==s.size() && std::fgetc(f)==EOF && !std::ferror(f);
    std::fclose(f);
    const auto head=owner(c); if (!ok || s.compare(0,head.size(),head)) return false;
    std::set<string> names;
    for (size_t i=head.size(); i<s.size();) {
        const auto end=s.find('\n',i);
        if (end==string::npos || end-i<=82 || p.files.size()>=4096) return false;
        Resource r{s.substr(i+82,end-i-82),s.substr(i,64),0};
        if (s[i+64]!=' ' || s[i+81]!=' ' || !parse_id(s.substr(i+65,16),r.size) || r.size>Limit-p.total ||
            r.digest.find_first_not_of("0123456789abcdef")!=string::npos || !safe_path(r.path) ||
            !names.insert(fold(r.path)).second) return false;
        p.total+=r.size; p.files.push_back(std::move(r)); i=end+1;
    }
    return !p.files.empty();
}
// All ancestors are real directories. The table stores only missing directories
// created for this operation. Existing folders are never owned by the pack.
bool parents(const string &root,const string &rel,bool create,std::set<string> *missing=nullptr) {
    for (size_t pos=0;;) {
        const auto path=root+(pos?"/"+rel.substr(0,pos):"");
        const auto slash=path.rfind('/');
        if(slash!=string::npos && !card_spelling(path.substr(0,slash),path.substr(slash+1))) return false;
        auto k=kind(path);
        if (k==Kind::missing && missing) missing->insert(pos?rel.substr(0,pos):".");
        if (k==Kind::missing && create) { if (!ensure(path)) return false; }
        else if (k!=Kind::dir && !(k==Kind::missing && missing)) return false;
        pos=rel.find('/',pos?pos+1:0);
        if(pos==string::npos) {
            const auto leaf=rel.rfind('/');
            if(!card_spelling(path,leaf==string::npos?rel:rel.substr(leaf+1))) return false;
            break;
        }
    }
    return true;
}
bool journals_clear() {
    for (const char *p:{"sdmc:/nx2-flow/.layered","sdmc:/nx2-flow/.layered.previous","sdmc:/nx2-flow/.brerun-file-return",
                        "sdmc:/nx2/.layered","sdmc:/nx2-relink/.layered"})
        if (kind(p)!=Kind::missing) return false;
    return true;
}
Kind data_directory(const char *data) {
    const string root(data);
    // An installation may have moved since its record was listed or reviewed.
    size_t offset=root.compare(0,6,"sdmc:/")==0?6:root.front()=='/'?1:0;
    for (;;) {
        const auto slash=root.find('/',offset);
        const Kind directory=kind(root.substr(0,slash));
        if (directory!=Kind::dir || slash==string::npos) return directory;
        offset=slash+1;
    }
}
bool current_revision(uint64_t title, const IzHomeRevision &revision) {
    return iz_home_confirmed_program()==revision.program && iz_home_version_matches(title,&revision);
}
bool context(const char *data,uint64_t title,const char *pack,uint64_t program,bool existing,Context &c) {
    if (!data || !*data || !pack || !component(pack) || std::strlen(pack)>=sizeof(IzHomePack::pack) || data_directory(data)!=Kind::dir)
        return c.fail("Choose a card-safe named pack belonging to this game.");
    if (!journals_clear()) return c.fail("Finish the pending LayeredFS donor recovery before changing HOME resources.");
    const uint64_t id=iz_home_confirmed_program();
    if (!id || (program && program!=id) || ((id ^ title) & UINT64_C(0x00fffffffffff000)) || !iz_home_installed(title,id))
        return c.fail("Launch this installed game from HOME, close it and reopen BreRun. Its confirmed kaiHEN Program ID and installed record are required.");
    c.id=id; c.pack=pack; c.target="sdmc:/kaihen/contents/"+hex(id)+"/romfs";
    c.source=string(data)+"/modsets/"+pack+"/romfs";
    const auto directory = [existing](const string &path) { return existing ? kind(path)==Kind::dir : ensure(path); };
    if (kind("sdmc:/kaihen")!=Kind::dir || !directory("sdmc:/kaihen/contents") ||
        !directory("sdmc:/kaihen/contents/"+hex(id))) return c.fail("Could not verify the installed game's contents folder.");
    const auto home=string(data)+"/home-resources", title_dir=home+"/"+hex(id);
    if (!directory(home) || !directory(title_dir)) return c.fail("Could not open the HOME resource records.");
    c.state=title_dir+"/"+pack;
    if (!existing && kind(c.state)==Kind::missing) {
        if (!ensure(c.state)) return c.fail("Could not create the HOME resource record.");
        cut("owner-directory");
    }
    if (kind(c.state)!=Kind::dir)
        return c.fail("The HOME resource record is foreign or unreadable.");
    const string expected = owner(c);
    if (read_text(c.state + "/owner") == expected) return true;
    if (existing) return c.fail("The HOME resource record is foreign or unreadable.");
    const OwnerMarker marker = resume_owner_marker(c.state, expected);
    return marker == OwnerMarker::complete || c.fail(marker == OwnerMarker::foreign
        ? "The HOME resource record is foreign or unreadable." : "Could not create the HOME resource record.");
}
bool cleanup_dirs(const Context &c) {
    const auto file=c.state+"/directories";
    if (kind(file)==Kind::missing) return true;
    if (kind(file)!=Kind::file) return false;
    FILE *f=std::fopen(file.c_str(),"rb"); if(!f) return false;
    char line[384]; std::vector<string> dirs;
    bool ok=true;
    while (std::fgets(line,sizeof line,f)) {
        const size_t n=std::strlen(line);
        if (!n || line[n-1]!='\n' || dirs.size()>4096) {ok=false;break;}
        line[n-1]=0;
        if(std::strcmp(line,".") && !safe_path(line)) {ok=false;break;}
        dirs.emplace_back(line);
    }
    ok=ok&&!std::ferror(f); std::fclose(f);
    if (!ok) return false;
    std::sort(dirs.begin(),dirs.end(),[](const auto &a,const auto &b){return a.size()>b.size();});
    for (const auto &d:dirs) {
        const auto path=d=="."?c.target:c.target+"/"+d;
        if (d!="." && !parents(c.target,d,false)) continue;
        if (rmdir(path.c_str()) && errno!=ENOENT && errno!=ENOTEMPTY && errno!=EEXIST) return false;
    }
    return !unlink(file.c_str());
}
bool recover(const Context &c) {
    const auto stage=c.state+"/stage", on=c.state+"/enabling", off=c.state+"/disabling", active=c.state+"/active";
    const bool enabling=kind(on)!=Kind::missing, disabling=kind(off)!=Kind::missing;
    if (enabling && disabling) return c.fail("The HOME resource journals disagree. Files were preserved.");
    if (enabling || disabling) {
        Plan p; const auto &record=enabling?on:off;
        if (kind(active)!=Kind::missing || !read_plan(c,record,p) || kind(stage)!=Kind::dir)
            return c.fail("The HOME resource journal is unreadable. Files were preserved.");
        for (const auto &r:p.files) {
            const auto temp=stage+"/"+r.path, live=c.target+"/"+r.path;
            if (!parents(stage,r.path,false)) return c.fail("A private staging directory changed.");
            const bool moved=enabling?kind(temp)==Kind::missing:kind(temp)==Kind::file;
            if (!moved) continue;
            const auto &from=enabling?live:temp,&to=enabling?temp:live;
            if (!parents(c.target,r.path,false) || !matches(from,r) || !move_new(from,to))
                return c.fail("A HOME resource changed during recovery. Both versions were preserved.");
        }
        if (disabling ? !move_new(off,active) : unlink(on.c_str())!=0)
            return c.fail("Could not finish the HOME resource rollback.");
    }
    if (!remove_owned(stage)) return c.fail("Could not clean the HOME resource staging folder.");
    if (kind(active)==Kind::missing && !cleanup_dirs(c)) return c.fail("Could not clean empty managed directories.");
    const auto tmp=c.state+"/plan.tmp";
    if (kind(tmp)!=Kind::missing && (kind(tmp)!=Kind::file || unlink(tmp.c_str()))) return c.fail("Could not clear the unfinished resource plan.");
    return true;
}
bool list(const Context &c,Plan &plan,bool &active,Intent intent) {
    const auto record=c.state+"/active";
    if (intent==Intent::remove && kind(record)!=Kind::file) return c.fail(changed_pack);
    if (!recover(c)) return false;
    active=kind(record)!=Kind::missing;
    if ((intent==Intent::remove && !active) || (intent==Intent::install && active)) return c.fail(changed_pack);
    if(active) {
        if(!read_plan(c,record,plan)) return c.fail("The active HOME resource manifest is unreadable.");
        return true;
    }
    const auto pack=c.source.substr(0,c.source.rfind('/'));
    const auto modsets=pack.substr(0,pack.rfind('/'));
    if (kind(modsets)!=Kind::dir || kind(pack)!=Kind::dir || kind(c.source)!=Kind::dir) return c.fail("This pack needs a romfs/ resource folder for use from HOME.");
    unsigned nodes=0; std::set<string> keys;
    if(!tree(c,plan,"",0,nodes,keys) || plan.files.empty())
        return c.fail("The pack has no usable resources or contains unsafe paths, code, links or excessive data.");
    for(const auto &r:plan.files) {
        std::set<string> absent;
        if(!parents(c.target,r.path,false,&absent) || kind(c.target+"/"+r.path)!=Kind::missing)
            return c.fail("Another mod owns one of these paths. Existing HOME resources were preserved.");
    }
    return true;
}
} // namespace
namespace {
uint64_t signature(const Plan &p) {
    std::vector<string> lines;
    for(const auto &r:p.files) lines.push_back(r.digest+" "+hex(r.size)+" "+r.path);
    std::sort(lines.begin(),lines.end());
    uint64_t value=UINT64_C(14695981039346656037);
    for(const auto &line:lines) for(unsigned char c:line) value=(value^c)*UINT64_C(1099511628211);
    return value;
}
bool make_live_parents(const Context &c,const string &relative,int journal) {
    std::set<string> missing;
    if (!parents(c.target,relative,false,&missing)) return false;
    for(size_t pos=0;;) {
        const auto rel=pos?relative.substr(0,pos):".";
        const auto path=pos?c.target+"/"+rel:c.target;
        const auto k=kind(path);
        if(k==Kind::missing) {
            if(mkdir(path.c_str(),0777)) return false;
            const auto line=rel+"\n";
            if(!write_all(journal,line.data(),line.size()) || fsync(journal)) return false;
        } else if(k!=Kind::dir) return false;
        pos=relative.find('/',pos?pos+1:0); if(pos==string::npos) break;
    }
    return true;
}
bool staging_space(const Context &c, const Plan &plan, bool active) {
    struct statvfs space{};
    if (statvfs(c.state.c_str(), &space) || !space.f_frsize || !space.f_bsize)
        return c.fail("Could not check the free space for this HOME change.");
    const uint64_t unit = std::max<uint64_t>(space.f_bsize, space.f_frsize);
    const auto clusters = [unit](uint64_t size) { return size / unit + (size % unit != 0); };
    std::set<string> directories;
    uint64_t required = 3, manifest_bytes = 0;
    for (const Resource &resource : plan.files) {
        for (size_t i = resource.path.find('/'); i != string::npos; i = resource.path.find('/', i+1))
            directories.insert(resource.path.substr(0, i));
        manifest_bytes += resource.path.size() + 84;
        if (!active) required += clusters(resource.size);
    }
    // Both the staged tree and the installed tree can gain directory entries.
    required += directories.size() * 2 + clusters(manifest_bytes);
    const uint64_t available = space.f_bavail / (unit / space.f_frsize);
    return available >= required || c.fail("The microSD lacks space for the staged HOME change and its recovery record.");
}
bool apply(const Context &c,const Plan &p,bool active) {
    const auto stage=c.state+"/stage", record=c.state+(active?"/disabling":"/enabling"), installed=c.state+"/active";
    if(mkdir(stage.c_str(),0777)) return c.fail("Could not reserve the resource staging folder.");
    for(const auto &r:p.files) {
        const auto temp=stage+"/"+r.path;
        if(!parents(stage,r.path,true)) return c.fail("Could not stage the resource directory layout.");
        if(active) {
            if(!parents(c.target,r.path,false) || !matches(c.target+"/"+r.path,r))
                return c.fail("A managed HOME file was changed or removed. Its current contents were preserved.");
        } else {
            string digest; uint64_t size=0;
            if(!parents(c.source,r.path,false) || !content(c.source+"/"+r.path,&temp,digest,size) ||
               digest!=r.digest || size!=r.size || !matches(temp,r))
                return c.fail("Could not stage and verify the HOME resources. Check free space and card access.");
        }
    }
    if(active) {
        if(!move_new(installed,record)) return c.fail("Could not begin the HOME removal.");
    } else {
        if(!create_text(c.state+"/plan.tmp",encode(c,p)) || !move_new(c.state+"/plan.tmp",record))
            return c.fail("Could not record the HOME installation.");
    }
    cut("pending");
    const int dirs=active?-1:open((c.state+"/directories").c_str(),O_WRONLY|O_CREAT|O_EXCL,0666);
    bool ok=active||dirs>=0;
    for(const auto &r:p.files) {
        if(!ok) break;
        const auto temp=stage+"/"+r.path, live=c.target+"/"+r.path;
        if(active) ok=parents(c.target,r.path,false) && matches(live,r) && move_new(live,temp);
        else ok=make_live_parents(c,r.path,dirs) && move_new(temp,live);
        if(ok) cut("file");
    }
    if(dirs>=0 && close(dirs)) ok=false;
    if(!ok || (active ? unlink(record.c_str())!=0 : !move_new(record,installed)))
        return c.fail("The HOME resource operation could not be committed.");
    cut("committed");
    return true;
}
}
uint64_t iz_home_confirmed_program(void) {
    const auto status=read_text("sdmc:/kaihen/layeredfs/status.txt");
    const string prefix="LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/";
    uint64_t id=0;
    if(status.compare(0,prefix.size(),prefix) || status.size()<prefix.size()+18 ||
        status.compare(prefix.size()+16,2,"/ ") || !parse_id(status.substr(prefix.size(),16),id) ||
        (id&0xfff) || ((id>>56)!=1 && (id>>56)!=4)) return 0;
    return id;
}
// HOME can still remove a managed pack after its source folder has been moved.
bool iz_home_visit_active_packs(const char *data, uint64_t program, void (*visit)(void *, const char *), void *context) {
    if (!data || !*data || !visit || (program & 0xfff) || ((program >> 56) != 1 && (program >> 56) != 4))
        return false;
    const auto data_kind = data_directory(data);
    if (data_kind == Kind::missing) return true;
    if (data_kind != Kind::dir) return false;
    const string home = string(data) + "/home-resources";
    const auto root_kind = kind(home);
    if (root_kind == Kind::missing) return true;
    if (root_kind != Kind::dir) return false;
    const string dir = home + "/" + hex(program);
    const auto title_kind = kind(dir);
    if (title_kind == Kind::missing) return true;
    if (title_kind != Kind::dir) return false;
    DIR *handle = opendir(dir.c_str());
    if (!handle) return false;
    Context c{}; c.id = program;
    std::set<string> names;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(handle);
        if (!entry) { ok = !errno; break; }
        c.pack = entry->d_name;
        if (!component(c.pack) || c.pack.size() >= sizeof(IzHomePack::pack)) continue;
        c.state = dir + "/" + c.pack;
        if (kind(c.state) != Kind::dir || read_text(c.state+"/owner") != owner(c)) continue;
        Plan plan;
        if (read_plan(c, c.state+"/active", plan)) names.insert(c.pack);
    }
    if (closedir(handle) || !ok) return false;
    for (const string &name : names) visit(context, name.c_str());
    return true;
}
bool iz_home_resource_review(const IzHomePackRow *row,uint64_t title,const IzHomeRevision *revision,
                             IzHomePack *out,char *error,size_t room) {
    Context c{}; c.msg=error; c.room=room;
    if (!row || !row->data || !out || std::strlen(row->data)>=sizeof out->data) return c.fail(changed_pack);
    if (revision && !current_revision(title,*revision))
        return c.fail("Open this edition from HOME, close it and refresh the installed revisions. The selected revision and reported Program ID must both match.");
    const Intent intent = revision ? (row->active ? Intent::remove : Intent::install) : Intent::either;
    if (!context(row->data,title,row->name,revision?revision->program:0,intent==Intent::remove,c)) return false;
    Plan p; bool active=false;
    if(!list(c,p,active,intent) || !staging_space(c,p,active)) return false;
    *out={}; out->application=title; out->program=c.id; out->bytes=p.total; out->files=static_cast<unsigned>(p.files.size());
    out->catalog=signature(p); out->enabled=active;
    if (revision) { out->revision=*revision; out->version_bound=true; }
    std::strcpy(out->data,row->data);
    std::strcpy(out->pack,row->name);
    return true;
}
bool iz_home_resource_change(const char *data,uint64_t title,const IzHomePack *review,char *error,size_t room) {
    Context c{}; c.msg=error; c.room=room;
    if (!review || !data || std::strcmp(data,review->data) || title!=review->application) return c.fail(changed_pack);
    if (review->version_bound && !current_revision(title,review->revision))
        return c.fail("The installed revision changed or could not be verified. Select it again.");
    if (!context(data,title,review->pack,review->program,true,c)) return false;
    Plan p; bool active=false;
    if(!list(c,p,active,review->enabled?Intent::remove:Intent::install) || !staging_space(c,p,active)) return false;
    if(review->bytes!=p.total || review->files!=p.files.size() || review->catalog!=signature(p)) return c.fail(changed_pack);
    if (review->version_bound && !current_revision(title,review->revision))
        return c.fail("The installed revision changed or could not be verified. Select it again.");
    const bool ok=apply(c,p,active);
    return recover(c) && ok;
}
bool iz_home_recover_game(const char *data,uint64_t title,char *error,size_t room) {
    Context c{}; c.msg=error; c.room=room;
    if (!data || !*data || !title) return true;
    const auto data_kind = data_directory(data);
    if (data_kind == Kind::missing) return true;
    if (data_kind != Kind::dir) return c.fail("Could not verify the HOME resource record directory.");
    const auto home=string(data)+"/home-resources";
    if (kind(home)==Kind::missing) return true;
    if (kind(home)!=Kind::dir) return c.fail("Could not verify the HOME resource record directory.");
    for(uint64_t family:{UINT64_C(0x0100000000000000),UINT64_C(0x0400000000000000)}) {
        c.id=family|(title&UINT64_C(0x00fffffffffff000)); const auto folder=home+"/"+hex(c.id);
        if(kind(folder)==Kind::missing) continue;
        if(kind(folder)!=Kind::dir) return c.fail("Invalid HOME title record directory.");
        DIR *d=opendir(folder.c_str()); if(!d) return c.fail("Could not inspect previous HOME resource operations.");
        bool ok=true; unsigned pending=0;
        for(;;) {
            errno=0; const dirent *entry=readdir(d);
            if(!entry) {ok=!errno;break;}
            c.pack=entry->d_name;
            if(!component(c.pack) || c.pack.size()>=sizeof(IzHomePack::pack)) continue;
            c.state=folder+"/"+c.pack;
            if(kind(c.state)!=Kind::dir || read_text(c.state+"/owner")!=owner(c)) continue;
            const bool unfinished=kind(c.state+"/stage")!=Kind::missing || kind(c.state+"/enabling")!=Kind::missing ||
                kind(c.state+"/disabling")!=Kind::missing || kind(c.state+"/plan.tmp")!=Kind::missing ||
                (kind(c.state+"/directories")!=Kind::missing && kind(c.state+"/active")==Kind::missing);
            if(!unfinished) continue;
            // Bound actual recovery work regardless of how many packs were reviewed.
            if(++pending>128) {ok=false;break;}
            c.target="sdmc:/kaihen/contents/"+hex(c.id)+"/romfs";
            if(!journals_clear() || !iz_home_installed(title,c.id) || kind("sdmc:/kaihen")!=Kind::dir ||
                kind("sdmc:/kaihen/contents")!=Kind::dir || kind("sdmc:/kaihen/contents/"+hex(c.id))!=Kind::dir ||
                !recover(c)) {ok=false;break;}
        }
        if(closedir(d) || !ok) {
            if(error && room && *error) return false;
            return c.fail("Could not finish a previous HOME resource operation. Check the installed game and card.");
        }
    }
    return true;
}
