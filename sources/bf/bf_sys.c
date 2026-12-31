#include "../bf64.h"

/* =========================================================================
 * BF64 b3.0 'Atlas' - Layer 3: Standalone Brainfuck Runtime (BF.SYS)
 *   - Loaded from C: BFFS (SYSTEM) at 0x0004C000 (max 48 KB)
 *   - Contains: Classic & 3-Pass IR Optimize VM, .BFC cache, BF> subshell
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "BF.SYS",
    BF_SYS_LOAD_ADDR,
    0, /* patched by build_img.py patch-sys */
    0, /* patched by build_img.py patch-sys */
    0, /* patched by build_img.py patch-sys */
    0, /* reloc_off (fixed-address) */
    0  /* reloc_count (fixed-address) */
};

typedef enum {
    OP_END = 0,
    OP_ADD,
    OP_MOVE,
    OP_CLEAR,
    OP_MUL,
    OP_SCAN,
    OP_OUT,
    OP_IN,
    OP_JZ,
    OP_JNZ
} OpKind;

typedef struct {
    uint8_t  kind;
    uint8_t  arg2;
    uint16_t arg1;
} BfOp;

typedef struct {
    uint16_t off;
    uint8_t  delta;
    uint8_t  pad;
} LoopDelta;

typedef struct {
    BfOp      *ir;
    uint16_t  *stk;
    LoopDelta *map;
    uint8_t   *tape;
    uint16_t   owner;
} BfExecCtx;

static const BfHostApi    *s_host;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_mem;
static const EndianPakApi *s_end;
static const TuiPakApi    *s_tui;
static const KHeapPakApi  *s_heap;

static uint16_t bf_cur_tid(void) {
    uint16_t t = (s_host && s_host->cur_tid) ? s_host->cur_tid() : 0U;
    return (t >= 2U) ? t : TID_BF_SYS;
}

static bool bf_ctx_alloc(BfExecCtx *ctx, bool need_opt) {
    s_mem->memset(ctx, 0, sizeof(*ctx));
    ctx->owner = bf_cur_tid();
    ctx->tape = (uint8_t *)s_heap->zalloc(TAPE_SIZE, ctx->owner);
    if (!ctx->tape) return false;
    if (need_opt) {
        ctx->ir  = (BfOp *)s_heap->alloc(OPT_IR_MAX_OPS * sizeof(BfOp), ctx->owner);
        ctx->stk = (uint16_t *)s_heap->alloc(OPT_STK_MAX * sizeof(uint16_t), ctx->owner);
        ctx->map = (LoopDelta *)s_heap->alloc(OPT_MAP_MAX * sizeof(LoopDelta), ctx->owner);
        if (!ctx->ir || !ctx->stk || !ctx->map) {
            if (ctx->ir)  s_heap->free(ctx->ir);
            if (ctx->stk) s_heap->free(ctx->stk);
            if (ctx->map) s_heap->free(ctx->map);
            s_heap->free(ctx->tape);
            s_mem->memset(ctx, 0, sizeof(*ctx));
            return false;
        }
    }
    return true;
}

static void bf_ctx_free(BfExecCtx *ctx) {
    if (ctx->ir)   s_heap->free(ctx->ir);
    if (ctx->stk)  s_heap->free(ctx->stk);
    if (ctx->map)  s_heap->free(ctx->map);
    if (ctx->tape) s_heap->free(ctx->tape);
    s_mem->memset(ctx, 0, sizeof(*ctx));
}

static bool is_bf_op(char c) {
    return (c == '+' || c == '-' || c == '>' || c == '<' ||
            c == '.' || c == ',' || c == '[' || c == ']');
}

static bool has_bf_op(const char *s) {
    while (*s) {
        if (is_bf_op(*s++)) return true;
    }
    return false;
}

static bool read_input_char(uint8_t *out_ch) {
    for (;;) {
        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) {
            s_vga->shell_puts("^C (interrupted)\n");
            return false;
        }
        if (k == KEY_ENTER) {
            *out_ch = '\n';
            s_vga->shell_putchar('\n');
            return true;
        }
        if (k >= 0x20 && k <= 0x7E) {
            *out_ch = (uint8_t)k;
            s_vga->shell_putchar((char)k);
            return true;
        }
    }
}

/* --- 3-Pass IR Compiler (RLE + CLEAR/MUL/SCAN + O(1) JZ/JNZ) --- */

