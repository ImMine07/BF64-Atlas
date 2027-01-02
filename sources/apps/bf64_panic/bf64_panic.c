#include "../../pak/pak_abi.h"

/* =========================================================================
 * BF64 Atlas - Fault, Error & Kernel Panic Tester (32-bit BF64APP)
 *   - Runs natively on BF64 Atlas at 0x00068000 inside IDT Tier-1 isolation
 *   - Tab 1: Tier 1 Isolated CPU Exceptions (OS survives + heap reclaimed)
 *   - Tab 2: Tier 2 Kernel Panic BSOD / Triple Fault / Hard Hang (Fatal)
 *   - Tab 3: Extended Heap, OOM Exhaustion & PIT 100 Hz Preemption Stress
 * ========================================================================= */

#define APP_OWNER_TID   4U /* TID_USER_APP */

static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;

typedef struct {
    const char *label;
    const char *desc1;
    const char *desc2;
    bool        fatal;
    void      (*action)(void);
} TestItem;

/* --- Tier 1: Isolated CPU Exception Triggers (OS Must Survive) --- */

static void trigger_de(void) {
    if (s_heap) {
        uint8_t *p = (uint8_t *)s_heap->alloc(16384U, APP_OWNER_TID);
        if (p) s_ms->memset(p, 0xDE, 16384U);
    }
    __asm__ volatile(
        "xor %%edx, %%edx\n\t"
        "mov $1, %%eax\n\t"
        "xor %%ecx, %%ecx\n\t"
        "div %%ecx\n\t"
        : : : "eax", "ecx", "edx"
    );
}

static void trigger_ud(void) {
    if (s_heap) {
        uint8_t *p = (uint8_t *)s_heap->alloc(32768U, APP_OWNER_TID);
        if (p) s_ms->memset(p, 0xAA, 32768U);
    }
    __asm__ volatile("ud2");
}

static void trigger_bp(void) {
    __asm__ volatile("int $3");
}

static void trigger_of(void) {
    __asm__ volatile(
        "mov $0x7FFFFFFF, %%eax\n\t"
        "add $1, %%eax\n\t"
        "into\n\t"
        : : : "eax"
    );
}

static void trigger_br(void) {
    static volatile int32_t bounds[2] = { 0, 10 };
    __asm__ volatile(
        "mov $99, %%eax\n\t"
        "bound %%eax, %0\n\t"
        : : "m"(bounds) : "eax"
    );
}

static void trigger_gp(void) {
    /* Loading invalid selector 0x1234 into DS raises real hardware #GP(0x1234) */
    __asm__ volatile(
        "mov $0x1234, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        : : : "eax"
    );
}

static void trigger_ss(void) {
    __asm__ volatile("int $0x0C");
}

static void trigger_nm(void) {
    __asm__ volatile("int $0x07");
}

/* --- Tier 2: Fatal Kernel Panic BSOD / Triple Fault / Hard Hang --- */

static void trigger_df_bsod(void) {
    /* Vector 0x08 (#DF) is non-recoverable in BF64 IDT -> triggers Kernel Panic BSOD */
    __asm__ volatile(
        "mov $0xDEADBEEF, %%eax\n\t"
        "mov $0xCAFEBABE, %%ebx\n\t"
        "mov $0x1337C0DE, %%ecx\n\t"
        "mov $0xBF640008, %%edx\n\t"
        "int $0x08\n\t"
        : : : "eax", "ebx", "ecx", "edx"
    );
}

static void trigger_df_dirty_heap(void) {
    if (s_heap) {
        uint8_t *p = (uint8_t *)s_heap->alloc(65536U, APP_OWNER_TID);
        if (p) s_ms->memset(p, 0x55, 65536U);
    }
    __asm__ volatile(
        "mov $0x11111111, %%eax\n\t"
        "mov $0x22222222, %%ebx\n\t"
        "mov $0x33333333, %%ecx\n\t"
        "mov $0x44444444, %%edx\n\t"
        "int $0x08\n\t"
        : : : "eax", "ebx", "ecx", "edx"
    );
}

static void trigger_triple_fault(void) {
    struct __attribute__((packed)) {
        uint16_t limit;
        uint32_t base;
    } null_idt = { 0, 0 };
    __asm__ volatile(
        "cli\n\t"
        "lidt %0\n\t"
        "ud2\n\t"
        : : "m"(null_idt)
    );
}

