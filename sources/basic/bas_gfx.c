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

static int bas_gfx_phys_w(const BasVm *vm) {
    return (vm && vm->gfx_is_vga12) ? VGA12_W : BAS_GFX_W;
}

static int bas_gfx_phys_h(const BasVm *vm) {
    return (vm && vm->gfx_is_vga12) ? VGA12_H : BAS_GFX_H;
}

static void bas_vga_init_pal256(BasVm *vm) {
    if (vm && vm->gfx_is_vga12) return;
    if (s_gfx && s_gfx->reset_pal) s_gfx->reset_pal();
}

static void bas_vga_set_dac_entry(BasVm *vm, uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8) {
    if (vm && vm->gfx_is_vga12) {
        if (s_v12 && s_v12->set_pal) s_v12->set_pal(idx, r8, g8, b8);
        return;
    }
    if (s_gfx && s_gfx->set_pal) s_gfx->set_pal(idx, r8, g8, b8);
}

static uint8_t bas_gfx_rgb_to_idx(const BasVm *vm, int r, int g, int b) {
    if (vm && vm->gfx_is_vga12) {
        static const uint8_t k_ega16[16][3] = {
            {0,0,0},       {0,0,170},     {0,170,0},     {0,170,170},
            {170,0,0},     {170,0,170},   {170,85,0},    {170,170,170},
            {85,85,85},    {85,85,255},   {85,255,85},   {85,255,255},
            {255,85,85},   {255,85,255},  {255,255,85},  {255,255,255}
        };
        int best_d = 0x7FFFFFFF;
        uint8_t best_i = 15U;
        for (uint8_t i = 0; i < 16U; i++) {
            int dr = r - (int)k_ega16[i][0];
            int dg = g - (int)k_ega16[i][1];
            int db = b - (int)k_ega16[i][2];
            int d = dr * dr + dg * dg + db * db;
            if (d < best_d) { best_d = d; best_i = i; }
        }
        return best_i;
    }
    return (s_gfx && s_gfx->rgb_to_idx) ? s_gfx->rgb_to_idx(r, g, b) : 15U;
}

static void bas_gfx_clear(BasVm *vm, uint8_t col) {
    if (!vm || !vm->gfx_active) return;
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->clear) s_v12->clear(col & 0x0FU);
        if (!vm->gfx_double_buf && s_v12 && s_v12->flip) s_v12->flip();
    } else if (s_gfx && s_gfx->clear) {
        s_gfx->clear(col);
    }
}

static bool bas_gfx_enter_vga12(BasVm *vm, bool double_buf) {
    if (!s_v12 || !s_v12->enter) {
        bas_vm_error(vm, "vga12.pak unavailable");
        return false;
    }
    if (vm->gfx_active && !vm->gfx_is_vga12 && s_gfx && s_gfx->leave) {
        s_gfx->leave();
    }
    if (!vm->gfx_active || !vm->gfx_is_vga12) {
        s_v12->enter();
    }
    if (s_v12->clear) s_v12->clear(0U);
    if (!double_buf && s_v12->flip) s_v12->flip();
    vm->gfx_virt_w     = VGA12_W;
    vm->gfx_virt_h     = VGA12_H;
    vm->gfx_is_vga12   = true;
    vm->gfx_double_buf = double_buf;
    vm->gfx_active     = true;
    vm->view_active    = false;
    vm->win_active     = false;
    vm->draw_x         = VGA12_W / 2;
    vm->draw_y         = VGA12_H / 2;
    vm->draw_col       = 15;
    vm->cur_row        = 0;
    vm->cur_col        = 0;
    return true;
}

static bool bas_gfx_enter_wh(BasVm *vm, int vw, int vh, bool double_buf) {
    if (!s_gfx || !s_gfx->enter) {
        bas_vm_error(vm, "vga256.pak unavailable");
        return false;
    }
    if (vm->gfx_active && vm->gfx_is_vga12 && s_v12 && s_v12->leave) {
        s_v12->leave();
    }
    if (!s_gfx->enter(double_buf)) {
        bas_vm_error(vm, "vga256 enter failed");
        return false;
    }
    vm->gfx_virt_w     = (vw > 0) ? vw : BAS_GFX_W;
    vm->gfx_virt_h     = (vh > 0) ? vh : BAS_GFX_H;
    vm->gfx_is_vga12   = false;
    vm->gfx_double_buf = double_buf;
    vm->gfx_active     = true;
    vm->view_active    = false;
    vm->win_active     = false;
    vm->draw_x         = vm->gfx_virt_w / 2;
    vm->draw_y         = vm->gfx_virt_h / 2;
    vm->draw_col       = 15;
    vm->cur_row        = 0;
    vm->cur_col        = 0;
    return true;
}

