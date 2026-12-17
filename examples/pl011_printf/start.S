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
#ifdef EL0_SVC_DEMO
    adr x0, vectors
    msr vbar_el1, x0
    ldr x0, =__el0_stack_top
    msr sp_el0, x0
    adr x0, user_main
    msr elr_el1, x0
    msr spsr_el1, xzr         // AArch64 EL0t
    eret

user_main:
#endif
    bl main
    cbnz w0, failed
    hlt #0
failed:
    hlt #1
.size _start, . - _start

#ifdef EL0_SVC_DEMO
handle_svc:
    mrs x0, esr_el1
    movz w1, #1
    movk w1, #0x5600, lsl #16 // AArch64 SVC #1
    cmp x0, x1
    b.ne failed
    mov w0, #42
    eret

.section .text.vectors, "ax"
.balign 2048
vectors:
    .space 0x400
    b handle_svc               // Lower EL, AArch64, synchronous
    .space 0x3fc
#endif
