// SPDX-License-Identifier: GPL-2.0-only
#include "art_download.h"
#include "library_cards.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *bytes; size_t used, limit; bool oversized; BrArtRequest *request; } Buffer;

static size_t append_data(char *src,size_t stride,size_t count,void *user) {
    Buffer *b=user;
    if (!stride || atomic_load(&b->request->cancel)) return 0;
    if (count>(b->limit-b->used)/stride) { b->oversized=true; return 0; }
    size_t n=stride*count;
    memcpy(b->bytes+b->used,src,n);
    b->used+=n;
    return n;
}

static int progress(void *context,curl_off_t down,curl_off_t now,curl_off_t up,curl_off_t sent) {
    (void)down; (void)now; (void)up; (void)sent;
    return atomic_load(&((BrArtRequest*)context)->cancel);
}

static long get(CURL *curl, Buffer *b,const char *url,size_t limit) {
    if (atomic_load(&b->request->cancel)) return 0;
    b->used=0; b->limit=limit; b->oversized=false;
    long status=0;
    if (curl_easy_setopt(curl,CURLOPT_URL,url)!=CURLE_OK ||
        curl_easy_setopt(curl,CURLOPT_MAXFILESIZE_LARGE,(curl_off_t)limit)!=CURLE_OK) return 0;
    CURLcode rc=curl_easy_perform(curl);
    if (rc==CURLE_FILESIZE_EXCEEDED || b->oversized) return -1;
    if (rc!=CURLE_OK || curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) return 0;
    return status;
}

static bool configure(CURL *curl, Buffer *b) {
    return curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,append_data)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_WRITEDATA,b)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,5L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_TIMEOUT,14L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_USERAGENT,"NX2-BreRun/1.1")==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_XFERINFOFUNCTION,progress)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_XFERINFODATA,b->request)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_NOPROGRESS,0L)==CURLE_OK;
}

#include "cover_fetch.inc"

static void local(BrArtRequest *r,Buffer *b) {
    const char *ext[]={"jpg","png"};
    r->status="No local JPEG or PNG found in cards.";
    for (unsigned i=0;i<2;i++) {
        char path[544];
        snprintf(path,sizeof path,"%s/%016llX.%s",r->dir,(unsigned long long)r->id,ext[i]);
        FILE *f=fopen(path,"rb");
        if (!f) continue;
        size_t n=fread(b->bytes,1,COVER_BYTES_LIMIT+1,f);
        bool ok=n && n<=COVER_BYTES_LIMIT && feof(f) && !ferror(f);
        if (fclose(f)) ok=false;
        if (ok && !atomic_load(&r->cancel)) r->result=br_card_import(r->dir,b->bytes,n);
        r->status=r->result ? "Cover saved." : "Check the image (1 MiB max) and free space.";
        if (r->result) return;
    }
}

#include "art_batch.inc"

void br_art_download(void *request) {
    BrArtRequest *r=request;
    Buffer b={.request=r, .bytes=malloc(2*COVER_BYTES_LIMIT)};
    r->status="Not enough memory to read this cover.";
    if (b.bytes && !atomic_load(&r->cancel)) {
        if (r->local) local(r,&b);
        else if (curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
            CURL *curl=curl_easy_init();
            if (curl && r->batch) art_batch(r,&b,curl);
            else if (curl) fetch(r,&b,curl);
            else r->status="Could not open HTTPS.";
            curl_easy_cleanup(curl);
            curl_global_cleanup();
        } else r->status="Cannot start HTTPS.";
    }
    free(b.bytes);
    atomic_store(&r->finished,true);
}

#include "release_check.h"

static int release_progress(void *arg,curl_off_t down,curl_off_t received,curl_off_t up,curl_off_t sent) {
    (void)down; (void)received; (void)up; (void)sent;
    return atomic_load(&((BrReleaseRequest *)arg)->cancel);
}

// A single, user-initiated HEAD request. No library details or identifiers.
void br_release_check(void *arg) {
    BrReleaseRequest *r=arg;
    r->failure="Could not reach GitHub. Check Wi-Fi and the clock.";
    if (!atomic_load(&r->cancel) && curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
        CURL *c=curl_easy_init();
        if (c) {
            if (curl_easy_setopt(c,CURLOPT_URL,BR_RELEASE_ROOT "latest")==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOBODY,1L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_USERAGENT,"NX2-BreRun/1.1")==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,5L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_TIMEOUT,10L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,release_progress)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_XFERINFODATA,r)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L)==CURLE_OK &&
                !atomic_load(&r->cancel) && curl_easy_perform(c)==CURLE_OK) {
                long code=0;
                char *url=NULL;
                r->failure="GitHub returned no recognized release tag.";
                if (curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code)==CURLE_OK &&
                    curl_easy_getinfo(c,CURLINFO_REDIRECT_URL,&url)==CURLE_OK &&
                    br_release_tag(r->tag,code,url)) r->failure=NULL;
                else if (code==403 || code==429) r->failure="GitHub request limit reached. Try later.";
            }
            curl_easy_cleanup(c);
        }
        curl_global_cleanup();
    }
    atomic_store(&r->finished,true);
}
