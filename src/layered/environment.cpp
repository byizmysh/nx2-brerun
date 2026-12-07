#include "environment.h"
#include "kaihen_config/config.hpp"
#include <cerrno>

void iz_environment_config(FILE *out, const char *path, uint64_t program_id) {
    KaihenConfig config;
    KaihenConfigProblems issues;
    FILE *file = fopen(path, "rb");
    if (file) {
        char text[KaihenConfigMaxSize];
        const size_t count = fread(text, 1, sizeof text, file);
        const bool error = ferror(file);
        fclose(file);
        if (error) {
            fputs("The settings file could not be read. Its effective values are unknown.\n", out);
            return;
        }
        parseKaihenConfig(text, count, &config, &issues);
    } else if (errno == ENOENT) {
        fputs("No configuration file. Official kaiHEN defaults apply at next start.\n", out);
    } else {
        fputs("Access to the configuration file failed. Its values are unknown.\n", out);
        return;
    }
    const char *const buttons[] = {"A","B","X","Y","LS","RS","L","R","ZL","ZR","PLUS","MINUS","DLEFT","DUP","DRIGHT","DDOWN"};
    const char *button = "unknown";
    for (unsigned i = 0; i < sizeof buttons / sizeof *buttons; ++i)
        if (config.hbloader_override_button == (UINT64_C(1) << i)) button = buttons[i];
    fprintf(out, "On card for the next HEN start (official configuration):\n"
                 "LayeredFS %s. Homebrew Menu button %s. Attach default %s.\n",
            config.layeredfs_enabled ? "on" : "off", button, config.modules_attach ? "on" : "off");
    for (size_t i = 0; i < config.game_count; ++i) {
        const auto &game = config.games[i];
        if (game.program_id == program_id && game.has_attach)
            fprintf(out, "This program's attach override: %s (%016llx).\n", game.attach ? "on" : "off",
                    (unsigned long long)program_id);
    }
    if (issues.malformed_lines || issues.invalid_values || issues.ignored_game_sections)
        fprintf(out, "Ignored configuration entries: %u malformed, %u invalid values, %u game sections.\n",
                issues.malformed_lines, issues.invalid_values, issues.ignored_game_sections);
}