static bool bas_gfx_enter(BasVm *vm, int mode, bool double_buf) {
    if ((mode == 12 || mode == 11) && s_v12 && s_v12->enter) {
        return bas_gfx_enter_vga12(vm, double_buf);
    }
    int vw = 320, vh = 200;
    if (mode == 9)       { vw = 640; vh = 350; }
    else if (mode == 12) { vw = 640; vh = 480; }
    else if (mode == 11) { vw = 640; vh = 480; }
    else if (mode == 7)  { vw = 320; vh = 200; }
    return bas_gfx_enter_wh(vm, vw, vh, double_buf);
}

static void bas_gfx_leave(BasVm *vm) {
    if (!vm || !vm->gfx_active) return;
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->leave) s_v12->leave();
    } else {
        if (s_gfx && s_gfx->leave) s_gfx->leave();
    }
    vm->gfx_active     = false;
    vm->gfx_is_vga12   = false;
    vm->gfx_double_buf = false;
    vm->cur_row        = 0;
    vm->cur_col        = 0;
    vm->use_cursor_pos = false;
    s_host->vga_init_shell();
}

static int bas_gfx_sxd(const BasVm *vm, double vx) {
    int pw = bas_gfx_phys_w(vm);
    int x0 = vm->view_active ? vm->view_x1 : 0;
    int x1 = vm->view_active ? vm->view_x2 : (pw - 1);
    if (vm->win_active && vm->win_x2 != vm->win_x1) {
        double t = (vx - vm->win_x1) / (vm->win_x2 - vm->win_x1);
        return x0 + (int)(t * (double)(x1 - x0) + 0.5);
    }
    int px = (vm->gfx_virt_w == pw) ? (int)vx : ((int)vx * pw) / vm->gfx_virt_w;
    return vm->view_active ? (x0 + px) : px;
}

static int bas_gfx_syd(const BasVm *vm, double vy) {
    int ph = bas_gfx_phys_h(vm);
    int y0 = vm->view_active ? vm->view_y1 : 0;
    int y1 = vm->view_active ? vm->view_y2 : (ph - 1);
    if (vm->win_active && vm->win_y2 != vm->win_y1) {
        double t = (vy - vm->win_y1) / (vm->win_y2 - vm->win_y1);
        if (!vm->win_screen) t = 1.0 - t;
        return y0 + (int)(t * (double)(y1 - y0) + 0.5);
    }
    int py = (vm->gfx_virt_h == ph) ? (int)vy : ((int)vy * ph) / vm->gfx_virt_h;
    return vm->view_active ? (y0 + py) : py;
}

static int bas_gfx_sx(const BasVm *vm, int vx) { return bas_gfx_sxd(vm, (double)vx); }
static int bas_gfx_sy(const BasVm *vm, int vy) { return bas_gfx_syd(vm, (double)vy); }

static void bas_gfx_putpx(BasVm *vm, int x, int y, uint8_t col) {
    if (!vm->gfx_active) return;
    if (vm->view_active && (x < vm->view_x1 || x > vm->view_x2 || y < vm->view_y1 || y > vm->view_y2)) return;
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->putpx) s_v12->putpx(x, y, col & 0x0FU);
    } else if (s_gfx) {
        s_gfx->putpx(x, y, col);
    }
}

static uint8_t bas_gfx_point(const BasVm *vm, double vx, double vy) {
    if (!vm->gfx_active) return 0;
    int px = bas_gfx_sxd(vm, vx), py = bas_gfx_syd(vm, vy);
    if (vm->gfx_is_vga12) {
        return (s_v12 && s_v12->getpx) ? s_v12->getpx(px, py) : 0U;
    }
    return s_gfx ? s_gfx->getpx(px, py) : 0U;
}

