#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - 80x25 VGA Driver with 4 Virtual Monitors (VT1..VT4)
 *   - Alt+F1..Alt+F4 switches active monitor instantly via vga_switch_vt()
 *   - Background VTs render into their own 80x25 framebuffer without
 *     disturbing the visible monitor; foreground VT mirrors to 0xB8000
 * ========================================================================= */

#define VGA_COLS 80
#define VGA_ROWS 25

static volatile uint16_t *const VGA_MEM = (volatile uint16_t *)0x000B8000U;

static VConsole s_vcs[VC_COUNT];
static uint8_t  s_active_vt     = 0;
static bool     s_boot_direct   = true; /* Direct 0xB8000 during POST/Setup/Panic */
static bool     s_gfx_active    = false;
static bool     s_gfx_double_buf = false;
static uint16_t s_gfx_owner_tid = 0;
static uint8_t *s_gfx_buf       = NULL; /* 64000 B Mode 13h 320x200 backbuffer */
static uint8_t *s_gfx_font      = NULL; /* 8192 B saved VGA Plane-2 8x16 font */
static uint8_t  s_gfx_pal[256][3];

static void hw_cursor_enable(bool on) {
    if (s_gfx_active) return;
    if (on) {
        outb(0x3D4, 0x0A);
        outb(0x3D5, 13);
        outb(0x3D4, 0x0B);
        outb(0x3D5, 15);
    } else {
        outb(0x3D4, 0x0A);
        outb(0x3D5, 0x20);
    }
}

