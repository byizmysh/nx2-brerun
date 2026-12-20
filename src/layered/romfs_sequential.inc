// SPDX-License-Identifier: GPL-2.0-or-later
// Independent input and output digests can share disk reads. The input digest
// always covers the full file in physical order, even when a mod hides it.
// Keep just the latest block. A file requested out of order can reread older
// bytes without including them twice in the input digest.
struct SourceImage : Image {
    string path;
    Digest digest;
    uint64_t start=0, end=0;
    std::unique_ptr<unsigned char[]> block;

    bool advance(Work &work) {
        if (end>=size || !work.running()) return false;
        if (!block) block.reset(new (std::nothrow) unsigned char[Block]);
        const size_t n=std::min<uint64_t>(Block,size-end);
        if (!block || !read(end,block.get(),n)) return work.fail("Could not read the entire source image.");
        digest.add(block.get(),n);
        start=end;
        end+=n;
        return true;
    }

    bool payload(Work &work,uint64_t offset,unsigned char *out,size_t bytes) {
        if (offset>size || bytes>size-offset) return false;
        while (bytes) {
            if (offset<start) {
                size_t n=std::min<uint64_t>(bytes,start-offset);
                if (!read(offset,out,n)) return false;
                offset+=n; out+=n; bytes-=n;
                continue;
            }
            if (offset>=end) {
                if (!advance(work)) return false;
                continue;
            }
            size_t n=std::min<uint64_t>(bytes,end-offset);
            std::memcpy(out,block.get()+(offset-start),n);
            offset+=n; out+=n; bytes-=n;
        }
        return true;
    }

    bool finish(Work &work,Digest &signature) {
        if (path.empty()) return true;
        while (end<size) if (!advance(work)) return false;
        block.reset();
        string value=digest.finish();
        if (value.empty()) return false;
        signature.field(path);
        signature.field(value);
        return true;
    }
};
