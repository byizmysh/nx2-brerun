#pragma once
#include <stddef.h>
#include <stdint.h>

/* Immutable release resources. No SD companion or installation write is needed. */
#define BR_OVERLAY32_BYTES 311366u
const uint8_t *iz_embedded_overlay32(size_t *size);
const uint8_t *iz_embedded_standin(size_t *size);
const uint8_t *iz_embedded_device_standin(size_t *size);
const uint8_t *iz_embedded_addon_standin(size_t *size);
