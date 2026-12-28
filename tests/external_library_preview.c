// SPDX-License-Identifier: GPL-2.0-or-later
#define main unused_library_preview_main
#include "browser.c"
#undef main
#include "frame_copy.h"
#include <assert.h>
#include <stdatomic.h>
typedef unsigned Thread;
#include "external_library_state.h"
#include "usb_import.h"
#include "usb_prepare.h"
#include "layered/session.h"
typedef struct { ExternalLibrary external; IzLayeredSession layered; Dialog dialog; bool recovery_retry; } Preview;
static uint64_t ticks;
static uint64_t armGetSystemTick(void) { return ticks; }
static uint64_t armNsToTicks(uint64_t ns) { return ns; }
#define Browser Preview
#include "external_preview_functions.inc"
#undef Browser

bool iz_usb_prepare_candidate(const char *name) { return !strcmp(name, "Mario.nsp"); }

bool iz_usb_unfinished_name(const char *folder, const char *name) {
    return !strcmp(folder,"/Games/Switch1") && !strcmp(name,".unpacking-archive-1234567890abcdef-1");
}

static void render(Preview *b, const char *name) {
    draw_background(false); // Match the full browser redraw before painting each dialog.
    draw_external_library(b);
    footer_count = 0;
    collect_external_footer(b);
    int total = 0;
    for (unsigned i = 0; i < footer_count; ++i)
        total += shortcut_width(footer_shortcuts[i].key, footer_shortcuts[i].label);
    assert(footer_count >= 2 && total + 12 * (int)(footer_count - 1) <= 1792);
    paint_footer();
    uint16_t screen_x[WIDTH];
    uint32_t *target = malloc(WIDTH * HEIGHT * sizeof(*target));
    assert(target);
    for (int w = WIDTH; w >= 1280; w -= WIDTH - 1280) {
        const int h = w * 9 / 16;
        for (int x = 0; x < w; x++) screen_x[x] = x * WIDTH / w;
        copy_frame((unsigned char *)target, w * sizeof(*target), w, h, pixels, screen_x, NULL);
        char filename[96];
        snprintf(filename, sizeof filename, "%s-%dp.rgba", name, h);
        FILE *file = fopen(filename, "wb");
        assert(file && fwrite(target, sizeof(*target), (size_t)w*h, file) == (size_t)w*h && !fclose(file));
    }
    free(target);
}

