/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: Math Utilities, Dynamic Loader & Lexer
 * ========================================================================= */

static uint32_t bas_fnv1a(const uint8_t *data, uint32_t len) {
    uint32_t h = 2166136261U;
    for (uint32_t i = 0; i < len; i++) {
        h ^= (uint32_t)data[i];
        h *= 16777619U;
    }
    return h;
}

static bool bas_is_alpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static bool bas_is_digit(char c) {
    return (c >= '0' && c <= '9');
}

static bool bas_is_alnum(char c) {
    return bas_is_alpha(c) || bas_is_digit(c);
}

static void bas_i32_to_str(int32_t v, char *out) {
    int p = 0;
    uint32_t uv;
    if (v < 0) {
        out[p++] = '-';
        uv = (uint32_t)(-(v + 1)) + 1U;
    } else {
        uv = (uint32_t)v;
    }
    s_ms->u32_to_str(uv, out + p);
}

static void bas_num_to_str(double v, char *out) {
    int32_t iv = (int32_t)v;
    double diff = v - (double)iv;
    if (diff < 0.0) diff = -diff;
    if (diff < 0.00005 && v > -2147483640.0 && v < 2147483640.0) {
        bas_i32_to_str(iv, out);
        return;
    }
    int p = 0;
    if (v < 0.0) { out[p++] = '-'; v = -v; }
    uint32_t whole = (uint32_t)v;
    uint32_t frac  = (uint32_t)((v - (double)whole) * 10000.0 + 0.5);
    if (frac >= 10000U) { whole++; frac = 0U; }
    s_ms->u32_to_str(whole, out + p);
    while (out[p]) p++;
    if (frac > 0U) {
        out[p++] = '.';
        out[p++] = (char)('0' + (frac / 1000U) % 10U);
        out[p++] = (char)('0' + (frac / 100U) % 10U);
        out[p++] = (char)('0' + (frac / 10U) % 10U);
        out[p++] = (char)('0' + frac % 10U);
        while (p > 0 && out[p - 1] == '0') p--;
    }
    out[p] = 0;
}

static int32_t bas_str_to_i32(const char *s) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    int32_t val = 0;
    while (bas_is_digit(*s)) { val = val * 10 + (*s - '0'); s++; }
    return neg ? -val : val;
}

static double bas_pow(double base, double expv);

static double bas_str_to_num(const char *s) {
    if (!s) return 0.0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '&' && s[1]) {
        char bc = s_ms->toupper(s[1]);
        if (bc == 'H' || bc == 'O' || bc == 'B') {
            s += 2;
            uint32_t v = 0U;
            while (*s) {
                char ch = *s;
                int d = -1;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'A' && ch <= 'F') d = 10 + (ch - 'A');
                else if (ch >= 'a' && ch <= 'f') d = 10 + (ch - 'a');
                if (bc == 'H' && d >= 0 && d < 16) v = (v << 4) | (uint32_t)d;
                else if (bc == 'O' && d >= 0 && d < 8) v = (v << 3) | (uint32_t)d;
                else if (bc == 'B' && d >= 0 && d < 2) v = (v << 1) | (uint32_t)d;
                else break;
                s++;
            }
            return (double)v;
        }
    }
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    double val = 0.0;
    while (bas_is_digit(*s)) { val = val * 10.0 + (double)(*s - '0'); s++; }
    if (*s == '.') {
        s++;
        double frac = 0.1;
        while (bas_is_digit(*s)) { val += (double)(*s - '0') * frac; frac *= 0.1; s++; }
    }
    if (*s == 'E' || *s == 'e' || *s == 'D' || *s == 'd') {
        const char *save = s++;
        bool eneg = false;
        if (*s == '+' || *s == '-') { eneg = (*s++ == '-'); }
        if (bas_is_digit(*s)) {
            int ev = 0;
            while (bas_is_digit(*s)) ev = ev * 10 + (*s++ - '0');
            val *= bas_pow(10.0, eneg ? (double)(-ev) : (double)ev);
        } else {
            (void)save;
        }
    }
    return neg ? -val : val;
}