static int bf_compile_opt(BfExecCtx *ctx, const char *src, uint32_t *out_ops) {
    BfOp      *ir  = ctx->ir;
    uint16_t  *stk = ctx->stk;
    LoopDelta *map = ctx->map;
    uint32_t p1 = 0, sp = 0;
    const char *p = src;

    while (*p) {
        char c = *p;
        if (c == '+' || c == '-') {
            uint8_t delta = 0;
            while (*p) {
                if (*p == '+')      { delta++; p++; }
                else if (*p == '-') { delta--; p++; }
                else if (is_bf_op(*p)) break;
                else p++;
            }
            if (delta != 0) {
                if (p1 >= OPT_IR_MAX_OPS - 1) return 2;
                ir[p1].kind = OP_ADD;
                ir[p1].arg2 = delta;
                ir[p1].arg1 = 0;
                p1++;
            }
        } else if (c == '>' || c == '<') {
            uint32_t mv = 0;
            while (*p) {
                if (*p == '>')      { mv++; p++; }
                else if (*p == '<') { mv--; p++; }
                else if (is_bf_op(*p)) break;
                else p++;
            }
            mv &= (TAPE_SIZE - 1);
            if (mv != 0) {
                if (p1 >= OPT_IR_MAX_OPS - 1) return 2;
                ir[p1].kind = OP_MOVE;
                ir[p1].arg2 = 0;
                ir[p1].arg1 = (uint16_t)mv;
                p1++;
            }
        } else if (c == '.') {
            if (p1 >= OPT_IR_MAX_OPS - 1) return 2;
            ir[p1].kind = OP_OUT; ir[p1].arg2 = 0; ir[p1].arg1 = 0; p1++;
            p++;
        } else if (c == ',') {
            if (p1 >= OPT_IR_MAX_OPS - 1) return 2;
            ir[p1].kind = OP_IN; ir[p1].arg2 = 0; ir[p1].arg1 = 0; p1++;
            p++;
        } else if (c == '[') {
            if (sp >= OPT_STK_MAX || p1 >= OPT_IR_MAX_OPS - 1) return 2;
            stk[sp++] = (uint16_t)p1;
            ir[p1].kind = OP_JZ; ir[p1].arg2 = 0; ir[p1].arg1 = 0; p1++;
            p++;
        } else if (c == ']') {
            if (sp == 0) return 1;
            if (p1 >= OPT_IR_MAX_OPS - 1) return 2;
            uint16_t open_i = stk[--sp];
            ir[open_i].arg1 = (uint16_t)p1;
            ir[p1].kind = OP_JNZ; ir[p1].arg2 = 0; ir[p1].arg1 = open_i; p1++;
            p++;
        } else {
            p++;
        }
    }
    if (sp != 0) return 1;

    uint32_t out = 0;
    for (uint32_t i = 0; i < p1; ) {
        if (ir[i].kind != OP_JZ) {
            ir[out++] = ir[i++];
            continue;
        }
        uint32_t end_i = ir[i].arg1;

        if (end_i == i + 2 && ir[i + 1].kind == OP_MOVE) {
            ir[out].kind = OP_SCAN;
            ir[out].arg2 = 0;
            ir[out].arg1 = ir[i + 1].arg1;
            out++;
            i = end_i + 1;
            continue;
        }

        bool simple = true;
        for (uint32_t k = i + 1; k < end_i; k++) {
            if (ir[k].kind != OP_ADD && ir[k].kind != OP_MOVE) {
                simple = false;
                break;
            }
        }

        bool matched = false;
        if (simple) {
            uint32_t map_cnt = 0;
            uint16_t cur_off = 0;
            bool map_ok = true;
            for (uint32_t k = i + 1; k < end_i; k++) {
                if (ir[k].kind == OP_MOVE) {
                    cur_off = (uint16_t)((cur_off + ir[k].arg1) & (TAPE_SIZE - 1));
                } else {
                    bool found = false;
                    for (uint32_t m = 0; m < map_cnt; m++) {
                        if (map[m].off == cur_off) {
                            map[m].delta = (uint8_t)(map[m].delta + ir[k].arg2);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        if (map_cnt >= OPT_MAP_MAX) { map_ok = false; break; }
                        map[map_cnt].off = cur_off;
                        map[map_cnt].delta = ir[k].arg2;
                        map_cnt++;
                    }
                }
            }

            if (map_ok && cur_off == 0 && map_cnt > 0) {
                bool has_self = false;
                uint8_t self_delta = 0;
                uint32_t nz_others = 0;
                for (uint32_t m = 0; m < map_cnt; m++) {
                    if (map[m].off == 0) {
                        has_self = true;
                        self_delta = map[m].delta;
                    } else if (map[m].delta != 0) {
                        nz_others++;
                    }
                }
                if (has_self && nz_others == 0 && (self_delta == 0xFF || self_delta == 0x01)) {
                    ir[out].kind = OP_CLEAR;
                    ir[out].arg2 = 0;
                    ir[out].arg1 = 0;
                    out++;
                    i = end_i + 1;
                    matched = true;
                } else if (has_self && nz_others > 0 && self_delta == 0xFF) {
                    for (uint32_t m = 0; m < map_cnt; m++) {
                        if (map[m].off != 0 && map[m].delta != 0) {
                            ir[out].kind = OP_MUL;
                            ir[out].arg2 = map[m].delta;
                            ir[out].arg1 = map[m].off;
                            out++;
                        }
                    }
                    ir[out].kind = OP_CLEAR;
                    ir[out].arg2 = 0;
                    ir[out].arg1 = 0;
                    out++;
                    i = end_i + 1;
                    matched = true;
                }
            }
        }

        if (!matched) ir[out++] = ir[i++];
    }
    ir[out].kind = OP_END;
    ir[out].arg2 = 0;
    ir[out].arg1 = 0;

    sp = 0;
    for (uint32_t i = 0; i < out; i++) {
        if (ir[i].kind == OP_JZ) {
            stk[sp++] = (uint16_t)i;
        } else if (ir[i].kind == OP_JNZ) {
            uint16_t open_i = stk[--sp];
            ir[open_i].arg1 = (uint16_t)(i + 1);
            ir[i].arg1 = (uint16_t)(open_i + 1);
        }
    }
    if (out_ops) *out_ops = out + 1U;
    return 0;
}

static void exec_bf_opt(BfExecCtx *ctx) {
    BfOp    *ir   = ctx->ir;
    uint8_t *tape = ctx->tape;
    s_mem->memset(tape, 0, TAPE_SIZE);
    uint32_t dp = 0, ip = 0, jnz_ticks = 0, out_ticks = 0;

    for (;;) {
        BfOp op = ir[ip++];
        switch (op.kind) {
            case OP_ADD:
                tape[dp] = (uint8_t)(tape[dp] + op.arg2);
                break;
            case OP_MOVE:
                dp = (dp + op.arg1) & (TAPE_SIZE - 1);
                break;
            case OP_CLEAR:
                tape[dp] = 0;
                break;
            case OP_MUL: {
                uint8_t v = tape[dp];
                if (v) {
                    uint32_t tp = (dp + op.arg1) & (TAPE_SIZE - 1);
                    tape[tp] = (uint8_t)(tape[tp] + (uint8_t)(v * op.arg2));
                }
                break;
            }
            case OP_SCAN: {
                uint32_t step = 0;
                while (tape[dp] != 0) {
                    dp = (dp + op.arg1) & (TAPE_SIZE - 1);
                    if ((++step & 0xFFFU) == 0 && s_kbd->check_esc()) {
                        s_vga->shell_puts("^C (interrupted)\n");
                        return;
                    }
                }
                break;
            }
            case OP_JZ:
                if (tape[dp] == 0) ip = op.arg1;
                break;
            case OP_JNZ:
                if (tape[dp] != 0) {
                    if ((++jnz_ticks & 0x3FFU) == 0 && s_kbd->check_esc()) {
                        s_vga->shell_puts("^C (interrupted)\n");
                        return;
                    }
                    ip = op.arg1;
                }
                break;
            case OP_OUT:
                if ((++out_ticks & 0x3FU) == 0 && s_kbd->check_esc()) {
                    s_vga->shell_puts("^C (interrupted)\n");
                    return;
                }
                s_vga->shell_putchar((char)tape[dp]);
                break;
            case OP_IN:
                if (!read_input_char(&tape[dp])) return;
                break;
            case OP_END:
            default:
                s_vga->shell_putchar('\n');
                return;
        }
    }
}

static void exec_bf_manual(BfExecCtx *ctx, const char *src) {
    int bal = 0;
    for (const char *q = src; *q; q++) {
        if (*q == '[') bal++;
        else if (*q == ']') {
            if (--bal < 0) { s_vga->shell_puts("error: invalid syntax\n"); return; }
        }
    }
    if (bal != 0) { s_vga->shell_puts("error: invalid syntax\n"); return; }

    uint8_t *tape = ctx->tape;
    s_mem->memset(tape, 0, TAPE_SIZE);
    uint32_t dp = 0, ticks = 0;
    const char *p = src;

    while (*p) {
        if ((++ticks & 0xFFFU) == 0 && s_kbd->check_esc()) {
            s_vga->shell_puts("^C (interrupted)\n");
            return;
        }
        char c = *p++;
        switch (c) {
            case '>': dp = (dp + 1) & (TAPE_SIZE - 1); break;
            case '<': dp = (dp - 1) & (TAPE_SIZE - 1); break;
            case '+': tape[dp]++; break;
            case '-': tape[dp]--; break;
            case '.': s_vga->shell_putchar((char)tape[dp]); break;
            case ',':
                if (!read_input_char(&tape[dp])) return;
                break;
            case '[':
                if (tape[dp] == 0) {
                    int depth = 1;
                    while (depth > 0) {
                        if (*p == 0) { s_vga->shell_puts("error: invalid syntax\n"); return; }
                        if (*p == '[') depth++;
                        else if (*p == ']') depth--;
                        p++;
                    }
                }
                break;
            case ']':
                if (tape[dp] != 0) {
                    p--;
                    int depth = 1;
                    while (depth > 0) {
                        if (p == src) { s_vga->shell_puts("error: invalid syntax\n"); return; }
                        p--;
                        if (*p == ']') depth++;
                        else if (*p == '[') depth--;
                    }
                    p++;
                }
                break;
            default:
                break;
        }
    }
    s_vga->shell_putchar('\n');
}

static void bf_exec_src(const char *src) {
    bool opt = (*s_host->vm_opt_mode != 0);
    BfExecCtx ctx;
    if (!bf_ctx_alloc(&ctx, opt)) {
        s_vga->shell_puts("error: out of memory\n");
        return;
    }
    if (!opt) {
        exec_bf_manual(&ctx, src);
        bf_ctx_free(&ctx);
        return;
    }
    uint32_t op_cnt = 0;
    int rc = bf_compile_opt(&ctx, src, &op_cnt);
    if (rc == 1)      { s_vga->shell_puts("error: invalid syntax\n"); }
    else if (rc == 2) { exec_bf_manual(&ctx, src); }
    else              { exec_bf_opt(&ctx); }
    bf_ctx_free(&ctx);
}

static uint32_t fnv1a_32(const uint8_t *buf, uint32_t len) {
    uint32_t h = 2166136261U;
    for (uint32_t i = 0; i < len; i++) {
        h ^= buf[i];
        h *= 16777619U;
    }
    return h;
}

static bool is_bf_record_buf(const uint8_t *raw, uint32_t raw_sz) {
    if (!raw || raw_sz < 5U || raw[0] < 4U) return false;
    uint32_t p = 0;
    bool has_prev = false;
    uint16_t prev_lnum = 0;
    while (p < raw_sz && raw[p] != 0) {
        uint8_t rlen = raw[p];
        if (rlen < 4U || p + rlen > raw_sz || raw[p + rlen - 1U] != 0) {
            return false;
        }
        uint16_t lnum = s_end->rd16(raw + p + 1U);
        if (has_prev && lnum <= prev_lnum) return false;
        for (uint32_t j = 3U; j + 1U < rlen; j++) {
            uint8_t ch = raw[p + j];
            if (ch < 0x20U || ch > 0x7EU) return false;
        }
        prev_lnum = lnum;
        has_prev = true;
        p += rlen;
    }
    return has_prev;
}

static bool bfc_ir_valid(const BfOp *ir, uint32_t op_cnt) {
    if (!ir || op_cnt < 1U || op_cnt > OPT_IR_MAX_OPS) return false;
    if (ir[op_cnt - 1U].kind != OP_END) return false;
    for (uint32_t i = 0; i < op_cnt; i++) {
        uint8_t k = ir[i].kind;
        if (k > OP_JNZ) return false;
        if ((k == OP_JZ || k == OP_JNZ) && ir[i].arg1 >= op_cnt) return false;
    }
    return true;
}

static void extract_bf_from_buf(const uint8_t *raw, uint32_t raw_sz, uint8_t *dst, uint32_t max_dst) {
    bool is_rec = is_bf_record_buf(raw, raw_sz);
    uint32_t out = 0;
    if (is_rec) {
        uint32_t p = 0;
        while (p < raw_sz && raw[p] != 0) {
            uint8_t rlen = raw[p];
            const char *s = (const char *)(raw + p + 3U);
            while (*s && out + 1U < max_dst) {
                char c = *s++;
                if (is_bf_op(c)) dst[out++] = (uint8_t)c;
            }
            p += rlen;
        }
    } else {
        for (uint32_t i = 0; i < raw_sz && out + 1U < max_dst; i++) {
            char c = (char)raw[i];
            if (is_bf_op(c)) dst[out++] = (uint8_t)c;
        }
    }
    dst[out] = 0;
}

static void bf_show_progress(const char *label, uint32_t cur, uint32_t tot) {
    if (!s_vga || !s_vga->print_at) return;
    if (!label) {
        char clr[81];
        for (int i = 0; i < 80; i++) clr[i] = ' ';
        clr[80] = 0;
        s_vga->print_at(24, 0, clr, 0x07);
        return;
    }
    uint32_t pct = (tot > 0U) ? ((cur * 100U) / tot) : 100U;
    if (pct > 100U) pct = 100U;
    uint32_t fill = (pct * 24U) / 100U;
    char line[81];
    int p = 0;
    line[0] = 0;
    s_mem->sb_char(line, &p, 81, ' ');
    s_mem->sb_append(line, &p, 81, label);
    while (p < 44) s_mem->sb_char(line, &p, 81, ' ');
    s_mem->sb_char(line, &p, 81, '[');
    for (uint32_t i = 0; i < 24U; i++) {
        s_mem->sb_char(line, &p, 81, (i < fill) ? '#' : '-');
    }
    s_mem->sb_append(line, &p, 81, "] ");
    s_mem->sb_u32(line, &p, 81, pct);
    s_mem->sb_char(line, &p, 81, '%');
    while (p < 80) line[p++] = ' ';
    line[80] = 0;
    s_vga->print_at(24, 0, line, 0x30);
}

static void bf_exec_file(const DriveInfo *di, const char *base,
                         const uint8_t *raw, uint32_t raw_sz) {
    uint16_t owner = bf_cur_tid();
    uint8_t *exec_dst = (uint8_t *)s_heap->alloc(EXEC_BUF_SIZE, owner);
    if (!exec_dst) {
        s_vga->shell_puts("error: out of memory\n");
        return;
    }
    bool opt = (*s_host->vm_opt_mode != 0);
    BfExecCtx ctx;
    if (!bf_ctx_alloc(&ctx, opt)) {
        s_heap->free(exec_dst);
        s_vga->shell_puts("error: out of memory\n");
        return;
    }

    bf_show_progress("BF: Loading source...", 1U, 4U);
    uint32_t csum = fnv1a_32(raw, raw_sz);
    extract_bf_from_buf(raw, raw_sz, exec_dst, EXEC_BUF_SIZE);

    if (!opt) {
        bf_show_progress("BF: Ready (Classic)", 4U, 4U);
        bf_show_progress(NULL, 0U, 0U);
        exec_bf_manual(&ctx, (const char *)exec_dst);
        bf_ctx_free(&ctx);
        s_heap->free(exec_dst);
        return;
    }

    bool use_cache = (di && di->fs_type == FS_BFFS && base && base[0] != 0);
    if (use_cache) {
        bf_show_progress("BF: Checking .BFC cache...", 2U, 4U);
        BfcHeader hdr;
        if (s_host->bfc_load(di, base, &hdr, ctx.ir, (uint32_t)(OPT_IR_MAX_OPS * sizeof(BfOp))) &&
            hdr.magic == BFC_MAGIC &&
            hdr.version == BFC_VERSION &&
            hdr.src_size == raw_sz &&
            hdr.src_checksum == csum &&
            bfc_ir_valid(ctx.ir, hdr.op_count)) {
            bf_show_progress("BF: Loaded .BFC cache!", 4U, 4U);
            bf_show_progress(NULL, 0U, 0U);
            exec_bf_opt(&ctx);
            bf_ctx_free(&ctx);
            s_heap->free(exec_dst);
            return;
        }
    }

    bf_show_progress("BF: Optimizing IR...", 2U, 4U);
    uint32_t op_cnt = 0;
    int rc = bf_compile_opt(&ctx, (const char *)exec_dst, &op_cnt);
    if (rc == 1) {
        bf_show_progress(NULL, 0U, 0U);
        s_vga->shell_puts("error: invalid syntax\n");
    } else if (rc == 2) {
        bf_show_progress(NULL, 0U, 0U);
        exec_bf_manual(&ctx, (const char *)exec_dst);
    } else {
        if (use_cache && op_cnt >= 1U && op_cnt <= OPT_IR_MAX_OPS) {
            bf_show_progress("BF: Saving .BFC cache...", 3U, 4U);
            BfcHeader hdr;
            hdr.magic        = BFC_MAGIC;
            hdr.version      = BFC_VERSION;
            hdr.src_size     = raw_sz;
            hdr.src_checksum = csum;
            hdr.op_count     = op_cnt;
            (void)s_host->bfc_save(di, base, &hdr, ctx.ir, op_cnt * (uint32_t)sizeof(BfOp));
        }
        bf_show_progress("BF: Ready (Optimize)", 4U, 4U);
        bf_show_progress(NULL, 0U, 0U);
        exec_bf_opt(&ctx);
    }
    bf_ctx_free(&ctx);
    s_heap->free(exec_dst);
}

/* --- Full-Screen TUI Brainfuck IDE (Phase 6) --- */

#define BF_IDE_INIT_LINES 256
#define BF_IDE_MAX_COLS   74
#define BF_IDE_VIEW_TOP   2
#define BF_IDE_VIEW_ROWS  20
#define BF_IDE_GUTTER_W   5
#define BF_IDE_INIT_IO_SZ 65536U

#define BF_IDE_ATTR_TEXT  0x1F
#define BF_IDE_ATTR_GUT   0x1B
#define BF_IDE_ATTR_GUT_A 0x1E
#define BF_IDE_ATTR_INFO  0x1E

typedef struct {
    char   (*lines)[BF_IDE_MAX_COLS + 1];
    uint8_t *len;
    int      line_cap;
    int      line_cnt;
    int      cur_row;
    int      cur_col;
    int      pref_col;
    int      top_row;
    bool     modified;
    uint16_t owner;
    char     filepath[64];
    char     status[48];
    uint8_t *io_buf;
    uint32_t io_cap;
} BfIde;

static bool bide_ensure_lines(BfIde *ed, int need) {
    if (need <= ed->line_cap) return true;
    int new_cap = ed->line_cap > 0 ? ed->line_cap : BF_IDE_INIT_LINES;
    while (new_cap < need) new_cap *= 2;
    char (*nl)[BF_IDE_MAX_COLS + 1] =
        (char (*)[BF_IDE_MAX_COLS + 1])s_heap->zalloc((uint32_t)new_cap * (BF_IDE_MAX_COLS + 1U), ed->owner);
    uint8_t *nlen = (uint8_t *)s_heap->zalloc((uint32_t)new_cap, ed->owner);
    if (!nl || !nlen) {
        if (nl)   s_heap->free(nl);
        if (nlen) s_heap->free(nlen);
        return false;
    }
    if (ed->lines && ed->line_cap > 0) {
        s_mem->memcpy(nl, ed->lines, (size_t)ed->line_cap * (BF_IDE_MAX_COLS + 1U));
        s_heap->free(ed->lines);
    }
    if (ed->len && ed->line_cap > 0) {
        s_mem->memcpy(nlen, ed->len, (size_t)ed->line_cap);
        s_heap->free(ed->len);
    }
    ed->lines = nl;
    ed->len = nlen;
    ed->line_cap = new_cap;
    return true;
}

static bool bide_ensure_io(BfIde *ed, uint32_t need) {
    if (need <= ed->io_cap) return true;
    uint32_t new_cap = ed->io_cap > 0U ? ed->io_cap : BF_IDE_INIT_IO_SZ;
    while (new_cap < need) new_cap *= 2U;
    uint8_t *nb = (uint8_t *)s_heap->zalloc(new_cap, ed->owner);
    if (!nb) return false;
    if (ed->io_buf) s_heap->free(ed->io_buf);
    ed->io_buf = nb;
    ed->io_cap = new_cap;
    return true;
}

static void bide_free(BfIde *ed) {
    if (ed->lines)  { s_heap->free(ed->lines);  ed->lines = NULL; }
    if (ed->len)    { s_heap->free(ed->len);    ed->len = NULL; }
    if (ed->io_buf) { s_heap->free(ed->io_buf); ed->io_buf = NULL; }
    ed->line_cap = 0;
    ed->io_cap = 0;
}

static void bide_set_status(BfIde *ed, const char *msg) {
    int i = 0;
    if (msg) {
        while (msg[i] && i < (int)sizeof(ed->status) - 1) {
            ed->status[i] = msg[i];
            i++;
        }
    }
    ed->status[i] = 0;
}

static void bide_set_path(BfIde *ed, const char *p) {
    int i = 0;
    if (p) {
        while (p[i] && i < (int)sizeof(ed->filepath) - 1) {
            ed->filepath[i] = s_mem->toupper(p[i]);
            i++;
        }
    }
    ed->filepath[i] = 0;
}

static void bide_clear_doc(BfIde *ed) {
    if (ed->lines && ed->line_cap > 0) {
        s_mem->memset(ed->lines, 0, (size_t)ed->line_cap * (BF_IDE_MAX_COLS + 1U));
    }
    if (ed->len && ed->line_cap > 0) {
        s_mem->memset(ed->len, 0, (size_t)ed->line_cap);
    }
    ed->line_cnt = 1;
    ed->cur_row = 0;
    ed->cur_col = 0;
    ed->pref_col = 0;
    ed->top_row = 0;
    ed->modified = false;
}

static void bide_load_bytes(BfIde *ed, const uint8_t *raw, uint32_t sz) {
    bide_clear_doc(ed);
    if (!raw || sz == 0) return;

    int row = 0;
    if (is_bf_record_buf(raw, sz)) {
        uint32_t p = 0;
        while (p < sz && raw[p] != 0) {
            if (!bide_ensure_lines(ed, row + 1)) break;
            uint8_t rlen = raw[p];
            const char *s = (const char *)(raw + p + 3U);
            int col = 0;
            while (*s) {
                char ch = *s++;
                if (ch >= 0x20 && ch <= 0x7E) {
                    if (col >= BF_IDE_MAX_COLS) {
                        ed->lines[row][col] = 0;
                        ed->len[row] = (uint8_t)col;
                        if (!bide_ensure_lines(ed, row + 2)) break;
                        row++;
                        col = 0;
                    }
                    ed->lines[row][col++] = ch;
                }
            }
            ed->lines[row][col] = 0;
            ed->len[row] = (uint8_t)col;
            row++;
            p += rlen;
        }
        ed->line_cnt = (row > 0) ? row : 1;
        return;
    }

    int col = 0;
    for (uint32_t i = 0; i < sz; i++) {
        uint8_t b = raw[i];
        if (b == '\r') continue;
        if (b == '\n') {
            ed->lines[row][col] = 0;
            ed->len[row] = (uint8_t)col;
            if (!bide_ensure_lines(ed, row + 2)) break;
            row++;
            col = 0;
            continue;
        }
        if (b == '\t') {
            int sp = 4 - (col & 3);
            while (sp-- > 0 && col < BF_IDE_MAX_COLS) ed->lines[row][col++] = ' ';
            continue;
        }
        if (b >= 0x20 && b <= 0x7E) {
            if (col >= BF_IDE_MAX_COLS) {
                ed->lines[row][col] = 0;
                ed->len[row] = (uint8_t)col;
                if (!bide_ensure_lines(ed, row + 2)) break;
                row++;
                col = 0;
            }
            ed->lines[row][col++] = (char)b;
        }
    }
    ed->lines[row][col] = 0;
    ed->len[row] = (uint8_t)col;
    ed->line_cnt = row + 1;
    if (ed->line_cnt > 1 && ed->len[ed->line_cnt - 1] == 0 && sz > 0 && raw[sz - 1] == '\n') {
        ed->line_cnt--;
    }
}

static uint32_t bide_flatten(BfIde *ed) {
    uint32_t need = 1U;
    for (int r = 0; r < ed->line_cnt; r++) need += (uint32_t)ed->len[r] + 1U;
    (void)bide_ensure_io(ed, need);
    uint32_t out = 0;
    for (int r = 0; r < ed->line_cnt; r++) {
        int l = ed->len[r];
        for (int c = 0; c < l && out + 2U < ed->io_cap; c++) {
            ed->io_buf[out++] = (uint8_t)ed->lines[r][c];
        }
        if (r + 1 < ed->line_cnt && out + 2U < ed->io_cap) {
            ed->io_buf[out++] = '\n';
        }
    }
    ed->io_buf[out] = 0;
    return out;
}

static void bide_ensure_visible(BfIde *ed) {
    if (ed->cur_row < ed->top_row) ed->top_row = ed->cur_row;
    if (ed->cur_row >= ed->top_row + BF_IDE_VIEW_ROWS) {
        ed->top_row = ed->cur_row - BF_IDE_VIEW_ROWS + 1;
    }
    if (ed->top_row < 0) ed->top_row = 0;
}

static void bide_draw_row(BfIde *ed, int screen_r, int doc_r) {
    s_vga->fill_rect(screen_r, 0, screen_r, 79, ' ', BF_IDE_ATTR_TEXT);
    if (doc_r >= ed->line_cnt) {
        s_vga->print_at(screen_r, 0, "   ~", BF_IDE_ATTR_GUT);
        return;
    }
    char gbuf[6];
    uint32_t num = (uint32_t)(doc_r + 1);
    gbuf[0] = (num >= 1000U) ? (char)('0' + (num / 1000U) % 10U) : ' ';
    gbuf[1] = (num >= 100U)  ? (char)('0' + (num / 100U) % 10U)  : ' ';
    gbuf[2] = (num >= 10U)   ? (char)('0' + (num / 10U) % 10U)   : ' ';
    gbuf[3] = (char)('0' + (num % 10U));
    gbuf[4] = (char)0xB3;
    gbuf[5] = 0;
    s_vga->print_at(screen_r, 0, gbuf, (doc_r == ed->cur_row) ? BF_IDE_ATTR_GUT_A : BF_IDE_ATTR_GUT);
    s_vga->print_at(screen_r, BF_IDE_GUTTER_W, ed->lines[doc_r], BF_IDE_ATTR_TEXT);
}

static void bide_draw_info_bar(BfIde *ed) {
    s_vga->fill_rect(22, 0, 22, 79, (char)0xC4, SM_TEXT);
    s_vga->fill_rect(23, 0, 23, 79, ' ', SM_TEXT);

    char info[80];
    int pos = 0;
    info[0] = 0;
    s_mem->sb_append(info, &pos, (int)sizeof(info), " ");
    s_mem->sb_append(info, &pos, (int)sizeof(info), ed->filepath[0] ? ed->filepath : "[Untitled.BF]");
    if (ed->modified) s_mem->sb_append(info, &pos, (int)sizeof(info), "*");
    s_mem->sb_append(info, &pos, (int)sizeof(info), (*s_host->vm_opt_mode) ? " [OPT]" : " [CLS]");
    s_mem->sb_append(info, &pos, (int)sizeof(info), " | Ln ");
    s_mem->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)(ed->cur_row + 1));
    s_mem->sb_char(info, &pos, (int)sizeof(info), '/');
    s_mem->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)ed->line_cnt);
    s_mem->sb_append(info, &pos, (int)sizeof(info), " Col ");
    s_mem->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)(ed->cur_col + 1));
    if (ed->status[0]) {
        s_mem->sb_append(info, &pos, (int)sizeof(info), " | ");
        s_mem->sb_append(info, &pos, (int)sizeof(info), ed->status);
    }
    s_vga->print_at(23, 0, info, BF_IDE_ATTR_INFO);
}

