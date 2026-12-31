/* BF64 Atlas b3.0 - Stage 2 High-RAM Kernel Loader & PM32 Trampoline (2048B = 4 secs @ 0000:7E00)
 *   - Supports Floppy CHS (Mode 0), Unified BFFS FAT chain (Mode 1), Legacy raw HDD (Mode 2)
 *   - Loads KERNEL.SYS directly into 0x00100000+ (Extended High RAM, up to 14 MB x86 ISA limit)
 *     using a 0x00010000 low-RAM bounce buffer and per-transfer Unreal Mode 4 GB flat copy
 */
.code16
.intel_syntax noprefix
.section .text
.global _start

.equ BOOTINFO_ADDR,  0x0500
.equ E820_BUF,       0x0540     /* Temporary 24 B INT 15h E820 entry buffer */
.equ SB_BUF,         0x0800     /* BFFS Superblock (copied by mbr.S in Mode 1) */
.equ FAT_BUF,        0x0A00     /* 512 B FAT sector buffer (Mode 1) */
.equ BOUNCE_SEG,     0x1000     /* 0x00010000 bounce buffer for INT 13h */
.equ BOUNCE_PHYS,    0x00010000
.equ KERNEL_LOAD,    0x00100000 /* High-RAM kernel load address (1 MB+) */
.equ STAGE2_SECTORS, 4

_start:
    cli
    cld
    xor bp, bp
    mov ds, bp
    mov es, bp
    mov ss, bp
    mov sp, 0x7C00

    /* Save handoff parameters from boot.S / mbr.S before touching registers */
    mov [s2_drive], dl
    mov [s2_mode], cl
    mov [s2_ksecs], ax
    mov [s2_atls], bx
    mov [s2_p1lba], esi
    sti

    /* Zero BootInfo (32 bytes @ 0x0500) and populate boot_drive / atls_lba */
    mov di, BOOTINFO_ADDR
    mov cx, 16
    xor ax, ax
    rep stosw
    mov al, [s2_drive]
    mov byte ptr [BOOTINFO_ADDR], al
    mov ax, [s2_ksecs]
    mov word ptr [BOOTINFO_ADDR + 2], ax
    movzx eax, word ptr [s2_atls]
    mov dword ptr [BOOTINFO_ADDR + 12], eax

    /* Set 80x25 color text mode and hide BIOS cursor */
    mov ax, 0x0003
    int 0x10
    mov ah, 0x01
    mov cx, 0x2607
    int 0x10

    /* Print Real Mode Startup Header directly to VGA 0xB800 */
    mov ax, 0xB800
    mov es, ax
    xor di, di
    mov ah, 0x0F
    mov si, offset rm_hdr
    call rm_puts
    mov di, 160
    mov ax, 0x072D
    mov cx, 50
    rep stosw
    mov di, 320
    mov ah, 0x0E
    mov si, offset rm_sec
    call rm_puts

    /* [RM 1/3] BIOS Memory Probe (INT 12h + INT 15h E820 / E801 fallback) */
    mov di, 480
    mov si, offset rm_m1
    call rm_line

    int 0x12
    mov word ptr [BOOTINFO_ADDR + 4], ax

    push es
    push di
    xor ax, ax
    mov es, ax
    xor ebx, ebx
.e820_loop:
    mov di, E820_BUF
    mov dword ptr [di + 20], 1      /* ACPI 3.0 default valid bit */
    mov eax, 0x0000E820
    mov ecx, 24
    mov edx, 0x534D4150             /* "SMAP" */
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    cmp cl, 20
    jb .e820_next
    cmp cl, 24
    jb .e820_attr_ok
    test byte ptr [di + 20], 1
    jz .e820_next
.e820_attr_ok:
    cmp byte ptr [BOOTINFO_ADDR + 0x1C], 255
    je .e820_cnt_ok
    inc byte ptr [BOOTINFO_ADDR + 0x1C]
.e820_cnt_ok:
    cmp dword ptr [di + 16], 1      /* Type 1 = Usable RAM */
    jne .e820_next
    cmp dword ptr [di + 4], 0       /* base_hi must be 0 (< 4 GB) */
    jne .e820_next
    mov eax, [di + 0]               /* base_lo */
    mov edx, [di + 8]               /* len_lo */
    cmp dword ptr [di + 12], 0      /* len_hi != 0 -> clamp to < 4 GB */
    jne .e820_clamp
    mov esi, eax
    add esi, edx
    jc .e820_clamp
    cmp esi, 0xFFFFF000
    jbe .e820_len_ok
