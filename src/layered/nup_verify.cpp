// SPDX-License-Identifier: GPL-2.0-or-later
#include "nup_data.hpp"
#include "../display_text.h"
#include <cstdio>
extern "C" {
#include "../nup_check.h"
}

namespace {
struct Reader {
    const NupSource& source;
    bool ReadAt(uint64_t at, void *to, std::size_t n) {
        return source.read(source.user,at,to,n);
    }
};
struct Entry {
    uint64_t size, at, kept;
    const unsigned char *digest;
    unsigned codec;
};
struct Progress {
    BrImageCheck& report;
    uint64_t checked, total;
    uint32_t file, count;
    bool Write(const unsigned char *, std::size_t n) {
        if (n > total - checked) return false;
        checked += n;
        if (report.progress) report.progress(report.context,checked,total,file,count);
        return true;
    }
};
}

extern "C" const char *br_verify_nup_data(const Nup *nup, BrImageCheck *report) {
    auto cancelled = [report] { return report->cancelled && report->cancelled(report->context); };
    Progress output{*report,0,0,0,nup->file_count};
    for (uint32_t i=0;i<nup->file_count;++i) {
        if (cancelled()) return "File check cancelled.";
        NupFile file{};
        if (!nup_file(nup,i,&file) || file.size > UINT64_MAX - output.total)
            return "Invalid NUP file sizes.";
        output.total += file.size;
    }
    Reader reader{nup->source};
    BrNupBuffers buffers;
    for (uint32_t i=0;i<nup->file_count;++i) {
        if (cancelled()) return "File check cancelled.";
        NupFile file{};
        if (!nup_file(nup,i,&file)) return "Invalid NUP file record.";
        output.file = i + 1;
        output.Write(nullptr,0);
        char name[88];
        br_display_copy_n(name,sizeof name,file.name,file.name_size);
        for (char *p=name;*p;++p) if ((unsigned char)*p<32 || *p==127) *p=' ';
        const Entry payload{file.size,file.offset,file.stored,file.hash,file.codec};
        std::string error;
        if (!br_copy_nup_entry(reader,payload,output,error,name,buffers,cancelled)) {
            if (cancelled()) return "File check cancelled.";
            std::snprintf(report->detail,sizeof report->detail,
                "File %u of %u  ·  Offset %llu\n%s\nNo data was written.",i+1,nup->file_count,
                (unsigned long long)file.offset,error.c_str());
            return "Content check failed. See the first affected file below.";
        }
    }
    if (cancelled()) return "File check cancelled.";
    if (output.checked!=output.total) return "The amount of data read does not match the NUP.";
    std::snprintf(report->detail,sizeof report->detail,
        "All %u files matched their SHA-256 values in the index.\n%llu bytes checked. No data was written.",
        nup->file_count,(unsigned long long)output.total);
    return nullptr;
}
