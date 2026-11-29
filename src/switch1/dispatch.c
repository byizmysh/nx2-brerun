#ifdef IZ_HAS_SWITCH1
#include <switch.h>
#include <string.h>

unsigned iz_switch1_active;
extern unsigned r129_iz_game_room_from_args(const char *args);
extern void r129___libnx_initheap(void), nx2___libnx_initheap(void);
extern void r129___libnx_exception_handler(ThreadExceptionDump *);
extern void nx2___libnx_exception_handler(ThreadExceptionDump *);

void __libnx_initheap(void) {
    const char *args = (const char *)envGetArgv();
    iz_switch1_active = args && (r129_iz_game_room_from_args(args) || strstr(args, " --switch1-menu"));
    if (iz_switch1_active) r129___libnx_initheap();
    else nx2___libnx_initheap();
}

void __libnx_exception_handler(ThreadExceptionDump *dump) {
    if (iz_switch1_active) r129___libnx_exception_handler(dump);
    else nx2___libnx_exception_handler(dump);
}
#endif
