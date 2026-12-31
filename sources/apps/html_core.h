#ifndef BF64_HTML_CORE_H
#define BF64_HTML_CORE_H

/* Shared UTF-8 HTML Layout & Mode 12h Renderer Core (HTML.SYS & HELP.SYS) */

/* Layout constants (640x480 Mode 12h) */
#define HTML_TOP_H      24
#define HTML_BOT_H      24
#define HTML_VIEW_Y     HTML_TOP_H
#define HTML_VIEW_H     (VGA12_H - HTML_TOP_H - HTML_BOT_H) /* 432 px */
#define HTML_MARGIN_L   12
#define HTML_MARGIN_R   16
#define HTML_CONTENT_W  (VGA12_W - HTML_MARGIN_L - HTML_MARGIN_R) /* 612 px */

/* VGA 16-color palette indices */
#define COL_BLACK       0U
#define COL_NAVY        1U
#define COL_GREEN       2U
#define COL_TEAL        3U
#define COL_MAROON      4U
#define COL_PURPLE      5U
#define COL_BROWN       6U
#define COL_LGRAY       7U
#define COL_DGRAY       8U
#define COL_BLUE        9U
#define COL_LGREEN      10U
#define COL_CYAN        11U
#define COL_RED         12U
#define COL_MAGENTA     13U
#define COL_YELLOW      14U
#define COL_WHITE       15U

/* Font size IDs */
#define FSZ_SMALL       0U /* 8x8   (h5, h6, small) */
#define FSZ_NORMAL      1U /* 8x16  (p, h4, body) */
#define FSZ_H3          2U /* 12x24 (h3) */
#define FSZ_H2          3U /* 16x32 (h2) */
#define FSZ_H1          4U /* 24x48 (h1) */

/* Span style flags */
#define HST_BOLD        0x01U
#define HST_ITALIC      0x02U
#define HST_UNDERLINE   0x04U
#define HST_CODE        0x08U
#define HST_HR          0x10U
#define HST_QUOTE_BAR   0x20U
#define HST_BOX_BG      0x40U
#define HST_BORDER      0x80U

typedef struct {
    int32_t  x;
    int32_t  y;
    int16_t  w;
    int16_t  h;
    uint32_t cp_off;
    uint16_t cp_len;
    uint8_t  size_id;
    uint8_t  fg;
    uint8_t  bg;      /* 0xFF = transparent */
    uint8_t  style;
    int16_t  link_idx;
} HtmlSpan;

typedef struct {
    char    href[96];
    int32_t y;
} HtmlLink;

typedef struct {
    char    name[48];
    int32_t y;
} HtmlAnchor;

typedef struct {
    uint32_t   *cps;
    uint32_t    cp_cnt;
    uint32_t    cp_cap;
    HtmlSpan   *spans;
    uint32_t    span_cnt;
    uint32_t    span_cap;
    HtmlLink   *links;
    uint32_t    link_cnt;
    uint32_t    link_cap;
    HtmlAnchor *anchors;
    uint32_t    anchor_cnt;
    uint32_t    anchor_cap;
    char        title[80];
    char        path[96];
    int32_t     doc_h;
    uint32_t    src_bytes;
} HtmlDoc;

typedef struct {
    char    path[96];
    int32_t scroll_y;
    int32_t sel_link;
} HtmlHistEnt;

/* Host & PAK APIs */
static const OsHostApi    *s_host;
static const Vga12PakApi  *s_v12;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;
static uint16_t            s_owner_tid;


/* =========================================================================
 * Custom 8x16 Symbol Glyphs (for Unicode chars not in VGA CP437 ROM font)
 * ========================================================================= */

