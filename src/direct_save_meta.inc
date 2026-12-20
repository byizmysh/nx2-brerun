// SPDX-License-Identifier: GPL-2.0-only
// Only the title running in Direct owns these in-memory flags. Account and
// device save metadata are never read from, or written into, a host title.
typedef struct {
    AccountUid user;
    u32 flags;
    u8 type;
} BrSaveFlags;
static BrSaveFlags br_slot_flags[9];
static unsigned br_flags_guard;
extern u32 br_direct_sizes(const FsSaveDataAttribute *,s64 *,s64 *);

static u32 br_slot_update(const FsSaveDataAttribute *a, u32 *value, u32 mask) {
    if (!br_save_lock(&br_flags_guard)) return BR_SAVE_INVALID;
    const unsigned first=a->save_data_type==FsSaveDataType_Device ? 0 : 1;
    const unsigned last=first ? 9 : 1;
    unsigned empty=last;
    for (unsigned i=first;i<last;i++) {
        BrSaveFlags *row=br_slot_flags+i;
        if (!row->type) { if (empty==last) empty=i; continue; }
        if (!first || !memcmp(&row->user,&a->uid,sizeof a->uid)) {
            row->flags=(row->flags&~mask)|(*value&mask);
            *value=row->flags;
            br_save_unlock(&br_flags_guard);
            return 0;
        }
    }
    u32 rc=0;
    if (!mask) *value=0;
    else if (empty==last) rc=BR_SAVE_INVALID;
    else br_slot_flags[empty]=(BrSaveFlags){.user=a->uid,.type=a->save_data_type,.flags=*value&mask};
    br_save_unlock(&br_flags_guard);
    return rc;
}

// Reject stale, partial, aliasing and unmapped buffers. A request can only
// transfer a single fixed-size extra-data structure per descriptor.
static u8 *br_save_view(const u8 *desc, const u8 *request, int write) {
    u32 hi=rd32(desc+8);
    u64 address=rd32(desc+4)|((u64)(hi>>28)<<32)|((u64)((hi>>2)&7)<<36);
    if (((hi>>24)&15) || rd32(desc)!=sizeof(FsSaveDataExtraData) || !address ||
        (address<(u64)request+256 && address+sizeof(FsSaveDataExtraData)>(u64)request)) return NULL;
    if (!br_slot_memory(address,sizeof(FsSaveDataExtraData),write)) return NULL;
    return (u8 *)address;
}

static u32 br_slot_extra(const u8 *m, const u8 *d, u32 command) {
    const u32 h=rd32(m), desc=rd32(m+4);
    unsigned sends=command==70 ? 2 : command==71;
    unsigned receives=command!=70;
    if ((h>>16)!=((sends<<4)|(receives<<8)) || (desc&0x3c00)) return BR_SAVE_INVALID;
    size_t off=8;
    if (desc>>31) {
        const u32 special=rd32(m+8);
        if (special>1) return BR_SAVE_INVALID;
        off+=4+8*special;
    }
    const size_t base=off+12*(sends+receives), at=(base+15)&~(size_t)15;
    const size_t end=base+(desc&1023)*4;
    if (d!=m+at || end>256 || end<at+40+sizeof(FsSaveDataAttribute) || d[1] ||
        rd32(d)>>16 < 24+sizeof(FsSaveDataAttribute) || (rd32(d)>>16)>end-at-16) return BR_SAVE_INVALID;
    FsSaveDataExtraData data={0};
    memcpy(&data.attr,d+40,sizeof data.attr);
    u64 app=data.attr.application_id, current=BR_SAVE_TITLE();
    if (!current || (app && app!=~1ull && (app&~0xfffull)!=(current&~0xfffull)) ||
        data.attr.system_save_data_id ||
        (data.attr.save_data_type!=FsSaveDataType_Account && data.attr.save_data_type!=FsSaveDataType_Device))
        return 0x7d402;
    data.attr.application_id=current;
    data.owner_id=current;
    u8 *value=br_save_view(m+off,m,command==69);
    u8 *other=sends ? br_save_view(m+off+12,m,command==71) : NULL;
    if (!value || (sends && !other)) return BR_SAVE_INVALID;
    if (command==70) {
        const size_t at=offsetof(FsSaveDataExtraData,flags);
        u32 flags=rd32(value+at);
        return br_slot_update(&data.attr,&flags,rd32(other+at));
    }
    u32 rc=br_direct_sizes(&data.attr,&data.data_size,&data.journal_size);
    if (!rc) rc=br_slot_update(&data.attr,&data.flags,0);
    if (rc) return rc;
    if (command==71)
        for (size_t j=0;j<sizeof data;j++) ((u8 *)&data)[j]&=value[j];
    memcpy(command==71 ? other : value,&data,sizeof data);
    return 0;
}
#undef BR_SAVE_TITLE