static double bas_floor_d(double x) {
    int32_t i = (int32_t)x;
    return ((double)i > x) ? (double)(i - 1) : (double)i;
}

static double bas_sin(double x) {
    const double PI  = 3.14159265358979323846;
    const double TAU = 6.28318530717958647692;
    double k = bas_floor_d((x + PI) / TAU);
    x -= k * TAU;
    if (x > PI * 0.5)  x = PI - x;
    if (x < -PI * 0.5) x = -PI - x;
    double x2 = x * x;
    return x * (1.0 - x2 * (1.0 / 6.0 - x2 * (1.0 / 120.0 - x2 * (1.0 / 5040.0 - x2 / 362880.0))));
}

static double bas_cos(double x) {
    return bas_sin(x + 1.57079632679489661923);
}

static double bas_sqr(double x) {
    if (x <= 0.0) return 0.0;
    double g = (x >= 1.0) ? x * 0.5 : 1.0;
    for (int i = 0; i < 16; i++) g = 0.5 * (g + x / g);
    return g;
}

static double bas_exp(double x) {
    const double LN2 = 0.69314718055994530942;
    if (x > 700.0) return 1e300;
    if (x < -700.0) return 0.0;
    int32_t k = (int32_t)bas_floor_d(x / LN2 + 0.5);
    double r = x - (double)k * LN2;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 12; i++) { term *= r / (double)i; sum += term; }
    if (k > 0) { for (int32_t i = 0; i < k; i++) sum *= 2.0; }
    else if (k < 0) { for (int32_t i = 0; i < -k; i++) sum *= 0.5; }
    return sum;
}

static double bas_log(double x) {
    const double LN2 = 0.69314718055994530942;
    if (x <= 0.0) return 0.0;
    int32_t k = 0;
    while (x >= 1.5) { x *= 0.5; k++; }
    while (x < 0.75) { x *= 2.0; k--; }
    double y = (x - 1.0) / (x + 1.0);
    double y2 = y * y;
    double term = y, sum = y;
    for (int i = 3; i <= 19; i += 2) { term *= y2; sum += term / (double)i; }
    return 2.0 * sum + (double)k * LN2;
}

static double bas_pow(double base, double expv) {
    if (expv == 0.0) return 1.0;
    int32_t ie = (int32_t)expv;
    if ((double)ie == expv && ie >= -64 && ie <= 64) {
        double r = 1.0, b = base;
        int32_t n = (ie < 0) ? -ie : ie;
        while (n > 0) {
            if (n & 1) r *= b;
            b *= b;
            n >>= 1;
        }
        return (ie < 0) ? ((r != 0.0) ? (1.0 / r) : 0.0) : r;
    }
    if (base <= 0.0) return 0.0;
    return bas_exp(expv * bas_log(base));
}

static double bas_atn(double x) {
    const double PI_2 = 1.57079632679489661923;
    const double PI_4 = 0.78539816339744830962;
    bool neg = false;
    if (x < 0.0) { neg = true; x = -x; }
    double res = 0.0;
    if (x > 1.0) {
        res = PI_2 - bas_atn(1.0 / x);
    } else if (x > 0.41421356237309505) {
        double t = (x - 1.0) / (x + 1.0);
        double t2 = t * t;
        double term = t, sum = t;
        for (int i = 3; i <= 15; i += 2) { term = -term * t2; sum += term / (double)i; }
        res = PI_4 + sum;
    } else {
        double x2 = x * x;
        double term = x, sum = x;
        for (int i = 3; i <= 15; i += 2) { term = -term * x2; sum += term / (double)i; }
        res = sum;
    }
    return neg ? -res : res;
}

static double bas_atan2(double y, double x) {
    const double PI = 3.14159265358979323846;
    if (x > 0.0) return bas_atn(y / x);
    if (x < 0.0) return (y >= 0.0) ? (bas_atn(y / x) + PI) : (bas_atn(y / x) - PI);
    return (y > 0.0) ? (PI * 0.5) : ((y < 0.0) ? (-PI * 0.5) : 0.0);
}

static void bas_pad_to_80(char line[81], int pos) {
    while (pos < 80) line[pos++] = ' ';
    line[80] = 0;
}