static void hw_cursor_set(int row, int col) {
    if (s_gfx_active) return;
    if (row < 0) row = 0;
    if (row >= VGA_ROWS) row = VGA_ROWS - 1;
    if (col < 0) col = 0;
    if (col >= VGA_COLS) col = VGA_COLS - 1;
    uint16_t pos = (uint16_t)(row * VGA_COLS + col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

void vga_set_boot_direct(bool direct) {
    if (direct && s_gfx_active) vga_gfx_leave();
    s_boot_direct = direct;
}

VConsole *vga_get_vc(uint8_t vt) {
    if (vt >= VC_COUNT) vt = 0;
    return &s_vcs[vt];
}

VConsole *vga_cur_vc(void) {
    uint8_t vt = sched_current_vt();
    if (vt >= VC_COUNT) return NULL;
    return &s_vcs[vt];
}

uint8_t vga_active_vt(void) {
    return s_active_vt;
}

static uint8_t shell_base_attr(void) {
    if (g_shell_attr != 0U) return g_shell_attr;
    return (g_shell_mode == 0) ? SHELL_CLASSIC_ATTR : SHELL_EXT_ATTR;
}

void vga_vc_init(void) {
    sched_lock();
    uint8_t attr = shell_base_attr();
    uint16_t blank = ((uint16_t)attr << 8) | ' ';
    for (uint8_t i = 0; i < VC_COUNT; i++) {
        k_memset(&s_vcs[i], 0, sizeof(VConsole));
        for (int c = 0; c < VGA_ROWS * VGA_COLS; c++) s_vcs[i].buf[c] = blank;
        s_vcs[i].cursor_on       = true;
        s_vcs[i].cur_drive       = 'C';
        s_vcs[i].cur_dir_id      = 0;
        s_vcs[i].cur_dir_path[0] = '\\';
        s_vcs[i].cur_dir_path[1] = 0;
    }
    s_active_vt   = 0;
    s_boot_direct = false;
    sched_unlock();
}

void vga_switch_vt(uint8_t vt) {
    if (s_boot_direct || s_gfx_active || vt >= VC_COUNT) return;
    if (vt != s_active_vt) {
        sched_lock();
        s_active_vt = vt;
        const uint32_t *src = (const uint32_t *)(const void *)s_vcs[vt].buf;
        volatile uint32_t *dst = (volatile uint32_t *)VGA_MEM;
        for (int i = 0; i < (VGA_ROWS * VGA_COLS) / 2; i++) {
            dst[i] = src[i];
        }
        hw_cursor_enable(s_vcs[vt].cursor_on);
        hw_cursor_set(s_vcs[vt].row, s_vcs[vt].col);
        sched_unlock();
        kbd_flush();
    }
    (void)sched_ensure_vt_task(vt);
}

static uint8_t cur_vt_idx(void) {
    if (s_boot_direct) return 0;
    uint8_t vt = sched_current_vt();
    return (vt < VC_COUNT) ? vt : 0;
}

static bool vt_is_visible(uint8_t vt) {
    if (s_gfx_active) return false;
    return s_boot_direct || (vt == s_active_vt);
}

static uint8_t shell_cur_attr(const VConsole *vc) {
    if (vc->con_black) return CON_TEXT;
    return shell_base_attr();
}

static void put_cell(uint8_t vt, int r, int c, uint16_t cell) {
    if (r < 0 || r >= VGA_ROWS || c < 0 || c >= VGA_COLS) return;
    int off = r * VGA_COLS + c;
    if (!s_boot_direct) s_vcs[vt].buf[off] = cell;
    if (vt_is_visible(vt)) VGA_MEM[off] = cell;
}

void vga_cursor_enable(bool on) {
    sched_lock();
    uint8_t vt = cur_vt_idx();
    s_vcs[vt].cursor_on = on;
    if (vt_is_visible(vt)) hw_cursor_enable(on);
    sched_unlock();
}

void vga_cursor_set(int row, int col) {
    sched_lock();
    if (row < 0) row = 0;
    if (row >= VGA_ROWS) row = VGA_ROWS - 1;
    if (col < 0) col = 0;
    if (col >= VGA_COLS) col = VGA_COLS - 1;
    uint8_t vt = cur_vt_idx();
    s_vcs[vt].row = row;
    s_vcs[vt].col = col;
    if (vt_is_visible(vt)) hw_cursor_set(row, col);
    sched_unlock();
}

void vga_fill_rect(int r0, int c0, int r1, int c1, char ch, uint8_t attr) {
    sched_heartbeat();
    if (r0 < 0) r0 = 0;
    if (c0 < 0) c0 = 0;
    if (r1 >= VGA_ROWS) r1 = VGA_ROWS - 1;
    if (c1 >= VGA_COLS) c1 = VGA_COLS - 1;
    if (r0 > r1 || c0 > c1) return;

    sched_lock();
    uint8_t vt = cur_vt_idx();
    bool vis = vt_is_visible(vt);
    uint16_t cell = ((uint16_t)attr << 8) | (uint8_t)ch;
    for (int r = r0; r <= r1; r++) {
        int base = r * VGA_COLS;
        for (int c = c0; c <= c1; c++) {
            if (!s_boot_direct) s_vcs[vt].buf[base + c] = cell;
            if (vis) VGA_MEM[base + c] = cell;
        }
    }
    sched_unlock();
}

void vga_draw_box(int r0, int c0, int r1, int c1, uint8_t border_attr, uint8_t fill_attr) {
    if (r0 < 0 || c0 < 0 || r1 >= VGA_ROWS || c1 >= VGA_COLS || r0 >= r1 || c0 >= c1) return;
    vga_fill_rect(r0 + 1, c0 + 1, r1 - 1, c1 - 1, ' ', fill_attr);
    sched_lock();
    uint8_t vt = cur_vt_idx();
    uint16_t h = ((uint16_t)border_attr << 8) | 0xCD;
    uint16_t v = ((uint16_t)border_attr << 8) | 0xBA;
    put_cell(vt, r0, c0, ((uint16_t)border_attr << 8) | 0xC9);
    put_cell(vt, r0, c1, ((uint16_t)border_attr << 8) | 0xBB);
    put_cell(vt, r1, c0, ((uint16_t)border_attr << 8) | 0xC8);
    put_cell(vt, r1, c1, ((uint16_t)border_attr << 8) | 0xBC);
    for (int c = c0 + 1; c < c1; c++) {
        put_cell(vt, r0, c, h);
        put_cell(vt, r1, c, h);
    }
    for (int r = r0 + 1; r < r1; r++) {
        put_cell(vt, r, c0, v);
        put_cell(vt, r, c1, v);
    }
    sched_unlock();
}

void vga_print_at(int row, int col, const char *s, uint8_t attr) {
    sched_heartbeat();
    sched_lock();
    uint8_t vt = cur_vt_idx();
    int r = row, c = col;
    uint16_t hi = (uint16_t)attr << 8;
    while (*s && r < VGA_ROWS) {
        if (*s == '\n') {
            r++;
            c = col;
        } else {
            if (c >= 0 && c < VGA_COLS && r >= 0) {
                put_cell(vt, r, c, hi | (uint8_t)(*s));
            }
            c++;
        }
        s++;
    }
    sched_unlock();
}

void vga_print_center(int row, const char *s, uint8_t attr) {
    int len = (int)k_strlen(s);
    int col = (VGA_COLS - len) / 2;
    if (col < 0) col = 0;
    vga_print_at(row, col, s, attr);
}

void vga_init_console_black(void) {
    sched_lock();
    uint8_t vt = cur_vt_idx();
    s_vcs[vt].con_black = true;
    s_vcs[vt].row = 0;
    s_vcs[vt].col = 0;
    s_vcs[vt].cursor_on = false;
    sched_unlock();
    vga_fill_rect(0, 0, VGA_ROWS - 1, VGA_COLS - 1, ' ', CON_TEXT);
    vga_cursor_enable(false);
}

void vga_shell_reset_attr(void) {
    sched_lock();
    s_vcs[cur_vt_idx()].con_black = false;
    sched_unlock();
}

void vga_init_shell(void) {
    sched_lock();
    uint8_t vt = cur_vt_idx();
    s_vcs[vt].con_black = false;
    s_vcs[vt].row = 0;
    s_vcs[vt].col = 0;
    s_vcs[vt].cursor_on = true;
    uint8_t attr = shell_cur_attr(&s_vcs[vt]);
    sched_unlock();
    vga_fill_rect(0, 0, VGA_ROWS - 1, VGA_COLS - 1, ' ', attr);
    vga_cursor_enable(true);
    vga_cursor_set(0, 0);
}

static void shell_scroll_locked(uint8_t vt) {
    VConsole *vc = &s_vcs[vt];
    uint16_t blank = ((uint16_t)shell_cur_attr(vc) << 8) | ' ';
    uint32_t pair  = (uint32_t)blank | ((uint32_t)blank << 16);

    if (!s_boot_direct) {
        uint32_t *bdst = (uint32_t *)(void *)vc->buf;
        const uint32_t *bsrc = (const uint32_t *)(const void *)(vc->buf + VGA_COLS);
        for (int i = 0; i < ((VGA_ROWS - 1) * VGA_COLS) / 2; i++) bdst[i] = bsrc[i];
        uint32_t *blast = (uint32_t *)(void *)(vc->buf + (VGA_ROWS - 1) * VGA_COLS);
        for (int i = 0; i < VGA_COLS / 2; i++) blast[i] = pair;
    }
    if (vt_is_visible(vt)) {
        volatile uint32_t *dst = (volatile uint32_t *)VGA_MEM;
        volatile uint32_t *src = (volatile uint32_t *)(VGA_MEM + VGA_COLS);
        for (int i = 0; i < ((VGA_ROWS - 1) * VGA_COLS) / 2; i++) dst[i] = src[i];
        volatile uint32_t *last = (volatile uint32_t *)(VGA_MEM + (VGA_ROWS - 1) * VGA_COLS);
        for (int i = 0; i < VGA_COLS / 2; i++) last[i] = pair;
    }
    vc->row = VGA_ROWS - 1;
}

static void shell_putc_locked(uint8_t vt, char c) {
    VConsole *vc = &s_vcs[vt];
    if (c == '\r') {
        vc->col = 0;
    } else if (c == '\n') {
        vc->col = 0;
        vc->row++;
        if (vc->row >= VGA_ROWS) shell_scroll_locked(vt);
    } else if (c == '\b') {
        if (vc->col > 0) {
            vc->col--;
        } else if (vc->row > 0) {
            vc->row--;
            vc->col = VGA_COLS - 1;
        }
    } else {
        put_cell(vt, vc->row, vc->col, ((uint16_t)shell_cur_attr(vc) << 8) | (uint8_t)c);
        vc->col++;
        if (vc->col >= VGA_COLS) {
            vc->col = 0;
            vc->row++;
            if (vc->row >= VGA_ROWS) shell_scroll_locked(vt);
        }
    }
}

void vga_shell_putchar(char c) {
    sched_heartbeat();
    sched_lock();
    uint8_t vt = cur_vt_idx();
    shell_putc_locked(vt, c);
    if (vt_is_visible(vt)) hw_cursor_set(s_vcs[vt].row, s_vcs[vt].col);
    sched_unlock();
}

void vga_shell_puts(const char *s) {
    sched_heartbeat();
    sched_lock();
    uint8_t vt = cur_vt_idx();
    while (*s) shell_putc_locked(vt, *s++);
    if (vt_is_visible(vt)) hw_cursor_set(s_vcs[vt].row, s_vcs[vt].col);
    sched_unlock();
}

void vga_shell_put_u32(uint32_t v) {
    char buf[16];
    k_u32_to_str(v, buf);
    vga_shell_puts(buf);
}

void vga_shell_put_u32_pad(uint32_t v, int width) {
    sched_heartbeat();
    char buf[16];
    k_u32_to_str(v, buf);
    sched_lock();
    uint8_t vt = cur_vt_idx();
    int len = 0;
    while (buf[len]) shell_putc_locked(vt, buf[len++]);
    while (len < width) {
        shell_putc_locked(vt, ' ');
        len++;
    }
    if (vt_is_visible(vt)) hw_cursor_set(s_vcs[vt].row, s_vcs[vt].col);
    sched_unlock();
}

void vga_shell_backspace(void) {
    sched_heartbeat();
    sched_lock();
    uint8_t vt = cur_vt_idx();
    VConsole *vc = &s_vcs[vt];
    if (vc->col > 0) {
        vc->col--;
    } else if (vc->row > 0) {
        vc->row--;
        vc->col = VGA_COLS - 1;
    }
    put_cell(vt, vc->row, vc->col, ((uint16_t)shell_cur_attr(vc) << 8) | ' ');
    if (vt_is_visible(vt)) hw_cursor_set(vc->row, vc->col);
    sched_unlock();
}

void vga_vt_puts(uint8_t vt, const char *s) {
    if (vt >= VC_COUNT || !s) return;
    sched_lock();
    while (*s) shell_putc_locked(vt, *s++);
    if (vt_is_visible(vt)) hw_cursor_set(s_vcs[vt].row, s_vcs[vt].col);
    sched_unlock();
}

void vga_print_shell_banner(void) {
    uint8_t vt = cur_vt_idx();
    char vt_tag[2] = { (char)('1' + vt), 0 };
    vga_shell_puts(BF64_VER_FULL "  [VT");
    vga_shell_puts(vt_tag);
    vga_shell_puts("]\n");
    vga_shell_puts("32-bit Protected Mode | Unified BFFS | Alt+F1..F4 Virtual Terminals\n");
    vga_shell_puts("Type HELP for commands, or HELP <topic> to open the manual.\n");
}

/* =========================================================================
 * Kernel VGA 256-Color (Mode 13h: 320x200x256 @ 0xA0000) Graphics Driver
 *   - Owned by KERNEL.SYS and exposed to apps/tools via "vga256.pak"
 *   - Uses genuine BIOS INT 10h (AX=0013h / AX=0003h) via sys_vga_bios_mode
 *   - Automatically restores 80x25 text mode on leave, panic, or task exit
 * ========================================================================= */

static const uint8_t k_vga_ega16[16][3] = {
    {  0,  0,  0 }, {  0,  0, 42 }, {  0, 42,  0 }, {  0, 42, 42 },
    { 42,  0,  0 }, { 42,  0, 42 }, { 42, 21,  0 }, { 42, 42, 42 },
    { 21, 21, 21 }, { 21, 21, 63 }, { 21, 63, 21 }, { 21, 63, 63 },
    { 63, 21, 21 }, { 63, 21, 63 }, { 63, 63, 21 }, { 63, 63, 63 }
};

static inline uint32_t vga_irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) : : "memory");
    return f;
}

