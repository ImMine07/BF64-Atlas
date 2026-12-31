#include "bf64.h"
#ifdef BF64_HOST_TEST
#include <setjmp.h>
static jmp_buf s_host_exc_jmp;
#endif

/* =========================================================================
 * BF64 Atlas - 32-bit IDT, 32-Vector CPU Exceptions & Panic BSOD
 *   - Registers INT 0x00..0x1F (all 32 x86 CPU exceptions) + spurious INTs
 *   - Tier 1 (TID >= 2, non-#DF): Isolate fault, reclaim memory via
 *     kfree_by_owner(tid), report "?TASK FAULT: ...", and return to OS shell
 *   - Tier 2 (Kernel / OS.SYS / SETUP.SYS / #DF): Kernel Panic BSOD with
 *     full register + CR0/CR2 + build dump and instant 'R' reboot
 * ========================================================================= */

_Static_assert(offsetof(ExcContext, jmp_eip)    == 24, "ExcContext.jmp_eip offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_esp)    == 28, "ExcContext.jmp_esp offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_ebp)    == 32, "ExcContext.jmp_ebp offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_ebx)    == 36, "ExcContext.jmp_ebx offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_esi)    == 40, "ExcContext.jmp_esi offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_edi)    == 44, "ExcContext.jmp_edi offset mismatch with isr.S");
_Static_assert(offsetof(ExcContext, jmp_eflags) == 48, "ExcContext.jmp_eflags offset mismatch with isr.S");

typedef struct __attribute__((packed)) {
    uint16_t base_lo;
    uint16_t sel;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_hi;
} IdtEntry;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint32_t base;
} IdtPtr;

extern uint32_t isr_stub_table[32];
extern void     isr_spurious_stub(void);

static IdtEntry   s_idt[256];
static IdtPtr     s_idtr;
static ExcContext s_cur_ctx;
static bool       s_in_panic = false;
static char       s_last_fault[VC_COUNT][112];

static const char *const s_exc_mnem[32] = {
    "#DE", "#DB", "NMI", "#BP", "#OF", "#BR", "#UD", "#NM",
    "#DF", "CSO", "#TS", "#NP", "#SS", "#GP", "#PF", "RES",
    "#MF", "#AC", "#MC", "#XM", "#VE", "#CP", "RES", "RES",
    "RES", "RES", "RES", "RES", "#HV", "#VC", "#SX", "RES"
};

static const char *const s_exc_desc[32] = {
    "Divide Error",
    "Debug Exception",
    "Non-Maskable Interrupt",
    "Breakpoint",
    "Overflow",
    "BOUND Range Exceeded",
    "Invalid Opcode",
    "Device Not Available",
    "Double Fault",
    "Coprocessor Segment Overrun",
    "Invalid TSS",
    "Segment Not Present",
    "Stack-Segment Fault",
    "General Protection Fault",
    "Page Fault",
    "Reserved Exception",
    "x87 Floating-Point Error",
    "Alignment Check",
    "Machine Check",
    "SIMD Floating-Point Exception",
    "Virtualization Exception",
    "Control Protection Exception",
    "Reserved Exception",
    "Reserved Exception",
    "Reserved Exception",
    "Reserved Exception",
    "Reserved Exception",
    "Reserved Exception",
    "Hypervisor Injection",
    "VMM Communication Exception",
    "Security Exception",
    "Reserved Exception"
};

const char *exc_vector_mnemonic(uint32_t vec) {
    return (vec < 32U) ? s_exc_mnem[vec] : "#??";
}

const char *exc_vector_desc(uint32_t vec) {
    return (vec < 32U) ? s_exc_desc[vec] : "Unknown Exception";
}

void idt_set_gate(uint8_t vec, uint32_t handler_addr, uint16_t sel, uint8_t flags) {
    s_idt[vec].base_lo = (uint16_t)(handler_addr & 0xFFFFU);
    s_idt[vec].sel     = sel;
    s_idt[vec].zero    = 0;
    s_idt[vec].flags   = flags;
    s_idt[vec].base_hi = (uint16_t)((handler_addr >> 16) & 0xFFFFU);
}

static ExcContext *active_exc_ctx(void) {
    return sched_is_active() ? sched_current_exc_ctx() : &s_cur_ctx;
}

