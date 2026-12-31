/* BF64 Atlas b3.0 - EDIT.SYS Built-in Text Editor Linker Script (R_386_32 relocatable) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(sys_init)

SECTIONS {
    . = 0x00000000;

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
