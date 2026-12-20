#include "embedded_assets.h"

extern const uint8_t iz_overlay32_start[], iz_overlay32_end[];
const uint8_t *iz_embedded_overlay32(size_t *size) {
    *size = (uintptr_t)iz_overlay32_end - (uintptr_t)iz_overlay32_start;
    return iz_overlay32_start;
}

extern const uint8_t iz_standin_start[], iz_standin_end[];
extern const uint8_t iz_device_standin_start[], iz_device_standin_end[];

const uint8_t *iz_embedded_standin(size_t *size) {
    *size = (uintptr_t)iz_standin_end - (uintptr_t)iz_standin_start;
    return iz_standin_start;
}

const uint8_t *iz_embedded_device_standin(size_t *size) {
    *size = (uintptr_t)iz_device_standin_end - (uintptr_t)iz_device_standin_start;
    return iz_device_standin_start;
}


extern const uint8_t iz_addon_standin_start[], iz_addon_standin_end[];
const uint8_t *iz_embedded_addon_standin(size_t *size) {
    *size = (uintptr_t)iz_addon_standin_end - (uintptr_t)iz_addon_standin_start;
    return iz_addon_standin_start;
}