static inline void vga_irq_restore(uint32_t f) {
    __asm__ volatile("pushl %0; popfl" : : "r"(f) : "memory", "cc");
}

static void vga_save_plane2_font(uint8_t *buf8k) {
    uint32_t fl = vga_irq_save();
    outb(0x3C4, 0x02); outb(0x3C5, 0x04);
    outb(0x3C4, 0x04); outb(0x3C5, 0x07);
    outb(0x3CE, 0x04); outb(0x3CF, 0x02);
    outb(0x3CE, 0x05); outb(0x3CF, 0x00);
    outb(0x3CE, 0x06); outb(0x3CF, 0x04);
    volatile uint8_t *vram = (volatile uint8_t *)(uintptr_t)0xA0000U;
    for (uint32_t i = 0; i < 8192U; i++) buf8k[i] = vram[i];
    outb(0x3C4, 0x02); outb(0x3C5, 0x03);
    outb(0x3C4, 0x04); outb(0x3C5, 0x02);
    outb(0x3CE, 0x04); outb(0x3CF, 0x00);
    outb(0x3CE, 0x05); outb(0x3CF, 0x10);
    outb(0x3CE, 0x06); outb(0x3CF, 0x0E);
    vga_irq_restore(fl);
}

void vga_gfx_reset_pal(void) {
    for (int i = 0; i < 16; i++) {
        s_gfx_pal[i][0] = (uint8_t)(k_vga_ega16[i][0] * 4);
        s_gfx_pal[i][1] = (uint8_t)(k_vga_ega16[i][1] * 4);
        s_gfx_pal[i][2] = (uint8_t)(k_vga_ega16[i][2] * 4);
    }
    for (int i = 0; i < 16; i++) {
        uint8_t g = (uint8_t)((i * 255) / 15);
        s_gfx_pal[16 + i][0] = g;
        s_gfx_pal[16 + i][1] = g;
        s_gfx_pal[16 + i][2] = g;
    }
    int idx = 32;
    for (int r = 0; r < 6; r++) {
        for (int g = 0; g < 6; g++) {
            for (int b = 0; b < 6; b++) {
                s_gfx_pal[idx][0] = (uint8_t)(r * 51);
                s_gfx_pal[idx][1] = (uint8_t)(g * 51);
                s_gfx_pal[idx][2] = (uint8_t)(b * 51);
                idx++;
            }
        }
    }
    for (int i = 248; i < 256; i++) {
        uint8_t v = (uint8_t)(128 + (i - 248) * 18);
        s_gfx_pal[i][0] = v;
        s_gfx_pal[i][1] = v;
        s_gfx_pal[i][2] = 255;
    }
    if (s_gfx_active) {
        uint32_t fl = vga_irq_save();
        outb(0x3C6, 0xFF);
        outb(0x3C8, 0);
        for (int i = 0; i < 256; i++) {
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][0] >> 2));
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][1] >> 2));
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][2] >> 2));
        }
        vga_irq_restore(fl);
    }
}

