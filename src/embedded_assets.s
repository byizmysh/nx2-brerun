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

.section .note.GNU-stack, ""
