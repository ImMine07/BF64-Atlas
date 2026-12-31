/* BF64 Atlas b3.0 - External 32-bit App Linker Script (BF64APP1 R_386_32 relocatable) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(app_main)

SECTIONS {
    . = 0x00000000;
    .entry  : { *(.entry) }
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    . = ALIGN(4);
    .bss    : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
