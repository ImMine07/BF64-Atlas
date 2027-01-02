/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: Bytecode Compiler & .BSC v4 Cache
 * ========================================================================= */

static void bas_prog_free(BasProg *prog) {
    if (!prog) return;
    if (prog->code)       { s_heap->free(prog->code);       prog->code       = NULL; }
    if (prog->num_pool)   { s_heap->free(prog->num_pool);   prog->num_pool   = NULL; }
    if (prog->str_pool)   { s_heap->free(prog->str_pool);   prog->str_pool   = NULL; }
    if (prog->procs)      { s_heap->free(prog->procs);      prog->procs      = NULL; }
    if (prog->data_items) { s_heap->free(prog->data_items); prog->data_items = NULL; }
    if (prog->lines)      { s_heap->free(prog->lines);      prog->lines      = NULL; }
    s_ms->memset(prog, 0, sizeof(*prog));
}

/* --- Dynamic Buffer Emitters --- */

static bool bas_emit_bytes(BasProg *p, const void *src, uint32_t n) {
    if (p->code_len + n > p->code_cap) {
        uint32_t ncap = p->code_cap ? p->code_cap * 2U : 512U;
        while (ncap < p->code_len + n) ncap *= 2U;
        uint8_t *nb = (uint8_t *)s_heap->realloc(p->code, ncap, s_owner_tid);
        if (!nb) return false;
        p->code = nb; p->code_cap = ncap;
    }
    s_ms->memcpy(p->code + p->code_len, src, n);
    p->code_len += n;
    return true;
}

static bool bas_emit_u8(BasProg *p, uint8_t v)   { return bas_emit_bytes(p, &v, 1U); }
static bool bas_emit_u16(BasProg *p, uint16_t v) { return bas_emit_bytes(p, &v, 2U); }
static bool bas_emit_u32(BasProg *p, uint32_t v) { return bas_emit_bytes(p, &v, 4U); }
static bool bas_emit_i32(BasProg *p, int32_t v)  { return bas_emit_bytes(p, &v, 4U); }

static void bas_patch_u32(BasProg *p, uint32_t off, uint32_t v) {
    if (off + 4U <= p->code_len) s_ms->memcpy(p->code + off, &v, 4U);
}

static void bas_patch_i32(BasProg *p, uint32_t off, int32_t v) {
    if (off + 4U <= p->code_len) s_ms->memcpy(p->code + off, &v, 4U);
}

static uint32_t bas_add_str(BasProg *p, const char *s) {
    uint32_t len = (uint32_t)s_ms->strlen(s);
    /* Deduplicate short identifiers/strings in pool (scan up to last 4KB) */
    uint32_t scan = (p->str_len > 4096U) ? (p->str_len - 4096U) : 0U;
    while (scan < p->str_len) {
        const char *cur = p->str_pool + scan;
        uint32_t cl = (uint32_t)s_ms->strlen(cur);
        if (cl == len && s_ms->memcmp(cur, s, len) == 0) return scan;
        scan += cl + 1U;
    }
    if (p->str_len + len + 1U > p->str_cap) {
        uint32_t ncap = p->str_cap ? p->str_cap * 2U : 512U;
        while (ncap < p->str_len + len + 1U) ncap *= 2U;
        char *nb = (char *)s_heap->realloc(p->str_pool, ncap, s_owner_tid);
        if (!nb) return 0U;
        p->str_pool = nb; p->str_cap = ncap;
    }
    uint32_t off = p->str_len;
    if (len > 0U) s_ms->memcpy(p->str_pool + off, s, len);
    p->str_pool[off + len] = 0;
    p->str_len += len + 1U;
    return off;
}

static uint16_t bas_add_num(BasProg *p, double v) {
    for (uint32_t i = 0; i < p->num_cnt; i++) {
        if (p->num_pool[i] == v) return (uint16_t)i;
    }
    if (p->num_cnt >= 65535U) return 0U;
    if (p->num_cnt >= p->num_cap) {
        uint32_t ncap = p->num_cap ? p->num_cap * 2U : 64U;
        if (ncap > 65535U) ncap = 65535U;
        double *nb = (double *)s_heap->realloc(p->num_pool, ncap * (uint32_t)sizeof(double), s_owner_tid);
        if (!nb) return 0U;
        p->num_pool = nb; p->num_cap = ncap;
    }
    uint16_t idx = (uint16_t)p->num_cnt;
    p->num_pool[p->num_cnt++] = v;
    return idx;
}

static bool bas_emit_push_num(BasProg *p, double v) {
    int32_t iv = (int32_t)v;
    if ((double)iv == v && v >= -2147483640.0 && v <= 2147483640.0) {
        return bas_emit_u8(p, OP_PUSH_INT) && bas_emit_i32(p, iv);
    }
    uint16_t idx = bas_add_num(p, v);
    return bas_emit_u8(p, OP_PUSH_NUM) && bas_emit_u16(p, idx);
}