.e820_clamp:
    cmp eax, 0xFFFFF000
    jae .e820_next
    mov edx, 0xFFFFF000
    sub edx, eax
.e820_len_ok:
    mov esi, edx
    shr esi, 10
    add dword ptr [BOOTINFO_ADDR + 0x18], esi
    cmp eax, 0x00100000
    jb .e820_next
    cmp edx, dword ptr [BOOTINFO_ADDR + 0x14]
    jbe .e820_next
    mov dword ptr [BOOTINFO_ADDR + 0x10], eax
    mov dword ptr [BOOTINFO_ADDR + 0x14], edx
.e820_next:
    test ebx, ebx
    jnz .e820_loop
.e820_done:
    mov eax, dword ptr [BOOTINFO_ADDR + 0x14]
    test eax, eax
    jz .try_e801
    shr eax, 10
    mov dword ptr [BOOTINFO_ADDR + 8], eax
    jmp .mem_done
.try_e801:
    mov ax, 0xE801
    xor bx, bx
    xor cx, cx
    xor dx, dx
    int 0x15
    jc .mem_done
    test ax, ax
    jnz .e801_ok
    mov ax, cx
    mov bx, dx
.e801_ok:
    movzx eax, ax
    movzx ebx, bx
    shl ebx, 6
    add eax, ebx
    mov dword ptr [BOOTINFO_ADDR + 8], eax
.mem_done:
    pop di
    pop es
    call rm_print_ok

    /* [RM 2/3] A20 Address Gate Enable & Canonical Wrap Check */
    mov di, 640
    mov si, offset rm_m2
    call rm_line

    mov ax, 0x2401
    int 0x15
    in al, 0x92
    test al, 0x02
    jnz .a20_chk
    or al, 0x02
    and al, 0xFE
    out 0x92, al
.a20_chk:
    push es
    mov ax, 0xFFFF
    mov es, ax
    mov al, byte ptr ds:[0x0501]
    mov ah, byte ptr es:[0x0511]
    mov byte ptr ds:[0x0501], 0x00
    mov byte ptr es:[0x0511], 0xFF
    cmp byte ptr ds:[0x0501], 0xFF
    mov byte ptr es:[0x0511], ah
    mov byte ptr ds:[0x0501], al
    pop es
    je .a20_res
    inc byte ptr [BOOTINFO_ADDR + 1]
.a20_res:
    call rm_print_ok

    /* [RM 3/3] High-RAM Kernel Load (0x00100000+) & PM32 Switch */
    mov di, 800
    mov si, offset rm_m3
    call rm_line

    /* Restore ES=0 for disk I/O */
    xor ax, ax
    mov es, ax

    mov edi, KERNEL_LOAD
    mov al, [s2_mode]
    cmp al, 1
    je load_bffs_hdd
    cmp al, 2
    je load_legacy_hdd

/* --- Mode 0: Floppy CHS Load (LBA 5.., count = s2_ksecs) -> 0x00100000+ --- */
load_floppy:
    mov ah, 0x08
    mov dl, [s2_drive]
    push di
    xor di, di
    mov es, di
    int 0x13
    pop di
    jc .fd_def
    and cx, 0x003F
    jz .fd_def
    mov [s2_spt], cx
    xor ah, ah
    mov al, dh
    inc ax
    mov [s2_heads], ax
.fd_def:
    mov word ptr [s2_lba16], 1 + STAGE2_SECTORS
    mov ax, [s2_ksecs]
    mov [s2_left], ax
.fd_loop:
    mov cx, [s2_left]
    test cx, cx
    jz load_complete
    mov ax, [s2_lba16]
    call fd_read_track
    jc s2_err
    /* AX = sectors read into BOUNCE_SEG:0000 */
    add [s2_lba16], ax
    sub [s2_left], ax
    movzx ecx, ax
    shl ecx, 9
    call copy_to_high_ram
    jmp .fd_loop

