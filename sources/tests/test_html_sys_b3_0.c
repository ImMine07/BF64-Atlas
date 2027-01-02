#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#define BF64_HOST_TEST 1
#include "apps/html/html_sys.c"

/* --- Mock Host & VGA Mode 12h Environment --- */
static uint8_t  g_fb[VGA12_W * VGA12_H];
static uint8_t  g_rom_font[256 * 32];
static bool     g_v12_on = false;
static int      g_flips = 0;
static int      g_alloc_live = 0;
static uint16_t g_expected_tid = 55U;
static char     g_shell_out[512];
static int      g_shell_len = 0;

/* Scripted key sequence for interactive viewer test */
static uint16_t g_keys[32];
static int      g_key_cnt = 0;
static int      g_key_idx = 0;

static void push_keys(const uint16_t *ks, int n) {
    for (int i = 0; i < n && i < 32; i++) g_keys[i] = ks[i];
    g_key_cnt = n;
    g_key_idx = 0;
}

static uint16_t h_getkey(void) {
    if (g_key_idx < g_key_cnt) return g_keys[g_key_idx++];
    return KEY_ESC;
}
static bool h_check_esc(void) { return false; }
static void h_flush(void) {}

static void h_putc(char c) {
    if (g_shell_len < (int)sizeof(g_shell_out) - 1) {
        g_shell_out[g_shell_len++] = c;
        g_shell_out[g_shell_len] = 0;
    }
}
static void h_puts(const char *s) { while (*s) h_putc(*s++); }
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

static const char *g_mock_file_body =
    "\xEF\xBB\xBF<html><head><title>Disk Page</title></head>"
    "<body><h1>Disk File</h1><p>Loaded &amp; rendered &copy; 2026 &rarr; OK!</p></body></html>";

static int h_fs_read(const char *path, uint8_t *out, uint32_t max, uint32_t *got) {
    if (h_strcasecmp(path, "DISK.HTM") == 0) {
        uint32_t n = (uint32_t)strlen(g_mock_file_body);
        if (n > max) n = max;
        memcpy(out, g_mock_file_body, n);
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
    /* Populate mock 8x16 ROM font with simple visible bitmaps for non-space chars */
    memset(g_rom_font, 0, sizeof(g_rom_font));
    for (int ch = 33; ch < 256; ch++) {
        for (int r = 2; r < 14; r++) g_rom_font[ch * 32 + r] = 0x3C;
    }

    memset(&g_host, 0, sizeof(g_host));
    g_host.abi_version       = SYS1_ABI_VER;
    g_host.pak_reg           = &g_reg;
    g_host.fs_read_raw_file  = h_fs_read;
    g_host.sched_current_tid = h_cur_tid;

    /* [0] Default no-arg startup opens blank white page (about:blank) */
    {
        static const uint16_t bseq[] = { KEY_ESC };
        push_keys(bseq, 1);
        g_flips = 0;
        assert(sys_init(&g_host, "") == 0);
        assert(!g_v12_on);
        assert(g_flips >= 1);
        /* Verify content viewport (excluding right scrollbar) is pure white (15) */
        for (int y = HTML_VIEW_Y; y < HTML_VIEW_Y + HTML_VIEW_H; y++) {
            for (int x = 0; x < VGA12_W - 12; x++) {
                assert(g_fb[y * VGA12_W + x] == 15U);
            }
        }
    }

    /* [1] Built-in @demo interactive test: scroll, #anchor jump, @page2 link, Backspace, F1 Info, ESC */
    {
        static const uint16_t seq[] = {
            KEY_DOWN, KEY_PGDN, KEY_HOME,
            KEY_ENTER,          /* follow #symbols anchor */
            KEY_BS,             /* back to top */
            KEY_TAB, KEY_TAB,   /* select @page2 link */
            KEY_ENTER,          /* open @page2 */
            KEY_F1, KEY_ESC,    /* open & close F1 Info overlay */
            KEY_BS,             /* back to @demo */
            KEY_ESC             /* exit HTML.SYS */
        };
        push_keys(seq, (int)(sizeof(seq) / sizeof(seq[0])));
        g_flips = 0;
        assert(sys_init(&g_host, "@demo") == 0);
        assert(!g_v12_on); /* Text mode restored on exit */
        assert(g_flips >= 10);
        /* Verify Mode 12h framebuffer received non-white ink pixels */
        int ink = 0;
        for (int i = 0; i < VGA12_W * VGA12_H; i++) {
            if (g_fb[i] != COL_WHITE) ink++;
        }
        assert(ink > 10000);
    }

    /* [2] Verify UTF-8 BOM, entities, heading pixel sizes (h1=48, h2=32, h3=24, p=16, small=8), anchors & links */
    {
        HtmlDoc doc;
        memset(&doc, 0, sizeof(doc));
        assert(html_load_target("@demo", &doc));
        assert(strcmp(doc.title, "BF64 Atlas HTML Viewer") == 0);
        assert(doc.link_cnt >= 4U);
        assert(doc.anchor_cnt >= 2U);
        bool saw_h1 = false, saw_h2 = false, saw_h3 = false, saw_p = false, saw_sm = false;
        bool saw_arrow = false, saw_copy = false, saw_box = false;
        for (uint32_t i = 0; i < doc.span_cnt; i++) {
            const HtmlSpan *sp = &doc.spans[i];
            if (sp->cp_len > 0U) {
                if (sp->h == 48) saw_h1 = true;
                if (sp->h == 32) saw_h2 = true;
                if (sp->h == 24) saw_h3 = true;
                if (sp->h == 16) saw_p  = true;
                if (sp->h == 8)  saw_sm = true;
                for (uint16_t k = 0; k < sp->cp_len; k++) {
                    uint32_t cp = doc.cps[sp->cp_off + k];
                    if (cp == 0x2192U) saw_arrow = true;
                    if (cp == 0x00A9U) saw_copy  = true;
                    if (cp == 0x250CU) saw_box   = true;
                }
            }
        }
        assert(saw_h1 && saw_h2 && saw_h3 && saw_p && saw_sm);
        assert(saw_arrow && saw_copy && saw_box);
        html_doc_free(&doc);
    }

    /* [3] Open local .HTM file from disk via CLI args & missing file error handling */
    {
        static const uint16_t seq_esc[] = { KEY_ESC };
        push_keys(seq_esc, 1);
        assert(sys_init(&g_host, "DISK.HTM") == 0);
        assert(!g_v12_on);

        g_shell_len = 0; g_shell_out[0] = 0;
        assert(sys_init(&g_host, "NO_SUCH.HTM") == 0);
        assert(strstr(g_shell_out, "file not found") != NULL);
    }

    assert(g_alloc_live == 0);
    printf("ALL HTML.SYS UNIT TESTS PASSED! (0 leaks, owner_tid=%u)\n", g_expected_tid);
    return 0;
}