static void bas_gfx_line(BasVm *vm, double vx0, double vy0, double vx1, double vy1, uint8_t col) {
    if (!vm->gfx_active) return;
    int x0 = bas_gfx_sxd(vm, vx0), y0 = bas_gfx_syd(vm, vy0);
    int x1 = bas_gfx_sxd(vm, vx1), y1 = bas_gfx_syd(vm, vy1);
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->line) s_v12->line(x0, y0, x1, y1, col & 0x0FU);
    } else if (s_gfx) {
        s_gfx->line(x0, y0, x1, y1, col);
    }
}

static void bas_gfx_box(BasVm *vm, double vx0, double vy0, double vx1, double vy1, uint8_t col, bool filled) {
    if (!vm->gfx_active) return;
    int x0 = bas_gfx_sxd(vm, vx0), y0 = bas_gfx_syd(vm, vy0);
    int x1 = bas_gfx_sxd(vm, vx1), y1 = bas_gfx_syd(vm, vy1);
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->box) s_v12->box(x0, y0, x1, y1, col & 0x0FU, filled);
    } else if (s_gfx) {
        s_gfx->box(x0, y0, x1, y1, col, filled);
    }
}

static void bas_gfx_paint(BasVm *vm, double vx, double vy, uint8_t fill_col, uint8_t border_col) {
    if (!vm->gfx_active) return;
    int px = bas_gfx_sxd(vm, vx), py = bas_gfx_syd(vm, vy);
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->paint) s_v12->paint(px, py, fill_col & 0x0FU, border_col & 0x0FU);
    } else if (s_gfx) {
        s_gfx->paint(px, py, fill_col, border_col);
    }
}

static void bas_gfx_circle(BasVm *vm, double vx, double vy, double vr, uint8_t col) {
    if (!vm->gfx_active || vr < 0.0) return;
    int pw = bas_gfx_phys_w(vm);
    int sr = (vm->gfx_virt_w == pw) ? (int)(vr + 0.5) : (int)((vr * (double)pw) / (double)vm->gfx_virt_w + 0.5);
    int cx = bas_gfx_sxd(vm, vx), cy = bas_gfx_syd(vm, vy);
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->circle) s_v12->circle(cx, cy, sr, col & 0x0FU);
    } else if (s_gfx) {
        s_gfx->circle(cx, cy, sr, col);
    }
}

static void bas_gfx_circle_arc(BasVm *vm, double vx, double vy, double vr, uint8_t col,
                               double start_a, double end_a, double aspect) {
    if (!vm->gfx_active || vr < 0.0) return;
    const double TAU = 6.28318530717958647692;
    bool line_s = (start_a < 0.0), line_e = (end_a < 0.0);
    if (line_s) start_a = -start_a;
    if (line_e) end_a = -end_a;
    if (end_a <= start_a) end_a += TAU;
    if (aspect <= 0.0) aspect = 1.0;

    int pw = bas_gfx_phys_w(vm);
    int cx = bas_gfx_sxd(vm, vx), cy = bas_gfx_syd(vm, vy);
    double rx = (vm->gfx_virt_w == pw) ? vr : (vr * (double)pw) / (double)vm->gfx_virt_w;
    double ry = rx * aspect;
    if (aspect > 1.0) { rx = rx / aspect; ry = (vm->gfx_virt_w == pw) ? vr : (vr * (double)pw) / (double)vm->gfx_virt_w; }
    double max_r = (rx > ry) ? rx : ry;
    int steps = (int)(max_r * (end_a - start_a)) + 16;
    if (steps < 24) steps = 24;
    if (steps > 1024) steps = 1024;

    double da = (end_a - start_a) / (double)steps;
    for (int i = 0; i <= steps; i++) {
        double a = start_a + da * (double)i;
        bas_gfx_putpx(vm, cx + (int)(rx * bas_cos(a) + 0.5), cy - (int)(ry * bas_sin(a) + 0.5), col);
    }
    if (line_s) {
        int lx = cx + (int)(rx * bas_cos(start_a) + 0.5), ly = cy - (int)(ry * bas_sin(start_a) + 0.5);
        if (vm->gfx_is_vga12) { if (s_v12 && s_v12->line) s_v12->line(cx, cy, lx, ly, col & 0x0FU); }
        else if (s_gfx)       { s_gfx->line(cx, cy, lx, ly, col); }
    }
    if (line_e) {
        int lx = cx + (int)(rx * bas_cos(end_a) + 0.5), ly = cy - (int)(ry * bas_sin(end_a) + 0.5);
        if (vm->gfx_is_vga12) { if (s_v12 && s_v12->line) s_v12->line(cx, cy, lx, ly, col & 0x0FU); }
        else if (s_gfx)       { s_gfx->line(cx, cy, lx, ly, col); }
    }
}

