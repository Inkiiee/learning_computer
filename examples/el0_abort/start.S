.text
.global _start
_start:
    adr x0, vectors
    msr vbar_el1, x0
    adr x0, user_entry
    msr elr_el1, x0
    msr spsr_el1, xzr              // EL0t
    eret

user_entry:
    mov x0, #42
    movz x1, #1, lsl #16           // 0x10000, just past the default RAM
    mov w5, #0
faulting_load:
    ldr x0, [x1], #8
    cbz w5, failed
    cmp x0, #42                   // The load must leave its destination intact
    b.ne failed

    movz x6, #0x900, lsl #16        // PL011 at 0x09000000
    mov w7, #0x70                  // 8-bit words, FIFO enabled
    str w7, [x6, #0x2c]
    adr x7, message
send_next:
    ldrb w8, [x7], #1
    cbz w8, start_tx
    str w8, [x6]
    b send_next
start_tx:
    mov w7, #0x301                 // Drain the queued line with UARTEN and TXE
    str w7, [x6, #0x30]
    hlt #0

failed:
    hlt #1

handle_abort:
    mrs x2, far_el1
    movz x9, #1, lsl #16
    cmp x2, x9
    b.ne failed
    cmp x1, x9                    // The failed post-index load must leave X1 intact
    b.ne failed
    mrs x3, esr_el1
    movz w9, #0x9200, lsl #16
    add w9, w9, #0x10             // EL0 Data Abort, synchronous external abort on a read
    cmp w3, w9
    b.ne failed
    mrs x4, elr_el1
    adr x9, faulting_load
    cmp x4, x9
    b.ne failed
    add x9, x4, #4                // Skip this test's faulting load
    msr elr_el1, x9
    mov w5, #1
    eret

message:
    .asciz "abort handled\n"
.balign 4

.balign 2048
vectors:
    .space 0x400
    b handle_abort                // Lower EL, AArch64, synchronous
    .space 0x3fc