static const uint8_t k_sym_copy[16] = {
    0x00,0x00,0x3C,0x42,0x81,0x9D,0xA1,0xA1,0xA1,0x9D,0x81,0x42,0x3C,0x00,0x00,0x00
}; /* © */
static const uint8_t k_sym_reg[16] = {
    0x00,0x00,0x3C,0x42,0x81,0xBD,0xA5,0xBD,0xA9,0xA5,0x81,0x42,0x3C,0x00,0x00,0x00
}; /* ® */
static const uint8_t k_sym_times[16] = {
    0x00,0x00,0x00,0x00,0x00,0x42,0x24,0x18,0x18,0x24,0x42,0x00,0x00,0x00,0x00,0x00
}; /* × */
static const uint8_t k_sym_mdash[16] = {
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* — */
static const uint8_t k_sym_ndash[16] = {
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x7E,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* – */
static const uint8_t k_sym_ellip[16] = {
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xDB,0xDB,0x00,0x00,0x00
}; /* … */
static const uint8_t k_sym_tm[16] = {
    0x00,0x00,0xEE,0x4A,0x4E,0x4A,0x4A,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* ™ */
static const uint8_t k_sym_check[16] = {
    0x00,0x00,0x00,0x01,0x02,0x04,0x08,0x90,0x50,0x20,0x20,0x00,0x00,0x00,0x00,0x00
}; /* ✓ */
static const uint8_t k_sym_ldquo[16] = {
    0x00,0x00,0x36,0x6C,0x6C,0x6C,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* “ */
static const uint8_t k_sym_rdquo[16] = {
    0x00,0x00,0x6C,0x6C,0x6C,0xD8,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* ” */
static const uint8_t k_sym_lsquo[16] = {
    0x00,0x00,0x18,0x30,0x30,0x30,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* ‘ */
static const uint8_t k_sym_rsquo[16] = {
    0x00,0x00,0x18,0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
}; /* ’ */

static const uint8_t *html_get_glyph16(uint32_t cp, const uint8_t *rom_font) {
    switch (cp) {
        case 0x00A9U: return k_sym_copy;
        case 0x00AEU: return k_sym_reg;
        case 0x00D7U: return k_sym_times;
        case 0x2014U: return k_sym_mdash;
        case 0x2013U: return k_sym_ndash;
        case 0x2026U: return k_sym_ellip;
        case 0x2122U: return k_sym_tm;
        case 0x2713U: return k_sym_check;
        case 0x201CU: return k_sym_ldquo;
        case 0x201DU: return k_sym_rdquo;
        case 0x2018U: return k_sym_lsquo;
        case 0x2019U: return k_sym_rsquo;
        default: break;
    }
    uint8_t ch = '?';
    if (cp >= 0x20U && cp <= 0x7EU) {
        ch = (uint8_t)cp;
    } else {
        switch (cp) {
            case 0x00A0U: ch = ' ';  break; /* nbsp */
            case 0x00A2U: ch = 0x9B; break; /* ¢ */
            case 0x00A3U: ch = 0x9C; break; /* £ */
            case 0x00A5U: ch = 0x9D; break; /* ¥ */
            case 0x00A7U: ch = 0x15; break; /* § */
            case 0x00ABU: ch = 0xAE; break; /* « */
            case 0x00B0U: ch = 0xF8; break; /* ° */
            case 0x00B1U: ch = 0xF1; break; /* ± */
            case 0x00B2U: ch = 0xFD; break; /* ² */
            case 0x00B5U: ch = 0xE6; break; /* µ */
            case 0x00B6U: ch = 0x14; break; /* ¶ */
            case 0x00B7U: ch = 0xFA; break; /* · */
            case 0x00BBU: ch = 0xAF; break; /* » */
            case 0x00BCU: ch = 0xAC; break; /* ¼ */
            case 0x00BDU: ch = 0xAB; break; /* ½ */
            case 0x00F7U: ch = 0xF6; break; /* ÷ */
            case 0x03C0U: ch = 0xE3; break; /* π */
            case 0x2022U: ch = 0x07; break; /* • */
            case 0x2190U: ch = 0x1B; break; /* ← */
            case 0x2191U: ch = 0x18; break; /* ↑ */
            case 0x2192U: ch = 0x1A; break; /* → */
            case 0x2193U: ch = 0x19; break; /* ↓ */
            case 0x221AU: ch = 0xFB; break; /* √ */
            case 0x221EU: ch = 0xEC; break; /* ∞ */
            case 0x2248U: ch = 0xF7; break; /* ≈ */
            case 0x2264U: ch = 0xF3; break; /* ≤ */
            case 0x2265U: ch = 0xF2; break; /* ≥ */
            case 0x2500U: ch = 0xC4; break; /* ─ */
            case 0x2502U: ch = 0xB3; break; /* │ */
            case 0x250CU: ch = 0xDA; break; /* ┌ */
            case 0x2510U: ch = 0xBF; break; /* ┐ */
            case 0x2514U: ch = 0xC0; break; /* └ */
            case 0x2518U: ch = 0xD9; break; /* ┘ */
            case 0x251CU: ch = 0xC3; break; /* ├ */
            case 0x2524U: ch = 0xB4; break; /* ┤ */
            case 0x252CU: ch = 0xC2; break; /* ┬ */
            case 0x2534U: ch = 0xC1; break; /* ┴ */
            case 0x253CU: ch = 0xC5; break; /* ┼ */
            case 0x2588U: ch = 0xDB; break; /* █ */
            case 0x2591U: ch = 0xB0; break; /* ░ */
            case 0x2592U: ch = 0xB1; break; /* ▒ */
            case 0x2593U: ch = 0xB2; break; /* ▓ */
            default:      ch = '?';  break;
        }
    }
    if (!rom_font) return NULL;
    return rom_font + (uint32_t)ch * 32U;
}

static void html_font_metrics(uint8_t size_id, int *out_cw, int *out_ch) {
    switch (size_id) {
        case FSZ_H1:    *out_cw = 24; *out_ch = 48; break;
        case FSZ_H2:    *out_cw = 16; *out_ch = 32; break;
        case FSZ_H3:    *out_cw = 12; *out_ch = 24; break;
        case FSZ_SMALL: *out_cw = 8;  *out_ch = 8;  break;
        default:        *out_cw = 8;  *out_ch = 16; break;
    }
}

static void html_draw_glyph(int x, int y, uint32_t cp, uint8_t size_id,
                            uint8_t fg, uint8_t style, int clip_y0, int clip_y1) {
    const uint8_t *rom = s_v12->font_8x16 ? s_v12->font_8x16() : NULL;
    const uint8_t *g = html_get_glyph16(cp, rom);
    if (!g) return;
    int cw = 8, ch = 16;
    html_font_metrics(size_id, &cw, &ch);
    bool bold   = (style & HST_BOLD) != 0U;
    bool italic = (style & HST_ITALIC) != 0U;

    if (size_id == FSZ_SMALL) {
        for (int r = 0; r < 8; r++) {
            int dy = y + r;
            if (dy < clip_y0 || dy >= clip_y1) continue;
            uint8_t bits = (uint8_t)(g[r * 2] | g[r * 2 + 1]);
            int shear = (italic && r < 4) ? 1 : 0;
            for (int c = 0; c < 8; c++) {
                if (bits & (0x80U >> c)) {
                    s_v12->putpx(x + c + shear, dy, fg);
                    if (bold) s_v12->putpx(x + c + shear + 1, dy, fg);
                }
            }
        }
        return;
    }

    for (int dy_off = 0; dy_off < ch; dy_off++) {
        int dy = y + dy_off;
        if (dy < clip_y0 || dy >= clip_y1) continue;
        int sr = (dy_off * 16) / ch;
        uint8_t bits = g[sr];
        if (!bits) continue;
        int shear = italic ? ((ch - 1 - dy_off) / (ch / 3 + 1)) : 0;
        for (int dx_off = 0; dx_off < cw; dx_off++) {
            int sc = (dx_off * 8) / cw;
            if (bits & (0x80U >> sc)) {
                s_v12->putpx(x + dx_off + shear, dy, fg);
                if (bold) s_v12->putpx(x + dx_off + shear + 1, dy, fg);
            }
        }
    }
}

static void html_draw_ascii_bar(int x, int y, const char *s, uint8_t fg, uint8_t style) {
    while (*s && x < VGA12_W - 8) {
        html_draw_glyph(x, y, (uint32_t)(uint8_t)*s++, FSZ_NORMAL, fg, style, 0, VGA12_H);
        x += 8;
    }
}

/* =========================================================================
 * UTF-8 & HTML Entity Decoding
 * ========================================================================= */

static uint32_t html_decode_utf8(const uint8_t *src, uint32_t len, uint32_t *pos) {
    uint32_t p = *pos;
    if (p >= len) return 0U;
    uint8_t b0 = src[p++];
    if (b0 < 0x80U) { *pos = p; return b0; }
    if ((b0 & 0xE0U) == 0xC0U && p < len) {
        uint8_t b1 = src[p++];
        *pos = p;
        return ((uint32_t)(b0 & 0x1FU) << 6) | (uint32_t)(b1 & 0x3FU);
    }
    if ((b0 & 0xF0U) == 0xE0U && p + 1U < len) {
        uint8_t b1 = src[p++], b2 = src[p++];
        *pos = p;
        return ((uint32_t)(b0 & 0x0FU) << 12) | ((uint32_t)(b1 & 0x3FU) << 6) | (uint32_t)(b2 & 0x3FU);
    }
    if ((b0 & 0xF8U) == 0xF0U && p + 2U < len) {
        uint8_t b1 = src[p++], b2 = src[p++], b3 = src[p++];
        *pos = p;
        return ((uint32_t)(b0 & 0x07U) << 18) | ((uint32_t)(b1 & 0x3FU) << 12) |
               ((uint32_t)(b2 & 0x3FU) << 6) | (uint32_t)(b3 & 0x3FU);
    }
    *pos = p;
    return '?';
}

static uint32_t html_decode_entity(const uint8_t *src, uint32_t len, uint32_t *pos) {
    uint32_t st = *pos; /* points right after '&' */
    char ent[16];
    uint32_t n = 0U;
    uint32_t p = st;
    while (p < len && n < 15U && src[p] != ';' && src[p] != ' ' && src[p] != '<' && src[p] != '&' && src[p] != '\n') {
        ent[n++] = (char)src[p++];
    }
    if (p >= len || src[p] != ';' || n == 0U) return '&';
    ent[n] = 0;
    *pos = p + 1U;

    if (ent[0] == '#') {
        uint32_t v = 0U;
        if (ent[1] == 'x' || ent[1] == 'X') {
            for (uint32_t i = 2U; ent[i]; i++) {
                char c = ent[i];
                uint32_t d = 0U;
                if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
                else if (c >= 'a' && c <= 'f') d = 10U + (uint32_t)(c - 'a');
                else if (c >= 'A' && c <= 'F') d = 10U + (uint32_t)(c - 'A');
                else break;
                v = (v << 4) | d;
            }
        } else {
            for (uint32_t i = 1U; ent[i] >= '0' && ent[i] <= '9'; i++) {
                v = v * 10U + (uint32_t)(ent[i] - '0');
            }
        }
        return v ? v : '?';
    }
    static const struct { const char *name; uint32_t cp; } k_ents[] = {
        { "lt",     '<'     }, { "gt",     '>'     }, { "amp",    '&'     },
        { "quot",   '"'     }, { "apos",   '\''    }, { "nbsp",   0x00A0U },
        { "copy",   0x00A9U }, { "reg",    0x00AEU }, { "trade",  0x2122U },
        { "mdash",  0x2014U }, { "ndash",  0x2013U }, { "bull",   0x2022U },
        { "hellip", 0x2026U }, { "rarr",   0x2192U }, { "larr",   0x2190U },
        { "uarr",   0x2191U }, { "darr",   0x2193U }, { "plusmn", 0x00B1U },
        { "times",  0x00D7U }, { "divide", 0x00F7U }, { "deg",    0x00B0U },
        { "laquo",  0x00ABU }, { "raquo",  0x00BBU }, { "ldquo",  0x201CU },
        { "rdquo",  0x201DU }, { "lsquo",  0x2018U }, { "rsquo",  0x2019U }
    };
    for (uint32_t i = 0; i < (uint32_t)(sizeof(k_ents) / sizeof(k_ents[0])); i++) {
        if (s_ms->strcasecmp(ent, k_ents[i].name) == 0) return k_ents[i].cp;
    }
    return '?';
}

/* =========================================================================
 * Dynamic Document Pool & HTML Layout Engine
 * ========================================================================= */

static void html_doc_free(HtmlDoc *doc) {
    if (!doc) return;
    if (doc->cps)     { s_heap->free(doc->cps);     doc->cps     = NULL; }
    if (doc->spans)   { s_heap->free(doc->spans);   doc->spans   = NULL; }
    if (doc->links)   { s_heap->free(doc->links);   doc->links   = NULL; }
    if (doc->anchors) { s_heap->free(doc->anchors); doc->anchors = NULL; }
    s_ms->memset(doc, 0, sizeof(*doc));
}

static bool doc_push_cp(HtmlDoc *doc, uint32_t cp) {
    if (doc->cp_cnt >= doc->cp_cap) {
        uint32_t ncap = doc->cp_cap ? doc->cp_cap * 2U : 512U;
        uint32_t *nb = (uint32_t *)s_heap->realloc(doc->cps, ncap * (uint32_t)sizeof(uint32_t), s_owner_tid);
        if (!nb) return false;
        doc->cps = nb; doc->cp_cap = ncap;
    }
    doc->cps[doc->cp_cnt++] = cp;
    return true;
}

static bool doc_add_span(HtmlDoc *doc, const HtmlSpan *sp) {
    if (doc->span_cnt >= doc->span_cap) {
        uint32_t ncap = doc->span_cap ? doc->span_cap * 2U : 128U;
        HtmlSpan *nb = (HtmlSpan *)s_heap->realloc(doc->spans, ncap * (uint32_t)sizeof(HtmlSpan), s_owner_tid);
        if (!nb) return false;
        doc->spans = nb; doc->span_cap = ncap;
    }
    doc->spans[doc->span_cnt++] = *sp;
    return true;
}

static int16_t doc_add_link(HtmlDoc *doc, const char *href, int32_t y) {
    if (doc->link_cnt >= doc->link_cap) {
        uint32_t ncap = doc->link_cap ? doc->link_cap * 2U : 16U;
        HtmlLink *nb = (HtmlLink *)s_heap->realloc(doc->links, ncap * (uint32_t)sizeof(HtmlLink), s_owner_tid);
        if (!nb) return -1;
        doc->links = nb; doc->link_cap = ncap;
    }
    int16_t idx = (int16_t)(doc->link_cnt++);
    HtmlLink *lk = &doc->links[idx];
    int i = 0; while (href[i] && i < 95) { lk->href[i] = href[i]; i++; }
    lk->href[i] = 0;
    lk->y = y;
    return idx;
}

static void doc_add_anchor(HtmlDoc *doc, const char *name, int32_t y) {
    if (!name || !name[0]) return;
    if (doc->anchor_cnt >= doc->anchor_cap) {
        uint32_t ncap = doc->anchor_cap ? doc->anchor_cap * 2U : 16U;
        HtmlAnchor *nb = (HtmlAnchor *)s_heap->realloc(doc->anchors, ncap * (uint32_t)sizeof(HtmlAnchor), s_owner_tid);
        if (!nb) return;
        doc->anchors = nb; doc->anchor_cap = ncap;
    }
    HtmlAnchor *an = &doc->anchors[doc->anchor_cnt++];
    int i = 0; while (name[i] && i < 47) { an->name[i] = name[i]; i++; }
    an->name[i] = 0;
    an->y = y;
}

typedef struct {
    HtmlDoc *doc;
    int32_t  x;
    int32_t  y;
    int32_t  line_h;
    int32_t  indent;
    uint8_t  size_id;
    uint8_t  fg;
    uint8_t  bg;
    uint8_t  style;
    int16_t  cur_link;
    bool     in_pre;
    bool     in_title;
    bool     in_skip;
    bool     in_quote;
    bool     in_table;
    bool     in_cell;
    int32_t  table_col;
    int32_t  table_row_y;
    int32_t  table_row_h;
    int32_t  quote_start_y;
    int32_t  pre_start_y;
    uint32_t pre_bg_span;
    int      list_depth;
    bool     list_ordered[8];
    int      list_idx[8];
    bool     at_line_start;
    bool     pending_space;
    int      bold_cnt;
    int      italic_cnt;
    int      under_cnt;
    int      code_cnt;
    int      small_cnt;
    int      title_pos;
} HtmlLay;

static void lay_newline(HtmlLay *L, int32_t extra_gap) {
    if (!L->at_line_start) {
        int cw = 8, ch = 16;
        html_font_metrics(L->size_id, &cw, &ch);
        int32_t lh = (L->line_h > ch) ? L->line_h : ch;
        L->y += lh + 4;
        L->x = HTML_MARGIN_L + L->indent;
        L->line_h = 0;
        L->at_line_start = true;
    }
    L->pending_space = false;
    if (extra_gap > 0) L->y += extra_gap;
}

static void lay_recompute_style(HtmlLay *L) {
    uint8_t st = 0U;
    if (L->bold_cnt > 0)   st |= HST_BOLD;
    if (L->italic_cnt > 0) st |= HST_ITALIC;
    if (L->under_cnt > 0 || L->cur_link >= 0) st |= HST_UNDERLINE;
    if (L->code_cnt > 0 || L->in_pre)         st |= HST_CODE;
    L->style = st;
}

static void lay_emit_word(HtmlLay *L, const uint32_t *wbuf, uint32_t wlen) {
    if (wlen == 0U) return;
    int cw = 8, ch = 16;
    html_font_metrics(L->size_id, &cw, &ch);

    int32_t left_x  = L->in_cell ? (HTML_MARGIN_L + L->indent + L->table_col * 196 + 6) : (HTML_MARGIN_L + L->indent);
    int32_t right_x = L->in_cell ? (left_x + 184) : (HTML_MARGIN_L + HTML_CONTENT_W);

    int32_t sp_w = (L->pending_space && !L->at_line_start) ? cw : 0;
    int32_t word_w = (int32_t)wlen * cw;

    if (!L->at_line_start && L->x + sp_w + word_w > right_x) {
        if (L->in_cell) {
            L->y += ch + 2;
            L->x = left_x;
            L->at_line_start = true;
            sp_w = 0;
        } else {
            lay_newline(L, 0);
            sp_w = 0;
        }
    }
    if (sp_w > 0) L->x += sp_w;
    L->pending_space = false;

    /* Break overlong single word across lines */
    uint32_t off = 0U;
    while (off < wlen) {
        int32_t max_chars = (right_x - L->x) / cw;
        if (max_chars < 1) {
            if (L->in_cell) { L->y += ch + 2; L->x = left_x; }
            else            { lay_newline(L, 0); }
            max_chars = (right_x - L->x) / cw;
            if (max_chars < 1) max_chars = 1;
        }
        uint32_t take = wlen - off;
        if ((int32_t)take > max_chars) take = (uint32_t)max_chars;

        uint32_t cp_off = L->doc->cp_cnt;
        for (uint32_t i = 0; i < take; i++) {
            if (!doc_push_cp(L->doc, wbuf[off + i])) return;
        }
        HtmlSpan sp;
        s_ms->memset(&sp, 0, sizeof(sp));
        sp.x        = L->x;
        sp.y        = L->y;
        sp.w        = (int16_t)((int32_t)take * cw);
        sp.h        = (int16_t)ch;
        sp.cp_off   = cp_off;
        sp.cp_len   = (uint16_t)take;
        sp.size_id  = L->size_id;
        sp.fg       = (L->cur_link >= 0) ? COL_NAVY : L->fg;
        sp.bg       = (L->style & HST_CODE) ? COL_LGRAY : L->bg;
        sp.style    = L->style;
        sp.link_idx = L->cur_link;
        (void)doc_add_span(L->doc, &sp);

        L->x += sp.w;
        if (ch > L->line_h) L->line_h = ch;
        L->at_line_start = false;
        off += take;
        if (off < wlen) {
            if (L->in_cell) { L->y += ch + 2; L->x = left_x; }
            else            { lay_newline(L, 0); }
        }
    }
}

static void lay_emit_ascii_prefix(HtmlLay *L, const char *s) {
    uint32_t tmp[32];
    uint32_t n = 0U;
    while (s[n] && n < 31U) { tmp[n] = (uint32_t)(uint8_t)s[n]; n++; }
    lay_emit_word(L, tmp, n);
}

static void html_extract_attr(const char *attrs, const char *key, char *out, int max_len) {
    out[0] = 0;
    const char *p = attrs;
    size_t klen = s_ms->strlen(key);
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        const char *ks = p;
        while (*p && *p != '=' && *p != ' ' && *p != '\t' && *p != '>') p++;
        size_t kl = (size_t)(p - ks);
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '=') {
            p++;
            while (*p == ' ' || *p == '\t') p++;
            char q = 0;
            if (*p == '"' || *p == '\'') q = *p++;
            const char *vs = p;
            while (*p && (q ? (*p != q) : (*p != ' ' && *p != '\t' && *p != '>'))) p++;
            int vl = (int)(p - vs);
            if (q && *p == q) p++;
            if (kl == klen) {
                bool match = true;
                for (size_t i = 0; i < klen; i++) {
                    if (s_ms->toupper(ks[i]) != s_ms->toupper(key[i])) { match = false; break; }
                }
                if (match) {
                    if (vl >= max_len) vl = max_len - 1;
                    for (int i = 0; i < vl; i++) out[i] = vs[i];
                    out[vl] = 0;
                    return;
                }
            }
        }
    }
}

static void html_handle_tag(HtmlLay *L, const char *tag, bool closing, const char *attrs) {
    if (!closing && attrs[0]) {
        char idv[48];
        html_extract_attr(attrs, "id", idv, (int)sizeof(idv));
        if (!idv[0] && s_ms->strcasecmp(tag, "A") == 0) {
            html_extract_attr(attrs, "name", idv, (int)sizeof(idv));
        }
        if (idv[0]) doc_add_anchor(L->doc, idv, L->y);
    }

    if (s_ms->strcasecmp(tag, "SCRIPT") == 0 || s_ms->strcasecmp(tag, "STYLE") == 0) {
        L->in_skip = !closing; return;
    }
    if (s_ms->strcasecmp(tag, "TITLE") == 0) {
        L->in_title = !closing; return;
    }
    if (L->in_skip) return;

    if (s_ms->strcasecmp(tag, "BR") == 0) {
        if (!closing) {
            if (L->at_line_start) L->y += 16;
            else lay_newline(L, 0);
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "HR") == 0) {
        if (!closing) {
            lay_newline(L, 6);
            HtmlSpan sp; s_ms->memset(&sp, 0, sizeof(sp));
            sp.x = HTML_MARGIN_L + L->indent; sp.y = L->y;
            sp.w = (int16_t)(HTML_CONTENT_W - L->indent); sp.h = 2;
            sp.fg = COL_DGRAY; sp.bg = 0xFF; sp.style = HST_HR; sp.link_idx = -1;
            (void)doc_add_span(L->doc, &sp);
            L->y += 10;
        }
        return;
    }
    if (tag[0] == 'H' && tag[1] >= '1' && tag[1] <= '6' && tag[2] == 0) {
        int lvl = tag[1] - '0';
        if (!closing) {
            lay_newline(L, (lvl <= 2) ? 10 : 6);
            if (lvl == 1)      { L->size_id = FSZ_H1;    L->fg = COL_NAVY;  L->bold_cnt++; }
            else if (lvl == 2) { L->size_id = FSZ_H2;    L->fg = COL_NAVY;  L->bold_cnt++; }
            else if (lvl == 3) { L->size_id = FSZ_H3;    L->fg = COL_TEAL;  L->bold_cnt++; }
            else if (lvl == 4) { L->size_id = FSZ_NORMAL; L->fg = COL_BLACK; L->bold_cnt++; }
            else if (lvl == 5) { L->size_id = FSZ_SMALL; L->fg = COL_BLACK; L->bold_cnt++; }
            else               { L->size_id = FSZ_SMALL; L->fg = COL_DGRAY; }
            lay_recompute_style(L);
        } else {
            lay_newline(L, (lvl <= 2) ? 6 : 4);
            if (lvl <= 5 && L->bold_cnt > 0) L->bold_cnt--;
            L->size_id = (L->small_cnt > 0) ? FSZ_SMALL : FSZ_NORMAL;
            L->fg = COL_BLACK;
            lay_recompute_style(L);
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "P") == 0 || s_ms->strcasecmp(tag, "DIV") == 0) {
        lay_newline(L, closing ? 6 : 4);
        return;
    }
    if (s_ms->strcasecmp(tag, "B") == 0 || s_ms->strcasecmp(tag, "STRONG") == 0) {
        if (!closing) L->bold_cnt++; else if (L->bold_cnt > 0) L->bold_cnt--;
        lay_recompute_style(L); return;
    }
    if (s_ms->strcasecmp(tag, "I") == 0 || s_ms->strcasecmp(tag, "EM") == 0) {
        if (!closing) L->italic_cnt++; else if (L->italic_cnt > 0) L->italic_cnt--;
        lay_recompute_style(L); return;
    }
    if (s_ms->strcasecmp(tag, "U") == 0) {
        if (!closing) L->under_cnt++; else if (L->under_cnt > 0) L->under_cnt--;
        lay_recompute_style(L); return;
    }
    if (s_ms->strcasecmp(tag, "SMALL") == 0) {
        if (!closing) { L->small_cnt++; L->size_id = FSZ_SMALL; }
        else { if (L->small_cnt > 0) L->small_cnt--; if (L->small_cnt == 0) L->size_id = FSZ_NORMAL; }
        return;
    }
    if (s_ms->strcasecmp(tag, "CODE") == 0) {
        if (!closing) L->code_cnt++; else if (L->code_cnt > 0) L->code_cnt--;
        lay_recompute_style(L); return;
    }
    if (s_ms->strcasecmp(tag, "PRE") == 0) {
        if (!closing) {
            lay_newline(L, 4);
            L->in_pre = true;
            L->pre_start_y = L->y;
            L->indent += 8;
            L->x = HTML_MARGIN_L + L->indent;
            HtmlSpan bg; s_ms->memset(&bg, 0, sizeof(bg));
            bg.x = HTML_MARGIN_L + L->indent - 6; bg.y = L->y - 2;
            bg.w = (int16_t)(HTML_CONTENT_W - L->indent + 6); bg.h = 20;
            bg.fg = COL_DGRAY; bg.bg = COL_LGRAY; bg.style = HST_BOX_BG | HST_BORDER; bg.link_idx = -1;
            L->pre_bg_span = L->doc->span_cnt;
            (void)doc_add_span(L->doc, &bg);
            L->y += 4;
            lay_recompute_style(L);
        } else {
            lay_newline(L, 4);
            if (L->pre_bg_span < L->doc->span_cnt) {
                L->doc->spans[L->pre_bg_span].h = (int16_t)(L->y - L->pre_start_y + 2);
            }
            L->in_pre = false;
            if (L->indent >= 8) L->indent -= 8;
            L->x = HTML_MARGIN_L + L->indent;
            L->y += 4;
            lay_recompute_style(L);
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "BLOCKQUOTE") == 0) {
        if (!closing) {
            lay_newline(L, 4);
            L->in_quote = true;
            L->quote_start_y = L->y;
            L->indent += 18;
            L->x = HTML_MARGIN_L + L->indent;
            L->fg = COL_DGRAY;
        } else {
            lay_newline(L, 2);
            HtmlSpan bar; s_ms->memset(&bar, 0, sizeof(bar));
            bar.x = HTML_MARGIN_L + L->indent - 12; bar.y = L->quote_start_y;
            bar.w = 4; bar.h = (int16_t)(L->y - L->quote_start_y);
            bar.fg = COL_TEAL; bar.bg = 0xFF; bar.style = HST_QUOTE_BAR; bar.link_idx = -1;
            (void)doc_add_span(L->doc, &bar);
            L->in_quote = false;
            if (L->indent >= 18) L->indent -= 18;
            L->x = HTML_MARGIN_L + L->indent;
            L->fg = COL_BLACK;
            L->y += 4;
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "UL") == 0 || s_ms->strcasecmp(tag, "OL") == 0) {
        if (!closing) {
            lay_newline(L, 4);
            if (L->list_depth < 8) {
                L->list_ordered[L->list_depth] = (s_ms->strcasecmp(tag, "OL") == 0);
                L->list_idx[L->list_depth] = 0;
                L->list_depth++;
                L->indent += 20;
                L->x = HTML_MARGIN_L + L->indent;
            }
        } else {
            lay_newline(L, 4);
            if (L->list_depth > 0) {
                L->list_depth--;
                if (L->indent >= 20) L->indent -= 20;
                L->x = HTML_MARGIN_L + L->indent;
            }
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "LI") == 0) {
        if (!closing) {
            lay_newline(L, 2);
            if (L->list_depth > 0 && L->list_ordered[L->list_depth - 1]) {
                L->list_idx[L->list_depth - 1]++;
                char num[12]; int np = 0; num[0] = 0;
                s_ms->sb_u32(num, &np, (int)sizeof(num), (uint32_t)L->list_idx[L->list_depth - 1]);
                s_ms->sb_append(num, &np, (int)sizeof(num), ".");
                lay_emit_ascii_prefix(L, num);
                L->pending_space = true;
            } else {
                uint32_t bul = 0x2022U; /* • */
                lay_emit_word(L, &bul, 1U);
                L->pending_space = true;
            }
        } else {
            lay_newline(L, 0);
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "A") == 0) {
        if (!closing) {
            char href[96];
            html_extract_attr(attrs, "href", href, (int)sizeof(href));
            if (href[0]) L->cur_link = doc_add_link(L->doc, href, L->y);
        } else {
            L->cur_link = -1;
        }
        lay_recompute_style(L);
        return;
    }
    if (s_ms->strcasecmp(tag, "TABLE") == 0) {
        lay_newline(L, 4);
        L->in_table = !closing;
        L->in_cell  = false;
        return;
    }
    if (s_ms->strcasecmp(tag, "TR") == 0) {
        if (!closing) {
            lay_newline(L, 0);
            L->table_col   = 0;
            L->table_row_y = L->y;
            L->table_row_h = 22;
        } else {
            L->in_cell = false;
            L->y = L->table_row_y + L->table_row_h;
            L->x = HTML_MARGIN_L + L->indent;
            L->at_line_start = true;
        }
        return;
    }
    if (s_ms->strcasecmp(tag, "TH") == 0 || s_ms->strcasecmp(tag, "TD") == 0) {
        bool is_th = (s_ms->strcasecmp(tag, "TH") == 0);
        if (!closing) {
            L->in_cell = true;
            int32_t cx = HTML_MARGIN_L + L->indent + L->table_col * 196;
            L->x = cx + 6;
            L->y = L->table_row_y + 3;
            L->at_line_start = true;
            L->pending_space = false;
            HtmlSpan box; s_ms->memset(&box, 0, sizeof(box));
            box.x = cx; box.y = L->table_row_y; box.w = 196; box.h = 22;
            box.fg = COL_DGRAY; box.bg = is_th ? COL_LGRAY : COL_WHITE;
            box.style = HST_BOX_BG | HST_BORDER; box.link_idx = -1;
            (void)doc_add_span(L->doc, &box);
            if (is_th) { L->bold_cnt++; lay_recompute_style(L); }
        } else {
            if (is_th && L->bold_cnt > 0) { L->bold_cnt--; lay_recompute_style(L); }
            int32_t cell_h = (L->y - L->table_row_y) + 20;
            if (cell_h > L->table_row_h) L->table_row_h = cell_h;
            L->table_col++;
            if (L->table_col > 2) L->table_col = 2;
            L->in_cell = false;
        }
    }
}

static void html_parse_and_layout(const uint8_t *src, uint32_t len, const char *path, HtmlDoc *doc) {
    html_doc_free(doc);
    doc->src_bytes = len;
    int pi = 0; while (path && path[pi] && pi < 95) { doc->path[pi] = path[pi]; pi++; }
    doc->path[pi] = 0;

    /* Strip UTF-8 BOM (EF BB BF) if present */
    uint32_t pos = 0U;
    if (len >= 3U && src[0] == 0xEFU && src[1] == 0xBBU && src[2] == 0xBFU) pos = 3U;

    HtmlLay L;
    s_ms->memset(&L, 0, sizeof(L));
    L.doc           = doc;
    L.x             = HTML_MARGIN_L;
    L.y             = 8;
    L.size_id       = FSZ_NORMAL;
    L.fg            = COL_BLACK;
    L.bg            = 0xFFU;
    L.cur_link      = -1;
    L.at_line_start = true;

    uint32_t wbuf[128];
    uint32_t wlen = 0U;

    while (pos < len) {
        if (src[pos] == '<') {
            if (wlen > 0U) { lay_emit_word(&L, wbuf, wlen); wlen = 0U; }
            /* Skip HTML comments <!-- ... --> */
            if (pos + 3U < len && src[pos + 1U] == '!' && src[pos + 2U] == '-' && src[pos + 3U] == '-') {
                pos += 4U;
                while (pos + 2U < len && !(src[pos] == '-' && src[pos + 1U] == '-' && src[pos + 2U] == '>')) pos++;
                if (pos + 2U < len) pos += 3U;
                continue;
            }
            pos++;
            bool closing = false;
            if (pos < len && src[pos] == '/') { closing = true; pos++; }
            char tag[24]; uint32_t tn = 0U;
            while (pos < len && src[pos] != '>' && src[pos] != ' ' && src[pos] != '\t' &&
                   src[pos] != '\r' && src[pos] != '\n' && src[pos] != '/') {
                if (tn < 23U) tag[tn++] = s_ms->toupper((char)src[pos]);
                pos++;
            }
            tag[tn] = 0;
            char attrs[160]; uint32_t an = 0U;
            while (pos < len && src[pos] != '>') {
                if (an < 159U) attrs[an++] = (char)src[pos];
                pos++;
            }
            attrs[an] = 0;
            if (pos < len && src[pos] == '>') pos++;
            if (tn > 0U && tag[0] != '!') html_handle_tag(&L, tag, closing, attrs);
            continue;
        }

        uint32_t cp = 0U;
        if (src[pos] == '&') {
            pos++;
            cp = html_decode_entity(src, len, &pos);
        } else {
            cp = html_decode_utf8(src, len, &pos);
        }

        if (L.in_skip) continue;
        if (L.in_title) {
            if (cp >= 0x20U && cp <= 0x7EU && L.title_pos < 79) {
                doc->title[L.title_pos++] = (char)cp;
                doc->title[L.title_pos] = 0;
            }
            continue;
        }

        if (L.in_pre) {
            if (cp == '\r') continue;
            if (cp == '\n') {
                if (wlen > 0U) { lay_emit_word(&L, wbuf, wlen); wlen = 0U; }
                if (L.at_line_start) L.y += 16;
                else lay_newline(&L, 0);
            } else {
                if (wlen >= 120U) { lay_emit_word(&L, wbuf, wlen); wlen = 0U; }
                wbuf[wlen++] = cp;
            }
            continue;
        }

        if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n') {
            if (wlen > 0U) { lay_emit_word(&L, wbuf, wlen); wlen = 0U; }
            if (!L.at_line_start) L.pending_space = true;
        } else {
            if (wlen >= 120U) { lay_emit_word(&L, wbuf, wlen); wlen = 0U; }
            wbuf[wlen++] = cp;
        }
    }
    if (wlen > 0U) lay_emit_word(&L, wbuf, wlen);
    lay_newline(&L, 12);
    doc->doc_h = L.y;
}

/* =========================================================================
 * File Reader & Renderer
 * ========================================================================= */

static uint8_t *html_read_file_dyn(const char *path, uint32_t *out_len) {
    if (out_len) *out_len = 0U;
    if (!path || !path[0] || !s_host || !s_host->fs_read_raw_file) return NULL;
    uint32_t cap = 65536U;
    uint8_t *buf = (uint8_t *)s_heap->alloc(cap, s_owner_tid);
    if (!buf) return NULL;
    for (;;) {
        uint32_t got = 0U;
        int rc = s_host->fs_read_raw_file(path, buf, cap - 1U, &got);
        if (rc != BF64_OK) { s_heap->free(buf); return NULL; }
        if (got < cap - 1U || cap >= (8U * 1024U * 1024U)) {
            buf[got] = 0;
            if (out_len) *out_len = got;
            return buf;
        }
        uint32_t ncap = cap * 2U;
        uint8_t *nb = (uint8_t *)s_heap->realloc(buf, ncap, s_owner_tid);
        if (!nb) { buf[got] = 0; if (out_len) *out_len = got; return buf; }
        buf = nb; cap = ncap;
    }
}


static bool html_smooth_step(int32_t *cur, int32_t target, int32_t max_sc, bool has_try_key) {
    if (target < 0) target = 0;
    if (target > max_sc) target = max_sc;
    if (*cur < 0) *cur = 0;
    if (*cur > max_sc) *cur = max_sc;
    if (*cur == target) return false;
    if (!has_try_key) {
        *cur = target;
        return false;
    }
    int32_t diff = target - *cur;
    /* Snap within 1 text row (16 px) to prevent overlapping multi-frame text ghosting */
    if (diff >= -16 && diff <= 16) {
        *cur = target;
        return false;
    }
    int32_t step = diff / 2;
    if (step > 0 && step < 16) step = 16;
    if (step < 0 && step > -16) step = -16;
    if (step > 128) step = 128;
    if (step < -128) step = -128;
    *cur += step;
    return (*cur != target);
}

static void html_render_viewport(const HtmlDoc *doc, int32_t scroll_y, int32_t sel_link) {
    /* Paper background */
    s_v12->fill_rect(0, HTML_VIEW_Y, VGA12_W, HTML_VIEW_H, COL_WHITE);

    /* Render visible spans */
    for (uint32_t i = 0; i < doc->span_cnt; i++) {
        const HtmlSpan *sp = &doc->spans[i];
        int32_t sy = HTML_VIEW_Y + (sp->y - scroll_y);
        if (sy + sp->h < HTML_VIEW_Y || sy >= HTML_VIEW_Y + HTML_VIEW_H) continue;

        if (sp->style & HST_HR) {
            int32_t ry = sy;
            if (ry >= HTML_VIEW_Y && ry < HTML_VIEW_Y + HTML_VIEW_H) {
                s_v12->hline(sp->x, ry, sp->w, sp->fg);
                if (ry + 1 < HTML_VIEW_Y + HTML_VIEW_H) s_v12->hline(sp->x, ry + 1, sp->w, COL_LGRAY);
            }
            continue;
        }
        if (sp->style & HST_QUOTE_BAR) {
            int32_t y0 = (sy < HTML_VIEW_Y) ? HTML_VIEW_Y : sy;
            int32_t y1 = sy + sp->h;
            if (y1 > HTML_VIEW_Y + HTML_VIEW_H) y1 = HTML_VIEW_Y + HTML_VIEW_H;
            if (y1 > y0) s_v12->fill_rect(sp->x, y0, sp->w, y1 - y0, sp->fg);
            continue;
        }
        if (sp->style & HST_BOX_BG) {
            int32_t y0 = (sy < HTML_VIEW_Y) ? HTML_VIEW_Y : sy;
            int32_t y1 = sy + sp->h;
            if (y1 > HTML_VIEW_Y + HTML_VIEW_H) y1 = HTML_VIEW_Y + HTML_VIEW_H;
            if (y1 > y0) {
                s_v12->fill_rect(sp->x, y0, sp->w, y1 - y0, sp->bg);
                if (sp->style & HST_BORDER) {
                    if (sy >= HTML_VIEW_Y && sy < HTML_VIEW_Y + HTML_VIEW_H) s_v12->hline(sp->x, sy, sp->w, sp->fg);
                    if (sy + sp->h - 1 >= HTML_VIEW_Y && sy + sp->h - 1 < HTML_VIEW_Y + HTML_VIEW_H) {
                        s_v12->hline(sp->x, sy + sp->h - 1, sp->w, sp->fg);
                    }
                    s_v12->fill_rect(sp->x, y0, 1, y1 - y0, sp->fg);
                    s_v12->fill_rect(sp->x + sp->w - 1, y0, 1, y1 - y0, sp->fg);
                }
            }
            continue;
        }

        bool is_sel = (sp->link_idx >= 0 && sp->link_idx == sel_link);
        uint8_t bg = is_sel ? COL_YELLOW : sp->bg;
        if (bg != 0xFFU) {
            int32_t y0 = (sy < HTML_VIEW_Y) ? HTML_VIEW_Y : sy;
            int32_t y1 = sy + sp->h;
            if (y1 > HTML_VIEW_Y + HTML_VIEW_H) y1 = HTML_VIEW_Y + HTML_VIEW_H;
            if (y1 > y0) s_v12->fill_rect(sp->x, y0, sp->w, y1 - y0, bg);
        }

        int cw = 8, ch = 16;
        html_font_metrics(sp->size_id, &cw, &ch);
        int32_t gx = sp->x;
        for (uint16_t k = 0; k < sp->cp_len; k++) {
            uint32_t cp = doc->cps[sp->cp_off + k];
            html_draw_glyph(gx, sy, cp, sp->size_id, sp->fg, sp->style, HTML_VIEW_Y, HTML_VIEW_Y + HTML_VIEW_H);
            gx += cw;
        }
        if (sp->style & HST_UNDERLINE) {
            int32_t uy = sy + ch - 1;
            if (uy >= HTML_VIEW_Y && uy < HTML_VIEW_Y + HTML_VIEW_H) {
                s_v12->hline(sp->x, uy, sp->w, sp->fg);
            }
        }
    }

    int32_t max_sc = (doc->doc_h > HTML_VIEW_H) ? (doc->doc_h - HTML_VIEW_H) : 0;

    /* Subtle top & bottom scroll-depth shadows */
    if (scroll_y > 0) {
        s_v12->hline(0, HTML_VIEW_Y, VGA12_W - 10, COL_DGRAY);
        s_v12->hline(0, HTML_VIEW_Y + 1, VGA12_W - 10, COL_LGRAY);
    }
    if (scroll_y < max_sc) {
        s_v12->hline(0, HTML_VIEW_Y + HTML_VIEW_H - 1, VGA12_W - 10, COL_LGRAY);
    }

    /* Right scrollbar (10 px wide, shown cleanly when document is scrollable) */
    if (max_sc > 0) {
        int sb_x = VGA12_W - 10;
        s_v12->fill_rect(sb_x, HTML_VIEW_Y, 10, HTML_VIEW_H, COL_LGRAY);
        s_v12->fill_rect(sb_x, HTML_VIEW_Y, 1, HTML_VIEW_H, COL_DGRAY);

        int32_t track_h = HTML_VIEW_H - 4;
        int32_t thumb_h = (track_h * HTML_VIEW_H) / doc->doc_h;
        if (thumb_h < 24) thumb_h = 24;
        if (thumb_h > track_h) thumb_h = track_h;
        int32_t thumb_y = HTML_VIEW_Y + 2 + (scroll_y * (track_h - thumb_h)) / max_sc;

        /* Beveled scrollbar thumb */
        s_v12->fill_rect(sb_x + 2, thumb_y, 7, thumb_h, COL_NAVY);
        s_v12->hline(sb_x + 2, thumb_y, 7, COL_TEAL);
        s_v12->fill_rect(sb_x + 2, thumb_y, 1, thumb_h, COL_TEAL);
        s_v12->hline(sb_x + 2, thumb_y + thumb_h - 1, 7, COL_BLACK);
        s_v12->fill_rect(sb_x + 8, thumb_y, 1, thumb_h, COL_BLACK);

        /* Center grip ticks for visual polish */
        if (thumb_h >= 28) {
            int mid = thumb_y + thumb_h / 2;
            s_v12->hline(sb_x + 4, mid - 3, 3, COL_LGRAY);
            s_v12->hline(sb_x + 4, mid,     3, COL_LGRAY);
            s_v12->hline(sb_x + 4, mid + 3, 3, COL_LGRAY);
        }
    }
}

static int32_t html_hit_test_link(const HtmlDoc *doc, int32_t scroll_y, int mx, int my) {
    if (!doc || my < HTML_VIEW_Y || my >= VGA12_H - HTML_BOT_H) return -1;
    if (mx < 0 || mx >= VGA12_W - 12) return -1;
    int32_t doc_y = (my - HTML_VIEW_Y) + scroll_y;
    for (uint32_t i = 0U; i < doc->span_cnt; i++) {
        const HtmlSpan *sp = &doc->spans[i];
        if (sp->link_idx < 0) continue;
        if (mx >= sp->x && mx < sp->x + (int32_t)sp->w &&
            doc_y >= sp->y && doc_y < sp->y + (int32_t)sp->h) {
            return (int32_t)sp->link_idx;
        }
    }
    return -1;
}

#endif /* BF64_HTML_CORE_H */
