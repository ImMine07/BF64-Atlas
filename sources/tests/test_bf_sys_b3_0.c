#define BF64_HOST_TEST 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <assert.h>
#undef toupper

/* Include BF.SYS directly so we can test both public API and static helpers */
#include "bf/bf_sys.c"

static char   g_out[8192];
static size_t g_out_len = 0;
static void reset_out(void) { g_out[0] = 0; g_out_len = 0; }

static void *h_memset(void *d, int v, size_t n) { return memset(d, v, n); }
static void *h_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static int   h_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
static size_t h_strlen(const char *s) { return strlen(s); }
static char  h_toupper(char c) { return (char)toupper((unsigned char)c); }
static int   h_strcasecmp(const char *a, const char *b) { return strcasecmp(a, b); }
static void  h_u32_to_str(uint32_t v, char *b) { sprintf(b, "%u", v); }
static const char *h_skip(const char *s) { while (*s == ' ') s++; return s; }
static void  h_sb_c(char *d, int *p, int m, char c) { if (*p + 1 < m) { d[(*p)++] = c; d[*p] = 0; } }
static void  h_sb_a(char *d, int *p, int m, const char *s) { while (*s) h_sb_c(d, p, m, *s++); }
static void  h_sb_u(char *d, int *p, int m, uint32_t v) { char b[16]; h_u32_to_str(v, b); h_sb_a(d, p, m, b); }

