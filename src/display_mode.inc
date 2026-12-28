// SPDX-License-Identifier: GPL-2.0-only
// Called on the UI thread only. No display service traffic on normal frames.
static atomic_bool display_changed;
static int requested_width(void) {
    s32 w=0,h=0;
    u64 total=0,used=0;
    br_tv_ui=appletGetOperationMode()==AppletOperationMode_Console;
    if (!br_tv_ui ||
        R_FAILED(appletGetDefaultDisplayResolution(&w,&h)) ||
        R_FAILED(svcGetInfo(&total,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0)) ||
        R_FAILED(svcGetInfo(&used,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0))) return WIDTH;
    return br_display_target(true,w,h,total,used);
}

static Result open_surface(Framebuffer *fb,int *width,int *height,uint16_t *map) {
    Result rc;
    do {
        *height=*width*9/16;
        *fb=(Framebuffer){0};
        rc=framebufferCreate(fb,nwindowGetDefault(),*width,*height,PIXEL_FORMAT_RGBA_8888,2);
        if (R_SUCCEEDED(rc)) {
            rc=framebufferMakeLinear(fb);
            if (R_SUCCEEDED(rc)) {
                if (*width<WIDTH)
                    for (int i=0;i<*width;i++) map[i]=(uint16_t)(i*WIDTH / *width);
                return rc;
            }
            framebufferClose(fb);
        }
        *width=br_next_surface(*width);
    } while (*width);
    return rc;
}
