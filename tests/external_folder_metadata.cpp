// SPDX-License-Identifier: GPL-2.0-or-later
#include "layered/bridge.h"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

static const uint64_t tid = UINT64_C(0x0100000000010000);
static const uint64_t tid2 = UINT64_C(0x0400000000010000);
static void write_file(const char* path, const void* src, size_t size) {
    FILE* file = std::fopen(path, "wb");
    assert(file && std::fwrite(src, 1, size, file) == size && !std::fclose(file));
}
static void info(const char* text) { write_file("cache/info.txt", text, std::strlen(text)); }
static void direct(const char* text) { write_file("cache/direct.txt", text, std::strlen(text)); }
static void le(uint8_t* dst, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) dst[i] = static_cast<uint8_t>(value >> (8*i));
}
static void npdm(uint64_t title, unsigned flags, unsigned offset = 128) {
    uint8_t bytes[152]{};
    std::memcpy(bytes, "META", 4);
    bytes[12] = flags;
    le(bytes + 0x70, offset, 4);
    le(bytes + 0x74, 24, 4);
    std::memcpy(bytes+128,"ACI0",4);
    le(bytes+144,title,8);
    write_file("cache/exefs/main.npdm",bytes,sizeof bytes);
}

// Exercise the remote reader using the same game fixture with no image file.
static int options_list(void*, const char* path, IzExternalVisit visit, void* context) {
    assert(!std::strcmp(path,"/"));
    for (const auto& entry : std::filesystem::directory_iterator("cache")) {
        bool dir=entry.is_directory();
        if (!visit(entry.path().filename().string().c_str(), dir, dir ? 0 : entry.file_size(), context)) break;
    }
    return 0;
}
static int options_read(void*, const char* path, uint64_t expected, uint64_t offset, void* out, size_t count) {
    assert(!std::strcmp(path,"/exefs/main.npdm") || !std::strcmp(path,"/info.txt") || !std::strcmp(path,"/direct.txt"));
    std::string local=std::string("cache")+path;
    if (!std::filesystem::exists(local)) return ENOENT;
    if (std::filesystem::file_size(local)!=expected) return ESTALE;
    FILE* file=std::fopen(local.c_str(),"rb");
    assert(file && !std::fseek(file,static_cast<long>(offset),SEEK_SET));
    bool ok=std::fread(out,1,count,file)==count;
    assert(!std::fclose(file));
    return ok ? 0 : EIO;
}

int main() {
    namespace fs = std::filesystem;
    fs::create_directories("cache/exefs");
    write_file("cache/exefs/main", "program", 7);
    IzExternalGame game{};
    game.title = tid;
    game.kind = 1;
    game.npdm_bytes = 152;
    game.image_bytes = 8192;
    game.parts = 2;
    IzLayeredMetadata metadata;
    strcpy(game.folder,"/");
    IzExternalSource device{.list=options_list,.read=options_read};
    IzExternalOptions options{};
    auto read_options=[&]{ return iz_layered_external_options_metadata(&device,&game,&options); };
    auto read = [&]{ return iz_layered_external_folder("cache", &game, &metadata); };
    assert(!read() && read_options()==ENOENT);
    npdm(tid,1);
    assert(!read_options() && options.kind==1 && options.aspace==-1);
    assert(read() && metadata.title == tid && metadata.kind == 1 && metadata.bytes == 8192 && metadata.romfs_parts == 2);
    assert(!iz_layered_folder("cache",&metadata));
    info("title_id=0100000000010000\nkind=3\ntitle=An Edition\nversion=1.2\nsave=12\njournal=34\nromfs_size=8192\nborrow_romfs=0\n");
    assert(read() && metadata.kind == 3 && !std::strcmp(metadata.name,"An Edition") && metadata.save==12 && metadata.journal==34);
    assert(!read_options() && options.kind==3 && !std::strcmp(options.name,"An Edition"));
    direct("0100000000010000 3 An Edition\n");
    assert(read());
    direct("0100000000010000 1 Wrong build\n"); assert(!read() && read_options()==EBADMSG);
    direct("0100000000020000 3 Wrong game\n"); assert(!read());
    direct("0100000000010000 8888888888888888888888 Unreadable\n"); assert(!read());
    fs::remove("cache/direct.txt");
    for (const char* bad : {"borrow_romfs=1\n","borrow_romfs=yes\n","romfs_size=81\n","romfs_size=8192x\n",
        "romfs_size=8192\nromfs_size=8192\n","kind=2\n","title_id=0\n","title_id=0100000000020000\n",
        "save=-1\n","journal=18446744073709551615\n"}) {
        info(bad); assert(!read());
    }
    fs::remove("cache/info.txt");
    npdm(tid2,1); assert(!read() && read_options()==ESTALE);
    npdm(tid,1,UINT32_MAX); assert(!read());
    npdm(tid,0); assert(!read());
    game.kind=4;
    npdm(tid,6); assert(!read_options() && options.kind==4 && options.aspace==3); assert(read() && metadata.kind==4 && metadata.aspace==3);
    info("kind=4\naspace=2\n"); assert(!read() && read_options()==EBADMSG);
    info(std::string(65537, 'x').c_str()); assert(read_options()==EBADMSG);
    fs::remove("cache/info.txt");
    direct("0100000000010000 4 Game\nflags 1\n"); assert(!read());
    fs::remove("cache/direct.txt");
    std::vector<uint8_t> nacp(0x4000);
    le(nacp.data()+0x3080,65536,8); le(nacp.data()+0x3088,1024,8);
    write_file("cache/control.nacp",nacp.data(),nacp.size());
    assert(read() && metadata.save==65536 && metadata.journal==1024);
    write_file("cache/control.nacp",nacp.data(),300); assert(!read());
    fs::remove("cache/control.nacp");
    game.title=tid2; game.kind=2; npdm(tid2,1);
    assert(read() && metadata.kind==2);
    game.npdm_bytes++; assert(!read());
    std::puts("External metadata matched cached NPDM, platform, image, process bits and NACP without a local RomFS.");
}