void exc_set_context(uint16_t tid, const char *name) {
    ExcContext *ctx = active_exc_ctx();
    ctx->tid         = tid;
    ctx->can_recover = 0;
    ctx->faulted     = 0;
    k_memset(ctx->name, 0, sizeof(ctx->name));
    if (name) {
        for (int i = 0; i < 15 && name[i]; i++) ctx->name[i] = name[i];
    }
}

void idt_init(void) {
    k_memset(s_idt, 0, sizeof(s_idt));
    k_memset(&s_cur_ctx, 0, sizeof(s_cur_ctx));
    k_memset(s_last_fault, 0, sizeof(s_last_fault));
    s_in_panic = false;
    exc_set_context(TID_KERNEL, BFFS_SYS_FILENAME);

    for (uint32_t i = 0; i < 32U; i++) {
        idt_set_gate((uint8_t)i, isr_stub_table[i], 0x08, 0x8E);
    }
    uint32_t spur = (uint32_t)(uintptr_t)isr_spurious_stub;
    for (uint32_t i = 32U; i < 256U; i++) {
        idt_set_gate((uint8_t)i, spur, 0x08, 0x8E);
    }

    s_idtr.limit = (uint16_t)(sizeof(s_idt) - 1U);
    s_idtr.base  = (uint32_t)(uintptr_t)s_idt;
#ifndef BF64_HOST_TEST
    __asm__ volatile("lidt (%0)" : : "r"(&s_idtr));
#endif
}

/* --- Hex Formatting Helpers --- */

static void fmt_hex(uint32_t val, int digits, char *out) {
    static const char hex[] = "0123456789ABCDEF";
    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < digits; i++) {
        out[2 + i] = hex[(val >> ((digits - 1 - i) * 4)) & 0xFU];
    }
    out[2 + digits] = 0;
}

static void sb_hex(char *dst, int *pos, int max, uint32_t val, int digits) {
    char b[12];
    fmt_hex(val, digits, b);
    pak_sb_append(dst, pos, max, b);
}

/* --- Tier 2: Fatal Kernel Panic BSOD --- */

