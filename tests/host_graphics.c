#include "host_graphics.h"
#include <assert.h>

int main(int argc, char **argv) {
    char s[96],build[65]={0};
    assert(br_graphics_mib(64ULL<<20)==64 && br_graphics_mib(0)==0 && !br_graphics_mib(UINT64_MAX));
    BrGraphicsHistory h={0};
    char msg[]="[nx2] memory for graphics in this program: the game was made for 192 MB\n"
               "[nvn] 2 frames; memory for graphics: 89 of 256 MB in use\n"
               "[nvn] bad; memory for graphics: 1123 of 128 MB in use\n"
               "[movie] VP9 failure remote limit=65536 used=62976 free=2560 KiB\n"
               "[media] state=released\n[nvn] incomplete; memory for graphics: 111 of 256 MB in use";
    assert(br_graphics_sample(msg,&h,build)==1);
    assert(h.requested==192 && h.observed==89 && !h.stalled_limit);
    assert(strstr(br_graphics_hint(h,128,s),"requests 192 MiB"));
    assert(!br_graphics_hint(h,192,s) && !br_graphics_hint(h,0,s));
    if (argc>1) {
        h=br_graphics_history(argv[1]);
        printf("previous use %u MiB, failed limit %u MiB\n",h.observed,h.stalled_limit);
        assert(h.observed==88 && h.stalled_limit==64);
        assert(strstr(br_graphics_hint(h,64,s),"used 88 MiB") && !br_graphics_hint(h,128,s));
    }
}