static void trigger_hard_hang(void) {
    s_tui->draw_base("BF64 Atlas - Hard Hang Active", "CPU frozen with CLI + HLT (Reset VM to recover)");
    s_tui->draw_dialog("Hard Hang (CLI + HLT)");
    s_vga->print_center(10, "Interrupts disabled (IF=0) and CPU halted.", SM_RED);
    s_vga->print_center(12, "PIT 250 Hz timer and Alt+F1..F4 cannot preempt.", SM_YEL);
    s_vga->print_center(14, "Use VM Reset / Power Cycle to exit this state.", SM_TEXT);
    __asm__ volatile("cli");
    for (;;) {
        __asm__ volatile("hlt");
    }
}

/* --- Tab 3: Heap, OOM & Preemption Stress Tests (Non-Fatal) --- */

static void stress_alloc_64k(void) {
    if (!s_heap) {
        s_tui->notice("ERROR: kheap.pak is unavailable.", SM_RED, "Press any key.", SM_YEL);
        return;
    }
    uint8_t *p = (uint8_t *)s_heap->zalloc(65536U, APP_OWNER_TID);
    if (!p) {
        s_tui->notice("ALLOC FAILED: Out of Extended Heap memory!", SM_RED,
                      "Try freeing app blocks first.", SM_YEL);
        return;
    }
    p[0] = 0xBF;
    p[65535] = 0x64;

    char msg[56];
    int pos = 0; msg[0] = 0;
    s_ms->sb_append(msg, &pos, (int)sizeof(msg), "Allocated 64 KB! App total: ");
    s_ms->sb_u32(msg, &pos, (int)sizeof(msg), s_heap->owner_bytes(APP_OWNER_TID) / 1024U);
    s_ms->sb_append(msg, &pos, (int)sizeof(msg), " KB");
    s_tui->notice(msg, SM_GRN, "Switch to VT2 (Alt+F2) to inspect TASK LIST / SYSINFO.", SM_YEL);
}

static void stress_free_all(void) {
    if (!s_heap) return;
    uint32_t freed = s_heap->free_by_owner(APP_OWNER_TID);
    char msg[56];
    int pos = 0; msg[0] = 0;
    s_ms->sb_append(msg, &pos, (int)sizeof(msg), "Reclaimed ");
    s_ms->sb_u32(msg, &pos, (int)sizeof(msg), freed / 1024U);
    s_ms->sb_append(msg, &pos, (int)sizeof(msg), " KB owned by App (TID 4).");
    s_tui->notice(msg, SM_GRN, "Press any key to continue.", SM_YEL);
}

static void stress_oom_recovery(void) {
    if (!s_heap) return;
    s_tui->draw_dialog("OOM Exhaustion Stress Test");
    s_vga->print_center(10, "Allocating 256 KB chunks until OOM (NULL)...", SM_YEL);

    uint32_t chunks = 0;
    while (chunks < 4096U) {
        void *p = s_heap->alloc(262144U, APP_OWNER_TID);
        if (!p) break;
        chunks++;
    }
    uint32_t peak_kb = chunks * 256U;
    uint32_t freed   = s_heap->free_by_owner(APP_OWNER_TID);

    char l1[56], l2[56];
    int p1 = 0, p2 = 0;
    l1[0] = 0; l2[0] = 0;
    s_ms->sb_append(l1, &p1, (int)sizeof(l1), "OOM hit cleanly after ");
    s_ms->sb_u32(l1, &p1, (int)sizeof(l1), peak_kb);
    s_ms->sb_append(l1, &p1, (int)sizeof(l1), " KB (NULL returned).");
    s_ms->sb_append(l2, &p2, (int)sizeof(l2), "Freed ");
    s_ms->sb_u32(l2, &p2, (int)sizeof(l2), freed / 1024U);
    s_ms->sb_append(l2, &p2, (int)sizeof(l2), " KB cleanly. Press any key.");
    s_tui->notice(l1, SM_GRN, l2, SM_YEL);
}

static void stress_leak_and_crash(void) {
    if (s_heap) {
        uint8_t *p = (uint8_t *)s_heap->alloc(131072U, APP_OWNER_TID);
        if (p) s_ms->memset(p, 0xCC, 131072U);
    }
    /* Trigger #DE so OS must reclaim the 128 KB leak automatically */
    __asm__ volatile(
        "xor %%edx, %%edx\n\t"
        "mov $1, %%eax\n\t"
        "xor %%ecx, %%ecx\n\t"
        "div %%ecx\n\t"
        : : : "eax", "ecx", "edx"
    );
}

