#include "embedded_assets.h"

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

