// SPDX-License-Identifier: GPL-2.0-only
// All MTP IPC and DMA stay on the receiver thread. The library can own
// the service separately for an opt-in USB presence check.
#include <switch.h>
static _Alignas(4096) u8 status_page[4096]={4,0,1,0x20},cancel_page[4096];
static atomic_flag occupied=ATOMIC_FLAG_INIT;

// A host cannot assign an address until we present a device. This separate
// vendor interface exposes no data endpoints or file operations. Its product
// ID differs from MTP so the host does not cache it as a portable device.
static bool link_open;
void br_usb_link_close(void) {
    if(!link_open) return;
    usbDsDisable();
    usbDsExit();
    link_open=false;
    atomic_flag_clear(&occupied);
}

static bool open_link(void) {
    if(atomic_flag_test_and_set(&occupied)) return false;
    if(R_FAILED(usbDsInitialize())) goto failed;
    const u16 lang=0x0409;
    u8 lang_id,model;
    if(R_FAILED(usbDsAddUsbLanguageStringDescriptor(&lang_id,&lang,1)) ||
       R_FAILED(usbDsAddUsbStringDescriptor(&model,PRODUCT " USB link"))) goto cleanup;
    struct usb_device_descriptor dev={18,USB_DT_DEVICE,0x200,0,0,0,64,0x1209,0x0002,0x100,0,model,0,1};
    if(R_FAILED(usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_High,&dev))) goto cleanup;
    dev.bcdUSB=0x110;
    if(R_FAILED(usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Full,&dev))) goto cleanup;
    UsbDsInterface *iface;
    if(R_FAILED(usbDsRegisterInterface(&iface))) goto cleanup;
    struct usb_interface_descriptor it={9,USB_DT_INTERFACE,iface->interface_index,0,0,0xff,0,0,0};
    if(R_FAILED(usbDsInterface_AppendConfigurationData(iface,UsbDeviceSpeed_High,&it,sizeof it)) ||
       R_FAILED(usbDsInterface_AppendConfigurationData(iface,UsbDeviceSpeed_Full,&it,sizeof it)) ||
       R_FAILED(usbDsInterface_EnableInterface(iface)) || R_FAILED(usbDsEnable())) goto cleanup;
    link_open=true;
    return true;
cleanup:
    usbDsExit();
failed:
    atomic_flag_clear(&occupied);
    return false;
}

BrUsbLink br_usb_link_poll(void) {
    if(!link_open && !open_link()) return BR_USB_UNAVAILABLE;
    UsbState state;
    if(R_FAILED(usbDsGetState(&state))) {
        br_usb_link_close();
        return BR_USB_UNAVAILABLE;
    }
    // Charging, a bus reset, and suspension alone cannot identify a host.
    if(state==UsbState_Address || state==UsbState_Configured) return BR_USB_HOST;
    return state==UsbState_Detached ? BR_USB_DETACHED : BR_USB_UNKNOWN;
}

typedef struct {
    Inbox *inbox;
    UsbDsInterface *intf;
    UsbDsEndpoint *in,*out,*events,*pending;
    bool opened,enabled,quarantine,transport_error;
    u32 urb;
} Bus;
static u64 now_ms(void) { return armTicksToNs(armGetSystemTick())/1000000; }

static void finish(Bus *p) {
    if(p->pending) {
        UsbDsEndpoint *ep=p->pending;
        UsbDsReportData report={0};
        usbDsEndpoint_Cancel(ep);
        Result wait=eventWait(&ep->CompletionEvent,500000000ULL);
        if(R_SUCCEEDED(wait)) {
            eventClear(&ep->CompletionEvent);
            wait=usbDsEndpoint_GetReportData(ep,&report);
        }
        bool found=false;
        if(R_SUCCEEDED(wait) && report.report_count<=8)
            for(unsigned i=0;i<report.report_count;i++) if(report.report[i].id==p->urb) found=true;
        if(!found) p->quarantine=true;
        p->pending=NULL;
    }
    if(p->enabled) usbDsDisable();
    if(p->opened) usbDsExit();
}

#define TRY(label,expr) do { Result result=(expr); if (R_FAILED(result)) { \
    char msg[112]; snprintf(msg,sizeof msg,"%s failed (0x%08X).",label,(unsigned)result); \
    p->inbox->note(p->inbox->ctx,msg); return false; } } while(0)