static uint16_t h_rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t h_rd32(const uint8_t *p) { return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static void     h_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void     h_wr32(uint8_t *p, uint32_t v) { p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }

static void h_putc(char c) { if (g_out_len + 1 < sizeof(g_out)) { g_out[g_out_len++] = c; g_out[g_out_len] = 0; } }
static void h_puts(const char *s) { while (*s) h_putc(*s++); }
static void h_put_u32(uint32_t v) { char b[16]; h_u32_to_str(v, b); h_puts(b); }
static void h_bs(void) {}
static void h_init_shell(void) {}
static void h_noop_cur(bool x) { (void)x; }
static void h_noop_cset(int r, int c) { (void)r; (void)c; }
static void h_noop_fill(int a, int b, int c, int d, char e, uint8_t f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
static void h_noop_box(int a, int b, int c, int d, uint8_t e, uint8_t f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
static void h_noop_pa(int a, int b, const char *c, uint8_t d) { (void)a;(void)b;(void)c;(void)d; }
static void h_noop_pc(int a, const char *b, uint8_t c) { (void)a;(void)b;(void)c; }

static const char *g_keys = "";
static size_t g_key_pos = 0;
static uint16_t h_getkey(void) {
    char c = g_keys[g_key_pos];
    if (!c) return KEY_ESC;
    g_key_pos++;
    if (c == '\n') return KEY_ENTER;
    if (c == '\b') return KEY_BS;
    return (uint16_t)(uint8_t)c;
}
static bool h_check_esc(void) { return false; }
static void h_flush(void) {}

static void *h_alloc(uint32_t sz, uint16_t owner) { (void)owner; return malloc(sz ? sz : 1); }
static void *h_zalloc(uint32_t sz, uint16_t owner) { (void)owner; return calloc(1, sz ? sz : 1); }
static void  h_free(void *p) { free(p); }
static uint32_t h_free_owner(uint16_t o) { (void)o; return 0; }
static void  h_stats(KHeapStats *o) { memset(o, 0, sizeof(*o)); }
static uint32_t h_obytes(uint16_t o) { (void)o; return 0; }

static void h_tui_base(const char *a, const char *b) { (void)a; (void)b; }
static void h_tui_status(const char *a) { (void)a; }
static void h_tui_dlg(const char *a) { (void)a; }
static void h_tui_clr(void) {}
static void h_tui_2opt(int s, const char *a, const char *b) { (void)s; (void)a; (void)b; }
static void h_tui_notice(const char *a, uint8_t b, const char *c, uint8_t d) { (void)a;(void)b;(void)c;(void)d; }
static bool h_tui_confirm(const char *a, const char *b, const char *c, const char *d, const char *e, const char *f) {
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return true;
}

static const VgaPakApi g_vga = { 1, h_noop_cur, h_noop_cset, h_noop_fill, h_noop_box, h_noop_pa, h_noop_pc, h_putc, h_puts };
static const KbdPakApi g_kbd = { 1, h_getkey, h_check_esc, h_flush, NULL };
static const MemStrPakApi g_ms = { 1, h_memset, h_memcpy, h_memcmp, h_strlen, h_toupper, h_strcasecmp, h_u32_to_str, h_skip, h_sb_c, h_sb_a, h_sb_u };
static const EndianPakApi g_end = { 1, h_rd16, h_rd32, h_wr16, h_wr32 };
static void *h_realloc(void *p, uint32_t sz, uint16_t tid) { (void)tid; return realloc(p, sz); }
static const KHeapPakApi g_heap = { 1, h_alloc, h_zalloc, h_free, h_free_owner, h_stats, h_obytes, h_realloc };
static const TuiPakApi g_tui = {
    .abi_version = 1,
    .draw_base = h_tui_base,
    .draw_dialog = h_tui_dlg,
    .clear_dialog = h_tui_clr,
    .draw_status = h_tui_status,
    .draw_2opt = h_tui_2opt,
    .notice = h_tui_notice,
    .confirm_window = h_tui_confirm
};

static const void *h_pak_get(const char *n) {
    if (strcmp(n, "vga.pak") == 0) return &g_vga;
    if (strcmp(n, "kbd.pak") == 0) return &g_kbd;
    if (strcmp(n, "memstr.pak") == 0) return &g_ms;
    if (strcmp(n, "endian.pak") == 0) return &g_end;
    if (strcmp(n, "kheap.pak") == 0) return &g_heap;
    if (strcmp(n, "tui.pak") == 0) return &g_tui;
    return NULL;
}

static uint8_t g_vm_opt = 1;
static char    g_drv = 'C';
static int     g_bfc_saved = 0;
static char    g_saved_path[64];
static char    g_saved_buf[256];

static bool h_bfc_load_corrupt(const DriveInfo *di, const char *base, BfcHeader *out_hdr, void *ir_buf, uint32_t max_b) {
    (void)di; (void)base; (void)max_b;
    /* Return a corrupt .BFC with matching checksum/size but OUT-OF-BOUNDS OP_JZ jump target! */
    const char *src = "++++++++++[>++++++<-]>+++++.";
    out_hdr->magic = BFC_MAGIC;
    out_hdr->version = BFC_VERSION;
    out_hdr->src_size = (uint32_t)strlen(src);
    out_hdr->src_checksum = fnv1a_32((const uint8_t *)src, out_hdr->src_size);
    out_hdr->op_count = 2U;
    BfOp *ops = (BfOp *)ir_buf;
    ops[0].kind = OP_JZ;  ops[0].arg2 = 0; ops[0].arg1 = 9999U; /* Malicious OOB jump! */
    ops[1].kind = OP_END; ops[1].arg2 = 0; ops[1].arg1 = 0;
    return true;
}

static bool h_bfc_save(const DriveInfo *di, const char *base, const BfcHeader *hdr, const void *ir, uint32_t bytes) {
    (void)di; (void)base; (void)hdr; (void)ir; (void)bytes;
    g_bfc_saved++;
    return true;
}

static int h_read_file(const char *path, uint8_t *buf, uint32_t max_b, uint32_t *out_bytes) {
    if (strcasecmp(path, "TEXT.BF") == 0) {
        const char *txt = "++++++++++[>++++++<-]\n>+++++.\n";
        uint32_t n = (uint32_t)strlen(txt);
        assert(n < max_b);
        memcpy(buf, txt, n);
        *out_bytes = n;
        return 0;
    }
    if (strcasecmp(path, "LONG.BF") == 0) {
        /* Legacy line-numbered .BF record with >74 chars on one line (80 spaces + Hello 'A' BF ops) */
        char code[128];
        memset(code, ' ', 76);
        strcpy(code + 76, "++++++++++[>++++++<-]>+++++.");
        uint32_t clen = (uint32_t)strlen(code);
        uint32_t rlen = clen + 4U;
        assert(rlen + 1U < max_b);
        buf[0] = (uint8_t)rlen;
        buf[1] = 10; buf[2] = 0;
        memcpy(buf + 3, code, clen + 1U);
        buf[rlen] = 0;
        *out_bytes = rlen + 1U;
        return 0;
    }
    return 1;
}

static int h_write_file(const char *path, const uint8_t *buf, uint32_t bytes) {
    snprintf(g_saved_path, sizeof(g_saved_path), "%s", path);
    uint32_t n = (bytes < sizeof(g_saved_buf) - 1U) ? bytes : (uint32_t)(sizeof(g_saved_buf) - 1U);
    memcpy(g_saved_buf, buf, n);
    g_saved_buf[n] = 0;
    return 0;
}

static uint16_t h_cur_tid(void) { return 0; } /* Simulate low-RAM fallback TID=0! */
static uint8_t  h_cur_vt(void)  { return 0; }
static char     h_get_drv(void) { return 'C'; }

int main(void) {
    BF64PakRegistry reg;
    memset(&reg, 0, sizeof(reg));
    reg.magic = BF64_PAK_REG_MAGIC;
    reg.abi_version = BF64_PAK_ABI_VER;
    reg.get = h_pak_get;

    BfHostApi host;
    memset(&host, 0, sizeof(host));
    host.abi_version = SYS1_ABI_VER;
    host.pak_reg = &reg;
    host.vm_opt_mode = &g_vm_opt;
    host.cur_drive = &g_drv;
    host.shell_put_u32 = h_put_u32;
    host.shell_backspace = h_bs;
    host.init_shell = h_init_shell;
    host.bfc_load = h_bfc_load_corrupt;
    host.bfc_save = h_bfc_save;
    host.cur_tid = h_cur_tid;
    host.cur_vt = h_cur_vt;
    host.get_cur_drive = h_get_drv;
    host.read_file = h_read_file;
    host.write_file = h_write_file;

    const BfSysApi *api = sys_init(&host);
    assert(api != NULL);

    /* 1) Verify bf_cur_tid() maps TID 0 -> TID_BF_SYS */
    assert(bf_cur_tid() == TID_BF_SYS);

    /* 2) Verify corrupt .BFC with OOB jump target is rejected, recompiled, and prints 'A' (65) */
    DriveInfo di;
    memset(&di, 0, sizeof(di));
    di.fs_type = FS_BFFS;
    const char *src = "++++++++++[>++++++<-]>+++++.";
    reset_out();
    g_bfc_saved = 0;
    api->exec_file(&di, "HELLO", (const uint8_t *)src, (uint32_t)strlen(src));
    assert(g_bfc_saved == 1); /* Corrupt BFC was rejected and cleanly recompiled! */
    assert(strcmp(g_out, "A\n") == 0);

    /* 3) Verify Phase 6 BF.SYS Full-Screen TUI IDE: Open (Ctrl+O), Run (Ctrl+R), Save As (Ctrl+A), Exit (ESC) */
    g_keys = "\x0F" "TEXT.BF\n" "\x12" " " "\x01" "\b\b\b\b\b\b\bOUT.BF\n";
    g_key_pos = 0;
    g_saved_path[0] = 0;
    g_saved_buf[0] = 0;
    reset_out();
    api->run_shell();
    assert(strstr(g_out, "=== BF64 Brainfuck Output") != NULL);
    assert(strstr(g_out, "\nA\n") != NULL);
    assert(strcmp(g_saved_path, "OUT.BF") == 0);
    assert(strstr(g_saved_buf, "++++++++++[>++++++<-]") != NULL);
    assert(strstr(g_saved_buf, ">+++++.") != NULL);

    /* 4) Verify >74-col legacy .BF record is wrapped (not truncated) and F5/Ctrl+R matches BF RUN */
    g_keys = "\x0F" "LONG.BF\n" "\x12" " ";
    g_key_pos = 0;
    reset_out();
    api->run_shell();
    assert(strstr(g_out, "\nA\n") != NULL);

    printf("ALL BF.SYS UNIT TESTS PASSED!\n");
    return 0;
}
