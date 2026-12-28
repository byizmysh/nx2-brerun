"""Switch 1 Direct: keep the SDK's original calls on a data-abort retry."""

def install_fault_retry(runtime, media, change):
    (runtime/'br_fault.h').write_text(f'#include "{media}/direct_fault.h"\n')
    # The program can be stopped by the system before the crash writer runs.
    # Use the existing read-only report lookup before rotating the log.
    change(runtime/'erpt.c', '#include "nx2.h"', '#include "nx2.h"\n#include "br_fault.h"')
    change(runtime/'erpt.c', '''                for (u32 at = 0; at + 24 < got; at++) {
                    if (memcmp(head + at, "ErrorCode", 9) || (head[at + 9] & 0xE0) != 0xA0) continue;
                    const u32 len = head[at + 9] & 31;
                    char code[32] = {0};
                    memcpy(code, head + at + 10, len < 31 ? len : 31);
                    if (strncmp(code, "2168-", 5)) break;''',
           '''                char code[32] = {0};
                if (br_direct_code(head,got,sizeof head,code)) {''')
    change(runtime/'erpt.c','                    found = 1;\n                    break;',
           '                    found = 1;')
    change(runtime/'game.c','        br_graphics_main_id(bid_hex);',
           '''        br_graphics_main_id(bid_hex);
        extern char br_fault_build[65];
        memcpy(br_fault_build,bid_hex,strlen(bid_hex)+1);''')
    change(runtime/'log.c','void nx2_log_start(void) {',r'''#include "br_fault.h"
char br_fault_build[65];
int br_light_calls;
void nx2_log_start(void) {
    br_light_calls=0;''')
    change(runtime/'log.c','        if (fault > 0) {',r'''        extern int nx2_compat;
        extern int br_recent_abort;
        if (nx2_compat && began>0 && ended>=began && (fault==0 || (fault>0 && br_recent_abort))) {
            u64 program=0;
            if (R_SUCCEEDED(svcGetInfo(&program,InfoType_ProgramId,CUR_PROCESS_HANDLE,0))) {
                FILE *prior=fopen(NX2_F("log.txt"),"rb");
                if (prior) {
                    const int reduced=br_direct_retry(prior,br_fault_build,program,fault>0);
                    if (!fclose(prior)) br_light_calls=reduced;
                }
            }
        }
        if (fault > 0) {''')
    change(runtime/'main.c','            nx2_noplt = noplt != NULL;',r'''            extern int br_light_calls;
            if (br_detail_on || nx2_debug) br_light_calls=0;
            nx2_noplt = noplt != NULL || br_light_calls;
            if (br_light_calls) nx2_log(BR_LIGHT_TRACE "\n");''')
    change(runtime/'main.c','#include "nx2.h"', '#include "nx2.h"\n#include "br_fault.h"')
    # Keep the selected player bindings and required memory-pool tracking.
    # Unresolved functions still go through the loader's normal lazy lookup.
    change(runtime/'loader.c', '''    if (plt_count >= PLT_MAX || nx2_noplt || !strcmp(m->name, "sdk")) return (u64)target;
    extern int nx2_compat;
    if (nx2_compat) target = br_player_binding(name, target);''',
           '''    if (!strcmp(m->name, "sdk")) return (u64)target;
    extern int nx2_compat, br_light_calls;
    if (nx2_compat && br_light_calls) return (u64)br_player_binding(name,target);
    if (plt_count >= PLT_MAX || nx2_noplt) return (u64)target;
    if (nx2_compat) target = br_player_binding(name, target);''')
    change(runtime/'nvnwatch.c','    if (!p || !(queue || window || made)) return p;',
           '''    if (!p || !(queue || window || made)) return p;
    extern int br_light_calls;
    if (br_light_calls && made && strncmp(name,"nvnMemoryPool",13)) return p;''')
    # Narrower than the general crash report window. Do not use another
    # program's later report to infer this launch's retry.
    change(runtime/'erpt.c', 'int nx2_erpt_last(char *to, size_t size, s64 from, s64 to_time) {',
           '''int br_recent_abort;
int nx2_erpt_last(char *to, size_t size, s64 from, s64 to_time) {
    br_recent_abort=0;''')
    change(runtime/'erpt.c','                    found = 1;', '''                    if (!strcmp(code,"2168-0002") && from>0 && to_time>=from &&
                        when>=from && (when<=to_time || when-to_time<=15)) {
                        br_recent_abort=1;
                        uint64_t pc=br_direct_pc(head,got);
                        if (pc) snprintf(to,size,"error %s: %s. PC 0x%llx",code,what,(unsigned long long)pc);
                    }
                    found = 1;''')
    change(runtime/'erpt.c','static u8 head[0x400];','static u8 head[0x4000];')