static void bide_redraw_all(BfIde *ed) {
    s_tui->draw_base("BF64 Atlas - Brainfuck IDE",
                     "F5=Run F2=Save F6=SaveAs F3=Open F4=New F1=Engine ESC=Exit");
    for (int i = 0; i < BF_IDE_VIEW_ROWS; i++) {
        bide_draw_row(ed, BF_IDE_VIEW_TOP + i, ed->top_row + i);
    }
    bide_draw_info_bar(ed);
    s_vga->cursor_enable(true);
    s_vga->cursor_set(BF_IDE_VIEW_TOP + (ed->cur_row - ed->top_row), BF_IDE_GUTTER_W + ed->cur_col);
}

static bool bide_prompt_filename(const char *title, const char *prompt, char out_path[64]) {
    s_tui->draw_dialog(title);
    s_tui->clear_dialog();
    s_vga->print_center(9, prompt, SM_HDR);
    s_vga->print_center(11, "Example: HELLO.BF or C:PROG.BF", SM_YEL);
    s_tui->draw_status("ENTER=Confirm   ESC=Cancel");

    char buf[64];
    int len = 0;
    if (out_path[0]) {
        while (out_path[len] && len < 42) {
            buf[len] = out_path[len];
            len++;
        }
    }
    buf[len] = 0;

    for (;;) {
        s_vga->fill_rect(13, 18, 13, 62, ' ', 0x70);
        s_vga->print_at(13, 19, buf, 0x70);
        s_vga->cursor_enable(true);
        s_vga->cursor_set(13, 19 + len);

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) {
            s_vga->cursor_enable(false);
            return false;
        } else if (k == KEY_ENTER) {
            if (len == 0) continue;
            buf[len] = 0;
            for (int i = 0; i <= len; i++) out_path[i] = s_mem->toupper(buf[i]);
            s_vga->cursor_enable(false);
            return true;
        } else if (k == KEY_BS) {
            if (len > 0) buf[--len] = 0;
        } else if (k >= 0x21 && k <= 0x7E && len < 42) {
            buf[len++] = (char)k;
            buf[len] = 0;
        }
    }
}

