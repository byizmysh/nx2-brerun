#include "../experiments/profile-group/group.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

static unsigned matches;
static std::string root;
extern "C" bool pg_simulate(const char *point) {
    const char *v = getenv("FAIL");
    return v && !strcmp(v, point);
}
extern "C" void pg_checkpoint(const char *point) {
    const char *target = getenv("CUT");
    if (target && !strcmp(point, target) && ++matches == unsigned(std::atoi(getenv("AT")))) _exit(70);
    if (getenv("BARRIER") && !strcmp(point, "before-publish")) {
        std::string p = std::string(getenv("BARRIER")) + "." + std::to_string(getpid());
        FILE *f = fopen(p.c_str(), "w");
        assert(f);
        fclose(f);
        for (unsigned i = 0; i < 1000 && access(getenv("BARRIER"), F_OK); ++i)
            usleep(5000);
    }
}
static bool memory(void *ctx, uint64_t off, void *out, size_t n) {
    const auto &s = *static_cast<const std::string *>(ctx);
    if (off > s.size() || n > s.size() - off) return false;
    memcpy(out, s.data() + off, n);
    return true;
}
int main(int argc, char **argv) {
    assert(argc >= 3);
    root = argv[2];
    if (!strcmp(argv[1], "compact")) return pg_compact_offline(argv[2]);
    PgView *v = nullptr;
    auto rc = pg_open(argv[2], &v);
    if (rc != PG_OK) return rc;
    if (!strcmp(argv[1], "read")) {
        printf("%llu %u %zu\n", (unsigned long long)pg_generation(v), pg_recovered_previous(v), pg_count(v));
        for (size_t i = 0; i < pg_count(v); ++i) {
            auto name = pg_path(v, i);
            uint64_t n;
            assert(pg_file_size(v, name, &n));
            std::vector<char> b(n);
            assert(pg_read(v, name, b.data(), b.size()));
            printf("%s %zu %d\n", name, b.size(), b.empty() ? -1 : int((unsigned char)b[0]));
            for (char c : b)
                assert(c == b[0]);
        }
    } else {
        const auto initial = pg_generation(v);
        std::string left(140000, argv[3][0]), right(42, argv[3][0]), empty;
        PgFile files[] = {{"progress/round.bin", left.size(), &left, memory},
                          {"inventory/tokens.bin", right.size(), &right, memory},
                          {"empty.bin", 0, &empty, memory}};
        size_t count = 3;
        const char *opt = getenv("MODE");
        if (opt && !strcmp(opt, "traverse")) files[0].path = "../bad";
        if (opt && !strcmp(opt, "duplicate")) files[1].path = "Progress/round.bin";
        if (opt && !strcmp(opt, "parent")) files[1].path = "progress";
        if (opt && !strcmp(opt, "drop")) count = 1;
        if (opt && !strcmp(opt, "empty")) count = 0;
        rc = pg_commit(v, files, count);
        // Existing reader remains pinned when a newer complete group is published.
        if (rc == PG_OK && initial) {
            uint64_t n;
            assert(pg_file_size(v, "progress/round.bin", &n));
            std::vector<char> b(n);
            assert(pg_read(v, "progress/round.bin", b.data(), n));
        }
    }
    pg_close(v);
    return rc;
}
