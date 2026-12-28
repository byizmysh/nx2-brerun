.section .rodata.iz_standin, "a"
.balign 16
.global iz_standin_start
.global iz_standin_end
iz_standin_start:
.incbin "brerun-standin.bin"
iz_standin_end:

.section .rodata.iz_device_standin, "a"
.balign 16
.global iz_device_standin_start
.global iz_device_standin_end
iz_device_standin_start:
.incbin "brerun-device.bin"
iz_device_standin_end:

.section .rodata.iz_addon_standin, "a"
.balign 16
.global iz_addon_standin_start
.global iz_addon_standin_end
iz_addon_standin_start:
.incbin "brerun-addon.bin"
iz_addon_standin_end:

.section .rodata.iz_overlay32, "a"
.balign 16
.global iz_overlay32_start
.global iz_overlay32_end
iz_overlay32_start:
.incbin "brerun-ovl32.bin"
iz_overlay32_end:

.section .note.GNU-stack, ""

.section .rodata.br_hb, "a"
.balign 16
.global br_hb_start, br_hb_end, br_hb_icon, br_hb_icon_end
br_hb_start:
.incbin "br-hb.nro"
br_hb_end:
br_hb_icon:
.incbin "nx2-brerun-icon.jpg"
br_hb_icon_end:
