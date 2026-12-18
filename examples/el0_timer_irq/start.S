.text
.global _start
_start:
    // Four-level 4 KiB tables for code and three device pages.
    mov x0, #0x4000
    mov x1, #0x5003
    str x1, [x0]
    mov x0, #0x5000
    mov x1, #0x6003
    str x1, [x0]
    mov x0, #0x6000
    mov x1, #0x7003
    str x1, [x0]
    mov x1, #0x8003
    str x1, [x0, #16]
    mov x0, #0x7000
    mov x1, #0x4c3
    str x1, [x0]                    // Identity-mapped EL0/EL1 code and vectors

    mov x0, #0x8000
    movz x1, #0x0900, lsl #16
    add x1, x1, #0x447
    movk x1, #0x0060, lsl #48
    str x1, [x0]                    // VA 0x00400000 -> PL011 (EL0/EL1)
    movz x1, #0x0800, lsl #16
    add x1, x1, #0x407
    movk x1, #0x0060, lsl #48
    str x1, [x0, #8]                // VA 0x00401000 -> GICD (EL1)
    add x1, x1, #16, lsl #12
    str x1, [x0, #16]               // VA 0x00402000 -> GICC (EL1)

    adr x0, vectors
    msr vbar_el1, x0
    mov x0, #0x4000
    msr ttbr0_el1, x0
    movz x0, #16
    movk x0, #0x8090, lsl #16
    msr tcr_el1, x0
    mov x0, #0xff
    msr mair_el1, x0
    dsb sy
    mrs x0, sctlr_el1
    orr x0, x0, #1
    msr sctlr_el1, x0
    isb

    movz x10, #0x0040, lsl #16
    add x11, x10, #1, lsl #12
    add x12, x10, #2, lsl #12
    mov w0, #1
    str w0, [x11]                   // GICD_CTLR
    movz w0, #0x0800, lsl #16
    str w0, [x11, #0x100]           // GICD_ISENABLER0: virtual timer PPI 27
    mov w0, #0x80
    strb w0, [x11, #0x41b]          // GICD_IPRIORITYR27
    mov w0, #0xff
    str w0, [x12, #4]               // GICC_PMR
    mov w0, #1
    str w0, [x12]                   // GICC_CTLR

    mov w5, #0
    mov x0, #32
    msr cntv_tval_el0, x0
    mov x0, #1
    msr cntv_ctl_el0, x0
    adr x0, user_entry
    msr elr_el1, x0
    msr spsr_el1, xzr               // EL0t with IRQ unmasked
    eret

user_entry:
    mov w1, #128
wait_for_irq:
    cbnz w5, received_irq
    subs w1, w1, #1
    b.ne wait_for_irq
    b failed
received_irq:
    cmp w5, #1
    b.ne failed
    mov w7, #0x70
    str w7, [x10, #0x2c]
    adr x7, message
send_next:
    ldrb w8, [x7], #1
    cbz w8, start_tx
    str w8, [x10]
    b send_next
start_tx:
    mov w7, #0x301
    str w7, [x10, #0x30]
    hlt #0

failed:
    hlt #1

handle_irq:
    mrs x3, currentel
    cmp w3, #4
    b.ne failed
    ldr w2, [x12, #0xc]             // GICC_IAR
    cmp w2, #27
    b.ne failed
    mrs x4, cntv_ctl_el0
    cmp w4, #5                     // ENABLE and ISTATUS
    b.ne failed
    mrs x6, elr_el1
    msr cntv_ctl_el0, xzr           // Drop the timer's level before EOI
    str w2, [x12, #0x10]            // GICC_EOIR
    add w5, w5, #1
    eret

message:
    .asciz "timer irq ok\n"
.balign 4

.balign 2048
vectors:
    .rept 9
    b failed
    .space 0x7c
    .endr
    b handle_irq                   // Lower EL, AArch64, IRQ (VBAR_EL1 + 0x480)
    .space 0x37c
