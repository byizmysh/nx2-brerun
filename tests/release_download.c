// Exercise the real metadata reader, transfer sink and SD publication code without contacting a server.
#include "../src/release_download.c"
#include <assert.h>
#include <stdarg.h>

void br_release_check(void *arg) { (void)arg; assert(false); }
CURLcode __wrap_curl_easy_getinfo(CURL *c,CURLINFO what,...) {
    (void)c;
    assert(what==CURLINFO_RESPONSE_CODE);
    va_list ap;
    va_start(ap,what);
    *va_arg(ap,long *)=200;
    va_end(ap);
    return CURLE_OK;
}
static const char *fault;
static bool mode(const char *s) { return !strcmp(fault,s); }
static const char *fake_download(BrReleaseRequest *r,FILE *f) {
    FILE *src=fopen("input.nro","rb");
    assert(src);
    Response s={.file=f,.r=r,.limit=(size_t)r->offer.bytes};
    assert(digest_begin(&s.digest));
    char buf[1343];
    size_t n;
    assert(receive(buf,2,SIZE_MAX,&s)==0);
    while ((n=fread(buf,1,sizeof buf,src))) {
        if (mode("cancel")) atomic_store(&r->cancel,true);
        if (mode("short")) break;
        if (mode("damage")) buf[0]^=1;
        if (!receive(buf,1,n,&s)) break;
    }
    assert(!fclose(src));
    if (mode("oversize")) assert(!receive(buf,1,1,&s));
    unsigned char sha[32];
    assert(digest_end(&s.digest,sha));
    if (mode("offline") || mode("oversize")) return "Download interrupted";
    // Deliberately omit the transfer hash check here to prove the SD check is independent.
    return NULL;
}
int main(int argc,char **argv) {
    assert(argc==3);
    fault=argv[1];
    assert(cdn("https://release-assets.githubusercontent.com/file?data=1") &&
           cdn("https://objects.githubusercontent.com/download"));
    const char *bad[]={NULL,"http://objects.githubusercontent.com/f","https://objects.githubusercontent.com@bad.invalid/x",
        "https://objects.githubusercontent.com.invalid/s","https://user@objects.githubusercontent.com/x",
        "https://github.com/x","https://objects.githubusercontent.com/foo#bar","https://objects.githubusercontent.com/a\tb"};
    for (size_t i=0;i<sizeof bad/sizeof *bad;i++) assert(!cdn(bad[i]));
    char data[65536];
    FILE *f=fopen("release.json","rb");
    assert(f);
    size_t n=fread(data,1,sizeof data,f);
    assert(!fclose(f));
    BrReleaseRequest r={.task=atoi(argv[2])?BR_PREVIEW:BR_QUERY};
    assert(br_release_metadata(&r,data,API_LIMIT+1));
    const char *err=br_release_metadata(&r,data,n);
    if (mode("invalid")) {assert(err && !r.offer.bytes); return 0;}
    assert(!err);
    if (mode("old")) {assert(!r.offer.bytes && r.tag[0]);return 0;}
    if (r.task==BR_PREVIEW) assert(!strcmp(r.tag,"1.1-102"));
    assert(r.offer.bytes && !strcmp(r.offer.version,r.tag));
    if (mode("parse")) return 0;
    r.task=BR_FETCH;
    err=br_update_remote(&r,fake_download);
    bool ok=mode("ok");
    assert(ok==!err && ok==(atomic_load(&r.phase)==BR_COMMITTED));
}
