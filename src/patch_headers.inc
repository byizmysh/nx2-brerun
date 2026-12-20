// The catalog needs module IDs and sizes, not a prepared game. Raw NUP
// entries only need one header read. Decode compressed entries one at a time.
bool iz_patch_nup_headers(const char *path, IzPatchHeader visit) {
    SdNup src;
    if (!visit || !open_nup(&src, path)) return false;
    Nup nup;
    const char *why = NULL;
    const NupSource source = {nup_parts_read, sha256_matches, &src.parts, nup_parts_size(&src.parts)};
    bool ok = nup_open(&nup, source, &why);
    if (ok) {
        const NupPackage *layers[NUP_PACKAGE_LIMIT];
        const size_t count = nup_layers(&nup, layers);
        uint64_t id;
        const NupPackage *program = nup_program(&nup, layers, count, &id);
        ok = program && id;
        for (size_t i = 0; ok && i < sizeof module_names / sizeof *module_names; ++i) {
            uint32_t index = nup_find_file(&nup, program->exefs, module_names[i]);
            if (index == NUP_NONE) continue;
            unsigned char header[0x100];
            NupFile file;
            ok = nup_file(&nup, index, &file) && file.size >= sizeof header;
            if (!ok) break;
            if (!file.codec) ok = source.read(source.user, file.offset, header, sizeof header);
            else {
                const size_t limit = 128u << 20;
                void *bytes = file.size <= limit && file.stored <= limit ? malloc(file.size) : NULL;
                ok = bytes && nup_read_file(&nup, &file, bytes, file.size);
                if (ok) memcpy(header, bytes, sizeof header);
                free(bytes);
            }
            if (ok) ok = visit(module_names[i], header, file.size);
        }
        nup_close(&nup);
    }
    close_nup(&src);
    return ok;
}