static int32_t bas_prog_find_proc(const BasProg *p, const char *name, bool want_func) {
    for (uint32_t i = 0; i < p->proc_cnt; i++) {
        if (p->procs[i].is_func == want_func && s_ms->strcasecmp(p->procs[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

static int32_t bas_prog_add_proc(BasProg *p, const char *name, bool is_func, bool is_str, bool is_deffn) {
    int32_t ex = bas_prog_find_proc(p, name, is_func);
    if (ex >= 0) return ex;
    if (p->proc_cnt >= p->proc_cap) {
        uint32_t ncap = p->proc_cap ? p->proc_cap * 2U : 16U;
        BasProcMeta *nb = (BasProcMeta *)s_heap->realloc(p->procs, ncap * (uint32_t)sizeof(BasProcMeta), s_owner_tid);
        if (!nb) return -1;
        p->procs = nb; p->proc_cap = ncap;
    }
    int32_t idx = (int32_t)(p->proc_cnt++);
    BasProcMeta *m = &p->procs[idx];
    s_ms->memset(m, 0, sizeof(*m));
    int ni = 0; while (name[ni] && ni < 31) { m->name[ni] = s_ms->toupper(name[ni]); ni++; }
    m->name[ni] = 0;
    m->is_func  = is_func;
    m->is_str   = is_str;
    m->is_deffn = is_deffn;
    return idx;
}

static bool bas_prog_add_line(BasProg *p, uint32_t bc_off, uint32_t src_line, int32_t line_num) {
    if (p->line_cnt >= p->line_cap) {
        uint32_t ncap = p->line_cap ? p->line_cap * 2U : 64U;
        BasLineEntry *nb = (BasLineEntry *)s_heap->realloc(p->lines, ncap * (uint32_t)sizeof(BasLineEntry), s_owner_tid);
        if (!nb) return false;
        p->lines = nb; p->line_cap = ncap;
    }
    BasLineEntry *e = &p->lines[p->line_cnt++];
    e->bc_off   = bc_off;
    e->src_line = src_line;
    e->line_num = line_num;
    return true;
}

static bool bas_prog_add_data(BasProg *p, bool is_str, double fval, const char *sval, uint32_t bc_off) {
    if (p->data_cnt >= p->data_cap) {
        uint32_t ncap = p->data_cap ? p->data_cap * 2U : 32U;
        BasDataItem *nb = (BasDataItem *)s_heap->realloc(p->data_items, ncap * (uint32_t)sizeof(BasDataItem), s_owner_tid);
        if (!nb) return false;
        p->data_items = nb; p->data_cap = ncap;
    }
    BasDataItem *d = &p->data_items[p->data_cnt++];
    s_ms->memset(d, 0, sizeof(*d));
    d->is_str  = is_str ? 1U : 0U;
    d->fval    = fval;
    d->str_off = is_str ? bas_add_str(p, sval ? sval : "") : 0U;
    d->bc_off  = bc_off;
    return true;
}

/* =========================================================================
 * Compiler State (heap-allocated!) & Control-Flow Patching
 * ========================================================================= */

typedef struct {
    char     name[32];
    uint32_t bc_off;
    uint32_t data_idx;
} BasLabelDef;

typedef struct {
    uint32_t patch_off;
    uint8_t  kind;        /* 0=code label/line u32, 1=on_error i32, 2=restore data_idx u32 */
    int32_t  line_num;    /* >=0 if numeric line target */
    char     label[32];
} BasJumpPatch;

typedef struct {
    uint32_t jz_off;      /* pending JZ to next ELSEIF/ELSE/END IF */
    uint32_t end_jmps[64];
    uint32_t end_cnt;
    bool     has_else;
} BasIfCtx;

typedef struct {
    uint32_t top_pc;
    uint32_t cond_jz;     /* 0xFFFFFFFF if none */
    uint32_t exit_jmps[32];
    uint32_t exit_cnt;
    bool     is_while;
} BasLoopCtx;

typedef struct {
    uint32_t prev_fail_jmps[32];
    uint32_t prev_fail_cnt;
    uint32_t end_jmps[64];
    uint32_t end_cnt;
    bool     in_case;
} BasSelCtx;

typedef struct {
    uint32_t init_end_patch; /* patch site for OP_FOR_INIT end_pc */
    char     var_name[32];
} BasForCtx;

typedef struct {
    uint32_t skip_jmp_off;
    bool     is_func;
    char     proc_name[32];
} BasProcCtx;

typedef struct {
    BasLex        lx;
    BasProg      *prog;
    BasLabelDef  *labels;
    uint32_t      label_cnt, label_cap;
    BasJumpPatch *patches;
    uint32_t      patch_cnt, patch_cap;
    BasIfCtx      if_stk[BAS_MAX_NEST];
    uint32_t      if_sp;
    BasLoopCtx    loop_stk[BAS_MAX_NEST];
    uint32_t      loop_sp;
    BasSelCtx     sel_stk[BAS_MAX_NEST];
    uint32_t      sel_sp;
    BasForCtx     for_stk[BAS_MAX_NEST];
    uint32_t      for_sp;
    BasProcCtx    proc_stk[BAS_MAX_NEST];
    uint32_t      proc_sp;
    char          struct_vars[64][32];
    uint32_t      struct_var_cnt;
    bool          failed;
    char          err[80];
} BasComp;

static void bc_err(BasComp *c, const char *msg) {
    if (c->failed) return;
    c->failed = true;
    int p = 0;
    c->err[0] = 0;
    s_ms->sb_append(c->err, &p, (int)sizeof(c->err), "Compile error at line ");
    s_ms->sb_u32(c->err, &p, (int)sizeof(c->err), c->lx.line);
    s_ms->sb_append(c->err, &p, (int)sizeof(c->err), ": ");
    s_ms->sb_append(c->err, &p, (int)sizeof(c->err), msg);
}

static bool bc_is_struct_var(const BasComp *c, const char *name) {
    for (uint32_t i = 0; i < c->struct_var_cnt; i++) {
        if (s_ms->strcasecmp(c->struct_vars[i], name) == 0) return true;
    }
    return false;
}

static void bc_reg_struct_var(BasComp *c, const char *name) {
    if (bc_is_struct_var(c, name) || c->struct_var_cnt >= 64U) return;
    int i = 0; while (name[i] && i < 31) { c->struct_vars[c->struct_var_cnt][i] = s_ms->toupper(name[i]); i++; }
    c->struct_vars[c->struct_var_cnt][i] = 0;
    c->struct_var_cnt++;
}

static bool bc_add_label(BasComp *c, const char *name, uint32_t bc_off) {
    if (c->label_cnt >= c->label_cap) {
        uint32_t ncap = c->label_cap ? c->label_cap * 2U : 32U;
        BasLabelDef *nb = (BasLabelDef *)s_heap->realloc(c->labels, ncap * (uint32_t)sizeof(BasLabelDef), s_owner_tid);
        if (!nb) return false;
        c->labels = nb; c->label_cap = ncap;
    }
    BasLabelDef *ld = &c->labels[c->label_cnt++];
    int i = 0; while (name[i] && i < 31) { ld->name[i] = s_ms->toupper(name[i]); i++; }
    ld->name[i] = 0;
    ld->bc_off   = bc_off;
    ld->data_idx = c->prog->data_cnt;
    return true;
}

static bool bc_add_patch(BasComp *c, uint32_t patch_off, uint8_t kind, int32_t lnum, const char *lbl) {
    if (c->patch_cnt >= c->patch_cap) {
        uint32_t ncap = c->patch_cap ? c->patch_cap * 2U : 32U;
        BasJumpPatch *nb = (BasJumpPatch *)s_heap->realloc(c->patches, ncap * (uint32_t)sizeof(BasJumpPatch), s_owner_tid);
        if (!nb) return false;
        c->patches = nb; c->patch_cap = ncap;
    }
    BasJumpPatch *jp = &c->patches[c->patch_cnt++];
    s_ms->memset(jp, 0, sizeof(*jp));
    jp->patch_off = patch_off;
    jp->kind      = kind;
    jp->line_num  = lnum;
    if (lbl) {
        int i = 0; while (lbl[i] && i < 31) { jp->label[i] = s_ms->toupper(lbl[i]); i++; }
        jp->label[i] = 0;
    }
    return true;
}

static bool bc_at_stmt_end(BasComp *c) {
    BasTokKind k = bas_lex_peek(&c->lx)->kind;
    return k == TOK_EOF || k == TOK_NL || k == TOK_COLON;
}

static void bc_skip_to_eol(BasComp *c) {
    while (bas_lex_peek(&c->lx)->kind != TOK_EOF && bas_lex_peek(&c->lx)->kind != TOK_NL) {
        bas_lex_next(&c->lx, NULL);
    }
}

/* Forward declarations */
static void bc_expr(BasComp *c);
static void bc_stmt(BasComp *c);

/* Built-in function table lookup (compile-time -> 1-byte BasBuiltinId) */
static int bc_find_builtin(const char *id, bool has_paren) {
    if (!has_paren) {
        if (s_ms->strcasecmp(id, "ERR") == 0)      return BI_ERR;
        if (s_ms->strcasecmp(id, "ERL") == 0)      return BI_ERL;
        if (s_ms->strcasecmp(id, "INKEY$") == 0)   return BI_INKEY;
        if (bas_id_eq_u(id, "KEYHIT"))             return BI_KEYHIT;
        if (bas_id_eq_u(id, "WIDTH"))              return BI_WIDTH;
        if (bas_id_eq_u(id, "HEIGHT"))             return BI_HEIGHT;
        if (s_ms->strcasecmp(id, "_PI") == 0)      return BI_PI;
        if (s_ms->strcasecmp(id, "TIMER") == 0)    return BI_TIMER;
        if (s_ms->strcasecmp(id, "TI") == 0)       return BI_TI;
        if (s_ms->strcasecmp(id, "TI$") == 0)      return BI_TI_STR;
        if (s_ms->strcasecmp(id, "RND") == 0)      return BI_RND;
        if (s_ms->strcasecmp(id, "FREEFILE") == 0) return BI_FREEFILE;
        if (s_ms->strcasecmp(id, "CSRLIN") == 0)   return BI_CSRLIN;
        if (s_ms->strcasecmp(id, "DATE$") == 0)    return BI_DATE;
        if (s_ms->strcasecmp(id, "TIME$") == 0)    return BI_TIME;
        if (s_ms->strcasecmp(id, "COMMAND$") == 0) return BI_COMMAND;
        if (bas_id_eq_u(id, "SNDDEV$"))            return BI_SNDDEV;
        if (bas_id_eq_u(id, "SNDTYPE"))            return BI_SNDTYPE;
        if (bas_id_eq_u(id, "SNDVOL"))             return BI_SNDVOL;
        return -1;
    }
    if (s_ms->strcasecmp(id, "SIN") == 0)      return BI_SIN;
    if (s_ms->strcasecmp(id, "COS") == 0)      return BI_COS;
    if (s_ms->strcasecmp(id, "TAN") == 0)      return BI_TAN;
    if (s_ms->strcasecmp(id, "ATN") == 0)      return BI_ATN;
    if (bas_id_eq_u(id, "ATAN2"))              return BI_ATAN2;
    if (bas_id_eq_u(id, "HYPOT"))              return BI_HYPOT;
    if (s_ms->strcasecmp(id, "SQR") == 0)      return BI_SQR;
    if (s_ms->strcasecmp(id, "LOG") == 0)      return BI_LOG;
    if (s_ms->strcasecmp(id, "EXP") == 0)      return BI_EXP;
    if (s_ms->strcasecmp(id, "ABS") == 0)      return BI_ABS;
    if (s_ms->strcasecmp(id, "SGN") == 0)      return BI_SGN;
    if (s_ms->strcasecmp(id, "INT") == 0)      return BI_INT;
    if (s_ms->strcasecmp(id, "FIX") == 0)      return BI_FIX;
    if (s_ms->strcasecmp(id, "CINT") == 0)     return BI_CINT;
    if (s_ms->strcasecmp(id, "CLNG") == 0)     return BI_CLNG;
    if (s_ms->strcasecmp(id, "CSNG") == 0)     return BI_CSNG;
    if (s_ms->strcasecmp(id, "CDBL") == 0)     return BI_CDBL;
    if (bas_id_eq_u(id, "ROUND"))              return BI_ROUND;
    if (bas_id_eq_u(id, "CEIL"))               return BI_CEIL;
    if (bas_id_eq_u(id, "PI"))                 return BI_PI;
    if (bas_id_eq_u(id, "D2R"))                return BI_D2R;
    if (bas_id_eq_u(id, "R2D"))                return BI_R2D;
    if (s_ms->strcasecmp(id, "RND") == 0)      return BI_RND;
    if (s_ms->strcasecmp(id, "PEEK") == 0)     return BI_PEEK;
    if (s_ms->strcasecmp(id, "LEN") == 0)      return BI_LEN;
    if (s_ms->strcasecmp(id, "ASC") == 0)      return BI_ASC;
    if (s_ms->strcasecmp(id, "VAL") == 0)      return BI_VAL;
    if (s_ms->strcasecmp(id, "CHR$") == 0)     return BI_CHR;
    if (s_ms->strcasecmp(id, "STR$") == 0)     return BI_STR;
    if (s_ms->strcasecmp(id, "SPC") == 0)      return BI_SPC;
    if (s_ms->strcasecmp(id, "TAB") == 0)      return BI_TAB;
    if (s_ms->strcasecmp(id, "LEFT$") == 0)    return BI_LEFT;
    if (s_ms->strcasecmp(id, "RIGHT$") == 0)   return BI_RIGHT;
    if (s_ms->strcasecmp(id, "MID$") == 0)     return BI_MID;
    if (s_ms->strcasecmp(id, "INSTR") == 0)    return BI_INSTR;
    if (s_ms->strcasecmp(id, "UCASE$") == 0)   return BI_UCASE;
    if (s_ms->strcasecmp(id, "LCASE$") == 0)   return BI_LCASE;
    if (s_ms->strcasecmp(id, "LTRIM$") == 0)   return BI_LTRIM;
    if (s_ms->strcasecmp(id, "RTRIM$") == 0)   return BI_RTRIM;
    if (s_ms->strcasecmp(id, "SPACE$") == 0)   return BI_SPACE;
    if (s_ms->strcasecmp(id, "STRING$") == 0)  return BI_STRING;
    if (s_ms->strcasecmp(id, "HEX$") == 0)     return BI_HEX;
    if (s_ms->strcasecmp(id, "OCT$") == 0)     return BI_OCT;
    if (s_ms->strcasecmp(id, "BIN$") == 0)     return BI_BIN;
    if (s_ms->strcasecmp(id, "EOF") == 0)      return BI_EOF;
    if (s_ms->strcasecmp(id, "LOF") == 0)      return BI_LOF;
    if (s_ms->strcasecmp(id, "LOC") == 0)      return BI_LOC;
    if (s_ms->strcasecmp(id, "SEEK") == 0)     return BI_SEEK;
    if (s_ms->strcasecmp(id, "POINT") == 0)    return BI_POINT;
    if (bas_id_eq_u(id, "RGB") || bas_id_eq_u(id, "RGB32") || bas_id_eq_u(id, "RGBA")) return BI_RGB32;
    if (bas_id_eq_u(id, "NEWIMAGE"))           return BI_NEWIMAGE;
    if (bas_id_eq_u(id, "KEYDOWN"))            return BI_KEYDOWN;
    if (s_ms->strcasecmp(id, "LBOUND") == 0)   return BI_LBOUND;
    if (s_ms->strcasecmp(id, "UBOUND") == 0)   return BI_UBOUND;
    if (s_ms->strcasecmp(id, "POS") == 0)      return BI_POS;
    if (s_ms->strcasecmp(id, "SCREEN") == 0)   return BI_SCREEN_FN;
    if (s_ms->strcasecmp(id, "INPUT$") == 0)   return BI_INPUT_STR;
    if (s_ms->strcasecmp(id, "INP") == 0)      return BI_INP;
    if (s_ms->strcasecmp(id, "FRE") == 0)      return BI_FRE;
    if (s_ms->strcasecmp(id, "MKI$") == 0)     return BI_MKI;
    if (s_ms->strcasecmp(id, "MKL$") == 0)     return BI_MKL;
    if (s_ms->strcasecmp(id, "MKS$") == 0)     return BI_MKS;
    if (s_ms->strcasecmp(id, "MKD$") == 0)     return BI_MKD;
    if (s_ms->strcasecmp(id, "CVI") == 0)      return BI_CVI;
    if (s_ms->strcasecmp(id, "CVL") == 0)      return BI_CVL;
    if (s_ms->strcasecmp(id, "CVS") == 0)      return BI_CVS;
    if (s_ms->strcasecmp(id, "CVD") == 0)      return BI_CVD;
    if (s_ms->strcasecmp(id, "ENVIRON$") == 0) return BI_ENVIRON;
    if (s_ms->strcasecmp(id, "PMAP") == 0)     return BI_PMAP;
    if (s_ms->strcasecmp(id, "VARPTR") == 0 || s_ms->strcasecmp(id, "VARSEG") == 0 ||
        s_ms->strcasecmp(id, "SADD") == 0)     return BI_VARPTR;
    return -1;
}

/* Parse optional .FIELD suffix after an identifier (e.g. h.hp or p(i).hp) */
static void bc_append_dot_field(BasComp *c, char name[32], bool *is_str) {
    while (bas_lex_peek(&c->lx)->kind == TOK_DOT) {
        bas_lex_next(&c->lx, NULL);
        BasTok ft;
        bas_lex_next(&c->lx, &ft);
        if (ft.kind != TOK_IDENT) break;
        int p = (int)s_ms->strlen(name);
        s_ms->sb_append(name, &p, 32, ".");
        s_ms->sb_append(name, &p, 32, ft.text);
        *is_str = ft.is_str;
    }
}

/* Compile procedure/function call argument list with BYREF scalar & array-alias metadata */
static void bc_emit_proc_call(BasComp *c, int32_t proc_idx, bool is_func, bool has_parens) {
    uint8_t  argc = 0U;
    uint8_t  byref_kind[BAS_MAX_PARAMS];
    uint32_t byref_off[BAS_MAX_PARAMS];
    s_ms->memset(byref_kind, 0, sizeof(byref_kind));
    s_ms->memset(byref_off, 0, sizeof(byref_off));

    for (;;) {
        const BasTok *pk = bas_lex_peek(&c->lx);
        if (has_parens ? (pk->kind == TOK_RPAREN || pk->kind == TOK_EOF || pk->kind == TOK_NL)
                       : bc_at_stmt_end(c)) {
            break;
        }
        if (argc >= BAS_MAX_PARAMS) { bc_err(c, "too many arguments (max 16)"); return; }

        /* Detect array argument `arr()` or bare scalar variable for BYREF */
        uint32_t saved_pos = c->lx.pos;
        uint32_t saved_line = c->lx.line;
        bool     saved_bol = c->lx.at_bol;
        bool     saved_hp = c->lx.has_peek;
        BasTok   saved_pk = c->lx.peek;
        bool     is_bare_var = false;
        bool     is_arr_arg  = false;
        char     vname[32];
        if (pk->kind == TOK_IDENT && bc_find_builtin(pk->text, false) < 0 &&
            bas_prog_find_proc(c->prog, pk->text, true) < 0) {
            BasTok t1;
            bas_lex_next(&c->lx, &t1);
            int p = 0; vname[0] = 0;
            s_ms->sb_append(vname, &p, 32, t1.text);
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) {
                    bas_lex_next(&c->lx, NULL);
                    is_arr_arg = true;
                }
            }
            if (!is_arr_arg) {
                bool dummy_str = t1.is_str;
                bc_append_dot_field(c, vname, &dummy_str);
                const BasTok *nxt = bas_lex_peek(&c->lx);
                if (nxt->kind == TOK_COMMA || nxt->kind == TOK_RPAREN ||
                    nxt->kind == TOK_NL || nxt->kind == TOK_COLON || nxt->kind == TOK_EOF) {
                    is_bare_var = true;
                }
                /* Restore lexer to compile the expression normally */
                c->lx.pos = saved_pos; c->lx.line = saved_line;
                c->lx.at_bol = saved_bol; c->lx.has_peek = saved_hp; c->lx.peek = saved_pk;
            }
        }
        if (is_arr_arg) {
            bas_emit_push_num(c->prog, 0.0);
            byref_kind[argc] = 2U;
            byref_off[argc]  = bas_add_str(c->prog, vname);
        } else {
            bc_expr(c);
            if (is_bare_var) {
                byref_kind[argc] = 1U;
                byref_off[argc]  = bas_add_str(c->prog, vname);
            }
        }
        argc++;
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        else break;
    }
    if (has_parens) {
        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        else { bc_err(c, "missing ')' in call"); return; }
    }

    bas_emit_u8(c->prog, OP_CALL_PROC);
    bas_emit_u16(c->prog, (uint16_t)proc_idx);
    bas_emit_u8(c->prog, argc);
    bas_emit_u8(c->prog, is_func ? 1U : 0U);
    for (uint8_t i = 0; i < argc; i++) {
        bas_emit_u8(c->prog, byref_kind[i]);
        bas_emit_u32(c->prog, byref_off[i]);
    }
}

/* --- Recursive-Descent Expression Compiler (Full QBasic 1.1 Precedence) --- */

static void bc_primary(BasComp *c) {
    if (c->failed) return;
    BasTok t;
    bas_lex_next(&c->lx, &t);

    if (t.kind == TOK_ERR) {
        bc_err(c, (t.text[0] == '"') ? "unterminated string literal" : "illegal character");
        return;
    }
    if (t.kind == TOK_NUM) {
        bas_emit_push_num(c->prog, t.num);
        return;
    }
    if (t.kind == TOK_STR) {
        uint32_t off = bas_add_str(c->prog, t.text);
        bas_emit_u8(c->prog, OP_PUSH_STR);
        bas_emit_u32(c->prog, off);
        return;
    }
    if (t.kind == TOK_LPAREN) {
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        else bc_err(c, "missing ')'");
        return;
    }
    if (t.kind != TOK_IDENT) {
        bc_err(c, "expected expression");
        return;
    }

    char id[32];
    int ip = 0; id[0] = 0;
    s_ms->sb_append(id, &ip, 32, t.text);
    bool is_str = t.is_str;

    /* Zero-arg built-in without parens */
    if (bas_lex_peek(&c->lx)->kind != TOK_LPAREN && bas_lex_peek(&c->lx)->kind != TOK_DOT) {
        int bi = bc_find_builtin(id, false);
        if (bi >= 0) {
            bas_emit_u8(c->prog, OP_BUILTIN);
            bas_emit_u8(c->prog, (uint8_t)bi);
            bas_emit_u8(c->prog, 0U);
            return;
        }
        /* Zero-arg user FUNCTION call without parens */
        int32_t pidx0 = bas_prog_find_proc(c->prog, id, true);
        if (pidx0 >= 0 && c->prog->procs[pidx0].param_cnt == 0U) {
            /* Inside the function body itself, bare FunctionName refers to its return variable! */
            if (c->proc_sp == 0U || s_ms->strcasecmp(c->proc_stk[c->proc_sp - 1U].proc_name, id) != 0) {
                bas_emit_u8(c->prog, OP_CALL_PROC);
                bas_emit_u16(c->prog, (uint16_t)pidx0);
                bas_emit_u8(c->prog, 0U);
                bas_emit_u8(c->prog, 1U);
                return;
            }
        }
    }

    /* Dot field on scalar struct: h.hp */
    if (bas_lex_peek(&c->lx)->kind == TOK_DOT) {
        bc_append_dot_field(c, id, &is_str);
    }

    /* Call or array subscript: id(...) */
    if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
        bas_lex_next(&c->lx, NULL); /* '(' */

        /* LBOUND / UBOUND take an array identifier as first arg! */
        if (s_ms->strcasecmp(id, "LBOUND") == 0 || s_ms->strcasecmp(id, "UBOUND") == 0) {
            bool is_ub = (s_ms->toupper(id[0]) == 'U');
            BasTok an;
            bas_lex_next(&c->lx, &an);
            uint32_t aoff = bas_add_str(c->prog, an.text);
            bas_emit_u8(c->prog, OP_PUSH_STR); bas_emit_u32(c->prog, aoff);
            uint8_t argc = 1U;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
                bc_expr(c);
                argc = 2U;
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            else { bc_err(c, "missing ')'"); return; }
            bas_emit_u8(c->prog, OP_BUILTIN);
            bas_emit_u8(c->prog, (uint8_t)(is_ub ? BI_UBOUND : BI_LBOUND));
            bas_emit_u8(c->prog, argc);
            return;
        }

        /* Built-in function call */
        int bi = bc_find_builtin(id, true);
        if (bi >= 0) {
            uint8_t argc = 0U;
            while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
                   bas_lex_peek(&c->lx)->kind != TOK_EOF &&
                   bas_lex_peek(&c->lx)->kind != TOK_NL && argc < 6U) {
                if (bi == BI_INPUT_STR && bas_lex_peek(&c->lx)->kind == TOK_HASH) {
                    bas_lex_next(&c->lx, NULL);
                }
                bc_expr(c);
                argc++;
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                else break;
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            else { bc_err(c, "missing ')'"); return; }
            bas_emit_u8(c->prog, OP_BUILTIN);
            bas_emit_u8(c->prog, (uint8_t)bi);
            bas_emit_u8(c->prog, argc);
            return;
        }

        /* User FUNCTION or DEF FN call */
        int32_t pidx = bas_prog_find_proc(c->prog, id, true);
        if (pidx >= 0) {
            bc_emit_proc_call(c, pidx, true, true);
            return;
        }

        /* Array element access: arr(i[, j[, k]]) [.field] */
        uint8_t ndims = 0U;
        while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
               bas_lex_peek(&c->lx)->kind != TOK_EOF &&
               bas_lex_peek(&c->lx)->kind != TOK_NL) {
            if (ndims >= 3U) { bc_err(c, "too many array dimensions (max 3)"); return; }
            bc_expr(c);
            ndims++;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        else { bc_err(c, "missing ')'"); return; }
        /* Struct array field access: p(i).hp -> array "P.HP" */
        if (bas_lex_peek(&c->lx)->kind == TOK_DOT) {
            bc_append_dot_field(c, id, &is_str);
        }
        uint32_t off = bas_add_str(c->prog, id);
        bas_emit_u8(c->prog, OP_LOAD_ARR);
        bas_emit_u32(c->prog, off);
        bas_emit_u8(c->prog, is_str ? 1U : 0U);
        bas_emit_u8(c->prog, ndims);
        return;
    }

    /* Scalar variable load */
    uint32_t off = bas_add_str(c->prog, id);
    bas_emit_u8(c->prog, OP_LOAD_VAR);
    bas_emit_u32(c->prog, off);
    bas_emit_u8(c->prog, is_str ? 1U : 0U);
}

static void bc_unary(BasComp *c);

/* Exponentiation: right-associative, binds tighter than unary +/- on LHS (-2^2 = -(2^2)) */
static void bc_pow(BasComp *c) {
    bc_primary(c);
    if (bas_lex_peek(&c->lx)->kind == TOK_CARET) {
        bas_lex_next(&c->lx, NULL);
        bc_unary(c);
        bas_emit_u8(c->prog, OP_POW);
    }
}

static void bc_unary(BasComp *c) {
    const BasTok *pk = bas_lex_peek(&c->lx);
    if (pk->kind == TOK_MINUS) {
        bas_lex_next(&c->lx, NULL);
        bc_unary(c);
        bas_emit_u8(c->prog, OP_NEG);
        return;
    }
    if (pk->kind == TOK_PLUS) {
        bas_lex_next(&c->lx, NULL);
        bc_unary(c);
        return;
    }
    bc_pow(c);
}

static void bc_mul(BasComp *c) {
    bc_unary(c);
    for (;;) {
        const BasTok *pk = bas_lex_peek(&c->lx);
        if (pk->kind == TOK_STAR)       { bas_lex_next(&c->lx, NULL); bc_unary(c); bas_emit_u8(c->prog, OP_MUL); }
        else if (pk->kind == TOK_SLASH) { bas_lex_next(&c->lx, NULL); bc_unary(c); bas_emit_u8(c->prog, OP_DIV); }
        else break;
    }
}

static void bc_idiv(BasComp *c) {
    bc_mul(c);
    while (bas_lex_peek(&c->lx)->kind == TOK_BSLASH) {
        bas_lex_next(&c->lx, NULL);
        bc_mul(c);
        bas_emit_u8(c->prog, OP_IDIV);
    }
}

static void bc_mod(BasComp *c) {
    bc_idiv(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "MOD")) {
        bas_lex_next(&c->lx, NULL);
        bc_idiv(c);
        bas_emit_u8(c->prog, OP_MOD);
    }
}

static void bc_add(BasComp *c) {
    bc_mod(c);
    for (;;) {
        const BasTok *pk = bas_lex_peek(&c->lx);
        if (pk->kind == TOK_PLUS)       { bas_lex_next(&c->lx, NULL); bc_mod(c); bas_emit_u8(c->prog, OP_ADD); }
        else if (pk->kind == TOK_MINUS) { bas_lex_next(&c->lx, NULL); bc_mod(c); bas_emit_u8(c->prog, OP_SUB); }
        else break;
    }
}

static void bc_cmp(BasComp *c) {
    bc_add(c);
    for (;;) {
        const BasTok *pk = bas_lex_peek(&c->lx);
        BasOp op = OP_NOP;
        if (pk->kind == TOK_EQ)      op = OP_EQ;
        else if (pk->kind == TOK_NE) op = OP_NE;
        else if (pk->kind == TOK_LT) op = OP_LT;
        else if (pk->kind == TOK_LE) op = OP_LE;
        else if (pk->kind == TOK_GT) op = OP_GT;
        else if (pk->kind == TOK_GE) op = OP_GE;
        else break;
        bas_lex_next(&c->lx, NULL);
        bc_add(c);
        bas_emit_u8(c->prog, (uint8_t)op);
    }
}

/* QBasic 1.1: NOT < relational, NOT > AND > OR > XOR > EQV > IMP */
static void bc_not(BasComp *c) {
    if (bas_tok_is_kw(bas_lex_peek(&c->lx), "NOT")) {
        bas_lex_next(&c->lx, NULL);
        bc_not(c);
        bas_emit_u8(c->prog, OP_NOT);
        return;
    }
    bc_cmp(c);
}

static void bc_and(BasComp *c) {
    bc_not(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "AND")) {
        bas_lex_next(&c->lx, NULL);
        bc_not(c);
        bas_emit_u8(c->prog, OP_AND);
    }
}

