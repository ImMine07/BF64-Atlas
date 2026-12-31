/* BF64 v3.0 PM32 - 32->16-bit Real Mode Trampoline (@ 0x00006000)
 *   mode = 0: Chainload 16-bit bf64exec bootsector at 0000:7C00 (DL = drive)
 *   mode = 1: Legacy BIOS APM 1.2 Power-Off (INT 15h AX=5307h) + safe halt
 *   mode = 2: BIOS INT 10h video mode switch (DL = mode, e.g. 0x13 or 0x03) + return to PM32
 */
.code32
.intel_syntax noprefix
.section .text
.global _start

_start:
    cli
    push ebx
    push esi
    push edi
    push ebp
    mov ebx, dword ptr [esp + 20]   /* mode: 0=chainload, 1=APM off, 2=BIOS INT 10h */
    mov edx, dword ptr [esp + 24]   /* arg: BIOS drive or VGA mode in DL */

    /* Save PM32 GDT, IDT & ESP so mode=2 can return cleanly */
    sgdt [saved_gdt]
    sidt [saved_idt]
    mov dword ptr [saved_esp], esp

    lgdt [rm_gdt_desc]

    /* Far jump 0x18:pm16_entry (enter 16-bit Protected Mode) */
    .byte 0xEA
    .long pm16_entry
    .word 0x0018

.code16
pm16_entry:
    mov ax, 0x0020                  /* 16-bit Data selector (64KB limit) */
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    /* Restore standard Real Mode BIOS IVT (0x0000..0x03FF) */
    lidt [rm_idt_desc]

    /* Clear CR0.PE to leave Protected Mode */
    mov eax, cr0
    and al, 0xFE
    mov cr0, eax

    /* Far jump 0x0000:rm16_real (enter genuine 16-bit Real Mode) */
    .byte 0xEA
    .word rm16_real, 0x0000

rm16_real:
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x00007C00

    /* Mode 2: BIOS INT 10h video mode switch + return to PM32 (keep CLI!) */
    cmp bl, 2
    je .do_vga_mode

    /* Re-enable IDE IRQs (clear nIEN) & FDC normal state for BIOS INT 13h */
    push dx
    xor al, al
    mov dx, 0x03F6
    out dx, al
    mov dx, 0x0376
    out dx, al
    mov al, 0x0C
    mov dx, 0x03F2
    out dx, al
    pop dx

    sti

    test bl, bl
    jnz .do_apm_off

    /* Mode 0: Chainload 16-bit bf64exec bootsector at 0000:7C00 */
    push dx
    mov ax, 0x0003
    int 0x10
    pop dx
    push dx
    xor ax, ax
    int 0x13                        /* Let BIOS reset FDC/HDD controller & BDA state */
    pop dx

    xor ax, ax
    xor bx, bx
    xor cx, cx
    xor si, si
    xor di, di
    xor bp, bp
    .byte 0xEA
    .word 0x7C00, 0x0000

.do_vga_mode:
    xor ah, ah
    mov al, dl
    xor bx, bx
    int 0x10
    cli
    cld

    /* Re-enter 32-bit Protected Mode and return to caller */
    xor ax, ax
    mov ds, ax
    .byte 0x66
    lgdt [rm_gdt_desc]
    mov eax, cr0
    or al, 0x01
    mov cr0, eax
    .byte 0x66, 0xEA
    .long pm32_return
    .word 0x0008

.code32
pm32_return:
    mov ax, 0x0010
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    lgdt [saved_gdt]
    /* Reload CS and data descriptors from the restored kernel GDT */
    .byte 0xEA
    .long .pm32_cs_ok
    .word 0x0008
.pm32_cs_ok:
    mov ax, 0x0010
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    lidt [saved_idt]
    cld
    mov esp, dword ptr [saved_esp]
    pop ebp
    pop edi
    pop esi
    pop ebx
    ret

.code16
.do_apm_off:
    /* Mode 1: BIOS APM 1.2 Power-Off */
    mov ax, 0x5301
    xor bx, bx
    int 0x15
    mov ax, 0x530E
    xor bx, bx
    mov cx, 0x0102
    int 0x15
    mov ax, 0x5307
    mov bx, 0x0001
    mov cx, 0x0003
    int 0x15

    /* Final fallback if hardware has neither ACPI nor APM */
    mov ax, 0x0003
    int 0x10
    cld
    mov si, offset msg_halt
    mov bx, 0x0007
.pr:
    lodsb
    test al, al
    jz .halt16
    mov ah, 0x0E
    int 0x10
    jmp .pr
.halt16:
    cli
    hlt
    jmp .halt16

msg_halt: .asciz "It is now safe to turn off your computer."

.balign 8, 0
rm_gdt_start:
    /* 0x00: Null */
    .quad 0x0000000000000000
    /* 0x08: 32-bit Code */
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x9A, 0xCF, 0x00
    /* 0x10: 32-bit Data */
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x92, 0xCF, 0x00
    /* 0x18: 16-bit Code (Base=0, Limit=64KB, Byte gran) */
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x9A, 0x00, 0x00
    /* 0x20: 16-bit Data (Base=0, Limit=64KB, Byte gran) */
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x92, 0x00, 0x00
rm_gdt_end:

rm_gdt_desc:
    .word rm_gdt_end - rm_gdt_start - 1
    .long rm_gdt_start

rm_idt_desc:
    .word 0x03FF
    .long 0x00000000

.balign 4, 0
saved_gdt:
    .word 0
    .long 0
saved_idt:
    .word 0
    .long 0
saved_esp:
    .long 0
