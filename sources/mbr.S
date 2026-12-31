/* BF64 Atlas b3.0 - Dual-Mode HDD MBR (512B @ 0000:7C00)
 *   - Pure Unified BFFS (LBA 1 == "BFFS"): copies Superblock to 0x0800,
 *     loads 4-sector Stage 2 from Cluster 0 of KERNEL.SYS -> 0000:7E00,
 *     and lets Stage 2 load the full KERNEL.SYS (up to 14 MB) to 0x00100000+.
 *   - Legacy BF64FS (LBA 1 != "BFFS"): loads 4-sector Stage 2 from p1_lba -> 0000:7E00.
 */
.code16
.intel_syntax noprefix
.section .text
.global _start

.equ STAGE2_SECTORS, 4
.equ SB_BUF,         0x0800     /* 512 B BFFS Superblock scratch copy for Stage 2 */

_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [mbr_drive], dl
    mov eax, [0x7C00 + 0x1BE + 8]   /* Partition 1 start LBA (default 1) */
    mov ebp, eax                    /* EBP = p1_lba */

    /* Read Partition 1 first sector -> 0000:7E00 */
    mov cx, 1
    mov bx, 0x7E00
    xor dx, dx
    call read_lba
    jc mbr_err

    /* Check if Partition 1 starts with BFFS Superblock ("BFFS" = 0x53464642) */
    cmp dword ptr [0x7E00], 0x53464642
    je boot_bffs

/* --- Legacy BF64FS Mode: load remaining 3 sectors of Stage 2 -> 0000:8000 --- */
    lea eax, [ebp + 1]
    mov cx, STAGE2_SECTORS - 1
    mov bx, 0x8000
    xor dx, dx
    call read_lba
    jc mbr_err

    mov dl, [mbr_drive]
    mov ax, 124                     /* Legacy 64 KB P1: 128 - 4 = 124 kernel sectors */
    xor bx, bx
    mov cx, 2                       /* Mode 2: Legacy raw HDD */
    mov esi, ebp
    jmp .boot_jump

/* --- Pure Unified BFFS Mode: copy SB -> SB_BUF, load 4-sector Stage 2 --- */
boot_bffs:
    mov si, 0x7E00
    mov di, SB_BUF
    mov cx, 256
    rep movsw

    mov eax, [SB_BUF + 0x0C]        /* sys_first_cluster */
    test eax, eax
    jz mbr_err
    dec eax
    shl eax, 3
    add eax, [SB_BUF + 0x24]        /* data_lba + (sys_cl - 1) * 8 */

    mov cx, STAGE2_SECTORS
    mov bx, 0x7E00
    xor dx, dx
    call read_lba
    jc mbr_err

    mov dl, [mbr_drive]
    mov ax, [SB_BUF + 0x10]         /* sys_sectors (stage2 + kernel) */
    xor bx, bx
    mov cx, 1                       /* Mode 1: Unified BFFS HDD */
    mov esi, ebp

.boot_jump:
    .byte 0xEA
    .word 0x7E00, 0x0000

/* Read CX sectors from EAX (LBA) into DX:BX (preserves SI, DI, BP, BX, CX, DX) */
read_lba:
    mov word ptr [dap_cnt], cx
    mov word ptr [dap_off], bx
    mov word ptr [dap_seg], dx
    mov dword ptr [dap_lba], eax
    pushad
    mov cx, 3
.retry:
    mov word ptr [dap], 0x0010
    mov dword ptr [dap_lba + 4], 0
    mov ah, 0x42
    mov dl, [mbr_drive]
    mov si, offset dap
    int 0x13
    jnc .ok
    xor ah, ah
    mov dl, [mbr_drive]
    int 0x13
    loop .retry
    popad
    stc
    ret
.ok:
    popad
    clc
    ret

mbr_err:
    mov si, offset mbr_msg
.ml:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0E
    int 0x10
    jmp .ml
.halt:
    cli
    hlt
    jmp .halt

mbr_drive: .byte 0x80
mbr_msg:   .asciz "BF64 HDD boot error. Press Ctrl+Alt+Del to restart."

.balign 4, 0
dap:
    .byte 0x10, 0x00
dap_cnt:
    .word 0
dap_off:
    .word 0
dap_seg:
    .word 0
dap_lba:
    .long 0, 0

.org 446
    .fill 64, 1, 0
.org 510
    .word 0xAA55
