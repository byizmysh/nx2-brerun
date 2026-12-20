static NupSource changed_packages(unsigned char *bytes, uint64_t size) {
    const uint64_t toc = iz_le64(bytes + 8);
    SHA256(bytes + toc, iz_le64(bytes + 16), bytes + 24);
    FILE *f = tmpfile();
    expect(f && fwrite(bytes, 1, size, f) == size && !fflush(f), "write NUP package test");
    return (NupSource){read_at, hash_matches, f, size};
}

static void identity_checks(NupSource original) {
    unsigned char *data = malloc(original.size);
    expect(data && original.read(original.user, 0, data, original.size), "copy fixture");
    unsigned char *base = data + iz_le64(data + 8) + 48;
    const uint64_t native = iz_le64(base) ^ (UINT64_C(5) << 56);
    iz_put64(base + 64, native);
    base[64 + 24] = 0;
    for (int pass = 0; pass < 2; ++pass) {
        NupSource source = changed_packages(data, original.size);
        NupPreview preview;
        Nup nup;
        const char *why = NULL;
        expect(nup_preview(source, &preview) && preview.title_id == native, "stable Edition card");
        expect(nup_check_game(source, native, &why) && nup_open(&nup, source, &why), "open Edition");
        const NupPackage *layers[NUP_PACKAGE_LIMIT];
        const size_t count = nup_layers(&nup, layers);
        uint64_t title = 0;
        const NupPackage *code = nup_program(&nup, layers, count, &title);
        expect(count == 2 && code && title == native && code->id == native &&
               layers[1] == code, "consistent native program and RomFS priority");
        nup_close(&nup);
        fclose(source.user);
        unsigned char tmp[64];
        memcpy(tmp, base, 64);
        memcpy(base, base + 64, 64);
        memcpy(base + 64, tmp, 64);
    }
    iz_put64(base + 64, native + 0x2000);
    NupSource source = changed_packages(data, original.size);
    const char *why = NULL;
    NupPreview preview;
    expect(!nup_preview(source, &preview) && !nup_check_game(source, native, &why) &&
           why && strstr(why, "unrelated"), "reject two unrelated bases before selecting a save");
    fclose(source.user);
    free(data);
    puts("PASS NUP Edition, reversed order, unrelated bases and native program identity");
}

static void content_owner_checks(NupSource original) {
    unsigned char *data = malloc(original.size);
    expect(data && original.read(original.user, 0, data, original.size), "copy content fixture");
    unsigned char *base = data + iz_le64(data + 8) + 48;
    const uint64_t game = iz_le64(base);
    const uint64_t foreign = game + 0x20000;
    NupPreview preview;
    const char *why = NULL;
    BrImageCheck report = {0};
    expect(nup_inspect_game(original, game, &report, &why) && !why &&
           strstr(report.text, "Matching updates  1    DLC packages  3    Other  1") &&
           !strstr(report.text, "Skipped for launch"), "DLC index zero is not a title mismatch");
    iz_put64(base + 64, foreign + 0x800);
    iz_put32(base + 64 + 20, 97);
    NupSource source = changed_packages(data, original.size);
    expect(nup_preview(source, &preview) && preview.title_id == game && !preview.package_version,
           "ignore foreign update version");
    expect(!nup_check_game(source, game, &why), "never run the foreign update as the only program");
    expect(!nup_inspect_game(source, game, &report, &why) && why &&
           strstr(report.text, "Skipped for launch (title ID mismatch)    Updates  1    DLC  0") &&
           strstr(report.text, why), "show the skipped update alongside the launch error");
    fclose(source.user);
    // Standalone updates still identify the game, but two owners are ambiguous.
    base[24] = 1;
    source = changed_packages(data, original.size);
    expect(!nup_preview(source, &preview) && !nup_check_game(source, 0, &why), "distinct update owners");
    fclose(source.user);
    iz_put64(base + 64, game + 0x800);
    iz_put64(base, game + 0x800);
    source = changed_packages(data, original.size);
    expect(nup_preview(source, &preview) && preview.title_id == game && preview.package_version == 97 &&
           nup_check_game(source, game, &why), "standalone update restores base title");
    fclose(source.user);
    expect(original.read(original.user, 0, data, original.size), "reset content fixture");
    // Mix owned content, a foreign update and DLC, and a DLC record without RomFS.
    base[64*2 + 24] = 1;
    iz_put64(base + 64*2, foreign + 0x800);
    iz_put64(base + 64*3, foreign + 0x1001);
    iz_put64(base + 64*4, foreign + 0x1002);
    iz_put32(base + 64*4 + 16, NUP_NONE);
    source = changed_packages(data, original.size);
    expect(nup_inspect_game(source, game, &report, &why) && !why &&
           strstr(report.text, "Matching updates  1    DLC packages  1    Other  1") &&
           strstr(report.text, "Skipped for launch (title ID mismatch)    Updates  1    DLC  1") &&
           strstr(report.text, "Executable entry found."), "unrelated packages do not stop the check");
    fclose(source.user);
    expect(original.read(original.user, 0, data, original.size), "restore DLC fixture");
    iz_put64(base, 0);
    iz_put64(base + 64, 0x800);
    source = changed_packages(data, original.size);
    expect(!nup_inspect_game(source, 0, &report, &why) && why &&
           strstr(report.text, why) && !strstr(report.text, "Skipped for launch"),
           "no mismatch warning without a known title");
    fclose(source.user);
    iz_put64(base, game);
    iz_put64(base + 64, game + 0x800);
    for (unsigned i = 2; i < 6; ++i) iz_put64(base + 64*i, foreign + 0x1000 + i);
    for (int pass = 0; pass <= 2; ++pass) {
        if (pass) iz_put64(base + 64*3, game + 0x1001);
        if (pass == 2) {
            iz_put64(base + 64*5, game + 0x1001);
            iz_put32(base + 64*5 + 20, 20);
        }
        source = changed_packages(data, original.size);
        Nup nup;
        expect(nup_preview(source, &preview) && preview.addons == (pass ? NUP_ADDONS_PRESENT : NUP_ADDONS_NONE),
               "only owned DLC shown on game card");
        if (!pass) {
            expect(nup_inspect_game(source, game, &report, &why) && !why &&
                   strstr(report.text, "Skipped for launch (title ID mismatch)    Updates  0    DLC  4"),
                   "count skipped DLC packages separately from updates");
        }
        expect(nup_open(&nup, source, &why), "open DLC fixture");
        const NupPackage *layers[NUP_PACKAGE_LIMIT];
        const size_t count = nup_layers(&nup, layers);
        NupRomSet roms = {0};
        const bool ok = nup_rom_set_open(&roms, &nup, layers, count, true, &why);
        if (pass == 2) {
            expect(!ok && !roms.reader && why && strstr(why, "Conflicting"), "conflicting DLC closes reader");
            expect(nup_rom_set_open(&roms, &nup, layers, count, false, &why), "retry without DLC");
        } else {
            expect(ok && roms.addons == (unsigned)pass && (!pass || roms.indices[0] == 1), "only owned DLC opened");
        }
        nup_rom_set_close(&roms);
        nup_close(&nup);
        fclose(source.user);
    }
    free(data);
    puts("PASS standalone update, foreign version and executable, DLC ownership, conflict and retry");
    puts("PASS NUP skipped update and DLC counts, unknown title and missing RomFS");
}