static bool bide_do_save(BfIde *ed, bool prompt_if_empty) {
    if (!s_host->write_file) {
        bide_set_status(ed, "Save unavailable");
        return false;
    }
    char target[64];
    s_mem->memcpy(target, ed->filepath, sizeof(target));
    if (!target[0] || !prompt_if_empty) {
        const char *ttl = prompt_if_empty ? "Save Brainfuck File" : "Save Brainfuck File As";
        const char *prm = prompt_if_empty ? "Enter filename to save:" : "Enter new filename to save as:";
        if (!bide_prompt_filename(ttl, prm, target)) return false;
    }

    uint32_t bytes = bide_flatten(ed);
    int rc = s_host->write_file(target, ed->io_buf, bytes);
    if (rc == 0) {
        bide_set_path(ed, target);
        ed->modified = false;
        bide_set_status(ed, prompt_if_empty ? "Saved" : "Saved As");
        return true;
    }

    s_tui->draw_dialog("Save Failed");
    if (rc == 2) {
        s_tui->notice("Access denied: cannot overwrite protected file.", SM_RED,
                      "Choose a user filename instead.", SM_YEL);
    } else if (rc == 5) {
        s_tui->notice("File is currently in use by a running task.", SM_RED,
                      "Stop the task before overwriting.", SM_YEL);
    } else if (rc == 6 || rc == 3) {
        s_tui->notice("Target drive is read-only / write-protected.", SM_RED,
                      "Save to a writable BFFS drive instead.", SM_YEL);
    } else {
        s_tui->notice("Unable to save file (invalid name or disk full).", SM_RED,
                      "Check drive letter, filename, and free space.", SM_YEL);
    }
    return false;
}

