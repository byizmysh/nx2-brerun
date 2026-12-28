// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stddef.h>
enum { BR_VP9_PADDING=64, BR_VP9_OUTPUTS=8 };
typedef struct {
    const uint8_t *plane[3];
    unsigned pitch[3];
} BrVP9Picture;
int br_sw_open(int width,int height,unsigned threads);
unsigned br_sw_threads(void);
unsigned br_sw_stats(unsigned *misses,unsigned *no_frame);
void br_sw_close(void);
void br_sw_flush(void);
// Supply BR_VP9_PADDING writable bytes after the packet. NULL/0 drains.
int br_sw_decode(uint8_t *data,size_t length,int64_t timestamp);
// One borrowed picture with its own PTS, zero if empty, negative on error.
// Each successful output holds the decoder frame until br_sw_release(slot).
int br_sw_receive(unsigned slot,BrVP9Picture *out,int64_t *pts);
void br_sw_release(unsigned slot);
