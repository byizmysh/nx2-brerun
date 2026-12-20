#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>

// Only the SD maintenance menu recognizes these as images. Do not send NUPs to the Switch 1 importer.
static inline size_t iz_sd_nup_stem(const char *path, bool split) {
    if (!path) return 0;
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    const char *dot = strrchr(leaf, '.');
    if (!dot || dot == leaf) return 0;
    if (!split) return !strcasecmp(dot, ".nup") ? (size_t)(dot-path) : 0;
    if (!strcasecmp(dot, ".nup")) {
        const char *token = dot;
        while (token > leaf && token[-1] != '.') --token;
        return token > leaf + 1 && token < dot ? (size_t)(token-path-1) : 0;
    }
    if (!strncasecmp(dot, ".nu", 3) && (dot[3]=='0' || dot[3]=='1') && !dot[4])
        return (size_t)(dot-path);
    return dot-leaf > 4 && !strncasecmp(dot-4, ".nup", 4) ? (size_t)(dot-path-4) : 0;
}
