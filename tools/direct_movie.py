"""Bind only the Direct loader's native VP9 retry and the libounce hardware decoder."""
def stage_movie(runtime, builder, media, change):
    # The ordinary libc heap is ~33 MiB. libounce's 1080p VP9 work allocation
    # alone is 80 MiB. Redirect only decoder.o's two allocator imports to a
    # bounded loan from Direct's render reserve. No SDK installation is edited.
    change(builder, "    objs = []", """    objs = []
    import subprocess
    archive = build.DKP + '/libounce/lib/libounce.a'
    tools = build.DKP + '/devkitA64/bin/aarch64-none-elf-'
    video = work + '/br_hardware_video.o'
    with open(video, 'wb') as f:
        subprocess.run([tools+'ar','p',archive,'decoder.o'],stdout=f,check=True)
    symbols = subprocess.check_output([tools+'nm',video],text=True)
    if not all(name in symbols for name in (' T videoDecoderCreate',' U aligned_alloc',' U free')):
        raise RuntimeError('Check the libounce video allocator interface')
    build.run([tools+'objcopy','--redefine-sym','aligned_alloc=br_video_alloc',
               '--redefine-sym','free=br_video_free',video])
    objs.append(video)""")
    change(runtime/'gl2.c', 'void *nx2_override(const char *name) {',
           f'#include "{media}/direct_movie.inc"\n'
           'void *nx2_override(const char *name) {\n'
           '    extern int nx2_compat;\n'
           '    if (nx2_compat) {\n'
           '        void *decoder = br_movie_binding(name);\n'
           '        if (decoder) return decoder;\n'
           '    }')
    change(runtime/'gl2.c', 'if (!strncmp(name, "_ZN5movie11DecoderImpl", 22))',
           'if (!nx2_compat && !strncmp(name, "_ZN5movie11DecoderImpl", 22))')
    change(runtime/'game.c','    nx2_ips_format_build_id(build_id, bid_hex);',
           '''    nx2_ips_format_build_id(build_id, bid_hex);
    extern void br_movie_build(const char *);
    if (!strcmp(name, "main")) br_movie_build(bid_hex);''')
    change(runtime/'log.c','    remove(NX2_F("log.prev.txt"));',
           '''    extern int nx2_compat;
    extern void br_movie_previous(const char *);
    if (nx2_compat) br_movie_previous(NX2_F("log.txt"));
    remove(NX2_F("log.prev.txt"));''')
    change(runtime/'nvnwatch.c', 'static int ov_top_first;',
           f'#include "{media}/direct_movie_texture.inc"\nstatic int ov_top_first;')
    # Observe the real decoder reply without changing it or consuming a frame.
    marker = "    u32 result = a ? rd32(a + 8) : (!q && type >= 16 ? short_result(m) : 0), got = rc ? 0 : answer_handle(m);"
    change(runtime/'svc.c', marker, marker + '''
    if (nx2_compat && !rc && type == 229 && result == 0xfa66f && starts(module, "compat")) {
        extern void br_movie_output_error(void);
        br_movie_output_error();
    }''')