void vga_gfx_set_pal(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8) {
    sched_heartbeat();
    s_gfx_pal[idx][0] = r8;
    s_gfx_pal[idx][1] = g8;
    s_gfx_pal[idx][2] = b8;
    if (s_gfx_active) {
        uint32_t fl = vga_irq_save();
        outb(0x3C6, 0xFF);
        outb(0x3C8, idx);
        outb(0x3C9, (uint8_t)(r8 >> 2));
        outb(0x3C9, (uint8_t)(g8 >> 2));
        outb(0x3C9, (uint8_t)(b8 >> 2));
        vga_irq_restore(fl);
    }
}

uint8_t vga_gfx_rgb_to_idx(int r, int g, int b) {
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    uint8_t best = 0;
    int best_d = 0x7FFFFFFF;
    for (int i = 0; i < 256; i++) {
        int dr = r - (int)s_gfx_pal[i][0];
        int dg = g - (int)s_gfx_pal[i][1];
        int db = b - (int)s_gfx_pal[i][2];
        int d = dr * dr + dg * dg + db * db;
        if (d < best_d) {
            best_d = d;
            best = (uint8_t)i;
            if (d == 0) break;
        }
    }
    return best;
}

bool vga_gfx_is_active(void) {
    return s_gfx_active;
}

uint16_t vga_gfx_owner_tid(void) {
    return s_gfx_owner_tid;
}

uint8_t *vga_gfx_backbuf(void) {
    return s_gfx_buf;
}

void vga_gfx_set_double_buf(bool on) {
    s_gfx_double_buf = on;
}

void vga_gfx_clear(uint8_t col) {
    sched_heartbeat();
    if (!s_gfx_active || !s_gfx_buf) return;
    k_memset(s_gfx_buf, col, VGA256_BYTES);
    if (!s_gfx_double_buf) {
        uint32_t c32 = (uint32_t)col | ((uint32_t)col << 8) | ((uint32_t)col << 16) | ((uint32_t)col << 24);
        volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)0xA0000U;
        for (uint32_t i = 0; i < VGA256_BYTES / 4U; i++) dst[i] = c32;
    }
}

static void vga_wait_vsync(void) {
    for (uint32_t t = 0; t < 200000U; t++) {
        if ((inb(0x3DA) & 0x08U) == 0U) break;
    }
    for (uint32_t t = 0; t < 200000U; t++) {
        if ((inb(0x3DA) & 0x08U) != 0U) break;
    }
}

void vga_gfx_flip(void) {
    sched_heartbeat();
    if (!s_gfx_active || !s_gfx_buf) return;
    vga_wait_vsync();
    const uint32_t *src = (const uint32_t *)(const void *)s_gfx_buf;
    volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)0xA0000U;
    for (uint32_t i = 0; i < VGA256_BYTES / 4U; i++) dst[i] = src[i];
}

bool vga_gfx_enter(bool double_buf) {
    if (!s_gfx_buf) {
        s_gfx_buf = (uint8_t *)kzalloc(VGA256_BYTES, TID_KERNEL);
        if (!s_gfx_buf) return false;
    }
    if (!s_gfx_active) {
        if (!s_gfx_font) {
            s_gfx_font = (uint8_t *)kalloc(8192U, TID_KERNEL);
            if (s_gfx_font) vga_save_plane2_font(s_gfx_font);
        }
        s_gfx_active = true;
        sys_vga_bios_mode(0x13U);
    }
    s_gfx_double_buf = double_buf;
    s_gfx_owner_tid  = sched_current_tid();
    vga_gfx_reset_pal();
    vga_gfx_clear(0);
    return true;
}

static bool     s_vga12_active = false;
static uint8_t *s_vga12_buf    = NULL;
static uint8_t *s_vga12_front  = NULL;

