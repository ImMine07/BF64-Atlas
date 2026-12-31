/* BF64 Atlas b3.0 - Layer 3 Brainfuck Runtime Linker Script (BF.SYS @ 0x0004C000, max 48 KB) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(sys_init)

SECTIONS
{
    . = 0x0004C000;

    .sys_hdr : {
        KEEP(*(.sys_hdr))
    }

    .text : ALIGN(16) {
        *(.text*)
    }

    .rodata : ALIGN(16) {
        *(.rodata*)
    }

    .data : ALIGN(16) {
        *(.data*)
    }

    __bss_start = .;
    .bss : ALIGN(16) {
        *(COMMON)
        *(.bss*)
    }
    __bss_end = .;

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment*)
        *(.note*)
    }
}