static void stress_cpu_burn(void) {
    s_tui->draw_base("BF64 Atlas - CPU Preemption Stress", "ESC=Stop Loop   Alt+F2..F4=Switch Monitor Live");
    s_tui->draw_dialog("100% CPU Burn Loop (Preemption Test)");
    s_vga->print_center(9,  "Running tight busy-loop without voluntary yield.", SM_HDR);
    s_vga->print_center(11, "Try Alt+F2 (or Alt+2) to verify PIT 250 Hz preemption!", SM_YEL);
    s_vga->print_center(16, "Press ESC on this monitor to stop and return.", SM_TEXT);

    uint32_t iter = 0;
    for (;;) {
        iter++;
        if ((iter & 0xFFFFU) == 0) {
            if (s_kbd->check_esc()) break;
            char line[48];
            int p = 0; line[0] = 0;
            s_ms->sb_append(line, &p, (int)sizeof(line), "Iterations (x64K): ");
            s_ms->sb_u32(line, &p, (int)sizeof(line), iter >> 16);
            s_vga->fill_rect(13, 15, 13, 64, ' ', SM_TEXT);
            s_vga->print_center(13, line, SM_GRN);
        }
    }
}

/* --- Menu Tables (3 Tabs) --- */

static const TestItem s_tab0[] = {
    { "#DE  Divide by Zero (Vec 0x00) + 16 KB Leak",
      "Executes integer DIV by 0 after leaking 16 KB on Extended Heap.",
      "Expected: OS catches #DE, frees 16 KB, returns safely to shell.", false, trigger_de },
    { "#UD  Invalid Opcode UD2 (Vec 0x06) + 32 KB Leak",
      "Executes undefined instruction UD2 after leaking 32 KB on Heap.",
      "Expected: OS catches #UD, frees 32 KB, returns safely to shell.", false, trigger_ud },
    { "#GP  General Protection Fault (Vec 0x0D)",
      "Loads invalid segment selector 0x1234 into DS (real HW #GP).",
      "Expected: OS catches #GP(0D), preserves DS, returns to shell.",   false, trigger_gp },
    { "#BP  Breakpoint Trap INT 3 (Vec 0x03)",
      "Executes INT 3 breakpoint instruction inside isolated app.",
      "Expected: OS catches #BP(03) and returns cleanly to shell.",      false, trigger_bp },
    { "#OF  Overflow Trap INTO (Vec 0x04)",
      "Triggers signed 32-bit overflow (OF=1) followed by INTO.",
      "Expected: OS catches #OF(04) and returns cleanly to shell.",      false, trigger_of },
    { "#BR  BOUND Range Exceeded (Vec 0x05)",
      "Tests index 99 against [0..10] using x86 BOUND instruction.",
      "Expected: OS catches #BR(05) and returns cleanly to shell.",      false, trigger_br },
    { "#SS  Stack Segment Fault (Vec 0x0C)",
      "Raises Stack Segment Fault exception vector 0x0C.",
      "Expected: OS catches #SS(0C) and returns cleanly to shell.",      false, trigger_ss },
    { "#NM  Device Not Available (Vec 0x07)",
      "Raises FPU/Coprocessor Not Available vector 0x07.",
      "Expected: OS catches #NM(07) and returns cleanly to shell.",      false, trigger_nm }
};

static const TestItem s_tab1[] = {
    { "#DF  Kernel Panic BSOD (Double Fault + Reg Pattern)",
      "Raises non-recoverable #DF (Vec 0x08) with DEADBEEF/CAFEBABE regs.",
      "FATAL: Shows BF64 Kernel Panic BSOD; press R on BSOD to reboot.", true, trigger_df_bsod },
    { "#DF  Kernel Panic BSOD (64 KB Dirty Heap Check)",
      "Allocates 64 KB then triggers #DF with 1111/2222/3333/4444 regs.",
      "FATAL: Verifies live Heap stats & register dump on Panic BSOD.",  true, trigger_df_dirty_heap },
    { "Triple Fault (Null IDT + UD2 -> Instant CPU Reset)",
      "Loads zero-limit IDTR via LIDT and executes UD2.",
      "FATAL: Triggers hardware Triple Fault (immediate VM reboot!).",   true, trigger_triple_fault },
    { "Hard Hang (CLI + HLT Uninterruptible Freeze)",
      "Disables interrupts (CLI) and halts CPU in an infinite loop.",
      "FATAL: Freezes PIT timer & Alt+F1..F4; requires VM power reset.", true, trigger_hard_hang }
};

