#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#define BF64_HOST_TEST 1
#include "apps/basic/basic_sys.c"

/* --- Mock Host & PAK Environment --- */
static char     g_out[4096];
static int      g_out_len = 0;
static int      g_vga_prints = 0;
static char     g_last_vga_ch = 0;
static int      g_cls_cnt = 0;
static uint8_t  g_opt_mode = 0;
static int      g_cfg_saves = 0;
static int      g_alloc_live = 0;

/* Simple in-memory virtual filesystem for .BAS / .BSC cache testing */
static char     g_vf_name[16][96];
static uint8_t  g_vf_data[16][8192];
static uint32_t g_vf_len[16];
static int      g_vf_cnt = 0;
static bool     g_vf_ro = false;
static int      g_bsc_writes = 0;

static void reset_out(void) { g_out_len = 0; g_out[0] = 0; g_vga_prints = 0; g_last_vga_ch = 0; g_cls_cnt = 0; }

static void h_putc(char c) {
    if (g_out_len < (int)sizeof(g_out) - 1) { g_out[g_out_len++] = c; g_out[g_out_len] = 0; }
}
static void h_puts(const char *s) { while (*s) h_putc(*s++); }
static void h_init_shell(void) { g_cls_cnt++; }
static void h_noop_cur(bool on) { (void)on; }
static void h_noop_cset(int r, int c) { (void)r; (void)c; }
static void h_noop_fill(int r0, int c0, int r1, int c1, char ch, uint8_t attr) {
    (void)r0;(void)c0;(void)r1;(void)c1;(void)ch;(void)attr;
}
static void h_noop_box(int r0, int c0, int r1, int c1, uint8_t b, uint8_t f) {
    (void)r0;(void)c0;(void)r1;(void)c1;(void)b;(void)f;
}
static char     g_scr[25][80];
static void h_print_at(int r, int c, const char *s, uint8_t attr) {
    (void)attr;
    g_vga_prints++;
    if (s && s[0]) {
        g_last_vga_ch = s[0];
        if (r >= 0 && r < 25 && c >= 0 && c < 80) g_scr[r][c] = s[0];
    }
}
static void h_print_center(int r, const char *s, uint8_t attr) { (void)r;(void)s;(void)attr; }

static uint16_t h_getkey(void) { return KEY_ESC; }
static bool     h_check_esc(void) { return false; }
static void     h_flush(void) {}
static uint32_t g_host_pcopy_cnt = 0;
static uint32_t g_stop_after_frames = 0;
static uint32_t g_inject_cad_polls = 0;
static uint16_t g_key_q[64];
static int      g_key_q_pos = 0;
static int      g_key_q_len = 0;
static bool h_try_getkey(uint16_t *k) {
    if (g_key_q_pos < g_key_q_len) {
        if (k) *k = g_key_q[g_key_q_pos++];
        return true;
    }
    if (g_inject_cad_polls > 0U) {
        if (--g_inject_cad_polls == 0U) {
            if (k) *k = KEY_CTRL_ALT_DEL;
            return true;
        }
        return false;
    }
    if (g_stop_after_frames > 0U && g_host_pcopy_cnt >= g_stop_after_frames) {
        if (k) *k = (uint16_t)'q';
        return true;
    }
    return false;
}

static void *h_memset(void *d, int v, size_t n) { return memset(d, v, n); }
static void *h_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static int   h_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
static size_t h_strlen(const char *s) { return strlen(s); }
static char   h_toupper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int    h_strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        int d = (int)(unsigned char)h_toupper(*a) - (int)(unsigned char)h_toupper(*b);
        if (d) return d;
        a++; b++;
    }
    return (int)(unsigned char)h_toupper(*a) - (int)(unsigned char)h_toupper(*b);
}
static void h_u32_to_str(uint32_t v, char *buf) { sprintf(buf, "%u", v); }
static const char *h_skip(const char *s) { while (*s == ' ' || *s == '\t') s++; return s; }
static void h_sb_c(char *d, int *p, int m, char c) { if (*p < m - 1) { d[(*p)++] = c; d[*p] = 0; } }
static void h_sb_a(char *d, int *p, int m, const char *s) { while (*s && *p < m - 1) d[(*p)++] = *s++; d[*p] = 0; }
static void h_sb_u(char *d, int *p, int m, uint32_t v) { char t[16]; sprintf(t, "%u", v); h_sb_a(d, p, m, t); }

static uint16_t g_expected_tid = 42U;
static uint16_t h_cur_tid(void) { return g_expected_tid; }
static void *h_alloc(uint32_t sz, uint16_t tid) { assert(tid == g_expected_tid); g_alloc_live++; return malloc(sz ? sz : 1); }
static void *h_zalloc(uint32_t sz, uint16_t tid) { assert(tid == g_expected_tid); g_alloc_live++; return calloc(1, sz ? sz : 1); }
static void  h_free(void *p) { if (p) { g_alloc_live--; free(p); } }
static void *h_realloc(void *p, uint32_t sz, uint16_t tid) {
    assert(tid == g_expected_tid);
    if (!p) { g_alloc_live++; return malloc(sz ? sz : 1); }
    if (sz == 0) { g_alloc_live--; free(p); return NULL; }
    return realloc(p, sz);
}
static uint32_t h_free_owner(uint16_t tid) { (void)tid; return 0; }
static uint32_t g_mock_heap_total   = 0U;
static uint32_t g_mock_heap_free    = 0U;
static uint32_t g_mock_heap_largest = 0U;
static void     h_stats(KHeapStats *o) {
    memset(o, 0, sizeof(*o));
    o->total_bytes  = g_mock_heap_total;
    o->free_bytes   = g_mock_heap_free;
    o->largest_free = g_mock_heap_largest;
}
static uint32_t h_obytes(uint16_t tid) { (void)tid; return 0; }

static void h_tui_base(const char *a, const char *b) { (void)a;(void)b; }
static void h_tui_dlg(const char *a) { (void)a; }
static void h_tui_clr(void) {}
static void h_tui_status(const char *a) { (void)a; }
static void h_tui_2opt(int s, const char *a, const char *b) { (void)s;(void)a;(void)b; }
static void h_tui_notice(const char *a, uint8_t b, const char *c, uint8_t d) { (void)a;(void)b;(void)c;(void)d; }
static bool h_tui_confirm(const char *a, const char *b, const char *c, const char *d, const char *e, const char *f) {
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return true;
}

static int h_fs_read(const char *path, uint8_t *out, uint32_t max, uint32_t *got) {
    for (int i = 0; i < g_vf_cnt; i++) {
        if (h_strcasecmp(g_vf_name[i], path) == 0) {
            uint32_t n = (g_vf_len[i] < max) ? g_vf_len[i] : max;
            memcpy(out, g_vf_data[i], n);
            if (got) *got = n;
            return BF64_OK;
        }
    }
    return BF64_ERR_NOT_FOUND;
}

static int h_fs_write(const char *path, const uint8_t *data, uint32_t len) {
    if (g_vf_ro) return BF64_ERR_RO;
    if (strstr(path, ".BSC") != NULL) g_bsc_writes++;
    for (int i = 0; i < g_vf_cnt; i++) {
        if (h_strcasecmp(g_vf_name[i], path) == 0) {
            memcpy(g_vf_data[i], data, len);
            g_vf_len[i] = len;
            return BF64_OK;
        }
    }
    assert(g_vf_cnt < 16);
    strcpy(g_vf_name[g_vf_cnt], path);
    memcpy(g_vf_data[g_vf_cnt], data, len);
    g_vf_len[g_vf_cnt] = len;
    g_vf_cnt++;
    return BF64_OK;
}

static void h_cmd_del_file(const char *path) {
    if (g_vf_ro || !path) return;
    for (int i = 0; i < g_vf_cnt; i++) {
        if (h_strcasecmp(g_vf_name[i], path) == 0) {
            for (int j = i; j + 1 < g_vf_cnt; j++) {
                strcpy(g_vf_name[j], g_vf_name[j + 1]);
                memcpy(g_vf_data[j], g_vf_data[j + 1], g_vf_len[j + 1]);
                g_vf_len[j] = g_vf_len[j + 1];
            }
            g_vf_cnt--;
            return;
        }
    }
}

static void     h_save_cfg(void) { g_cfg_saves++; }
static uint32_t h_get_ticks(void) { return 1234U; }
static void     h_delay_ms(uint32_t ms) { (void)ms; }

static uint8_t  g_host_vga_fb[VGA256_BYTES];
static uint8_t  g_host_vga_bb[VGA256_BYTES];
static uint8_t  g_host_vga_pal[256][3];
static bool     g_host_gfx_on = false;
static bool     g_host_gfx_db = false;