static void bide_do_open(BfIde *ed) {
    if (!s_host->read_file) {
        bide_set_status(ed, "Open unavailable");
        return;
    }
    if (ed->modified) {
        if (!s_tui->confirm_window("BF64 Atlas - Brainfuck IDE", "Open File",
                                   "The current program has unsaved changes.",
                                   "Opening another file will discard unsaved edits.",
                                   "Discard changes and open file? [Y/N]",
                                   "Y=Continue   N/ESC=Cancel")) {
            return;
        }
    }
    char target[64];
    target[0] = 0;
    if (!bide_prompt_filename("Open Brainfuck File", "Enter filename to open:", target)) {
        return;
    }

    bf_show_progress("BF: Reading file from disk...", 1U, 3U);
    uint32_t bytes = 0;
    int rc = s_host->read_file(target, ed->io_buf, ed->io_cap - 1U, &bytes);
    if (rc == 0) {
        bf_show_progress("BF: Parsing editor lines...", 2U, 3U);
        ed->io_buf[bytes] = 0;
        bide_set_path(ed, target);
        bide_load_bytes(ed, ed->io_buf, bytes);
        bf_show_progress("BF: Loaded!", 3U, 3U);
        bide_set_status(ed, "Loaded");
    } else {
        s_tui->draw_dialog("Open Failed");
        if (rc == 2) {
            s_tui->notice("Access denied: protected file cannot be opened.", SM_RED,
                          "Action cancelled.", SM_YEL);
        } else if (rc == 1) {
            s_tui->notice("File not found on target drive.", SM_RED,
                          "Check the filename and try again.", SM_YEL);
        } else {
            s_tui->notice("Unable to read file (invalid path or drive error).", SM_RED,
                          "Press any key to return.", SM_YEL);
        }
    }
}