void vga_gfx_leave(void) {
    if (!s_gfx_active) return;
    sys_vga_bios_mode(0x03U);
    s_gfx_active     = false;
    s_gfx_double_buf = false;
    s_vga12_active   = false;
    s_gfx_owner_tid  = 0;
    if (s_vga12_buf) {
        kfree(s_vga12_buf);
        s_vga12_buf = NULL;
    }
    if (s_vga12_front) {
        kfree(s_vga12_front);
        s_vga12_front = NULL;
    }

    /* Immediately restore foreground VT text screen and cursor */
    if (!s_boot_direct) {
        sched_lock();
        const uint32_t *src = (const uint32_t *)(const void *)s_vcs[s_active_vt].buf;
        volatile uint32_t *dst = (volatile uint32_t *)VGA_MEM;
        for (int i = 0; i < (VGA_ROWS * VGA_COLS) / 2; i++) dst[i] = src[i];
        hw_cursor_enable(s_vcs[s_active_vt].cursor_on);
        hw_cursor_set(s_vcs[s_active_vt].row, s_vcs[s_active_vt].col);
        sched_unlock();
    }
}

void vga_gfx_putpx(int x, int y, uint8_t col) {
    sched_heartbeat();
    if (!s_gfx_active || !s_gfx_buf) return;
    if (x < 0 || x >= VGA256_W || y < 0 || y >= VGA256_H) return;
    uint32_t off = (uint32_t)y * VGA256_W + (uint32_t)x;
    s_gfx_buf[off] = col;
    if (!s_gfx_double_buf) ((volatile uint8_t *)(uintptr_t)0xA0000U)[off] = col;
}

uint8_t vga_gfx_getpx(int x, int y) {
    if (!s_gfx_active || !s_gfx_buf) return 0;
    if (x < 0 || x >= VGA256_W || y < 0 || y >= VGA256_H) return 0;
    return s_gfx_buf[(uint32_t)y * VGA256_W + (uint32_t)x];
}

void vga_gfx_line(int x0, int y0, int x1, int y1, uint8_t col) {
    if (!s_gfx_active || !s_gfx_buf) return;
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        vga_gfx_putpx(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

void vga_gfx_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled) {
    sched_heartbeat();
    if (!s_gfx_active || !s_gfx_buf) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= VGA256_W) x1 = VGA256_W - 1;
    if (y1 >= VGA256_H) y1 = VGA256_H - 1;
    if (x0 > x1 || y0 > y1) return;
    if (!filled) {
        for (int x = x0; x <= x1; x++) { vga_gfx_putpx(x, y0, col); vga_gfx_putpx(x, y1, col); }
        for (int y = y0; y <= y1; y++) { vga_gfx_putpx(x0, y, col); vga_gfx_putpx(x1, y, col); }
        return;
    }
    uint32_t w = (uint32_t)(x1 - x0 + 1);
    volatile uint8_t *vram = (volatile uint8_t *)(uintptr_t)0xA0000U;
    for (int y = y0; y <= y1; y++) {
        uint32_t off = (uint32_t)y * VGA256_W + (uint32_t)x0;
        k_memset(s_gfx_buf + off, col, w);
        if (!s_gfx_double_buf) {
            for (uint32_t i = 0; i < w; i++) vram[off + i] = col;
        }
    }
}

void vga_gfx_circle(int cx, int cy, int r, uint8_t col) {
    if (!s_gfx_active || !s_gfx_buf || r < 0) return;
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        vga_gfx_putpx(cx + x, cy + y, col); vga_gfx_putpx(cx + y, cy + x, col);
        vga_gfx_putpx(cx - y, cy + x, col); vga_gfx_putpx(cx - x, cy + y, col);
        vga_gfx_putpx(cx - x, cy - y, col); vga_gfx_putpx(cx - y, cy - x, col);
        vga_gfx_putpx(cx + y, cy - x, col); vga_gfx_putpx(cx + x, cy - y, col);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void vga_gfx_paint(int sx, int sy, uint8_t fill_col, uint8_t border_col) {
    sched_heartbeat();
    if (!s_gfx_active || !s_gfx_buf) return;
    if (sx < 0 || sx >= VGA256_W || sy < 0 || sy >= VGA256_H) return;
    uint8_t start_col = s_gfx_buf[(uint32_t)sy * VGA256_W + (uint32_t)sx];
    if (start_col == border_col || start_col == fill_col) return;

    const uint32_t max_stk = 16384U;
    uint16_t *stk = (uint16_t *)kalloc(max_stk * (uint32_t)sizeof(uint16_t), TID_KERNEL);
    if (!stk) return;
    uint32_t sp = 0, iter = 0;
    stk[sp++] = (uint16_t)((uint32_t)sy * VGA256_W + (uint32_t)sx);

    volatile uint8_t *vram = (volatile uint8_t *)(uintptr_t)0xA0000U;
    while (sp > 0U && iter < 65536U) {
        iter++;
        uint32_t off = (uint32_t)stk[--sp];
        int y = (int)(off / VGA256_W);
        int x = (int)(off % VGA256_W);
        uint32_t row_off = (uint32_t)y * VGA256_W;
        if (s_gfx_buf[row_off + (uint32_t)x] == border_col ||
            s_gfx_buf[row_off + (uint32_t)x] == fill_col) continue;

        int lx = x;
        while (lx > 0 && s_gfx_buf[row_off + (uint32_t)(lx - 1)] != border_col &&
               s_gfx_buf[row_off + (uint32_t)(lx - 1)] != fill_col) lx--;
        int rx = x;
        while (rx + 1 < VGA256_W && s_gfx_buf[row_off + (uint32_t)(rx + 1)] != border_col &&
               s_gfx_buf[row_off + (uint32_t)(rx + 1)] != fill_col) rx++;

        uint32_t span = (uint32_t)(rx - lx + 1);
        k_memset(s_gfx_buf + row_off + (uint32_t)lx, fill_col, span);
        if (!s_gfx_double_buf) {
            for (uint32_t i = 0; i < span; i++) vram[row_off + (uint32_t)lx + i] = fill_col;
        }

        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = y + dy;
            if (ny < 0 || ny >= VGA256_H) continue;
            uint32_t nrow = (uint32_t)ny * VGA256_W;
            bool in_span = false;
            for (int cx = lx; cx <= rx; cx++) {
                uint8_t c = s_gfx_buf[nrow + (uint32_t)cx];
                bool fillable = (c != border_col && c != fill_col);
                if (fillable && !in_span) {
                    if (sp < max_stk) stk[sp++] = (uint16_t)(nrow + (uint32_t)cx);
                    in_span = true;
                } else if (!fillable) {
                    in_span = false;
                }
            }
        }
    }
    kfree(stk);
}