static const TestItem s_tab2[] = {
    { "Allocate 64 KB on Extended Heap (kheap.pak)",
      "Allocates a 64 KB block owned by TID 4 (updates live heap bar).",
      "Non-fatal: Check Alt+F2 SYSINFO to verify heap usage growth.",    false, stress_alloc_64k },
    { "Free All App Heap Blocks (kfree_by_owner)",
      "Reclaims every test allocation owned by this app (TID 4).",
      "Non-fatal: Verifies clean manual reclamation and coalescing.",    false, stress_free_all },
    { "OOM Exhaustion & Clean Recovery Test",
      "Allocates 256 KB blocks until kalloc() returns NULL, then frees.",
      "Non-fatal: Verifies allocator never crashes or corrupts on OOM.", false, stress_oom_recovery },
    { "Leak 128 KB + Trigger #DE (Auto-Reclaim Test)",
      "Allocates 128 KB without freeing, then triggers Divide-by-Zero.",
      "Expected: Shell shows ?TASK FAULT #DE [FREED 128+ KB].",          false, stress_leak_and_crash },
    { "CPU Burn Loop (PIT 250 Hz Preemption / Alt+F2)",
      "Runs a 100% CPU loop without yield; press Alt+F2 while running.",
      "Non-fatal: Verifies preemptive multitasking; ESC stops loop.",    false, stress_cpu_burn }
};

static const TestItem *tab_items(int tab, int *out_cnt) {
    if (tab == 0) { *out_cnt = (int)(sizeof(s_tab0) / sizeof(s_tab0[0])); return s_tab0; }
    if (tab == 1) { *out_cnt = (int)(sizeof(s_tab1) / sizeof(s_tab1[0])); return s_tab1; }
    *out_cnt = (int)(sizeof(s_tab2) / sizeof(s_tab2[0]));
    return s_tab2;
}

/* --- TUI Renderer --- */

static void draw_heap_strip(void) {
    s_vga->fill_rect(2, 0, 2, 79, ' ', 0x1B);
    if (!s_heap) {
        s_vga->print_at(2, 2, "Extended Heap: unavailable", SM_RED);
        return;
    }
    KHeapStats hs;
    s_heap->stats(&hs);
    uint32_t app_kb = s_heap->owner_bytes(APP_OWNER_TID) / 1024U;

    char line[78];
    int p = 0; line[0] = 0;
    s_ms->sb_append(line, &p, (int)sizeof(line), "Heap: ");
    s_ms->sb_u32(line, &p, (int)sizeof(line), hs.used_bytes / 1024U);
    s_ms->sb_append(line, &p, (int)sizeof(line), "/");
    s_ms->sb_u32(line, &p, (int)sizeof(line), hs.total_bytes / 1024U);
    s_ms->sb_append(line, &p, (int)sizeof(line), " KB (Free ");
    s_ms->sb_u32(line, &p, (int)sizeof(line), hs.free_bytes / 1024U);
    s_ms->sb_append(line, &p, (int)sizeof(line), " KB, ");
    s_ms->sb_u32(line, &p, (int)sizeof(line), hs.used_blocks);
    s_ms->sb_append(line, &p, (int)sizeof(line), " blks) | App Leak: ");
    s_ms->sb_u32(line, &p, (int)sizeof(line), app_kb);
    s_ms->sb_append(line, &p, (int)sizeof(line), " KB");
    s_vga->print_at(2, 2, line, 0x1B);
}

static void draw_tabs(int tab) {
    s_vga->fill_rect(4, 2, 4, 77, ' ', SM_TEXT);
    static const char *const names[3] = {
        " [1] Tier-1 Faults ",
        " [2] Kernel Panics ",
        " [3] Heap & Stress "
    };
    int cols[3] = { 4, 29, 54 };
    for (int i = 0; i < 3; i++) {
        uint8_t attr = (i == tab) ? ((i == 1) ? 0x4F : 0x70) : SM_HDR;
        s_vga->print_at(4, cols[i], names[i], attr);
    }
}

