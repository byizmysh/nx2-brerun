#include <cassert>
#include <cstdio>
#include <cstring>
#include <openssl/sha.h>
extern "C" {
#include "nup_check.h"
#include "nup_parts.h"
}

struct Check {
    FILE *f;
    const char *mode;
    uint64_t checked,total;
    unsigned file, count;
};
struct Split { NupParts list; Check *check; };
static bool part_read(void *parts,unsigned index,uint64_t at,void *out,size_t bytes) {
    auto &list=static_cast<Split*>(parts)->list;
    assert(index<list.count);
    at+=index ? list.ends[index-1] : 0;
    assert(at+bytes<=list.ends[index]);
    auto *ctx=static_cast<Split*>(parts)->check;
    auto &s=*static_cast<Check*>(ctx);
    if (!std::strcmp(s.mode,"verify-read-error") && s.checked >= (1u<<20)) return false;
    return !fseek(s.f,(long)at,SEEK_SET) && fread(out,1,bytes,s.f)==bytes;
}
static bool good_hash(const void *p,size_t n,const unsigned char *expected) {
    unsigned char hash[32];
    return SHA256(static_cast<const unsigned char*>(p),n,hash) && !memcmp(hash,expected,32);
}
static bool cancelled(void *ctx) {
    auto &s=*static_cast<Check*>(ctx);
    return !std::strcmp(s.mode,"verify-stop") && s.checked >= (1u<<20);
}
static void progress(void *ctx,uint64_t bytes,uint64_t total,uint32_t file,uint32_t count) {
    auto &s=*static_cast<Check*>(ctx);
    assert(bytes>=s.checked && bytes<=total && file && file>=s.file && file<=count);
    assert(!s.count || (s.count==count && s.total==total));
    s.checked=bytes;s.total=total;s.file=file;s.count=count;
}
int check_full_nup(const char *path,const char *mode) {
    Check ctx{std::fopen(path,"rb"),mode,0,0,0,0};
    assert(ctx.f && !std::fseek(ctx.f,0,SEEK_END));
    Split split{{},&ctx};
    split.list.user=&split;
    split.list.read=part_read;
    const auto size=static_cast<uint64_t>(std::ftell(ctx.f));
    assert(nup_parts_append(&split.list,145) && nup_parts_append(&split.list,size/2-145) &&
           nup_parts_append(&split.list,size-size/2));
    NupSource src{nup_parts_read,good_hash,&split.list,nup_parts_size(&split.list)};
    const char *why=nullptr;
    BrImageCheck check{};
    check.parts=split.list.count;check.cancelled=cancelled;check.context=&ctx;check.progress=progress;
    assert(nup_inspect_game(src,0,&check,&why) && !ctx.checked && !why);
    assert(std::strstr(check.text,"not fully decompressed") && std::strstr(check.text,"Parts  3"));
    check.verify=br_verify_nup_data;
    const bool success=nup_inspect_game(src,0,&check,&why);
    assert(success==(!std::strcmp(mode,"verify-every-file")));
    if (success) {
        assert(!why && ctx.checked==ctx.total && ctx.total>0 && ctx.file==ctx.count);
        assert(std::strstr(check.text,"matched their SHA-256"));
    } else if (!std::strcmp(mode,"verify-stop")) {
        assert(why && std::strstr(why,"cancelled") && ctx.checked<ctx.total);
    } else {
        assert(why && std::strstr(check.text,"File 2 of 2") && !std::strstr(check.text,"All 2 files matched"));
        if (!std::strcmp(mode,"verify-bad-sum")) assert(std::strstr(check.text,"doesn't match"));
        if (!std::strcmp(mode,"verify-read-error")) assert(std::strstr(check.text,"can't be read"));
    }
    assert(!std::fclose(ctx.f));
    return 0;
}