int main(void) {
    pixels = calloc(WIDTH * HEIGHT, sizeof(*pixels));
    assert(pixels);
    Entry installed = {.name=IZ_USB_SD_LIBRARY "/Mario - RomFS", .layered_only=true, .loose=true};
    assert(!strcmp(entry_type(&installed), "RomFS"));
    Preview b = {.dialog=DIALOG_EXTERNAL_SOURCES};
    b.external.source_row=LIBRARY_SOURCE_PC;
    render(&b,"pc-auto");
    strcpy(b.external.pc_address,"192.168.123.123:65535");
    render(&b,"sources");
    IzExternalGame games[9] = {0};
    for (unsigned i=0; i<9; ++i) {
        games[i].kind=1;
        games[i].title=UINT64_C(0x0100000000010000)+i*4096;
        games[i].image_bytes=UINT64_C(7310255112)+i*1048576u;
        snprintf(games[i].folder,sizeof games[i].folder,"/Library/Test game %u",i+1);
    }
    strcpy(games[0].folder,"/Library/A prepared game with an exceptionally long folder name that has to end inside its own row without touching the arrow");
    b.dialog=DIALOG_EXTERNAL_GAMES;
    b.external.kind=IZ_EXTERNAL_PC;
    strcpy(b.external.resolved,b.external.pc_address);
    b.external.items=games; b.external.count=9;
    UsbFileRow streams[]={{"/Party.nsp",1234567890ULL,false},{"/Example.nup.001",3221225472ULL,false}};
    b.external.archives=(UsbDirectory){streams,2,2};
    b.external.count=1;
    b.external.selected=1;
    render(&b,"pc-direct");
    b.external.archives=(UsbDirectory){0};
    b.external.count=9;
    b.external.selected=0;
    strcpy(b.external.message,"9 games  ·  2 incomplete or unsupported");
    render(&b,"games");
    b.external.count=0;
    strcpy(b.external.message,"0 games  ·  2 incomplete or unsupported");
    render(&b,"incomplete");
    strcpy(b.external.message,"Scan: Check PC Link on your computer. Press B, then Y to set the PC address. (110)");
    render(&b,"disconnected");
    ExternalLibraryJob job={.kind=IZ_EXTERNAL_PC,.chosen=games[0],.needs_grant=true,.observed={88433,14}};
    b.external.review=&job;
    render(&b,"allow-once");
    job.needs_grant=false;
    job.speed=(IzExternalSpeed){.measured=true,.link=IZ_EXT_LINK_WIFI,.mib_per_sec=6.4};
    b.layered.metadata.kind=3;
    strcpy(b.layered.name,"A prepared game with an exceptionally long title that needs to be clipped in the subtitle area");
    render(&b,"read-performance");
    b.external.review=NULL;
    b.external.kind=IZ_EXTERNAL_USB;
    strcpy(b.external.usb_volume, "exFAT · 465.8 GiB · Ready · 24 fragments (last index)");
    UsbFileRow archives[] = {{"/Dumps/Mario.nsp",4294967295ULL,false},
                            {"/Wonder.nup.001",4294967295ULL,false}};
    b.external.count=1;
    b.external.archives=(UsbDirectory){archives,2,2};
    b.external.selected=1;
    b.external.message[0]=0;
    render(&b,"usb-drive");
    b.external.archives=(UsbDirectory){0};
    b.external.count=b.external.selected=0;
    strcpy(b.external.file_path, "/Games");
    b.external.source_row=LIBRARY_SOURCE_USB_FILES;
    UsbFileRow files[] = {{"Prepared titles",0,true},{"Zelda",0,true},
                          {"Mario.nsp",4294967295ULL,false},{"Wonder.nup.001",4294967295ULL,false}};
    b.external.files=(UsbDirectory){files,4,4};
    b.external.file_selected=1;
    b.external.message[0]=0;
    render(&b,"usb-files");
    b.external.file_selected=2;
    render(&b,"usb-archive");
    ExternalLibraryJob preparing = {.file_action=USB_FILE_PREPARE_SWITCH,.copy_name="Mario.nsp"};
    atomic_store(&preparing.copied, 134217728);
    atomic_store(&preparing.copy_total, 268435456);
    atomic_store(&preparing.prepare_phase, USB_PREPARE_SD_WRITE);
    atomic_store(&preparing.prepare_bytes_per_second, 10485760);
    b.external.job=&preparing;
    render(&b,"usb-preparation");
    atomic_store(&preparing.prepare_phase, USB_PREPARE_SD_FLUSH);
    ticks = armNsToTicks(8000000000);
    render(&b,"usb-waiting-for-write");
    ticks = 0;
    b.external.job=NULL;
    b.external.files=(UsbDirectory){0};
    strcpy(b.external.message,"This folder is empty.");
    render(&b,"usb-empty");
    UsbFileRow unfinished[] = {{".unpacking-archive-1234567890abcdef-1",0,true}};
    strcpy(b.external.file_path,"/Games/Switch1");
    b.external.files=(UsbDirectory){unfinished,1,1};
    b.external.file_selected=0;
    render(&b,"usb-unfinished");
    b.external.delete_confirmation=true;
    render(&b,"usb-remove-confirm");
    b.external.delete_confirmation=false;
    b.external.mod_picker=true;
    strcpy(b.external.file_path,"/Mods");
    strcpy(b.external.mod_game,"Super Mario Odyssey");
    strcpy(b.external.message,"Mod installed. Enable it from Mods.");
    UsbFileRow mods[] = {{"Costumes",0,true},{"Classic colors.zip",2379340,false},{"Retro textures.7z",8279340,false}};
    b.external.files=(UsbDirectory){mods,3,3};
    b.external.file_selected=1;
    render(&b,"usb-mods");
    ExternalLibraryJob installing = {.file_action=USB_FILE_IMPORT_MOD,.copy_name="Classic colors.zip"};
    atomic_store(&installing.mod_installing, true);
    b.external.job=&installing;
    render(&b,"usb-mod-install");
    free(pixels);
    return 0;
}