static void kernel_panic_bsod(const ExcFrame *f, uint32_t fault_esp, uint32_t cr0, uint32_t cr2) {
    s_in_panic = true;
#ifndef BF64_HOST_TEST
    __asm__ volatile("cli");
#endif
    vga_set_boot_direct(true);

    vga_cursor_enable(false);
    vga_fill_rect(0, 0, 24, 79, ' ', 0x1F);
    vga_fill_rect(0, 0, 0, 79, ' ', 0x4F);
    vga_print_center(0, "*** BF64 ATLAS KERNEL PANIC ***", 0x4F);

    char line[80];
    int p = 0;
    line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Exception : ");
    pak_sb_append(line, &p, (int)sizeof(line), exc_vector_mnemonic(f->vector));
    pak_sb_append(line, &p, (int)sizeof(line), " - ");
    pak_sb_append(line, &p, (int)sizeof(line), exc_vector_desc(f->vector));
    pak_sb_append(line, &p, (int)sizeof(line), " (Vec ");
    sb_hex(line, &p, (int)sizeof(line), f->vector, 2);
    pak_sb_append(line, &p, (int)sizeof(line), ", Err ");
    sb_hex(line, &p, (int)sizeof(line), f->err_code, 8);
    pak_sb_char(line, &p, (int)sizeof(line), ')');
    vga_print_at(2, 2, line, 0x1E);

    const ExcContext *ectx = active_exc_ctx();
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Context   : TID ");
    pak_sb_u32(line, &p, (int)sizeof(line), ectx->tid);
    pak_sb_append(line, &p, (int)sizeof(line), " (");
    pak_sb_append(line, &p, (int)sizeof(line), ectx->name[0] ? ectx->name : "UNKNOWN");
    pak_sb_append(line, &p, (int)sizeof(line), ")   |   ");
    pak_sb_append(line, &p, (int)sizeof(line), BF64_VER_FULL);
    vga_print_at(3, 2, line, 0x1F);

    vga_fill_rect(5, 2, 5, 77, (char)0xC4, 0x1B);
    vga_print_at(6, 2, "CPU REGISTER DUMP:", 0x1B);

    /* Row 8: EIP, CS, EFLAGS */
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "EIP="); sb_hex(line, &p, (int)sizeof(line), f->eip, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   CS ="); sb_hex(line, &p, (int)sizeof(line), f->cs & 0xFFFFU, 4);
    pak_sb_append(line, &p, (int)sizeof(line), "       EFLAGS="); sb_hex(line, &p, (int)sizeof(line), f->eflags, 8);
    vga_print_at(8, 4, line, 0x1F);

    /* Row 9: ESP, EBP */
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "ESP="); sb_hex(line, &p, (int)sizeof(line), fault_esp, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   EBP="); sb_hex(line, &p, (int)sizeof(line), f->ebp, 8);
    vga_print_at(9, 4, line, 0x1F);

    /* Row 11: EAX, EBX, ECX, EDX */
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "EAX="); sb_hex(line, &p, (int)sizeof(line), f->eax, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   EBX="); sb_hex(line, &p, (int)sizeof(line), f->ebx, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   ECX="); sb_hex(line, &p, (int)sizeof(line), f->ecx, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   EDX="); sb_hex(line, &p, (int)sizeof(line), f->edx, 8);
    vga_print_at(11, 4, line, 0x1F);

    /* Row 12: ESI, EDI, CR0, CR2 */
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "ESI="); sb_hex(line, &p, (int)sizeof(line), f->esi, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   EDI="); sb_hex(line, &p, (int)sizeof(line), f->edi, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   CR0="); sb_hex(line, &p, (int)sizeof(line), cr0, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   CR2="); sb_hex(line, &p, (int)sizeof(line), cr2, 8);
    vga_print_at(12, 4, line, 0x1F);

    /* Row 13: DS, ES, FS, GS */
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "DS ="); sb_hex(line, &p, (int)sizeof(line), f->ds & 0xFFFFU, 4);
    pak_sb_append(line, &p, (int)sizeof(line), "       ES ="); sb_hex(line, &p, (int)sizeof(line), f->es & 0xFFFFU, 4);
    pak_sb_append(line, &p, (int)sizeof(line), "       FS ="); sb_hex(line, &p, (int)sizeof(line), f->fs & 0xFFFFU, 4);
    pak_sb_append(line, &p, (int)sizeof(line), "       GS ="); sb_hex(line, &p, (int)sizeof(line), f->gs & 0xFFFFU, 4);
    vga_print_at(13, 4, line, 0x1F);

    /* Row 15: Heap Summary */
    KHeapStats hs;
    kheap_stats(&hs);
    vga_fill_rect(15, 2, 15, 77, (char)0xC4, 0x1B);
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Heap      : Base=");
    sb_hex(line, &p, (int)sizeof(line), hs.base_addr, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "  Used=");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.used_bytes / 1024U);
    pak_sb_append(line, &p, (int)sizeof(line), " KB / ");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.total_bytes / 1024U);
    pak_sb_append(line, &p, (int)sizeof(line), " KB  (Blocks: ");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.used_blocks);
    pak_sb_char(line, &p, (int)sizeof(line), ')');
    vga_print_at(17, 2, line, 0x1F);

    vga_print_at(19, 2, "A fatal system exception occurred in a protected kernel/OS layer.", 0x1E);
    vga_print_at(20, 2, "Execution has been halted to prevent file system corruption.", 0x1F);

    vga_fill_rect(24, 0, 24, 79, ' ', 0x4F);
    vga_print_center(24, "Press R to reboot immediately.", 0x4F);

#ifndef BF64_HOST_TEST
    if (g_boot_info.boot_drive >= 0x80) {
        fs_set_shutdown_state(SHUTDOWN_DIRTY_PANIC);
    }
    kbd_flush();
    for (;;) {
        uint8_t st = inb(0x64);
        if (st & 0x01) {
            uint8_t sc = inb(0x60);
            if (!(st & 0x20) && sc == 0x13) sys_reboot(); /* 'R' Set-1 scancode */
        }
    }
#endif
}

const char *exc_last_fault(uint8_t vt) {
    return (vt < VC_COUNT) ? s_last_fault[vt] : s_last_fault[0];
}

static bool vec_has_hw_errcode(uint32_t vec) {
    return vec < 32U && ((0x00027D00U & (1U << vec)) != 0);
}

/* --- Central CPU Exception Dispatcher (called from isr_common_stub) --- */

