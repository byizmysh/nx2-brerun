#pragma once
#include <stddef.h>
#include <stdint.h>

/* Immutable release resources. No SD companion or installation write is needed. */
const uint8_t *iz_embedded_standin(size_t *size);
const uint8_t *iz_embedded_device_standin(size_t *size);
