/* BF64 Atlas - Layer 2 System Module Linker Script (OS.SYS / SETUP.SYS @ 0x0003C000, max 64 KB) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(sys_init)

SECTIONS {
    . = 0x0003C000;

    .sys_hdr : {
        KEEP(*(.sys_hdr))
    }

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    .data : {
        *(.data*)
    }

    __bss_start = .;
    .bss : {
        *(.bss*)
        *(COMMON)
    }
    __bss_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.eh_frame)
        *(.note*)
    }
}
