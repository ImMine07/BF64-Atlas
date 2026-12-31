/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: VGA 256-Color Graphics & PC Speaker/PLAY
 *   - All Mode 13h hardware / DAC / VRAM primitives delegated to vga256.pak
 * ========================================================================= */

#define BAS_GFX_W     VGA256_W
#define BAS_GFX_H     VGA256_H
#define BAS_GFX_BYTES VGA256_BYTES

#ifndef BF64_HOST_TEST
static inline void bas_outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint8_t bas_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}
#endif

static void bas_vga_init_pal256(BasVm *vm) {
    (void)vm;
    if (s_gfx && s_gfx->reset_pal) s_gfx->reset_pal();
}

static void bas_vga_set_dac_entry(BasVm *vm, uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8) {
    (void)vm;
    if (s_gfx && s_gfx->set_pal) s_gfx->set_pal(idx, r8, g8, b8);
}

static uint8_t bas_gfx_rgb_to_idx(const BasVm *vm, int r, int g, int b) {
    (void)vm;
    return (s_gfx && s_gfx->rgb_to_idx) ? s_gfx->rgb_to_idx(r, g, b) : 15U;
}

static bool bas_gfx_enter_wh(BasVm *vm, int vw, int vh, bool double_buf) {
    if (!s_gfx || !s_gfx->enter) {
        bas_vm_error(vm, "vga256.pak unavailable");
        return false;
    }
    if (!s_gfx->enter(double_buf)) {
        bas_vm_error(vm, "vga256 enter failed");
        return false;
    }
    vm->gfx_virt_w     = (vw > 0) ? vw : BAS_GFX_W;
    vm->gfx_virt_h     = (vh > 0) ? vh : BAS_GFX_H;
    vm->gfx_double_buf = double_buf;
    vm->gfx_active     = true;
    vm->draw_x         = vm->gfx_virt_w / 2;
    vm->draw_y         = vm->gfx_virt_h / 2;
    vm->draw_col       = 15;
    vm->cur_row        = 0;
    vm->cur_col        = 0;
    return true;
}

static bool bas_gfx_enter(BasVm *vm, int mode, bool double_buf) {
    int vw = 320, vh = 200;
    if (mode == 9)       { vw = 640; vh = 350; }
    else if (mode == 12) { vw = 640; vh = 480; }
    else if (mode == 11) { vw = 640; vh = 480; }
    else if (mode == 7)  { vw = 320; vh = 200; }
    return bas_gfx_enter_wh(vm, vw, vh, double_buf);
}

static void bas_gfx_leave(BasVm *vm) {
    if (!vm || !vm->gfx_active) return;
    if (s_gfx && s_gfx->leave) s_gfx->leave();
    vm->gfx_active     = false;
    vm->gfx_double_buf = false;
    s_host->vga_init_shell();
}

static int bas_gfx_sxd(const BasVm *vm, double vx) {
    int x0 = vm->view_active ? vm->view_x1 : 0;
    int x1 = vm->view_active ? vm->view_x2 : (BAS_GFX_W - 1);
    if (vm->win_active && vm->win_x2 != vm->win_x1) {
        double t = (vx - vm->win_x1) / (vm->win_x2 - vm->win_x1);
        return x0 + (int)(t * (double)(x1 - x0) + 0.5);
    }
    int px = (vm->gfx_virt_w == BAS_GFX_W) ? (int)vx : ((int)vx * BAS_GFX_W) / vm->gfx_virt_w;
    return vm->view_active ? (x0 + px) : px;
}

static int bas_gfx_syd(const BasVm *vm, double vy) {
    int y0 = vm->view_active ? vm->view_y1 : 0;
    int y1 = vm->view_active ? vm->view_y2 : (BAS_GFX_H - 1);
    if (vm->win_active && vm->win_y2 != vm->win_y1) {
        double t = (vy - vm->win_y1) / (vm->win_y2 - vm->win_y1);
        if (!vm->win_screen) t = 1.0 - t;
        return y0 + (int)(t * (double)(y1 - y0) + 0.5);
    }
    int py = (vm->gfx_virt_h == BAS_GFX_H) ? (int)vy : ((int)vy * BAS_GFX_H) / vm->gfx_virt_h;
    return vm->view_active ? (y0 + py) : py;
}

static int bas_gfx_sx(const BasVm *vm, int vx) { return bas_gfx_sxd(vm, (double)vx); }
static int bas_gfx_sy(const BasVm *vm, int vy) { return bas_gfx_syd(vm, (double)vy); }

static void bas_gfx_putpx(BasVm *vm, int x, int y, uint8_t col) {
    if (!vm->gfx_active || !s_gfx) return;
    if (vm->view_active && (x < vm->view_x1 || x > vm->view_x2 || y < vm->view_y1 || y > vm->view_y2)) return;
    s_gfx->putpx(x, y, col);
}

static uint8_t bas_gfx_point(const BasVm *vm, double vx, double vy) {
    if (!vm->gfx_active || !s_gfx) return 0;
    return s_gfx->getpx(bas_gfx_sxd(vm, vx), bas_gfx_syd(vm, vy));
}

