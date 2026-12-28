// SPDX-License-Identifier: GPL-2.0-only
// Only the Direct VP9 object's setup calls use these observers. libounce
// unwinds and clears the decoder before returning a creation error, so
// capture the failing operation here. Leave every return value unchanged.
#include <switch/services/nv.h>
#define BR_VIDEO_STEP(name, params, args) \
    Result br_step_##name params { \
        Result rc=name args; \
        if (R_FAILED(rc)) nx2_log("[movie] VP9 setup " #name " rc=%x\n",(u64)rc); \
        return rc; \
    }
BR_VIDEO_STEP(gsvInitialize, (void), ())
BR_VIDEO_STEP(nvInitialize, (void), ())
BR_VIDEO_STEP(gsvOpenSync, (GsvSync *s), (s))
BR_VIDEO_STEP(viddecInitialize, (void), ())
BR_VIDEO_STEP(viddecMakeImagePreference,
    (GsvDecodeImagePreference *p,u32 w,u32 h,u32 format,ViddecTilingMode tiling), (p,w,h,format,tiling))
BR_VIDEO_STEP(viddecGetImagePoolSize,
    (const GsvDecodeImagePreference *p,u32 n,u64 *size,u64 *align), (p,n,size,align))
BR_VIDEO_STEP(viddecImagePoolCreate,
    (ViddecImagePool *pool,const GsvDecodeImagePreference *p,u32 n,void *addr,u64 bytes), (pool,p,n,addr,bytes))
BR_VIDEO_STEP(gsvGetCpuImageDescriptor, (u32 id,GsvCpuImageDescriptor *out), (id,out))
BR_VIDEO_STEP(viddecOpenDecoder, (ViddecDecoder *d), (d))
BR_VIDEO_STEP(viddecDecoderInitialize,
    (ViddecDecoder *d,const ViddecDecoderConfig *cfg,void *work,u64 bytes,const void *codec,size_t n),
    (d,cfg,work,bytes,codec,n))
BR_VIDEO_STEP(viddecDecoderRegisterImage, (ViddecDecoder *d,u32 i,u32 id), (d,i,id))
BR_VIDEO_STEP(viddecDecoderStart, (ViddecDecoder *d), (d))
#undef BR_VIDEO_STEP