static bool bas_kw_match(const char *p, const char *kw, const char **after) {
    while (*p == ' ' || *p == '\t') p++;
    size_t i = 0;
    while (kw[i]) {
        if (s_ms->toupper(p[i]) != kw[i]) return false;
        i++;
    }
    if (bas_is_alnum(p[i]) || p[i] == '$') return false;
    if (after) *after = p + i;
    return true;
}

static bool bas_id_eq_u(const char *id, const char *kw) {
    if (id[0] == '_') id++;
    return s_ms->strcasecmp(id, kw) == 0;
}

static void bas_make_bsc_path(const char *bas_path, char out[96]) {
    int p = 0, last_dot = -1, last_sep = -1;
    for (int i = 0; bas_path[i] && p < 90; i++) {
        char c = bas_path[i];
        if (c == '\\' || c == '/') last_sep = p;
        if (c == '.') last_dot = p;
        out[p++] = c;
    }
    if (last_dot > last_sep) p = last_dot;
    out[p++] = '.'; out[p++] = 'B'; out[p++] = 'S'; out[p++] = 'C';
    out[p] = 0;
}

/* Dynamically read a file starting at 64 KB and doubling on kheap until EOF */
static uint8_t *bas_read_file_dyn(const char *path, uint32_t *out_len) {
    if (out_len) *out_len = 0U;
    if (!path || !path[0] || !s_host || !s_host->fs_read_raw_file) return NULL;
    uint32_t cap = BAS_VMEM_SIZE;
    uint8_t *buf = (uint8_t *)s_heap->alloc(cap, s_owner_tid);
    if (!buf) return NULL;
    for (;;) {
        uint32_t got = 0U;
        int rc = s_host->fs_read_raw_file(path, buf, cap - 1U, &got);
        if (rc != BF64_OK) { s_heap->free(buf); return NULL; }
        if (got < cap - 1U || cap >= (16U * 1024U * 1024U)) {
            buf[got] = 0;
            if (out_len) *out_len = got;
            return buf;
        }
        uint32_t ncap = cap * 2U;
        uint8_t *nb = (uint8_t *)s_heap->realloc(buf, ncap, s_owner_tid);
        if (!nb) {
            s_heap->free(buf);
            if (out_len) *out_len = 0U;
            return NULL;
        }
        buf = nb;
        cap = ncap;
    }
}

/* =========================================================================
 * QBasic 1.1 Lexer (32-bit unlimited line numbers)
 * ========================================================================= */

typedef enum {
    TOK_EOF = 0,
    TOK_NL,         /* End of physical line */
    TOK_COLON,      /* ':' statement separator */
    TOK_NUM,        /* Numeric literal (double) */
    TOK_STR,        /* String literal */
    TOK_IDENT,      /* Identifier / keyword (UPPERCASE, includes type suffix) */
    TOK_LPAREN, TOK_RPAREN, TOK_COMMA, TOK_SEMI, TOK_HASH, TOK_QMARK, TOK_DOT,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_BSLASH, TOK_CARET,
    TOK_EQ, TOK_NE, TOK_LT, TOK_LE, TOK_GT, TOK_GE,
    TOK_ERR         /* Lexical error (unterminated string or illegal character) */
} BasTokKind;

typedef struct {
    BasTokKind kind;
    uint32_t   line;
    double     num;
    bool       is_str;
    char       text[BAS_MAX_STR_LEN];
} BasTok;

typedef struct {
    const char *src;
    uint32_t    len;
    uint32_t    pos;
    uint32_t    line;
    bool        at_bol;
    bool        has_peek;
    BasTok      peek;
} BasLex;

static void bas_lex_init(BasLex *lx, const char *src, uint32_t len) {
    s_ms->memset(lx, 0, sizeof(*lx));
    lx->src    = src;
    lx->len    = len;
    lx->pos    = 0U;
    lx->line   = 1U;
    lx->at_bol = true;
}