void idt_exception_handler(ExcFrame *frame) {
    uint32_t cr0 = 0, cr2 = 0;
#ifndef BF64_HOST_TEST
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
#endif

    /* Normalize software INT (e.g. int $0x08 / int $0x0C) on error-code vectors:
     * software INT does not push an error code, so EIP/CS/EFLAGS sit 4 bytes lower. */
    ExcFrame norm = *frame;
    uint32_t fault_esp = (uint32_t)(uintptr_t)&frame->eip;
    if (vec_has_hw_errcode(norm.vector) && norm.cs != 0x08U && norm.eip == 0x08U) {
        norm.eflags   = frame->cs;
        norm.cs       = 0x08U;
        norm.eip      = frame->err_code;
        norm.err_code = 0U;
        fault_esp     = (uint32_t)(uintptr_t)&frame->err_code;
    }

    ExcContext *ctx = active_exc_ctx();

    /* Tier 1: Recoverable isolated task (can_recover == 1, non-#DF) */
    if (!s_in_panic && norm.vector != 8U && ctx->can_recover) {
        ctx->can_recover = 0;
        ctx->faulted     = 1;
        ctx->fault_vec   = norm.vector;
        ctx->fault_err   = norm.err_code;
        ctx->fault_eip   = norm.eip;
        ctx->fault_cr2   = cr2;
#ifdef BF64_HOST_TEST
        longjmp(s_host_exc_jmp, 1);
#else
        exc_try_abort(ctx);
#endif
    }

    /* Tier 2: Fatal Kernel / OS / Double Fault -> Kernel Panic BSOD */
    kernel_panic_bsod(&norm, fault_esp, cr0, cr2);
}

/* --- Protected Task Isolation Runner --- */

#ifndef BF64_HOST_TEST
static void show_fault_screen(const char *fname, uint16_t tid,
                              uint32_t fvec, uint32_t ferr, uint32_t feip,
                              uint32_t fcr2, uint32_t freed) {
    /* Full-screen Kernel-Panic-style layout without any red (0x1F blue + 0x70 light-gray bars) */
    vga_cursor_enable(false);
    vga_fill_rect(0, 0, 24, 79, ' ', 0x1F);
    vga_fill_rect(0, 0, 0, 79, ' ', 0x70);
    vga_print_center(0, "*** BF64 ATLAS PROGRAM FAULT ***", 0x70);

    char line[80];
    int p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Exception : ");
    pak_sb_append(line, &p, (int)sizeof(line), exc_vector_mnemonic(fvec));
    pak_sb_append(line, &p, (int)sizeof(line), " - ");
    pak_sb_append(line, &p, (int)sizeof(line), exc_vector_desc(fvec));
    pak_sb_append(line, &p, (int)sizeof(line), " (Vec ");
    sb_hex(line, &p, (int)sizeof(line), fvec, 2);
    pak_sb_append(line, &p, (int)sizeof(line), ", Err ");
    sb_hex(line, &p, (int)sizeof(line), ferr, 8);
    pak_sb_char(line, &p, (int)sizeof(line), ')');
    vga_print_at(2, 2, line, 0x1E);

    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Context   : TID ");
    pak_sb_u32(line, &p, (int)sizeof(line), tid);
    pak_sb_append(line, &p, (int)sizeof(line), " (");
    pak_sb_append(line, &p, (int)sizeof(line), fname[0] ? fname : "Task");
    pak_sb_append(line, &p, (int)sizeof(line), ")   |   ");
    pak_sb_append(line, &p, (int)sizeof(line), BF64_VER_FULL);
    vga_print_at(3, 2, line, 0x1F);

    vga_fill_rect(5, 2, 5, 77, (char)0xC4, 0x1B);
    vga_print_at(6, 2, "FAULT DETAILS:", 0x1B);

    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "EIP="); sb_hex(line, &p, (int)sizeof(line), feip, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   ERR="); sb_hex(line, &p, (int)sizeof(line), ferr, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "   CR2="); sb_hex(line, &p, (int)sizeof(line), fcr2, 8);
    vga_print_at(8, 4, line, 0x1F);

    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Reclaimed : ");
    if (freed >= 1024U) {
        pak_sb_u32(line, &p, (int)sizeof(line), freed / 1024U);
        pak_sb_append(line, &p, (int)sizeof(line), " KB");
    } else {
        pak_sb_u32(line, &p, (int)sizeof(line), freed);
        pak_sb_append(line, &p, (int)sizeof(line), " B");
    }
    pak_sb_append(line, &p, (int)sizeof(line), " (isolated task memory automatically freed)");
    vga_print_at(10, 4, line, 0x1F);

    KHeapStats hs;
    kheap_stats(&hs);
    vga_fill_rect(12, 2, 12, 77, (char)0xC4, 0x1B);
    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Heap      : Base=");
    sb_hex(line, &p, (int)sizeof(line), hs.base_addr, 8);
    pak_sb_append(line, &p, (int)sizeof(line), "  Used=");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.used_bytes / 1024U);
    pak_sb_append(line, &p, (int)sizeof(line), " KB / ");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.total_bytes / 1024U);
    pak_sb_append(line, &p, (int)sizeof(line), " KB  (Blocks: ");
    pak_sb_u32(line, &p, (int)sizeof(line), hs.used_blocks);
    pak_sb_char(line, &p, (int)sizeof(line), ')');
    vga_print_at(14, 2, line, 0x1F);

    vga_print_at(17, 2, "The isolated program encountered a CPU exception and was terminated.", 0x1E);
    vga_print_at(18, 2, "The kernel, OS shell, and other virtual monitors remain unaffected.", 0x1F);

    vga_fill_rect(24, 0, 24, 79, ' ', 0x70);
    vga_print_center(24, "Press ENTER or ESC to return to the shell.", 0x70);

    kbd_flush();
    for (;;) {
        uint16_t k = kbd_getkey();
        if (k == KEY_ENTER || k == KEY_ESC) break;
    }
    vga_init_shell();
}
#endif

