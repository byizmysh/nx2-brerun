"""Bind current-title SD metadata and grouped flushes in both Direct engines."""
from pathlib import Path


def add_slot_saves(runtime, switch1):
    root = Path(__file__).resolve().parents[1] / 'src'
    for name in ('direct_save_group.inc', 'direct_save_meta.inc'):
        (runtime/name).write_bytes((root/name).read_bytes())
    path = runtime/'rom.c'
    text = path.read_text()
    start = text.index('int nx2_save_before(u8 *m,')
    preamble,body = text[:start],text[start:]
    macros = ('''#define BR_SWITCH1_SAVE 1
#define BR_SAVE_TITLE current_game_title_id
#define BR_SAVE_READY nx2_has_sd_save_fs
''' if switch1 else '''#define BR_SAVE_TITLE() iz_game_title_id
#define BR_SAVE_READY iz_has_sd_cache_storage
''')
    preamble += macros + '''#include "device_quota.h"
#include "direct_save_group.inc"
static int br_slot_memory(u64 at,size_t size,int write) {
    MemoryInfo info;
    u32 page;
    if (R_FAILED(svcQueryMemory(&info,&page,at)) || at<info.addr ||
        size>info.size || at-info.addr>info.size-size) return 0;
    return (info.perm & (write ? Perm_W : Perm_R))!=0;
}
#include "direct_save_meta.inc"
'''
    line = '    const u32 cmd = has_cmd ? rd32(d + 24) : ~0u;'
    if body.count(line)!=1 or body.count('    if (mine < 0) {')!=1:
        raise ValueError('Check the current Direct storage dispatcher')
    body = body.replace(line, '''    u32 cmd = has_cmd ? rd32(d + 24) : ~0u;
    int group=br_group_request(m,d,kind,object,cmd);
    if (group==3) return 3;
    if (group==1) { object=rd32(d+4); cmd=10; }''')
    body = body.replace('    const u32 kind = d[0], object = rd32(d + 4);',
                        '    const u32 kind = d[0]; u32 object = rd32(d + 4);',1)
    body = body.replace('    if (mine < 0) {','''    if (mine < 0) {
        if (group==1) { answer(m,BR_SAVE_INVALID,NULL,0,0); return 3; }
        if (kind==1 && has_cmd && (cmd==69 || cmd==70 || cmd==71)) {
            const u32 rc=br_slot_extra(m,d,cmd);
            answer(m,rc,NULL,0,0);
            return 3;
        }''')
    path.write_text(preamble+body)
    path=runtime/'gl2.c'
    account = ('nx2_get_save_data_size(data,journal,&a->uid,NULL)' if switch1 else
               'iz_sd_size(data,journal,&a->uid)')
    path.write_text(path.read_text()+'''
u32 br_direct_sizes(const FsSaveDataAttribute *a,s64 *data,s64 *journal) {
    if (a->save_data_type==FsSaveDataType_Device) return br_device_size(data,journal);
    return '''+account+''';
}
''')