static void bc_or(BasComp *c) {
    bc_and(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "OR")) {
        bas_lex_next(&c->lx, NULL);
        bc_and(c);
        bas_emit_u8(c->prog, OP_OR);
    }
}

static void bc_xor(BasComp *c) {
    bc_or(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "XOR")) {
        bas_lex_next(&c->lx, NULL);
        bc_or(c);
        bas_emit_u8(c->prog, OP_XOR);
    }
}

static void bc_eqv(BasComp *c) {
    bc_xor(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "EQV")) {
        bas_lex_next(&c->lx, NULL);
        bc_xor(c);
        bas_emit_u8(c->prog, OP_EQV);
    }
}

static void bc_expr(BasComp *c) {
    bc_eqv(c);
    while (bas_tok_is_kw(bas_lex_peek(&c->lx), "IMP")) {
        bas_lex_next(&c->lx, NULL);
        bc_eqv(c);
        bas_emit_u8(c->prog, OP_IMP);
    }
}

/* Parse target (numeric line number or label identifier) and register forward patch */
static void bc_emit_target_patch(BasComp *c, uint8_t kind) {
    BasTok t;
    bas_lex_next(&c->lx, &t);
    uint32_t poff = c->prog->code_len;
    bas_emit_u32(c->prog, 0U);
    if (t.kind == TOK_NUM) {
        bc_add_patch(c, poff, kind, (int32_t)t.num, NULL);
    } else if (t.kind == TOK_IDENT) {
        bc_add_patch(c, poff, kind, -1, t.text);
    }
}

/* Parse an lvalue (scalar or 1D/2D/3D array or struct.field / arr(i).field) and emit store after rhs */
typedef struct {
    char    name[32];
    bool    is_str;
    uint8_t ndims;        /* 0 = scalar, 1..3 = array */
} BasLvalInfo;

static bool bc_parse_lvalue_indices(BasComp *c, BasLvalInfo *lv) {
    BasTok t;
    bas_lex_next(&c->lx, &t);
    if (t.kind != TOK_IDENT) return false;
    int p = 0; lv->name[0] = 0;
    s_ms->sb_append(lv->name, &p, 32, t.text);
    lv->is_str = t.is_str;
    lv->ndims  = 0U;
    if (bas_lex_peek(&c->lx)->kind == TOK_DOT) bc_append_dot_field(c, lv->name, &lv->is_str);
    if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
        bas_lex_next(&c->lx, NULL);
        while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
               bas_lex_peek(&c->lx)->kind != TOK_EOF && lv->ndims < 3U) {
            bc_expr(c);
            lv->ndims++;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_DOT) bc_append_dot_field(c, lv->name, &lv->is_str);
    }
    return true;
}

static void bc_emit_lvalue_store(BasComp *c, const BasLvalInfo *lv) {
    uint32_t off = bas_add_str(c->prog, lv->name);
    if (lv->ndims > 0U) {
        bas_emit_u8(c->prog, OP_STORE_ARR);
        bas_emit_u32(c->prog, off);
        bas_emit_u8(c->prog, lv->is_str ? 1U : 0U);
        bas_emit_u8(c->prog, lv->ndims);
    } else {
        bas_emit_u8(c->prog, OP_STORE_VAR);
        bas_emit_u32(c->prog, off);
        bas_emit_u8(c->prog, lv->is_str ? 1U : 0U);
    }
}

/* Helper: parse (x, y) coordinate pair */
static void bc_coord_pair(BasComp *c) {
    if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) bas_lex_next(&c->lx, NULL);
    bc_expr(c);
    if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
    bc_expr(c);
    if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
}

/* =========================================================================
 * Statement Compiler
 * ========================================================================= */