static void draw_screen(int tab, int sel) {
    s_vga->cursor_enable(false);
    s_tui->draw_base("BF64 Atlas - Fault, Error & Kernel Panic Tester",
                     "UP/DOWN=Select  LEFT/RIGHT/1-3=Tab  ENTER=Run Test  ESC=Exit");
    draw_heap_strip();
    draw_tabs(tab);

    /* Main list box (rows 5..16) */
    s_vga->draw_box(5, 2, 16, 77, SM_HDR, SM_TEXT);
    const char *box_hdr = (tab == 0) ? " Tier 1: Isolated CPU Exceptions (OS Survives) "
                        : (tab == 1) ? " Tier 2: Fatal Kernel Panic BSOD / CPU Halt "
                                     : " Memory, OOM & Multitask Stress Tests ";
    s_vga->print_center(5, box_hdr, (tab == 1) ? SM_RED : SM_YEL);

    int cnt = 0;
    const TestItem *items = tab_items(tab, &cnt);
    for (int i = 0; i < cnt && i < 10; i++) {
        int row = 7 + i;
        bool is_sel = (i == sel);
        uint8_t attr = is_sel ? (items[i].fatal ? 0x4F : 0x70) : (items[i].fatal ? SM_RED : SM_TEXT);
        s_vga->fill_rect(row, 4, row, 75, ' ', attr);
        s_vga->print_at(row, 5, is_sel ? "> " : "  ", attr);
        s_vga->print_at(row, 7, items[i].label, attr);
    }

    /* Description panel (rows 18..22) */
    s_vga->draw_box(18, 2, 22, 77, SM_HDR, SM_TEXT);
    s_vga->print_at(18, 5, " Test Details ", SM_YEL);
    if (sel >= 0 && sel < cnt) {
        s_vga->print_at(19, 4, items[sel].desc1, SM_HDR);
        s_vga->print_at(20, 4, items[sel].desc2, items[sel].fatal ? SM_RED : SM_GRN);
        s_vga->print_at(21, 4, items[sel].fatal
            ? "Caution: Requires [Y/N] confirmation; halts or reboots VM."
            : "Safe test: Protected by BF64 Atlas IDT Tier-1 / kheap.pak.", SM_YEL);
    }
}

/* --- External App Entry Point (placed at offset 0 via .entry section) --- */

__attribute__((section(".entry")))
int app_main(const BF64PakRegistry *reg, uint8_t dev_id) {
    (void)dev_id;
    if (!reg || reg->magic != BF64_PAK_REG_MAGIC) return -1;

    s_tui  = (const TuiPakApi *)reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)reg->get("vga.pak");
    s_kbd  = (const KbdPakApi *)reg->get("kbd.pak");
    s_ms   = (const MemStrPakApi *)reg->get("memstr.pak");
    s_heap = (const KHeapPakApi *)reg->get("kheap.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms) return -2;

    int tab = 0;
    int sel = 0;

    for (;;) {
        int cnt = 0;
        const TestItem *items = tab_items(tab, &cnt);
        if (sel >= cnt) sel = cnt - 1;
        if (sel < 0) sel = 0;

        draw_screen(tab, sel);

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC || k == 'q' || k == 'Q') {
            break;
        } else if (k == KEY_UP) {
            if (sel > 0) sel--;
        } else if (k == KEY_DOWN) {
            if (sel + 1 < cnt) sel++;
        } else if (k == KEY_LEFT) {
            tab = (tab + 2) % 3;
            sel = 0;
        } else if (k == KEY_RIGHT || k == KEY_TAB) {
            tab = (tab + 1) % 3;
            sel = 0;
        } else if (k == '1') {
            tab = 0; sel = 0;
        } else if (k == '2') {
            tab = 1; sel = 0;
        } else if (k == '3') {
            tab = 2; sel = 0;
        } else if (k == KEY_ENTER) {
            const TestItem *it = &items[sel];
            if (it->fatal) {
                if (!s_tui->confirm_window("BF64 Atlas - Confirm Fatal Test",
                                           "WARNING: FATAL KERNEL PANIC / HALT",
                                           it->desc1,
                                           it->desc2,
                                           "Execute this fatal test now? [Y/N]",
                                           "Y=Execute Fatal Test   N/ESC=Cancel")) {
                    continue;
                }
            }
            it->action();
        }
    }

    /* Clean up any remaining test allocations on normal exit */
    if (s_heap) (void)s_heap->free_by_owner(APP_OWNER_TID);
    s_vga->cursor_enable(true);
    return 0;
}
