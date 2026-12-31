/* BF64 Atlas b3.0 - Dynamic PAK1 DLL Linker Script (R_386_32 relocatable) */
OUTPUT_FORMAT("elf32-i386")
ENTRY(pak_init)

SECTIONS {
    . = 0x00000000;
    .header : { *(.header) }
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    __bss_start = .;
    .bss    : {
        *(.bss*)
        *(COMMON)
    }
    __bss_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