static void bide_do_run(BfIde *ed) {
    uint32_t len = bide_flatten(ed);
    if (len == 0 || !has_bf_op((const char *)ed->io_buf)) {
        bide_set_status(ed, "No BF ops");
        return;
    }
    s_vga->cursor_enable(true);
    s_host->init_shell();
    s_vga->shell_puts("=== BF64 Brainfuck Output [");
    s_vga->shell_puts((*s_host->vm_opt_mode) ? "Optimize" : "Classic");
    s_vga->shell_puts("] ===\n");
    s_kbd->flush();
    bf_exec_file(NULL, NULL, ed->io_buf, len);
    s_kbd->flush();
    s_vga->shell_puts("\n--- Execution finished. Press any key to return to IDE ---");
    (void)s_kbd->getkey();
    bide_set_status(ed, "Ran OK");
}

static void bf_launch_settings_tui(void) {
    if (!s_tui) return;
    int sel = (*s_host->vm_opt_mode) ? 1 : 0;
    for (;;) {
        s_tui->draw_base("BF64 Atlas - BF.SYS Engine Settings",
                         "UP/DOWN=Select   ENTER/1/2=Save   ESC/BS=Back");
        s_tui->draw_dialog("Brainfuck Interpreter Engine");
        s_vga->print_center(8, "Select Brainfuck execution engine:", SM_HDR);
        s_vga->print_center(9, (*s_host->vm_opt_mode)
            ? "Active: Optimize (3-Pass IR + .BFC Cache)"
            : "Active: Classic (Standard Interpreter)", SM_YEL);
        s_tui->draw_2opt(sel, "[1] Classic  (Standard Interpreter)",
                              "[2] Optimize (3-Pass IR + .BFC Cache)");
        s_vga->print_center(15, sel == 0 ? "Direct 1:1 execution; .BFC caching is off."
                                         : "3-Pass IR engine with automatic .BFC caching.", SM_YEL);

        uint16_t sk = s_kbd->getkey();
        if (sk == KEY_ESC || sk == KEY_BS) break;
        if (sk == KEY_UP)   { sel = 0; continue; }
        if (sk == KEY_DOWN) { sel = 1; continue; }
        if (sk == '1') sel = 0;
        else if (sk == '2') sel = 1;
        else if (sk != KEY_ENTER) continue;

        *s_host->vm_opt_mode = (uint8_t)sel;
        if (s_host->save_os_cfg) s_host->save_os_cfg();
        s_tui->notice("BF.SYS engine setting saved to C:.", SM_GRN,
                      "Press any key to continue.", SM_YEL);
        break;
    }
}