static bool start(Bus *p) {
    TRY("Open usb:ds",usbDsInitialize());
    p->opened=true;
    const u16 lang=0x0409;
    u8 lang_id,maker,model,serial,desc;
    TRY("Language",usbDsAddUsbLanguageStringDescriptor(&lang_id,&lang,1));
    TRY("Manufacturer",usbDsAddUsbStringDescriptor(&maker,"IZMYSH"));
    TRY("Product",usbDsAddUsbStringDescriptor(&model,PRODUCT));
    TRY("Serial",usbDsAddUsbStringDescriptor(&serial,p->inbox->download?SHARE_SERIAL:SERIAL));
    TRY("Interface name",usbDsAddUsbStringDescriptor(&desc,"MTP"));
    struct usb_device_descriptor dev={18,USB_DT_DEVICE,0x200,0,0,0,64,0x1209,0x0001,0x100,maker,model,serial,1};
    TRY("USB 2 descriptor",usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_High,&dev));
    dev.bcdUSB=0x110;
    TRY("Full speed descriptor",usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Full,&dev));
    static const u8 bos[]={5,15,22,0,2,7,16,2,2,0,0,0,10,16,3,0,14,0,3,0,0,0};
    dev.bcdUSB=0x300; dev.bMaxPacketSize0=9;
    bool ss=R_SUCCEEDED(usbDsSetBinaryObjectStore(bos,sizeof bos)) &&
            R_SUCCEEDED(usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Super,&dev));
    TRY("Register interface",usbDsRegisterInterface(&p->intf));
    const u8 index=p->intf->interface_index;
    struct usb_interface_descriptor it={9,USB_DT_INTERFACE,index,0,3,6,1,1,desc};
    struct usb_endpoint_descriptor eps[]={
        {7,USB_DT_ENDPOINT,0x81+index,USB_TRANSFER_TYPE_BULK,64,0},
        {7,USB_DT_ENDPOINT,1+index,USB_TRANSFER_TYPE_BULK,64,0},
        {7,USB_DT_ENDPOINT,0x82+index,USB_TRANSFER_TYPE_INTERRUPT,24,6}
    };
    UsbDeviceSpeed speeds[]={UsbDeviceSpeed_Full,UsbDeviceSpeed_High,UsbDeviceSpeed_Super};
    for(unsigned s=0;s<(ss?3u:2u);s++) {
        eps[0].wMaxPacketSize=eps[1].wMaxPacketSize=s==2?1024:s==1?512:64;
        TRY("Interface descriptor",usbDsInterface_AppendConfigurationData(p->intf,speeds[s],&it,9));
        for(unsigned e=0;e<3;e++) {
            TRY("Endpoint descriptor",usbDsInterface_AppendConfigurationData(p->intf,speeds[s],&eps[e],7));
            if(s==2) {
                struct usb_ss_endpoint_companion_descriptor c={6,USB_DT_SS_ENDPOINT_COMPANION,0,0,e==2?24:0};
                TRY("SuperSpeed companion",usbDsInterface_AppendConfigurationData(p->intf,speeds[s],&c,6));
            }
        }
    }
    TRY("Bulk IN",usbDsInterface_RegisterEndpoint(p->intf,&p->in,eps[0].bEndpointAddress));
    TRY("Bulk OUT",usbDsInterface_RegisterEndpoint(p->intf,&p->out,eps[1].bEndpointAddress));
    TRY("Interrupt IN",usbDsInterface_RegisterEndpoint(p->intf,&p->events,eps[2].bEndpointAddress));
    TRY("Enable interface",usbDsInterface_EnableInterface(p->intf));
    TRY("Enable USB",usbDsEnable());
    p->enabled=true;
    p->inbox->note(p->inbox->ctx,"Connect a USB data cable to the computer.");
    UsbState state;
    while(!stopped(p->inbox)) {
        TRY("Read USB state",usbDsGetState(&state));
        if(state==UsbState_Configured) {
            UsbDeviceSpeed speed;
            TRY("USB speed",usbDsGetSpeed(&speed));
            p->inbox->packet_size=speed>=UsbDeviceSpeed_Super?1024:speed==UsbDeviceSpeed_High?512:64;
            p->inbox->note(p->inbox->ctx,"Waiting for the computer to open MTP.");
            return true;
        }
        svcSleepThread(50000000);
    }
    return false;
}

