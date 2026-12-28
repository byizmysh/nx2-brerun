// SPDX-License-Identifier: GPL-2.0-only
// Exercise transport cancellation through the real blocking worker.
#include <assert.h>
#include "../src/br_mtp.c"
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef unsigned Result, UsbState, UsbDeviceSpeed, PadState;
typedef struct {int active;} Event;
typedef struct {unsigned interface_index; Event SetupEvent;} UsbDsInterface;
typedef struct {Event CompletionEvent;} UsbDsEndpoint;
typedef struct {struct {unsigned id;} report[8]; unsigned report_count;} UsbDsReportData;
struct usb_device_descriptor {unsigned a,b,bcdUSB,d,e,f,bMaxPacketSize0,j,k,l,m,n,o,p;};
struct usb_interface_descriptor {unsigned a,b,c,d,e,f,g,h,i;};
struct usb_endpoint_descriptor {unsigned a,b,bEndpointAddress,d,wMaxPacketSize,f;};
struct usb_ss_endpoint_companion_descriptor {unsigned a,b,c,d,e;};
struct usb_control_setup {unsigned bmRequestType,bRequest,wLength;};
enum {UsbDeviceSpeed_Full,UsbDeviceSpeed_High,UsbDeviceSpeed_Super,
 UsbState_Detached=0,UsbState_Attached,UsbState_Powered,UsbState_Default,UsbState_Address,UsbState_Configured,UsbState_Suspended,
 USB_DT_DEVICE=1,USB_DT_INTERFACE=4,USB_DT_ENDPOINT, USB_TRANSFER_TYPE_BULK, USB_TRANSFER_TYPE_INTERRUPT,
 USB_DT_SS_ENDPOINT_COMPANION, HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_Plus=4,HidNpadStyleSet_NpadStandard};
#define R_SUCCEEDED(rc) ((rc)==0)
#define R_FAILED(rc) ((rc)!=0)
#define KERNELRESULT(x) 0x1234u
static UsbDsInterface intf;
static UsbDsEndpoint ends[3];
static unsigned opens,closes,posts,stops,cancels,ep,_mock_bytes,tag,usbstate=5;
static bool pending_done, fail_stop, fail_setup, fail_state;
static u64 ms;
#define armTicksToNs(v) (v)
#define armGetSystemTick() (ms*1000000)
#define usbDsInitialize() (++opens,ep=0,0u)
#define usbDsExit() (++closes)
#define usbDsDisable() (++stops)
#define usbDsEnable() 0
#define usbDsRegisterInterface(out) (*(out)=&intf,0)
#define usbDsInterface_RegisterEndpoint(p,out,addr) (assert(ep<3),*(out)=&ends[ep++],0)
#define usbDsAddUsbLanguageStringDescriptor(i,l,n) ((void)(l),*(i)=0,0)
#define usbDsAddUsbStringDescriptor(i,s) (*(i)=1,0)
#define usbDsSetUsbDeviceDescriptor(speed,d) ((void)(d),fail_setup?3:0)
#define usbDsSetBinaryObjectStore(a,b) ((void)(a),0)
#define usbDsInterface_AppendConfigurationData(i,s,b,n) ((void)(s),(void)(b),0)
#define usbDsInterface_EnableInterface(i) 0
#define usbDsGetState(out) (*(out)=usbstate,fail_state?1:0)
#define usbDsEndpoint_Cancel(eptr) ((void)(eptr),++cancels)
#define usbDsEndpoint_GetReportData(ep,r) ((r)->report_count=1,(r)->report[0].id=tag,0)
#define usbDsParseReportData(r,u,a,out) (assert((r)->report[0].id==(u)),*(out)=_mock_bytes,0)
#define usbDsInterface_GetSetupPacket(a,b,c) 0
#define usbDsInterface_CtrlInPostBufferAsync(i,data,n,out) ((void)(data),*(out)=0,0)
#define usbDsInterface_StallCtrl(i) 0
#define eventClear(e) (pending_done=false)
#define eventActive(e) false
#define usbDsGetSpeed(p) (*(p)=UsbDeviceSpeed_High,0)
#define usbDsInterface_CtrlOutPostBufferAsync usbDsInterface_CtrlInPostBufferAsync
#define svcSleepThread(ns) (ms+=(ns)/1000000)
static atomic_bool stop;
static bool unplug;
static Result usbDsEndpoint_PostBufferAsync(UsbDsEndpoint *end,void *buf,size_t n,u32 *id) {
    assert(end && !((uintptr_t)buf%4096) && n<=BULK);
    *id=++tag;
    ++posts;
    if(posts==1) {
        uint32_t cmd[4]={16,0x10020001,0,7};
        memcpy(buf,cmd,16);
        _mock_bytes=16;
        pending_done=true;
    } else if(posts==2) {
        assert(end==ends && n==12 && ((uint8_t *)buf)[6]==1);
        _mock_bytes=n;
        pending_done=true;
    }
    return 0;
}
static Result eventWait(Event *ev,u64 timeout) {
    assert(ev && timeout<=500000000);
    if(pending_done) return 0;
    if(timeout==500000000 && !fail_stop) return 0;
    if(unplug) usbstate=0;
    else atomic_store(&stop,true);
    return KERNELRESULT(TimedOut);
}
#include "../src/br_mtp_usb.inc"

static void note(void *ctx,const char *msg) { (void)ctx; assert(msg[0]); }
static void check_link(void) {
    fail_setup=true;
    assert(br_usb_link_poll()==BR_USB_UNAVAILABLE && opens==closes);
    fail_setup=false;
    for (usbstate=UsbState_Detached;usbstate<=UsbState_Suspended;usbstate++) {
        BrUsbLink status=br_usb_link_poll();
        if (usbstate==UsbState_Address || usbstate==UsbState_Configured) assert(status==BR_USB_HOST);
        else if (usbstate==UsbState_Detached) assert(status==BR_USB_DETACHED);
        else assert(status==BR_USB_UNKNOWN);
    }
    assert(!ep && !posts && opens==closes+1);
    assert(!br_mtp_run(NULL,"Games",&stop,NULL,note) && !posts);
    fail_state=true;
    assert(br_usb_link_poll()==BR_USB_UNAVAILABLE && opens==closes);
    fail_state=false;
    usbstate=UsbState_Configured;
    assert(br_usb_link_poll()==BR_USB_HOST);
    br_usb_link_close();
    br_usb_link_close();
    assert(opens==closes && stops==2 && !ep && !posts);
    stops=0;
}
int main(void) {
    check_link();
    fail_setup=true;
    assert(!br_mtp_run(NULL,"Games",&stop,NULL,note));
    assert(!posts && opens==closes && !stops);
    fail_setup=false;
    assert(br_mtp_run(NULL,"Games",&stop,NULL,note));
    assert(posts==3 && opens==closes && stops==1 && cancels==1);
    atomic_store(&stop,false);
    unplug=true;
    assert(!br_mtp_run(NULL,"Games",&stop,NULL,note));
    assert(opens==closes && stops==2 && cancels==2);
    unplug=false;
    usbstate=5;
    fail_stop=true;
    assert(!br_mtp_run(NULL,"Games",&stop,NULL,note));
    assert(opens==closes && stops==3 && cancels==3);
    atomic_store(&stop,false);
    unsigned previous=opens;
    assert(!br_mtp_run(NULL,"Games",&stop,NULL,note));
    assert(previous==opens && br_usb_link_poll()==BR_USB_UNAVAILABLE && previous==opens);
    puts("PASS USB transport startup, cancellation, reconnect, unplug and DMA quarantine");
}