static void h_gfx_reset_pal(void) {
    for (int i = 0; i < 16; i++) {
        g_host_vga_pal[i][0] = (uint8_t)((i & 4) ? 170 : 0);
        g_host_vga_pal[i][1] = (uint8_t)((i & 2) ? 170 : 0);
        g_host_vga_pal[i][2] = (uint8_t)((i & 1) ? 170 : 0);
        if (i & 8) { g_host_vga_pal[i][0] += 85; g_host_vga_pal[i][1] += 85; g_host_vga_pal[i][2] += 85; }
    }
    int idx = 32;
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++) {
                g_host_vga_pal[idx][0] = (uint8_t)(r * 51);
                g_host_vga_pal[idx][1] = (uint8_t)(g * 51);
                g_host_vga_pal[idx][2] = (uint8_t)(b * 51);
                idx++;
            }
}
static void h_gfx_set_pal(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
    g_host_vga_pal[idx][0] = r; g_host_vga_pal[idx][1] = g; g_host_vga_pal[idx][2] = b;
}
static uint8_t h_gfx_rgb(int r, int g, int b) {
    uint8_t best = 0; int bd = 0x7FFFFFFF;
    for (int i = 0; i < 256; i++) {
        int dr = r - g_host_vga_pal[i][0], dg = g - g_host_vga_pal[i][1], db = b - g_host_vga_pal[i][2];
        int d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = (uint8_t)i; if (d == 0) break; }
    }
    return best;
}
static bool h_gfx_enter(bool db) {
    g_host_gfx_on = true; g_host_gfx_db = db;
    h_gfx_reset_pal();
    memset(g_host_vga_bb, 0, sizeof(g_host_vga_bb));
    memset(g_host_vga_fb, 0, sizeof(g_host_vga_fb));
    return true;
}
static void h_gfx_leave(void) { g_host_gfx_on = false; g_host_gfx_db = false; }
static bool h_gfx_active(void) { return g_host_gfx_on; }
static void h_gfx_set_db(bool on) { g_host_gfx_db = on; }
static void h_gfx_clear(uint8_t col) {
    memset(g_host_vga_bb, col, sizeof(g_host_vga_bb));
    if (!g_host_gfx_db) memset(g_host_vga_fb, col, sizeof(g_host_vga_fb));
}
static void h_gfx_flip(void) { memcpy(g_host_vga_fb, g_host_vga_bb, sizeof(g_host_vga_fb)); g_host_pcopy_cnt++; }
static void h_gfx_putpx(int x, int y, uint8_t col) {
    if (x < 0 || x >= VGA256_W || y < 0 || y >= VGA256_H) return;
    g_host_vga_bb[y * VGA256_W + x] = col;
    if (!g_host_gfx_db) g_host_vga_fb[y * VGA256_W + x] = col;
}
static uint8_t h_gfx_getpx(int x, int y) {
    if (x < 0 || x >= VGA256_W || y < 0 || y >= VGA256_H) return 0;
    return g_host_vga_bb[y * VGA256_W + x];
}
static void h_gfx_line(int x0, int y0, int x1, int y1, uint8_t col) {
    int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy;
    for (;;) {
        h_gfx_putpx(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}
static void h_gfx_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (!filled) {
        for (int x = x0; x <= x1; x++) { h_gfx_putpx(x, y0, col); h_gfx_putpx(x, y1, col); }
        for (int y = y0; y <= y1; y++) { h_gfx_putpx(x0, y, col); h_gfx_putpx(x1, y, col); }
        return;
    }
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) h_gfx_putpx(x, y, col);
}
static void h_gfx_circle(int cx, int cy, int r, uint8_t col) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        h_gfx_putpx(cx + x, cy + y, col); h_gfx_putpx(cx + y, cy + x, col);
        h_gfx_putpx(cx - y, cy + x, col); h_gfx_putpx(cx - x, cy + y, col);
        h_gfx_putpx(cx - x, cy - y, col); h_gfx_putpx(cx - y, cy - x, col);
        h_gfx_putpx(cx + y, cy - x, col); h_gfx_putpx(cx + x, cy - y, col);
        y++; if (err < 0) err += 2 * y + 1; else { x--; err += 2 * (y - x) + 1; }
    }
}
static void h_gfx_paint(int sx, int sy, uint8_t fc, uint8_t bc) {
    if (sx < 0 || sx >= VGA256_W || sy < 0 || sy >= VGA256_H) return;
    uint8_t sc = g_host_vga_bb[sy * VGA256_W + sx];
    if (sc == bc || sc == fc) return;
    uint16_t stk[16384]; uint32_t sp = 0;
    stk[sp++] = (uint16_t)(sy * VGA256_W + sx);
    while (sp > 0) {
        uint32_t off = stk[--sp]; int y = (int)(off / VGA256_W), x = (int)(off % VGA256_W);
        int row = y * VGA256_W;
        if (g_host_vga_bb[row + x] == bc || g_host_vga_bb[row + x] == fc) continue;
        int lx = x, rx = x;
        while (lx > 0 && g_host_vga_bb[row + lx - 1] != bc && g_host_vga_bb[row + lx - 1] != fc) lx--;
        while (rx + 1 < VGA256_W && g_host_vga_bb[row + rx + 1] != bc && g_host_vga_bb[row + rx + 1] != fc) rx++;
        for (int cx = lx; cx <= rx; cx++) h_gfx_putpx(cx, y, fc);
        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = y + dy; if (ny < 0 || ny >= VGA256_H) continue;
            bool in_s = false;
            for (int cx = lx; cx <= rx; cx++) {
                uint8_t c = g_host_vga_bb[ny * VGA256_W + cx];
                bool ok = (c != bc && c != fc);
                if (ok && !in_s && sp < 16384) { stk[sp++] = (uint16_t)(ny * VGA256_W + cx); in_s = true; }
                else if (!ok) in_s = false;
            }
        }
    }
}
static void h_gfx_text(int x, int y, const char *txt, uint8_t col) {
    while (*txt) {
        if (*txt++ > ' ') {
            for (int r = 1; r < 7; r++)
                for (int c = 1; c < 6; c++) h_gfx_putpx(x + c, y + r, col);
        }
        x += 8;
    }
}
static uint8_t *h_gfx_backbuf(void) { return g_host_vga_bb; }

static uint8_t  g_host_v12_bb[VGA12_W * VGA12_H];
static bool     g_host_v12_on = false;
static uint32_t g_host_v12_flips = 0;

static bool h_v12_enter(void) { g_host_v12_on = true; memset(g_host_v12_bb, 0, sizeof(g_host_v12_bb)); return true; }
static void h_v12_leave(void) { g_host_v12_on = false; }
static bool h_v12_active(void) { return g_host_v12_on; }
static void h_v12_clear(uint8_t col) { memset(g_host_v12_bb, col & 0x0FU, sizeof(g_host_v12_bb)); }
static void h_v12_flip(void) { g_host_v12_flips++; }
static void h_v12_putpx(int x, int y, uint8_t col) {
    if (x < 0 || x >= VGA12_W || y < 0 || y >= VGA12_H) return;
    g_host_v12_bb[y * VGA12_W + x] = col & 0x0FU;
}
static uint8_t h_v12_getpx(int x, int y) {
    if (x < 0 || x >= VGA12_W || y < 0 || y >= VGA12_H) return 0U;
    return g_host_v12_bb[y * VGA12_W + x];
}
static void h_v12_hline(int x, int y, int w, uint8_t col) {
    for (int i = 0; i < w; i++) h_v12_putpx(x + i, y, col);
}
static void h_v12_fill_rect(int x, int y, int w, int h, uint8_t col) {
    for (int dy = 0; dy < h; dy++) h_v12_hline(x, y + dy, w, col);
}
static const uint8_t *h_v12_font(void) { return NULL; }
static void h_v12_line(int x0, int y0, int x1, int y1, uint8_t col) {
    int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy;
    for (;;) {
        h_v12_putpx(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}
static void h_v12_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (filled) { h_v12_fill_rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, col); return; }
    h_v12_hline(x0, y0, x1 - x0 + 1, col); h_v12_hline(x0, y1, x1 - x0 + 1, col);
    for (int y = y0; y <= y1; y++) { h_v12_putpx(x0, y, col); h_v12_putpx(x1, y, col); }
}
static void h_v12_circle(int cx, int cy, int r, uint8_t col) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        h_v12_putpx(cx + x, cy + y, col); h_v12_putpx(cx + y, cy + x, col);
        h_v12_putpx(cx - y, cy + x, col); h_v12_putpx(cx - x, cy + y, col);
        h_v12_putpx(cx - x, cy - y, col); h_v12_putpx(cx - y, cy - x, col);
        h_v12_putpx(cx + y, cy - x, col); h_v12_putpx(cx + x, cy - y, col);
        y++; if (err < 0) err += 2 * y + 1; else { x--; err += 2 * (y - x) + 1; }
    }
}
static void h_v12_paint(int sx, int sy, uint8_t fc, uint8_t bc) { (void)sx; (void)sy; (void)fc; (void)bc; }
static void h_v12_text(int x, int y, const char *txt, uint8_t col) {
    while (*txt) { if (*txt++ > ' ') h_v12_putpx(x + 2, y + 4, col); x += 8; }
}
static void h_v12_set_pal(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) { (void)idx; (void)r; (void)g; (void)b; }

