ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0, LENGTH = 64K
}

__stack_top = 0xf000;
__el0_stack_top = __stack_top - 0x800;

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > RAM

    .rodata : {
        *(.rodata .rodata.*)
    } > RAM

    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    } > RAM

    .bss ALIGN(8) (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    } > RAM

    /DISCARD/ : {
        *(.comment .note* .eh_frame*)
    }
}

ASSERT(__bss_end <= __stack_top - 0x1000, "Guest image overlaps the stack")
