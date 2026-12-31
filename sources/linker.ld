/* BF64 Atlas b3.0 - Layer 1 Kernel Linker Script (KERNEL.SYS @ 0x00100000, max 14 MB below ISA hole) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(_start)

SECTIONS
{
    . = 0x00100000;

    .text : ALIGN(16) {
        KEEP(*(.text.entry))
        KEEP(*(.rodata.bf64_ver))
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