static void bas_gfx_line(BasVm *vm, double vx0, double vy0, double vx1, double vy1, uint8_t col) {
    if (!vm->gfx_active || !s_gfx) return;
    s_gfx->line(bas_gfx_sxd(vm, vx0), bas_gfx_syd(vm, vy0),
                bas_gfx_sxd(vm, vx1), bas_gfx_syd(vm, vy1), col);
}

static void bas_gfx_box(BasVm *vm, double vx0, double vy0, double vx1, double vy1, uint8_t col, bool filled) {
    if (!vm->gfx_active || !s_gfx) return;
    s_gfx->box(bas_gfx_sxd(vm, vx0), bas_gfx_syd(vm, vy0),
               bas_gfx_sxd(vm, vx1), bas_gfx_syd(vm, vy1), col, filled);
}

static void bas_gfx_paint(BasVm *vm, double vx, double vy, uint8_t fill_col, uint8_t border_col) {
    if (!vm->gfx_active || !s_gfx) return;
    s_gfx->paint(bas_gfx_sxd(vm, vx), bas_gfx_syd(vm, vy), fill_col, border_col);
}

static void bas_gfx_circle(BasVm *vm, double vx, double vy, double vr, uint8_t col) {
    if (!vm->gfx_active || !s_gfx || vr < 0.0) return;
    int sr = (vm->gfx_virt_w == BAS_GFX_W) ? (int)(vr + 0.5) : (int)((vr * (double)BAS_GFX_W) / (double)vm->gfx_virt_w + 0.5);
    s_gfx->circle(bas_gfx_sxd(vm, vx), bas_gfx_syd(vm, vy), sr, col);
}

static void bas_gfx_circle_arc(BasVm *vm, double vx, double vy, double vr, uint8_t col,
                               double start_a, double end_a, double aspect) {
    if (!vm->gfx_active || !s_gfx || vr < 0.0) return;
    const double TAU = 6.28318530717958647692;
    bool line_s = (start_a < 0.0), line_e = (end_a < 0.0);
    if (line_s) start_a = -start_a;
    if (line_e) end_a = -end_a;
    if (end_a <= start_a) end_a += TAU;
    if (aspect <= 0.0) aspect = 1.0;

    int cx = bas_gfx_sxd(vm, vx), cy = bas_gfx_syd(vm, vy);
    double rx = (vm->gfx_virt_w == BAS_GFX_W) ? vr : (vr * (double)BAS_GFX_W) / (double)vm->gfx_virt_w;
    double ry = rx * aspect;
    if (aspect > 1.0) { rx = rx / aspect; ry = (vm->gfx_virt_w == BAS_GFX_W) ? vr : (vr * (double)BAS_GFX_W) / (double)vm->gfx_virt_w; }
    double max_r = (rx > ry) ? rx : ry;
    int steps = (int)(max_r * (end_a - start_a)) + 16;
    if (steps < 24) steps = 24;
    if (steps > 1024) steps = 1024;

    double da = (end_a - start_a) / (double)steps;
    for (int i = 0; i <= steps; i++) {
        double a = start_a + da * (double)i;
        bas_gfx_putpx(vm, cx + (int)(rx * bas_cos(a) + 0.5), cy - (int)(ry * bas_sin(a) + 0.5), col);
    }
    if (line_s) s_gfx->line(cx, cy, cx + (int)(rx * bas_cos(start_a) + 0.5), cy - (int)(ry * bas_sin(start_a) + 0.5), col);
    if (line_e) s_gfx->line(cx, cy, cx + (int)(rx * bas_cos(end_a) + 0.5), cy - (int)(ry * bas_sin(end_a) + 0.5), col);
}

static void bas_gfx_printstring(BasVm *vm, int vx, int vy, const char *txt, uint8_t col) {
    if (!vm->gfx_active || !s_gfx || !txt) return;
    s_gfx->draw_text(bas_gfx_sx(vm, vx), bas_gfx_sy(vm, vy), txt, col);
}

