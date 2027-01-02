#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#define BF64_HOST_TEST 1
#include "apps/help/help_sys.c"

/* --- Mock Host & VGA Mode 12h Environment --- */
static uint8_t  g_fb[VGA12_W * VGA12_H];
static uint8_t  g_rom_font[256 * 32];
static bool     g_v12_on = false;
static int      g_flips = 0;
static int      g_alloc_live = 0;
static uint16_t g_expected_tid = 77U;
static uint8_t *g_pkg_bytes = NULL;
static uint32_t g_pkg_len = 0U;
static bool     g_serve_pkg = true;

static uint16_t g_keys[64];
static int      g_key_cnt = 0;
static int      g_key_idx = 0;

static void push_keys(const uint16_t *ks, int n) {
    for (int i = 0; i < n && i < 64; i++) g_keys[i] = ks[i];
    g_key_cnt = n;
    g_key_idx = 0;
}

static uint16_t h_getkey(void) {
    if (g_key_idx < g_key_cnt) return g_keys[g_key_idx++];
    return KEY_ESC;
}
static bool h_check_esc(void) { return false; }
static void h_flush(void) {}

static void h_putc(char c) { (void)c; }
static void h_puts(const char *s) { (void)s; }
static void h_noop_cur(bool on) { (void)on; }
static void h_noop_cset(int r, int c) { (void)r; (void)c; }
static void h_noop_fill(int r0, int c0, int r1, int c1, char ch, uint8_t attr) {
    (void)r0;(void)c0;(void)r1;(void)c1;(void)ch;(void)attr;
}
static void h_noop_box(int r0, int c0, int r1, int c1, uint8_t b, uint8_t f) {
    (void)r0;(void)c0;(void)r1;(void)c1;(void)b;(void)f;
}
static void h_print_at(int r, int c, const char *s, uint8_t attr) { (void)r;(void)c;(void)s;(void)attr; }
static void h_print_center(int r, const char *s, uint8_t attr) { (void)r;(void)s;(void)attr; }

static bool h_v12_enter(void) { g_v12_on = true; memset(g_fb, 15, sizeof(g_fb)); return true; }
static void h_v12_leave(void) { g_v12_on = false; }
static bool h_v12_active(void) { return g_v12_on; }
static void h_v12_clear(uint8_t col) { memset(g_fb, col & 0x0F, sizeof(g_fb)); }
static void h_v12_flip(void) { g_flips++; }
static void h_v12_putpx(int x, int y, uint8_t col) {
    if (x < 0 || x >= VGA12_W || y < 0 || y >= VGA12_H) return;
    g_fb[y * VGA12_W + x] = col & 0x0F;
}
static void h_v12_hline(int x, int y, int w, uint8_t col) {
    for (int i = 0; i < w; i++) h_v12_putpx(x + i, y, col);
}
static void h_v12_fill_rect(int x, int y, int w, int h, uint8_t col) {
    for (int r = 0; r < h; r++) h_v12_hline(x, y + r, w, col);
}
static const uint8_t *h_v12_font(void) { return g_rom_font; }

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
static void     h_stats(KHeapStats *o) { memset(o, 0, sizeof(*o)); }
static uint32_t h_obytes(uint16_t tid) { (void)tid; return 0; }

static int h_fs_read(const char *path, uint8_t *out, uint32_t max, uint32_t *got) {
    if (g_serve_pkg && g_pkg_bytes &&
        (h_strcasecmp(path, HELP_DEFAULT_PKG) == 0 || h_strcasecmp(path, "CUSTOM.HLP") == 0)) {
        uint32_t n = g_pkg_len;
        if (n > max) n = max;
        memcpy(out, g_pkg_bytes, n);
        if (got) *got = n;
        return BF64_OK;
    }
    return BF64_ERR_NOT_FOUND;
}