static void bas_lex_read_tok(BasLex *lx, BasTok *t) {
    s_ms->memset(t, 0, sizeof(*t));
    for (;;) {
        while (lx->pos < lx->len && (lx->src[lx->pos] == ' ' || lx->src[lx->pos] == '\t' || lx->src[lx->pos] == '\r')) {
            lx->pos++;
        }
        if (lx->pos >= lx->len) { t->kind = TOK_EOF; t->line = lx->line; return; }
        char c = lx->src[lx->pos];
        if (c == '\n') {
            t->kind = TOK_NL;
            t->line = lx->line;
            lx->pos++;
            lx->line++;
            lx->at_bol = true;
            return;
        }
        if (c == '\'' || (lx->at_bol && c == '$')) {
            /* Single-quote comment or $DYNAMIC/$STATIC metacommand -> skip to EOL */
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n') lx->pos++;
            continue;
        }
        break;
    }

    t->line = lx->line;
    lx->at_bol = false;
    char c = lx->src[lx->pos];

    /* String literal */
    if (c == '"') {
        lx->pos++;
        uint32_t n = 0U;
        while (lx->pos < lx->len && lx->src[lx->pos] != '"' && lx->src[lx->pos] != '\n') {
            if (n < BAS_MAX_STR_LEN - 1U) t->text[n++] = lx->src[lx->pos];
            lx->pos++;
        }
        if (lx->pos < lx->len && lx->src[lx->pos] == '"') {
            lx->pos++;
            t->text[n] = 0;
            t->kind = TOK_STR;
            t->is_str = true;
        } else {
            t->text[0] = '"'; t->text[1] = 0;
            t->kind = TOK_ERR;
        }
        return;
    }

    /* Hex / Octal / Binary literals: &H..., &O..., &B... */
    if (c == '&' && lx->pos + 1U < lx->len) {
        char base_c = s_ms->toupper(lx->src[lx->pos + 1U]);
        if (base_c == 'H' || base_c == 'O' || base_c == 'B') {
            lx->pos += 2U;
            uint32_t v = 0U;
            while (lx->pos < lx->len) {
                char ch = lx->src[lx->pos];
                int d = -1;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'A' && ch <= 'F') d = 10 + (ch - 'A');
                else if (ch >= 'a' && ch <= 'f') d = 10 + (ch - 'a');
                if (base_c == 'H' && d >= 0 && d < 16) v = (v << 4) | (uint32_t)d;
                else if (base_c == 'O' && d >= 0 && d < 8) v = (v << 3) | (uint32_t)d;
                else if (base_c == 'B' && d >= 0 && d < 2) v = (v << 1) | (uint32_t)d;
                else break;
                lx->pos++;
            }
            if (lx->pos < lx->len && (lx->src[lx->pos] == '&' || lx->src[lx->pos] == '%')) lx->pos++;
            t->kind = TOK_NUM;
            t->num = (double)v;
            return;
        }
    }

    /* Numeric literal */
    if (bas_is_digit(c) || (c == '.' && lx->pos + 1U < lx->len && bas_is_digit(lx->src[lx->pos + 1U]))) {
        double v = 0.0;
        while (lx->pos < lx->len && bas_is_digit(lx->src[lx->pos])) {
            v = v * 10.0 + (double)(lx->src[lx->pos++] - '0');
        }
        if (lx->pos < lx->len && lx->src[lx->pos] == '.') {
            lx->pos++;
            double frac = 0.1;
            while (lx->pos < lx->len && bas_is_digit(lx->src[lx->pos])) {
                v += (double)(lx->src[lx->pos++] - '0') * frac;
                frac *= 0.1;
            }
        }
        /* Optional scientific notation: 1.5E-3 / 2D+4 */
        if (lx->pos < lx->len && (lx->src[lx->pos] == 'E' || lx->src[lx->pos] == 'e' ||
                                  lx->src[lx->pos] == 'D' || lx->src[lx->pos] == 'd')) {
            uint32_t save = lx->pos++;
            bool eneg = false;
            if (lx->pos < lx->len && (lx->src[lx->pos] == '+' || lx->src[lx->pos] == '-')) {
                eneg = (lx->src[lx->pos++] == '-');
            }
            if (lx->pos < lx->len && bas_is_digit(lx->src[lx->pos])) {
                int ev = 0;
                while (lx->pos < lx->len && bas_is_digit(lx->src[lx->pos])) ev = ev * 10 + (lx->src[lx->pos++] - '0');
                v *= bas_pow(10.0, eneg ? (double)(-ev) : (double)ev);
            } else {
                lx->pos = save;
            }
        }
        if (lx->pos < lx->len && (lx->src[lx->pos] == '!' || lx->src[lx->pos] == '#' ||
                                  lx->src[lx->pos] == '%' || lx->src[lx->pos] == '&')) {
            lx->pos++;
        }
        t->kind = TOK_NUM;
        t->num = v;
        return;
    }

    /* Identifier or keyword */
    if (bas_is_alpha(c)) {
        uint32_t n = 0U;
        while (lx->pos < lx->len && bas_is_alnum(lx->src[lx->pos])) {
            if (n < 30U) t->text[n++] = s_ms->toupper(lx->src[lx->pos]);
            lx->pos++;
        }
        if (lx->pos < lx->len && lx->src[lx->pos] == '$') {
            if (n < 31U) t->text[n++] = '$';
            t->is_str = true;
            lx->pos++;
        } else if (lx->pos < lx->len && (lx->src[lx->pos] == '!' || lx->src[lx->pos] == '#' ||
                                         lx->src[lx->pos] == '%' || lx->src[lx->pos] == '&')) {
            if (n < 31U) t->text[n++] = lx->src[lx->pos];
            lx->pos++;
        }
        t->text[n] = 0;
        /* REM skips rest of line */
        if (s_ms->strcasecmp(t->text, "REM") == 0) {
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n') lx->pos++;
            bas_lex_read_tok(lx, t);
            return;
        }
        t->kind = TOK_IDENT;
        return;
    }

    /* Punctuation & operators */
    lx->pos++;
    switch (c) {
        case ':':  t->kind = TOK_COLON;  return;
        case '(':  t->kind = TOK_LPAREN; return;
        case ')':  t->kind = TOK_RPAREN; return;
        case ',':  t->kind = TOK_COMMA;  return;
        case ';':  t->kind = TOK_SEMI;   return;
        case '#':  t->kind = TOK_HASH;   return;
        case '?':  t->kind = TOK_QMARK;  return;
        case '.':  t->kind = TOK_DOT;    return;
        case '+':  t->kind = TOK_PLUS;   return;
        case '-':  t->kind = TOK_MINUS;  return;
        case '*':  t->kind = TOK_STAR;   return;
        case '/':  t->kind = TOK_SLASH;  return;
        case '\\': t->kind = TOK_BSLASH; return;
        case '^':  t->kind = TOK_CARET;  return;
        case '=':  t->kind = TOK_EQ;     return;
        case '<':
            if (lx->pos < lx->len && lx->src[lx->pos] == '>') { lx->pos++; t->kind = TOK_NE; }
            else if (lx->pos < lx->len && lx->src[lx->pos] == '=') { lx->pos++; t->kind = TOK_LE; }
            else t->kind = TOK_LT;
            return;
        case '>':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') { lx->pos++; t->kind = TOK_GE; }
            else if (lx->pos < lx->len && lx->src[lx->pos] == '<') { lx->pos++; t->kind = TOK_NE; }
            else t->kind = TOK_GT;
            return;
        default:
            t->text[0] = c; t->text[1] = 0;
            t->kind = TOK_ERR;
            return;
    }
}

static const BasTok *bas_lex_peek(BasLex *lx) {
    if (!lx->has_peek) {
        bas_lex_read_tok(lx, &lx->peek);
        lx->has_peek = true;
    }
    return &lx->peek;
}

static void bas_lex_next(BasLex *lx, BasTok *out) {
    if (lx->has_peek) {
        if (out) *out = lx->peek;
        lx->has_peek = false;
    } else {
        BasTok tmp;
        bas_lex_read_tok(lx, out ? out : &tmp);
    }
}

static bool bas_tok_is_kw(const BasTok *t, const char *kw) {
    return t->kind == TOK_IDENT && s_ms->strcasecmp(t->text, kw) == 0;
}

static bool bas_tok_is_kw_u(const BasTok *t, const char *kw) {
    return t->kind == TOK_IDENT && bas_id_eq_u(t->text, kw);
}
