static bool launcher_file(const char *path, off_t minimum) {
    struct stat st;
    return !lstat(path, &st) && S_ISREG(st.st_mode) && st.st_size >= minimum;
}

static bool launcher_nro(const char *path) {
    if (!launcher_file(path, 128)) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    unsigned char header[32];
    const bool header_ok = fread(header, 1, sizeof header, file) == sizeof header &&
        !memcmp(header + 16, "NRO0", 4);
    if (fclose(file) || !header_ok) return false;
    const unsigned size = header[24] | (unsigned)header[25] << 8 |
                          (unsigned)header[26] << 16 | (unsigned)header[27] << 24;
    return size >= 128 && launcher_file(path, size);
}

static const char iz2s_launcher[] = "sdmc:/iz2s/iz2s.nro";

static bool launcher_is_iz2s(const char *target) {
    return target && !strcmp(target, iz2s_launcher);
}

static const char *launcher_return_target(void) {
    // On the Switch 2 loader this record describes the NRO unloaded before
    // this one. Only the two known add-on menus can override the default.
    const char *report = "sdmc:/kaihen/nro-cleanup.txt";
    if (!launcher_file(report, 1)) return NULL;
    FILE *file = fopen(report, "rb");
    if (!file) return NULL;
    char program[96], result[64];
    const bool read = fgets(program, sizeof program, file) && fgets(result, sizeof result, file) && !ferror(file);
    if (fclose(file) || !read || (strcmp(result, "result: clean\n") &&
        strcmp(result, "result: left resources behind\n"))) return NULL;

    const char *iz2s = iz2s_launcher;
    const char *stock = "sdmc:/iz2s/backup/hbmenu.nro";
    if (!strcmp(program, "program: sdmc:/iz2s/iz2s.nro\n") && launcher_nro(iz2s) &&
        launcher_file("sdmc:/iz2s/assets/app.iza", 512) && launcher_file("sdmc:/iz2s/assets/app.romfs", 80)) return iz2s;
    if (!strcmp(program, "program: sdmc:/iz2s/backup/hbmenu.nro\n") && launcher_nro(stock)) return stock;
    return NULL;
}

static void launcher_return(const char *self, const char *target) {
    const bool can_schedule = target && envHasNextLoad();
    const Result result = can_schedule ? envSetNextLoad(target, target) : 0;
    char path[704];
    if (!iz_app_data_path(self, "launcher-return.txt", path, sizeof path)) return;
    FILE *file = fopen(path, "w");
    if (!file) return;
    fprintf(file, "NX2 BreRun %s\nPrevious menu: %s\nReturn: %s\n", IZ_NUP_VERSION,
            target ? target : "unknown or unavailable",
            can_schedule && R_SUCCEEDED(result) ? target : "loader default");
    if (can_schedule) fprintf(file, "Next load result: 0x%08x\n", result);
    fclose(file);
}
