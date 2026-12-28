"""Apply the same bounded FatFs chain walk to the read-only Direct runtime."""
from pathlib import Path


def configure_usb(target, change):
    # Both readers use ChaN's R0.16. Keep the runtime's own read-only ffconf.
    source = Path(__file__).resolve().parents[1] / "src/usb/fatfs/ff.c"
    (target / "fatfs/ff.c").write_bytes(source.read_bytes())
    usb = target / "usbms.c"
    change(usb, '    /* A cluster link map makes a seek in a big FAT32 file cheap.',
           '''    /* Only NoFatChain exFAT files have no links to follow. */
    if (f->size && !(g_fs.fs_type == FS_EXFAT && f->fil.obj.stat == 2)) {
''', '        DWORD want = 4096;')
    change(usb, '            if (lm != FR_NOT_ENOUGH_CORE || want > (1u << 22)) break;',
           '''            if (lm != FR_NOT_ENOUGH_CORE) {
                fail("Could not read the USB allocation chain");
                f_close(&f->fil);
                free(f);
                f = NULL;
                goto out;
            }
            if (want > (1u << 22)) break;''')
    change(usb, '    map_extents(f);', '''    map_extents(f);
    if (f->extent) {
        f->fil.cltbl = NULL;
        free(f->link_map);
        f->link_map = NULL;
    }''')