static uint8_t  g_host_audio_dev = AUDIO_DEV_AC97;
static uint8_t  g_host_audio_vol = 12U;
static uint32_t g_host_audio_tones = 0;
static uint32_t g_host_audio_last_hz = 0;
static uint32_t g_host_audio_last_ms = 0;

static uint8_t     h_audio_dev(void) { return g_host_audio_dev; }
static const char *h_audio_name(void) { return (g_host_audio_dev == AUDIO_DEV_AC97) ? "Intel ICH AC'97" : "Sound Blaster 16"; }
static void        h_audio_set_vol(uint8_t v) { g_host_audio_vol = v; }
static uint8_t     h_audio_get_vol(void) { return g_host_audio_vol; }
static bool        h_audio_pcm(const uint8_t *pcm8, uint32_t len, uint32_t rate_hz) {
    (void)pcm8; (void)len; (void)rate_hz; return true;
}
static bool        h_audio_tone(uint32_t hz, uint32_t ms) {
    g_host_audio_tones++; g_host_audio_last_hz = hz; g_host_audio_last_ms = ms; return true;
}
static void        h_audio_stop(void) {}
static bool        h_audio_is_playing(void) { return false; }

static const VgaPakApi g_vga = { 1, h_noop_cur, h_noop_cset, h_noop_fill, h_noop_box, h_print_at, h_print_center, h_putc, h_puts };
static const Vga256PakApi g_vga256 = {
    1, h_gfx_enter, h_gfx_leave, h_gfx_active, h_gfx_set_db, h_gfx_clear, h_gfx_flip,
    h_gfx_putpx, h_gfx_getpx, h_gfx_line, h_gfx_box, h_gfx_circle, h_gfx_paint,
    h_gfx_text, h_gfx_set_pal, h_gfx_reset_pal, h_gfx_rgb, h_gfx_backbuf
};
static const Vga12PakApi g_vga12 = {
    1, h_v12_enter, h_v12_leave, h_v12_active, h_v12_clear, h_v12_flip,
    h_v12_putpx, h_v12_hline, h_v12_fill_rect, h_v12_font,
    h_v12_getpx, h_v12_line, h_v12_box, h_v12_circle, h_v12_paint, h_v12_text, h_v12_set_pal, NULL
};
static const AudioPakApi g_audio = {
    1, h_audio_dev, h_audio_name, h_audio_set_vol, h_audio_get_vol, h_audio_pcm, h_audio_tone, h_audio_stop, h_audio_is_playing
};
static const KbdPakApi g_kbd = { 1, h_getkey, h_check_esc, h_flush, NULL };
static const MemStrPakApi g_ms = { 1, h_memset, h_memcpy, h_memcmp, h_strlen, h_toupper, h_strcasecmp, h_u32_to_str, h_skip, h_sb_c, h_sb_a, h_sb_u };
static const KHeapPakApi g_heap = { 1, h_alloc, h_zalloc, h_free, h_free_owner, h_stats, h_obytes, h_realloc };
static const TuiPakApi g_tui = {
    .abi_version = 1,
    .draw_base = h_tui_base, .draw_dialog = h_tui_dlg, .clear_dialog = h_tui_clr,
    .draw_status = h_tui_status, .draw_2opt = h_tui_2opt, .notice = h_tui_notice, .confirm_window = h_tui_confirm
};

static const void *h_pak_get(const char *name) {
    if (strcmp(name, "vga.pak") == 0) return &g_vga;
    if (strcmp(name, "vga256.pak") == 0) return &g_vga256;
    if (strcmp(name, "vga12.pak") == 0) return &g_vga12;
    if (strcmp(name, "audio.pak") == 0) return &g_audio;
    if (strcmp(name, "kbd.pak") == 0) return &g_kbd;
    if (strcmp(name, "memstr.pak") == 0) return &g_ms;
    if (strcmp(name, "kheap.pak") == 0) return &g_heap;
    if (strcmp(name, "tui.pak") == 0) return &g_tui;
    return NULL;
}

static BF64PakRegistry g_reg = { .magic = BF64_PAK_REG_MAGIC, .abi_version = 1, .get = h_pak_get };
static OsHostApi g_host;

