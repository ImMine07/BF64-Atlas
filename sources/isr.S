/* BF64 Atlas - 32-bit IDT Exception Stubs (INT 0x00..0x1F) & Fault Recovery */
.code32
.intel_syntax noprefix
.section .text

.extern idt_exception_handler
.extern sched_irq0_tick
.extern sched_yield_switch
.extern mouse_irq12_handler

.macro ISR_NOERR vec
.global isr_stub_\vec
isr_stub_\vec:
    push 0
    push \vec
    jmp isr_common_stub
.endm

.macro ISR_ERR vec
.global isr_stub_\vec
isr_stub_\vec:
    push \vec
    jmp isr_common_stub
.endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

.global isr_spurious_stub
isr_spurious_stub:
    iretd

/* IRQ0 (INT 0x20): PIT 100 Hz Preemptive Round-Robin Context Switch */
.global irq0_stub
irq0_stub:
    pushad
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld

    push esp
    call sched_irq0_tick
    mov esp, eax

    mov al, 0x20
    out 0x20, al

    pop gs
    pop fs
    pop es
    pop ds
    popad
    iretd

/* IRQ12 (INT 0x2C): PS/2 Auxiliary Mouse Interrupt (Slave PIC EOI + Master PIC EOI) */
.global irq12_stub
irq12_stub:
    pushad
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld

    call mouse_irq12_handler

    mov al, 0x20
    out 0xA0, al
    out 0x20, al

    pop gs
    pop fs
    pop es
    pop ds
    popad
    iretd

/* Software Yield (INT 0x80): Cooperative yield using identical context frame */
.global irq_yield_stub
irq_yield_stub:
    pushad
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld

    push esp
    call sched_yield_switch
    mov esp, eax

    pop gs
    pop fs
    pop es
    pop ds
    popad
    iretd

isr_common_stub:
    pushad
    push ds
    push es
    push fs
    push gs

    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld

    push esp
    call idt_exception_handler
    add esp, 4

    pop gs
    pop fs
    pop es
    pop ds
    popad
    add esp, 8
    iretd

/* int exc_try_enter(ExcContext *ctx)
 * Saves callee-saved registers + return EIP/ESP/EFLAGS into ctx and returns 0.
 * Returns 1 when resumed via exc_try_abort(ctx). */
.global exc_try_enter
exc_try_enter:
    mov edx, dword ptr [esp + 4]
    mov eax, dword ptr [esp]
    mov dword ptr [edx + 24], eax   /* ctx->jmp_eip */
    lea eax, [esp + 4]
    mov dword ptr [edx + 28], eax   /* ctx->jmp_esp */
    mov dword ptr [edx + 32], ebp   /* ctx->jmp_ebp */
    mov dword ptr [edx + 36], ebx   /* ctx->jmp_ebx */
    mov dword ptr [edx + 40], esi   /* ctx->jmp_esi */
    mov dword ptr [edx + 44], edi   /* ctx->jmp_edi */
    pushfd
    pop eax
    mov dword ptr [edx + 48], eax   /* ctx->jmp_eflags */
    xor eax, eax
    ret

/* void exc_try_abort(ExcContext *ctx)
 * Aborts out of an isolated user-task exception handler back to exc_try_enter with eax = 1. */
.global exc_try_abort
exc_try_abort:
    mov edx, dword ptr [esp + 4]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ecx, dword ptr [edx + 24]   /* jmp_eip */
    mov esp, dword ptr [edx + 28]   /* jmp_esp */
    mov ebp, dword ptr [edx + 32]   /* jmp_ebp */
    mov ebx, dword ptr [edx + 36]   /* jmp_ebx */
    mov esi, dword ptr [edx + 40]   /* jmp_esi */
    mov edi, dword ptr [edx + 44]   /* jmp_edi */
    push dword ptr [edx + 48]       /* jmp_eflags */
    popfd
    cld
    mov eax, 1
    jmp ecx

.section .rodata
.global isr_stub_table
isr_stub_table:
    .long isr_stub_0,  isr_stub_1,  isr_stub_2,  isr_stub_3
    .long isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7
    .long isr_stub_8,  isr_stub_9,  isr_stub_10, isr_stub_11
    .long isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15
    .long isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19
    .long isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23
    .long isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27
    .long isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31
