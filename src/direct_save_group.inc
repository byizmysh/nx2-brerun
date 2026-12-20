// SPDX-License-Identifier: GPL-2.0-only
// Direct exposes the profile and device saves on the same SD filesystem.
// A grouped flush is therefore one real flush of that filesystem. We never
// issue a group commit against the host game's system storage.
enum { BR_GROUP_BASE=0x42524700u, BR_GROUPS=8, BR_MEMBERS=16, BR_SAVE_INVALID=0x2ee202 };
typedef struct {
    unsigned used, count;
    u32 mounts[BR_MEMBERS];
} BrSaveGroup;
static BrSaveGroup br_groups[BR_GROUPS];
static unsigned br_group_guard;

static int br_local_mount(u32 id) {
    if (!id) return 0;
    for (unsigned i=0;i<SAVE_OBJECTS;i++) {
        const u64 e=__atomic_load_n(&save_objects[i],__ATOMIC_RELAXED);
        if ((u32)e==id) {
#ifdef BR_SWITCH1_SAVE
            return 1;
#else
            return (e>>32)==SdSaveFilesystem;
#endif
        }
    }
    if (id<LENT_OBJECT || id-LENT_OBJECT>=LENT) return 0;
    const unsigned k=id-LENT_OBJECT;
    if (!br_save_lock(&lent_lock)) return 0;
#ifdef BR_SWITCH1_SAVE
    int local=lent[k].real && lent[k].fs==1 && !lent[k].ro && !lent[k].root;
#else
    int local=lent[k].real && lent[k].fs==SdSaveFilesystem && !lent[k].title;
#endif
    br_save_unlock(&lent_lock);
    return local;
}

// Returns 1 to run the ordinary single-mount Commit below, 0 to pass an
// unrelated request through, or 3 if a local operation has already completed.
static int br_group_request(u8 *m,u8 *d,u32 kind,u32 object,u32 cmd) {
    const int open=kind==1 && cmd==1200;
    const int managed=object>=BR_GROUP_BASE && object-BR_GROUP_BASE<BR_GROUPS;
    if (!open && !managed) return 0;
    u32 status=BR_SAVE_INVALID, result=0, flush=0;
    if (br_save_lock(&br_group_guard)) {
        const u32 words=rd32(m+4)&1023;
        const int shape=d==m+16 && !(rd32(m)>>16) && !(rd32(m+4)&0x80003c00u) &&
            words<=62 && words>=10 && (rd32(d)>>16)==16;
        if (open && !managed && shape && d[1]==0 && BR_SAVE_READY()) {
            for (unsigned i=0;i<BR_GROUPS;i++) {
                if (br_groups[i].used) continue;
                br_groups[i]=(BrSaveGroup){.used=1};
                status=0;
                result=BR_GROUP_BASE+i;
                break;
            }
        } else if (managed) {
            BrSaveGroup *g=br_groups+(object-BR_GROUP_BASE);
            if (kind==2) {
                *g=(BrSaveGroup){0};
                status=0;
            } else if (g->used && shape && kind==1) {
                if (cmd==1 && d[1]==1 && words>=11) {
                    const u32 id=rd32(d+32);
                    if (br_local_mount(id)) {
                        unsigned i=0;
                        while (i<g->count && g->mounts[i]!=id) ++i;
                        if (i<g->count) status=0;
                        else if (g->count<BR_MEMBERS) { g->mounts[g->count++]=id; status=0; }
                    }
                } else if (cmd==2 && !d[1] && g->count) {
                    unsigned i=0;
                    while (i<g->count && br_local_mount(g->mounts[i])) ++i;
                    if (i==g->count) flush=g->mounts[0];
                }
            }
        }
        br_save_unlock(&br_group_guard);
    }
    if (flush) {
        wr32(d+4,flush);
        wr32(d+24,10); // Commit selected SD mount. The caller receives the actual result.
        return 1;
    }
    answer(m,status,NULL,0,result);
    return 3;
}
#undef BR_SAVE_READY
