// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "direct_vp9.h"
#include <stdbool.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
// One lane per chroma sample. Widen before multiplication and round
// exactly once, matching the SDK texture path, including out-of-range Y.
typedef struct { int32x4_t lo,hi; } BrPair;
static inline BrPair br_mul(int16x8_t v,int16_t x) {
    return (BrPair){vmull_n_s16(vget_low_s16(v),x),vmull_n_s16(vget_high_s16(v),x)};
}
static inline uint8x8_t br_clip(BrPair a,BrPair b) {
    int16x8_t t=vcombine_s16(vrshrn_n_s32(vaddq_s32(a.lo,b.lo),8),
                            vrshrn_n_s32(vaddq_s32(a.hi,b.hi),8));
    return vqmovun_s16(t);
}
static inline uint8x16_t br_zip_color(BrPair even,BrPair odd,BrPair color) {
    uint8x8x2_t z=vzip_u8(br_clip(even,color),br_clip(odd,color));
    return vcombine_u8(z.val[0],z.val[1]);
}
static inline int16x8_t br_offset(uint8x8_t v,uint8_t center) {
    return vreinterpretq_s16_u16(vsubl_u8(v,vdup_n_u8(center)));
}
#endif

// Input is validated by the upload queue. Two rows share the same U/V
// samples. Narrow images and row tails use the scalar reference math.
static inline uint32_t br_limit8(int x) {
    return x<=0 ? 0u : x>=65280 ? 255u : (uint32_t)x>>8;
}
static void br_pack_planar(uint32_t *out,const BrVP9Picture *f,
                           unsigned w,unsigned h,bool bgr) {
    const bool hd=h>=720;
    for (unsigned j=0;j<h;j+=2) {
        const uint8_t *y=f->plane[0]+(size_t)j*f->pitch[0];
        const uint8_t *u=f->plane[1]+(size_t)(j/2)*f->pitch[1];
        const uint8_t *v=f->plane[2]+(size_t)(j/2)*f->pitch[2];
        unsigned i=0;
#if defined(__ARM_NEON)
        for (;i+16<=w;i+=16) {
            int16x8_t uu=br_offset(vld1_u8(u+i/2),128), vv=br_offset(vld1_u8(v+i/2),128);
            BrPair r=br_mul(vv,hd?459:409), b=br_mul(uu,hd?541:516);
            BrPair g=br_mul(uu,hd?-55:-100);
            g.lo=vmlal_n_s16(g.lo,vget_low_s16(vv),hd?-136:-208);
            g.hi=vmlal_n_s16(g.hi,vget_high_s16(vv),hd?-136:-208);
            for (unsigned row=0;row<2;row++) {
                uint8x8x2_t l=vld2_u8(y+row*f->pitch[0]+i);
                BrPair e=br_mul(br_offset(l.val[0],16),298), o=br_mul(br_offset(l.val[1],16),298);
                uint8x16x4_t rgba;
                rgba.val[0]=br_zip_color(e,o,bgr?b:r);
                rgba.val[1]=br_zip_color(e,o,g);
                rgba.val[2]=br_zip_color(e,o,bgr?r:b);
                rgba.val[3]=vdupq_n_u8(255);
                vst4q_u8((uint8_t *)(out+row*w+i),rgba);
            }
        }
#endif
        for (;i<w;i+=2) {
            const int a=u[i/2]-128,c=v[i/2]-128;
            const int r=(hd?459:409)*c,b=(hd?541:516)*a;
            const int g=hd ? -55*a-136*c : -100*a-208*c;
            for (unsigned row=0;row<2;row++) for (unsigned k=0;k<2;k++) {
                int l=298*(y[row*f->pitch[0]+i+k]-16)+128;
                out[row*w+i+k]=0xff000000u|br_limit8(l+(bgr?b:r))|
                        (br_limit8(l+g)<<8)|(br_limit8(l+(bgr?r:b))<<16);
            }
        }
        out+=2*w;
    }
}