/* --- Mode 1: Unified BFFS HDD FAT Chain -> 0x00100000+ --- */
load_bffs_hdd:
    /* Update BootInfo.kernel_sectors = sys_sectors - STAGE2_SECTORS */
    mov ax, [SB_BUF + 0x10]
    cmp ax, STAGE2_SECTORS
    jbe s2_err
    sub ax, STAGE2_SECTORS
    mov word ptr [BOOTINFO_ADDR + 2], ax

    mov ebp, [SB_BUF + 0x0C]        /* EBP = cur_cl (sys_first_cluster) */
    test ebp, ebp
    jz s2_err
    mov byte ptr [s2_first_cl], 1

.bffs_loop:
    test ebp, ebp
    jz load_complete
    cmp ebp, 0xFFFFFFFF
    je load_complete

    /* EAX = data_lba + (cur_cl - 1) * 8 */
    lea eax, [ebp - 1]
    shl eax, 3
    add eax, [SB_BUF + 0x24]

    cmp byte ptr [s2_first_cl], 0
    je .bffs_full_cl

    /* Cluster 0: sectors 0..3 are stage2; load sectors 4..7 (2048 B) */
    mov byte ptr [s2_first_cl], 0
    add eax, STAGE2_SECTORS
    mov cx, 8 - STAGE2_SECTORS
    mov bx, 0x0000
    mov dx, BOUNCE_SEG
    call hdd_read_lba
    jc s2_err
    mov ecx, (8 - STAGE2_SECTORS) * 512
    call copy_to_high_ram
    jmp .bffs_next

.bffs_full_cl:
    mov cx, 8
    mov bx, 0x0000
    mov dx, BOUNCE_SEG
    call hdd_read_lba
    jc s2_err
    mov ecx, 4096
    call copy_to_high_ram

.bffs_next:
    /* FAT[EBP]: sector = fat_lba + (EBP >> 7) */
    mov eax, ebp
    shr eax, 7
    add eax, [SB_BUF + 0x14]
    mov cx, 1
    mov bx, FAT_BUF
    xor dx, dx
    call hdd_read_lba
    jc s2_err

    mov bx, bp
    and bx, 127
    shl bx, 2
    mov ebp, [FAT_BUF + bx]
    jmp .bffs_loop

/* --- Mode 2: Legacy Raw HDD Load (p1_lba + 4.., count = s2_ksecs) -> 0x00100000+ --- */
load_legacy_hdd:
    mov ebp, [s2_p1lba]
    add ebp, STAGE2_SECTORS
    mov ax, [s2_ksecs]
    mov [s2_left], ax
.leg_loop:
    mov cx, [s2_left]
    test cx, cx
    jz load_complete
    cmp cx, 16
    jbe .leg_cnt
    mov cx, 16
.leg_cnt:
    mov eax, ebp
    mov bx, 0x0000
    mov dx, BOUNCE_SEG
    call hdd_read_lba
    jc s2_err
    movzx esi, cx
    add ebp, esi
    sub [s2_left], cx
    movzx ecx, cx
    shl ecx, 9
    call copy_to_high_ram
    jmp .leg_loop

load_complete:
    mov ax, 0xB800
    mov es, ax
    mov di, 894                     /* Row 5, col 47 */
    call rm_print_ok

    /* Disable interrupts, load 4GB Flat GDT, set CR0.PE=1, far jump to 32-bit */
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax

    .byte 0xEA
    .word pm32_entry, 0x0008

/* Copy ECX bytes from BOUNCE_PHYS (0x00010000) to EDI (>= 0x00100000).
 * Re-arms Unreal Mode 4 GB DS/ES limits every call so BIOS INT 13h cannot clobber them.
 * Advances EDI by ECX. Preserves EBP, EBX, EDX. */
copy_to_high_ram:
    push esi
    push ds
    push es
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov eax, cr0
    and eax, 0xFFFFFFFE
    mov cr0, eax
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov esi, BOUNCE_PHYS
    shr ecx, 2
    cld
    addr32 rep movsd
    pop es
    pop ds
    sti
    pop esi
    ret

/* Floppy CHS track-clamped read into BOUNCE_SEG:0000.
 * In: AX = LBA, CX = max sectors. Out: CF=0, AX = sectors read (<= 18). */
fd_read_track:
    push bx
    push dx
    push si
    push bp
    push es
    xor dx, dx
    div word ptr [s2_spt]           /* AX = track, DX = sec0 */
    mov si, [s2_spt]
    sub si, dx
    cmp si, cx
    jbe .fc1
    mov si, cx
