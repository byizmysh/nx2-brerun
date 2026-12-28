// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdbool.h>

#define BR_LIGHT_TRACE "[direct] Resolved SDK calls bound at load. Optional NVN object tracing off."
// Scope a temporary retry to the same title folder, main build and host.
// Never infer a fault from an interrupted log, a missing save or a low budget.
static inline bool br_direct_retry(FILE *f,const char *build,uint64_t host,bool data_abort) {
    if (!host || !f || !build || fseek(f,0,SEEK_END)) return false;
    size_t len=strnlen(build,65);
    if (len<16 || len>64 || strspn(build,"0123456789ABCDEF")!=len) return false;
    long size=ftell(f);
    if (size<=0 || size>512*1024 || fseek(f,0,SEEK_SET)) return false;
    bool main_seen=false,host_seen=false,present=false,light=false;
    char line[544];
    while (fgets(line,sizeof line,f)) {
        if (!strchr(line,'\n')) return false;
        if (!strncmp(line,"[game] main: ",13)) {
            const char *id=strstr(line,", build ");
            if (main_seen || !id || strncmp(id+8,build,len) || id[8+len]!=')') return false;
            main_seen=true;
        } else if (!strncmp(line,"[movie] host=",13)) {
            char expected[40];
            snprintf(expected,sizeof expected,"[movie] host=%llx\n",(unsigned long long)host);
            if (host_seen || strcmp(line,expected)) return false;
            host_seen=true;
        } else if (!strcmp(line,BR_LIGHT_TRACE "\n")) light=true;
        else if (!strcmp(line,"[direct] first frame submission returned\n")) present=true;
        else if (!strcmp(line,"[media] state=read-error\n") || !strncmp(line,"[abort]",7)) return false;
    }
    return !ferror(f) && ftell(f)==size && main_seen && host_seen && present && (data_abort || light);
}

// Direct uses only the public error code in a report header. Reject partial
// fields and malformed lengths, even when the service returns a short buffer.
static inline bool br_direct_code(const uint8_t *head,size_t got,size_t capacity,char code[32]) {
    if (!head || !code || got>capacity) return false;
    for (size_t at=0;at+19<=got;++at) {
        if (memcmp(head+at,"ErrorCode",9) || head[at+9]!=0xa9 ||
            memcmp(head+at+10,"2168-",5)) continue;
        unsigned i=15;
        while (i<19 && head[at+i]>='0' && head[at+i]<='9') ++i;
        if (i!=19) continue;
        memcpy(code,head+at+10,9);
        code[9]=0;
        return true;
    }
    return false;
}

// Accept only explicitly tagged, unsigned MessagePack values. Reports do
// not always expose a PC. Never infer it from the last logged function.
static inline uint64_t br_direct_pc(const uint8_t *data,size_t n) {
    static const char *const names[]={"ProgramCounter","ExceptionProgramCounter","PC"};
    for (size_t i=0;i<n;++i) {
        if ((data[i]&0xe0)!=0xa0) continue;
        size_t k=data[i]&31;
        if (n-i<k+10 || data[i+1+k]!=0xcf) continue;
        for (unsigned j=0;j<sizeof names/sizeof names[0];++j) {
            if (k!=strlen(names[j]) || memcmp(data+i+1,names[j],k)) continue;
            uint64_t pc=0;
            for (unsigned b=0;b<8;++b) pc=(pc<<8)|data[i+k+2+b];
            if (pc && !(pc&3) && pc<(UINT64_C(1)<<39)) return pc;
        }
    }
    return 0;
}
