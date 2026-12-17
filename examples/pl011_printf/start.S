.section .text.start, "ax"
.global _start
.type _start, %function
_start:
    ldr x0, =__stack_top
    mov sp, x0

    adr x0, __bss_start
    adr x1, __bss_end
1:
    cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b

2:
    bl main
    cbnz w0, 3f
    hlt #0
3:
    hlt #1
.size _start, . - _start
