"""Bind only the Direct loader's hardware video and confirmed-failure VP9 retry."""
def stage_movie(runtime, builder, media, change):
    (runtime/'br_vp9.c').write_text(f'#include "{media}/direct_vp9.c"\n')
    # Match the target FFmpeg ABI and keep unrelated decoders out of the NRO.
    change(builder, '    objs = []', """    objs = []
    port = build.DKP + '/portlibs/switch'
    cflags += ['-idirafter',port+'/include']
    ldflags = ['-L'+port+'/lib',
               '-Wl,--wrap=avcodec_find_decoder,--wrap=av_codec_iterate,--wrap=avcodec_find_encoder',
               '-lavcodec','-lswresample','-lavutil','-lm',*ldflags]""")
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
    steps = ('gsvInitialize nvInitialize gsvOpenSync viddecInitialize viddecMakeImagePreference '
             'viddecGetImagePoolSize viddecImagePoolCreate gsvGetCpuImageDescriptor viddecOpenDecoder '
             'viddecDecoderInitialize viddecDecoderRegisterImage viddecDecoderStart').split()
    trace = [arg for name in steps if ' U '+name in symbols
             for arg in ('--redefine-sym',name+'=br_step_'+name)]
    build.run([tools+'objcopy','--redefine-sym','aligned_alloc=br_video_alloc',
               '--redefine-sym','free=br_video_free',*trace,video])
    objs.append(video)
    # Keep the portlib unmodified. Only this decoder's private tile buffers
    # may borrow the fixed slots. Everything else keeps the FFmpeg allocator.
    vp9 = work + '/br_vp9_tiles.o'
    with open(vp9, 'wb') as f:
        subprocess.run([tools+'ar','p',build.DKP+'/portlibs/switch/lib/libavcodec.a','vp9.o'],stdout=f,check=True)
    syms = subprocess.check_output([tools+'nm',vp9],text=True).splitlines()
    imports = {line.split()[-1] for line in syms if ' U ' in line}
    remap = ('av_mallocz', 'av_malloc_array', 'av_freep')
    if not set(remap) <= imports or 'av_free' in imports or 'av_realloc' in imports:
        raise RuntimeError('Check the VP9 tile allocation and release functions')
    args = [arg for name in remap for arg in ('--redefine-sym',name+'=br_vp9_'+name[3:])]
    build.run([tools+'objcopy',*args,vp9])
    objs.append(vp9)""")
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
    extern void br_movie_older(const char *);
    if (nx2_compat) {
        br_movie_previous(NX2_F("log.txt"));
        br_movie_older(NX2_F("log.prev.txt"));
    }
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
    from direct_presentation import stage_presentation
    stage_presentation(runtime, media, change)
