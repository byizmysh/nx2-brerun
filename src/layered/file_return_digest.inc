// SHA-256 includes entry names, types, and every byte, independent of FAT listing order.
typedef struct {
#ifdef __SWITCH__
    Sha256Context context;
#else
    EVP_MD_CTX *context;
#endif
    unsigned char *buffer;
} ReturnHash;

enum { RETURN_HASH_BLOCK = 256 * 1024, RETURN_PATH_LIMIT = 0x301 + sizeof "sdmc:" - 1 };

static bool return_hash_add(ReturnHash *hash, const void *data, size_t size) {
#ifdef __SWITCH__
    sha256ContextUpdate(&hash->context, data, size);
    return true;
#else
    return EVP_DigestUpdate(hash->context, data, size) == 1;
#endif
}

static bool hash_return_file(const char *path, const struct stat *expected, ReturnHash *hash) {
    FILE *f = open_return_file(path, expected);
    if (!f) return false;
    const uint64_t size = (uint64_t)expected->st_size;
    bool ok = return_hash_add(hash, &size, sizeof size);
    for (uint64_t left = size; ok && left;) {
        const size_t count = left < RETURN_HASH_BLOCK ? (size_t)left : RETURN_HASH_BLOCK;
        ok = fread(hash->buffer, 1, count, f) == count && return_hash_add(hash, hash->buffer, count);
        left -= count;
    }
    struct stat after;
    ok = ok && fgetc(f) == EOF && !ferror(f) && !fstat(fileno(f), &after) && matching_entry(expected, &after);
    return !fclose(f) && ok;
}

static int return_name_order(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static bool hash_return_entry(char path[RETURN_PATH_LIMIT], const char *leaf, ReturnHash *hash,
                              const struct stat *expected);

static bool hash_return_children(char path[RETURN_PATH_LIMIT], ReturnHash *hash) {
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(path, &remaining);
    if (!dir) return false;
    const uint64_t count = remaining;
    char **names = count && count <= SIZE_MAX / sizeof *names ? calloc((size_t)count, sizeof *names) : NULL;
    bool ok = !count || names;
    size_t read = 0;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        names[read] = strdup(entry->d_name);
        ok = names[read] != NULL;
        if (ok) ++read;
    }
    ok = !closedir(dir) && ok && read == count && return_hash_add(hash, &count, sizeof count);
    if (ok && read > 1) qsort(names, read, sizeof *names, return_name_order);
    const size_t length = strlen(path), capacity = RETURN_PATH_LIMIT - length;
    for (size_t i = 0; ok && i < read; ++i) {
        const char *name = names[i];
        if ((i && !strcmp(names[i - 1], name)) || strpbrk(name, "/\\")) { ok = false; break; }
        const int n = snprintf(path + length, capacity, "/%s", name);
        struct stat child;
        ok = n > 0 && (size_t)n < capacity && !lstat(path, &child) &&
             hash_return_entry(path, name, hash, &child);
        path[length] = 0;
    }
    for (size_t i = 0; i < read; ++i) free(names[i]);
    free(names);
    return ok;
}

static bool hash_return_entry(char path[RETURN_PATH_LIMIT], const char *leaf, ReturnHash *hash,
                              const struct stat *expected) {
    if (!S_ISDIR(expected->st_mode) && (!S_ISREG(expected->st_mode) || expected->st_size < 0)) return false;
    const unsigned char type = S_ISDIR(expected->st_mode) ? 'd' : 'f';
    struct stat after;
    return return_hash_add(hash, &type, sizeof type) && return_hash_add(hash, leaf, strlen(leaf) + 1) &&
           (type == 'd' ? hash_return_children(path, hash) : hash_return_file(path, expected, hash)) &&
           !lstat(path, &after) && matching_entry(expected, &after);
}

static bool hash_return_payload(const char *root, int expected_kind, unsigned char digest[RETURN_DIGEST_BYTES],
                                struct stat *entry) {
    char path[RETURN_PATH_LIMIT];
    if (strlen(root) >= sizeof path || lstat(root, entry) ||
        (expected_kind == 1 ? !S_ISDIR(entry->st_mode) : !S_ISREG(entry->st_mode))) return false;
    strcpy(path, root);
    ReturnHash hash = {.buffer = malloc(RETURN_HASH_BLOCK)};
#ifdef __SWITCH__
    sha256ContextCreate(&hash.context);
    const bool ok = hash.buffer && hash_return_entry(path, "", &hash, entry);
    if (ok) sha256ContextGetHash(&hash.context, digest);
#else
    hash.context = EVP_MD_CTX_new();
    unsigned length = 0;
    const bool ok = hash.buffer && hash.context && EVP_DigestInit_ex(hash.context, EVP_sha256(), NULL) == 1 &&
                    hash_return_entry(path, "", &hash, entry) &&
                    EVP_DigestFinal_ex(hash.context, digest, &length) == 1 && length == RETURN_DIGEST_BYTES;
    EVP_MD_CTX_free(hash.context);
#endif
    free(hash.buffer);
    return ok;
}
