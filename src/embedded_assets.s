.section .rodata.iz_standin, "a"
.balign 16
.global iz_standin_start
.global iz_standin_end
iz_standin_start:
.incbin "brerun-standin.bin"
iz_standin_end:

.section .note.GNU-stack, ""