static void bas_gfx_printstring(BasVm *vm, int vx, int vy, const char *txt, uint8_t col) {
    if (!vm->gfx_active || !txt) return;
    int px = bas_gfx_sx(vm, vx), py = bas_gfx_sy(vm, vy);
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->draw_text) s_v12->draw_text(px, py, txt, col & 0x0FU);
        if (!vm->gfx_double_buf && s_v12 && s_v12->flip) s_v12->flip();
    } else if (s_gfx) {
        s_gfx->draw_text(px, py, txt, col);
    }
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
    if (!vm->gfx_active) return;
    if (vm->gfx_is_vga12) {
        if (s_v12 && s_v12->flip) s_v12->flip();
        vm->gfx_flips++;
    } else if (s_gfx) {
        s_gfx->flip();
        vm->gfx_flips++;
    }
}

/* Wait ms using PIT Ch0 kernel ticks (250 Hz = 4 ms/tick) without touching PIT Ch2. */
static void bas_speaker_wait_ms(BasVm *vm, uint32_t ms) {
    if (ms == 0U) return;
#ifndef BF64_HOST_TEST
    if (s_host && s_host->get_ticks) {
        uint32_t ticks = (ms + 3U) / 4U;
        if (ticks == 0U) ticks = 1U;
        uint32_t target = s_host->get_ticks() + ticks;
        while ((int32_t)(s_host->get_ticks() - target) < 0) {
            if (vm && (vm->aborted || vm->halted || bas_poll_abort(vm))) break;
            if (s_host->sched_sleep_ticks) s_host->sched_sleep_ticks(1U);
            else if (s_host->sched_yield)  s_host->sched_yield();
        }
    }
#else
    if (vm) (void)bas_poll_abort(vm);
    (void)ms;
#endif
}

static void bas_pc_speaker(BasVm *vm, uint32_t freq_hz, uint32_t ms) {
    if (ms == 0U) return;
    if (vm && (vm->aborted || vm->halted || bas_poll_abort(vm))) return;
    /* freq_hz == 0 or >= 32767 -> QBasic silent pause without enabling speaker */
    if (freq_hz == 0U || freq_hz >= 32767U) {
        bas_speaker_wait_ms(vm, ms);
        return;
    }
    if (freq_hz < 37U || freq_hz > 20000U) return;
    /* Prefer SB16 / AC'97 hardware audio driver when detected */
    if (s_audio && s_audio->device_type && s_audio->tone &&
        s_audio->device_type() != AUDIO_DEV_NONE) {
        if (s_audio->tone(freq_hz, ms)) {
            bas_speaker_wait_ms(vm, ms);
            if (vm && (vm->aborted || vm->halted) && s_audio->stop) s_audio->stop();
        }
        return;
    }
#ifndef BF64_HOST_TEST
    uint32_t div = 1193180U / freq_hz;
    bas_outb(0x43, 0xB6);
    bas_outb(0x42, (uint8_t)(div & 0xFFU));
    bas_outb(0x42, (uint8_t)((div >> 8) & 0xFFU));
    uint8_t spk = bas_inb(0x61);
    bas_outb(0x61, (uint8_t)(spk | 0x03U));
    bas_speaker_wait_ms(vm, ms);
    bas_outb(0x61, (uint8_t)(bas_inb(0x61) & ~0x03U));
#else
    bas_speaker_wait_ms(vm, ms);
#endif
}