bool exc_run_isolated(uint16_t tid, const char *name, exc_task_fn fn, void *arg) {
    if (!fn) return true;

    ExcContext *ctx = active_exc_ctx();
    ExcContext prev = *ctx;
    uint32_t saved_lock = g_preempt_lock;

    k_memset(ctx, 0, sizeof(*ctx));
    ctx->tid = tid;
    if (name) {
        for (int i = 0; i < 15 && name[i]; i++) ctx->name[i] = name[i];
    }
    ctx->can_recover = 1U;

#ifdef BF64_HOST_TEST
    if (setjmp(s_host_exc_jmp) == 0) {
#else
    if (exc_try_enter(ctx) == 0) {
#endif
        fn(arg);
        *ctx = prev;
        return true;
    }

    /* Fault occurred inside isolated task: capture info, reclaim memory, restore context */
    g_preempt_lock = saved_lock;
    uint32_t fvec = ctx->fault_vec;
    uint32_t ferr = ctx->fault_err;
    uint32_t feip = ctx->fault_eip;
    uint32_t fcr2 = ctx->fault_cr2;
    char fname[16];
    k_memcpy(fname, ctx->name, sizeof(fname));
    uint32_t freed = kfree_by_owner(tid);

    *ctx = prev;

    uint8_t vt = sched_current_vt();
    if (vt >= VC_COUNT) vt = 0;
    char *msg = s_last_fault[vt];
    int p = 0;
    msg[0] = 0;
    pak_sb_append(msg, &p, 112, "fault: task terminated (");
    pak_sb_append(msg, &p, 112, exc_vector_mnemonic(fvec));
    pak_sb_append(msg, &p, 112, ", vec ");
    sb_hex(msg, &p, 112, fvec, 2);
    pak_sb_append(msg, &p, 112, ") EIP=");
    sb_hex(msg, &p, 112, feip, 8);
    pak_sb_append(msg, &p, 112, " TID=");
    pak_sb_u32(msg, &p, 112, tid);
    if (fname[0]) {
        pak_sb_append(msg, &p, 112, " (");
        pak_sb_append(msg, &p, 112, fname);
        pak_sb_char(msg, &p, 112, ')');
    }
    if (freed > 0) {
        pak_sb_append(msg, &p, 112, " [FREED ");
        if (freed >= 1024U) {
            pak_sb_u32(msg, &p, 112, freed / 1024U);
            pak_sb_append(msg, &p, 112, " KB]");
        } else {
            pak_sb_u32(msg, &p, 112, freed);
            pak_sb_append(msg, &p, 112, " B]");
        }
    }
    (void)ferr;
    (void)fcr2;
#ifndef BF64_HOST_TEST
    if (vga_gfx_is_active() && (vga_gfx_owner_tid() == tid || vt == vga_active_vt())) {
        vga_gfx_leave();
    }
    if (vt == vga_active_vt()) {
        show_fault_screen(fname, tid, fvec, ferr, feip, fcr2, freed);
    }
#endif
    vga_shell_puts(msg);
    return false;
}
