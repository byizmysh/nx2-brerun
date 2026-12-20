"""Use BreRun's game-local IPS selector in both Direct engines."""
def attach_ips(root, runtime, builder, change):
    (runtime/'direct_ips.h').write_bytes((root/'src/direct_ips.h').read_bytes())
    # One shared parser and opt-in marker format. Unused library/LayeredFS
    # entry points are discarded by the engine's section garbage collection.
    change(builder, '    elf = f\'{work}/nx2-game.elf\'', """
    shared = """+repr(str(root/'src/layered'))+"""
    for module in ('patch_catalog', 'modsets'):
        obj_file = f'{obj}/br_{module}.o'
        build.run([build.GCC, '-c', '-O2', '-std=gnu++20', '-ffunction-sections', '-fdata-sections',
                   '-fno-exceptions', '-fno-rtti', *build.ARCH, *cflags, '-DIZ_IPS_ENGINE', '-D__SWITCH__',
                   f'{shared}/{module}.cpp', '-o', obj_file])
        objs.append(obj_file)
    elf = f'{work}/nx2-game.elf'""")
    change(builder, '*objs, *ldflags,', "*objs, '-lstdc++', *ldflags,")
    game=runtime/'game.c'
    change(game, '#include "ips.h"', '''#include "direct_ips.h"
extern int iz_direct_patch_module(const char *,const unsigned char *,unsigned char *,size_t);
static char br_ips_root[96];
#include "ips.h"''')
    change(game, '    char patches_dir[96] = "";', '''    char patches_dir[96] = "";
    snprintf(br_ips_root,sizeof br_ips_root,"sdmc:%s",home);
    iz_ips_begin(br_ips_root);''')
    # Only game NSOs are eligible. The compatibility modules have a NULL directory.
    change(game,'patches_dir[0] ? patches_dir : NULL','patches_dir')
    change(game,'    if (patches_dir && bid_hex[0]) {','''    if (patches_dir && bid_hex[0]) {
        const int chosen=iz_direct_patch_module(br_ips_root,build_id,img,image_size);
        if (chosen<0 || (chosen && *patches_dir)) {
            nx2_log("[patch] Conflicting Direct or legacy patches. Review Content > IPS patches.\\n");
            nx2_big_free(block);
            return -1;
        }
        if(chosen) nx2_log("[patch] %s: %u Direct IPS patches applied\\n",name,(u64)chosen);
    }
    if (patches_dir && *patches_dir && bid_hex[0]) {''')
    change(game,'    if (patches_dir[0]) nx2_patches_look(patches_dir);','''    if (iz_ips_count() && !*patches_dir) {
        nx2_patch_count=iz_ips_count();
        for(int i=0;i<nx2_patch_count;i++) {
            Nx2Patch *p=nx2_patches+i;
            snprintf(p->folder,sizeof p->folder,"%s",iz_ips_name(i));
            p->want=p->on=iz_ips_on(i);
            p->applied=iz_ips_applied(i);
        }
    } else if (*patches_dir) { iz_ips_begin(NULL); nx2_patches_look(patches_dir); }
    iz_ips_report(nx2_log);''')
    # Keep the separate original folder working when it is the only selection.
    change(runtime/'log.c', '        if (!q) nx2_patches_step(),', '''        extern int iz_ips_flush(void);
        if (!crash_now && iz_ips_flush()) {
            for(int i=0;i<iz_ips_count();++i) {
                Nx2Patch *p=nx2_patches+i;
                p->on=p->want=iz_ips_on(i);
                p->failed=iz_ips_failed(i);
            }
        }
        if (!q) nx2_patches_step(),''')
    log=runtime/'log.c'
    log.write_text('#include "direct_ips.h"\n'+log.read_text())
    watch=runtime/'nvnwatch.c'
    change(watch,'static void patch_chosen(Nx2Patch *p) {','''#include "direct_ips.h"
static void patch_chosen(Nx2Patch *p) {
    if (iz_ips_count()) {
        int i=(int)(p-nx2_patches);
        const int wanted=!iz_ips_on(i);
        if(iz_ips_request(i)) { p->want=wanted; p->failed=0; }
        return;
    }''')