static void bas_play_note_art(BasVm *vm, uint32_t hz, uint32_t ms) {
    if (ms == 0U) return;
    uint32_t sound_ms = ms;
    if (vm->play_art == 0U)      sound_ms = (ms * 7U) / 8U; /* MN: Normal (7/8) */
    else if (vm->play_art == 2U) sound_ms = (ms * 3U) / 4U; /* MS: Staccato (3/4) */
    if (sound_ms == 0U) sound_ms = 1U;
    uint32_t gap_ms = (ms > sound_ms) ? (ms - sound_ms) : 0U;
    bas_pc_speaker(vm, hz, sound_ms);
    if (gap_ms > 0U && !vm->aborted && !vm->halted) {
        bas_pc_speaker(vm, 0U, gap_ms);
    }
}

static void bas_play_mml(BasVm *vm, const char *mml) {
    if (!mml || !vm) return;
    static const uint16_t k_note_oct4[12] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494 };
    static const int8_t   k_letter_semi[7] = { 9, 11, 0, 2, 4, 5, 7 };
    if (vm->play_tempo < 32 || vm->play_tempo > 255) vm->play_tempo = 120;
    if (vm->play_len < 1 || vm->play_len > 64) vm->play_len = 4;
    if (vm->play_octave < 0 || vm->play_octave > 6) vm->play_octave = 4;
    const char *p = mml;
    while (*p && !vm->aborted && !vm->halted) {
        if (bas_poll_abort(vm)) break;
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (!*p) break;
        char c = s_ms->toupper(*p++);
        if (c == '>') { if (vm->play_octave < 6) vm->play_octave++; continue; }
        if (c == '<') { if (vm->play_octave > 0) vm->play_octave--; continue; }
        if (c == 'M') {
            if (*p) {
                char mc = s_ms->toupper(*p++);
                if (mc == 'N')      vm->play_art = 0U;
                else if (mc == 'L') vm->play_art = 1U;
                else if (mc == 'S') vm->play_art = 2U;
                /* MF / MB accepted as no-ops */
            }
            continue;
        }
        if (c == 'O') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 0 && v <= 6) vm->play_octave = v; continue; }
        if (c == 'L') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 1 && v <= 64) vm->play_len = v; continue; }
        if (c == 'T') { int v = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; if (v >= 32 && v <= 255) vm->play_tempo = v; continue; }
        if (c == 'P' || c == 'R') {
            int len = vm->play_len;
            if (bas_is_digit(*p)) { len = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; }
            if (len < 1) len = 1;
            uint32_t ms = (uint32_t)(240000 / (vm->play_tempo * len));
            while (*p == '.') { ms += ms / 2U; p++; }
            bas_pc_speaker(vm, 0U, ms);
            continue;
        }
        if (c == 'N') {
            int nn = (int)bas_str_to_i32(p);
            while (bas_is_digit(*p)) p++;
            uint32_t ms = (uint32_t)(240000 / (vm->play_tempo * vm->play_len));
            while (*p == '.') { ms += ms / 2U; p++; }
            if (nn == 0) { bas_pc_speaker(vm, 0U, ms); }
            else if (nn >= 1 && nn <= 84) {
                int oct = (nn - 1) / 12, semi = (nn - 1) % 12;
                uint32_t hz = k_note_oct4[semi];
                if (oct < 4) hz >>= (uint32_t)(4 - oct); else if (oct > 4) hz <<= (uint32_t)(oct - 4);
                bas_play_note_art(vm, hz, ms);
            }
            continue;
        }
        if (c >= 'A' && c <= 'G') {
            int semi = k_letter_semi[c - 'A'], oct = vm->play_octave;
            if (*p == '#' || *p == '+') { semi++; p++; }
            else if (*p == '-') { semi--; p++; }
            if (semi < 0) { semi += 12; oct--; }
            if (semi >= 12) { semi -= 12; oct++; }
            if (oct < 0) oct = 0;
            if (oct > 6) oct = 6;
            int len = vm->play_len;
            if (bas_is_digit(*p)) { len = (int)bas_str_to_i32(p); while (bas_is_digit(*p)) p++; }
            if (len < 1) len = 1;
            uint32_t ms = (uint32_t)(240000 / (vm->play_tempo * len));
            while (*p == '.') { ms += ms / 2U; p++; }
            uint32_t hz = k_note_oct4[semi];
            if (oct < 4) hz >>= (uint32_t)(4 - oct); else if (oct > 4) hz <<= (uint32_t)(oct - 4);
            bas_play_note_art(vm, hz, ms);
        }
    }
}