.fc1:
    cmp si, 18
    jbe .fc2
    mov si, 18
.fc2:
    mov cl, dl
    inc cl
    xor dx, dx
    div word ptr [s2_heads]         /* AX = cyl, DX = head */
    mov dh, dl
    mov ch, al
    shl ah, 6
    or cl, ah
    mov dl, [s2_drive]
    mov ax, BOUNCE_SEG
    mov es, ax
    xor bx, bx

    mov bp, 3
.fd_try:
    push cx
    push dx
    mov ax, si
    mov ah, 0x02
    int 0x13
    pop dx
    pop cx
    jnc .fd_ok
    push dx
    xor ah, ah
    int 0x13
    pop dx
    dec bp
    jnz .fd_try
    pop es
    pop bp
    pop si
    pop dx
    pop bx
    stc
    ret
.fd_ok:
    mov ax, si
    pop es
    pop bp
    pop si
    pop dx
    pop bx
    clc
    ret

/* HDD INT 13h AH=42h LBA read: CX sectors from EAX into DX:BX */
hdd_read_lba:
    mov word ptr [s2_dap_cnt], cx
    mov word ptr [s2_dap_off], bx
    mov word ptr [s2_dap_seg], dx
    mov dword ptr [s2_dap_lba], eax
    pushad
    mov cx, 3
.hd_try:
    mov word ptr [s2_dap], 0x0010
    mov dword ptr [s2_dap_lba + 4], 0
    mov ah, 0x42
    mov dl, [s2_drive]
    mov si, offset s2_dap
    int 0x13
    jnc .hd_ok
    xor ah, ah
    mov dl, [s2_drive]
    int 0x13
    loop .hd_try
    popad
    stc
    ret
.hd_ok:
    popad
    clc
    ret

s2_err:
    mov ax, 0xB800
    mov es, ax
    mov di, 894
    mov ah, 0x0C
    mov si, offset rm_fail
    call rm_puts
    cli
.ehalt:
    hlt
    jmp .ehalt

/* Print label DS:SI at row base DI and pad '.' to col 46 + ' ' (leaves DI at col 47) */
rm_line:
    mov ah, 0x07
    lea bx, [di + 92]
    call rm_puts
    mov al, ' '
    stosw
    mov al, '.'
.dot:
    cmp di, bx
    jae .dend
    stosw
    jmp .dot
.dend:
    mov al, ' '
    stosw
    ret

rm_print_ok:
    mov ah, 0x0A
    mov si, offset rm_ok
rm_puts:
    lodsb
    test al, al
    jz .rm_done
    stosw
    jmp rm_puts
.rm_done:
    ret

/* --- Stage 2 Data --- */
s2_drive:    .byte 0
s2_mode:     .byte 0
s2_first_cl: .byte 0
s2_pad:      .byte 0
s2_ksecs:    .word 0
s2_atls:     .word 0
s2_lba16:    .word 0
s2_left:     .word 0
s2_spt:      .word 18
s2_heads:    .word 2
s2_p1lba:    .long 0

.balign 4, 0
s2_dap:
    .byte 0x10, 0x00
s2_dap_cnt:
    .word 0
s2_dap_off:
    .word 0
s2_dap_seg:
    .word 0
s2_dap_lba:
    .long 0, 0

rm_hdr:  .asciz "BF64 Atlas System Startup"
rm_sec:  .asciz "[Real Mode Check]"
rm_m1:   .asciz "[1/3] BIOS Memory (INT 12h/E820)"
rm_m2:   .asciz "[2/3] A20 Address Gate"
rm_m3:   .asciz "[3/3] High-RAM Kernel & PM32 Switch"
rm_ok:   .asciz "[OK]"
rm_fail: .asciz "[FAIL]"

.balign 8, 0
gdt_start:
    .quad 0x0000000000000000
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x9A, 0xCF, 0x00
    .word 0xFFFF, 0x0000
    .byte 0x00, 0x92, 0xCF, 0x00
gdt_end:

gdt_desc:
    .word gdt_end - gdt_start - 1
    .long gdt_start

.code32
pm32_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x00090000

    push BOOTINFO_ADDR
    mov eax, KERNEL_LOAD
    call eax

.halt32:
    cli
    hlt
    jmp .halt32

.org 2048