static const VgaPakApi    g_vga  = { 1, h_noop_cur, h_noop_cset, h_noop_fill, h_noop_box, h_print_at, h_print_center, h_putc, h_puts };
static const Vga12PakApi  g_v12  = { 1, h_v12_enter, h_v12_leave, h_v12_active, h_v12_clear, h_v12_flip, h_v12_putpx, h_v12_hline, h_v12_fill_rect, h_v12_font, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static const KbdPakApi    g_kbd  = { 1, h_getkey, h_check_esc, h_flush, NULL };
static const MemStrPakApi g_ms   = { 1, h_memset, h_memcpy, h_memcmp, h_strlen, h_toupper, h_strcasecmp, h_u32_to_str, h_skip, h_sb_c, h_sb_a, h_sb_u };
static const KHeapPakApi  g_heap = { 1, h_alloc, h_zalloc, h_free, h_free_owner, h_stats, h_obytes, h_realloc };

static const void *h_pak_get(const char *name) {
    if (strcmp(name, "vga.pak") == 0)    return &g_vga;
    if (strcmp(name, "vga12.pak") == 0)  return &g_v12;
    if (strcmp(name, "kbd.pak") == 0)    return &g_kbd;
    if (strcmp(name, "memstr.pak") == 0) return &g_ms;
    if (strcmp(name, "kheap.pak") == 0)  return &g_heap;
    return NULL;
}

static BF64PakRegistry g_reg = { .magic = BF64_PAK_REG_MAGIC, .abi_version = 1, .get = h_pak_get };
static OsHostApi g_host;

int main(void) {
    FILE *fp = fopen("help/atlas.hlp", "rb");
    assert(fp != NULL);
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    assert(fsz > (long)sizeof(HelpPkgHeader));
    fseek(fp, 0, SEEK_SET);
    g_pkg_len = (uint32_t)fsz;
    g_pkg_bytes = (uint8_t *)malloc(g_pkg_len);
    assert(g_pkg_bytes != NULL);
    assert(fread(g_pkg_bytes, 1, g_pkg_len, fp) == g_pkg_len);
    fclose(fp);

    memset(g_rom_font, 0, sizeof(g_rom_font));
    for (int ch = 33; ch < 256; ch++) {
        for (int r = 2; r < 14; r++) g_rom_font[ch * 32 + r] = 0x3C;
    }

    memset(&g_host, 0, sizeof(g_host));
    g_host.abi_version       = SYS1_ABI_VER;
    g_host.pak_reg           = &g_reg;
    g_host.fs_read_raw_file  = h_fs_read;
    g_host.sched_current_tid = h_cur_tid;

    /* [1] Default HELP opens ATLAS.HLP INDEX (20 chapters) */
    {
        static const uint16_t ks[] = { KEY_ESC };
        push_keys(ks, 1);
        g_flips = 0;
        assert(sys_init(&g_host, "") == 0);
        assert(!g_v12_on);
        assert(g_flips >= 1);
        assert(help_sys_test_pkg_count() == 20U);
        assert(strcmp(help_sys_test_last_topic(), "INDEX") == 0);
        assert(!help_sys_test_used_fallback());
        assert(g_alloc_live == 0);
    }

    /* [2] Direct topic launch: HELP BASIC */
    {
        static const uint16_t ks[] = { KEY_DOWN, KEY_PGDN, KEY_HOME, KEY_ESC };
        push_keys(ks, 4);
        assert(sys_init(&g_host, "BASIC") == 0);
        assert(strcmp(help_sys_test_last_topic(), "BASIC") == 0);
        assert(g_alloc_live == 0);
    }

    /* [3] Tab TOC sidebar: open, PgDn/End to Ch 19 (TROUBLE), Enter, toggle Tab, F1 info, Backspace -> INDEX */
    {
        static const uint16_t ks[] = {
            KEY_TAB,    /* Open TOC (cursor on INDEX=0) */
            KEY_PGDN,   /* Scroll TOC down */
            KEY_END,    /* Jump to last chapter (TROUBLE=19) */
            KEY_ENTER,  /* Open TROUBLE & close TOC */
            KEY_TAB,    /* Open TOC again */
            KEY_TAB,    /* Close TOC via Tab */
            KEY_F1,     /* Open Package Info overlay */
            KEY_ESC,    /* Close Package Info overlay */
            KEY_BS,     /* History back -> INDEX */
            KEY_ESC     /* Exit */
        };
        push_keys(ks, 10);
        assert(sys_init(&g_host, "") == 0);
        assert(help_sys_test_toc_toggles() == 3U);
        assert(strcmp(help_sys_test_last_topic(), "INDEX") == 0);
        assert(g_alloc_live == 0);
    }

    /* [4] Cross-topic hyperlink navigation: INDEX -> first link (GETSTART) */
    {
        static const uint16_t ks[] = {
            KEY_RIGHT,  /* Select first link (GETSTART) */
            KEY_ENTER,  /* Follow link to GETSTART */
            KEY_ESC     /* Exit */
        };
        push_keys(ks, 3);
        assert(sys_init(&g_host, "") == 0);
        assert(strcmp(help_sys_test_last_topic(), "GETSTART") == 0);
        assert(g_alloc_live == 0);
    }

    /* [5] Custom .HLP package path + topic */
    {
        static const uint16_t ks[] = { KEY_ESC };
        push_keys(ks, 1);
        assert(sys_init(&g_host, "CUSTOM.HLP EDIT") == 0);
        assert(strcmp(help_sys_test_last_topic(), "EDIT") == 0);
        assert(g_alloc_live == 0);
    }

    /* [6] Missing ATLAS.HLP falls back safely without crash or leak */
    {
        g_serve_pkg = false;
        static const uint16_t ks[] = { KEY_TAB, KEY_ESC, KEY_ESC };
        push_keys(ks, 3);
        assert(sys_init(&g_host, "") == 0);
        assert(help_sys_test_used_fallback());
        assert(g_alloc_live == 0);
        g_serve_pkg = true;
    }

    free(g_pkg_bytes);
    printf("[PASS] HELP.SYS Phase 10.2 tests (BHP1 .HLP package, 12 topics, Tab TOC, links, fallback, 0 leaks)\n");
    return 0;
}
