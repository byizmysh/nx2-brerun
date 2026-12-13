// Validate the SD manifest without retaining its file list. Only the single
// top-level format string selects a layout. Other fields may have any JSON value.
enum { MANIFEST_CONTAINER_LIMIT = 64 };

typedef struct {
    FILE *file;
    const char *format;
    unsigned char buffer[4096];
    size_t pos, size;
    int c;
    bool format_seen;
} ManifestReader;

static void manifest_next(ManifestReader *r) {
    if (r->pos == r->size) {
        r->size = fread(r->buffer, 1, sizeof r->buffer, r->file);
        r->pos = 0;
    }
    r->c = r->pos < r->size ? r->buffer[r->pos++] : EOF;
}

static bool manifest_take(ManifestReader *r, int c) {
    if (r->c != c) return false;
    manifest_next(r);
    return true;
}

static void manifest_space(ManifestReader *r) {
    while (r->c == ' ' || r->c == '\t' || r->c == '\n' || r->c == '\r') manifest_next(r);
}

static bool manifest_escape(ManifestReader *r, unsigned *value) {
    const char *escapes = "\"\\/bfnrt";
    const char *decoded = "\"\\/\b\f\n\r\t";
    if (r->c > 0 && r->c < 128) {
        const char *p = strchr(escapes, r->c);
        if (p) {
            *value = (unsigned char)decoded[p - escapes];
            manifest_next(r);
            return true;
        }
    }
    if (!manifest_take(r, 'u')) return false;
    *value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const int c = r->c;
        unsigned digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return false;
        *value = *value * 16 + digit;
        manifest_next(r);
    }
    return true;
}

static bool manifest_utf8(ManifestReader *r, unsigned *value) {
    const int first = r->c;
    if (first < 0xc2 || first > 0xf4) return false;
    const unsigned tail = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
    unsigned scalar = first & (0x7f >> (tail + 1));
    for (unsigned i = 0; i < tail; ++i) {
        manifest_next(r);
        if (r->c < 0x80 || r->c > 0xbf) return false;
        scalar = (scalar << 6) | (unsigned)(r->c & 63);
    }
    if ((tail == 2 && scalar < 0x800) || (tail == 3 && scalar < 0x10000) ||
        (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff) return false;
    *value = scalar;
    manifest_next(r);
    return true;
}

static bool manifest_string(ManifestReader *r, const char *expected, bool *match) {
    if (!manifest_take(r, '"')) return false;
    while (r->c != '"') {
        unsigned value;
        if (r->c < 32) return false;
        if (manifest_take(r, '\\')) {
            if (!manifest_escape(r, &value)) return false;
        } else if (r->c >= 128) {
            if (!manifest_utf8(r, &value)) return false;
        } else {
            value = (unsigned)r->c;
            manifest_next(r);
        }
        if (expected && *expected && (unsigned char)*expected == value) ++expected;
        else expected = NULL;
    }
    if (match) *match = expected && !*expected;
    manifest_next(r);
    return true;
}

static bool manifest_digits(ManifestReader *r) {
    if (r->c < '0' || r->c > '9') return false;
    do manifest_next(r); while (r->c >= '0' && r->c <= '9');
    return true;
}

static bool manifest_number(ManifestReader *r) {
    manifest_take(r, '-');
    if (!manifest_take(r, '0') && !manifest_digits(r)) return false;
    if (manifest_take(r, '.') && !manifest_digits(r)) return false;
    if (manifest_take(r, 'e') || manifest_take(r, 'E')) {
        if (!manifest_take(r, '+')) manifest_take(r, '-');
        return manifest_digits(r);
    }
    return true;
}

static bool manifest_value(ManifestReader *r, unsigned depth) {
    if (r->c == '"') return manifest_string(r, NULL, NULL);
    if (r->c == '-' || (r->c >= '0' && r->c <= '9')) return manifest_number(r);
    const char *literal = r->c == 'n' ? "null" : r->c == 't' ? "true" : r->c == 'f' ? "false" : NULL;
    if (literal) {
        while (*literal) if (!manifest_take(r, *literal++)) return false;
        return true;
    }
    const bool object = r->c == '{';
    if ((!object && r->c != '[') || depth >= MANIFEST_CONTAINER_LIMIT) return false;
    const int end = object ? '}' : ']';
    manifest_next(r);
    manifest_space(r);
    if (manifest_take(r, end)) return true;
    for (;;) {
        bool format = false;
        if (object) {
            if (!manifest_string(r, depth == 0 ? "format" : NULL, &format)) return false;
            manifest_space(r);
            if (!manifest_take(r, ':')) return false;
            manifest_space(r);
        }
        if (format) {
            if (r->format_seen || !manifest_string(r, r->format, &r->format_seen) || !r->format_seen)
                return false;
        } else if (!manifest_value(r, depth + 1)) return false;
        manifest_space(r);
        if (manifest_take(r, end)) return true;
        if (!manifest_take(r, ',')) return false;
        manifest_space(r);
    }
}

static bool manifest_has_format(const char *path, const char *format) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    ManifestReader r = {.file = file, .format = format};
    manifest_next(&r);
    manifest_space(&r);
    const bool parsed = r.c == '{' && manifest_value(&r, 0) && r.format_seen;
    if (parsed) manifest_space(&r);
    const bool ok = parsed && r.c == EOF && !ferror(file);
    return !fclose(file) && ok;
}
