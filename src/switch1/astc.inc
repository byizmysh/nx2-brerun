static u32 astc_formats_from_profile(const char *extensions, const char *version) {
    const u32 ldr_formats = (1u << 28) - 1;
    unsigned major = 0, minor = 0;
    if (version && sscanf(version, "OpenGL ES %u.%u", &major, &minor) == 2 &&
        (major > 3 || (major == 3 && minor >= 2))) return ldr_formats;

    static const char name[] = "GL_KHR_texture_compression_astc_ldr";
    if (!extensions) return 0;
    for (const char *match = strstr(extensions, name); match;
         match = strstr(match + sizeof(name) - 1, name)) {
        const char end = match[sizeof(name) - 1];
        if ((match == extensions || match[-1] == ' ') && (!end || end == ' ')) return ldr_formats;
    }
    return 0;
}
