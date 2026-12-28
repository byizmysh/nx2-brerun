#ifndef IZ_NUP_LIMITS_H
#define IZ_NUP_LIMITS_H
#define NUP_TOC_LIMIT (48u << 20)
#define NUP_NODE_LIMIT 500000
#define NUP_PACKAGE_LIMIT 256
#define NUP_ADDON_LIMIT 128

// Shared by the Direct reader, the diagnostic check and LayeredFS preparation.
// The ceiling applies to individual frames. Memory grows only as needed.
enum {
    BR_WINDOW_DEFAULT = 16u << 20,
    BR_WINDOW_LOG_MAX = 26,
    BR_WINDOW_LIMIT = 1u << BR_WINDOW_LOG_MAX
};
#define BR_WINDOW_ERROR "The NUP needs a Zstandard window over 64 MiB. Check the original or use an unpacked copy."
#endif