static bool control(Bus *p) {
    if(!eventActive(&p->intf->SetupEvent) || R_FAILED(eventWait(&p->intf->SetupEvent,0))) return true;
    eventClear(&p->intf->SetupEvent);
    struct usb_control_setup setup={0};
    TRY("Control request",usbDsInterface_GetSetupPacket(p->intf,&setup,sizeof setup));
    u32 id;
    if(setup.bmRequestType==0xa1 && setup.bRequest==0x67 && setup.wLength>=4) {
        TRY("Device status",usbDsInterface_CtrlInPostBufferAsync(p->intf,status_page,4,&id));
    } else if(setup.bmRequestType==0x21 && (setup.bRequest==0x64 || setup.bRequest==0x66)) {
        if(setup.bRequest==0x64 && setup.wLength==6)
            TRY("Cancel",usbDsInterface_CtrlOutPostBufferAsync(p->intf,cancel_page,6,&id));
        p->inbox->note(p->inbox->ctx,"Computer cancelled MTP. Reopen USB to reconnect.");
        return false;
    } else TRY("Unsupported control request",usbDsInterface_StallCtrl(p->intf));
    return true;
}

static bool exchange(void *ctx,bool sending,uint8_t *bytes,size_t n,size_t *got,bool idle) {
    Bus *p=ctx;
    p->transport_error=true;
    UsbDsEndpoint *ep=sending?p->in:p->out;
    if(stopped(p->inbox) || !control(p)) return false;
    TRY("Post USB request",usbDsEndpoint_PostBufferAsync(ep,bytes,n,&p->urb));
    p->pending=ep;
    u64 began=now_ms();
    while(!stopped(p->inbox)) {
        Result rc=eventWait(&ep->CompletionEvent,50000000ULL);
        if(rc==KERNELRESULT(TimedOut)) {
            UsbState state;
            TRY("Read USB state",usbDsGetState(&state));
            if(state!=UsbState_Configured || (!idle && now_ms()-began>=20000)) {
                p->inbox->note(p->inbox->ctx,"USB disconnected or timed out.");
                return false;
            }
            if(!control(p)) return false;
            continue;
        }
        TRY("USB completion",rc);
        eventClear(&ep->CompletionEvent);
        UsbDsReportData report={0};
        TRY("USB report",usbDsEndpoint_GetReportData(ep,&report));
        if(report.report_count>8) { p->transport_error=false; return false; }
        bool found=false;
        for(unsigned i=0;i<report.report_count;i++) if(report.report[i].id==p->urb) found=true;
        if(!found) { p->transport_error=false; return false; }
        p->pending=NULL;
        u32 received=0;
        TRY("USB result",usbDsParseReportData(&report,p->urb,NULL,&received));
        *got=received;
        p->transport_error=false;
        return received<=n;
    }
    return false;
}
#undef TRY

static bool run_device(void *ctx,const char *directory,const atomic_bool *stop,
                       BrMtpAccept accept,BrMtpNote note,const char *share) {
    if(!stop || !note || !directory || atomic_load(stop)) return false;
    if(atomic_flag_test_and_set(&occupied)) {
        note(ctx,"USB is busy. Reopen BreRun if a previous transfer was interrupted.");
        return false;
    }
    Inbox in={.ctx=ctx,.stop=stop,.accept=accept,.note=note,.io=exchange};
    snprintf(in.label,sizeof in.label,"BreRun Inbox - %.40s",directory);
    if((accept || share) && !(in.receipts=calloc(share?1:RECEIPTS,sizeof *in.receipts))) {
        note(ctx,"Not enough memory to start USB transfers.");
        atomic_flag_clear(&occupied);
        return false;
    }
    if(share && !prepare_download(&in,share,directory)) {
        note(ctx,"Cannot open the backup ZIP. Check the SD card or try Wi-Fi.");
        free(in.receipts);
        atomic_flag_clear(&occupied);
        return false;
    }
    Bus bus={.inbox=&in};
    in.bus=&bus;
    if(start(&bus)) {
        while(!stopped(&in) && transaction(&in)) {}
        if(!stopped(&in) && !bus.transport_error)
            note(ctx,"Incomplete or invalid MTP transfer. Reopen USB to reconnect.");
    }
    finish(&bus);
    if(in.download) fclose(in.download);
    free(in.receipts);
    // Do not submit an unconfirmed DMA page again, even in a new session.
    if(!bus.quarantine) atomic_flag_clear(&occupied);
    else note(ctx,"USB did not confirm shutdown. Reopen BreRun before using USB.");
    return stopped(&in) && !bus.quarantine;
}

bool br_mtp_run(void *ctx,const char *directory,const atomic_bool *stop,BrMtpAccept accept,BrMtpNote note) {
    return run_device(ctx,directory,stop,accept,note,NULL);
}

bool br_mtp_share(void *ctx,const char *path,const char *name,const atomic_bool *stop,BrMtpNote note) {
    return path && run_device(ctx,name,stop,NULL,note,path);
}