void vga_gfx_draw_text(int x, int y, const char *txt, uint8_t col) {
    if (!s_gfx_active || !s_gfx_buf || !txt) return;
    int sx = x;
    while (*txt) {
        uint8_t ch = (uint8_t)*txt++;
        if (s_gfx_font) {
            const uint8_t *glyph = s_gfx_font + (uint32_t)ch * 32U;
            for (int r = 0; r < 8; r++) {
                uint8_t bits = glyph[r * 2] | glyph[r * 2 + 1];
                for (int c = 0; c < 8; c++) {
                    if (bits & (0x80U >> c)) vga_gfx_putpx(sx + c, y + r, col);
                }
            }
        }
        sx += 8;
    }
}

/* =========================================================================
 * VGA Mode 12h (640x480, 16-color planar) Kernel Driver (vga12.pak)
 * ========================================================================= */

bool vga12_is_active(void) {
    return s_gfx_active && s_vga12_active;
}

const uint8_t *vga12_font_8x16(void) {
    return s_gfx_font;
}

void vga12_clear(uint8_t col) {
    sched_heartbeat();
    if (!s_vga12_active || !s_vga12_buf) return;
    for (uint32_t p = 0; p < 4U; p++) {
        uint8_t fill = ((col >> p) & 1U) ? 0xFFU : 0x00U;
        k_memset(s_vga12_buf + p * VGA12_PLANE, fill, VGA12_PLANE);
    }
}

void vga12_putpx(int x, int y, uint8_t col) {
    sched_heartbeat();
    if (!s_vga12_active || !s_vga12_buf) return;
    if (x < 0 || x >= VGA12_W || y < 0 || y >= VGA12_H) return;
    uint32_t off = (uint32_t)y * VGA12_STRIDE + (uint32_t)(x >> 3);
    uint8_t bit  = (uint8_t)(0x80U >> (x & 7));
    uint8_t nbit = (uint8_t)(~bit);
    for (uint32_t p = 0; p < 4U; p++) {
        uint8_t *pl = s_vga12_buf + p * VGA12_PLANE;
        if ((col >> p) & 1U) pl[off] |= bit;
        else                 pl[off] &= nbit;
    }
}

void vga12_hline(int x, int y, int w, uint8_t col) {
    sched_heartbeat();
    if (!s_vga12_active || !s_vga12_buf || w <= 0 || y < 0 || y >= VGA12_H) return;
    int x0 = x, x1 = x + w - 1;
    if (x0 < 0) x0 = 0;
    if (x1 >= VGA12_W) x1 = VGA12_W - 1;
    if (x0 > x1) return;

    uint32_t row = (uint32_t)y * VGA12_STRIDE;
    uint32_t b0  = (uint32_t)(x0 >> 3);
    uint32_t b1  = (uint32_t)(x1 >> 3);
    uint8_t m0   = (uint8_t)(0xFFU >> (x0 & 7));
    uint8_t m1   = (uint8_t)(0xFFU << (7 - (x1 & 7)));

    for (uint32_t p = 0; p < 4U; p++) {
        uint8_t *pl = s_vga12_buf + p * VGA12_PLANE + row;
        bool on = ((col >> p) & 1U) != 0U;
        if (b0 == b1) {
            uint8_t m = (uint8_t)(m0 & m1);
            if (on) pl[b0] |= m; else pl[b0] &= (uint8_t)(~m);
        } else {
            if (on) pl[b0] |= m0; else pl[b0] &= (uint8_t)(~m0);
            if (b1 > b0 + 1U) {
                k_memset(pl + b0 + 1U, on ? 0xFF : 0x00, b1 - b0 - 1U);
            }
            if (on) pl[b1] |= m1; else pl[b1] &= (uint8_t)(~m1);
        }
    }
}

void vga12_fill_rect(int x, int y, int w, int h, uint8_t col) {
    if (!s_vga12_active || !s_vga12_buf || w <= 0 || h <= 0) return;
    int y0 = (y < 0) ? 0 : y;
    int y1 = y + h - 1;
    if (y1 >= VGA12_H) y1 = VGA12_H - 1;
    for (int cy = y0; cy <= y1; cy++) vga12_hline(x, cy, w, col);
}

uint8_t vga12_getpx(int x, int y) {
    if (!s_vga12_active || !s_vga12_buf) return 0U;
    if (x < 0 || x >= VGA12_W || y < 0 || y >= VGA12_H) return 0U;
    uint32_t off = (uint32_t)y * VGA12_STRIDE + (uint32_t)(x >> 3);
    uint8_t mask = (uint8_t)(0x80U >> (x & 7));
    uint8_t col = 0U;
    for (uint32_t p = 0; p < 4U; p++) {
        if (s_vga12_buf[p * VGA12_PLANE + off] & mask) col |= (uint8_t)(1U << p);
    }
    return col;
}

