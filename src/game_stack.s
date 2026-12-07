    .section .text.iz_stack_enter, "ax", %progbits
    .global iz_stack_enter
    .type iz_stack_enter, %function
iz_stack_enter:
    mov sp, x0
    mov x29, xzr
    mov w0, w1
    b nx2_start
    .size iz_stack_enter, .-iz_stack_enter
    .section .note.GNU-stack, "", %progbits
