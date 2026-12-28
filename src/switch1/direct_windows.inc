// SPDX-License-Identifier: MIT
// A builder is temporary. The texture list in an initialized window must
// survive reuse of the builder, but never survive reuse of the window.
typedef struct {
    u64 builder, window;
    u32 count;
    int pf;
    u64 tex[8];
} BrWindow;
static BrWindow fps_wins[4], br_pending_windows[4];
static u32 fps_wins_count, br_builder_cursor;
static u64 br_present_tick, br_last_closed;

static void br_remember_textures(u64 builder, u64 count, const u64 *list) {
    if (!builder) return;
    unsigned i = 0;
    while (i < 4 && br_pending_windows[i].builder != builder) ++i;
    if (i == 4) i = br_builder_cursor++ % 4;
    BrWindow *w = &br_pending_windows[i];
    *w = (BrWindow){.builder = builder};
    if (!list || !count || count > 8) return;
    for (unsigned j = 0; j < count; ++j) {
        if (!list[j]) return;
        w->tex[j] = list[j];
    }
    w->count = count;
}

// Reset format, command handles, crop and FPS limit on every replacement,
// even when the driver's window address stayed the same.
static void br_reset_window(unsigned slot, u64 window);
static void br_window_closed(u64 window) {
    if (!window) return;
    for (unsigned i = 0; i < fps_wins_count; ++i) {
        if (fps_wins[i].window != window) continue;
        br_last_closed = window;
        br_reset_window(i, window);
        fps_wins[i] = (BrWindow){0};
        while (fps_wins_count && !fps_wins[fps_wins_count - 1].window) --fps_wins_count;
        __atomic_store_n(&br_present_tick, 0, __ATOMIC_RELEASE);
        return;
    }
}

static void fps_window_made(u64 window, u64 builder) {
    if (!window) return;
    br_window_closed(window);
    if (!builder) return;
    unsigned i = 0;
    while (i < 4 && fps_wins[i].window) ++i;
    if (i == 4) return;
    BrWindow candidate = {0};
    for (unsigned k = 0; k < 4; ++k) {
        if (br_pending_windows[k].builder == builder) {
            candidate = br_pending_windows[k];
            // A stack builder may later hold a different, copied object.
            // Its old list no longer proves which textures are live.
            br_pending_windows[k].builder = 0;
            break;
        }
    }
    // Copied builders can bypass the setter. Respect the driver's bounds.
    if (!candidate.builder && real_get && fps_device) {
        FnN size = (FnN)real_get(fps_device, "nvnWindowBuilderGetNumTextures");
        FnN get = (FnN)real_get(fps_device, "nvnWindowBuilderGetTexture");
        if (size && get) {
            u32 n = (u32)size(builder,0,0,0,0,0);
            if (!n || n > 8) return;
            for (unsigned j=0; j<n; ++j) {
                candidate.tex[j] = get(builder,j,0,0,0,0);
                if (!candidate.tex[j]) return;
            }
            candidate.count = n;
        } else {
            // Older drivers cannot query the builder. Only another live
            // window can still own the textures from the same setup.
            for (unsigned k=0; k<fps_wins_count; ++k)
                if (fps_wins[k].builder == builder) candidate = fps_wins[k];
            candidate.pf = 0;
        }
    }
    if (!candidate.count) return;
    if (window == br_last_closed) {
        static unsigned notices;
        if (notices < 4) {
            ++notices;
            nx2_log("[overlay] window %x recreated, %u textures, cached draws cleared\n",
                    window, (u64)candidate.count);
        }
        br_last_closed = 0;
    }
    candidate.builder = builder;
    candidate.window = window;
    fps_wins[i] = candidate;
    if (fps_wins_count <= i) fps_wins_count = i + 1;
}

// No NVN frames (or no usable overlay) means no interception of game keys.
// An open menu uses its own rendering loop, independent of the game.
static int br_can_capture(int menu, u64 now, u64 freq) {
    const u64 last = __atomic_load_n(&br_present_tick, __ATOMIC_ACQUIRE);
    return menu || (last && (now - last) < freq);
}
