.text
.global _start
_start:
    // 4 KiB tables at 0x4000 through 0x8000, initially zero in RAM.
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
    str x1, [x0, #16]              // L2 index 2 for VA 0x00400000

    mov x0, #0x7000
    mov x1, #0x4c3
    str x1, [x0]                   // VA 0 -> PA 0, EL0/EL1 read-only code
    mov x0, #0x8000
    movz x1, #0x0900, lsl #16
    add x1, x1, #0x447
    movk x1, #0x0060, lsl #48
    str x1, [x0]                   // VA 0x00400000 -> PL011 PA 0x09000000

    adr x0, vectors
    msr vbar_el1, x0
    mov x0, #0x4000
    msr ttbr0_el1, x0
    movz x0, #16
    movk x0, #0x8090, lsl #16
    msr tcr_el1, x0                // TTBR0: 48-bit VA, 4 KiB; TTBR1 walks disabled
    mov x0, #0xff
    msr mair_el1, x0               // Attr0: Normal, Attr1: Device-nGnRnE
    dsb sy
    mrs x0, sctlr_el1
    orr x0, x0, #1
    msr sctlr_el1, x0
    isb

    adr x0, user_entry
    msr elr_el1, x0
    msr spsr_el1, xzr
    eret

user_entry:
    movz x6, #0x0040, lsl #16      // PL011 virtual address
    add x1, x6, #1, lsl #12        // Unmapped VA 0x00401000
    mov w5, #0
faulting_load:
    ldr x0, [x1]
    cbz w5, failed

    mov w7, #0x70
    str w7, [x6, #0x2c]
    adr x7, message
send_next:
    ldrb w8, [x7], #1
    cbz w8, start_tx
    str w8, [x6]
    b send_next
start_tx:
    mov w7, #0x301
    str w7, [x6, #0x30]
    hlt #0

failed:
    hlt #1

handle_abort:
    mrs x2, far_el1
    cmp x2, x1
    b.ne failed
    mrs x3, esr_el1
    movz w9, #0x9200, lsl #16
    add w9, w9, #7                 // EL0 Data Abort, level-3 translation fault
    cmp w3, w9
    b.ne failed
    mrs x4, elr_el1
    adr x9, faulting_load
    cmp x4, x9
    b.ne failed
    add x9, x4, #4
    msr elr_el1, x9
    mov w5, #1
    eret

message:
    .asciz "mmu ok\n"
.balign 4

.balign 2048
vectors:
    b failed
    .space 0x1fc
    b failed
    .space 0x1fc
    b handle_abort                 // Lower EL, AArch64, synchronous
    .space 0x3fc