static void bc_stmt(BasComp *c) {
    if (c->failed || bc_at_stmt_end(c)) return;
    const BasTok *pk = bas_lex_peek(&c->lx);

    /* '?' shorthand for PRINT */
    if (pk->kind == TOK_QMARK || bas_tok_is_kw(pk, "PRINT")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t has_f = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            has_f = 1U;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "USING")) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* fmt$ */
            if (bas_lex_peek(&c->lx)->kind == TOK_SEMI || bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
            }
            uint8_t argc = 0U;
            bool trail_nl = true;
            while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE") && argc < 16U) {
                trail_nl = true;
                bc_expr(c);
                argc++;
                if (bas_lex_peek(&c->lx)->kind == TOK_SEMI || bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                    trail_nl = false;
                    bas_lex_next(&c->lx, NULL);
                } else break;
            }
            bas_emit_push_num(c->prog, trail_nl ? 1.0 : 0.0);
            bas_emit_u8(c->prog, OP_CMD);
            bas_emit_u8(c->prog, CMD_PRINT_USING);
            bas_emit_u8(c->prog, (uint8_t)(argc | (has_f ? 0x80U : 0U)));
            return;
        }
        bool newline = true;
        while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            if (bas_lex_peek(&c->lx)->kind == TOK_SEMI) {
                newline = false;
                bas_lex_next(&c->lx, NULL);
                continue;
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                newline = false;
                bas_lex_next(&c->lx, NULL);
                if (has_f) bas_emit_u8(c->prog, OP_DUP);
                bas_emit_u8(c->prog, OP_CMD);
                bas_emit_u8(c->prog, CMD_PRINT_SEP);
                bas_emit_u8(c->prog, (uint8_t)(1U | (has_f ? 0x80U : 0U)));
                continue;
            }
            newline = true;
            if (has_f) bas_emit_u8(c->prog, OP_DUP);
            bc_expr(c);
            bas_emit_u8(c->prog, OP_CMD);
            bas_emit_u8(c->prog, CMD_PRINT_VAL);
            bas_emit_u8(c->prog, has_f);
            if (bas_lex_peek(&c->lx)->kind == TOK_SEMI) {
                newline = false;
                bas_lex_next(&c->lx, NULL);
            } else if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                newline = false;
                bas_lex_next(&c->lx, NULL);
                if (has_f) bas_emit_u8(c->prog, OP_DUP);
                bas_emit_u8(c->prog, OP_CMD);
                bas_emit_u8(c->prog, CMD_PRINT_SEP);
                bas_emit_u8(c->prog, (uint8_t)(1U | (has_f ? 0x80U : 0U)));
            }
            /* QBasic allows adjacent expressions without ';' (e.g. PRINT TAB(10) "Hi") */
        }
        if (newline) {
            bas_emit_u8(c->prog, OP_CMD);
            bas_emit_u8(c->prog, CMD_PRINT_SEP);
            bas_emit_u8(c->prog, (uint8_t)(0U | (has_f ? 0x80U : 0U)));
        } else if (has_f) {
            bas_emit_u8(c->prog, OP_POP); /* drop fslot */
        }
        return;
    }

    if (pk->kind == TOK_ERR) {
        bc_err(c, (pk->text[0] == '"') ? "unterminated string literal" : "illegal character");
        return;
    }
    if (pk->kind != TOK_IDENT) { bc_err(c, "unexpected token"); return; }

    /* Explicitly block QBasic/DOS constructs that cannot be executed accurately */
    if (bas_tok_is_kw(pk, "CHAIN") || bas_tok_is_kw(pk, "RUN")) {
        bc_err(c, "unsupported: CHAIN/RUN external program");
        return;
    }
    if (bas_tok_is_kw(pk, "FIELD") || bas_tok_is_kw(pk, "LSET") || bas_tok_is_kw(pk, "RSET")) {
        bc_err(c, "unsupported: FIELD/LSET/RSET");
        return;
    }
    if (bas_tok_is_kw(pk, "SHELL") || bas_tok_is_kw(pk, "CHDIR") || bas_tok_is_kw(pk, "MKDIR") ||
        bas_tok_is_kw(pk, "RMDIR") || bas_tok_is_kw(pk, "FILES") || bas_tok_is_kw(pk, "NAME") ||
        bas_tok_is_kw(pk, "ENVIRON")) {
        bc_err(c, "unsupported: DOS/OS shell command");
        return;
    }

    /* WRITE [#slot,] expr1 [, expr2 ...] */
    if (bas_tok_is_kw(pk, "WRITE")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t has_f = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            has_f = 1U;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        }
        bool first = true;
        while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            if (has_f) bas_emit_u8(c->prog, OP_DUP);
            bc_expr(c);
            bas_emit_u8(c->prog, OP_CMD);
            bas_emit_u8(c->prog, CMD_WRITE_VAL);
            bas_emit_u8(c->prog, (uint8_t)(has_f | (first ? 2U : 0U)));
            first = false;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA || bas_lex_peek(&c->lx)->kind == TOK_SEMI) {
                bas_lex_next(&c->lx, NULL);
            } else break;
        }
        bas_emit_u8(c->prog, OP_CMD);
        bas_emit_u8(c->prog, CMD_PRINT_SEP);
        bas_emit_u8(c->prog, (uint8_t)(0U | (has_f ? 0x80U : 0U)));
        return;
    }

    /* DATA item1, item2, ... (compiled into data_items pool; supports unquoted multi-word strings & empty items) */
    if (bas_tok_is_kw(pk, "DATA")) {
        bas_lex_next(&c->lx, NULL);
        uint32_t dpc = c->prog->code_len;
        /* Consume raw DATA fields directly from source up to newline or unquoted ':' */
        const char *src = c->lx.src;
        uint32_t len = c->lx.len;
        uint32_t pos = c->lx.pos;
        for (;;) {
            while (pos < len && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r')) pos++;
            if (pos >= len || src[pos] == '\n' || src[pos] == ':') break;
            if (src[pos] == '"') {
                pos++;
                char sbuf[BAS_MAX_STR_LEN]; uint32_t sn = 0U;
                while (pos < len && src[pos] != '"' && src[pos] != '\n') {
                    if (sn < BAS_MAX_STR_LEN - 1U) sbuf[sn++] = src[pos];
                    pos++;
                }
                if (pos < len && src[pos] == '"') pos++;
                else { bc_err(c, "unterminated string in DATA"); return; }
                sbuf[sn] = 0;
                bas_prog_add_data(c->prog, true, 0.0, sbuf, dpc);
                while (pos < len && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r')) pos++;
            } else {
                char sbuf[BAS_MAX_STR_LEN]; uint32_t sn = 0U;
                while (pos < len && src[pos] != ',' && src[pos] != '\n' && src[pos] != '\r' && src[pos] != ':') {
                    if (sn < BAS_MAX_STR_LEN - 1U) sbuf[sn++] = src[pos];
                    pos++;
                }
                while (sn > 0U && (sbuf[sn - 1U] == ' ' || sbuf[sn - 1U] == '\t')) sn--;
                sbuf[sn] = 0;
                /* Check if pure numeric literal */
                bool is_num = (sn > 0U);
                uint32_t k = 0U;
                if (is_num && (sbuf[k] == '+' || sbuf[k] == '-')) k++;
                bool has_dig = false, has_dot = false;
                if (is_num && sbuf[k] == '&' && (sbuf[k + 1U] == 'H' || sbuf[k + 1U] == 'h' ||
                                                 sbuf[k + 1U] == 'O' || sbuf[k + 1U] == 'o' ||
                                                 sbuf[k + 1U] == 'B' || sbuf[k + 1U] == 'b')) {
                    has_dig = true;
                } else {
                    while (k < sn) {
                        if (bas_is_digit(sbuf[k])) { has_dig = true; k++; }
                        else if (sbuf[k] == '.' && !has_dot) { has_dot = true; k++; }
                        else if ((sbuf[k] == 'E' || sbuf[k] == 'e' || sbuf[k] == 'D' || sbuf[k] == 'd') && has_dig) {
                            k++;
                            if (k < sn && (sbuf[k] == '+' || sbuf[k] == '-')) k++;
                            if (k >= sn || !bas_is_digit(sbuf[k])) { is_num = false; break; }
                            while (k < sn && bas_is_digit(sbuf[k])) k++;
                            break;
                        } else { is_num = false; break; }
                    }
                    if (k != sn || !has_dig) is_num = false;
                }
                if (is_num) bas_prog_add_data(c->prog, false, bas_str_to_num(sbuf), NULL, dpc);
                else        bas_prog_add_data(c->prog, true, 0.0, sbuf, dpc);
            }
            if (pos < len && src[pos] == ',') { pos++; continue; }
            break;
        }
        c->lx.pos = pos;
        c->lx.has_peek = false;
        return;
    }

    /* OPTION BASE 0|1 */
    if (bas_tok_is_kw(pk, "OPTION")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "BASE")) {
            bas_lex_next(&c->lx, NULL);
            BasTok bt; bas_lex_next(&c->lx, &bt);
            if (bt.kind != TOK_NUM || (bt.num != 0.0 && bt.num != 1.0)) {
                bc_err(c, "OPTION BASE must be 0 or 1"); return;
            }
            bas_emit_u8(c->prog, OP_OPTION_BASE);
            bas_emit_u8(c->prog, (bt.num >= 1.0) ? 1U : 0U);
            return;
        }
        bc_skip_to_eol(c);
        return;
    }

    /* SHARED v1 [AS Type] [, v2 ...] (inside SUB/FUNCTION or module level) */
    if (bas_tok_is_kw(pk, "SHARED")) {
        bas_lex_next(&c->lx, NULL);
        for (;;) {
            BasTok vn; bas_lex_next(&c->lx, &vn);
            if (vn.kind != TOK_IDENT) break;
            bool is_str = vn.is_str;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            }
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok tn; bas_lex_next(&c->lx, &tn);
                if (bas_tok_is_kw(&tn, "STRING")) {
                    is_str = true;
                    if (bas_lex_peek(&c->lx)->kind == TOK_STAR) { bas_lex_next(&c->lx, NULL); bas_lex_next(&c->lx, NULL); }
                }
            }
            bas_emit_u8(c->prog, OP_SHARED);
            bas_emit_u32(c->prog, bas_add_str(c->prog, vn.text));
            bas_emit_u8(c->prog, is_str ? 1U : 0U);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* STATIC v1 [AS Type] [, v2 ...] (persistent local inside SUB/FUNCTION) */
    if (bas_tok_is_kw(pk, "STATIC")) {
        bas_lex_next(&c->lx, NULL);
        if (c->proc_sp == 0U) { bc_err(c, "STATIC outside SUB/FUNCTION"); return; }
        for (;;) {
            BasTok vn; bas_lex_next(&c->lx, &vn);
            if (vn.kind != TOK_IDENT) break;
            bool is_str = vn.is_str;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN && bas_lex_peek(&c->lx)->kind != TOK_EOF) bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            }
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok tn; bas_lex_next(&c->lx, &tn);
                if (bas_tok_is_kw(&tn, "STRING")) {
                    is_str = true;
                    if (bas_lex_peek(&c->lx)->kind == TOK_STAR) { bas_lex_next(&c->lx, NULL); bas_lex_next(&c->lx, NULL); }
                }
            }
            bas_emit_u8(c->prog, OP_STATIC);
            bas_emit_u32(c->prog, bas_add_str(c->prog, vn.text));
            bas_emit_u8(c->prog, is_str ? 1U : 0U);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* COMMON [SHARED] v1 [(dims)] [AS Type] [, ...] */
    if (bas_tok_is_kw(pk, "COMMON")) {
        bas_lex_next(&c->lx, NULL);
        bool shared = false;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SHARED")) { shared = true; bas_lex_next(&c->lx, NULL); }
        for (;;) {
            BasTok vn; bas_lex_next(&c->lx, &vn);
            if (vn.kind != TOK_IDENT) break;
            bool is_str = vn.is_str;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN && bas_lex_peek(&c->lx)->kind != TOK_EOF) {
                    bas_lex_next(&c->lx, NULL);
                }
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            }
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok tn; bas_lex_next(&c->lx, &tn);
                if (bas_tok_is_kw(&tn, "STRING")) {
                    is_str = true;
                    if (bas_lex_peek(&c->lx)->kind == TOK_STAR) { bas_lex_next(&c->lx, NULL); bas_lex_next(&c->lx, NULL); }
                }
            }
            if (shared) {
                bas_emit_u8(c->prog, OP_SHARED);
                bas_emit_u32(c->prog, bas_add_str(c->prog, vn.text));
                bas_emit_u8(c->prog, is_str ? 1U : 0U);
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* ERASE arr1 [, arr2 ...] */
    if (bas_tok_is_kw(pk, "ERASE")) {
        bas_lex_next(&c->lx, NULL);
        for (;;) {
            BasTok an; bas_lex_next(&c->lx, &an);
            if (an.kind != TOK_IDENT) break;
            bas_emit_u8(c->prog, OP_ERASE);
            bas_emit_u32(c->prog, bas_add_str(c->prog, an.text));
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* CLEAR [, stack, mem] */
    if (bas_tok_is_kw(pk, "CLEAR")) {
        bas_lex_next(&c->lx, NULL);
        while (!bc_at_stmt_end(c)) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CLEAR);
        return;
    }

    /* ERROR code% */
    if (bas_tok_is_kw(pk, "ERROR")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_ERROR_RAISE);
        return;
    }

    /* MID$(var[(idx...)], start[, len]) = repl$ */
    if (bas_tok_is_kw(pk, "MID$")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) bas_lex_next(&c->lx, NULL);
        BasLvalInfo lv;
        if (!bc_parse_lvalue_indices(c, &lv)) { bc_err(c, "expected variable in MID$"); return; }
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* start */
        uint8_t has_len = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* len */
            has_len = 1U;
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        else { bc_err(c, "missing ')' in MID$"); return; }
        if (bas_lex_peek(&c->lx)->kind == TOK_EQ) bas_lex_next(&c->lx, NULL);
        else { bc_err(c, "expected '=' in MID$"); return; }
        bc_expr(c); /* repl$ */
        bas_emit_u8(c->prog, OP_MID_ASSIGN);
        bas_emit_u32(c->prog, bas_add_str(c->prog, lv.name));
        bas_emit_u8(c->prog, lv.ndims);
        bas_emit_u8(c->prog, has_len);
        return;
    }

    /* DECLARE (allow QBasic SUB/FUNCTION forward decls, block external CDECL/ALIAS DLL imports) */
    if (bas_tok_is_kw(pk, "DECLARE")) {
        bas_lex_next(&c->lx, NULL);
        while (!bc_at_stmt_end(c)) {
            BasTok dt; bas_lex_next(&c->lx, &dt);
            if (bas_tok_is_kw(&dt, "ALIAS") || bas_tok_is_kw(&dt, "CDECL") || bas_tok_is_kw(&dt, "LIBRARY")) {
                bc_err(c, "unsupported: external ALIAS/CDECL declaration");
                return;
            }
        }
        return;
    }

    /* Safe cosmetic/display no-ops: _FULLSCREEN / _TITLE / _SCREENMOVE / KEY / WIDTH / TRON / TROFF */
    if (bas_tok_is_kw_u(pk, "FULLSCREEN") || bas_tok_is_kw_u(pk, "TITLE") ||
        bas_tok_is_kw_u(pk, "SCREENMOVE") || bas_tok_is_kw(pk, "KEY") ||
        bas_tok_is_kw(pk, "WIDTH") || bas_tok_is_kw(pk, "TRON") ||
        bas_tok_is_kw(pk, "TROFF")) {
        while (!bc_at_stmt_end(c)) bas_lex_next(&c->lx, NULL);
        return;
    }

    /* STOP / SYSTEM */
    if (bas_tok_is_kw(pk, "STOP") || bas_tok_is_kw(pk, "SYSTEM")) {
        bas_lex_next(&c->lx, NULL);
        while (!bc_at_stmt_end(c)) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_HALT);
        return;
    }

    /* TYPE Name ... field AS Type ... END TYPE */
    if (bas_tok_is_kw(pk, "TYPE")) {
        bas_lex_next(&c->lx, NULL);
        BasTok tn; bas_lex_next(&c->lx, &tn);
        uint32_t fnames[16];
        uint8_t  fstrs[16];
        uint8_t  fcnt = 0U;
        bool closed = false;
        bc_skip_to_eol(c);
        while (bas_lex_peek(&c->lx)->kind != TOK_EOF) {
            while (bas_lex_peek(&c->lx)->kind == TOK_NL || bas_lex_peek(&c->lx)->kind == TOK_COLON) {
                bas_lex_next(&c->lx, NULL);
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_EOF) break;
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "END")) {
                bas_lex_next(&c->lx, NULL);
                if (bas_tok_is_kw(bas_lex_peek(&c->lx), "TYPE")) bas_lex_next(&c->lx, NULL);
                closed = true;
                break;
            }
            BasTok fn; bas_lex_next(&c->lx, &fn);
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bc_err(c, "unsupported: array field inside TYPE");
                return;
            }
            bool fstr = fn.is_str;
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok ft; bas_lex_next(&c->lx, &ft);
                if (bas_tok_is_kw(&ft, "STRING")) {
                    fstr = true;
                    if (bas_lex_peek(&c->lx)->kind == TOK_STAR) { bas_lex_next(&c->lx, NULL); bas_lex_next(&c->lx, NULL); }
                } else if (!bas_tok_is_kw(&ft, "INTEGER") && !bas_tok_is_kw(&ft, "LONG") &&
                           !bas_tok_is_kw(&ft, "SINGLE")  && !bas_tok_is_kw(&ft, "DOUBLE")) {
                    bc_err(c, "unsupported: nested TYPE field");
                    return;
                }
            }
            if (fn.kind == TOK_IDENT) {
                if (fcnt >= 16U) { bc_err(c, "too many TYPE fields (max 16)"); return; }
                fnames[fcnt] = bas_add_str(c->prog, fn.text);
                fstrs[fcnt]  = fstr ? 1U : 0U;
                fcnt++;
            }
            bc_skip_to_eol(c);
        }
        if (!closed) { bc_err(c, "unclosed TYPE block"); return; }
        bas_emit_u8(c->prog, OP_TYPE_DEF);
        bas_emit_u32(c->prog, bas_add_str(c->prog, tn.text));
        bas_emit_u8(c->prog, fcnt);
        for (uint8_t i = 0; i < fcnt; i++) {
            bas_emit_u32(c->prog, fnames[i]);
            bas_emit_u8(c->prog, fstrs[i]);
        }
        return;
    }

    /* SUB / FUNCTION definition */
    if (bas_tok_is_kw(pk, "SUB") || bas_tok_is_kw(pk, "FUNCTION")) {
        bool is_func = bas_tok_is_kw(pk, "FUNCTION");
        bas_lex_next(&c->lx, NULL);
        BasTok pn; bas_lex_next(&c->lx, &pn);
        if (c->proc_sp > 0U) { bc_err(c, "nested SUB/FUNCTION not allowed"); return; }
        /* Jump over procedure body during sequential top-level flow */
        bas_emit_u8(c->prog, OP_JMP);
        uint32_t skip_off = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);

        int32_t pidx = bas_prog_add_proc(c->prog, pn.text, is_func, pn.is_str, false);
        if (pidx >= 0) {
            BasProcMeta *pm = &c->prog->procs[pidx];
            pm->entry_pc  = c->prog->code_len;
            pm->param_cnt = 0U;
            pm->is_static = false;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
                       bas_lex_peek(&c->lx)->kind != TOK_EOF) {
                    if (pm->param_cnt >= BAS_MAX_PARAMS) { bc_err(c, "too many parameters (max 16)"); return; }
                    uint8_t is_byval = 0U;
                    if (bas_tok_is_kw(bas_lex_peek(&c->lx), "BYVAL")) {
                        is_byval = 1U;
                        bas_lex_next(&c->lx, NULL);
                    } else if (bas_tok_is_kw(bas_lex_peek(&c->lx), "BYREF")) {
                        bas_lex_next(&c->lx, NULL);
                    }
                    BasTok an; bas_lex_next(&c->lx, &an);
                    bool astr = an.is_str;
                    if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                        bas_lex_next(&c->lx, NULL);
                        if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
                    }
                    if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                        bas_lex_next(&c->lx, NULL);
                        BasTok at; bas_lex_next(&c->lx, &at);
                        if (bas_tok_is_kw(&at, "STRING")) {
                            astr = true;
                            if (bas_lex_peek(&c->lx)->kind == TOK_STAR) { bas_lex_next(&c->lx, NULL); bas_lex_next(&c->lx, NULL); }
                        }
                    }
                    pm->param_name_off[pm->param_cnt] = bas_add_str(c->prog, an.text);
                    pm->param_is_str[pm->param_cnt]   = astr ? 1U : 0U;
                    pm->param_byval[pm->param_cnt]    = is_byval;
                    pm->param_cnt++;
                    if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                    else break;
                }
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
                else { bc_err(c, "missing ')' in SUB/FUNCTION header"); return; }
            }
            if (is_func && bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok rt; bas_lex_next(&c->lx, &rt);
                if (bas_tok_is_kw(&rt, "STRING")) pm->is_str = true;
            }
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STATIC")) {
                bas_lex_next(&c->lx, NULL);
                pm->is_static = true;
            }
        }
        if (c->proc_sp < BAS_MAX_NEST) {
            BasProcCtx *pc = &c->proc_stk[c->proc_sp];
            pc->skip_jmp_off = skip_off;
            pc->is_func      = is_func;
            int pi = 0; while (pn.text[pi] && pi < 31) { pc->proc_name[pi] = s_ms->toupper(pn.text[pi]); pi++; }
            pc->proc_name[pi] = 0;
            c->proc_sp++;
        }
        return;
    }

    /* DEFINT / DEFLNG / DEFSNG / DEFDBL / DEFSTR */
    if (bas_tok_is_kw(pk, "DEFINT") || bas_tok_is_kw(pk, "DEFLNG") ||
        bas_tok_is_kw(pk, "DEFSNG") || bas_tok_is_kw(pk, "DEFDBL") ||
        bas_tok_is_kw(pk, "DEFSTR")) {
        uint8_t is_str_flag = bas_tok_is_kw(pk, "DEFSTR") ? 1U : 0U;
        bas_lex_next(&c->lx, NULL);
        while (!bc_at_stmt_end(c)) {
            BasTok t1; bas_lex_next(&c->lx, &t1);
            if (t1.kind != TOK_IDENT) break;
            uint8_t c1 = (uint8_t)s_ms->toupper(t1.text[0]);
            uint8_t c2 = c1;
            if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) {
                bas_lex_next(&c->lx, NULL);
                BasTok t2; bas_lex_next(&c->lx, &t2);
                if (t2.kind == TOK_IDENT) c2 = (uint8_t)s_ms->toupper(t2.text[0]);
            }
            bas_emit_u8(c->prog, OP_DEF_STR);
            bas_emit_u8(c->prog, c1);
            bas_emit_u8(c->prog, c2);
            bas_emit_u8(c->prog, is_str_flag);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* DEF SEG [= expr]  OR  DEF FNname[(params)] = expr */
    if (bas_tok_is_kw(pk, "DEF")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SEG")) {
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind == TOK_EQ) {
                bas_lex_next(&c->lx, NULL);
                bc_expr(c);
                bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_DEF_SEG); bas_emit_u8(c->prog, 1U);
            } else {
                bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_DEF_SEG); bas_emit_u8(c->prog, 0U);
            }
            return;
        }
        /* DEF FNname[(p1, ...)] = expr -> compiled as inline bytecode FUNCTION! */
        BasTok fn; bas_lex_next(&c->lx, &fn);
        bas_emit_u8(c->prog, OP_JMP);
        uint32_t skip_off = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        int32_t pidx = bas_prog_add_proc(c->prog, fn.text, true, fn.is_str, true);
        if (pidx >= 0) {
            BasProcMeta *pm = &c->prog->procs[pidx];
            pm->entry_pc  = c->prog->code_len;
            pm->param_cnt = 0U;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
                       bas_lex_peek(&c->lx)->kind != TOK_EOF && pm->param_cnt < BAS_MAX_PARAMS) {
                    BasTok an; bas_lex_next(&c->lx, &an);
                    pm->param_name_off[pm->param_cnt] = bas_add_str(c->prog, an.text);
                    pm->param_is_str[pm->param_cnt]   = an.is_str ? 1U : 0U;
                    pm->param_byval[pm->param_cnt]    = 1U;
                    pm->param_cnt++;
                    if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                    else break;
                }
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            }
        }
        if (bas_lex_peek(&c->lx)->kind != TOK_EQ) {
            bc_err(c, "unsupported: multi-line DEF FN");
            return;
        }
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_STORE_VAR);
        bas_emit_u32(c->prog, bas_add_str(c->prog, fn.text));
        bas_emit_u8(c->prog, fn.is_str ? 1U : 0U);
        bas_emit_u8(c->prog, OP_PROC_RET);
        bas_emit_u8(c->prog, 1U);
        bas_patch_u32(c->prog, skip_off, c->prog->code_len);
        return;
    }

    /* END [IF|SELECT|SUB|FUNCTION|TYPE] */
    if (bas_tok_is_kw(pk, "END") || bas_tok_is_kw(pk, "ENDIF")) {
        bool is_endif = bas_tok_is_kw(pk, "ENDIF");
        bas_lex_next(&c->lx, NULL);
        if (is_endif || bas_tok_is_kw(bas_lex_peek(&c->lx), "IF")) {
            if (!is_endif) bas_lex_next(&c->lx, NULL);
            if (c->if_sp == 0U) { bc_err(c, "END IF without IF"); return; }
            BasIfCtx *ic = &c->if_stk[--c->if_sp];
            if (ic->jz_off != 0xFFFFFFFFU) bas_patch_u32(c->prog, ic->jz_off, c->prog->code_len);
            for (uint32_t k = 0; k < ic->end_cnt; k++) bas_patch_u32(c->prog, ic->end_jmps[k], c->prog->code_len);
            return;
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SELECT")) {
            bas_lex_next(&c->lx, NULL);
            if (c->sel_sp == 0U) { bc_err(c, "END SELECT without SELECT"); return; }
            BasSelCtx *sc = &c->sel_stk[--c->sel_sp];
            for (uint32_t k = 0; k < sc->prev_fail_cnt; k++) bas_patch_u32(c->prog, sc->prev_fail_jmps[k], c->prog->code_len);
            for (uint32_t k = 0; k < sc->end_cnt; k++) bas_patch_u32(c->prog, sc->end_jmps[k], c->prog->code_len);
            bas_emit_u8(c->prog, OP_SELECT_POP);
            return;
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SUB") || bas_tok_is_kw(bas_lex_peek(&c->lx), "FUNCTION")) {
            bool is_func = bas_tok_is_kw(bas_lex_peek(&c->lx), "FUNCTION");
            bas_lex_next(&c->lx, NULL);
            if (c->proc_sp == 0U || c->proc_stk[c->proc_sp - 1U].is_func != is_func) {
                bc_err(c, "END SUB/FUNCTION mismatch"); return;
            }
            bas_emit_u8(c->prog, OP_PROC_RET);
            bas_emit_u8(c->prog, is_func ? 1U : 0U);
            uint32_t sk = c->proc_stk[--c->proc_sp].skip_jmp_off;
            bas_patch_u32(c->prog, sk, c->prog->code_len);
            return;
        }
        bas_emit_u8(c->prog, OP_HALT);
        return;
    }

    /* IF cond THEN ... */
    if (bas_tok_is_kw(pk, "IF")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "THEN")) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_JZ);
        uint32_t jz_off = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);

        /* Block IF: nothing after THEN on this line */
        if (bas_lex_peek(&c->lx)->kind == TOK_NL || bas_lex_peek(&c->lx)->kind == TOK_EOF) {
            if (c->if_sp >= BAS_MAX_NEST) { bc_err(c, "IF nesting overflow"); return; }
            BasIfCtx *ic = &c->if_stk[c->if_sp++];
            s_ms->memset(ic, 0, sizeof(*ic));
            ic->jz_off = jz_off;
            return;
        }
        /* Single-line IF: THEN [line_num | stmts] [ELSE [line_num | stmts]] */
        if (bas_lex_peek(&c->lx)->kind == TOK_NUM) {
            bas_emit_u8(c->prog, OP_JMP);
            bc_emit_target_patch(c, 0U);
        } else {
            while (bas_lex_peek(&c->lx)->kind != TOK_NL && bas_lex_peek(&c->lx)->kind != TOK_EOF &&
                   !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE") && !c->failed) {
                if (bas_lex_peek(&c->lx)->kind == TOK_COLON) { bas_lex_next(&c->lx, NULL); continue; }
                bc_stmt(c);
            }
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bas_lex_next(&c->lx, NULL);
            bas_emit_u8(c->prog, OP_JMP);
            uint32_t end_off = c->prog->code_len;
            bas_emit_u32(c->prog, 0U);
            bas_patch_u32(c->prog, jz_off, c->prog->code_len);
            if (bas_lex_peek(&c->lx)->kind == TOK_NUM) {
                bas_emit_u8(c->prog, OP_JMP);
                bc_emit_target_patch(c, 0U);
            } else {
                while (bas_lex_peek(&c->lx)->kind != TOK_NL && bas_lex_peek(&c->lx)->kind != TOK_EOF && !c->failed) {
                    if (bas_lex_peek(&c->lx)->kind == TOK_COLON) { bas_lex_next(&c->lx, NULL); continue; }
                    bc_stmt(c);
                }
            }
            bas_patch_u32(c->prog, end_off, c->prog->code_len);
        } else {
            bas_patch_u32(c->prog, jz_off, c->prog->code_len);
        }
        return;
    }

    /* ELSEIF cond THEN */
    if (bas_tok_is_kw(pk, "ELSEIF")) {
        bas_lex_next(&c->lx, NULL);
        if (c->if_sp == 0U) { bc_err(c, "ELSEIF without IF"); return; }
        BasIfCtx *ic = &c->if_stk[c->if_sp - 1U];
        if (ic->has_else) { bc_err(c, "ELSEIF after ELSE"); return; }
        if (ic->end_cnt >= 64U) { bc_err(c, "too many ELSEIF branches"); return; }
        bas_emit_u8(c->prog, OP_JMP);
        ic->end_jmps[ic->end_cnt++] = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        if (ic->jz_off != 0xFFFFFFFFU) bas_patch_u32(c->prog, ic->jz_off, c->prog->code_len);
        bc_expr(c);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "THEN")) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_JZ);
        ic->jz_off = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        return;
    }

    /* ELSE (block) */
    if (bas_tok_is_kw(pk, "ELSE")) {
        bas_lex_next(&c->lx, NULL);
        if (c->if_sp == 0U) { bc_err(c, "ELSE without IF"); return; }
        BasIfCtx *ic = &c->if_stk[c->if_sp - 1U];
        if (ic->has_else) { bc_err(c, "duplicate ELSE"); return; }
        if (ic->end_cnt >= 64U) { bc_err(c, "too many IF branches"); return; }
        bas_emit_u8(c->prog, OP_JMP);
        ic->end_jmps[ic->end_cnt++] = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        if (ic->jz_off != 0xFFFFFFFFU) {
            bas_patch_u32(c->prog, ic->jz_off, c->prog->code_len);
            ic->jz_off = 0xFFFFFFFFU;
        }
        ic->has_else = true;
        return;
    }

    /* SELECT CASE expr */
    if (bas_tok_is_kw(pk, "SELECT")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "CASE")) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_SELECT_PUSH);
        if (c->sel_sp >= BAS_MAX_NEST) { bc_err(c, "SELECT nesting overflow"); return; }
        BasSelCtx *sc = &c->sel_stk[c->sel_sp++];
        s_ms->memset(sc, 0, sizeof(*sc));
        return;
    }

    /* CASE ... */
    if (bas_tok_is_kw(pk, "CASE")) {
        bas_lex_next(&c->lx, NULL);
        if (c->sel_sp == 0U) { bc_err(c, "CASE without SELECT"); return; }
        BasSelCtx *sc = &c->sel_stk[c->sel_sp - 1U];
        if (sc->in_case) {
            if (sc->end_cnt >= 64U) { bc_err(c, "too many CASE branches"); return; }
            bas_emit_u8(c->prog, OP_JMP);
            sc->end_jmps[sc->end_cnt++] = c->prog->code_len;
            bas_emit_u32(c->prog, 0U);
        }
        for (uint32_t k = 0; k < sc->prev_fail_cnt; k++) bas_patch_u32(c->prog, sc->prev_fail_jmps[k], c->prog->code_len);
        sc->prev_fail_cnt = 0U;
        sc->in_case = true;

        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bas_lex_next(&c->lx, NULL);
            return;
        }
        /* Match list: item1 [, item2 ...] -> any match jumps to body */
        uint32_t body_jmps[32];
        uint32_t body_cnt = 0U;
        while (!bc_at_stmt_end(c) && body_cnt < 32U) {
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "IS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok op; bas_lex_next(&c->lx, &op);
                uint8_t cop = 0U;
                if (op.kind == TOK_EQ) cop = 0U;
                else if (op.kind == TOK_NE) cop = 1U;
                else if (op.kind == TOK_LT) cop = 2U;
                else if (op.kind == TOK_LE) cop = 3U;
                else if (op.kind == TOK_GT) cop = 4U;
                else if (op.kind == TOK_GE) cop = 5U;
                bc_expr(c);
                bas_emit_u8(c->prog, OP_CASE_IS);
                bas_emit_u8(c->prog, cop);
                body_jmps[body_cnt++] = c->prog->code_len;
                bas_emit_u32(c->prog, 0U);
            } else {
                bc_expr(c);
                if (bas_tok_is_kw(bas_lex_peek(&c->lx), "TO")) {
                    bas_lex_next(&c->lx, NULL);
                    bc_expr(c);
                    bas_emit_u8(c->prog, OP_CASE_RANGE);
                    body_jmps[body_cnt++] = c->prog->code_len;
                    bas_emit_u32(c->prog, 0U);
                } else {
                    bas_emit_u8(c->prog, OP_CASE_EQ);
                    body_jmps[body_cnt++] = c->prog->code_len;
                    bas_emit_u32(c->prog, 0U);
                }
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        /* If none matched, jump to next CASE */
        bas_emit_u8(c->prog, OP_JMP);
        if (sc->prev_fail_cnt < 32U) sc->prev_fail_jmps[sc->prev_fail_cnt++] = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        for (uint32_t k = 0; k < body_cnt; k++) bas_patch_u32(c->prog, body_jmps[k], c->prog->code_len);
        return;
    }

    /* FOR var = start TO end [STEP step] */
    if (bas_tok_is_kw(pk, "FOR")) {
        bas_lex_next(&c->lx, NULL);
        BasTok vn; bas_lex_next(&c->lx, &vn);
        uint32_t voff = bas_add_str(c->prog, vn.text);
        if (bas_lex_peek(&c->lx)->kind == TOK_EQ) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* start */
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "TO")) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* end */
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* step */
        } else {
            bas_emit_push_num(c->prog, 1.0);
        }
        bas_emit_u8(c->prog, OP_FOR_INIT);
        bas_emit_u32(c->prog, voff);
        uint32_t body_pc = c->prog->code_len + 8U;
        bas_emit_u32(c->prog, body_pc);
        uint32_t end_patch = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        if (c->for_sp >= BAS_MAX_NEST) { bc_err(c, "FOR nesting overflow"); return; }
        BasForCtx *fc = &c->for_stk[c->for_sp++];
        fc->init_end_patch = end_patch;
        int fi = 0; while (vn.text[fi] && fi < 31) { fc->var_name[fi] = s_ms->toupper(vn.text[fi]); fi++; }
        fc->var_name[fi] = 0;
        return;
    }

    /* NEXT [var [, var2 ...]] */
    if (bas_tok_is_kw(pk, "NEXT")) {
        bas_lex_next(&c->lx, NULL);
        for (;;) {
            uint32_t voff = 0xFFFFFFFFU;
            char nvar[32]; nvar[0] = 0;
            if (bas_lex_peek(&c->lx)->kind == TOK_IDENT && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                BasTok vn; bas_lex_next(&c->lx, &vn);
                voff = bas_add_str(c->prog, vn.text);
                int ni = 0; while (vn.text[ni] && ni < 31) { nvar[ni] = s_ms->toupper(vn.text[ni]); ni++; }
                nvar[ni] = 0;
            }
            if (c->for_sp == 0U) { bc_err(c, "NEXT without FOR"); return; }
            if (nvar[0] && s_ms->strcasecmp(c->for_stk[c->for_sp - 1U].var_name, nvar) != 0) {
                bc_err(c, "NEXT variable mismatch"); return;
            }
            bas_emit_u8(c->prog, OP_FOR_NEXT);
            bas_emit_u32(c->prog, voff);
            uint32_t ep = c->for_stk[--c->for_sp].init_end_patch;
            bas_patch_u32(c->prog, ep, c->prog->code_len);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* WHILE cond / WEND */
    if (bas_tok_is_kw(pk, "WHILE")) {
        bas_lex_next(&c->lx, NULL);
        uint32_t top = c->prog->code_len;
        bc_expr(c);
        bas_emit_u8(c->prog, OP_JZ);
        uint32_t jz = c->prog->code_len;
        bas_emit_u32(c->prog, 0U);
        if (c->loop_sp >= BAS_MAX_NEST) { bc_err(c, "WHILE nesting overflow"); return; }
        BasLoopCtx *lc = &c->loop_stk[c->loop_sp++];
        s_ms->memset(lc, 0, sizeof(*lc));
        lc->top_pc = top; lc->cond_jz = jz; lc->is_while = true;
        return;
    }
    if (bas_tok_is_kw(pk, "WEND")) {
        bas_lex_next(&c->lx, NULL);
        if (c->loop_sp == 0U || !c->loop_stk[c->loop_sp - 1U].is_while) {
            bc_err(c, "WEND without WHILE"); return;
        }
        BasLoopCtx *lc = &c->loop_stk[--c->loop_sp];
        bas_emit_u8(c->prog, OP_JMP);
        bas_emit_u32(c->prog, lc->top_pc);
        if (lc->cond_jz != 0xFFFFFFFFU) bas_patch_u32(c->prog, lc->cond_jz, c->prog->code_len);
        for (uint32_t k = 0; k < lc->exit_cnt; k++) bas_patch_u32(c->prog, lc->exit_jmps[k], c->prog->code_len);
        return;
    }

    /* DO [WHILE|UNTIL cond] / LOOP [WHILE|UNTIL cond] */
    if (bas_tok_is_kw(pk, "DO")) {
        bas_lex_next(&c->lx, NULL);
        uint32_t top = c->prog->code_len;
        uint32_t jz = 0xFFFFFFFFU;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "WHILE") || bas_tok_is_kw(bas_lex_peek(&c->lx), "UNTIL")) {
            bool is_until = bas_tok_is_kw(bas_lex_peek(&c->lx), "UNTIL");
            bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            bas_emit_u8(c->prog, is_until ? OP_JNZ : OP_JZ);
            jz = c->prog->code_len;
            bas_emit_u32(c->prog, 0U);
        }
        if (c->loop_sp >= BAS_MAX_NEST) { bc_err(c, "DO nesting overflow"); return; }
        BasLoopCtx *lc = &c->loop_stk[c->loop_sp++];
        s_ms->memset(lc, 0, sizeof(*lc));
        lc->top_pc = top; lc->cond_jz = jz; lc->is_while = false;
        return;
    }
    if (bas_tok_is_kw(pk, "LOOP")) {
        bas_lex_next(&c->lx, NULL);
        if (c->loop_sp == 0U || c->loop_stk[c->loop_sp - 1U].is_while) {
            bc_err(c, "LOOP without DO"); return;
        }
        BasLoopCtx *lc = &c->loop_stk[--c->loop_sp];
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "WHILE") || bas_tok_is_kw(bas_lex_peek(&c->lx), "UNTIL")) {
            bool is_until = bas_tok_is_kw(bas_lex_peek(&c->lx), "UNTIL");
            bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            bas_emit_u8(c->prog, is_until ? OP_JZ : OP_JNZ);
            bas_emit_u32(c->prog, lc->top_pc);
        } else {
            bas_emit_u8(c->prog, OP_JMP);
            bas_emit_u32(c->prog, lc->top_pc);
        }
        if (lc->cond_jz != 0xFFFFFFFFU) bas_patch_u32(c->prog, lc->cond_jz, c->prog->code_len);
        for (uint32_t k = 0; k < lc->exit_cnt; k++) bas_patch_u32(c->prog, lc->exit_jmps[k], c->prog->code_len);
        return;
    }

    /* EXIT FOR|DO|WHILE|SUB|FUNCTION */
    if (bas_tok_is_kw(pk, "EXIT")) {
        bas_lex_next(&c->lx, NULL);
        BasTok what; bas_lex_next(&c->lx, &what);
        if (bas_tok_is_kw(&what, "FOR")) {
            if (c->for_sp == 0U) { bc_err(c, "EXIT FOR outside FOR"); return; }
            bas_emit_u8(c->prog, OP_EXIT_FOR);
        } else if (bas_tok_is_kw(&what, "DO") || bas_tok_is_kw(&what, "WHILE")) {
            bool want_while = bas_tok_is_kw(&what, "WHILE");
            bool found = false;
            for (int li = (int)c->loop_sp - 1; li >= 0; li--) {
                if (c->loop_stk[li].is_while == want_while) {
                    BasLoopCtx *lc = &c->loop_stk[li];
                    if (lc->exit_cnt >= 32U) { bc_err(c, "too many EXIT statements"); return; }
                    bas_emit_u8(c->prog, OP_JMP);
                    lc->exit_jmps[lc->exit_cnt++] = c->prog->code_len;
                    bas_emit_u32(c->prog, 0U);
                    found = true;
                    break;
                }
            }
            if (!found) { bc_err(c, "EXIT DO/WHILE outside loop"); return; }
        } else if (bas_tok_is_kw(&what, "SUB") || bas_tok_is_kw(&what, "FUNCTION")) {
            bool want_fn = bas_tok_is_kw(&what, "FUNCTION");
            if (c->proc_sp == 0U || c->proc_stk[c->proc_sp - 1U].is_func != want_fn) {
                bc_err(c, "EXIT SUB/FUNCTION outside procedure"); return;
            }
            bas_emit_u8(c->prog, OP_PROC_RET);
            bas_emit_u8(c->prog, want_fn ? 1U : 0U);
        } else {
            bc_err(c, "invalid EXIT target");
        }
        return;
    }

    /* GOTO / GOSUB / RETURN [target] */
    if (bas_tok_is_kw(pk, "GOTO") || bas_tok_is_kw(pk, "GOSUB")) {
        bool is_sub = bas_tok_is_kw(pk, "GOSUB");
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, is_sub ? OP_GOSUB : OP_JMP);
        bc_emit_target_patch(c, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "RETURN")) {
        bas_lex_next(&c->lx, NULL);
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bas_emit_u8(c->prog, OP_RETURN_TARGET);
            bc_emit_target_patch(c, 0U);
        } else {
            bas_emit_u8(c->prog, OP_RETURN);
        }
        return;
    }

    /* ON ERROR GOTO label|0  OR  ON expr GOTO|GOSUB t1, t2, ... */
    if (bas_tok_is_kw(pk, "ON")) {
        bas_lex_next(&c->lx, NULL);
        const BasTok *ev = bas_lex_peek(&c->lx);
        if (bas_tok_is_kw(ev, "TIMER") || bas_tok_is_kw(ev, "KEY") || bas_tok_is_kw(ev, "PLAY") ||
            bas_tok_is_kw(ev, "COM")   || bas_tok_is_kw(ev, "PEN") || bas_tok_is_kw(ev, "STRIG") ||
            bas_tok_is_kw(ev, "UEVENT")) {
            bc_err(c, "unsupported: ON event trap");
            return;
        }
        if (bas_tok_is_kw(ev, "ERROR")) {
            bas_lex_next(&c->lx, NULL);
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "GOTO")) bas_lex_next(&c->lx, NULL);
            const BasTok *tgt = bas_lex_peek(&c->lx);
            bas_emit_u8(c->prog, OP_ON_ERROR);
            if (tgt->kind == TOK_NUM && tgt->num == 0.0) {
                bas_lex_next(&c->lx, NULL);
                bas_emit_i32(c->prog, -1);
            } else {
                bc_emit_target_patch(c, 1U);
            }
            return;
        }
        bc_expr(c);
        bool is_sub = false;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "GOSUB")) { is_sub = true; bas_lex_next(&c->lx, NULL); }
        else if (bas_tok_is_kw(bas_lex_peek(&c->lx), "GOTO")) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_ON_BRANCH);
        bas_emit_u8(c->prog, is_sub ? 1U : 0U);
        uint32_t cnt_off = c->prog->code_len;
        bas_emit_u8(c->prog, 0U);
        uint8_t cnt = 0U;
        while (!bc_at_stmt_end(c) && cnt < 32U) {
            bc_emit_target_patch(c, 0U);
            cnt++;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        c->prog->code[cnt_off] = cnt;
        return;
    }

    /* RESUME [NEXT | target] */
    if (bas_tok_is_kw(pk, "RESUME")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_RESUME);
        if (bc_at_stmt_end(c)) {
            bas_emit_u8(c->prog, 0U); bas_emit_u32(c->prog, 0U);
        } else if (bas_tok_is_kw(bas_lex_peek(&c->lx), "NEXT")) {
            bas_lex_next(&c->lx, NULL);
            bas_emit_u8(c->prog, 1U); bas_emit_u32(c->prog, 0U);
        } else {
            bas_emit_u8(c->prog, 2U);
            bc_emit_target_patch(c, 0U);
        }
        return;
    }

    /* CALL SubName[(args...)] */
    if (bas_tok_is_kw(pk, "CALL")) {
        bas_lex_next(&c->lx, NULL);
        BasTok pn; bas_lex_next(&c->lx, &pn);
        if (bas_tok_is_kw(&pn, "ABSOLUTE") || bas_tok_is_kw(&pn, "INTERRUPT") ||
            bas_tok_is_kw(&pn, "INTERRUPTX") || bas_tok_is_kw(&pn, "INT86OLD")) {
            bc_err(c, "unsupported: 16-bit DOS CALL ABSOLUTE/INTERRUPT");
            return;
        }
        int32_t pidx = bas_prog_find_proc(c->prog, pn.text, false);
        if (pidx < 0) { bc_err(c, "undefined SUB in CALL"); return; }
        bool hp = (bas_lex_peek(&c->lx)->kind == TOK_LPAREN);
        if (hp) bas_lex_next(&c->lx, NULL);
        bc_emit_proc_call(c, pidx, false, hp);
        return;
    }

    /* DIM / REDIM [PRESERVE] [SHARED] name[(lo TO hi, ...)] [AS Type [* N]] */
    if (bas_tok_is_kw(pk, "DIM") || bas_tok_is_kw(pk, "REDIM")) {
        bool is_redim = bas_tok_is_kw(pk, "REDIM");
        bas_lex_next(&c->lx, NULL);
        bool preserve = false, shared = false;
        for (int pass = 0; pass < 2; pass++) {
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "PRESERVE")) { preserve = true; bas_lex_next(&c->lx, NULL); }
            else if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SHARED")) { shared = true; bas_lex_next(&c->lx, NULL); }
        }
        for (;;) {
            BasTok vn; bas_lex_next(&c->lx, &vn);
            if (vn.kind != TOK_IDENT) break;
            bool is_str = vn.is_str;
            uint8_t ndims = 0U;
            uint8_t lb_mask = 0U;
            bool all_const = true;
            uint64_t est_elems = 1ULL;
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN &&
                       bas_lex_peek(&c->lx)->kind != TOK_EOF) {
                    if (ndims >= 3U) { bc_err(c, "too many array dimensions (max 3)"); return; }
                    const BasTok *bt1 = bas_lex_peek(&c->lx);
                    bool b1_const = (bt1->kind == TOK_NUM);
                    int32_t b1_val = b1_const ? (int32_t)bt1->num : 0;
                    bc_expr(c);
                    const BasTok *after1 = bas_lex_peek(&c->lx);
                    if (after1->kind != TOK_COMMA && after1->kind != TOK_RPAREN &&
                        !bas_tok_is_kw(after1, "TO")) {
                        b1_const = false;
                    }
                    int32_t lo_v = 0, hi_v = b1_val;
                    bool dim_const = b1_const;
                    if (bas_tok_is_kw(after1, "TO")) {
                        bas_lex_next(&c->lx, NULL);
                        const BasTok *bt2 = bas_lex_peek(&c->lx);
                        bool b2_const = (bt2->kind == TOK_NUM);
                        int32_t b2_val = b2_const ? (int32_t)bt2->num : 0;
                        bc_expr(c);
                        const BasTok *after2 = bas_lex_peek(&c->lx);
                        if (after2->kind != TOK_COMMA && after2->kind != TOK_RPAREN) b2_const = false;
                        lo_v = b1_val; hi_v = b2_val;
                        dim_const = b1_const && b2_const;
                        lb_mask |= (uint8_t)(1U << ndims);
                    }
                    if (dim_const && hi_v >= lo_v) {
                        uint32_t cnt = (uint32_t)(hi_v - lo_v) + 1U;
                        if (cnt == 0U || est_elems > (uint64_t)(0x10000000U / cnt)) est_elems = 0x10000000ULL;
                        else est_elems *= (uint64_t)cnt;
                    } else {
                        all_const = false;
                    }
                    ndims++;
                    if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                    else break;
                }
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
                else { bc_err(c, "missing ')' in DIM"); return; }
            }
            bool has_type = false;
            uint32_t type_off = 0U;
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) {
                bas_lex_next(&c->lx, NULL);
                BasTok tn; bas_lex_next(&c->lx, &tn);
                if (bas_tok_is_kw(&tn, "STRING")) {
                    is_str = true;
                    if (bas_lex_peek(&c->lx)->kind == TOK_STAR) {
                        bas_lex_next(&c->lx, NULL);
                        bas_lex_next(&c->lx, NULL); /* skip fixed length */
                    }
                } else if (!bas_tok_is_kw(&tn, "INTEGER") && !bas_tok_is_kw(&tn, "LONG") &&
                           !bas_tok_is_kw(&tn, "SINGLE")  && !bas_tok_is_kw(&tn, "DOUBLE") &&
                           !bas_tok_is_kw(&tn, "ANY")) {
                    has_type = true;
                    type_off = bas_add_str(c->prog, tn.text);
                    if (ndims == 0U) bc_reg_struct_var(c, vn.text);
                }
            }
            if (ndims > 0U) {
                if (all_const) {
                    uint64_t per_elem = is_str ? 36ULL : 8ULL;
                    uint64_t add = est_elems * per_elem;
                    uint64_t tot = (uint64_t)c->prog->est_dim_bytes + add;
                    c->prog->est_dim_bytes = (tot > 0x7FFFFFFFULL) ? 0x7FFFFFFFU : (uint32_t)tot;
                } else if (c->prog->est_dyn_dims < 65535U) {
                    c->prog->est_dyn_dims++;
                }
            }
            uint8_t flags = (uint8_t)((is_str ? 1U : 0U) | (is_redim ? 2U : 0U) |
                                      (preserve ? 4U : 0U) | (has_type ? 8U : 0U) |
                                      (shared ? 16U : 0U) | ((ndims & 3U) << 5) |
                                      (lb_mask ? 0x80U : 0U));
            bas_emit_u8(c->prog, OP_DIM);
            bas_emit_u32(c->prog, bas_add_str(c->prog, vn.text));
            bas_emit_u8(c->prog, flags);
            if (lb_mask) bas_emit_u8(c->prog, lb_mask);
            if (has_type) bas_emit_u32(c->prog, type_off);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* CONST a = expr [, b = expr ...] */
    if (bas_tok_is_kw(pk, "CONST")) {
        bas_lex_next(&c->lx, NULL);
        for (;;) {
            BasLvalInfo lv;
            if (!bc_parse_lvalue_indices(c, &lv)) break;
            if (bas_lex_peek(&c->lx)->kind == TOK_EQ) bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            bc_emit_lvalue_store(c, &lv);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* SWAP a, b */
    if (bas_tok_is_kw(pk, "SWAP")) {
        bas_lex_next(&c->lx, NULL);
        /* Scan past first lvalue to comma at paren depth 0 without emitting bytecode */
        uint32_t p1 = c->lx.pos, l1 = c->lx.line; bool b1 = c->lx.at_bol, h1 = c->lx.has_peek; BasTok pk1 = c->lx.peek;
        int depth = 0;
        while (bas_lex_peek(&c->lx)->kind != TOK_EOF && bas_lex_peek(&c->lx)->kind != TOK_NL) {
            BasTokKind k = bas_lex_peek(&c->lx)->kind;
            if (k == TOK_COLON && depth == 0) break;
            if (k == TOK_COMMA && depth == 0) { bas_lex_next(&c->lx, NULL); break; }
            if (k == TOK_LPAREN) depth++;
            else if (k == TOK_RPAREN && depth > 0) depth--;
            bas_lex_next(&c->lx, NULL);
        }
        uint32_t p2 = c->lx.pos, l2 = c->lx.line; bool b2 = c->lx.at_bol, h2 = c->lx.has_peek; BasTok pk2 = c->lx.peek;
        /* Emit: [lv2_idx..., val(a), lv1_idx..., val(b)] -> store(lv1), store(lv2) */
        BasLvalInfo lv2;
        if (!bc_parse_lvalue_indices(c, &lv2)) { bc_err(c, "expected variable in SWAP"); return; }
        uint32_t pend = c->lx.pos, lend = c->lx.line; bool bend = c->lx.at_bol, hend = c->lx.has_peek; BasTok pkend = c->lx.peek;
        c->lx.pos = p1; c->lx.line = l1; c->lx.at_bol = b1; c->lx.has_peek = h1; c->lx.peek = pk1;
        bc_primary(c); /* push val(a) */
        c->lx.pos = p1; c->lx.line = l1; c->lx.at_bol = b1; c->lx.has_peek = h1; c->lx.peek = pk1;
        BasLvalInfo lv1;
        if (!bc_parse_lvalue_indices(c, &lv1)) { bc_err(c, "expected variable in SWAP"); return; }
        c->lx.pos = p2; c->lx.line = l2; c->lx.at_bol = b2; c->lx.has_peek = h2; c->lx.peek = pk2;
        bc_primary(c); /* push val(b) */
        bc_emit_lvalue_store(c, &lv1);
        bc_emit_lvalue_store(c, &lv2);
        c->lx.pos = pend; c->lx.line = lend; c->lx.at_bol = bend; c->lx.has_peek = hend; c->lx.peek = pkend;
        return;
    }

    /* READ v1 [, v2 ...] */
    if (bas_tok_is_kw(pk, "READ")) {
        bas_lex_next(&c->lx, NULL);
        for (;;) {
            BasLvalInfo lv;
            if (!bc_parse_lvalue_indices(c, &lv)) break;
            bas_emit_u8(c->prog, OP_CMD);
            bas_emit_u8(c->prog, CMD_READ_DATA);
            bas_emit_u8(c->prog, lv.is_str ? 1U : 0U);
            bc_emit_lvalue_store(c, &lv);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* RESTORE [label|line] */
    if (bas_tok_is_kw(pk, "RESTORE")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_RESTORE); bas_emit_u8(c->prog, 0U);
        if (bc_at_stmt_end(c)) bas_emit_u32(c->prog, 0U);
        else bc_emit_target_patch(c, 2U);
        return;
    }

    /* CLS [mode] / LOCATE [r][,[c][,...]] / COLOR [fg][,[bg][,border]] / SLEEP / _LIMIT / DELAY / RANDOMIZE / POKE / BEEP / SOUND / PLAY */
    if (bas_tok_is_kw(pk, "CLS")) {
        bas_lex_next(&c->lx, NULL);
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bc_expr(c);
            bas_emit_u8(c->prog, OP_POP);
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_CLS); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "LOCATE")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t mask = 0U;
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA) { bc_expr(c); mask |= 1U; }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                    bc_expr(c); mask |= 2U;
                }
                /* Consume optional cursor, start, stop args */
                while (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                    bas_lex_next(&c->lx, NULL);
                    if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                        bc_expr(c); bas_emit_u8(c->prog, OP_POP);
                    }
                }
            }
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_LOCATE); bas_emit_u8(c->prog, mask);
        return;
    }
    if (bas_tok_is_kw(pk, "COLOR")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t mask = 0U;
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA) { bc_expr(c); mask |= 1U; }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                    bc_expr(c); mask |= 2U;
                }
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                    bas_lex_next(&c->lx, NULL);
                    if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                        bc_expr(c); bas_emit_u8(c->prog, OP_POP); /* border */
                    }
                }
            }
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_COLOR); bas_emit_u8(c->prog, mask);
        return;
    }
    if (bas_tok_is_kw(pk, "SLEEP")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t has_a = 0U;
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) { bc_expr(c); has_a = 1U; }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SLEEP); bas_emit_u8(c->prog, has_a);
        return;
    }
    if (bas_tok_is_kw_u(pk, "LIMIT")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_LIMIT); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "DELAY")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_DELAY); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "RANDOMIZE")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t has_a = 0U;
        if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) { bc_expr(c); has_a = 1U; }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_RANDOMIZE); bas_emit_u8(c->prog, has_a);
        return;
    }
    if (bas_tok_is_kw(pk, "POKE")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_POKE); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "BEEP")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_BEEP); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "SOUND")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SOUND); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "PLAY")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PLAY); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw_u(pk, "SNDVOL")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SNDVOL); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw_u(pk, "SNDSTOP")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SNDSTOP); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "KILL")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_KILL); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "WAIT")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* port */
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* and_mask */
        uint8_t has_x = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) { bas_lex_next(&c->lx, NULL); bc_expr(c); has_x = 1U; }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_WAIT); bas_emit_u8(c->prog, has_x);
        return;
    }

    /* File I/O: OPEN / CLOSE / SEEK / BSAVE / BLOAD / INPUT */
    if (bas_tok_is_kw(pk, "OPEN")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* path$ */
        uint8_t mode = 5U; /* QBasic default OPEN without FOR is RANDOM */
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "FOR")) {
            bas_lex_next(&c->lx, NULL);
            BasTok mt; bas_lex_next(&c->lx, &mt);
            if (bas_tok_is_kw(&mt, "INPUT")) mode = 1U;
            else if (bas_tok_is_kw(&mt, "OUTPUT")) mode = 2U;
            else if (bas_tok_is_kw(&mt, "APPEND")) mode = 3U;
            else if (bas_tok_is_kw(&mt, "BINARY")) mode = 4U;
            else if (bas_tok_is_kw(&mt, "RANDOM")) mode = 5U;
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "ACCESS")) {
            bas_lex_next(&c->lx, NULL);
            bas_lex_next(&c->lx, NULL);
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "WRITE")) bas_lex_next(&c->lx, NULL);
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SHARED") || bas_tok_is_kw(bas_lex_peek(&c->lx), "LOCK")) {
            bas_lex_next(&c->lx, NULL);
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "READ") || bas_tok_is_kw(bas_lex_peek(&c->lx), "WRITE")) bas_lex_next(&c->lx, NULL);
        }
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "AS")) bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* slot */
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "LEN")) {
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind == TOK_EQ) bas_lex_next(&c->lx, NULL);
            bc_expr(c);
        } else {
            bas_emit_push_num(c->prog, 128.0);
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_OPEN); bas_emit_u8(c->prog, mode);
        return;
    }
    if (bas_tok_is_kw(pk, "CLOSE")) {
        bas_lex_next(&c->lx, NULL);
        if (bc_at_stmt_end(c) || bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_CLOSE); bas_emit_u8(c->prog, 0U);
        } else {
            while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                if (bas_lex_peek(&c->lx)->kind == TOK_HASH) bas_lex_next(&c->lx, NULL);
                bc_expr(c);
                bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_CLOSE); bas_emit_u8(c->prog, 1U);
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                else break;
            }
        }
        return;
    }
    if (bas_tok_is_kw(pk, "SEEK")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SEEK); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "BSAVE")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_BSAVE); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "BLOAD")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        uint8_t ho = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) { bas_lex_next(&c->lx, NULL); bc_expr(c); ho = 1U; }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_BLOAD); bas_emit_u8(c->prog, ho);
        return;
    }
    if (bas_tok_is_kw(pk, "INPUT")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* slot */
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            for (;;) {
                BasLvalInfo lv;
                if (!bc_parse_lvalue_indices(c, &lv)) break;
                bas_emit_u8(c->prog, OP_DUP);
                bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_INPUT_FILE);
                bas_emit_u8(c->prog, lv.is_str ? 1U : 0U);
                bc_emit_lvalue_store(c, &lv);
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                else break;
            }
            bas_emit_u8(c->prog, OP_POP);
            return;
        }
        /* Keyboard INPUT [;]["prompt";|,] var1 [, var2 ...] */
        if (bas_lex_peek(&c->lx)->kind == TOK_SEMI) bas_lex_next(&c->lx, NULL);
        bool show_q = true;
        if (bas_lex_peek(&c->lx)->kind == TOK_STR) {
            bc_expr(c);
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PRINT_VAL); bas_emit_u8(c->prog, 0U);
            if (bas_lex_peek(&c->lx)->kind == TOK_SEMI) { bas_lex_next(&c->lx, NULL); show_q = true; }
            else if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) { bas_lex_next(&c->lx, NULL); show_q = false; }
        }
        if (show_q) {
            bas_emit_u8(c->prog, OP_PUSH_STR); bas_emit_u32(c->prog, bas_add_str(c->prog, "? "));
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PRINT_VAL); bas_emit_u8(c->prog, 0U);
        }
        for (;;) {
            BasLvalInfo lv;
            if (!bc_parse_lvalue_indices(c, &lv)) break;
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_INPUT_KEY);
            bas_emit_u8(c->prog, lv.is_str ? 1U : 0U);
            bc_emit_lvalue_store(c, &lv);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        return;
    }

    /* Graphics: SCREEN / PCOPY / _DISPLAY / _AUTODISPLAY / PALETTE / OUT / PSET / PRESET / LINE / CIRCLE / PAINT / DRAW / _PRINTSTRING / GET / PUT / WINDOW / VIEW */
    if (bas_tok_is_kw(pk, "SCREEN")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t argc = 0U;
        while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE") && argc < 4U) {
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_emit_push_num(c->prog, 0.0);
            } else {
                bc_expr(c);
            }
            argc++;
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            else break;
        }
        c->prog->est_uses_gfx = 1U;
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_SCREEN); bas_emit_u8(c->prog, argc);
        return;
    }
    if (bas_tok_is_kw(pk, "PCOPY")) {
        bas_lex_next(&c->lx, NULL);
        while (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PCOPY); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw_u(pk, "DISPLAY")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_DISPLAY); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw_u(pk, "AUTODISPLAY")) {
        bas_lex_next(&c->lx, NULL);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_AUTODISPLAY); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "PALETTE") || bas_tok_is_kw_u(pk, "PALETTECOLOR")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "USING")) {
            bas_lex_next(&c->lx, NULL);
            BasTok an; bas_lex_next(&c->lx, &an);
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind != TOK_RPAREN) bc_expr(c);
                else bas_emit_push_num(c->prog, 0.0);
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            } else {
                bas_emit_push_num(c->prog, 0.0);
            }
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PALETTE_USING); bas_emit_u8(c->prog, 0U);
            bas_emit_u32(c->prog, bas_add_str(c->prog, an.text));
            return;
        }
        if (bc_at_stmt_end(c) || bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PALETTE); bas_emit_u8(c->prog, 0U);
        } else {
            bc_expr(c);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PALETTE); bas_emit_u8(c->prog, 1U);
        }
        return;
    }
    if (bas_tok_is_kw(pk, "OUT")) {
        bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_OUT); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "PSET") || bas_tok_is_kw(pk, "PRESET")) {
        uint8_t flags = bas_tok_is_kw(pk, "PRESET") ? 1U : 0U;
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); flags |= 4U; }
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c);
            flags |= 2U;
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PSET); bas_emit_u8(c->prog, flags);
        return;
    }
    if (bas_tok_is_kw(pk, "LINE")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "INPUT")) {
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
                bas_lex_next(&c->lx, NULL);
                bc_expr(c); /* slot */
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
                BasLvalInfo lv;
                if (bc_parse_lvalue_indices(c, &lv)) {
                    bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_INPUT_FILE); bas_emit_u8(c->prog, 3U);
                    bc_emit_lvalue_store(c, &lv);
                }
            } else {
                if (bas_lex_peek(&c->lx)->kind == TOK_SEMI) bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_STR) {
                    bc_expr(c);
                    bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PRINT_VAL); bas_emit_u8(c->prog, 0U);
                    if (bas_lex_peek(&c->lx)->kind == TOK_SEMI || bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                        bas_lex_next(&c->lx, NULL);
                    }
                }
                BasLvalInfo lv;
                if (bc_parse_lvalue_indices(c, &lv)) {
                    bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_INPUT_KEY); bas_emit_u8(c->prog, 3U);
                    bc_emit_lvalue_store(c, &lv);
                }
            }
            return;
        }
        uint8_t flags = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) {
            /* LINE -[STEP](x2, y2) draws from current graphics cursor */
            flags |= 8U;
        } else {
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); flags |= 16U; }
            bc_coord_pair(c);
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); flags |= 32U; }
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                bc_expr(c);
                flags |= 1U;
            }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_IDENT) {
                    BasTok bf; bas_lex_next(&c->lx, &bf);
                    if (bas_tok_is_kw(&bf, "BF")) flags |= 4U;
                    else if (bas_tok_is_kw(&bf, "B")) flags |= 2U;
                }
                /* Optional 4th arg: line style% */
                if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                    bas_lex_next(&c->lx, NULL);
                    if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                        bc_expr(c); bas_emit_u8(c->prog, OP_POP);
                    }
                }
            }
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_LINE); bas_emit_u8(c->prog, flags);
        return;
    }
    if (bas_tok_is_kw(pk, "CIRCLE")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t mask = 0U;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); mask |= 16U; }
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c); /* r */
        for (int opt = 0; opt < 4; opt++) {
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA) break;
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) {
                bc_expr(c);
                mask |= (uint8_t)(1U << opt);
            }
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_CIRCLE); bas_emit_u8(c->prog, mask);
        return;
    }
    if (bas_tok_is_kw(pk, "PAINT")) {
        bas_lex_next(&c->lx, NULL);
        uint8_t mask = 0U;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); mask |= 4U; }
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
            bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA && !bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) { bc_expr(c); mask |= 1U; }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
                bas_lex_next(&c->lx, NULL);
                if (!bc_at_stmt_end(c) && !bas_tok_is_kw(bas_lex_peek(&c->lx), "ELSE")) { bc_expr(c); mask |= 2U; }
            }
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PAINT); bas_emit_u8(c->prog, mask);
        return;
    }
    if (bas_tok_is_kw(pk, "DRAW")) {
        bas_lex_next(&c->lx, NULL); bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_DRAW); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw_u(pk, "PRINTSTRING")) {
        bas_lex_next(&c->lx, NULL);
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        bc_expr(c);
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PRINTSTRING); bas_emit_u8(c->prog, 0U);
        return;
    }
    if (bas_tok_is_kw(pk, "GET")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* slot */
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            uint8_t flags = 0U;
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA) { bc_expr(c); flags |= 2U; }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            /* Load current var value (needed for string length) then store read value */
            uint32_t sp = c->lx.pos, sl = c->lx.line; bool sb = c->lx.at_bol, sh = c->lx.has_peek; BasTok spk = c->lx.peek;
            bc_primary(c);
            c->lx.pos = sp; c->lx.line = sl; c->lx.at_bol = sb; c->lx.has_peek = sh; c->lx.peek = spk;
            BasLvalInfo lv;
            if (bc_parse_lvalue_indices(c, &lv)) {
                if (lv.ndims == 0U && bc_is_struct_var(c, lv.name)) {
                    bc_err(c, "unsupported: binary GET on whole TYPE");
                    return;
                }
                if (lv.is_str) flags |= 1U;
                flags |= (uint8_t)((lv.ndims & 3U) << 2);
                bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_GET_FILE); bas_emit_u8(c->prog, flags);
                bc_emit_lvalue_store(c, &lv);
            }
            return;
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN || bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) {
            uint8_t sflags = 0U;
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); sflags |= 1U; }
            bc_coord_pair(c);
            if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) bas_lex_next(&c->lx, NULL);
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); sflags |= 2U; }
            bc_coord_pair(c);
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            BasTok an; bas_lex_next(&c->lx, &an);
            if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
                bas_lex_next(&c->lx, NULL);
                while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN && bas_lex_peek(&c->lx)->kind != TOK_EOF) bas_lex_next(&c->lx, NULL);
                if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
            }
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_GET_SPRITE); bas_emit_u8(c->prog, sflags);
            bas_emit_u32(c->prog, bas_add_str(c->prog, an.text));
            return;
        }
        /* C64 compat: GET var$ */
        BasLvalInfo lv;
        if (bc_parse_lvalue_indices(c, &lv)) {
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_GET_KEY_C64); bas_emit_u8(c->prog, 0U);
            bc_emit_lvalue_store(c, &lv);
        }
        return;
    }
    if (bas_tok_is_kw(pk, "PUT")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_HASH) {
            bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* slot */
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            uint8_t hp = 0U;
            if (bas_lex_peek(&c->lx)->kind != TOK_COMMA) { bc_expr(c); hp = 1U; }
            if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
            bc_expr(c); /* val */
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PUT_FILE); bas_emit_u8(c->prog, hp);
            return;
        }
        uint8_t step_bit = 0U;
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "STEP")) { bas_lex_next(&c->lx, NULL); step_bit = 0x10U; }
        bc_coord_pair(c);
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) bas_lex_next(&c->lx, NULL);
        BasTok an; bas_lex_next(&c->lx, &an);
        if (bas_lex_peek(&c->lx)->kind == TOK_LPAREN) {
            bas_lex_next(&c->lx, NULL);
            while (bas_lex_peek(&c->lx)->kind != TOK_RPAREN && bas_lex_peek(&c->lx)->kind != TOK_EOF) bas_lex_next(&c->lx, NULL);
            if (bas_lex_peek(&c->lx)->kind == TOK_RPAREN) bas_lex_next(&c->lx, NULL);
        }
        uint8_t mode = 0U;
        if (bas_lex_peek(&c->lx)->kind == TOK_COMMA) {
            bas_lex_next(&c->lx, NULL);
            BasTok mt; bas_lex_next(&c->lx, &mt);
            if (bas_tok_is_kw(&mt, "PSET")) mode = 1U;
            else if (bas_tok_is_kw(&mt, "OR")) mode = 2U;
            else if (bas_tok_is_kw(&mt, "AND")) mode = 3U;
            else if (bas_tok_is_kw(&mt, "PRESET")) mode = 4U;
        }
        bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_PUT_SPRITE); bas_emit_u8(c->prog, (uint8_t)(mode | step_bit));
        bas_emit_u32(c->prog, bas_add_str(c->prog, an.text));
        return;
    }
    if (bas_tok_is_kw(pk, "WINDOW")) {
        bas_lex_next(&c->lx, NULL);
        if (bc_at_stmt_end(c)) {
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_WINDOW); bas_emit_u8(c->prog, 0U);
        } else {
            uint8_t mode = 1U;
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SCREEN")) { mode = 2U; bas_lex_next(&c->lx, NULL); }
            bc_coord_pair(c);
            if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) bas_lex_next(&c->lx, NULL);
            bc_coord_pair(c);
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_WINDOW); bas_emit_u8(c->prog, mode);
        }
        return;
    }
    if (bas_tok_is_kw(pk, "VIEW")) {
        bas_lex_next(&c->lx, NULL);
        if (bas_tok_is_kw(bas_lex_peek(&c->lx), "PRINT")) { bc_skip_to_eol(c); return; }
        if (bc_at_stmt_end(c)) {
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_VIEW); bas_emit_u8(c->prog, 0U);
        } else {
            if (bas_tok_is_kw(bas_lex_peek(&c->lx), "SCREEN")) bas_lex_next(&c->lx, NULL);
            bc_coord_pair(c);
            if (bas_lex_peek(&c->lx)->kind == TOK_MINUS) bas_lex_next(&c->lx, NULL);
            bc_coord_pair(c);
            bas_emit_u8(c->prog, OP_CMD); bas_emit_u8(c->prog, CMD_VIEW); bas_emit_u8(c->prog, 1U);
        }
        return;
    }

    /* Bare SUB call: SubName [arg1, arg2 ...] */
    {
        int32_t sidx = bas_prog_find_proc(c->prog, pk->text, false);
        if (sidx >= 0) {
            bas_lex_next(&c->lx, NULL);
            bc_emit_proc_call(c, sidx, false, false);
            return;
        }
    }

    /* [LET] lvalue = expr */
    if (bas_tok_is_kw(pk, "LET")) bas_lex_next(&c->lx, NULL);
    BasLvalInfo lv;
    if (!bc_parse_lvalue_indices(c, &lv)) { bc_err(c, "syntax error"); return; }
    if (lv.ndims == 0U && bc_is_struct_var(c, lv.name)) {
        bc_err(c, "unsupported: whole-struct assignment");
        return;
    }
    if (bas_lex_peek(&c->lx)->kind != TOK_EQ) { bc_err(c, "expected '='"); return; }
    bas_lex_next(&c->lx, NULL);
    bc_expr(c);
    bc_emit_lvalue_store(c, &lv);
}