void vga12_line(int x0, int y0, int x1, int y1, uint8_t col) {
    if (!s_vga12_active || !s_vga12_buf) return;
    if (y0 == y1) {
        if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
        vga12_hline(x0, y0, x1 - x0 + 1, col);
        return;
    }
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vga12_putpx(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void vga12_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled) {
    if (!s_vga12_active || !s_vga12_buf) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (filled) {
        vga12_fill_rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, col);
    } else {
        vga12_hline(x0, y0, x1 - x0 + 1, col);
        vga12_hline(x0, y1, x1 - x0 + 1, col);
        for (int y = y0; y <= y1; y++) {
            vga12_putpx(x0, y, col);
            vga12_putpx(x1, y, col);
        }
    }
}

void vga12_circle(int cx, int cy, int r, uint8_t col) {
    if (!s_vga12_active || !s_vga12_buf || r < 0) return;
    if (r == 0) { vga12_putpx(cx, cy, col); return; }
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        vga12_putpx(cx + x, cy + y, col); vga12_putpx(cx + y, cy + x, col);
        vga12_putpx(cx - y, cy + x, col); vga12_putpx(cx - x, cy + y, col);
        vga12_putpx(cx - x, cy - y, col); vga12_putpx(cx - y, cy - x, col);
        vga12_putpx(cx + y, cy - x, col); vga12_putpx(cx + x, cy - y, col);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void vga12_paint(int sx, int sy, uint8_t fill_col, uint8_t border_col) {
    if (!s_vga12_active || !s_vga12_buf) return;
    if (sx < 0 || sx >= VGA12_W || sy < 0 || sy >= VGA12_H) return;
    fill_col &= 0x0FU;
    border_col &= 0x0FU;
    uint8_t start_c = vga12_getpx(sx, sy);
    if (start_c == fill_col || start_c == border_col) return;

    const uint32_t max_stk = 16384U;
    uint32_t *stk = (uint32_t *)kalloc(max_stk * (uint32_t)sizeof(uint32_t), TID_KERNEL);
    if (!stk) return;
    uint32_t sp = 0U, iter = 0U;
    stk[sp++] = ((uint32_t)(uint16_t)sy << 16) | (uint32_t)(uint16_t)sx;
    while (sp > 0U && iter < 65536U) {
        iter++;
        uint32_t pt = stk[--sp];
        int x = (int)(pt & 0xFFFFU);
        int y = (int)(pt >> 16);
        uint8_t cur_c = vga12_getpx(x, y);
        if (cur_c == border_col || cur_c == fill_col) continue;
        int lx = x;
        while (lx > 0) {
            uint8_t c = vga12_getpx(lx - 1, y);
            if (c == border_col || c == fill_col) break;
            lx--;
        }
        int rx = x;
        while (rx + 1 < VGA12_W) {
            uint8_t c = vga12_getpx(rx + 1, y);
            if (c == border_col || c == fill_col) break;
            rx++;
        }
        vga12_hline(lx, y, rx - lx + 1, fill_col);
        for (int dir = -1; dir <= 1; dir += 2) {
            int ny = y + dir;
            if (ny < 0 || ny >= VGA12_H) continue;
            bool in_span = false;
            for (int cx = lx; cx <= rx; cx++) {
                uint8_t c = vga12_getpx(cx, ny);
                if (c != border_col && c != fill_col) {
                    if (!in_span && sp < max_stk) {
                        stk[sp++] = ((uint32_t)(uint16_t)ny << 16) | (uint32_t)(uint16_t)cx;
                        in_span = true;
                    }
                } else {
                    in_span = false;
                }
            }
        }
    }
    kfree(stk);
}

void vga12_draw_text(int x, int y, const char *txt, uint8_t col) {
    if (!s_vga12_active || !s_vga12_buf || !txt) return;
    const uint8_t *font = vga12_font_8x16();
    if (!font) return;
    int cx = x;
    while (*txt) {
        uint8_t ch = (uint8_t)*txt++;
        const uint8_t *glyph = font + (uint32_t)ch * 32U;
        for (int row = 0; row < 16; row++) {
            uint8_t bits = glyph[row];
            if (!bits) continue;
            for (int bit = 0; bit < 8; bit++) {
                if (bits & (uint8_t)(0x80U >> bit)) {
                    vga12_putpx(cx + bit, y + row, col);
                }
            }
        }
        cx += 8;
    }
}

void vga12_set_pal(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8) {
    /* Standard VGA Mode 12h EGA-to-DAC palette mapping for indices 0..15 */
    static const uint8_t k_ega_dac[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07,
        0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F
    };
    uint8_t dac_idx = k_ega_dac[idx & 0x0FU];
    outb(0x3C8, dac_idx);
    outb(0x3C9, (uint8_t)(r8 >> 2));
    outb(0x3C9, (uint8_t)(g8 >> 2));
    outb(0x3C9, (uint8_t)(b8 >> 2));
}

void vga12_blit_linear(const uint8_t *src) {
    sched_heartbeat();
    if (!s_vga12_active || !s_vga12_buf || !src) return;
    uint8_t *p0 = s_vga12_buf;
    uint8_t *p1 = s_vga12_buf + VGA12_PLANE;
    uint8_t *p2 = s_vga12_buf + VGA12_PLANE * 2U;
    uint8_t *p3 = s_vga12_buf + VGA12_PLANE * 3U;
    for (uint32_t i = 0; i < VGA12_PLANE; i++) {
        const uint8_t *s = src + (i << 3);
        uint8_t b0 = 0U, b1 = 0U, b2 = 0U, b3 = 0U;
        for (uint32_t k = 0; k < 8U; k++) {
            uint8_t c = s[k];
            b0 = (uint8_t)((b0 << 1) | (c & 1U));
            b1 = (uint8_t)((b1 << 1) | ((c >> 1) & 1U));
            b2 = (uint8_t)((b2 << 1) | ((c >> 2) & 1U));
            b3 = (uint8_t)((b3 << 1) | ((c >> 3) & 1U));
        }
        p0[i] = b0; p1[i] = b1; p2[i] = b2; p3[i] = b3;
    }
}

void vga12_flip(void) {
    sched_heartbeat();
    if (!s_vga12_active || !s_vga12_buf) return;
    vga_wait_vsync();
    /* Lock scheduler (prevents preemption/VGA reg race) while keeping PIT IRQ0 enabled */
    sched_lock();
    /* Standard VGA Write Mode 0, no Set/Reset, full bit mask */
    outb(0x3CE, 0x01); outb(0x3CF, 0x00);
    outb(0x3CE, 0x03); outb(0x3CF, 0x00);
    outb(0x3CE, 0x05); outb(0x3CF, 0x00);
    outb(0x3CE, 0x08); outb(0x3CF, 0xFF);
    volatile uint32_t *vram = (volatile uint32_t *)(uintptr_t)0xA0000U;
    /* Update all 4 planes together per 16-scanline band to prevent RGB plane-split ghosting */
    const uint32_t total_dw = VGA12_PLANE / 4U;
    const uint32_t band_dw  = 16U * (VGA12_STRIDE / 4U); /* 320 dwords = 16 rows */
    for (uint32_t off = 0; off < total_dw; off += band_dw) {
        uint32_t cnt = total_dw - off;
        if (cnt > band_dw) cnt = band_dw;
        for (uint32_t p = 0; p < 4U; p++) {
            const uint32_t *src = (const uint32_t *)(const void *)(s_vga12_buf + p * VGA12_PLANE) + off;
            if (s_vga12_front && !g_vga12_full_copy) {
                uint32_t *fr = (uint32_t *)(void *)(s_vga12_front + p * VGA12_PLANE) + off;
                bool plane_set = false;
                for (uint32_t i = 0; i < cnt; i++) {
                    uint32_t v = src[i];
                    if (fr[i] != v) {
                        if (!plane_set) {
                            outb(0x3C4, 0x02);
                            outb(0x3C5, (uint8_t)(1U << p));
                            plane_set = true;
                        }
                        vram[off + i] = v;
                        fr[i]         = v;
                    }
                }
            } else {
                outb(0x3C4, 0x02);
                outb(0x3C5, (uint8_t)(1U << p));
                if (s_vga12_front) {
                    uint32_t *fr = (uint32_t *)(void *)(s_vga12_front + p * VGA12_PLANE) + off;
                    for (uint32_t i = 0; i < cnt; i++) {
                        uint32_t v = src[i];
                        vram[off + i] = v;
                        fr[i]         = v;
                    }
                } else {
                    for (uint32_t i = 0; i < cnt; i++) vram[off + i] = src[i];
                }
            }
        }
    }
    outb(0x3C4, 0x02); outb(0x3C5, 0x0F);
    sched_unlock();
}

bool vga12_enter(void) {
    if (!s_vga12_buf) {
        s_vga12_buf = (uint8_t *)kzalloc(VGA12_PLANE * 4U, TID_KERNEL);
        if (!s_vga12_buf) return false;
    }
    if (!s_vga12_front) {
        s_vga12_front = (uint8_t *)kzalloc(VGA12_PLANE * 4U, TID_KERNEL);
    } else {
        k_memset(s_vga12_front, 0, VGA12_PLANE * 4U);
    }
    if (!s_gfx_active) {
        if (!s_gfx_font) {
            s_gfx_font = (uint8_t *)kalloc(8192U, TID_KERNEL);
            if (s_gfx_font) vga_save_plane2_font(s_gfx_font);
        }
        s_gfx_active = true;
    }
    s_vga12_active   = true;
    s_gfx_double_buf = true;
    s_gfx_owner_tid  = sched_current_tid();
    sys_vga_bios_mode(0x12U);
    vga12_clear(15U);
    vga12_flip();
    return true;
}

void vga12_leave(void) {
    vga_gfx_leave();
}

/* Suspend active VGA graphics mode (1=Mode 13h, 2=Mode 12h) for OS modal TUI without freeing backbuffers */
uint8_t vga_gfx_suspend_for_modal(void) {
    if (!s_gfx_active) return 0U;
    uint8_t mode = s_vga12_active ? 2U : 1U;
    sys_vga_bios_mode(0x03U);
    s_gfx_active   = false;
    s_vga12_active = false;
    return mode;
}

/* Restore suspended VGA graphics mode, DAC palette, and exact framebuffer contents */
void vga_gfx_resume_from_modal(uint8_t saved_mode) {
    if (saved_mode == 1U) {
        s_gfx_active   = true;
        s_vga12_active = false;
        sys_vga_bios_mode(0x13U);
        uint32_t fl = vga_irq_save();
        outb(0x3C6, 0xFF);
        outb(0x3C8, 0);
        for (int i = 0; i < 256; i++) {
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][0] >> 2));
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][1] >> 2));
            outb(0x3C9, (uint8_t)(s_gfx_pal[i][2] >> 2));
        }
        vga_irq_restore(fl);
        vga_gfx_flip();
    } else if (saved_mode == 2U) {
        s_gfx_active   = true;
        s_vga12_active = true;
        sys_vga_bios_mode(0x12U);
        uint8_t prev_full = g_vga12_full_copy;
        g_vga12_full_copy = 1U;
        vga12_flip();
        g_vga12_full_copy = prev_full;
    }
}

/* Clean up suspended VGA graphics resources when the hung task is terminated */
void vga_gfx_discard_suspended(void) {
    s_gfx_active     = false;
    s_gfx_double_buf = false;
    s_vga12_active   = false;
    s_gfx_owner_tid  = 0;
    if (s_vga12_buf) {
        kfree(s_vga12_buf);
        s_vga12_buf = NULL;
    }
    if (s_vga12_front) {
        kfree(s_vga12_front);
        s_vga12_front = NULL;
    }
}
