#include "nup_addon_report.h"
#include "nup_program_report.h"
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
    NupPreview single;
    expect(nup_preview(original,&single) && !single.switch2_edition && !single.missing_program &&
           single.title_id >> 56 == 1, "Switch 1 package is not a Switch 2 Edition");
    const uint64_t native = iz_le64(base) ^ (UINT64_C(5) << 56);
    iz_put64(base + 64, native);
    base[64 + 24] = 0;
    for (int pass = 0; pass < 2; ++pass) {
        NupSource source = changed_packages(data, original.size);
        NupPreview preview;
        Nup nup;
        const char *why = NULL;
        expect(nup_preview(source, &preview) && preview.title_id == native && preview.switch2_edition, "stable Edition card");
        BrImageCheck details={0};
        expect(nup_inspect_game(source,native,&details,&why) &&
               strstr(details.text,"Switch 2 Edition    Base present    Program index  0"), "Edition classification in diagnostics");
        char *programs = br_program_report(&details);
        expect(details.program_count == 2 && programs && strstr(programs, "Switch 1") &&
               strstr(programs, "Switch 2") && strstr(programs, "Executable") &&
               details.programs[1].selected && !details.programs[0].selected, "stable diagnostic program rows");
        free(programs);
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
    const uint64_t first_id=iz_le64(base);
    for (unsigned gen=0;gen<2;gen++) for (unsigned reverse=0;reverse<2;reverse++) {
        const uint64_t a=gen?native:first_id, b=native+1;
        iz_put64(base,reverse?b:a);
        iz_put64(base+64,reverse?a:b);
        NupSource pair=changed_packages(data,original.size);
        NupPreview card={0};
        const char *why=NULL;
        expect(!nup_preview(pair,&card) && card.rejection && strstr(card.rejection,"program indices") &&
               !card.title_id && !nup_check_game(pair,native,&why) && why && !strcmp(why,card.rejection),
               "unresolved program indices retain distinct identities");
        BrImageCheck details = {0};
        expect(!nup_inspect_game(pair,0,&details,&why) && why && strstr(details.text,why) &&
               details.program_count == 2 && !details.programs[0].included && !details.programs[1].included,
               "ambiguous image retains diagnostics without selecting a game");
        expect(!nup_inspect_game((NupSource){0},0,&details,&why) && !details.program_count && !details.text[0],
               "unreadable image resets program diagnostics");
        expect(!nup_preview((NupSource){0},&card) && !card.rejection && !card.title_id,
               "no stale diagnostic after a read error");
        fclose(pair.user);
    }
    iz_put64(base,first_id);
    iz_put64(base + 64, native + 0x2000);
    NupSource source = changed_packages(data, original.size);
    const char *why = NULL;
    NupPreview preview;
    expect(!nup_preview(source, &preview) && !nup_check_game(source, native, &why) &&
           why && strstr(why, "unrelated"), "reject two unrelated bases before selecting a save");
    fclose(source.user);
    // Both orders and both P0 prefixes. Only the explicit P1 NACP can
    // establish an indexed pair. Its owner is not the selected save slot.
    const size_t size = original.size + 8 + 0x4000;
    data = realloc(data, size);
    expect(data != NULL, "extend indexed NUP");
    unsigned char *fact = data + original.size;
    for (unsigned gen = 0; gen < 2; ++gen) for (unsigned reverse = 0; reverse < 2; ++reverse) {
        expect(original.read(original.user, 0, data, original.size), "reset indexed NUP");
        base = data + iz_le64(data + 8) + 48;
        const uint64_t p0 = gen ? native : first_id;
        iz_put64(data + 64, size);
        iz_put64(base, p0);
        iz_put64(base + 64, native + 1);
        base[64 + 24] = 0;
        iz_put64(base + 64 + 32, original.size);
        iz_put32(base + 64 + 40, 8 + 0x4000);
        memset(fact, 0, 8 + 0x4000);
        iz_put32(fact, reverse ? 1 : 2);
        iz_put32(fact + 4, 0x4000);
        iz_put64(fact + 8 + 0x3078, p0);
        fact[8 + 0x3212] = 1;
        if (reverse) {
            unsigned char tmp[64];
            memcpy(tmp,base,64);
            memcpy(base,base+64,64);
            memcpy(base+64,tmp,64);
        }
        for (unsigned check = 0; check < 4; check++) {
            if (check == 1) iz_put64(fact + 8 + 0x3078, p0 + 0x2000);
            if (check == 2) { iz_put64(fact + 8 + 0x3078, p0); fact[8 + 0x3212] = 0; }
            if (check == 3) { fact[8 + 0x3212] = 1; iz_put32(fact+4, UINT32_MAX); }
            source = changed_packages(data,size);
            BrImageCheck details = {0};
            if (!check) {
                expect(nup_preview(source,&preview) && preview.title_id == native+1 && preview.switch2_edition &&
                       !preview.missing_program && nup_inspect_game(source,native+1,&details,&why) &&
                       details.program_count == 2 && details.programs[1].selected &&
                       !nup_check_game(source,p0,&why), "indexed NUP selects P1 and keeps the native slot");
            } else expect(!nup_preview(source,&preview) && !nup_check_game(source,0,&why),
                           "bad owner, index or size must not infer edition");
            fclose(source.user);
        }
    }
    free(data);
    puts("PASS NUP Edition, reversed order, unrelated bases and native program identity");
}

static void content_owner_checks(NupSource original) {
    unsigned char *data = malloc(original.size);
    expect(data && original.read(original.user, 0, data, original.size), "copy content fixture");
    unsigned char *base = data + iz_le64(data + 8) + 48;
    const uint64_t game = iz_le64(base);
    const uint64_t native = game ^ (UINT64_C(5) << 56);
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
    iz_put64(base, native);
    iz_put64(base + 64, native + 0x800);
    for (unsigned i = 2; i < 6; ++i) iz_put64(base + 64*i, foreign + 0x1000 + i);
    for (int pass = 0; pass <= 2; ++pass) {
        if (pass) iz_put64(base + 64*3, game + 0x1001);
        if (pass == 2) {
            iz_put64(base + 64*5, native + 0x1001);
            iz_put32(base + 64*5 + 20, 20);
        }
        source = changed_packages(data, original.size);
        Nup nup;
        expect(nup_preview(source, &preview) && preview.addons == (pass ? NUP_ADDONS_PRESENT : NUP_ADDONS_NONE),
               "only owned DLC shown on game card");
        if (!pass) {
            expect(nup_inspect_game(source, native, &report, &why) && !why &&
                   strstr(report.text, "Skipped for launch (title ID mismatch)    Updates  0    DLC  4"),
                   "count skipped DLC packages separately from updates");
        }
        expect(nup_inspect_game(source, native, &report, &why) && report.addon_count == (unsigned)!!pass,
               "diagnostics use exactly the matching DLC indices");
        if (pass) {
            char *listing = br_addon_report(&report);
            expect(listing && strstr(listing, "0001     ") && report.addons[0].layers == pass &&
                   !!strstr(listing, "Conflicting copies") == (pass == 2), "conflicting DLC reported");
            free(listing);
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