int main(void) {
    memset(&g_host, 0, sizeof(g_host));
    g_host.abi_version       = SYS1_ABI_VER;
    g_host.pak_reg           = &g_reg;
    g_host.vga_init_shell    = h_init_shell;
    g_host.fs_read_raw_file  = h_fs_read;
    g_host.fs_write_raw_file = h_fs_write;
    g_host.cmd_del_file      = h_cmd_del_file;
    g_host.fs_save_os_cfg    = h_save_cfg;
    g_host.get_ticks         = h_get_ticks;
    g_host.k_delay_ms        = h_delay_ms;
    g_host.kbd_try_getkey    = h_try_getkey;
    g_host.basic_opt_mode    = &g_opt_mode;
    g_host.sched_current_tid = h_cur_tid;

    /* Initialize static API pointers via BASIC MODE CLI */
    assert(sys_init(&g_host, "MODE") == 0);
    assert(strstr(g_out, "Classic") != NULL);

    /* [1] QBasic 1.1 structured control flow, arrays, SUB/CALL & strings */
    reset_out();
    {
        const char *qsrc =
            "DIM A(5)\n"
            "SUM = 0\n"
            "FOR I = 1 TO 5\n"
            "  A(I) = I * 10\n"
            "  SUM = SUM + A(I)\n"
            "NEXT I\n"
            "IF SUM = 150 THEN\n"
            "  PRINT \"OK150\";\n"
            "ELSEIF SUM = 100 THEN\n"
            "  PRINT \"BAD100\";\n"
            "ELSE\n"
            "  PRINT \"BAD\";\n"
            "END IF\n"
            "CALL AddTag\n"
            "END\n"
            "SUB AddTag\n"
            "  S$ = LEFT$(\"BF64ATLAS\", 4) + \"-\" + STR$(LEN(\"HI\"))\n"
            "  PRINT \" \" + S$\n"
            "END SUB\n";
        char err[80];
        assert(bas_run_source(qsrc, (uint32_t)strlen(qsrc), NULL, false, err));
        assert(strcmp(g_out, "OK150 BF64-2\n") == 0);
    }

    /* [2] C64 BASIC v2 numbered lines, ?, DATA/READ/RESTORE, CHR$(147) & virtual PEEK/POKE */
    reset_out();
    {
        const char *c64src =
            "10 PRINT CHR$(147);\n"
            "20 POKE 49152, 77 : POKE 1024, 65 : POKE 55296, 1\n"
            "30 READ X, Y\n"
            "40 ? PEEK(49152); \",\"; X + Y\n"
            "50 IF X = 12 THEN 70\n"
            "60 ? \"FAIL\"\n"
            "70 END\n"
            "80 DATA 12, 30\n";
        char err[80];
        assert(bas_run_source(c64src, (uint32_t)strlen(c64src), NULL, false, err));
        assert(g_cls_cnt == 1);
        assert(g_vga_prints >= 1 && g_last_vga_ch == 'A');
        assert(strcmp(g_out, "77,42\n") == 0);
    }

    /* [3] Classic vs Optimize+.BSC cache + FNV-1a invalidation + RO safety */
    {
        const char *prog1 = "10 X = 6 * 7\n20 PRINT X\n";
        assert(h_fs_write("GAME.BAS", (const uint8_t *)prog1, (uint32_t)strlen(prog1)) == BF64_OK);

        /* Classic mode: 0 .BSC writes */
        reset_out();
        g_bsc_writes = 0;
        assert(sys_init(&g_host, "MODE CLASSIC") == 0);
        assert(g_opt_mode == 0 && g_cfg_saves == 1);
        reset_out();
        assert(sys_init(&g_host, "RUN GAME.BAS") == 0);
        assert(strcmp(g_out, "42\n") == 0 && g_bsc_writes == 0);

        /* Optimize + .BSC mode: first run creates GAME.BSC, second run hits cache */
        reset_out();
        assert(sys_init(&g_host, "MODE OPT") == 0);
        assert(g_opt_mode == 1 && g_cfg_saves == 2);
        reset_out();
        assert(sys_init(&g_host, "RUN GAME.BAS") == 0);
        assert(strcmp(g_out, "42\n") == 0 && g_bsc_writes == 1);

        reset_out();
        assert(sys_init(&g_host, "RUN GAME.BAS") == 0);
        assert(strcmp(g_out, "42\n") == 0 && g_bsc_writes == 1); /* Cache hit! No rewrite */

        /* Modify GAME.BAS -> hash mismatch triggers recompile & .BSC update */
        const char *prog2 = "10 X = 9 * 9\n20 PRINT X\n";
        assert(h_fs_write("GAME.BAS", (const uint8_t *)prog2, (uint32_t)strlen(prog2)) == BF64_OK);
        reset_out();
        assert(sys_init(&g_host, "RUN GAME.BAS") == 0);
        assert(strcmp(g_out, "81\n") == 0 && g_bsc_writes == 2);

        /* Read-only volume still runs cleanly in Optimize mode */
        g_vf_ro = true;
        reset_out();
        assert(sys_init(&g_host, "RUN GAME.BAS") == 0);
        assert(strcmp(g_out, "81\n") == 0);
        g_vf_ro = false;
    }

    /* [4] 3dcube25.bas (QBasic/QB64 float trig + 2D array + SCREEN 9 + LINE + PAINT + PCOPY + LIMIT) */
    {
        const char *cube3d =
            "'3d cube\n"
            "$NoPrefix\n"
            "$Resize:Smooth\n"
            "Screen 9, , 1, 0\n"
            "FullScreen SquarePixels , Smooth\n"
            "Dim CubeM!(8, 7), CubeV(12, 2)\n"
            "For V = 1 To 8 + 12\n"
            "    If V < 9 Then Read CubeM!(V, 0), CubeM!(V, 1), CubeM!(V, 2) Else Read CubeV(V - 8, 0), CubeV(V - 8, 1), CubeV(V - 8, 2)\n"
            "Next\n"
            "Do\n"
            "    ax! = (ax! + .01) * -(ax! < 6.283186)\n"
            "    ay! = (ay! + .01) * -(ay! < 6.283186)\n"
            "    az! = (az! + .01) * -(az! < 6.283186)\n"
            "    For I = 1 To 8\n"
            "        CubeM!(I, 6) = (256 * ((CubeM!(I, 0) * (Cos(ay!) * Cos(az!)) + CubeM!(I, 1) * (Cos(ax!) * -Sin(az!) + Sin(ax!) * Sin(ay!) * Cos(az!)) + CubeM!(I, 2) * (-Sin(ax!) * -Sin(az!) + Cos(ax!) * Sin(ay!) * Cos(az!)))) \\ (256 - ((CubeM!(I, 0) * (-Sin(ay!)) + CubeM!(I, 1) * (Sin(ax!) * Cos(ay!)) + CubeM!(I, 2) * (Cos(ax!) * Cos(ay!)))))) + 320\n"
            "        CubeM!(I, 7) = -(256 * ((CubeM!(I, 0) * (Cos(ay!) * Sin(az!)) + CubeM!(I, 1) * (Cos(ax!) * Cos(az!) + Sin(ax!) * Sin(ay!) * Sin(az!)) + CubeM!(I, 2) * (-Sin(ax!) * Cos(az!) + Cos(az!) * Sin(ay!) * Sin(az!)))) \\ (256 - ((CubeM!(I, 0) * (-Sin(ay!)) + CubeM!(I, 1) * (Sin(ax!) * Cos(ay!)) + CubeM!(I, 2) * (Cos(ax!) * Cos(ay!)))))) + 175\n"
            "    Next\n"
            "    Line (0, 0)-(639, 350), 0, BF\n"
            "    For I = 1 To 12\n"
            "        If (CubeM!(CubeV(I, 2), 6) - CubeM!(CubeV(I, 0), 6)) * (CubeM!(CubeV(I, 1), 7) - CubeM!(CubeV(I, 0), 7)) - (CubeM!(CubeV(I, 1), 6) - CubeM!(CubeV(I, 0), 6)) * (CubeM!(CubeV(I, 2), 7) - CubeM!(CubeV(I, 0), 7)) < -256 Then\n"
            "            Line (CubeM!(CubeV(I, 0), 6), CubeM!(CubeV(I, 0), 7))-(CubeM!(CubeV(I, 1), 6), CubeM!(CubeV(I, 1), 7)), I + 2\n"
            "            Line (CubeM!(CubeV(I, 1), 6), CubeM!(CubeV(I, 1), 7))-(CubeM!(CubeV(I, 2), 6), CubeM!(CubeV(I, 2), 7)), I + 2\n"
            "            Line (CubeM!(CubeV(I, 2), 6), CubeM!(CubeV(I, 2), 7))-(CubeM!(CubeV(I, 0), 6), CubeM!(CubeV(I, 0), 7)), I + 2\n"
            "            Paint ((CubeM!(CubeV(I, 0), 6) + CubeM!(CubeV(I, 1), 6) + CubeM!(CubeV(I, 2), 6)) \\ 3, (CubeM!(CubeV(I, 0), 7) + CubeM!(CubeV(I, 1), 7) + CubeM!(CubeV(I, 2), 7)) \\ 3), I + 2\n"
            "        End If\n"
            "    Next\n"
            "    PCopy 1, 0\n"
            "    Limit 60\n"
            "Loop Until InKey$ <> \"\"\n"
            "System 0\n"
            "Data -80,-80,-80,80,-80,-80,80,80,-80,-80,80,-80,-80,-80,80,80,-80,80,80,80,80,-80,80,80\n"
            "Data 5,1,8,1,4,8,6,5,7,5,8,7,2,6,3,6,7,3,1,2,4,2,3,4,4,3,8,3,7,8,5,6,1,6,2,1\n";
        char err[80];
        memset(g_host_vga_fb, 0, sizeof(g_host_vga_fb));
        g_host_pcopy_cnt = 0;
        g_stop_after_frames = 3;
        bool ok = bas_run_source(cube3d, (uint32_t)strlen(cube3d), NULL, false, err);
        if (!ok) {
            fprintf(stderr, "3dcube25.bas failed: %s\n", err);
        }
        assert(ok);
        assert(g_host_pcopy_cnt >= 3);
        int lit = 0;
        for (int i = 0; i < 320 * 200; i++) {
            if (g_host_vga_fb[i] >= 3 && g_host_vga_fb[i] <= 14) lit++;
        }
        printf("3dcube25.bas rendered %d frames, %d filled cube pixels in Mode 13h.\n", g_host_pcopy_cnt, lit);
        assert(lit > 500 && lit < 45000);
        g_stop_after_frames = 0;
    }

    /* [5] QB64 language: SELECT CASE, recursive FUNCTION, parameterized SUB, SWAP, CONST, ^, &O/&B, strings & File I/O */
    reset_out();
    {
        const char *qb64src =
            "DECLARE FUNCTION Fact (n AS INTEGER)\n"
            "CONST BASE2 = 2\n"
            "DIM SHARED A AS INTEGER, B AS INTEGER\n"
            "A = &B1010 : B = &O24\n"
            "SWAP A, B\n"
            "PRINT A; \",\"; B; \",\"; BASE2 ^ 5; \",\"; Fact(5); \",\";\n"
            "SELECT CASE A\n"
            "  CASE 1 TO 10\n"
            "    PRINT \"LOW\";\n"
            "  CASE IS >= 20\n"
            "    PRINT \"HI\";\n"
            "  CASE ELSE\n"
            "    PRINT \"OTHER\";\n"
            "END SELECT\n"
            "PrintTag UCASE$(LTRIM$(\"  bf64\")), INSTR(\"HELLO WORLD\", \"WORLD\")\n"
            "OPEN \"DATA.TXT\" FOR OUTPUT AS #1\n"
            "PRINT #1, \"LINE1\"\n"
            "PRINT #1, 42, 99\n"
            "CLOSE #1\n"
            "OPEN \"DATA.TXT\" FOR INPUT AS #1\n"
            "LINE INPUT #1, L1$\n"
            "INPUT #1, N1, N2\n"
            "CLOSE #1\n"
            "PRINT \" \" + L1$ + \":\" + HEX$(N1 + N2)\n"
            "END\n"
            "FUNCTION Fact (n AS INTEGER)\n"
            "  IF n <= 1 THEN\n"
            "    Fact = 1\n"
            "  ELSE\n"
            "    Fact = n * Fact(n - 1)\n"
            "  END IF\n"
            "END FUNCTION\n"
            "SUB PrintTag (t AS STRING, idx AS INTEGER)\n"
            "  PRINT \" \" + t + \"@\" + LTRIM$(STR$(idx));\n"
            "END SUB\n";
        char err[80];
        bool ok = bas_run_source(qb64src, (uint32_t)strlen(qb64src), NULL, false, err);
        if (!ok) fprintf(stderr, "QB64 test [5] failed: %s\n", err);
        assert(ok);
        assert(strcmp(g_out, "20,10,32,120,HI BF64@7 LINE1:8D\n") == 0);
    }

    /* [6] VGA 256-color DAC + QB64 graphics (_NEWIMAGE, _RGB32, OUT DAC, GET/PUT sprite, DRAW, _PRINTSTRING, _DISPLAY) */
    {
        const char *vga256src =
            "SCREEN _NEWIMAGE(320, 200, 256)\n"
            "OUT &H3C8, 200 : OUT &H3C9, 63 : OUT &H3C9, 32 : OUT &H3C9, 0\n"
            "C = _RGB32(255, 0, 0)\n"
            "LINE (10, 10)-(19, 19), C, BF\n"
            "DIM SPR(120)\n"
            "GET (10, 10)-(19, 19), SPR()\n"
            "PUT (50, 50), SPR(), PSET\n"
            "DRAW \"C200 BM100,100 R20 D20 L20 U20\"\n"
            "_PRINTSTRING (10, 150), \"HI\"\n"
            "P = POINT(55, 55)\n"
            "_DISPLAY\n"
            "IF P <> C THEN END\n"
            "SCREEN 0\n";
        char err[80];
        memset(g_host_vga_fb, 0, sizeof(g_host_vga_fb));
        g_host_pcopy_cnt = 0;
        bool ok = bas_run_source(vga256src, (uint32_t)strlen(vga256src), NULL, false, err);
        if (!ok) fprintf(stderr, "VGA256 test [6] failed: %s\n", err);
        assert(ok);
        assert(g_host_pcopy_cnt >= 1);
        /* Verify blitted sprite pixel at (55,55) matches source pixel at (15,15) and is non-zero */
        assert(g_host_vga_fb[55 * 320 + 55] == g_host_vga_fb[15 * 320 + 15]);
        assert(g_host_vga_fb[55 * 320 + 55] > 0);
        /* Verify DRAW turtle painted color 200 at (110, 100) */
        assert(g_host_vga_fb[100 * 320 + 110] == 200);
        /* Verify _PRINTSTRING drew pixels near (12, 152) */
        assert(g_host_vga_fb[152 * 320 + 12] > 0);
    }

    /* [7] Ctrl+Alt+Del aborts an infinite BASIC loop cleanly (like ESC in BF.SYS) */
    reset_out();
    {
        const char *infsrc =
            "X = 0\n"
            "DO\n"
            "  X = X + 1\n"
            "LOOP\n";
        char err[80];
        g_inject_cad_polls = 3U;
        assert(bas_run_source(infsrc, (uint32_t)strlen(infsrc), NULL, false, err));
        assert(strstr(g_out, "[Break: Ctrl+Alt+Del]") != NULL);
        g_inject_cad_polls = 0U;
    }

    /* [8] Build 2026.00081: Unlimited lines, >64KB dynamic vmem, TYPE, DEF FN, 3D REDIM PRESERVE,
     *     LBOUND/UBOUND, ON ERROR/RESUME, PRINT USING, PLAY, BINARY SEEK/GET/PUT, BSAVE/BLOAD, WINDOW/VIEW/CIRCLE arc */
    reset_out();
    {
        const char *qb11src =
            "DEFSTR S\n"
            "SVAL = \"HI\"\n"
            "DEF FNtriple(n) = n * 3\n"
            "TYPE Hero\n"
            "  hp AS INTEGER\n"
            "  tag AS STRING\n"
            "END TYPE\n"
            "DIM h AS Hero\n"
            "h.hp = 95\n"
            "h.tag = \"ATLAS\"\n"
            "DIM C(2, 2, 2)\n"
            "C(1, 2, 1) = 77\n"
            "REDIM PRESERVE C(4, 2, 2)\n"
            "POKE 100000, 123\n"
            "BSAVE \"MEM.BIN\", 100000, 4\n"
            "BLOAD \"MEM.BIN\", 120000\n"
            "DEF SEG = &H2000\n"
            "POKE 5, 88\n"
            "V2 = PEEK(5)\n"
            "DEF SEG\n"
            "ON ERROR GOTO ErrTrap\n"
            "EFLAG = 0\n"
            "Z = 1 / 0\n"
            "ON ERROR GOTO 0\n"
            "OPEN \"BIN.DAT\" FOR BINARY AS #1\n"
            "PUT #1, 1, \"WXYZ\"\n"
            "SEEK #1, 2\n"
            "LP = LOC(1)\n"
            "B$ = \"  \"\n"
            "GET #1, 2, B$\n"
            "CLOSE #1\n"
            "PLAY \"O4 L16 C D E\"\n"
            "PRINT SVAL; \"|\"; FNtriple(7); \"|\"; h.hp; \"|\"; h.tag; \"|\";\n"
            "PRINT C(1, 2, 1); \"|\"; LBOUND(C); \"-\"; UBOUND(C, 1); \",\"; UBOUND(C, 3); \"|\";\n"
            "PRINT PEEK(120000); \"|\"; V2; \"|\"; EFLAG; \"|\"; LP; \"|\"; B$\n"
            "PRINT USING \"###.## &\"; 12.345; \"OK\"\n"
            "SCREEN 13\n"
            "VIEW (10, 10)-(300, 190)\n"
            "WINDOW (-10, -10)-(10, 10)\n"
            "CIRCLE (0, 0), 30, 14, 0, 3.14, 0.8\n"
            "SCREEN 0\n"
            "END\n"
            "ErrTrap:\n"
            "EFLAG = ERR\n"
            "RESUME NEXT\n";
        char err[80];
        bool ok = bas_run_source(qb11src, (uint32_t)strlen(qb11src), NULL, false, err);
        if (!ok) fprintf(stderr, "QBasic 1.1 test [8] failed: %s\n", err);
        assert(ok);
        if (strcmp(g_out, "HI|21|95|ATLAS|77|0-4,2|123|88|11|1|XY\n 12.35 OK\n") != 0) {
            fprintf(stderr, "Unexpected test [8] output: [%s]\n", g_out);
            assert(0);
        }
    }

    /* [8b] Unlimited lines (>2000 source lines) */
    reset_out();
    {
        char *big = (char *)malloc(32768);
        assert(big != NULL);
        size_t pos = 0;
        pos += (size_t)sprintf(big + pos, "SUM = 0\n");
        for (int i = 1; i <= 2100; i++) {
            pos += (size_t)sprintf(big + pos, "SUM = SUM + 1\n");
        }
        pos += (size_t)sprintf(big + pos, "PRINT SUM\n");
        char err[80];
        bool ok = bas_run_source(big, (uint32_t)pos, NULL, false, err);
        free(big);
        if (!ok) fprintf(stderr, "Unlimited lines test [8b] failed: %s\n", err);
        assert(ok);
        assert(strcmp(g_out, "2100\n") == 0);
    }

    /* [9] Build 2026.00082 Bytecode VM: BYREF SUB params, struct arrays + REDIM PRESERVE,
     *     and DOS VRAM direct PEEK/POKE (&HA000 Mode 13h + &HB800 80x25 Text) */
    reset_out();
    {
        const char *vm2src =
            "TYPE Hero\n"
            "  hp AS INTEGER\n"
            "  tag AS STRING\n"
            "END TYPE\n"
            "DIM party(3) AS Hero\n"
            "party(2).hp = 80\n"
            "party(2).tag = \"KNG\"\n"
            "REDIM PRESERVE party(5) AS Hero\n"
            "A = 5\n"
            "CALL AddTen(A)\n"
            "SCREEN 13\n"
            "DEF SEG = &HA000\n"
            "POKE 20 * 320 + 30, 99\n"
            "PX = PEEK(20 * 320 + 30)\n"
            "SCREEN 0\n"
            "DEF SEG = &HB800\n"
            "POKE 0, 90 : POKE 1, 15\n"
            "DEF SEG\n"
            "PRINT A; \"|\"; party(2).hp; \"|\"; party(2).tag; \"|\"; PX\n"
            "END\n"
            "SUB AddTen (x AS INTEGER)\n"
            "  x = x + 10\n"
            "END SUB\n";
        char err[80];
        memset(g_host_vga_fb, 0, sizeof(g_host_vga_fb));
        bool ok = bas_run_source(vm2src, (uint32_t)strlen(vm2src), NULL, false, err);
        if (!ok) fprintf(stderr, "Bytecode VM test [9] failed: %s\n", err);
        assert(ok);
        assert(g_host_vga_fb[20 * 320 + 30] == 99);
        assert(g_last_vga_ch == 'Z');
        if (strcmp(g_out, "15|80|KNG|99\n") != 0) {
            fprintf(stderr, "Unexpected test [9] output: [%s]\n", g_out);
            assert(0);
        }
    }

    /* [10] Build 2026.00083 QBasic 1.1 operator precedence & logical operators */
    reset_out();
    {
        const char *precsrc =
            "A = -2 ^ 2\n"
            "B = (-2) ^ 2\n"
            "C = 0\n"
            "IF NOT 1 = 2 THEN C = 1\n"
            "D = 0\n"
            "IF 1 = 1 OR 1 = 2 AND 1 = 3 THEN D = 1\n"
            "E = (5 EQV 5) AND (0 IMP 0)\n"
            "F = 5.6 \\ 2\n"
            "G = 10 \\ 3 * 2\n"
            "PRINT A; \"|\"; B; \"|\"; C; \"|\"; D; \"|\"; E; \"|\"; F; \"|\"; G\n";
        char err[80];
        bool ok = bas_run_source(precsrc, (uint32_t)strlen(precsrc), NULL, false, err);
        if (!ok) fprintf(stderr, "QBasic precedence test [10] failed: %s\n", err);
        assert(ok);
        if (strcmp(g_out, "-4|4|1|1|-1|3|1\n") != 0) {
            fprintf(stderr, "Unexpected test [10] output: [%s]\n", g_out);
            assert(0);
        }
    }

    /* [11] Build 2026.00083 QBasic 1.1 SUB/FUNCTION local scoping, SHARED, BYVAL/BYREF, FUNCTION AS STRING, RETURN label */
    reset_out();
    {
        const char *scopesrc2 =
            "DIM SHARED GScore AS INTEGER\n"
            "GScore = 10\n"
            "SharedViaStmt = 3\n"
            "i = 100\n"
            "v = 5\n"
            "CALL TestScope(v, 7)\n"
            "GOSUB SubJump\n"
            "PRINT \"FAIL\"\n"
            "AfterJump:\n"
            "PRINT i; \"|\"; v; \"|\"; GScore; \"|\"; SharedViaStmt; \"|\"; MakeTag(\"QB\")\n"
            "END\n"
            "SubJump:\n"
            "RETURN AfterJump\n"
            "SUB TestScope (a AS INTEGER, BYVAL b AS INTEGER)\n"
            "  SHARED SharedViaStmt\n"
            "  FOR i = 1 TO 3\n"
            "    a = a + i\n"
            "  NEXT i\n"
            "  b = 999\n"
            "  GScore = GScore + 5\n"
            "  SharedViaStmt = SharedViaStmt * 2\n"
            "END SUB\n"
            "FUNCTION MakeTag (s AS STRING) AS STRING\n"
            "  MakeTag = \"[\" + s + \"]\"\n"
            "END FUNCTION\n";
        char err[80];
        bool ok = bas_run_source(scopesrc2, (uint32_t)strlen(scopesrc2), NULL, false, err);
        if (!ok) fprintf(stderr, "QBasic scoping test [11b] failed: %s\n", err);
        assert(ok);
        if (strcmp(g_out, "100|11|15|6|[QB]\n") != 0) {
            fprintf(stderr, "Unexpected test [11b] output: [%s]\n", g_out);
            assert(0);
        }
    }

    /* [12] Build 2026.00083 QBasic 1.1 OPTION BASE, lo TO hi, MID$ stmt, WRITE, FREEFILE, INPUT$,
     *      ERASE, ERROR, VAL(&H/E), RND(0/-x), string CASE range, multi-word DATA, LINE STEP/POINT, INP(&H3DA)/WAIT */
    reset_out();
    {
        const char *qb11full =
            "KEY OFF : WIDTH 80\n"
            "OPTION BASE 1\n"
            "DIM B(3)\n"
            "DIM R(-2 TO 2)\n"
            "R(-2) = 42 : R(2) = 99\n"
            "DIM S AS STRING * 10\n"
            "S = \"ABCDEF\"\n"
            "MID$(S, 2, 3) = \"xyz\"\n"
            "READ D1$, D2\n"
            "DATA Hello World, 1.5E2\n"
            "SELECT CASE \"M\"\n"
            "  CASE \"A\" TO \"Z\"\n"
            "    CR$ = \"ALPHA\"\n"
            "  CASE ELSE\n"
            "    CR$ = \"NO\"\n"
            "END SELECT\n"
            "FF = FREEFILE\n"
            "OPEN \"WR.TXT\" FOR OUTPUT AS #FF\n"
            "WRITE #FF, \"HI\", 7\n"
            "CLOSE #FF\n"
            "OPEN \"WR.TXT\" FOR INPUT AS #FF\n"
            "W1$ = INPUT$(4, #FF)\n"
            "CLOSE #FF\n"
            "ON ERROR GOTO MyErr\n"
            "EC = 0\n"
            "ERROR 77\n"
            "ON ERROR GOTO 0\n"
            "R1 = RND(-5) : R2 = RND(0)\n"
            "ERASE R\n"
            "SCREEN 13\n"
            "PSET (10, 20), 15\n"
            "LINE -STEP(5, 10), 14\n"
            "PX = POINT(0) : PY = POINT(1)\n"
            "DO UNTIL (INP(&H3DA) AND 8) : LOOP\n"
            "WAIT &H3DA, 8\n"
            "SCREEN 0\n"
            "PRINT LBOUND(B); \"-\"; UBOUND(B); \"|\"; LBOUND(R); \"-\"; UBOUND(R); \"|\"; R(-2); \"|\";\n"
            "PRINT S; \"|\"; D1$; \"|\"; D2; \"|\"; CR$; \"|\"; W1$; \"|\"; EC; \"|\";\n"
            "PRINT (R1 = R2); \"|\"; VAL(\"&H10\"); \"|\"; BIN$(10); \"|\"; CVI(MKI$(1234)); \"|\"; PX; \",\"; PY\n"
            "END\n"
            "MyErr:\n"
            "EC = ERR\n"
            "RESUME NEXT\n";
        char err[80];
        bool ok = bas_run_source(qb11full, (uint32_t)strlen(qb11full), NULL, false, err);
        if (!ok) fprintf(stderr, "QBasic 1.1 full test [12] failed: %s\n", err);
        assert(ok);
        if (strcmp(g_out, "1-3|-2-2|0|AxyzEF|Hello World|150|ALPHA|\"HI\"|77|-1|16|1010|1234|15,30\n") != 0) {
            fprintf(stderr, "Unexpected test [12] output: [%s]\n", g_out);
            assert(0);
        }
    }

    /* [13] Build 2026.00084: STATIC vars, SUB ... STATIC, array parameter passing, 14-col PRINT zones, BASIC CHECK CLI */
    reset_out();
    {
        const char *polishsrc =
            "DIM Nums(1 TO 3)\n"
            "Nums(1) = 2 : Nums(2) = 5 : Nums(3) = 9\n"
            "CALL DoubleArr(Nums())\n"
            "PRINT NextId(); \"|\"; NextId(); \"|\"; BumpAll(); \"|\"; BumpAll(); \"|\";\n"
            "PRINT Nums(1); \",\"; Nums(2); \",\"; Nums(3)\n"
            "PRINT \"A\", \"B\"\n"
            "END\n"
            "FUNCTION NextId ()\n"
            "  STATIC cnt\n"
            "  cnt = cnt + 1\n"
            "  NextId = cnt\n"
            "END FUNCTION\n"
            "FUNCTION BumpAll () STATIC\n"
            "  acc = acc + 10\n"
            "  BumpAll = acc\n"
            "END FUNCTION\n"
            "SUB DoubleArr (arr())\n"
            "  FOR k = LBOUND(arr) TO UBOUND(arr)\n"
            "    arr(k) = arr(k) * 2\n"
            "  NEXT k\n"
            "END SUB\n";
        char err[80];
        bool ok = bas_run_source(polishsrc, (uint32_t)strlen(polishsrc), NULL, false, err);
        if (!ok) fprintf(stderr, "Polish test [13] failed: %s\n", err);
        assert(ok);
        /* "A" at col 0 -> padded to col 14 (13 spaces) -> "B\n" */
        if (strcmp(g_out, "1|2|10|20|4,10,18\nA             B\n") != 0) {
            fprintf(stderr, "Unexpected test [13] output: [%s]\n", g_out);
            assert(0);
        }

        /* BASIC CHECK CLI on valid & invalid files */
        assert(h_fs_write("OK.BAS", (const uint8_t *)polishsrc, (uint32_t)strlen(polishsrc)) == BF64_OK);
        reset_out();
        assert(sys_init(&g_host, "CHECK OK.BAS") == 0);
        assert(strstr(g_out, "BASIC CHECK OK: OK.BAS") != NULL);

        const char *badcli = "SHELL \"DIR\"\n";
        assert(h_fs_write("BAD.BAS", (const uint8_t *)badcli, (uint32_t)strlen(badcli)) == BF64_OK);
        reset_out();
        assert(sys_init(&g_host, "CHECK BAD.BAS") == 0);
        assert(strstr(g_out, "BASIC CHECK FAIL:") != NULL);
        assert(strstr(g_out, "unsupported") != NULL);
    }

    /* [14] Build 2026.00084: Strict compile-time rejection of unsupported/invalid code (0 leaks) */
    {
        static const char *const k_bad_cases[] = {
            "CALL ABSOLUTE(0)\n",
            "CALL INTERRUPT(&H10, r1, r2)\n",
            "ON TIMER(1) GOSUB T1\nT1:\nRETURN\n",
            "ON KEY(1) GOSUB K1\nK1:\nRETURN\n",
            "CHAIN \"OTHER.BAS\"\n",
            "FIELD #1, 4 AS A$\n",
            "LSET A$ = \"HI\"\n",
            "SHELL \"DIR\"\n",
            "DECLARE SUB ExtSub ALIAS \"_ext\"\n",
            "TYPE A\n  x AS INTEGER\nEND TYPE\nTYPE B\n  a AS A\nEND TYPE\n",
            "TYPE ArrT\n  v(5) AS INTEGER\nEND TYPE\n",
            "TYPE P\n  x AS INTEGER\nEND TYPE\nDIM p1 AS P, p2 AS P\np1 = p2\n",
            "DEF FNbad(x)\n  FNbad = x + 1\nEND DEF\n",
            "IF 1 = 1 THEN\n  PRINT 1\n",
            "FOR I = 1 TO 5\n  PRINT I\n",
            "WEND\n",
            "LOOP\n",
            "NEXT I\n",
            "END IF\n",
            "DIM A(1, 2, 3, 4)\n",
            "STATIC X\n",
            "PRINT \"unterminated\n",
            "FOR I = 1 TO 3\n  FOR J = 1 TO 3\n  NEXT I\nNEXT J\n"
        };
        for (size_t i = 0; i < sizeof(k_bad_cases) / sizeof(k_bad_cases[0]); i++) {
            char err[80];
            bool ok = bas_check_source(k_bad_cases[i], (uint32_t)strlen(k_bad_cases[i]), err);
            if (ok) {
                fprintf(stderr, "Test [14] case %zu unexpectedly passed: %s\n", i, k_bad_cases[i]);
                assert(0);
            }
            assert(err[0] != 0);
        }
    }

    /* [15] Build 2026.00085 bugfix regressions:
     *      SWAP/GET # on array elements, NUL-safe MKI$/MKL$/CHR$(0), RANDOM record offsets,
     *      KILL, procedure-local DIM, FOR/SELECT unwind on EXIT FUNCTION, 0-arg FUNCTION in SUB,
     *      float WINDOW LINE/POINT, and corrupted .BSC rejection */
    reset_out();
    {
        const char *regsrc =
            "DIM A(1 TO 4), B$(1 TO 2)\n"
            "A(1) = 10 : A(3) = 30\n"
            "SWAP A(1), A(3)\n"
            "B$(1) = \"AA\" : B$(2) = \"BB\"\n"
            "SWAP B$(1), B$(2)\n"
            "K$ = MKI$(256)\n"
            "L$ = MKL$(65536)\n"
            "Z$ = CHR$(0) + \"X\"\n"
            "OPEN \"RND.DAT\" FOR RANDOM AS #1 LEN = 8\n"
            "PUT #1, 2, \"REC2\"\n"
            "B$(1) = \"    \"\n"
            "GET #1, 2, B$(1)\n"
            "SEEK #1, 2\n"
            "RL = LOC(1) : RS = SEEK(1)\n"
            "CLOSE #1\n"
            "KILL \"RND.DAT\"\n"
            "ACC = 0\n"
            "FOR K = 1 TO 60\n"
            "  ACC = ACC + EarlyExit(K)\n"
            "NEXT K\n"
            "CALL CallZero\n"
            "SCREEN 13\n"
            "WINDOW (-1, -1)-(1, 1)\n"
            "LINE (0.1, 0.1)-(0.9, 0.9), 14\n"
            "WP = POINT(0.5, 0.5)\n"
            "SCREEN 0\n"
            "PRINT A(1); \",\"; A(3); \"|\"; B$(1); \",\"; B$(2); \"|\";\n"
            "PRINT LEN(K$); \",\"; CVI(K$); \",\"; CVL(L$); \",\"; LEN(Z$); \"|\";\n"
            "PRINT RL; \",\"; RS; \"|\"; ACC; \"|\"; WP\n"
            "END\n"
            "FUNCTION EarlyExit (n AS INTEGER)\n"
            "  DIM tmp(3)\n"
            "  tmp(1) = n\n"
            "  SELECT CASE n\n"
            "    CASE IS >= 1\n"
            "      FOR i = 1 TO 5\n"
            "        IF i = 2 THEN\n"
            "          EarlyExit = tmp(1)\n"
            "          EXIT FUNCTION\n"
            "        END IF\n"
            "      NEXT i\n"
            "  END SELECT\n"
            "END FUNCTION\n"
            "FUNCTION ZeroVal\n"
            "  ZeroVal = 77\n"
            "END FUNCTION\n"
            "SUB CallZero\n"
            "  PRINT ZeroVal; \"|\";\n"
            "END SUB\n";
        char err[80];
        memset(g_host_vga_fb, 0, sizeof(g_host_vga_fb));
        bool ok = bas_run_source(regsrc, (uint32_t)strlen(regsrc), NULL, false, err);
        if (!ok) fprintf(stderr, "Build 00085 regression test [15] failed: %s\n", err);
        assert(ok);
        /* Verify KILL actually deleted RND.DAT from VFS */
        uint32_t dummy = 0;
        assert(h_fs_read("RND.DAT", (uint8_t *)err, sizeof(err), &dummy) == BF64_ERR_NOT_FOUND);
        if (strcmp(g_out, "77|30,10|REC2,AA|2,256,65536,2|1,2|1830|14\n") != 0) {
            fprintf(stderr, "Unexpected test [15] output: [%s]\n", g_out);
            assert(0);
        }

        /* Corrupted .BSC cache (overflow / bad entry_pc / non-NUL str_pool) must be rejected & recompiled */
        const char *csrc = "PRINT 123\n";
        assert(h_fs_write("CORR.BAS", (const uint8_t *)csrc, (uint32_t)strlen(csrc)) == BF64_OK);
        BscV4Header badh;
        memset(&badh, 0, sizeof(badh));
        badh.magic = BAS_BSC_MAGIC;
        badh.version = BAS_BSC_VERSION;
        badh.src_len = (uint32_t)strlen(csrc);
        badh.src_fnv1a = bas_fnv1a((const uint8_t *)csrc, badh.src_len);
        badh.num_cnt = 0x40000000U; /* triggers overflow guard */
        assert(h_fs_write("CORR.BSC", (const uint8_t *)&badh, (uint32_t)sizeof(badh)) == BF64_OK);
        reset_out();
        assert(bas_run_source(csrc, (uint32_t)strlen(csrc), "CORR.BAS", true, err));
        assert(strcmp(g_out, "123\n") == 0);
    }

    /* Backspace editing in shell console and LOCATE cursor mode */
    {
        char err[128];
        const char *bs1 = "INPUT A$\nPRINT A$\n";
        const uint16_t keys1[] = { 'H', 'E', 'X', '\b', 'L', 'L', 'O', '\r' };
        g_key_q_pos = 0; g_key_q_len = (int)(sizeof(keys1) / sizeof(keys1[0]));
        for (int i = 0; i < g_key_q_len; i++) g_key_q[i] = keys1[i];
        reset_out();
        assert(bas_run_source(bs1, (uint32_t)strlen(bs1), NULL, false, err));
        assert(strstr(g_out, "\b \b") != NULL);
        assert(strstr(g_out, "\nHELLO\n") != NULL);

        const char *bs2 = "LOCATE 2, 1\nINPUT \"\"; B$\n";
        const uint16_t keys2[] = { 'A', 'B', '\b', 'C', '\r' };
        memset(g_scr, ' ', sizeof(g_scr));
        g_key_q_pos = 0; g_key_q_len = (int)(sizeof(keys2) / sizeof(keys2[0]));
        for (int i = 0; i < g_key_q_len; i++) g_key_q[i] = keys2[i];
        reset_out();
        assert(bas_run_source(bs2, (uint32_t)strlen(bs2), NULL, false, err));
        /* Row 1 (LOCATE 2,1): "? " prompt, then "A", "B" erased to ' ', overwritten by 'C' */
        assert(g_scr[1][0] == '?');
        assert(g_scr[1][1] == ' ');
        assert(g_scr[1][2] == 'A');
        assert(g_scr[1][3] == 'C');
        assert(g_scr[1][4] == ' ');
        g_key_q_pos = g_key_q_len = 0;
    }

    /* Memory estimation, OS reserve rejection, initial Arena & dynamic expansion */
    {
        char err[128];
        /* 1) Insufficient memory blocked before VM starts */
        g_mock_heap_total   = 512U * 1024U;
        g_mock_heap_free    = 300U * 1024U; /* only 44 KB above 256 KB OS reserve */
        g_mock_heap_largest = 300U * 1024U;
        const char *big = "DIM A(10000)\nPRINT A(0)\n";
        reset_out();
        assert(!bas_run_source(big, (uint32_t)strlen(big), NULL, false, err));
        assert(strstr(err, "insufficient memory") != NULL);

        /* 2) Sufficient memory: static DIM fits in 1 pre-reserved Arena chunk */
        g_mock_heap_total   = 8U * 1024U * 1024U;
        g_mock_heap_free    = 4U * 1024U * 1024U;
        g_mock_heap_largest = 4U * 1024U * 1024U;
        const char *fit = "DIM A(10000)\nA(9999) = 77\nPRINT A(9999)\n";
        reset_out();
        assert(bas_run_source(fit, (uint32_t)strlen(fit), NULL, false, err));
        assert(strcmp(g_out, "77\n") == 0);
        assert(s_last_mem_est.static_dim_bytes >= 80000U);
        assert(s_last_arena_chunks == 1U);

        /* 3) Dynamic expansion ("추가 점유"): runtime DIM exceeds initial Arena -> adds chunk */
        const char *grow = "N = 25000\nDIM B(N)\nB(25000) = 99\nPRINT B(25000)\n";
        reset_out();
        assert(bas_run_source(grow, (uint32_t)strlen(grow), NULL, false, err));
        assert(strcmp(g_out, "99\n") == 0);
        assert(s_last_arena_chunks >= 2U);
        assert(s_last_arena_reserved >= 300U * 1024U);

        g_mock_heap_total = g_mock_heap_free = g_mock_heap_largest = 0U;
    }

    /* Regression: BUG-001..BUG-006 (SOUND/PLAY state + IDE CR-only, >512B line, NUL sanitization) */
    {
        char err[128];
        /* SOUND 32767 silence & PLAY persistent state + MN/ML/MS */
        const char *snd = "SOUND 32767, 1\nPLAY \"O5 T180 L8 MS C\"\nPLAY \"D ML E MN F\"\nPRINT \"SND_OK\"\n";
        reset_out();
        assert(bas_run_source(snd, (uint32_t)strlen(snd), NULL, false, err));
        assert(strcmp(g_out, "SND_OK\n") == 0);

        /* IDE loader: CR-only (\r), >512-byte line (700 chars), and embedded NUL byte */
        uint8_t weird[800];
        uint32_t wp = 0U;
        weird[wp++] = '1'; weird[wp++] = '0'; weird[wp++] = ' ';
        weird[wp++] = 'A'; weird[wp++] = '\0'; weird[wp++] = 'B';
        weird[wp++] = '\r'; /* CR-only line break */
        for (int i = 0; i < 700; i++) weird[wp++] = 'X';
        weird[wp++] = '\r'; weird[wp++] = '\n';
        weird[wp++] = 'E'; weird[wp++] = 'N'; weird[wp++] = 'D';
        assert(h_fs_write("WEIRD.BAS", weird, wp) == BF64_OK);

        BasEditor ed;
        memset(&ed, 0, sizeof(ed));
        bed_clear(&ed);
        assert(bed_load_file(&ed, "WEIRD.BAS"));
        assert(ed.line_cnt == 3U);
        assert(strcmp(ed.lines[0], "10 A B") == 0); /* NUL sanitized to space */
        assert(strlen(ed.lines[1]) == 700U);        /* >512 bytes preserved without truncation */
        assert(strcmp(ed.lines[2], "END") == 0);
        bed_free(&ed);
    }

    /* Official 640x480 (VGA Mode 12h) & SB16/AC'97 audio.pak routing tests */
    {
        char err[128];
        g_host_v12_flips = 0U;
        const char *v12_prog =
            "SCREEN 12\n"
            "W = _WIDTH\n"
            "H = _HEIGHT\n"
            "PSET (600, 450), 14\n"
            "LINE (500, 400)-(620, 460), 12, BF\n"
            "PSET (600, 450), 14\n"
            "CIRCLE (320, 240), 50, 10\n"
            "LOCATE 28, 70\n"
            "PRINT \"HI\"\n"
            "P1 = POINT(600, 450)\n"
            "P2 = POINT(550, 430)\n"
            "SCREEN 0\n"
            "PRINT W; \",\"; H; \",\"; P1; \",\"; P2\n";
        reset_out();
        assert(bas_run_source(v12_prog, (uint32_t)strlen(v12_prog), NULL, false, err));
        assert(strcmp(g_out, "640,480,14,12\n") == 0);
        assert(g_host_v12_flips > 0U);
        assert(!g_host_v12_on);

        /* _NEWIMAGE(640, 480, 12) enters native 640x480 Mode 12h */
        const char *ni_prog =
            "SCREEN _NEWIMAGE(640, 480, 12)\n"
            "PSET (639, 479), 9\n"
            "C = POINT(639, 479)\n"
            "_DISPLAY\n"
            "SCREEN 0\n"
            "PRINT C\n";
        reset_out();
        assert(bas_run_source(ni_prog, (uint32_t)strlen(ni_prog), NULL, false, err));
        assert(strcmp(g_out, "9\n") == 0);

        /* BEEP / SOUND / PLAY route through audio.pak when SB16 or AC'97 is present */
        g_host_audio_dev = AUDIO_DEV_AC97;
        g_host_audio_tones = 0U;
        g_host_audio_last_hz = 0U;
        const char *au_prog =
            "BEEP\n"
            "SOUND 440, 2\n"
            "PLAY \"O4 L4 C D\"\n";
        reset_out();
        assert(bas_run_source(au_prog, (uint32_t)strlen(au_prog), NULL, false, err));
        assert(g_host_audio_tones == 4U); /* BEEP + SOUND + C + D */
        assert(g_host_audio_last_hz == 294U); /* D4 = 294 Hz */

        /* Also verify SB16 device_type + _SNDDEV$ / _SNDTYPE / _SNDVOL / _SNDSTOP + VGA12 PEEK/POKE */
        g_host_audio_dev = AUDIO_DEV_SB16;
        g_host_audio_tones = 0U;
        const char *sb_prog =
            "_SNDVOL 9\n"
            "SOUND 880, 1\n"
            "_SNDSTOP\n"
            "SCREEN 12\n"
            "DEF SEG = &HA000\n"
            "POKE 640 * 450 + 600, 11\n"
            "PV = PEEK(640 * 450 + 600)\n"
            "SCREEN 0\n"
            "PRINT _SNDTYPE; \",\"; _SNDVOL; \",\"; _SNDDEV$; \",\"; PV\n";
        reset_out();
        assert(bas_run_source(sb_prog, (uint32_t)strlen(sb_prog), NULL, false, err));
        assert(g_host_audio_tones == 1U);
        assert(g_host_audio_last_hz == 880U);
        assert(strcmp(g_out, "1,9,Sound Blaster 16,11\n") == 0);
    }

    assert(g_alloc_live == 0);
    printf("ALL BASIC.SYS UNIT TESTS PASSED! (0 leaks)\n");
    return 0;
}
