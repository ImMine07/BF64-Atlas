/* BF64 Atlas - Layer 2 Interactive Shell Linker Script (TERMINAL.SYS @ 0x00040000, max 48 KB) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(sys_init)

SECTIONS {
    . = 0x00040000;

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