/* Pre-scan source to register all SUB/FUNCTION names (so forward calls resolve cleanly) */
static void bc_prescan_procs(BasComp *c, const char *src, uint32_t src_len) {
    BasLex lx;
    bas_lex_init(&lx, src, src_len);
    bool bol = true;
    while (bas_lex_peek(&lx)->kind != TOK_EOF) {
        BasTok t; bas_lex_next(&lx, &t);
        if (t.kind == TOK_NL) { bol = true; continue; }
        if (bol && (bas_tok_is_kw(&t, "SUB") || bas_tok_is_kw(&t, "FUNCTION"))) {
            bool is_func = bas_tok_is_kw(&t, "FUNCTION");
            if (bas_lex_peek(&lx)->kind == TOK_IDENT) {
                BasTok pn; bas_lex_next(&lx, &pn);
                (void)bas_prog_add_proc(c->prog, pn.text, is_func, pn.is_str, false);
            }
        }
        bol = (t.kind == TOK_COLON);
    }
}

static bool bas_compile_source(const char *src, uint32_t src_len, bool optimize, BasProg *out, char err_out[80]) {
    s_ms->memset(out, 0, sizeof(*out));
    out->src_len   = src_len;
    out->src_fnv1a = bas_fnv1a((const uint8_t *)src, src_len);
    out->optimized = optimize;

    BasComp *c = (BasComp *)s_heap->zalloc((uint32_t)sizeof(BasComp), s_owner_tid);
    if (!c) {
        if (err_out) { int p = 0; s_ms->sb_append(err_out, &p, 80, "BASIC compile failed (out of memory)"); }
        return false;
    }
    c->prog = out;
    bc_prescan_procs(c, src, src_len);
    bas_lex_init(&c->lx, src, src_len);

    while (!c->failed && bas_lex_peek(&c->lx)->kind != TOK_EOF) {
        while (bas_lex_peek(&c->lx)->kind == TOK_NL) bas_lex_next(&c->lx, NULL);
        if (bas_lex_peek(&c->lx)->kind == TOK_EOF) break;

        uint32_t src_line = bas_lex_peek(&c->lx)->line;
        int32_t  line_num = -1;
        uint32_t line_bc  = out->code_len;

        /* Optional leading line number (GW-BASIC / C64 BASIC v2) */
        if (bas_lex_peek(&c->lx)->kind == TOK_NUM) {
            BasTok ln; bas_lex_next(&c->lx, &ln);
            line_num = (int32_t)ln.num;
        } else if (bas_lex_peek(&c->lx)->kind == TOK_IDENT) {
            /* Optional QBasic label (Label:) */
            uint32_t sp = c->lx.pos, sl = c->lx.line; bool sb = c->lx.at_bol, sh = c->lx.has_peek; BasTok spk = c->lx.peek;
            BasTok lbl; bas_lex_next(&c->lx, &lbl);
            if (bas_lex_peek(&c->lx)->kind == TOK_COLON) {
                bas_lex_next(&c->lx, NULL);
                bc_add_label(c, lbl.text, line_bc);
            } else {
                c->lx.pos = sp; c->lx.line = sl; c->lx.at_bol = sb; c->lx.has_peek = sh; c->lx.peek = spk;
            }
        }
        bas_prog_add_line(out, line_bc, src_line, line_num);

        /* Compile colon-separated statements on this line */
        while (!c->failed && bas_lex_peek(&c->lx)->kind != TOK_NL && bas_lex_peek(&c->lx)->kind != TOK_EOF) {
            if (bas_lex_peek(&c->lx)->kind == TOK_COLON) { bas_lex_next(&c->lx, NULL); continue; }
            /* Emit OP_LINE marker with next_stmt_pc patched right after statement */
            bas_emit_u8(out, OP_LINE);
            bas_emit_u32(out, src_line);
            bas_emit_i32(out, line_num);
            uint32_t nxt_patch = out->code_len;
            bas_emit_u32(out, 0U);
            bc_stmt(c);
            bas_patch_u32(out, nxt_patch, out->code_len);
        }
        if (bas_lex_peek(&c->lx)->kind == TOK_NL) bas_lex_next(&c->lx, NULL);
    }
    if (!c->failed) {
        if (c->if_sp > 0U) bc_err(c, "unclosed IF block");
        else if (c->for_sp > 0U) bc_err(c, "unclosed FOR loop");
        else if (c->loop_sp > 0U) bc_err(c, "unclosed DO/WHILE loop");
        else if (c->sel_sp > 0U) bc_err(c, "unclosed SELECT CASE");
        else if (c->proc_sp > 0U) bc_err(c, "unclosed SUB/FUNCTION");
    }
    bas_emit_u8(out, OP_HALT);

    /* Resolve all forward label / line-number patches */
    for (uint32_t i = 0; i < c->patch_cnt && !c->failed; i++) {
        const BasJumpPatch *jp = &c->patches[i];
        bool found = false;
        uint32_t target_bc = 0U, target_data = 0U;
        if (jp->line_num >= 0) {
            for (uint32_t k = 0; k < out->line_cnt; k++) {
                if (out->lines[k].line_num == jp->line_num) {
                    target_bc = out->lines[k].bc_off;
                    found = true;
                    break;
                }
            }
            if (found && jp->kind == 2U) {
                for (uint32_t d = 0; d < out->data_cnt; d++) {
                    if (out->data_items[d].bc_off >= target_bc) { target_data = d; break; }
                }
            }
        } else {
            for (uint32_t k = 0; k < c->label_cnt; k++) {
                if (s_ms->strcasecmp(c->labels[k].name, jp->label) == 0) {
                    target_bc   = c->labels[k].bc_off;
                    target_data = c->labels[k].data_idx;
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            bc_err(c, "undefined jump target");
        } else if (jp->kind == 1U) {
            bas_patch_i32(out, jp->patch_off, (int32_t)target_bc);
        } else if (jp->kind == 2U) {
            bas_patch_u32(out, jp->patch_off, target_data);
        } else {
            bas_patch_u32(out, jp->patch_off, target_bc);
        }
    }

    bool ok = !c->failed;
    if (!ok && err_out) s_ms->memcpy(err_out, c->err, 80);
    if (c->labels)  s_heap->free(c->labels);
    if (c->patches) s_heap->free(c->patches);
    s_heap->free(c);
    if (!ok) bas_prog_free(out);
    return ok;
}

/* =========================================================================
 * .BSC v4 Compiled Bytecode Cache Save / Load
 * ========================================================================= */

static bool bas_bsc_try_load(const char *bas_path, uint32_t src_len, uint32_t src_hash, BasProg *out) {
    if (!bas_path || !bas_path[0] || !s_host->fs_read_raw_file) return false;
    char bsc_path[96];
    bas_make_bsc_path(bas_path, bsc_path);

    uint32_t got = 0U;
    uint8_t *buf = bas_read_file_dyn(bsc_path, &got);
    if (!buf || got < (uint32_t)sizeof(BscV4Header)) {
        if (buf) s_heap->free(buf);
        return false;
    }

    BscV4Header h;
    s_ms->memcpy(&h, buf, sizeof(h));
    if (h.magic != BAS_BSC_MAGIC || h.version != BAS_BSC_VERSION ||
        h.src_len != src_len || h.src_fnv1a != src_hash) {
        s_heap->free(buf);
        return false;
    }

    uint32_t body_got = got - (uint32_t)sizeof(BscV4Header);
    if (h.num_cnt  > body_got / (uint32_t)sizeof(double) ||
        h.proc_cnt > body_got / (uint32_t)sizeof(BasProcMeta) ||
        h.data_cnt > body_got / (uint32_t)sizeof(BasDataItem) ||
        h.line_cnt > body_got / (uint32_t)sizeof(BasLineEntry) ||
        h.code_len > body_got || h.str_len > body_got) {
        s_heap->free(buf);
        return false;
    }
    uint32_t nb = h.num_cnt  * (uint32_t)sizeof(double);
    uint32_t pb = h.proc_cnt * (uint32_t)sizeof(BasProcMeta);
    uint32_t db = h.data_cnt * (uint32_t)sizeof(BasDataItem);
    uint32_t lb = h.line_cnt * (uint32_t)sizeof(BasLineEntry);
    uint32_t rem = body_got;
    if (h.code_len > rem) { s_heap->free(buf); return false; } rem -= h.code_len;
    if (nb > rem)         { s_heap->free(buf); return false; } rem -= nb;
    if (h.str_len > rem)  { s_heap->free(buf); return false; } rem -= h.str_len;
    if (pb > rem)         { s_heap->free(buf); return false; } rem -= pb;
    if (db > rem)         { s_heap->free(buf); return false; } rem -= db;
    if (lb != rem)        { s_heap->free(buf); return false; }

    /* Validate string pool NUL termination & metadata bounds before allocating */
    uint32_t off = (uint32_t)sizeof(BscV4Header);
    uint32_t str_sec_off  = off + h.code_len + nb;
    uint32_t proc_sec_off = str_sec_off + h.str_len;
    uint32_t data_sec_off = proc_sec_off + pb;
    uint32_t line_sec_off = data_sec_off + db;
    if (h.str_len > 0U && buf[str_sec_off + h.str_len - 1U] != 0U) {
        s_heap->free(buf);
        return false;
    }
    for (uint32_t i = 0; i < h.proc_cnt; i++) {
        BasProcMeta pm;
        s_ms->memcpy(&pm, buf + proc_sec_off + i * (uint32_t)sizeof(BasProcMeta), sizeof(pm));
        if (pm.entry_pc >= h.code_len || pm.param_cnt > BAS_MAX_PARAMS) {
            s_heap->free(buf); return false;
        }
        for (uint8_t j = 0; j < pm.param_cnt; j++) {
            if (h.str_len == 0U || pm.param_name_off[j] >= h.str_len) {
                s_heap->free(buf); return false;
            }
        }
    }
    for (uint32_t i = 0; i < h.data_cnt; i++) {
        BasDataItem di;
        s_ms->memcpy(&di, buf + data_sec_off + i * (uint32_t)sizeof(BasDataItem), sizeof(di));
        if (di.is_str && (h.str_len == 0U || di.str_off >= h.str_len)) {
            s_heap->free(buf); return false;
        }
    }
    for (uint32_t i = 0; i < h.line_cnt; i++) {
        BasLineEntry le;
        s_ms->memcpy(&le, buf + line_sec_off + i * (uint32_t)sizeof(BasLineEntry), sizeof(le));
        if (le.bc_off > h.code_len) {
            s_heap->free(buf); return false;
        }
    }

    s_ms->memset(out, 0, sizeof(*out));
    if (h.code_len > 0U) {
        out->code = (uint8_t *)s_heap->alloc(h.code_len, s_owner_tid);
        if (!out->code) { s_heap->free(buf); return false; }
        s_ms->memcpy(out->code, buf + off, h.code_len); off += h.code_len;
    }
    if (nb > 0U) {
        out->num_pool = (double *)s_heap->alloc(nb, s_owner_tid);
        if (!out->num_pool) { bas_prog_free(out); s_heap->free(buf); return false; }
        s_ms->memcpy(out->num_pool, buf + off, nb); off += nb;
    }
    if (h.str_len > 0U) {
        out->str_pool = (char *)s_heap->alloc(h.str_len, s_owner_tid);
        if (!out->str_pool) { bas_prog_free(out); s_heap->free(buf); return false; }
        s_ms->memcpy(out->str_pool, buf + off, h.str_len); off += h.str_len;
    }
    if (pb > 0U) {
        out->procs = (BasProcMeta *)s_heap->alloc(pb, s_owner_tid);
        if (!out->procs) { bas_prog_free(out); s_heap->free(buf); return false; }
        s_ms->memcpy(out->procs, buf + off, pb); off += pb;
    }
    if (db > 0U) {
        out->data_items = (BasDataItem *)s_heap->alloc(db, s_owner_tid);
        if (!out->data_items) { bas_prog_free(out); s_heap->free(buf); return false; }
        s_ms->memcpy(out->data_items, buf + off, db); off += db;
    }
    if (lb > 0U) {
        out->lines = (BasLineEntry *)s_heap->alloc(lb, s_owner_tid);
        if (!out->lines) { bas_prog_free(out); s_heap->free(buf); return false; }
        s_ms->memcpy(out->lines, buf + off, lb);
    }
    s_heap->free(buf);

    out->code_len   = h.code_len; out->code_cap = h.code_len;
    out->num_cnt    = h.num_cnt;  out->num_cap  = h.num_cnt;
    out->str_len    = h.str_len;  out->str_cap  = h.str_len;
    out->proc_cnt   = h.proc_cnt; out->proc_cap = h.proc_cnt;
    out->data_cnt   = h.data_cnt; out->data_cap = h.data_cnt;
    out->line_cnt   = h.line_cnt; out->line_cap = h.line_cnt;
    out->src_len    = h.src_len;
    out->src_fnv1a  = h.src_fnv1a;
    out->optimized  = true;
    out->from_cache = true;
    return true;
}

static void bas_bsc_save(const char *bas_path, const BasProg *prog) {
    if (!bas_path || !bas_path[0] || !prog || !s_host->fs_write_raw_file) return;
    if (bas_path[1] == ':') {
        char d = s_ms->toupper(bas_path[0]);
        if (d == 'A' || d == 'B') return;
    }
    char bsc_path[96];
    bas_make_bsc_path(bas_path, bsc_path);

    uint32_t nb = prog->num_cnt  * (uint32_t)sizeof(double);
    uint32_t pb = prog->proc_cnt * (uint32_t)sizeof(BasProcMeta);
    uint32_t db = prog->data_cnt * (uint32_t)sizeof(BasDataItem);
    uint32_t lb = prog->line_cnt * (uint32_t)sizeof(BasLineEntry);
    uint32_t total = (uint32_t)sizeof(BscV4Header) + prog->code_len + nb + prog->str_len + pb + db + lb;
    uint8_t *buf = (uint8_t *)s_heap->alloc(total, s_owner_tid);
    if (!buf) return;

    BscV4Header h;
    h.magic     = BAS_BSC_MAGIC;
    h.version   = BAS_BSC_VERSION;
    h.src_len   = prog->src_len;
    h.src_fnv1a = prog->src_fnv1a;
    h.code_len  = prog->code_len;
    h.num_cnt   = prog->num_cnt;
    h.str_len   = prog->str_len;
    h.proc_cnt  = prog->proc_cnt;
    h.data_cnt  = prog->data_cnt;
    h.line_cnt  = prog->line_cnt;

    uint32_t off = 0U;
    s_ms->memcpy(buf + off, &h, sizeof(h)); off += (uint32_t)sizeof(h);
    if (prog->code_len > 0U && prog->code)       { s_ms->memcpy(buf + off, prog->code, prog->code_len); off += prog->code_len; }
    if (nb > 0U && prog->num_pool)               { s_ms->memcpy(buf + off, prog->num_pool, nb); off += nb; }
    if (prog->str_len > 0U && prog->str_pool)    { s_ms->memcpy(buf + off, prog->str_pool, prog->str_len); off += prog->str_len; }
    if (pb > 0U && prog->procs)                  { s_ms->memcpy(buf + off, prog->procs, pb); off += pb; }
    if (db > 0U && prog->data_items)             { s_ms->memcpy(buf + off, prog->data_items, db); off += db; }
    if (lb > 0U && prog->lines)                  { s_ms->memcpy(buf + off, prog->lines, lb); }

    if (s_host->fs_bg_write_file) {
        (void)s_host->fs_bg_write_file(bsc_path, buf, total);
    } else {
        (void)s_host->fs_write_raw_file(bsc_path, buf, total);
    }
    s_heap->free(buf);
}
