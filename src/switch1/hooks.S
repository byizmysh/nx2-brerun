    .text
    .macro route symbol
    .global \symbol
    .type \symbol, %function
\symbol:
    adrp x9, iz_switch1_active
    ldr w9, [x9, :lo12:iz_switch1_active]
    cbnz w9, 1f
    b nx2_\symbol
1:  b r129_\symbol
    .endm

    route __wrap___libnx_exception_entry
    route __wrap_svcBreak
    route __wrap_svcExitProcess
    route __wrap_svcReturnFromException
    route __wrap_abort
    route __wrap_svcExitThread
    .section .note.GNU-stack,"",%progbits