static void bide_insert_char(BfIde *ed, char c) {
    int len = ed->len[ed->cur_row];
    if (len >= BF_IDE_MAX_COLS) return;
    for (int i = len; i >= ed->cur_col; i--) {
        ed->lines[ed->cur_row][i + 1] = ed->lines[ed->cur_row][i];
    }
    ed->lines[ed->cur_row][ed->cur_col] = c;
    ed->len[ed->cur_row] = (uint8_t)(len + 1);
    ed->cur_col++;
    ed->pref_col = ed->cur_col;
    ed->modified = true;
}

static void bide_insert_newline(BfIde *ed) {
    if (!bide_ensure_lines(ed, ed->line_cnt + 1)) {
        bide_set_status(ed, "Out of memory");
        return;
    }
    for (int r = ed->line_cnt; r > ed->cur_row + 1; r--) {
        s_mem->memcpy(ed->lines[r], ed->lines[r - 1], BF_IDE_MAX_COLS + 1U);
        ed->len[r] = ed->len[r - 1];
    }
    ed->line_cnt++;
    int old_len = ed->len[ed->cur_row];
    int tail = old_len - ed->cur_col;
    if (tail > 0) {
        s_mem->memcpy(ed->lines[ed->cur_row + 1], ed->lines[ed->cur_row] + ed->cur_col, (size_t)tail);
    }
    ed->lines[ed->cur_row + 1][tail] = 0;
    ed->len[ed->cur_row + 1] = (uint8_t)tail;
    ed->lines[ed->cur_row][ed->cur_col] = 0;
    ed->len[ed->cur_row] = (uint8_t)ed->cur_col;
    ed->cur_row++;
    ed->cur_col = 0;
    ed->pref_col = 0;
    ed->modified = true;
}

static void bide_backspace(BfIde *ed) {
    if (ed->cur_col > 0) {
        int len = ed->len[ed->cur_row];
        for (int i = ed->cur_col - 1; i < len; i++) {
            ed->lines[ed->cur_row][i] = ed->lines[ed->cur_row][i + 1];
        }
        ed->len[ed->cur_row] = (uint8_t)(len - 1);
        ed->cur_col--;
        ed->pref_col = ed->cur_col;
        ed->modified = true;
    } else if (ed->cur_row > 0) {
        int prev_len = ed->len[ed->cur_row - 1];
        int cur_len  = ed->len[ed->cur_row];
        if (prev_len + cur_len > BF_IDE_MAX_COLS) return;
        if (cur_len > 0) {
            s_mem->memcpy(ed->lines[ed->cur_row - 1] + prev_len, ed->lines[ed->cur_row], (size_t)cur_len);
        }
        ed->lines[ed->cur_row - 1][prev_len + cur_len] = 0;
        ed->len[ed->cur_row - 1] = (uint8_t)(prev_len + cur_len);
        for (int r = ed->cur_row; r + 1 < ed->line_cnt; r++) {
            s_mem->memcpy(ed->lines[r], ed->lines[r + 1], BF_IDE_MAX_COLS + 1U);
            ed->len[r] = ed->len[r + 1];
        }
        ed->line_cnt--;
        ed->cur_row--;
        ed->cur_col = prev_len;
        ed->pref_col = ed->cur_col;
        ed->modified = true;
    }
}

static void bide_delete(BfIde *ed) {
    int len = ed->len[ed->cur_row];
    if (ed->cur_col < len) {
        for (int i = ed->cur_col; i < len; i++) {
            ed->lines[ed->cur_row][i] = ed->lines[ed->cur_row][i + 1];
        }
        ed->len[ed->cur_row] = (uint8_t)(len - 1);
        ed->modified = true;
    } else if (ed->cur_row + 1 < ed->line_cnt) {
        int next_len = ed->len[ed->cur_row + 1];
        if (len + next_len > BF_IDE_MAX_COLS) return;
        if (next_len > 0) {
            s_mem->memcpy(ed->lines[ed->cur_row] + len, ed->lines[ed->cur_row + 1], (size_t)next_len);
        }
        ed->lines[ed->cur_row][len + next_len] = 0;
        ed->len[ed->cur_row] = (uint8_t)(len + next_len);
        for (int r = ed->cur_row + 1; r + 1 < ed->line_cnt; r++) {
            s_mem->memcpy(ed->lines[r], ed->lines[r + 1], BF_IDE_MAX_COLS + 1U);
            ed->len[r] = ed->len[r + 1];
        }
        ed->line_cnt--;
        ed->modified = true;
    }
}

static void bide_delete_line(BfIde *ed) {
    if (ed->line_cnt <= 1) {
        ed->lines[0][0] = 0;
        ed->len[0] = 0;
        ed->cur_col = 0;
        ed->pref_col = 0;
        ed->modified = true;
        return;
    }
    for (int r = ed->cur_row; r + 1 < ed->line_cnt; r++) {
        s_mem->memcpy(ed->lines[r], ed->lines[r + 1], BF_IDE_MAX_COLS + 1U);
        ed->len[r] = ed->len[r + 1];
    }
    ed->line_cnt--;
    if (ed->cur_row >= ed->line_cnt) ed->cur_row = ed->line_cnt - 1;
    if (ed->cur_col > ed->len[ed->cur_row]) ed->cur_col = ed->len[ed->cur_row];
    ed->pref_col = ed->cur_col;
    ed->modified = true;
}

