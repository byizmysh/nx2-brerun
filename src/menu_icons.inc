#include "menu_icons_data.h"

static unsigned menu_icon_color(IzMenuIcon icon) {
    static const unsigned colors[MENU_ICON_COUNT] = {
        [MENU_ICON_LANGUAGES] = 0xb59ae1, [MENU_ICON_SAVE] = 0x89b8e4,
        [MENU_ICON_COPY] = 0x89c4af, [MENU_ICON_LIST_CHECKS] = 0x8dbbd7,
        [MENU_ICON_FOLDER_OPEN] = 0xd4b078, [MENU_ICON_GAMEPAD_2] = 0xba9cd9,
        [MENU_ICON_SETTINGS_2] = 0x88c8b7, [MENU_ICON_MEMORY_STICK] = 0xb3c38b,
        [MENU_ICON_CPU] = 0xa1ade1, [MENU_ICON_MONITOR] = 0x82bed4,
        [MENU_ICON_ROTATE_CCW] = 0x8bc4af, [MENU_ICON_PUZZLE] = 0xd29ab7,
        [MENU_ICON_WRENCH] = 0x9dc69e, [MENU_ICON_HARD_DRIVE] = 0x8eafd7,
        [MENU_ICON_PACKAGE_OPEN] = 0xd4ae7c, [MENU_ICON_FILES] = 0xc0bf8f,
        [MENU_ICON_FILE_SEARCH] = 0x8bc6c0, [MENU_ICON_USER_ROUND] = 0xc3a1dc,
        [MENU_ICON_ARCHIVE] = 0xd1ad7d, [MENU_ICON_FLASK_CONICAL] = 0xcbb476,
        [MENU_ICON_TRASH] = 0xd89ba3, [MENU_ICON_CHECK] = 0x8fc7a9,
        [MENU_ICON_X] = 0xc0a5ba, [MENU_ICON_CHEVRON_RIGHT] = 0x9dacc0,
        [MENU_ICON_DOWNLOAD] = 0x8cbed6, [MENU_ICON_ROCKET] = 0x9ab7e1,
        [MENU_ICON_VOLUME_2] = 0xd5a8bf,
    };
    return icon >= 0 && icon < MENU_ICON_COUNT ? colors[icon] : MUTED;
}

static unsigned menu_icon_badge(unsigned ink, bool active) {
    const unsigned base = active ? 0x263d4f : 0x202c3d, weight = active ? 30 : 18;
    unsigned color = 0;
    for (unsigned shift = 0; shift < 24; shift += 8)
        color |= ((((ink >> shift) & 255)*weight + ((base >> shift) & 255)*(100-weight))/100) << shift;
    return color;
}

static void menu_icon(int x, int y, IzMenuIcon icon, int size, unsigned ink) {
    if (icon < 0 || icon >= MENU_ICON_COUNT || (size != 32 && size != 48)) return;
    const unsigned char *mask = size == 32 ? menu_icons_32[icon] : menu_icons_48[icon];
    const unsigned red = ink >> 16 & 255, green = ink >> 8 & 255, blue = ink & 255;
    for (int j = 0; j < size; ++j) {
        if (y+j < clip_top || y+j >= clip_bottom) continue;
        for (int i = 0; i < size; ++i) {
            if (x+i < 0 || x+i >= pixel_width) continue;
            const unsigned alpha = mask[j*size+i];
            if (!alpha) continue;
            uint32_t *pixel = &pixels[(y+j)*pixel_width+x+i];
            const unsigned r = (red*alpha + (*pixel & 255)*(255-alpha) + 127)/255;
            const unsigned g = (green*alpha + (*pixel >> 8 & 255)*(255-alpha) + 127)/255;
            const unsigned b = (blue*alpha + (*pixel >> 16 & 255)*(255-alpha) + 127)/255;
            *pixel = 0xff000000u | b<<16 | g<<8 | r;
        }
    }
}