static void bas_gfx_draw_turtle(BasVm *vm, const char *cmd) {
    if (!vm->gfx_active || !cmd) return;
    const char *p = cmd;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (!*p) break;
        bool blank = false, ret_pos = false;
        while (*p == 'B' || *p == 'b' || *p == 'N' || *p == 'n') {
            if (*p == 'B' || *p == 'b') blank = true; else ret_pos = true;
            p++;
        }
        char op = s_ms->toupper(*p);
        if (!op) break;
        p++;
        int ox = (int)vm->draw_x, oy = (int)vm->draw_y, nx = ox, ny = oy;
        if (op == 'C') {
            int val = (int)bas_str_to_i32(p);
            while (*p == '-' || *p == '+' || bas_is_digit(*p)) p++;
            vm->draw_col = (uint8_t)(val & 0xFF);
            continue;
        } else if (op == 'M') {
            bool rel = (*p == '+' || *p == '-');
            int mx = (int)bas_str_to_i32(p);
            while (*p == '-' || *p == '+' || bas_is_digit(*p)) p++;
            if (*p == ',') p++;
            int my = (int)bas_str_to_i32(p);
            while (*p == '-' || *p == '+' || bas_is_digit(*p)) p++;
            nx = rel ? (ox + mx) : mx;
            ny = rel ? (oy + my) : my;
        } else {
            int dist = 1;
            if (bas_is_digit(*p)) { dist = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; }
            if (op == 'U')      { ny -= dist; }
            else if (op == 'D') { ny += dist; }
            else if (op == 'L') { nx -= dist; }
            else if (op == 'R') { nx += dist; }
            else if (op == 'E') { nx += dist; ny -= dist; }
            else if (op == 'F') { nx += dist; ny += dist; }
            else if (op == 'G') { nx -= dist; ny += dist; }
            else if (op == 'H') { nx -= dist; ny -= dist; }
            else continue;
        }
        if (!blank) bas_gfx_line(vm, ox, oy, nx, ny, vm->draw_col);
        if (!ret_pos) { vm->draw_x = (double)nx; vm->draw_y = (double)ny; }
    }
}

static void bas_gfx_pcopy(BasVm *vm) {
    if (!vm->gfx_active || !s_gfx) return;
    s_gfx->flip();
    vm->gfx_flips++;
}

static void bas_pc_speaker(uint32_t freq_hz, uint32_t ms) {
#ifndef BF64_HOST_TEST
    if (freq_hz < 37U || freq_hz > 20000U || ms == 0U) return;
    uint32_t div = 1193180U / freq_hz;
    bas_outb(0x43, 0xB6);
    bas_outb(0x42, (uint8_t)(div & 0xFFU));
    bas_outb(0x42, (uint8_t)((div >> 8) & 0xFFU));
    uint8_t spk = bas_inb(0x61);
    bas_outb(0x61, (uint8_t)(spk | 0x03U));
    if (s_host->k_delay_ms) s_host->k_delay_ms(ms);
    bas_outb(0x61, (uint8_t)(spk & ~0x03U));
#else
    (void)freq_hz; (void)ms;
#endif
}

static void bas_play_mml(BasVm *vm, const char *mml) {
    if (!mml) return;
    static const uint16_t k_note_oct4[12] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494 };
    static const int8_t   k_letter_semi[7] = { 9, 11, 0, 2, 4, 5, 7 };
    int octave = 4, def_len = 4, tempo = 120;
    const char *p = mml;
    while (*p && !vm->aborted && !vm->halted) {
        if (bas_poll_abort(vm)) break;
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (!*p) break;
        char c = s_ms->toupper(*p++);
        if (c == '>') { if (octave < 6) octave++; continue; }
        if (c == '<') { if (octave > 0) octave--; continue; }
        if (c == 'M') { if (*p) p++; continue; }
        if (c == 'O') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 0 && v <= 6) octave = v; continue; }
        if (c == 'L') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 1 && v <= 64) def_len = v; continue; }
        if (c == 'T') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 32 && v <= 255) tempo = v; continue; }
        if (c == 'P' || c == 'R') {
            int len = def_len;
            if (bas_is_digit(*p)) { len = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; }
            if (len < 1) len = 1;
            uint32_t ms = (uint32_t)(240000 / (tempo * len));
            while (*p == '.') { ms += ms / 2U; p++; }
            if (s_host->k_delay_ms && ms > 0U) s_host->k_delay_ms(ms);
            continue;
        }
        if (c == 'N') {
            int nn = (int)bas_str_to_i32(p);
            while (bas_is_digit(*p)) p++;
            uint32_t ms = (uint32_t)(240000 / (tempo * def_len));
            if (nn == 0) { if (s_host->k_delay_ms && ms > 0U) s_host->k_delay_ms(ms); }
            else if (nn >= 1 && nn <= 84) {
                int oct = (nn - 1) / 12, semi = (nn - 1) % 12;
                uint32_t hz = k_note_oct4[semi];
                if (oct < 4) hz >>= (uint32_t)(4 - oct); else if (oct > 4) hz <<= (uint32_t)(oct - 4);
                bas_pc_speaker(hz, ms);
            }
            continue;
        }
        if (c >= 'A' && c <= 'G') {
            int semi = k_letter_semi[c - 'A'], oct = octave;
            if (*p == '#' || *p == '+') { semi++; p++; }
            else if (*p == '-') { semi--; p++; }
            if (semi < 0) { semi += 12; oct--; }
            if (semi >= 12) { semi -= 12; oct++; }
            if (oct < 0) oct = 0;
            if (oct > 6) oct = 6;
            int len = def_len;
            if (bas_is_digit(*p)) { len = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; }
            if (len < 1) len = 1;
            uint32_t ms = (uint32_t)(240000 / (tempo * len));
            while (*p == '.') { ms += ms / 2U; p++; }
            uint32_t hz = k_note_oct4[semi];
            if (oct < 4) hz >>= (uint32_t)(4 - oct); else if (oct > 4) hz <<= (uint32_t)(oct - 4);
            bas_pc_speaker(hz, ms);
        }
    }
}
