// SPDX-License-Identifier: GPL-2.0-or-later
// Use the game's existing Direct log. No file I/O from the overlay or a
// second settings file. The marker includes group, Build ID, name and SHA-256.
namespace {
constexpr char report_begin[] = "[ips] Direct v1\n";
constexpr char report_build[] = "[ips] Build ";
const char *report_status(IzIpsResult result) {
    switch (result) {
        case IZ_IPS_APPLIED: return "[ips] Applied: ";
        case IZ_IPS_MATCHED: return "[ips] Already matched: ";
        default: return "[ips] Off: ";
    }
}
string report_end(size_t builds, size_t files) {
    char line[64];
    std::snprintf(line, sizeof line, "[ips] Complete: %u builds, %u files\n",
                  (unsigned)builds, (unsigned)files);
    return line;
}
}

void iz_ips_report(void (*emit)(const char *, ...)) {
    if (!emit || !direct.loading || direct.builds.empty()) return;
    emit("%s", report_begin);
    for (const auto &id:direct.builds) emit("%s%s\n",report_build,id.c_str());
    for (const auto &row:direct.rows)
        emit("%s%s | %s\n",report_status(row.result),row.label.c_str(),row.marker.c_str());
    emit("%s",report_end(direct.builds.size(),direct.rows.size()).c_str());
}

#ifndef IZ_IPS_ENGINE
namespace {
// A partial batch, old aggregate-only log or replaced file provides no
// evidence. Never borrow a result from log.prev.txt.
void parse_direct_report(FILE *file) {
    std::vector<string> builds;
    std::map<string,IzIpsResult> results;
    bool started=false;
    char buf[512];
    for (size_t left=128*1024; left>=sizeof buf && std::fgets(buf,sizeof buf,file);) {
        const string line=buf;
        if (line.empty() || line.back()!='\n') return;
        left-=line.size();
        if (line.compare(0,6,"[ips] ")) continue;
        if (!started) {
            if (line!=report_begin) return;
            started=true;
        } else if (line.compare(0,sizeof report_build-1,report_build)==0) {
            if (builds.size()>=32 || line.size()!=sizeof report_build+64) return;
            const auto id=line.substr(sizeof report_build-1,64);
            if (id.find_first_not_of("0123456789abcdef")!=string::npos) return;
            builds.push_back(id);
        } else if (!builds.empty() && line==report_end(builds.size(),results.size())) {
            for (auto &row:direct.rows) {
                const auto found=results.find(row.marker);
                if (std::find(builds.begin(),builds.end(),row.id)==builds.end())
                    row.result=IZ_IPS_WRONG_BUILD;
                else if (found!=results.end()) row.result=found->second;
            }
            return;
        } else {
            const auto sep=line.rfind(" | ");
            if (sep==string::npos || line.size()!=sep+3+129+1 || results.size()>=IZ_IPS_LIMIT) return;
            IzIpsResult status=IZ_IPS_UNKNOWN;
            for (const auto kind:{IZ_IPS_APPLIED,IZ_IPS_MATCHED,IZ_IPS_OFF})
                if (line.find(report_status(kind))==0) status=kind;
            if (status==IZ_IPS_UNKNOWN || !results.emplace(line.substr(sep+3,129),status).second) return;
        }
    }
}
void read_direct_report() {
    const string path=direct.data+"/log.txt";
    if (kind(path)!=Kind::file) return;
    if (FILE *file=std::fopen(path.c_str(),"rb")) {
        parse_direct_report(file);
        std::fclose(file);
    }
}
}
#endif