static void bf_run_shell(void) {
    if (!s_tui || !s_heap) {
        s_vga->shell_puts("error: TUI.PAK unavailable\n");
        return;
    }

    BfIde ed;
    s_mem->memset(&ed, 0, sizeof(ed));
    ed.owner = bf_cur_tid();
    if (!bide_ensure_lines(&ed, BF_IDE_INIT_LINES) || !bide_ensure_io(&ed, BF_IDE_INIT_IO_SZ)) {
        bide_free(&ed);
        s_vga->shell_puts("error: out of memory\n");
        return;
    }
    bide_clear_doc(&ed);
    bide_set_status(&ed, "Ready");
    bide_redraw_all(&ed);

    for (;;) {
        uint16_t k = s_kbd->getkey();
        int prev_top = ed.top_row;
        int prev_row = ed.cur_row;
        bool need_full = false;
        bool line_dirty = false;
        ed.status[0] = 0;

        if (k == KEY_ESC || k == 0x11 /* Ctrl+Q */) {
            if (!ed.modified) break;
            if (s_tui->confirm_window("BF64 Atlas - Brainfuck IDE", "Exit Brainfuck IDE",
                                      "The current program has unsaved changes.",
                                      "Press N to return and save with F2 / Ctrl+S.",
                                      "Discard changes and exit? [Y/N]",
                                      "Y=Exit without Saving   N/ESC=Keep Editing")) {
                break;
            }
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F5 || k == 0x12 /* Ctrl+R */) {
            bide_do_run(&ed);
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F2 || k == 0x13 /* Ctrl+S */) {
            (void)bide_do_save(&ed, true);
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F6 || k == 0x01 /* Ctrl+A */) {
            (void)bide_do_save(&ed, false);
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F3 || k == 0x0F /* Ctrl+O */) {
            bide_do_open(&ed);
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F4 || k == 0x0E /* Ctrl+N */) {
            if (!ed.modified || s_tui->confirm_window("BF64 Atlas - Brainfuck IDE", "New Program",
                                                      "Clear all code in the current buffer?",
                                                      "Unsaved changes will be lost.",
                                                      "Start a blank program? [Y/N]",
                                                      "Y=Clear Buffer   N/ESC=Cancel")) {
                bide_clear_doc(&ed);
                ed.filepath[0] = 0;
                bide_set_status(&ed, "New");
            }
            bide_redraw_all(&ed);
            continue;
        } else if (k == KEY_F1 || k == 0x05 /* Ctrl+E */) {
            bf_launch_settings_tui();
            bide_redraw_all(&ed);
            continue;
        } else if (k == 0x0B /* Ctrl+K */) {
            bide_delete_line(&ed);
            need_full = true;
        } else if (k == KEY_LEFT) {
            if (ed.cur_col > 0) ed.cur_col--;
            else if (ed.cur_row > 0) { ed.cur_row--; ed.cur_col = ed.len[ed.cur_row]; }
            ed.pref_col = ed.cur_col;
        } else if (k == KEY_RIGHT) {
            if (ed.cur_col < ed.len[ed.cur_row]) ed.cur_col++;
            else if (ed.cur_row + 1 < ed.line_cnt) { ed.cur_row++; ed.cur_col = 0; }
            ed.pref_col = ed.cur_col;
        } else if (k == KEY_UP) {
            if (ed.cur_row > 0) {
                ed.cur_row--;
                ed.cur_col = (ed.pref_col <= ed.len[ed.cur_row]) ? ed.pref_col : ed.len[ed.cur_row];
            }
        } else if (k == KEY_DOWN) {
            if (ed.cur_row + 1 < ed.line_cnt) {
                ed.cur_row++;
                ed.cur_col = (ed.pref_col <= ed.len[ed.cur_row]) ? ed.pref_col : ed.len[ed.cur_row];
            }
        } else if (k == KEY_HOME) {
            ed.cur_col = 0;
            ed.pref_col = 0;
        } else if (k == KEY_END) {
            ed.cur_col = ed.len[ed.cur_row];
            ed.pref_col = ed.cur_col;
        } else if (k == KEY_PGUP) {
            int nr = ed.cur_row - (BF_IDE_VIEW_ROWS - 2);
            if (nr < 0) nr = 0;
            ed.cur_row = nr;
            ed.cur_col = (ed.pref_col <= ed.len[ed.cur_row]) ? ed.pref_col : ed.len[ed.cur_row];
        } else if (k == KEY_PGDN) {
            int nr = ed.cur_row + (BF_IDE_VIEW_ROWS - 2);
            if (nr >= ed.line_cnt) nr = ed.line_cnt - 1;
            ed.cur_row = nr;
            ed.cur_col = (ed.pref_col <= ed.len[ed.cur_row]) ? ed.pref_col : ed.len[ed.cur_row];
        } else if (k == KEY_ENTER) {
            bide_insert_newline(&ed);
            need_full = true;
        } else if (k == KEY_BS) {
            int old_cnt = ed.line_cnt;
            bide_backspace(&ed);
            if (ed.line_cnt != old_cnt) need_full = true;
            else line_dirty = true;
        } else if (k == KEY_DEL) {
            int old_cnt = ed.line_cnt;
            bide_delete(&ed);
            if (ed.line_cnt != old_cnt) need_full = true;
            else line_dirty = true;
        } else if (k == KEY_TAB) {
            int spaces = 4 - (ed.cur_col & 3);
            while (spaces-- > 0) bide_insert_char(&ed, ' ');
            line_dirty = true;
        } else if (k >= 0x20 && k <= 0x7E) {
            bide_insert_char(&ed, (char)k);
            line_dirty = true;
        }

        bide_ensure_visible(&ed);
        if (need_full || ed.top_row != prev_top) {
            for (int i = 0; i < BF_IDE_VIEW_ROWS; i++) {
                bide_draw_row(&ed, BF_IDE_VIEW_TOP + i, ed.top_row + i);
            }
        } else {
            if (prev_row != ed.cur_row && prev_row >= ed.top_row && prev_row < ed.top_row + BF_IDE_VIEW_ROWS) {
                bide_draw_row(&ed, BF_IDE_VIEW_TOP + (prev_row - ed.top_row), prev_row);
            }
            if (line_dirty || prev_row != ed.cur_row) {
                bide_draw_row(&ed, BF_IDE_VIEW_TOP + (ed.cur_row - ed.top_row), ed.cur_row);
            }
        }
        bide_draw_info_bar(&ed);
        s_vga->cursor_set(BF_IDE_VIEW_TOP + (ed.cur_row - ed.top_row), BF_IDE_GUTTER_W + ed.cur_col);
    }

    bide_free(&ed);
    s_vga->cursor_enable(true);
    s_host->init_shell();
}

static const BfSysApi s_bf_api = {
    SYS1_ABI_VER,
    bf_exec_src,
    bf_exec_file,
    bf_run_shell
};

const BfSysApi *sys_init(const BfHostApi *host) {
    if (!host || !host->pak_reg) return NULL;
    s_host = host;
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd  = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_mem  = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_end  = (const EndianPakApi *)host->pak_reg->get("endian.pak");
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_heap = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_vga || !s_kbd || !s_mem || !s_end || !s_heap) return NULL;

    (void)s_heap->free_by_owner(TID_BF_SYS);
    return &s_bf_api;
}
