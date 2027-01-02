/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: Stack-Based Bytecode VM
 *   - Pure O(1) bytecode dispatch (no string re-parsing inside loops)
 *   - Heap-allocated BasVm & operand stack (zero 16 KB VT stack pressure)
 *   - BYREF parameter passing, struct arrays, 3D REDIM PRESERVE, ON ERROR
 * ========================================================================= */

static void bas_vm_error_code(BasVm *vm, int32_t code, const char *msg) {
    if (vm->had_error) return;
    if (vm->err_handler >= 0 && !vm->in_err_handler) {
        vm->in_err_handler = true;
        vm->err_stmt_pc = vm->cur_stmt_pc;
        vm->err_next_pc = vm->next_stmt_pc;
        vm->last_err = code;
        vm->last_erl = (vm->cur_line_num >= 0) ? (uint32_t)vm->cur_line_num : vm->cur_src_line;
        vm->pc = (uint32_t)vm->err_handler;
        vm->err_jumped = true;
        return;
    }
    vm->had_error = true;
    vm->halted    = true;
    int p = 0;
    vm->err_msg[0] = 0;
    s_ms->sb_append(vm->err_msg, &p, (int)sizeof(vm->err_msg), "BASIC error");
    if (vm->cur_src_line > 0U) {
        s_ms->sb_append(vm->err_msg, &p, (int)sizeof(vm->err_msg), " at line ");
        s_ms->sb_u32(vm->err_msg, &p, (int)sizeof(vm->err_msg), vm->cur_src_line);
    }
    s_ms->sb_append(vm->err_msg, &p, (int)sizeof(vm->err_msg), ": ");
    s_ms->sb_append(vm->err_msg, &p, (int)sizeof(vm->err_msg), msg ? msg : "runtime error");
}

static void bas_vm_error(BasVm *vm, const char *msg) {
    int32_t code = 5;
    if (msg) {
        if (s_ms->strcasecmp(msg, "division by zero") == 0) code = 11;
        else if (s_ms->strcasecmp(msg, "subscript out of range") == 0) code = 9;
        else if (s_ms->strcasecmp(msg, "file not found") == 0) code = 53;
        else if (s_ms->strcasecmp(msg, "out of memory") == 0) code = 7;
        else if (s_ms->strcasecmp(msg, "out of DATA") == 0) code = 4;
    }
    bas_vm_error_code(vm, code, msg);
}

static bool bas_is_abort_key(uint16_t k) {
    return (k == KEY_CTRL_ALT_DEL || k == 3U);
}

static bool bas_poll_abort(BasVm *vm) {
    if (!vm || vm->aborted) return vm ? vm->aborted : false;
    if (vm->pending_key && bas_is_abort_key(vm->pending_key)) {
        vm->pending_key = 0U; vm->aborted = true; vm->halted = true; return true;
    }
    if (s_host && s_host->kbd_try_getkey) {
        uint16_t k = 0U;
        if (s_host->kbd_try_getkey(&k)) {
            if (bas_is_abort_key(k)) { vm->aborted = true; vm->halted = true; return true; }
            if (vm->pending_key == 0U) vm->pending_key = k;
        }
    }
    return false;
}

static bool bas_next_key_nonblock(BasVm *vm, uint16_t *out) {
    if (vm->pending_key) {
        uint16_t k = vm->pending_key;
        vm->pending_key = 0U;
        if (bas_is_abort_key(k)) { vm->aborted = true; vm->halted = true; return false; }
        *out = k; return true;
    }
    if (s_host && s_host->kbd_try_getkey) {
        uint16_t k = 0U;
        if (s_host->kbd_try_getkey(&k)) {
            if (bas_is_abort_key(k)) { vm->aborted = true; vm->halted = true; return false; }
            *out = k; return true;
        }
    }
    return false;
}

static void bas_sleep_ms(BasVm *vm, uint32_t ms, bool break_on_any_key) {
    if (vm->gfx_active && vm->gfx_is_vga12 && !vm->gfx_double_buf && s_v12 && s_v12->flip) {
        s_v12->flip();
    }
    uint32_t rem = ms;
    while (rem > 0U && !vm->aborted && !vm->halted) {
        if (bas_poll_abort(vm)) return;
        if (break_on_any_key && vm->pending_key) { vm->pending_key = 0U; return; }
        uint32_t chunk = (rem > 20U) ? 20U : rem;
        if (s_host && s_host->k_delay_ms) s_host->k_delay_ms(chunk);
        rem -= chunk;
    }
}

static void bas_read_key_str(BasVm *vm, char out[BAS_MAX_STR_LEN], bool qbasic_ext) {
    if (vm->gfx_active && vm->gfx_is_vga12 && !vm->gfx_double_buf && s_v12 && s_v12->flip) {
        s_v12->flip();
    }
    out[0] = 0;
    uint16_t k = 0U;
    if (!bas_next_key_nonblock(vm, &k)) {
        if (s_host && s_host->sched_yield) s_host->sched_yield();
        return;
    }
    if (k < 256U) { out[0] = (char)k; out[1] = 0; }
    else if (qbasic_ext) {
        out[0] = ' ';
        if (k == KEY_UP)         out[0] = 'H';
        else if (k == KEY_DOWN)  out[0] = 'P';
        else if (k == KEY_LEFT)  out[0] = 'K';
        else if (k == KEY_RIGHT) out[0] = 'M';
        out[1] = 0;
    }
}

static char *bas_strdup_n(const char *s, uint32_t n) {
    char *p = (char *)s_heap->alloc(n + 1U, s_owner_tid);
    if (!p) return NULL;
    if (n > 0U && s) s_ms->memcpy(p, s, n);
    p[n] = 0;
    return p;
}

static char *bas_strdup(const char *s) {
    return bas_strdup_n(s, s ? (uint32_t)s_ms->strlen(s) : 0U);
}

static uint32_t bas_arr_total(const BasArr *a) {
    return a->dim1 * (a->dim2 ? a->dim2 : 1U) * (a->dim3 ? a->dim3 : 1U);
}

static bool bas_apply_defstr(const BasVm *vm, const char *up, int len, bool is_str) {
    if (!is_str && len > 0 && up[0] >= 'A' && up[0] <= 'Z') {
        char last = up[len - 1];
        if (last != '%' && last != '&' && last != '!' && last != '#' && last != '$') {
            if (vm->def_str[up[0] - 'A']) return true;
        }
    }
    return is_str;
}

static int32_t bas_var_find_in(BasVar *arr, uint32_t cnt, const char *up) {
    for (uint32_t k = 0; k < cnt; k++) {
        if (s_ms->strcasecmp(arr[k].name, up) == 0) return (int32_t)k;
    }
    return -1;
}

static int32_t bas_var_add_global(BasVm *vm, const char *up, int len, bool is_str) {
    int32_t ex = bas_var_find_in(vm->vars, vm->var_cnt, up);
    if (ex >= 0) return ex;
    is_str = bas_apply_defstr(vm, up, len, is_str);
    if (vm->var_cnt >= vm->var_cap) {
        uint32_t ncap = vm->var_cap ? vm->var_cap * 2U : 32U;
        BasVar *nv = (BasVar *)s_heap->realloc(vm->vars, ncap * (uint32_t)sizeof(BasVar), s_owner_tid);
        if (!nv) { bas_vm_error(vm, "out of memory"); return -1; }
        vm->vars = nv; vm->var_cap = ncap;
    }
    BasVar *v = &vm->vars[vm->var_cnt];
    s_ms->memset(v, 0, sizeof(*v));
    s_ms->memcpy(v->name, up, (size_t)len + 1U);
    v->is_str = is_str;
    return (int32_t)(vm->var_cnt++);
}

static int32_t bas_var_add_local(BasVm *vm, BasCallFrame *fr, const char *up, int len, bool is_str) {
    int32_t ex = bas_var_find_in(fr->locals, fr->local_cnt, up);
    if (ex >= 0) return ex;
    is_str = bas_apply_defstr(vm, up, len, is_str);
    if (fr->local_cnt >= fr->local_cap) {
        uint32_t ncap = fr->local_cap ? fr->local_cap * 2U : 16U;
        BasVar *nv = (BasVar *)s_heap->realloc(fr->locals, ncap * (uint32_t)sizeof(BasVar), s_owner_tid);
        if (!nv) { bas_vm_error(vm, "out of memory"); return -1; }
        fr->locals = nv; fr->local_cap = ncap;
    }
    BasVar *v = &fr->locals[fr->local_cnt];
    s_ms->memset(v, 0, sizeof(*v));
    s_ms->memcpy(v->name, up, (size_t)len + 1U);
    v->is_str = is_str;
    return (int32_t)(fr->local_cnt++);
}

static int32_t bas_var_add_static(BasVm *vm, const char *proc_name, const char *up, int len, bool is_str) {
    char key[32]; int kp = 0; key[0] = 0;
    s_ms->sb_append(key, &kp, 32, proc_name);
    s_ms->sb_append(key, &kp, 32, ":");
    s_ms->sb_append(key, &kp, 32, up);
    int32_t ex = bas_var_find_in(vm->static_vars, vm->static_cnt, key);
    if (ex >= 0) return ex;
    is_str = bas_apply_defstr(vm, up, len, is_str);
    if (vm->static_cnt >= vm->static_cap) {
        uint32_t ncap = vm->static_cap ? vm->static_cap * 2U : 16U;
        BasVar *nv = (BasVar *)s_heap->realloc(vm->static_vars, ncap * (uint32_t)sizeof(BasVar), s_owner_tid);
        if (!nv) { bas_vm_error(vm, "out of memory"); return -1; }
        vm->static_vars = nv; vm->static_cap = ncap;
    }
    BasVar *v = &vm->static_vars[vm->static_cnt];
    s_ms->memset(v, 0, sizeof(*v));
    s_ms->memcpy(v->name, key, (size_t)kp + 1U);
    v->is_str = is_str;
    return (int32_t)(vm->static_cnt++);
}

/* QBasic 1.1 variable resolution:
 *  - Inside SUB/FUNCTION: check locals -> frame SHARED list -> frame STATIC/all_static -> global is_shared -> create local
 *  - Module level or DEF FN: resolve directly in module globals (vm->vars) */
static BasVar *bas_var_resolve(BasVm *vm, const char *name, bool is_str, int32_t *out_frame, uint32_t *out_idx) {
    char up[32];
    int i = 0;
    while (name[i] && i < 31) { up[i] = s_ms->toupper(name[i]); i++; }
    up[i] = 0;

    if (vm->call_sp > 0U && !vm->call_stk[vm->call_sp - 1U].is_deffn) {
        int32_t fidx = (int32_t)(vm->call_sp - 1U);
        BasCallFrame *fr = &vm->call_stk[fidx];
        int32_t li = bas_var_find_in(fr->locals, fr->local_cnt, up);
        if (li >= 0) {
            if (out_frame) *out_frame = fidx;
            if (out_idx)   *out_idx   = (uint32_t)li;
            return &fr->locals[li];
        }
        /* Check frame SHARED list (exact or struct root prefix before '.') */
        char root[32];
        int rp = 0;
        while (up[rp] && up[rp] != '.' && rp < 31) { root[rp] = up[rp]; rp++; }
        root[rp] = 0;
        for (uint32_t s = 0; s < fr->shared_cnt; s++) {
            if (s_ms->strcasecmp(fr->shared_names[s], up) == 0 ||
                s_ms->strcasecmp(fr->shared_names[s], root) == 0) {
                int32_t gi = bas_var_add_global(vm, up, i, is_str);
                if (gi < 0) return NULL;
                if (out_frame) *out_frame = -1;
                if (out_idx)   *out_idx   = (uint32_t)gi;
                return &vm->vars[gi];
            }
        }
        /* Check global DIM SHARED / COMMON SHARED */
        int32_t gi = bas_var_find_in(vm->vars, vm->var_cnt, up);
        if (gi >= 0 && vm->vars[gi].is_shared) {
            if (out_frame) *out_frame = -1;
            if (out_idx)   *out_idx   = (uint32_t)gi;
            return &vm->vars[gi];
        }
        /* Check STATIC local (explicit STATIC stmt or SUB/FUNCTION ... STATIC) */
        bool is_stat = fr->all_static;
        for (uint32_t s = 0; !is_stat && s < fr->static_cnt; s++) {
            if (s_ms->strcasecmp(fr->static_names[s], up) == 0 ||
                s_ms->strcasecmp(fr->static_names[s], root) == 0) {
                is_stat = true;
            }
        }
        if (is_stat) {
            int32_t si = bas_var_add_static(vm, fr->proc_name, up, i, is_str);
            if (si < 0) return NULL;
            if (out_frame) *out_frame = -2;
            if (out_idx)   *out_idx   = (uint32_t)si;
            return &vm->static_vars[si];
        }
        /* Create new local variable in current SUB/FUNCTION frame */
        li = bas_var_add_local(vm, fr, up, i, is_str);
        if (li < 0) return NULL;
        if (out_frame) *out_frame = fidx;
        if (out_idx)   *out_idx   = (uint32_t)li;
        return &fr->locals[li];
    }

    int32_t gi = bas_var_add_global(vm, up, i, is_str);
    if (gi < 0) return NULL;
    if (out_frame) *out_frame = -1;
    if (out_idx)   *out_idx   = (uint32_t)gi;
    return &vm->vars[gi];
}

static BasVar *bas_var_by_ref(BasVm *vm, int32_t frame, uint32_t idx) {
    if (frame == -1) {
        return (idx < vm->var_cnt) ? &vm->vars[idx] : NULL;
    }
    if (frame == -2) {
        return (idx < vm->static_cnt) ? &vm->static_vars[idx] : NULL;
    }
    if (frame >= 0 && (uint32_t)frame < vm->call_sp && idx < vm->call_stk[frame].local_cnt) {
        return &vm->call_stk[frame].locals[idx];
    }
    return NULL;
}

static const char *bas_arr_resolve_name(const BasVm *vm, const char *name, int32_t *out_frame) {
    const char *cur = name;
    int32_t scope_frame = (vm->call_sp > 0U && !vm->call_stk[vm->call_sp - 1U].is_deffn)
                        ? (int32_t)(vm->call_sp - 1U) : -1;
    for (int f = scope_frame; f >= 0; f--) {
        const BasCallFrame *fr = &vm->call_stk[f];
        bool aliased = false;
        for (uint32_t i = 0; i < fr->arr_alias_cnt; i++) {
            if (s_ms->strcasecmp(fr->arr_alias_param[i], cur) == 0) {
                cur = fr->arr_alias_target[i];
                scope_frame = f - 1;
                aliased = true;
                break;
            }
        }
        if (!aliased) break;
    }
    if (out_frame) *out_frame = scope_frame;
    return cur;
}

static int32_t bas_arr_find_in_frame(const BasVm *vm, const char *rname, int32_t owner_frame) {
    for (uint32_t k = 0; k < vm->arr_cnt; k++) {
        if (vm->arrs[k].owner_frame == owner_frame && s_ms->strcasecmp(vm->arrs[k].name, rname) == 0) {
            return (int32_t)k;
        }
    }
    return -1;
}

static int32_t bas_arr_find(BasVm *vm, const char *name) {
    int32_t scope_frame = -1;
    const char *rname = bas_arr_resolve_name(vm, name, &scope_frame);
    if (scope_frame >= 0) {
        int32_t li = bas_arr_find_in_frame(vm, rname, scope_frame);
        if (li >= 0) return li;
    }
    return bas_arr_find_in_frame(vm, rname, -1);
}

static BasMemEstimate s_last_mem_est;
static uint32_t       s_last_arena_reserved = 0U;
static uint32_t       s_last_arena_chunks   = 0U;

static uint32_t bas_align8(uint32_t n) { return (n + 7U) & ~7U; }
static uint32_t bas_align4k(uint32_t n) { return (n + 4095U) & ~4095U; }

static void bas_estimate_mem(const BasProg *prog, BasMemEstimate *out) {
    if (!out) return;
    s_ms->memset(out, 0, sizeof(*out));
    uint32_t stk_b  = BAS_STACK_MAX * (uint32_t)sizeof(BasVal);
    uint32_t vmem_b = BAS_VMEM_SIZE;
    uint32_t prog_b = 0U;
    if (prog) {
        prog_b = prog->code_len + prog->num_cnt * 8U + prog->str_len +
                 prog->proc_cnt * (uint32_t)sizeof(BasProcMeta) +
                 prog->line_cnt * (uint32_t)sizeof(BasLineEntry);
        out->static_dim_bytes = prog->est_dim_bytes;
        out->dyn_dim_cnt      = prog->est_dyn_dims;
        out->uses_gfx         = prog->est_uses_gfx;
    }
    out->vm_base_bytes  = (uint32_t)sizeof(BasVm) + stk_b + vmem_b + prog_b;
    out->gfx_bytes      = out->uses_gfx ? BAS_GFX_BYTES : 0U;
    out->headroom_bytes = BAS_ARENA_HEADROOM + (uint32_t)out->dyn_dim_cnt * 8192U;

    uint64_t arena_raw = (uint64_t)stk_b + (uint64_t)vmem_b +
                         (uint64_t)out->static_dim_bytes + (uint64_t)out->headroom_bytes + 4096ULL;
    if (arena_raw < (uint64_t)BAS_ARENA_MIN_CHUNK) arena_raw = (uint64_t)BAS_ARENA_MIN_CHUNK;
    if (arena_raw > 0x7FFF0000ULL) arena_raw = 0x7FFF0000ULL;
    out->arena_reserve_bytes = bas_align4k((uint32_t)arena_raw);

    uint64_t tot = (uint64_t)out->arena_reserve_bytes + (uint64_t)sizeof(BasVm) +
                   (uint64_t)out->gfx_bytes;
    out->total_est_bytes = (tot > 0x7FFFFFFFULL) ? 0x7FFFFFFFU : (uint32_t)tot;
}

static bool bas_arena_can_reserve(uint32_t req_bytes, uint32_t *out_avail) {
    KHeapStats hs;
    s_ms->memset(&hs, 0, sizeof(hs));
    if (s_heap->stats) s_heap->stats(&hs);
    if (hs.total_bytes == 0U) {
        if (out_avail) *out_avail = req_bytes;
        return true;
    }
    uint32_t avail = (hs.free_bytes > BAS_OS_RESERVE_BYTES)
                   ? (hs.free_bytes - BAS_OS_RESERVE_BYTES) : 0U;
    if (out_avail) *out_avail = avail;
    if (req_bytes > avail) return false;
    if (hs.largest_free > 0U && req_bytes > hs.largest_free) return false;
    return true;
}

static bool bas_arena_reserve_chunk(BasVm *vm, uint32_t min_payload) {
    if (!vm) return false;
    uint32_t hdr_sz = bas_align8((uint32_t)sizeof(BasArenaChunk)) +
                      bas_align8((uint32_t)sizeof(BasArenaBlk));
    if (min_payload > 0x7FFF0000U - hdr_sz) return false;
    uint32_t chunk_sz = bas_align4k(hdr_sz + min_payload);
    if (chunk_sz < BAS_ARENA_MIN_CHUNK) chunk_sz = BAS_ARENA_MIN_CHUNK;
    if (!bas_arena_can_reserve(chunk_sz, NULL)) return false;

    BasArenaChunk *ch = (BasArenaChunk *)s_heap->alloc(chunk_sz, s_owner_tid);
    if (!ch) return false;
    ch->next = vm->arena_head;
    ch->total_bytes = chunk_sz;
    BasArenaBlk *blk = (BasArenaBlk *)(void *)((uint8_t *)ch + bas_align8((uint32_t)sizeof(BasArenaChunk)));
    blk->size = chunk_sz - hdr_sz;
    blk->used = 0U;
    blk->pad[0] = blk->pad[1] = blk->pad[2] = 0U;
    blk->next = NULL;
    ch->first = blk;
    vm->arena_head = ch;
    vm->arena_reserved += chunk_sz;
    vm->arena_chunks++;
    return true;
}

static void *bas_arena_alloc(BasVm *vm, uint32_t sz) {
    if (!vm) return s_heap->alloc(sz, s_owner_tid);
    uint32_t need = bas_align8(sz ? sz : 8U);
    uint32_t b_hdr = bas_align8((uint32_t)sizeof(BasArenaBlk));
    for (int pass = 0; pass < 2; pass++) {
        for (BasArenaChunk *ch = vm->arena_head; ch; ch = ch->next) {
            for (BasArenaBlk *b = ch->first; b; b = b->next) {
                while (!b->used && b->next && !b->next->used) {
                    b->size += b_hdr + b->next->size;
                    b->next = b->next->next;
                }
                if (!b->used && b->size >= need) {
                    if (b->size >= need + b_hdr + 16U) {
                        BasArenaBlk *nb = (BasArenaBlk *)(void *)((uint8_t *)b + b_hdr + need);
                        nb->size = b->size - need - b_hdr;
                        nb->used = 0U;
                        nb->pad[0] = nb->pad[1] = nb->pad[2] = 0U;
                        nb->next = b->next;
                        b->size = need;
                        b->next = nb;
                    }
                    b->used = 1U;
                    vm->arena_used += b->size;
                    return (void *)((uint8_t *)b + b_hdr);
                }
            }
        }
        if (pass == 0) {
            uint32_t grow = need + 4096U;
            if (grow < BAS_ARENA_MIN_CHUNK) grow = BAS_ARENA_MIN_CHUNK;
            if (!bas_arena_reserve_chunk(vm, grow)) return NULL;
        }
    }
    return NULL;
}

static void *bas_arena_zalloc(BasVm *vm, uint32_t sz) {
    void *p = bas_arena_alloc(vm, sz);
    if (p && sz > 0U) s_ms->memset(p, 0, sz);
    return p;
}

static void bas_arena_free(BasVm *vm, void *ptr) {
    if (!ptr) return;
    if (!vm) { s_heap->free(ptr); return; }
    uint32_t b_hdr = bas_align8((uint32_t)sizeof(BasArenaBlk));
    BasArenaBlk *b = (BasArenaBlk *)(void *)((uint8_t *)ptr - b_hdr);
    if (!b->used) return;
    b->used = 0U;
    if (vm->arena_used >= b->size) vm->arena_used -= b->size;
    while (b->next && !b->next->used) {
        b->size += b_hdr + b->next->size;
        b->next = b->next->next;
    }
}

static void *bas_arena_realloc(BasVm *vm, void *ptr, uint32_t new_sz) {
    if (!ptr) return bas_arena_alloc(vm, new_sz);
    if (new_sz == 0U) { bas_arena_free(vm, ptr); return NULL; }
    uint32_t b_hdr = bas_align8((uint32_t)sizeof(BasArenaBlk));
    BasArenaBlk *b = (BasArenaBlk *)(void *)((uint8_t *)ptr - b_hdr);
    uint32_t need = bas_align8(new_sz);
    if (b->size >= need) return ptr;
    void *np = bas_arena_alloc(vm, new_sz);
    if (!np) return NULL;
    s_ms->memcpy(np, ptr, b->size);
    bas_arena_free(vm, ptr);
    return np;
}

static void bas_arena_destroy(BasVm *vm) {
    if (!vm) return;
    BasArenaChunk *ch = vm->arena_head;
    while (ch) {
        BasArenaChunk *nx = ch->next;
        s_heap->free(ch);
        ch = nx;
    }
    vm->arena_head = NULL;
    vm->arena_reserved = 0U;
    vm->arena_chunks = 0U;
    vm->arena_used = 0U;
}

static void bas_arr_free_entry(BasVm *vm, BasArr *a) {
    if (a->fdata) { bas_arena_free(vm, a->fdata); a->fdata = NULL; }
    if (a->sdata) {
        uint32_t tot = bas_arr_total(a);
        for (uint32_t j = 0; j < tot; j++) if (a->sdata[j]) s_heap->free(a->sdata[j]);
        bas_arena_free(vm, a->sdata);
        a->sdata = NULL;
    }
}

static void bas_arr_free_frame(BasVm *vm, int32_t frame) {
    uint32_t dst = 0U;
    for (uint32_t i = 0; i < vm->arr_cnt; i++) {
        if (vm->arrs[i].owner_frame == frame) {
            bas_arr_free_entry(vm, &vm->arrs[i]);
        } else {
            if (dst != i) vm->arrs[dst] = vm->arrs[i];
            dst++;
        }
    }
    vm->arr_cnt = dst;
}

static bool bas_arr_dim_bounds(BasVm *vm, const char *name, bool is_str,
                               uint8_t ndims, int32_t lb1, int32_t ub1,
                               int32_t lb2, int32_t ub2, int32_t lb3, int32_t ub3,
                               bool is_redim, bool preserve, int32_t owner_frame) {
    if (ndims < 1U || ub1 < lb1 || (ndims >= 2U && ub2 < lb2) || (ndims >= 3U && ub3 < lb3)) {
        bas_vm_error(vm, "invalid DIM bounds"); return false;
    }
    uint32_t nd1 = (uint32_t)(ub1 - lb1) + 1U;
    uint32_t nd2 = (ndims >= 2U) ? ((uint32_t)(ub2 - lb2) + 1U) : 0U;
    uint32_t nd3 = (ndims >= 3U) ? ((uint32_t)(ub3 - lb3) + 1U) : 0U;
    if (nd1 > 2000000U || nd2 > 2000000U || nd3 > 2000000U) {
        bas_vm_error(vm, "invalid DIM bounds"); return false;
    }
    uint32_t s2 = nd2 ? nd2 : 1U, s3 = nd3 ? nd3 : 1U;
    uint32_t total = nd1 * s2 * s3;
    if (total > 4000000U || total < nd1) { bas_vm_error(vm, "DIM size too large"); return false; }

    int32_t idx = is_redim ? bas_arr_find(vm, name) : bas_arr_find_in_frame(vm, name, owner_frame);
    double *old_f = NULL; char **old_s = NULL;
    uint32_t old_d1 = 0, old_d2 = 0, old_d3 = 0; bool old_str = false;

    if (idx >= 0) {
        if (!is_redim) { bas_vm_error(vm, "duplicate DIM"); return false; }
        BasArr *old = &vm->arrs[idx];
        old_f = old->fdata; old_s = old->sdata;
        old_d1 = old->dim1; old_d2 = old->dim2; old_d3 = old->dim3; old_str = old->is_str;
        old->fdata = NULL; old->sdata = NULL;
    } else {
        if (vm->arr_cnt >= vm->arr_cap) {
            uint32_t ncap = vm->arr_cap ? vm->arr_cap * 2U : 16U;
            BasArr *na = (BasArr *)s_heap->realloc(vm->arrs, ncap * (uint32_t)sizeof(BasArr), s_owner_tid);
            if (!na) { bas_vm_error(vm, "out of memory"); return false; }
            vm->arrs = na; vm->arr_cap = ncap;
        }
        idx = (int32_t)(vm->arr_cnt++);
        s_ms->memset(&vm->arrs[idx], 0, sizeof(BasArr));
        int ni = 0; while (name[ni] && ni < 31) { vm->arrs[idx].name[ni] = s_ms->toupper(name[ni]); ni++; }
        vm->arrs[idx].name[ni] = 0;
        vm->arrs[idx].owner_frame = owner_frame;
    }

    BasArr *a = &vm->arrs[idx];
    a->is_str = is_str;
    a->lb1 = lb1; a->lb2 = (ndims >= 2U) ? lb2 : 0; a->lb3 = (ndims >= 3U) ? lb3 : 0;
    a->dim1 = nd1; a->dim2 = nd2; a->dim3 = nd3;
    if (is_str) {
        a->sdata = (char **)bas_arena_zalloc(vm, total * (uint32_t)sizeof(char *));
        if (!a->sdata) {
            if (old_f) bas_arena_free(vm, old_f);
            if (old_s) {
                uint32_t ot = old_d1 * (old_d2 ? old_d2 : 1U) * (old_d3 ? old_d3 : 1U);
                for (uint32_t j = 0; j < ot; j++) if (old_s[j]) s_heap->free(old_s[j]);
                bas_arena_free(vm, old_s);
            }
            bas_vm_error(vm, "out of memory"); return false;
        }
    } else {
        a->fdata = (double *)bas_arena_zalloc(vm, total * (uint32_t)sizeof(double));
        if (!a->fdata) {
            if (old_f) bas_arena_free(vm, old_f);
            if (old_s) {
                uint32_t ot = old_d1 * (old_d2 ? old_d2 : 1U) * (old_d3 ? old_d3 : 1U);
                for (uint32_t j = 0; j < ot; j++) if (old_s[j]) s_heap->free(old_s[j]);
                bas_arena_free(vm, old_s);
            }
            bas_vm_error(vm, "out of memory"); return false;
        }
    }

    if (preserve && (old_f || old_s) && old_str == is_str) {
        uint32_t os2 = old_d2 ? old_d2 : 1U, os3 = old_d3 ? old_d3 : 1U;
        uint32_t c1 = (old_d1 < nd1) ? old_d1 : nd1;
        uint32_t c2 = (os2 < s2) ? os2 : s2;
        uint32_t c3 = (os3 < s3) ? os3 : s3;
        for (uint32_t i1 = 0; i1 < c1; i1++) {
            for (uint32_t i2 = 0; i2 < c2; i2++) {
                for (uint32_t i3 = 0; i3 < c3; i3++) {
                    uint32_t oidx = (i1 * os2 + i2) * os3 + i3;
                    uint32_t nidx = (i1 * s2 + i2) * s3 + i3;
                    if (is_str) { a->sdata[nidx] = old_s[oidx]; old_s[oidx] = NULL; }
                    else { a->fdata[nidx] = old_f[oidx]; }
                }
            }
        }
    }
    if (old_f) bas_arena_free(vm, old_f);
    if (old_s) {
        uint32_t ot = old_d1 * (old_d2 ? old_d2 : 1U) * (old_d3 ? old_d3 : 1U);
        for (uint32_t j = 0; j < ot; j++) if (old_s[j]) s_heap->free(old_s[j]);
        bas_arena_free(vm, old_s);
    }
    return true;
}

static uint32_t bas_vm_next_rng(BasVm *vm) {
    vm->rng_state = vm->rng_state * 1664525U + 1013904223U;
    return (vm->rng_state >> 16) & 0x7FFFU;
}

static void bas_frame_free_locals(BasCallFrame *fr) {
    if (!fr) return;
    for (uint32_t j = 0; j < fr->saved_cnt; j++) {
        if (fr->saved[j].old_sval) { s_heap->free(fr->saved[j].old_sval); fr->saved[j].old_sval = NULL; }
    }
    for (uint32_t j = 0; j < fr->local_cnt; j++) {
        if (fr->locals[j].sval) { s_heap->free(fr->locals[j].sval); fr->locals[j].sval = NULL; }
    }
    if (fr->locals) { s_heap->free(fr->locals); fr->locals = NULL; }
    fr->local_cnt = 0; fr->local_cap = 0; fr->saved_cnt = 0; fr->shared_cnt = 0;
}

static bool bas_vm_init(BasVm *vm, const BasProg *prog, uint32_t reserve_bytes) {
    s_ms->memset(vm, 0, sizeof(*vm));
    vm->prog        = prog;
    vm->fg_color    = 0x0F;
    vm->bg_color    = 0x00;
    vm->err_handler = -1;
    vm->play_octave = 4;
    vm->play_len    = 4;
    vm->play_tempo  = 120;
    vm->play_art    = 0U;
    vm->rng_state   = (s_host->get_ticks ? s_host->get_ticks() : 12345U) ^ 0x9E3779B9U;
    if (vm->rng_state == 0U) vm->rng_state = 1U;
    if (!bas_arena_reserve_chunk(vm, reserve_bytes)) {
        bas_vm_error(vm, "out of memory (arena reserve)");
        return false;
    }
    vm->stk = (BasVal *)bas_arena_zalloc(vm, BAS_STACK_MAX * (uint32_t)sizeof(BasVal));
    if (!vm->stk) { bas_vm_error(vm, "out of memory"); return false; }
    vm->vmem = (uint8_t *)bas_arena_zalloc(vm, BAS_VMEM_SIZE);
    if (!vm->vmem) { bas_vm_error(vm, "out of memory"); return false; }
    vm->vmem_size = BAS_VMEM_SIZE;
    s_ms->memset(vm->vmem + 0x0400U, ' ', 1000U);
    s_ms->memset(vm->vmem + 0xD800U, 14, 1000U);
    vm->vmem[0xD020U] = 14;
    vm->vmem[0xD021U] = 6;
    return true;
}

static void bas_vm_free(BasVm *vm) {
    if (!vm) return;
    s_last_arena_reserved = vm->arena_reserved;
    s_last_arena_chunks   = vm->arena_chunks;
    for (uint32_t i = 0; i < BAS_MAX_FILES; i++) bas_file_close(vm, i);
    for (uint32_t i = 0; i < vm->call_sp; i++) bas_frame_free_locals(&vm->call_stk[i]);
    vm->call_sp = 0;
    if (vm->gfx_active) bas_gfx_leave(vm);
    for (uint32_t i = 0; i < vm->var_cnt; i++) {
        if (vm->vars[i].sval) s_heap->free(vm->vars[i].sval);
    }
    if (vm->vars)  { s_heap->free(vm->vars);  vm->vars  = NULL; }
    for (uint32_t i = 0; i < vm->static_cnt; i++) {
        if (vm->static_vars[i].sval) s_heap->free(vm->static_vars[i].sval);
    }
    if (vm->static_vars) { s_heap->free(vm->static_vars); vm->static_vars = NULL; }
    for (uint32_t i = 0; i < vm->arr_cnt; i++) {
        if (vm->arrs[i].sdata) {
            uint32_t tot = bas_arr_total(&vm->arrs[i]);
            for (uint32_t j = 0; j < tot; j++) if (vm->arrs[i].sdata[j]) s_heap->free(vm->arrs[i].sdata[j]);
        }
        vm->arrs[i].fdata = NULL;
        vm->arrs[i].sdata = NULL;
    }
    if (vm->arrs)  { s_heap->free(vm->arrs);  vm->arrs  = NULL; }
    if (vm->types) { s_heap->free(vm->types); vm->types = NULL; }
    vm->stk = NULL;
    vm->vmem = NULL;
    vm->vmem_size = 0U;
    bas_arena_destroy(vm);
}

/* --- Bytecode Stream Readers & Stack Helpers --- */

static inline uint8_t vm_u8(BasVm *vm) {
    return (vm->pc < vm->prog->code_len) ? vm->prog->code[vm->pc++] : 0U;
}
static inline uint16_t vm_u16(BasVm *vm) {
    uint16_t v = 0U;
    if (vm->pc + 2U <= vm->prog->code_len) { s_ms->memcpy(&v, vm->prog->code + vm->pc, 2U); vm->pc += 2U; }
    return v;
}
static inline uint32_t vm_u32(BasVm *vm) {
    uint32_t v = 0U;
    if (vm->pc + 4U <= vm->prog->code_len) { s_ms->memcpy(&v, vm->prog->code + vm->pc, 4U); vm->pc += 4U; }
    return v;
}
static inline int32_t vm_i32(BasVm *vm) {
    int32_t v = 0;
    if (vm->pc + 4U <= vm->prog->code_len) { s_ms->memcpy(&v, vm->prog->code + vm->pc, 4U); vm->pc += 4U; }
    return v;
}
static inline const char *vm_str(const BasVm *vm, uint32_t off) {
    return (vm->prog->str_pool && off < vm->prog->str_len) ? (vm->prog->str_pool + off) : "";
}

static inline void vm_push_num(BasVm *vm, double v) {
    if (vm->sp >= BAS_STACK_MAX) { bas_vm_error(vm, "stack overflow"); return; }
    BasVal *s = &vm->stk[vm->sp++];
    s->is_str = false; s->slen = 0U; s->fval = v; s->sval[0] = 0;
}
static inline void vm_push_str_n(BasVm *vm, const char *str, uint32_t n) {
    if (vm->sp >= BAS_STACK_MAX) { bas_vm_error(vm, "stack overflow"); return; }
    BasVal *s = &vm->stk[vm->sp++];
    s->is_str = true; s->fval = 0.0;
    if (n >= BAS_MAX_STR_LEN) n = BAS_MAX_STR_LEN - 1U;
    if (n > 0U && str) s_ms->memcpy(s->sval, str, n);
    s->sval[n] = 0;
    s->slen = (uint16_t)n;
}
static inline void vm_push_str(BasVm *vm, const char *str) {
    vm_push_str_n(vm, str, str ? (uint32_t)s_ms->strlen(str) : 0U);
}
static inline void vm_push_val(BasVm *vm, const BasVal *v) {
    if (vm->sp >= BAS_STACK_MAX) { bas_vm_error(vm, "stack overflow"); return; }
    vm->stk[vm->sp++] = *v;
}
static inline BasVal vm_pop(BasVm *vm) {
    BasVal z; s_ms->memset(&z, 0, sizeof(z));
    if (vm->sp == 0U) return z;
    return vm->stk[--vm->sp];
}
static inline double vm_pop_num(BasVm *vm) {
    if (vm->sp == 0U) return 0.0;
    return vm->stk[--vm->sp].fval;
}

/* --- Built-in Function Dispatcher (O(1) switch) --- */

static void vm_exec_builtin(BasVm *vm, uint8_t fn_id, uint8_t argc) {
    BasVal args[6];
    for (int i = (int)argc - 1; i >= 0; i--) args[i] = vm_pop(vm);
    BasVal res; s_ms->memset(&res, 0, sizeof(res));

    switch ((BasBuiltinId)fn_id) {
        case BI_ERR:    res.fval = (double)vm->last_err; break;
        case BI_ERL:    res.fval = (double)vm->last_erl; break;
        case BI_INKEY:  res.is_str = true; bas_read_key_str(vm, res.sval, true); break;
        case BI_KEYHIT: {
            uint16_t k = 0U;
            if (bas_next_key_nonblock(vm, &k)) { vm->last_keyhit = (int32_t)k; res.fval = (double)k; }
            else {
                res.fval = 0.0;
                if (s_host && s_host->sched_yield) s_host->sched_yield();
            }
            break;
        }
        case BI_WIDTH:  res.fval = (double)(vm->gfx_active ? vm->gfx_virt_w : 80); break;
        case BI_HEIGHT: res.fval = (double)(vm->gfx_active ? vm->gfx_virt_h : 25); break;
        case BI_PI: {
            double pi = 3.14159265358979323846;
            res.fval = (argc >= 1U) ? (pi * args[0].fval) : pi;
            break;
        }
        case BI_TIMER:  res.fval = (double)(s_host->get_ticks ? s_host->get_ticks() : 0U) / (double)SCHED_HZ; break;
        case BI_TI:     res.fval = (double)(s_host->get_ticks ? s_host->get_ticks() : 0U); break;
        case BI_TI_STR: {
            uint32_t sec = (s_host->get_ticks ? s_host->get_ticks() : 0U) / SCHED_HZ;
            uint32_t hh = (sec / 3600U) % 24U, mm = (sec / 60U) % 60U, ss = sec % 60U;
            res.is_str = true;
            res.sval[0] = (char)('0' + hh / 10U); res.sval[1] = (char)('0' + hh % 10U);
            res.sval[2] = (char)('0' + mm / 10U); res.sval[3] = (char)('0' + mm % 10U);
            res.sval[4] = (char)('0' + ss / 10U); res.sval[5] = (char)('0' + ss % 10U);
            res.sval[6] = 0;
            break;
        }
        case BI_RND: {
            if (argc >= 1U && args[0].fval == 0.0) {
                res.fval = vm->last_rnd;
            } else {
                if (argc >= 1U && args[0].fval < 0.0) {
                    uint32_t sd = (uint32_t)(int32_t)(-args[0].fval * 100000.0) ^ 0x5A5A5A5AU;
                    vm->rng_state = sd ? sd : 1U;
                }
                vm->last_rnd = (double)bas_vm_next_rng(vm) / 32768.0;
                res.fval = vm->last_rnd;
            }
            break;
        }
        case BI_SIN:    res.fval = bas_sin(args[0].fval); break;
        case BI_COS:    res.fval = bas_cos(args[0].fval); break;
        case BI_TAN:    { double c = bas_cos(args[0].fval); res.fval = (c != 0.0) ? (bas_sin(args[0].fval) / c) : 0.0; break; }
        case BI_ATN:    res.fval = bas_atn(args[0].fval); break;
        case BI_ATAN2:  res.fval = bas_atan2(args[0].fval, (argc >= 2U) ? args[1].fval : 1.0); break;
        case BI_HYPOT:  res.fval = bas_sqr(args[0].fval * args[0].fval + args[1].fval * args[1].fval); break;
        case BI_SQR:    res.fval = bas_sqr(args[0].fval); break;
        case BI_LOG:    res.fval = bas_log(args[0].fval); break;
        case BI_EXP:    res.fval = bas_exp(args[0].fval); break;
        case BI_ABS:    res.fval = (args[0].fval < 0.0) ? -args[0].fval : args[0].fval; break;
        case BI_SGN:    res.fval = (args[0].fval > 0.0) ? 1.0 : ((args[0].fval < 0.0) ? -1.0 : 0.0); break;
        case BI_INT:    res.fval = bas_floor_d(args[0].fval); break;
        case BI_FIX:    res.fval = (double)(int32_t)args[0].fval; break;
        case BI_CINT: case BI_CLNG: case BI_ROUND:
            res.fval = (double)(int32_t)((args[0].fval >= 0.0) ? (args[0].fval + 0.5) : (args[0].fval - 0.5)); break;
        case BI_CSNG: case BI_CDBL: res.fval = args[0].fval; break;
        case BI_CEIL:   { double fl = bas_floor_d(args[0].fval); res.fval = (fl < args[0].fval) ? (fl + 1.0) : fl; break; }
        case BI_D2R:    res.fval = args[0].fval * (3.14159265358979323846 / 180.0); break;
        case BI_R2D:    res.fval = args[0].fval * (180.0 / 3.14159265358979323846); break;
        case BI_PEEK:   res.fval = (double)bas_peek(vm, (uint32_t)(int32_t)args[0].fval); break;
        case BI_LEN:    res.fval = (double)args[0].slen; break;
        case BI_ASC:    res.fval = (double)(uint8_t)args[0].sval[0]; break;
        case BI_VAL:    res.fval = bas_str_to_num(args[0].sval); break;
        case BI_CHR:    res.is_str = true; res.sval[0] = (char)((int32_t)args[0].fval & 0xFF); res.sval[1] = 0; res.slen = 1U; break;
        case BI_STR:    res.is_str = true; bas_num_to_str(args[0].fval, res.sval); break;
        case BI_SPC: case BI_SPACE: {
            res.is_str = true;
            int n = (int)args[0].fval;
            if (n < 0) n = 0;
            if (n >= (int)BAS_MAX_STR_LEN) n = (int)BAS_MAX_STR_LEN - 1;
            for (int k = 0; k < n; k++) res.sval[k] = ' ';
            res.sval[n] = 0;
            break;
        }
        case BI_TAB: {
            res.is_str = true;
            int target = (int)args[0].fval - 1;
            if (target < 0) target = 0;
            int n = (target > vm->cur_col) ? (target - vm->cur_col) : 0;
            if (n >= (int)BAS_MAX_STR_LEN) n = (int)BAS_MAX_STR_LEN - 1;
            for (int k = 0; k < n; k++) res.sval[k] = ' ';
            res.sval[n] = 0;
            break;
        }
        case BI_STRING: {
            res.is_str = true;
            int cnt = (int)args[0].fval;
            char ch = args[1].is_str ? args[1].sval[0] : (char)((int32_t)args[1].fval & 0xFF);
            if (cnt < 0) cnt = 0;
            if (cnt >= (int)BAS_MAX_STR_LEN) cnt = (int)BAS_MAX_STR_LEN - 1;
            for (int k = 0; k < cnt; k++) res.sval[k] = ch;
            res.sval[cnt] = 0;
            break;
        }
        case BI_LEFT: case BI_RIGHT: {
            res.is_str = true;
            int sl = (int)s_ms->strlen(args[0].sval), n = (int)args[1].fval;
            if (n < 0) n = 0;
            if (n > sl) n = sl;
            int st = (fn_id == BI_LEFT) ? 0 : (sl - n);
            if (n > 0) s_ms->memcpy(res.sval, args[0].sval + st, (size_t)n);
            res.sval[n] = 0;
            break;
        }
        case BI_MID: {
            res.is_str = true;
            int sl = (int)s_ms->strlen(args[0].sval), st = (int)args[1].fval - 1;
            int cnt = (argc >= 3U) ? (int)args[2].fval : sl;
            if (st < 0) st = 0;
            if (st < sl && cnt > 0) {
                if (st + cnt > sl) cnt = sl - st;
                if (cnt >= (int)BAS_MAX_STR_LEN) cnt = (int)BAS_MAX_STR_LEN - 1;
                s_ms->memcpy(res.sval, args[0].sval + st, (size_t)cnt);
                res.sval[cnt] = 0;
            }
            break;
        }
        case BI_INSTR: {
            int start = 1;
            const char *hay = args[0].sval, *ndl = args[1].sval;
            if (argc >= 3U) { start = (int)args[0].fval; hay = args[1].sval; ndl = args[2].sval; }
            if (start < 1) start = 1;
            int hl = (int)s_ms->strlen(hay), nl = (int)s_ms->strlen(ndl), found = 0;
            if (nl == 0) found = (start <= hl) ? start : 0;
            else {
                for (int i = start - 1; i + nl <= hl; i++) {
                    if (s_ms->memcmp(hay + i, ndl, (size_t)nl) == 0) { found = i + 1; break; }
                }
            }
            res.fval = (double)found;
            break;
        }
        case BI_UCASE: case BI_LCASE: {
            bool up = (fn_id == BI_UCASE);
            res.is_str = true;
            int k = 0;
            while (args[0].sval[k] && k < (int)BAS_MAX_STR_LEN - 1) {
                char ch = args[0].sval[k];
                if (up && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
                else if (!up && ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                res.sval[k++] = ch;
            }
            res.sval[k] = 0;
            break;
        }
        case BI_LTRIM: case BI_RTRIM: {
            res.is_str = true;
            int sl = (int)s_ms->strlen(args[0].sval), st = 0, en = sl;
            if (fn_id == BI_LTRIM) { while (st < en && args[0].sval[st] == ' ') st++; }
            else                   { while (en > st && args[0].sval[en - 1] == ' ') en--; }
            if (en > st) s_ms->memcpy(res.sval, args[0].sval + st, (size_t)(en - st));
            res.sval[en - st] = 0;
            break;
        }
        case BI_HEX: case BI_OCT: case BI_BIN: {
            res.is_str = true;
            uint32_t u = (uint32_t)(int32_t)args[0].fval;
            uint32_t base = (fn_id == BI_HEX) ? 16U : ((fn_id == BI_OCT) ? 8U : 2U);
            char tmp[36]; int n = 0;
            if (u == 0U) tmp[n++] = '0';
            else { while (u > 0U && n < 32) { uint32_t d = u % base; tmp[n++] = (char)((d < 10U) ? ('0' + d) : ('A' + d - 10U)); u /= base; } }
            for (int k = 0; k < n; k++) res.sval[k] = tmp[n - 1 - k];
            res.sval[n] = 0;
            break;
        }
        case BI_EOF: case BI_LOF: case BI_LOC: case BI_SEEK: {
            int slot = (int)args[0].fval - 1;
            if (slot < 0 || slot >= (int)BAS_MAX_FILES || vm->files[slot].mode == 0) {
                res.fval = (fn_id == BI_EOF) ? -1.0 : 0.0;
            } else {
                const BasFile *f = &vm->files[slot];
                uint32_t rsz = (f->mode == 5U && f->rec_len > 0U) ? (uint32_t)f->rec_len : 1U;
                if (fn_id == BI_EOF)      res.fval = (f->pos >= f->len) ? -1.0 : 0.0;
                else if (fn_id == BI_LOF) res.fval = (double)f->len;
                else if (fn_id == BI_LOC) res.fval = (double)(f->pos / rsz);
                else                      res.fval = (double)(f->pos / rsz + 1U);
            }
            break;
        }
        case BI_FREEFILE: {
            res.fval = 0.0;
            for (uint32_t i = 0; i < BAS_MAX_FILES; i++) {
                if (vm->files[i].mode == 0) { res.fval = (double)(i + 1U); break; }
            }
            break;
        }
        case BI_POINT:
            if (argc == 1U) {
                int sel = (int)args[0].fval;
                res.fval = (sel == 1 || sel == 3) ? vm->draw_y : vm->draw_x;
            } else {
                res.fval = (double)bas_gfx_point(vm, args[0].fval, args[1].fval);
            }
            break;
        case BI_RGB32: {
            int r = (int)args[0].fval, g = (argc >= 2U) ? (int)args[1].fval : r, b = (argc >= 3U) ? (int)args[2].fval : g;
            res.fval = (double)bas_gfx_rgb_to_idx(vm, r, g, b);
            break;
        }
        case BI_NEWIMAGE:
            vm->newimg_w = ((int)args[0].fval > 0) ? (int)args[0].fval : 320;
            vm->newimg_h = ((int)args[1].fval > 0) ? (int)args[1].fval : 200;
            vm->newimg_mode = (argc >= 3U) ? (int)args[2].fval : 256;
            res.fval = 256.0;
            break;
        case BI_KEYDOWN: {
            uint16_t cur = 0U;
            if (bas_next_key_nonblock(vm, &cur)) vm->last_keyhit = (int32_t)cur;
            res.fval = (vm->last_keyhit == (int32_t)args[0].fval && vm->last_keyhit != 0) ? -1.0 : 0.0;
            break;
        }
        case BI_LBOUND: case BI_UBOUND: {
            int dim = (argc >= 2U) ? (int)args[1].fval : 1;
            int32_t ai = bas_arr_find(vm, args[0].sval);
            if (ai < 0) res.fval = (double)vm->option_base;
            else {
                const BasArr *ar = &vm->arrs[ai];
                int32_t lb = (dim == 2) ? ar->lb2 : ((dim == 3) ? ar->lb3 : ar->lb1);
                uint32_t d = (dim == 2) ? ar->dim2 : ((dim == 3) ? ar->dim3 : ar->dim1);
                if (fn_id == BI_LBOUND) res.fval = (double)lb;
                else res.fval = (d > 0U) ? (double)(lb + (int32_t)d - 1) : (double)lb;
            }
            break;
        }
        case BI_CSRLIN: res.fval = (double)(vm->cur_row + 1); break;
        case BI_POS:    res.fval = (double)(vm->cur_col + 1); break;
        case BI_SCREEN_FN: {
            int r = (int)args[0].fval - 1, c = (int)args[1].fval - 1;
            int cf = (argc >= 3U) ? (int)args[2].fval : 0;
            uint32_t off = (r >= 0 && r < 25 && c >= 0 && c < 80) ? (uint32_t)((r * 80 + c) * 2 + (cf ? 1 : 0)) : 0U;
            if (0xB8000U + off < vm->vmem_size && vm->vmem[0xB8000U + off] != 0U) {
                res.fval = (double)vm->vmem[0xB8000U + off];
            } else {
                res.fval = cf ? 7.0 : 32.0;
            }
            break;
        }
        case BI_DATE: {
            res.is_str = true;
            if (s_host->rtc_read) {
                RtcTime rt;
                s_host->rtc_read(&rt);
                uint32_t mo = rt.month, da = rt.day, yr = rt.year;
                res.sval[0] = (char)('0' + (mo / 10U) % 10U); res.sval[1] = (char)('0' + mo % 10U); res.sval[2] = '-';
                res.sval[3] = (char)('0' + (da / 10U) % 10U); res.sval[4] = (char)('0' + da % 10U); res.sval[5] = '-';
                res.sval[6] = (char)('0' + (yr / 1000U) % 10U); res.sval[7] = (char)('0' + (yr / 100U) % 10U);
                res.sval[8] = (char)('0' + (yr / 10U) % 10U);   res.sval[9] = (char)('0' + yr % 10U);
                res.sval[10] = 0;
            } else {
                s_ms->memcpy(res.sval, "12-30-2026", 11);
            }
            break;
        }
        case BI_TIME: {
            uint32_t hh, mm, ss;
            if (s_host->rtc_read) {
                RtcTime rt;
                s_host->rtc_read(&rt);
                hh = rt.hour; mm = rt.min; ss = rt.sec;
            } else {
                uint32_t sec = (s_host->get_ticks ? s_host->get_ticks() : 0U) / SCHED_HZ;
                hh = (sec / 3600U) % 24U; mm = (sec / 60U) % 60U; ss = sec % 60U;
            }
            res.is_str = true;
            res.sval[0] = (char)('0' + hh / 10U); res.sval[1] = (char)('0' + hh % 10U); res.sval[2] = ':';
            res.sval[3] = (char)('0' + mm / 10U); res.sval[4] = (char)('0' + mm % 10U); res.sval[5] = ':';
            res.sval[6] = (char)('0' + ss / 10U); res.sval[7] = (char)('0' + ss % 10U); res.sval[8] = 0;
            break;
        }
        case BI_INPUT_STR: {
            res.is_str = true;
            int want = (int)args[0].fval;
            if (want < 0) want = 0;
            if (want >= (int)BAS_MAX_STR_LEN) want = (int)BAS_MAX_STR_LEN - 1;
            if (argc >= 2U) {
                int slot = (int)args[1].fval - 1;
                if (slot >= 0 && slot < (int)BAS_MAX_FILES && vm->files[slot].mode != 0 && vm->files[slot].buf) {
                    BasFile *f = &vm->files[slot];
                    uint32_t avail = (f->pos < f->len) ? (f->len - f->pos) : 0U;
                    uint32_t n = ((uint32_t)want < avail) ? (uint32_t)want : avail;
                    if (n > 0U) s_ms->memcpy(res.sval, f->buf + f->pos, n);
                    res.sval[n] = 0; f->pos += n;
                }
            } else {
                int got = 0;
                while (got < want && !vm->aborted && !vm->halted) {
                    uint16_t k = 0U;
                    if (bas_next_key_nonblock(vm, &k)) {
                        if (k < 256U) res.sval[got++] = (char)k;
                    } else if (s_host->k_delay_ms) s_host->k_delay_ms(5U);
                }
                res.sval[got] = 0;
            }
            break;
        }
        case BI_INP: {
            uint32_t port = (uint32_t)(int32_t)args[0].fval;
            if (port == 0x03DAU) {
                vm->vga_vsync_bit ^= 0x08U;
                res.fval = (double)vm->vga_vsync_bit;
            } else if (port == 0x0060U) {
                res.fval = (double)vm->last_key_ascii;
            } else {
                res.fval = 0.0;
            }
            break;
        }
        case BI_FRE:     res.fval = 65536.0; break;
        case BI_MKI:     { int16_t v = (int16_t)(int32_t)args[0].fval; res.is_str = true; s_ms->memcpy(res.sval, &v, 2); res.sval[2] = 0; res.slen = 2U; break; }
        case BI_MKL:     { int32_t v = (int32_t)args[0].fval; res.is_str = true; s_ms->memcpy(res.sval, &v, 4); res.sval[4] = 0; res.slen = 4U; break; }
        case BI_MKS:     { float v = (float)args[0].fval; res.is_str = true; s_ms->memcpy(res.sval, &v, 4); res.sval[4] = 0; res.slen = 4U; break; }
        case BI_MKD:     { double v = args[0].fval; res.is_str = true; s_ms->memcpy(res.sval, &v, 8); res.sval[8] = 0; res.slen = 8U; break; }
        case BI_CVI:     { int16_t v = 0; uint16_t n = (args[0].slen < 2U) ? args[0].slen : 2U; if (n) s_ms->memcpy(&v, args[0].sval, n); res.fval = (double)v; break; }
        case BI_CVL:     { int32_t v = 0; uint16_t n = (args[0].slen < 4U) ? args[0].slen : 4U; if (n) s_ms->memcpy(&v, args[0].sval, n); res.fval = (double)v; break; }
        case BI_CVS:     { float v = 0.0f; uint16_t n = (args[0].slen < 4U) ? args[0].slen : 4U; if (n) s_ms->memcpy(&v, args[0].sval, n); res.fval = (double)v; break; }
        case BI_CVD:     { double v = 0.0; uint16_t n = (args[0].slen < 8U) ? args[0].slen : 8U; if (n) s_ms->memcpy(&v, args[0].sval, n); res.fval = v; break; }
        case BI_COMMAND: case BI_ENVIRON: res.is_str = true; res.sval[0] = 0; break;
        case BI_PMAP: {
            double c = args[0].fval;
            int fn = (argc >= 2U) ? (int)args[1].fval : 0;
            if (fn == 0) res.fval = (double)bas_gfx_sxd(vm, c);
            else if (fn == 1) res.fval = (double)bas_gfx_syd(vm, c);
            else if (fn == 2 && vm->win_active) {
                int x0 = vm->view_active ? vm->view_x1 : 0, x1 = vm->view_active ? vm->view_x2 : (bas_gfx_phys_w(vm) - 1);
                res.fval = (x1 != x0) ? (vm->win_x1 + ((c - (double)x0) / (double)(x1 - x0)) * (vm->win_x2 - vm->win_x1)) : c;
            } else if (fn == 3 && vm->win_active) {
                int y0 = vm->view_active ? vm->view_y1 : 0, y1 = vm->view_active ? vm->view_y2 : (bas_gfx_phys_h(vm) - 1);
                double t = (y1 != y0) ? ((c - (double)y0) / (double)(y1 - y0)) : 0.0;
                if (!vm->win_screen) t = 1.0 - t;
                res.fval = vm->win_y1 + t * (vm->win_y2 - vm->win_y1);
            } else res.fval = c;
            break;
        }
        case BI_VARPTR:  res.fval = 0.0; break;
        case BI_SNDDEV: {
            res.is_str = true;
            const char *dn = (s_audio && s_audio->device_name) ? s_audio->device_name() : "None (PC Speaker)";
            uint32_t dl = (uint32_t)s_ms->strlen(dn);
            if (dl >= BAS_MAX_STR_LEN) dl = BAS_MAX_STR_LEN - 1U;
            if (dl > 0U) s_ms->memcpy(res.sval, dn, dl);
            res.sval[dl] = 0; res.slen = (uint16_t)dl;
            break;
        }
        case BI_SNDTYPE:
            res.fval = (double)((s_audio && s_audio->device_type) ? s_audio->device_type() : AUDIO_DEV_NONE);
            break;
        case BI_SNDVOL:
            res.fval = (double)((s_audio && s_audio->get_volume) ? s_audio->get_volume() : 0U);
            break;
    }
    if (res.is_str && res.slen == 0U && res.sval[0]) res.slen = (uint16_t)s_ms->strlen(res.sval);
    vm_push_val(vm, &res);
}

/* --- Command Dispatcher (O(1) switch) --- */

static void vm_exec_cmd(BasVm *vm, uint8_t cmd_id, uint8_t sub) {
    switch ((BasCmdId)cmd_id) {
        case CMD_PRINT_VAL: {
            BasVal v = vm_pop(vm);
            int fslot = sub ? ((int)vm_pop_num(vm) - 1) : -1;
            char nb[28];
            const char *s = v.is_str ? v.sval : (bas_num_to_str(v.fval, nb), nb);
            bas_emit_out(vm, fslot, s);
            break;
        }
        case CMD_PRINT_SEP: {
            int fslot = (sub & 0x80U) ? ((int)vm_pop_num(vm) - 1) : -1;
            if ((sub & 0x7FU) == 0U) bas_emit_out(vm, fslot, "\n");
            else if (fslot >= 0) bas_emit_out(vm, fslot, ",");
            else {
                int spc = 14 - (vm->cur_col % 14);
                if (spc < 1) spc = 14;
                char pad[16];
                for (int k = 0; k < spc; k++) pad[k] = ' ';
                pad[spc] = 0;
                bas_emit_out(vm, -1, pad);
            }
            break;
        }
        case CMD_PRINT_USING: {
            uint8_t argc = sub & 0x7FU;
            bool has_f = (sub & 0x80U) != 0U;
            bool nl = (vm_pop_num(vm) != 0.0);
            BasVal *vals = NULL;
            if (argc > 0U) {
                vals = (BasVal *)s_heap->alloc((uint32_t)argc * (uint32_t)sizeof(BasVal), s_owner_tid);
                for (int i = (int)argc - 1; i >= 0; i--) {
                    BasVal v = vm_pop(vm);
                    if (vals) vals[i] = v;
                }
            }
            BasVal fmt = vm_pop(vm);
            int fslot = has_f ? ((int)vm_pop_num(vm) - 1) : -1;
            bas_print_using_vals(vm, fslot, fmt.sval, vals, vals ? argc : 0U, nl);
            if (vals) s_heap->free(vals);
            break;
        }
        case CMD_WRITE_VAL: {
            BasVal v = vm_pop(vm);
            bool has_f = (sub & 1U) != 0U;
            bool first = (sub & 2U) != 0U;
            int fslot = has_f ? ((int)vm_pop_num(vm) - 1) : -1;
            if (!first) bas_emit_out(vm, fslot, ",");
            if (v.is_str) {
                bas_emit_out(vm, fslot, "\"");
                bas_emit_out(vm, fslot, v.sval);
                bas_emit_out(vm, fslot, "\"");
            } else {
                char nb[28]; bas_num_to_str(v.fval, nb);
                bas_emit_out(vm, fslot, nb);
            }
            break;
        }
        case CMD_CLS:
            if (vm->gfx_active) {
                bas_gfx_clear(vm, vm->bg_color);
                vm->cur_row = 0; vm->cur_col = 0;
            } else {
                s_host->vga_init_shell();
                vm->cur_row = 0; vm->cur_col = 0; vm->use_cursor_pos = false;
            }
            break;
        case CMD_LOCATE: {
            int col = (sub & 2U) ? ((int)vm_pop_num(vm) - 1) : vm->cur_col;
            int row = (sub & 1U) ? ((int)vm_pop_num(vm) - 1) : vm->cur_row;
            int max_row = (vm->gfx_active && vm->gfx_is_vga12) ? 29 : 24;
            if (row < 0) row = 0;
            if (row > max_row) row = max_row;
            if (col < 0) col = 0;
            if (col > 79) col = 79;
            vm->cur_row = row; vm->cur_col = col; vm->use_cursor_pos = true;
            break;
        }
        case CMD_COLOR:
            if (sub & 2U) vm->bg_color = (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF);
            if (sub & 1U) vm->fg_color = (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF);
            if (!vm->gfx_active) vm->use_cursor_pos = true;
            break;
        case CMD_SLEEP:
            if (sub == 0U) {
                if (vm->gfx_active && vm->gfx_is_vga12 && !vm->gfx_double_buf && s_v12 && s_v12->flip) {
                    s_v12->flip();
                }
                while (!vm->aborted && !vm->halted) {
                    if (bas_poll_abort(vm)) break;
                    if (vm->pending_key) { vm->pending_key = 0U; break; }
                    if (s_host->k_delay_ms) s_host->k_delay_ms(10U);
                }
            } else {
                double sec = vm_pop_num(vm);
                if (sec > 0.0) bas_sleep_ms(vm, (uint32_t)(sec * 1000.0), true);
            }
            break;
        case CMD_LIMIT: {
            int fps = (int)vm_pop_num(vm);
            if (fps > 0) bas_sleep_ms(vm, (uint32_t)(1000 / fps), false);
            break;
        }
        case CMD_DELAY: {
            int ms = (int)vm_pop_num(vm);
            if (ms > 0) bas_sleep_ms(vm, (uint32_t)ms, false);
            break;
        }
        case CMD_RANDOMIZE:
            if (sub == 0U) vm->rng_state = (s_host->get_ticks ? s_host->get_ticks() : 12345U) ^ 0x9E3779B9U;
            else vm->rng_state = (uint32_t)(int32_t)vm_pop_num(vm) ^ 0x9E3779B9U;
            if (vm->rng_state == 0U) vm->rng_state = 1U;
            break;
        case CMD_POKE: {
            uint8_t val = (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF);
            uint32_t addr = (uint32_t)(int32_t)vm_pop_num(vm);
            bas_poke(vm, addr, val);
            break;
        }
        case CMD_DEF_SEG:
            vm->def_seg = sub ? (uint32_t)(int32_t)vm_pop_num(vm) : 0U;
            break;
        case CMD_BEEP:  bas_pc_speaker(vm, 800U, 120U); break;
        case CMD_SOUND: {
            double ticks = vm_pop_num(vm), freq = vm_pop_num(vm);
            if (ticks > 0.0) {
                uint32_t ms = (uint32_t)(ticks * 55.0);
                if (freq >= 32767.0) bas_pc_speaker(vm, 0U, ms);
                else if (freq >= 37.0 && freq <= 20000.0) bas_pc_speaker(vm, (uint32_t)freq, ms);
            }
            break;
        }
        case CMD_PLAY:  { BasVal m = vm_pop(vm); bas_play_mml(vm, m.sval); break; }
        case CMD_SNDVOL: {
            int v = (int)vm_pop_num(vm);
            if (v < 0) v = 0;
            if (v > 15) v = 15;
            if (s_audio && s_audio->set_volume) s_audio->set_volume((uint8_t)v);
            break;
        }
        case CMD_SNDSTOP:
            if (s_audio && s_audio->stop) s_audio->stop();
            break;
        case CMD_KILL: {
            BasVal fn = vm_pop(vm);
            if (fn.sval[0] && s_host && s_host->cmd_del_file) s_host->cmd_del_file(fn.sval);
            break;
        }
        case CMD_WAIT: {
            if (sub) (void)vm_pop(vm);
            (void)vm_pop(vm);
            uint32_t port = (uint32_t)(int32_t)vm_pop_num(vm);
            if (port == 0x03DAU) bas_sleep_ms(vm, 16U, false);
            break;
        }
        case CMD_OPEN: {
            int rl = (int)vm_pop_num(vm);
            int slot = (int)vm_pop_num(vm) - 1;
            BasVal fn = vm_pop(vm);
            if (slot < 0 || slot >= (int)BAS_MAX_FILES) { bas_vm_error(vm, "invalid file number"); break; }
            bas_file_close(vm, (uint32_t)slot);
            BasFile *f = &vm->files[slot];
            size_t fl = s_ms->strlen(fn.sval); if (fl >= sizeof(f->path)) fl = sizeof(f->path) - 1U;
            s_ms->memcpy(f->path, fn.sval, fl); f->path[fl] = 0;
            f->mode = sub; f->dirty = false; f->rec_len = (uint16_t)((rl > 0 && rl < 32768) ? rl : 128);
            f->pos = 0; f->len = 0; f->cap = 0; f->buf = NULL;
            if (sub == 1U || sub == 3U || sub == 4U || sub == 5U) {
                uint32_t got = 0U;
                uint8_t *tmp = bas_read_file_dyn(f->path, &got);
                if (tmp) { if (got > 0U) bas_file_append(f, (const char *)tmp, got); s_heap->free(tmp); }
                else if (sub == 1U) { f->mode = 0; bas_vm_error(vm, "file not found"); }
            }
            break;
        }
        case CMD_CLOSE:
            if (sub == 0U) { for (uint32_t i = 0; i < BAS_MAX_FILES; i++) bas_file_close(vm, i); }
            else { int slot = (int)vm_pop_num(vm) - 1; if (slot >= 0 && slot < (int)BAS_MAX_FILES) bas_file_close(vm, (uint32_t)slot); }
            break;
        case CMD_SEEK: {
            int32_t np = (int32_t)vm_pop_num(vm) - 1;
            int slot = (int)vm_pop_num(vm) - 1;
            if (slot >= 0 && slot < (int)BAS_MAX_FILES && vm->files[slot].mode != 0) {
                BasFile *f = &vm->files[slot];
                uint32_t rsz = (f->mode == 5U && f->rec_len > 0U) ? (uint32_t)f->rec_len : 1U;
                f->pos = (np >= 0) ? ((uint32_t)np * rsz) : 0U;
            }
            break;
        }
        case CMD_READ_DATA: {
            if (vm->data_idx >= vm->prog->data_cnt) { bas_vm_error(vm, "out of DATA"); break; }
            const BasDataItem *d = &vm->prog->data_items[vm->data_idx++];
            if (sub) {
                if (d->is_str) vm_push_str(vm, vm_str(vm, d->str_off));
                else { char nb[28]; bas_num_to_str(d->fval, nb); vm_push_str(vm, nb); }
            } else {
                vm_push_num(vm, d->is_str ? bas_str_to_num(vm_str(vm, d->str_off)) : d->fval);
            }
            break;
        }
        case CMD_RESTORE: vm->data_idx = vm_u32(vm); break;
        case CMD_INPUT_KEY: {
            char line[BAS_MAX_STR_LEN]; int lp = 0; line[0] = 0;
            while (!vm->aborted && !vm->halted) {
                uint16_t k = 0U;
                if (bas_next_key_nonblock(vm, &k)) {
                    if (k == '\n' || k == '\r') { bas_print_str(vm, "\n"); break; }
                    if ((k == '\b' || k == 0x7FU) && lp > 0) { lp--; line[lp] = 0; bas_print_str(vm, "\b \b"); }
                    else if (k >= 32 && k <= 126 && lp < (int)BAS_MAX_STR_LEN - 1) {
                        char ch[2] = { (char)k, 0 };
                        line[lp++] = (char)k; line[lp] = 0; bas_print_str(vm, ch);
                    }
                } else if (s_host->k_delay_ms) s_host->k_delay_ms(5U);
            }
            if (sub & 1U) vm_push_str(vm, line); else vm_push_num(vm, bas_str_to_num(line));
            break;
        }
        case CMD_INPUT_FILE: {
            int slot = (int)vm_pop_num(vm) - 1;
            bool is_str = (sub & 1U) != 0U, is_line = (sub & 2U) != 0U;
            char out[BAS_MAX_STR_LEN]; int oi = 0; out[0] = 0;
            if (slot >= 0 && slot < (int)BAS_MAX_FILES && vm->files[slot].mode != 0 && vm->files[slot].buf) {
                BasFile *f = &vm->files[slot];
                if (is_line) {
                    while (f->pos < f->len && f->buf[f->pos] != '\n') {
                        char c = f->buf[f->pos++];
                        if (c != '\r' && oi < (int)BAS_MAX_STR_LEN - 1) out[oi++] = c;
                    }
                    if (f->pos < f->len && f->buf[f->pos] == '\n') f->pos++;
                } else {
                    while (f->pos < f->len && (f->buf[f->pos] == ' ' || f->buf[f->pos] == '\t' || f->buf[f->pos] == '\r' || f->buf[f->pos] == '\n')) f->pos++;
                    bool in_q = false;
                    if (f->pos < f->len && f->buf[f->pos] == '"') { in_q = true; f->pos++; }
                    while (f->pos < f->len) {
                        char c = f->buf[f->pos++];
                        if (in_q) { if (c == '"') break; }
                        else if (c == ',' || c == '\n' || c == '\r') break;
                        if (oi < (int)BAS_MAX_STR_LEN - 1) out[oi++] = c;
                    }
                    if (in_q && f->pos < f->len && f->buf[f->pos] == ',') f->pos++;
                }
                out[oi] = 0;
            }
            if (is_str) vm_push_str(vm, out); else vm_push_num(vm, bas_str_to_num(out));
            break;
        }
        case CMD_GET_KEY_C64: {
            char ks[BAS_MAX_STR_LEN]; bas_read_key_str(vm, ks, false); vm_push_str(vm, ks);
            break;
        }
        case CMD_GET_FILE: {
            uint8_t nd = (sub >> 2) & 3U;
            BasVal idxv[3];
            for (int k = (int)nd - 1; k >= 0; k--) idxv[k] = vm_pop(vm);
            BasVal cur = vm_pop(vm);
            bool is_str = (sub & 1U) != 0U, has_pos = (sub & 2U) != 0U;
            int32_t np = has_pos ? ((int32_t)vm_pop_num(vm) - 1) : -1;
            int slot = (int)vm_pop_num(vm) - 1;
            BasVal res; s_ms->memset(&res, 0, sizeof(res)); res.is_str = is_str;
            if (slot >= 0 && slot < (int)BAS_MAX_FILES && vm->files[slot].mode != 0) {
                BasFile *f = &vm->files[slot];
                uint32_t rsz = (f->mode == 5U && f->rec_len > 0U) ? (uint32_t)f->rec_len : 1U;
                if (has_pos && np >= 0) f->pos = (uint32_t)np * rsz;
                if (is_str) {
                    uint32_t want = cur.slen ? (uint32_t)cur.slen : 1U;
                    if (want >= BAS_MAX_STR_LEN) want = BAS_MAX_STR_LEN - 1U;
                    uint32_t avail = (f->pos < f->len) ? (f->len - f->pos) : 0U;
                    uint32_t n = (want < avail) ? want : avail;
                    if (n > 0U) s_ms->memcpy(res.sval, f->buf + f->pos, n);
                    res.sval[n] = 0; res.slen = (uint16_t)n; f->pos += n;
                } else {
                    int32_t iv = 0;
                    if (f->pos + 4U <= f->len) { s_ms->memcpy(&iv, f->buf + f->pos, 4U); f->pos += 4U; }
                    res.fval = (double)iv;
                }
            }
            for (uint8_t k = 0; k < nd; k++) vm_push_val(vm, &idxv[k]);
            vm_push_val(vm, &res);
            break;
        }
        case CMD_PUT_FILE: {
            BasVal val = vm_pop(vm);
            int32_t np = sub ? ((int32_t)vm_pop_num(vm) - 1) : -1;
            int slot = (int)vm_pop_num(vm) - 1;
            if (slot >= 0 && slot < (int)BAS_MAX_FILES && vm->files[slot].mode != 0) {
                BasFile *f = &vm->files[slot];
                uint32_t rsz = (f->mode == 5U && f->rec_len > 0U) ? (uint32_t)f->rec_len : 1U;
                if (sub && np >= 0) f->pos = (uint32_t)np * rsz;
                int32_t iv = 0;
                const char *src = val.is_str ? val.sval : (iv = (int32_t)val.fval, (const char *)&iv);
                uint32_t n = val.is_str ? (uint32_t)val.slen : 4U;
                if (f->pos + n + 1U > f->cap) {
                    uint32_t ncap = f->cap ? (f->cap * 2U) : 256U;
                    while (ncap < f->pos + n + 1U) ncap *= 2U;
                    char *nb = (char *)s_heap->realloc(f->buf, ncap, s_owner_tid);
                    if (!nb) break;
                    if (ncap > f->len) s_ms->memset(nb + f->len, 0, ncap - f->len);
                    f->buf = nb; f->cap = ncap;
                }
                if (n > 0U) s_ms->memcpy(f->buf + f->pos, src, n);
                f->pos += n;
                if (f->pos > f->len) { f->len = f->pos; f->buf[f->len] = 0; }
                f->dirty = true;
            }
            break;
        }
        case CMD_BSAVE: {
            uint32_t n = (uint32_t)(int32_t)vm_pop_num(vm);
            uint32_t off = (uint32_t)(int32_t)vm_pop_num(vm);
            BasVal fn = vm_pop(vm);
            if (n > 0U && s_host->fs_write_raw_file) {
                if (vm->def_seg == 0xA000U && vm->gfx_active && s_gfx && s_gfx->backbuf && off + n <= BAS_GFX_BYTES) {
                    (void)s_host->fs_write_raw_file(fn.sval, s_gfx->backbuf() + off, n);
                } else {
                    uint32_t base = vm->def_seg ? (vm->def_seg * 16U + off) : off;
                    if (bas_vmem_ensure(vm, base + n - 1U)) (void)s_host->fs_write_raw_file(fn.sval, vm->vmem + base, n);
                }
            }
            break;
        }
        case CMD_BLOAD: {
            uint32_t off = sub ? (uint32_t)(int32_t)vm_pop_num(vm) : 0U;
            BasVal fn = vm_pop(vm);
            uint32_t got = 0U;
            uint8_t *buf = bas_read_file_dyn(fn.sval, &got);
            if (!buf) { bas_vm_error(vm, "file not found"); break; }
            if (got > 0U) {
                if (vm->def_seg == 0xA000U && vm->gfx_active && s_gfx) {
                    uint32_t lim = (off + got <= BAS_GFX_BYTES) ? got : (BAS_GFX_BYTES - off);
                    for (uint32_t i = 0; i < lim; i++) s_gfx->putpx((int)((off + i) % BAS_GFX_W), (int)((off + i) / BAS_GFX_W), buf[i]);
                } else {
                    uint32_t base = vm->def_seg ? (vm->def_seg * 16U + off) : off;
                    if (bas_vmem_ensure(vm, base + got - 1U)) s_ms->memcpy(vm->vmem + base, buf, got);
                }
            }
            s_heap->free(buf);
            break;
        }
        case CMD_SCREEN: {
            int p4 = (sub >= 4U) ? (int)vm_pop_num(vm) : 0;
            int p3 = (sub >= 3U) ? (int)vm_pop_num(vm) : 0;
            int p2 = (sub >= 2U) ? (int)vm_pop_num(vm) : 0;
            int mode = (sub >= 1U) ? (int)vm_pop_num(vm) : 0;
            bool dbuf = (sub >= 4U && p3 != p4) || (sub == 3U && p2 != p3);
            if (mode == 0) bas_gfx_leave(vm);
            else if (mode == 256) {
                int nw = vm->newimg_w ? vm->newimg_w : 320;
                int nh = vm->newimg_h ? vm->newimg_h : 200;
                if (nw == 640 && nh == 480 && vm->newimg_mode != 256 && vm->newimg_mode != 32 && s_v12 && s_v12->enter) {
                    (void)bas_gfx_enter_vga12(vm, true);
                } else {
                    (void)bas_gfx_enter_wh(vm, nw, nh, true);
                }
            }
            else if (mode == 7 || mode == 9 || mode == 11 || mode == 12 || mode == 13) (void)bas_gfx_enter(vm, mode, dbuf);
            break;
        }
        case CMD_PCOPY: bas_gfx_pcopy(vm); break;
        case CMD_DISPLAY:
            if (vm->gfx_active) {
                if (!vm->gfx_double_buf) {
                    vm->gfx_double_buf = true;
                    if (!vm->gfx_is_vga12 && s_gfx && s_gfx->set_double_buf) s_gfx->set_double_buf(true);
                }
                bas_gfx_pcopy(vm);
            }
            break;
        case CMD_AUTODISPLAY:
            if (vm->gfx_active) {
                vm->gfx_double_buf = false;
                if (!vm->gfx_is_vga12 && s_gfx && s_gfx->set_double_buf) s_gfx->set_double_buf(false);
                bas_gfx_pcopy(vm);
            }
            break;
        case CMD_PALETTE:
            if (sub == 0U) bas_vga_init_pal256(vm);
            else {
                uint32_t col = (uint32_t)(int32_t)vm_pop_num(vm);
                uint8_t idx = (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF);
                if (col <= 63U) {
                    bas_vga_set_dac_entry(vm, idx, (uint8_t)(((col >> 4) & 3U) * 85U), (uint8_t)(((col >> 2) & 3U) * 85U), (uint8_t)((col & 3U) * 85U));
                } else {
                    bas_vga_set_dac_entry(vm, idx, (uint8_t)((col >> 16) & 0xFFU), (uint8_t)((col >> 8) & 0xFFU), (uint8_t)(col & 0xFFU));
                }
            }
            break;
        case CMD_PALETTE_USING: {
            const char *aname = vm_str(vm, vm_u32(vm));
            int32_t sidx = (int32_t)vm_pop_num(vm);
            int32_t ai = bas_arr_find(vm, aname);
            if (ai >= 0 && !vm->arrs[ai].is_str) {
                const BasArr *ar = &vm->arrs[ai];
                uint32_t tot = bas_arr_total(ar);
                int32_t base = sidx - ar->lb1;
                if (base < 0) base = 0;
                for (uint32_t i = 0; i < 256U && (uint32_t)base + i < tot; i++) {
                    int32_t v = (int32_t)ar->fdata[(uint32_t)base + i];
                    if (v >= 0) {
                        uint8_t r6 = (uint8_t)(v & 0x3F);
                        uint8_t g6 = (uint8_t)((v >> 8) & 0x3F);
                        uint8_t b6 = (uint8_t)((v >> 16) & 0x3F);
                        bas_vga_set_dac_entry(vm, (uint8_t)i, (uint8_t)(r6 << 2), (uint8_t)(g6 << 2), (uint8_t)(b6 << 2));
                    }
                }
            }
            break;
        }
        case CMD_OUT: {
            uint8_t val = (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF);
            uint32_t port = (uint32_t)(int32_t)vm_pop_num(vm);
            if (port == 0x03C8U) { vm->dac_w_idx = val; vm->dac_w_comp = 0U; }
            else if (port == 0x03C9U) {
                vm->dac_rgb[vm->dac_w_comp++] = (uint8_t)((val & 0x3FU) << 2);
                if (vm->dac_w_comp >= 3U) {
                    bas_vga_set_dac_entry(vm, vm->dac_w_idx, vm->dac_rgb[0], vm->dac_rgb[1], vm->dac_rgb[2]);
                    vm->dac_w_idx++; vm->dac_w_comp = 0U;
                }
            }
            break;
        }
        case CMD_PSET: {
            uint8_t col = (sub & 2U) ? (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF) : ((sub & 1U) ? vm->bg_color : vm->fg_color);
            double y = vm_pop_num(vm), x = vm_pop_num(vm);
            if (sub & 4U) { x += vm->draw_x; y += vm->draw_y; }
            vm->draw_x = x; vm->draw_y = y;
            bas_gfx_putpx(vm, bas_gfx_sxd(vm, x), bas_gfx_syd(vm, y), col);
            break;
        }
        case CMD_LINE: {
            uint8_t col = (sub & 1U) ? (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF) : vm->fg_color;
            double y2 = vm_pop_num(vm), x2 = vm_pop_num(vm);
            double y1 = vm->draw_y, x1 = vm->draw_x;
            if (!(sub & 8U)) {
                y1 = vm_pop_num(vm); x1 = vm_pop_num(vm);
                if (sub & 16U) { x1 += vm->draw_x; y1 += vm->draw_y; }
            }
            if (sub & 32U) { x2 += x1; y2 += y1; }
            vm->draw_x = x2; vm->draw_y = y2;
            if (sub & 4U)      bas_gfx_box(vm, x1, y1, x2, y2, col, true);
            else if (sub & 2U) bas_gfx_box(vm, x1, y1, x2, y2, col, false);
            else               bas_gfx_line(vm, x1, y1, x2, y2, col);
            break;
        }
        case CMD_CIRCLE: {
            double aspect = (sub & 8U) ? vm_pop_num(vm) : 1.0;
            double end_a  = (sub & 4U) ? vm_pop_num(vm) : 6.28318530717958647692;
            double str_a  = (sub & 2U) ? vm_pop_num(vm) : 0.0;
            uint8_t col   = (sub & 1U) ? (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF) : vm->fg_color;
            double r = vm_pop_num(vm), y = vm_pop_num(vm), x = vm_pop_num(vm);
            if (sub & 16U) { x += vm->draw_x; y += vm->draw_y; }
            vm->draw_x = x; vm->draw_y = y;
            if (sub & 0x0EU) bas_gfx_circle_arc(vm, x, y, r, col, str_a, end_a, aspect);
            else             bas_gfx_circle(vm, x, y, r, col);
            break;
        }
        case CMD_PAINT: {
            uint8_t border = (sub & 2U) ? (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF) : 0U;
            uint8_t fill   = (sub & 1U) ? (uint8_t)((int32_t)vm_pop_num(vm) & 0xFF) : vm->fg_color;
            if (!(sub & 2U)) border = fill;
            double y = vm_pop_num(vm), x = vm_pop_num(vm);
            if (sub & 4U) { x += vm->draw_x; y += vm->draw_y; }
            vm->draw_x = x; vm->draw_y = y;
            bas_gfx_paint(vm, x, y, fill, border);
            break;
        }
        case CMD_DRAW: { BasVal cmd = vm_pop(vm); bas_gfx_draw_turtle(vm, cmd.sval); break; }
        case CMD_PRINTSTRING: {
            BasVal txt = vm_pop(vm); int y = (int)vm_pop_num(vm), x = (int)vm_pop_num(vm);
            bas_gfx_printstring(vm, x, y, txt.sval, vm->fg_color);
            break;
        }
        case CMD_GET_SPRITE: {
            const char *aname = vm_str(vm, vm_u32(vm));
            double vy2 = vm_pop_num(vm), vx2 = vm_pop_num(vm);
            double vy1 = vm_pop_num(vm), vx1 = vm_pop_num(vm);
            if (sub & 1U) { vx1 += vm->draw_x; vy1 += vm->draw_y; }
            if (sub & 2U) { vx2 += vx1; vy2 += vy1; }
            uint8_t *gb = (!vm->gfx_is_vga12 && s_gfx && s_gfx->backbuf) ? s_gfx->backbuf() : NULL;
            bool can_get = vm->gfx_active && (vm->gfx_is_vga12 ? (s_v12 && s_v12->getpx) : (gb != NULL));
            if (can_get) {
                int pw = bas_gfx_phys_w(vm), ph = bas_gfx_phys_h(vm);
                int x0 = bas_gfx_sxd(vm, vx1), y0 = bas_gfx_syd(vm, vy1);
                int x1 = bas_gfx_sxd(vm, vx2), y1 = bas_gfx_syd(vm, vy2);
                if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
                if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
                int sw = x1 - x0 + 1, sh = y1 - y0 + 1;
                if (sw > 0 && sh > 0) {
                    uint32_t need = 2U + (uint32_t)sw * (uint32_t)sh;
                    int32_t ai = bas_arr_find(vm, aname);
                    if (ai < 0 || bas_arr_total(&vm->arrs[ai]) < need) {
                        if (!bas_arr_dim_bounds(vm, aname, false, 1U, 0, (int32_t)need, 0, 0, 0, 0, (ai >= 0), false, -1)) break;
                        ai = bas_arr_find(vm, aname);
                    }
                    if (ai >= 0 && !vm->arrs[ai].is_str) {
                        BasArr *ar = &vm->arrs[ai];
                        ar->fdata[0] = (double)sw; ar->fdata[1] = (double)sh;
                        uint32_t idx = 2U;
                        for (int r = 0; r < sh; r++) {
                            for (int c = 0; c < sw; c++) {
                                int px = x0 + c, py = y0 + r;
                                uint8_t pv = 0U;
                                if (px >= 0 && px < pw && py >= 0 && py < ph) {
                                    pv = vm->gfx_is_vga12 ? s_v12->getpx(px, py)
                                                          : gb[(uint32_t)py * BAS_GFX_W + (uint32_t)px];
                                }
                                ar->fdata[idx++] = (double)pv;
                            }
                        }
                    }
                }
            }
            break;
        }
        case CMD_PUT_SPRITE: {
            const char *aname = vm_str(vm, vm_u32(vm));
            double vy = vm_pop_num(vm), vx = vm_pop_num(vm);
            if (sub & 0x10U) { vx += vm->draw_x; vy += vm->draw_y; }
            uint8_t mode = sub & 0x0FU;
            int32_t ai = bas_arr_find(vm, aname);
            uint8_t *gb = (!vm->gfx_is_vga12 && s_gfx && s_gfx->backbuf) ? s_gfx->backbuf() : NULL;
            bool can_put = vm->gfx_active && (vm->gfx_is_vga12 ? (s_v12 && s_v12->getpx && s_v12->putpx) : (gb != NULL));
            if (ai >= 0 && !vm->arrs[ai].is_str && can_put) {
                int pw = bas_gfx_phys_w(vm), ph = bas_gfx_phys_h(vm);
                BasArr *ar = &vm->arrs[ai];
                uint32_t tot = bas_arr_total(ar);
                if (tot >= 2U) {
                    int sw = (int)ar->fdata[0], sh = (int)ar->fdata[1];
                    int sx0 = bas_gfx_sx(vm, (int)vx), sy0 = bas_gfx_sy(vm, (int)vy);
                    uint32_t idx = 2U;
                    for (int r = 0; r < sh; r++) {
                        for (int c = 0; c < sw; c++) {
                            if (idx >= tot) break;
                            uint8_t src = (uint8_t)((int32_t)ar->fdata[idx++] & 0xFF);
                            int dx = sx0 + c, dy = sy0 + r;
                            if (dx < 0 || dx >= pw || dy < 0 || dy >= ph) continue;
                            uint8_t dst = vm->gfx_is_vga12 ? s_v12->getpx(dx, dy)
                                                           : gb[(uint32_t)dy * BAS_GFX_W + (uint32_t)dx];
                            uint8_t outc = (mode == 1U) ? src : ((mode == 2U) ? (uint8_t)(dst | src)
                                         : ((mode == 3U) ? (uint8_t)(dst & src)
                                         : ((mode == 4U) ? (uint8_t)(~src) : (uint8_t)(dst ^ src))));
                            bas_gfx_putpx(vm, dx, dy, outc);
                        }
                    }
                }
            }
            break;
        }
        case CMD_WINDOW:
            if (sub == 0U) vm->win_active = false;
            else {
                vm->win_y2 = vm_pop_num(vm); vm->win_x2 = vm_pop_num(vm);
                vm->win_y1 = vm_pop_num(vm); vm->win_x1 = vm_pop_num(vm);
                vm->win_screen = (sub == 2U); vm->win_active = true;
            }
            break;
        case CMD_VIEW:
            if (sub == 0U) vm->view_active = false;
            else {
                int y2 = (int)vm_pop_num(vm), x2 = (int)vm_pop_num(vm);
                int y1 = (int)vm_pop_num(vm), x1 = (int)vm_pop_num(vm);
                int pw = bas_gfx_phys_w(vm), ph = bas_gfx_phys_h(vm);
                int sx1 = (vm->gfx_virt_w == pw) ? x1 : (x1 * pw) / vm->gfx_virt_w;
                int sy1 = (vm->gfx_virt_h == ph) ? y1 : (y1 * ph) / vm->gfx_virt_h;
                int sx2 = (vm->gfx_virt_w == pw) ? x2 : (x2 * pw) / vm->gfx_virt_w;
                int sy2 = (vm->gfx_virt_h == ph) ? y2 : (y2 * ph) / vm->gfx_virt_h;
                if (sx1 > sx2) { int t = sx1; sx1 = sx2; sx2 = t; }
                if (sy1 > sy2) { int t = sy1; sy1 = sy2; sy2 = t; }
                vm->view_x1 = sx1; vm->view_y1 = sy1; vm->view_x2 = sx2; vm->view_y2 = sy2;
                vm->view_active = true;
            }
            break;
    }
}

/* --- Main Bytecode Dispatch Loop --- */

static int bas_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static void bas_vm_exec(BasVm *vm) {
    const BasProg *prog = vm->prog;
    while (!vm->halted && vm->pc < prog->code_len) {
        vm->step_ctr++;
        if ((vm->step_ctr & 0xFFU) == 0U && bas_poll_abort(vm)) break;
        BasOp op = (BasOp)vm_u8(vm);
        switch (op) {
            case OP_NOP: break;
            case OP_HALT: vm->halted = true; break;
            case OP_LINE:
                vm->cur_stmt_pc  = vm->pc - 1U;
                vm->cur_src_line = vm_u32(vm);
                vm->cur_line_num = vm_i32(vm);
                vm->next_stmt_pc = vm_u32(vm);
                break;
            case OP_PUSH_NUM: {
                uint16_t idx = vm_u16(vm);
                vm_push_num(vm, (idx < prog->num_cnt) ? prog->num_pool[idx] : 0.0);
                break;
            }
            case OP_PUSH_INT: vm_push_num(vm, (double)vm_i32(vm)); break;
            case OP_PUSH_STR: vm_push_str(vm, vm_str(vm, vm_u32(vm))); break;
            case OP_POP:      (void)vm_pop(vm); break;
            case OP_DUP:      if (vm->sp > 0U) { BasVal top = vm->stk[vm->sp - 1U]; vm_push_val(vm, &top); } break;

            case OP_ADD: {
                BasVal r = vm_pop(vm), l = vm_pop(vm);
                if (l.is_str || r.is_str) {
                    char buf[BAS_MAX_STR_LEN];
                    uint32_t ln = l.slen;
                    if (ln >= BAS_MAX_STR_LEN) ln = BAS_MAX_STR_LEN - 1U;
                    if (ln > 0U) s_ms->memcpy(buf, l.sval, ln);
                    uint32_t rn = r.slen;
                    if (ln + rn >= BAS_MAX_STR_LEN) rn = (BAS_MAX_STR_LEN - 1U) - ln;
                    if (rn > 0U) s_ms->memcpy(buf + ln, r.sval, rn);
                    vm_push_str_n(vm, buf, ln + rn);
                } else vm_push_num(vm, l.fval + r.fval);
                break;
            }
            case OP_SUB: { BasVal r = vm_pop(vm), l = vm_pop(vm); vm_push_num(vm, l.fval - r.fval); break; }
            case OP_MUL: { BasVal r = vm_pop(vm), l = vm_pop(vm); vm_push_num(vm, l.fval * r.fval); break; }
            case OP_DIV: {
                BasVal r = vm_pop(vm), l = vm_pop(vm);
                if (r.fval == 0.0) { bas_vm_error(vm, "division by zero"); break; }
                vm_push_num(vm, l.fval / r.fval);
                break;
            }
            case OP_IDIV: {
                double rf = vm_pop_num(vm), lf = vm_pop_num(vm);
                int32_t r = (int32_t)((rf >= 0.0) ? (rf + 0.5) : (rf - 0.5));
                int32_t l = (int32_t)((lf >= 0.0) ? (lf + 0.5) : (lf - 0.5));
                if (r == 0) { bas_vm_error(vm, "division by zero"); break; }
                vm_push_num(vm, (double)(l / r));
                break;
            }
            case OP_MOD: {
                double rf = vm_pop_num(vm), lf = vm_pop_num(vm);
                int32_t r = (int32_t)((rf >= 0.0) ? (rf + 0.5) : (rf - 0.5));
                int32_t l = (int32_t)((lf >= 0.0) ? (lf + 0.5) : (lf - 0.5));
                if (r == 0) { bas_vm_error(vm, "division by zero"); break; }
                vm_push_num(vm, (double)(l % r));
                break;
            }
            case OP_POW: { BasVal r = vm_pop(vm), l = vm_pop(vm); vm_push_num(vm, bas_pow(l.fval, r.fval)); break; }
            case OP_NEG: { BasVal v = vm_pop(vm); vm_push_num(vm, -v.fval); break; }
            case OP_NOT: { BasVal v = vm_pop(vm); vm_push_num(vm, (double)(~(int32_t)v.fval)); break; }
            case OP_AND: { int32_t r = (int32_t)vm_pop_num(vm), l = (int32_t)vm_pop_num(vm); vm_push_num(vm, (double)(l & r)); break; }
            case OP_OR:  { int32_t r = (int32_t)vm_pop_num(vm), l = (int32_t)vm_pop_num(vm); vm_push_num(vm, (double)(l | r)); break; }
            case OP_XOR: { int32_t r = (int32_t)vm_pop_num(vm), l = (int32_t)vm_pop_num(vm); vm_push_num(vm, (double)(l ^ r)); break; }
            case OP_EQV: { int32_t r = (int32_t)vm_pop_num(vm), l = (int32_t)vm_pop_num(vm); vm_push_num(vm, (double)(~(l ^ r))); break; }
            case OP_IMP: { int32_t r = (int32_t)vm_pop_num(vm), l = (int32_t)vm_pop_num(vm); vm_push_num(vm, (double)((~l) | r)); break; }

            case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
                BasVal r = vm_pop(vm), l = vm_pop(vm);
                int cmp = (l.is_str || r.is_str) ? bas_strcmp(l.sval, r.sval)
                        : ((l.fval < r.fval) ? -1 : ((l.fval > r.fval) ? 1 : 0));
                bool ok = (op == OP_EQ) ? (cmp == 0) : (op == OP_NE) ? (cmp != 0)
                        : (op == OP_LT) ? (cmp < 0)  : (op == OP_LE) ? (cmp <= 0)
                        : (op == OP_GT) ? (cmp > 0)  : (cmp >= 0);
                vm_push_num(vm, ok ? -1.0 : 0.0);
                break;
            }

            case OP_LOAD_VAR: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                BasVar *v = bas_var_resolve(vm, name, is_str, NULL, NULL);
                if (!v) break;
                if (v->is_str) vm_push_str_n(vm, v->sval ? v->sval : "", v->sval ? v->slen : 0U);
                else vm_push_num(vm, v->fval);
                break;
            }
            case OP_STORE_VAR: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                BasVal val = vm_pop(vm);
                BasVar *v = bas_var_resolve(vm, name, is_str, NULL, NULL);
                if (!v) break;
                if (v->is_str) {
                    if (v->sval) s_heap->free(v->sval);
                    v->sval = bas_strdup_n(val.sval, val.slen);
                    v->slen = v->sval ? (uint32_t)val.slen : 0U;
                } else v->fval = val.fval;
                break;
            }
            case OP_LOAD_ARR: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                uint8_t nd = vm_u8(vm);
                int32_t iv3 = (nd >= 3U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t iv2 = (nd >= 2U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t iv1 = (nd >= 1U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t ai = bas_arr_find(vm, name);
                if (ai < 0) {
                    int32_t ob = vm->option_base;
                    if (!bas_arr_dim_bounds(vm, name, is_str, nd, ob, 10, ob, 10, ob, 10, false, false, -1)) break;
                    ai = bas_arr_find(vm, name);
                }
                BasArr *ar = &vm->arrs[ai];
                int32_t r1 = iv1 - ar->lb1, r2 = iv2 - ar->lb2, r3 = iv3 - ar->lb3;
                if (r1 < 0 || (uint32_t)r1 >= ar->dim1 ||
                    (ar->dim2 > 0U && (r2 < 0 || (uint32_t)r2 >= ar->dim2)) ||
                    (ar->dim3 > 0U && (r3 < 0 || (uint32_t)r3 >= ar->dim3))) {
                    bas_vm_error(vm, "subscript out of range"); break;
                }
                uint32_t s2 = ar->dim2 ? ar->dim2 : 1U, s3 = ar->dim3 ? ar->dim3 : 1U;
                uint32_t flat = ((uint32_t)r1 * s2 + (ar->dim2 ? (uint32_t)r2 : 0U)) * s3 + (ar->dim3 ? (uint32_t)r3 : 0U);
                if (ar->is_str) vm_push_str(vm, ar->sdata[flat] ? ar->sdata[flat] : "");
                else vm_push_num(vm, ar->fdata[flat]);
                break;
            }
            case OP_STORE_ARR: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                uint8_t nd = vm_u8(vm);
                BasVal val = vm_pop(vm);
                int32_t iv3 = (nd >= 3U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t iv2 = (nd >= 2U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t iv1 = (nd >= 1U) ? (int32_t)vm_pop_num(vm) : 0;
                int32_t ai = bas_arr_find(vm, name);
                if (ai < 0) {
                    int32_t ob = vm->option_base;
                    if (!bas_arr_dim_bounds(vm, name, is_str, nd, ob, 10, ob, 10, ob, 10, false, false, -1)) break;
                    ai = bas_arr_find(vm, name);
                }
                BasArr *ar = &vm->arrs[ai];
                int32_t r1 = iv1 - ar->lb1, r2 = iv2 - ar->lb2, r3 = iv3 - ar->lb3;
                if (r1 < 0 || (uint32_t)r1 >= ar->dim1 ||
                    (ar->dim2 > 0U && (r2 < 0 || (uint32_t)r2 >= ar->dim2)) ||
                    (ar->dim3 > 0U && (r3 < 0 || (uint32_t)r3 >= ar->dim3))) {
                    bas_vm_error(vm, "subscript out of range"); break;
                }
                uint32_t s2 = ar->dim2 ? ar->dim2 : 1U, s3 = ar->dim3 ? ar->dim3 : 1U;
                uint32_t flat = ((uint32_t)r1 * s2 + (ar->dim2 ? (uint32_t)r2 : 0U)) * s3 + (ar->dim3 ? (uint32_t)r3 : 0U);
                if (ar->is_str) { if (ar->sdata[flat]) s_heap->free(ar->sdata[flat]); ar->sdata[flat] = bas_strdup(val.sval); }
                else ar->fdata[flat] = val.fval;
                break;
            }
            case OP_TYPE_DEF: {
                const char *tname = vm_str(vm, vm_u32(vm));
                uint8_t fcnt = vm_u8(vm);
                int32_t ti = -1;
                for (uint32_t k = 0; k < vm->type_cnt; k++) {
                    if (s_ms->strcasecmp(vm->types[k].name, tname) == 0) { ti = (int32_t)k; break; }
                }
                if (ti < 0) {
                    if (vm->type_cnt >= vm->type_cap) {
                        uint32_t ncap = vm->type_cap ? vm->type_cap * 2U : 8U;
                        BasTypeDef *nt = (BasTypeDef *)s_heap->realloc(vm->types, ncap * (uint32_t)sizeof(BasTypeDef), s_owner_tid);
                        if (nt) { vm->types = nt; vm->type_cap = ncap; }
                    }
                    if (vm->type_cnt < vm->type_cap) ti = (int32_t)(vm->type_cnt++);
                }
                if (ti >= 0) {
                    BasTypeDef *td = &vm->types[ti];
                    s_ms->memset(td, 0, sizeof(*td));
                    int ni = 0; while (tname[ni] && ni < 19) { td->name[ni] = tname[ni]; ni++; }
                    td->name[ni] = 0;
                    for (uint8_t i = 0; i < fcnt; i++) {
                        const char *fn = vm_str(vm, vm_u32(vm));
                        bool fstr = vm_u8(vm) != 0U;
                        if (td->field_cnt < 16U) {
                            BasTypeField *fl = &td->fields[td->field_cnt++];
                            int fi = 0; while (fn[fi] && fi < 19) { fl->name[fi] = fn[fi]; fi++; }
                            fl->name[fi] = 0; fl->is_str = fstr;
                        }
                    }
                } else {
                    for (uint8_t i = 0; i < fcnt; i++) { (void)vm_u32(vm); (void)vm_u8(vm); }
                }
                break;
            }
            case OP_DIM: {
                const char *name = vm_str(vm, vm_u32(vm));
                uint8_t flags = vm_u8(vm);
                bool is_str = (flags & 1U) != 0U, is_redim = (flags & 2U) != 0U;
                bool preserve = (flags & 4U) != 0U, has_type = (flags & 8U) != 0U;
                bool is_shared = (flags & 16U) != 0U;
                uint8_t nd = (flags >> 5) & 3U;
                uint8_t lb_mask = (flags & 0x80U) ? vm_u8(vm) : 0U;
                const char *tname = has_type ? vm_str(vm, vm_u32(vm)) : NULL;
                int32_t lb1 = vm->option_base, ub1 = 0, lb2 = vm->option_base, ub2 = 0, lb3 = vm->option_base, ub3 = 0;
                if (nd >= 3U) { ub3 = (int32_t)vm_pop_num(vm); if (lb_mask & 4U) lb3 = (int32_t)vm_pop_num(vm); }
                if (nd >= 2U) { ub2 = (int32_t)vm_pop_num(vm); if (lb_mask & 2U) lb2 = (int32_t)vm_pop_num(vm); }
                if (nd >= 1U) { ub1 = (int32_t)vm_pop_num(vm); if (lb_mask & 1U) lb1 = (int32_t)vm_pop_num(vm); }
                const BasTypeDef *td = NULL;
                if (tname) {
                    for (uint32_t ti = 0; ti < vm->type_cnt; ti++) {
                        if (s_ms->strcasecmp(vm->types[ti].name, tname) == 0) { td = &vm->types[ti]; break; }
                    }
                }
                int32_t arr_owner = -1;
                if (!is_shared && vm->call_sp > 0U && !vm->call_stk[vm->call_sp - 1U].is_deffn) {
                    const BasCallFrame *fr = &vm->call_stk[vm->call_sp - 1U];
                    bool in_sh = false;
                    for (uint32_t s = 0; s < fr->shared_cnt; s++) {
                        if (s_ms->strcasecmp(fr->shared_names[s], name) == 0) { in_sh = true; break; }
                    }
                    if (!in_sh) arr_owner = (int32_t)(vm->call_sp - 1U);
                }
                if (td) {
                    for (uint32_t fi = 0; fi < td->field_cnt; fi++) {
                        char full[32]; int fp = 0; full[0] = 0;
                        s_ms->sb_append(full, &fp, 32, name);
                        s_ms->sb_append(full, &fp, 32, ".");
                        s_ms->sb_append(full, &fp, 32, td->fields[fi].name);
                        if (nd > 0U) (void)bas_arr_dim_bounds(vm, full, td->fields[fi].is_str, nd, lb1, ub1, lb2, ub2, lb3, ub3, is_redim, preserve, arr_owner);
                        else {
                            BasVar *v = bas_var_resolve(vm, full, td->fields[fi].is_str, NULL, NULL);
                            if (v && is_shared) v->is_shared = true;
                        }
                    }
                } else if (nd > 0U) {
                    (void)bas_arr_dim_bounds(vm, name, is_str, nd, lb1, ub1, lb2, ub2, lb3, ub3, is_redim, preserve, arr_owner);
                } else {
                    BasVar *v = bas_var_resolve(vm, name, is_str, NULL, NULL);
                    if (v && is_shared) v->is_shared = true;
                }
                break;
            }
            case OP_DEF_STR: {
                uint8_t c1 = vm_u8(vm), c2 = vm_u8(vm), fl = vm_u8(vm);
                if (c1 >= 'A' && c1 <= 'Z' && c2 >= c1 && c2 <= 'Z') {
                    for (uint8_t ch = c1; ch <= c2; ch++) vm->def_str[ch - 'A'] = fl;
                }
                break;
            }
            case OP_OPTION_BASE:
                vm->option_base = (vm_u8(vm) != 0U) ? 1 : 0;
                break;
            case OP_SHARED: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                char up[32]; int ui = 0;
                while (name[ui] && ui < 31) { up[ui] = s_ms->toupper(name[ui]); ui++; }
                up[ui] = 0;
                if (vm->call_sp > 0U && !vm->call_stk[vm->call_sp - 1U].is_deffn) {
                    BasCallFrame *fr = &vm->call_stk[vm->call_sp - 1U];
                    if (fr->shared_cnt < 16U) {
                        s_ms->memcpy(fr->shared_names[fr->shared_cnt++], up, (size_t)ui + 1U);
                    }
                } else {
                    int32_t gi = bas_var_add_global(vm, up, ui, is_str);
                    if (gi >= 0) vm->vars[gi].is_shared = true;
                }
                break;
            }
            case OP_STATIC: {
                const char *name = vm_str(vm, vm_u32(vm));
                bool is_str = vm_u8(vm) != 0U;
                char up[32]; int ui = 0;
                while (name[ui] && ui < 31) { up[ui] = s_ms->toupper(name[ui]); ui++; }
                up[ui] = 0;
                if (vm->call_sp > 0U && !vm->call_stk[vm->call_sp - 1U].is_deffn) {
                    BasCallFrame *fr = &vm->call_stk[vm->call_sp - 1U];
                    if (fr->static_cnt < 16U) {
                        s_ms->memcpy(fr->static_names[fr->static_cnt++], up, (size_t)ui + 1U);
                    }
                    (void)bas_var_add_static(vm, fr->proc_name, up, ui, is_str);
                }
                break;
            }
            case OP_ERASE: {
                const char *name = vm_str(vm, vm_u32(vm));
                int32_t ai = bas_arr_find(vm, name);
                if (ai >= 0) {
                    BasArr *ar = &vm->arrs[ai];
                    uint32_t tot = bas_arr_total(ar);
                    if (ar->fdata) s_ms->memset(ar->fdata, 0, tot * (uint32_t)sizeof(double));
                    if (ar->sdata) {
                        for (uint32_t j = 0; j < tot; j++) {
                            if (ar->sdata[j]) { s_heap->free(ar->sdata[j]); ar->sdata[j] = NULL; }
                        }
                    }
                }
                break;
            }
            case OP_CLEAR: {
                for (uint32_t i = 0; i < vm->var_cnt; i++) {
                    vm->vars[i].fval = 0.0;
                    if (vm->vars[i].sval) { s_heap->free(vm->vars[i].sval); vm->vars[i].sval = NULL; }
                    vm->vars[i].slen = 0U;
                }
                for (uint32_t i = 0; i < vm->arr_cnt; i++) {
                    uint32_t tot = bas_arr_total(&vm->arrs[i]);
                    if (vm->arrs[i].fdata) s_ms->memset(vm->arrs[i].fdata, 0, tot * (uint32_t)sizeof(double));
                    if (vm->arrs[i].sdata) {
                        for (uint32_t j = 0; j < tot; j++) {
                            if (vm->arrs[i].sdata[j]) { s_heap->free(vm->arrs[i].sdata[j]); vm->arrs[i].sdata[j] = NULL; }
                        }
                    }
                }
                break;
            }
            case OP_MID_ASSIGN: {
                const char *name = vm_str(vm, vm_u32(vm));
                uint8_t nd = vm_u8(vm), has_len = vm_u8(vm);
                BasVal repl = vm_pop(vm);
                int32_t mlen = has_len ? (int32_t)vm_pop_num(vm) : (int32_t)s_ms->strlen(repl.sval);
                int32_t st = (int32_t)vm_pop_num(vm) - 1;
                char **target_ptr = NULL;
                if (nd > 0U) {
                    int32_t iv3 = (nd >= 3U) ? (int32_t)vm_pop_num(vm) : 0;
                    int32_t iv2 = (nd >= 2U) ? (int32_t)vm_pop_num(vm) : 0;
                    int32_t iv1 = (nd >= 1U) ? (int32_t)vm_pop_num(vm) : 0;
                    int32_t ai = bas_arr_find(vm, name);
                    if (ai >= 0 && vm->arrs[ai].is_str) {
                        BasArr *ar = &vm->arrs[ai];
                        int32_t r1 = iv1 - ar->lb1, r2 = iv2 - ar->lb2, r3 = iv3 - ar->lb3;
                        if (r1 >= 0 && (uint32_t)r1 < ar->dim1 &&
                            (ar->dim2 == 0U || (r2 >= 0 && (uint32_t)r2 < ar->dim2)) &&
                            (ar->dim3 == 0U || (r3 >= 0 && (uint32_t)r3 < ar->dim3))) {
                            uint32_t s2 = ar->dim2 ? ar->dim2 : 1U, s3 = ar->dim3 ? ar->dim3 : 1U;
                            uint32_t flat = ((uint32_t)r1 * s2 + (ar->dim2 ? (uint32_t)r2 : 0U)) * s3 + (ar->dim3 ? (uint32_t)r3 : 0U);
                            target_ptr = &ar->sdata[flat];
                        }
                    }
                } else {
                    BasVar *v = bas_var_resolve(vm, name, true, NULL, NULL);
                    if (v && v->is_str) target_ptr = &v->sval;
                }
                if (target_ptr && *target_ptr && st >= 0) {
                    int32_t sl = (int32_t)s_ms->strlen(*target_ptr);
                    int32_t rl = (int32_t)s_ms->strlen(repl.sval);
                    int32_t cnt = (mlen < rl) ? mlen : rl;
                    if (cnt > 0 && st < sl) {
                        if (st + cnt > sl) cnt = sl - st;
                        s_ms->memcpy((*target_ptr) + st, repl.sval, (size_t)cnt);
                    }
                }
                break;
            }

            case OP_JMP: vm->pc = vm_u32(vm); break;
            case OP_JZ:  { uint32_t t = vm_u32(vm); if (vm_pop_num(vm) == 0.0) vm->pc = t; break; }
            case OP_JNZ: { uint32_t t = vm_u32(vm); if (vm_pop_num(vm) != 0.0) vm->pc = t; break; }
            case OP_GOSUB: {
                uint32_t t = vm_u32(vm);
                if (vm->gosub_sp >= BAS_MAX_NEST) { bas_vm_error(vm, "GOSUB stack overflow"); break; }
                vm->gosub_stk[vm->gosub_sp++] = vm->pc;
                vm->pc = t;
                break;
            }
            case OP_RETURN:
                if (vm->gosub_sp == 0U) { bas_vm_error(vm, "RETURN without GOSUB"); break; }
                vm->pc = vm->gosub_stk[--vm->gosub_sp];
                break;
            case OP_RETURN_TARGET: {
                uint32_t t = vm_u32(vm);
                if (vm->gosub_sp == 0U) { bas_vm_error(vm, "RETURN without GOSUB"); break; }
                vm->gosub_sp--;
                vm->pc = t;
                break;
            }
            case OP_ON_BRANCH: {
                bool is_sub = vm_u8(vm) != 0U;
                uint8_t cnt = vm_u8(vm);
                int32_t idx = (int32_t)vm_pop_num(vm);
                uint32_t tgt = 0U; bool jump = false;
                for (uint8_t i = 1; i <= cnt; i++) {
                    uint32_t t = vm_u32(vm);
                    if ((int32_t)i == idx) { tgt = t; jump = true; }
                }
                if (jump) {
                    if (is_sub) {
                        if (vm->gosub_sp >= BAS_MAX_NEST) { bas_vm_error(vm, "GOSUB stack overflow"); break; }
                        vm->gosub_stk[vm->gosub_sp++] = vm->pc;
                    }
                    vm->pc = tgt;
                }
                break;
            }

            case OP_FOR_INIT: {
                const char *vname = vm_str(vm, vm_u32(vm));
                uint32_t body_pc = vm_u32(vm), end_pc = vm_u32(vm);
                double step_v = vm_pop_num(vm), end_v = vm_pop_num(vm), start_v = vm_pop_num(vm);
                int32_t vfr = -1; uint32_t vidx = 0U;
                BasVar *vv = bas_var_resolve(vm, vname, false, &vfr, &vidx);
                if (!vv) break;
                vv->fval = start_v;
                if ((step_v >= 0.0 && start_v > end_v) || (step_v < 0.0 && start_v < end_v)) {
                    vm->pc = end_pc;
                } else {
                    if (vm->for_sp >= BAS_MAX_NEST) { bas_vm_error(vm, "FOR nesting overflow"); break; }
                    BasForFrame *ff = &vm->for_stk[vm->for_sp++];
                    ff->var_frame = vfr; ff->var_idx = vidx; ff->end_val = end_v; ff->step_val = step_v;
                    ff->body_pc = body_pc; ff->end_pc = end_pc;
                }
                break;
            }
            case OP_FOR_NEXT: {
                (void)vm_u32(vm);
                if (vm->for_sp == 0U) { bas_vm_error(vm, "NEXT without FOR"); break; }
                BasForFrame *ff = &vm->for_stk[vm->for_sp - 1U];
                BasVar *vv = bas_var_by_ref(vm, ff->var_frame, ff->var_idx);
                if (!vv) { vm->for_sp--; break; }
                vv->fval += ff->step_val;
                double cur = vv->fval;
                if ((ff->step_val >= 0.0 && cur <= ff->end_val + 1e-9) ||
                    (ff->step_val < 0.0  && cur >= ff->end_val - 1e-9)) {
                    vm->pc = ff->body_pc;
                } else {
                    vm->for_sp--;
                }
                break;
            }
            case OP_EXIT_FOR:
                if (vm->for_sp > 0U) vm->pc = vm->for_stk[--vm->for_sp].end_pc;
                break;

            case OP_SELECT_PUSH:
                if (vm->sel_sp < BAS_MAX_NEST) vm->sel_stk[vm->sel_sp++] = vm_pop(vm);
                else (void)vm_pop(vm);
                break;
            case OP_SELECT_POP:
                if (vm->sel_sp > 0U) vm->sel_sp--;
                break;
            case OP_CASE_EQ: {
                uint32_t tgt = vm_u32(vm);
                BasVal v = vm_pop(vm);
                if (vm->sel_sp > 0U) {
                    const BasVal *sv = &vm->sel_stk[vm->sel_sp - 1U];
                    bool m = (sv->is_str || v.is_str) ? (bas_strcmp(sv->sval, v.sval) == 0) : (sv->fval == v.fval);
                    if (m) vm->pc = tgt;
                }
                break;
            }
            case OP_CASE_RANGE: {
                uint32_t tgt = vm_u32(vm);
                BasVal hi = vm_pop(vm), lo = vm_pop(vm);
                if (vm->sel_sp > 0U) {
                    const BasVal *sv = &vm->sel_stk[vm->sel_sp - 1U];
                    bool m = sv->is_str
                           ? (bas_strcmp(sv->sval, lo.sval) >= 0 && bas_strcmp(sv->sval, hi.sval) <= 0)
                           : (sv->fval >= lo.fval && sv->fval <= hi.fval);
                    if (m) vm->pc = tgt;
                }
                break;
            }
            case OP_CASE_IS: {
                uint8_t cop = vm_u8(vm);
                uint32_t tgt = vm_u32(vm);
                BasVal v = vm_pop(vm);
                if (vm->sel_sp > 0U) {
                    const BasVal *sv = &vm->sel_stk[vm->sel_sp - 1U];
                    int cmp = (sv->is_str || v.is_str) ? bas_strcmp(sv->sval, v.sval)
                            : ((sv->fval < v.fval) ? -1 : ((sv->fval > v.fval) ? 1 : 0));
                    bool m = (cop == 0U) ? (cmp == 0) : (cop == 1U) ? (cmp != 0)
                           : (cop == 2U) ? (cmp < 0)  : (cop == 3U) ? (cmp <= 0)
                           : (cop == 4U) ? (cmp > 0)  : (cmp >= 0);
                    if (m) vm->pc = tgt;
                }
                break;
            }

            case OP_CALL_PROC: {
                uint16_t pidx = vm_u16(vm);
                uint8_t  argc = vm_u8(vm);
                bool     is_func = (vm_u8(vm) & 1U) != 0U;
                uint8_t  brk[BAS_MAX_PARAMS]; uint32_t bro[BAS_MAX_PARAMS];
                for (uint8_t i = 0; i < argc; i++) {
                    uint8_t bk = vm_u8(vm); uint32_t bo = vm_u32(vm);
                    if (i < BAS_MAX_PARAMS) { brk[i] = bk; bro[i] = bo; }
                }
                if (pidx >= prog->proc_cnt || vm->call_sp >= BAS_MAX_NEST) {
                    bas_vm_error(vm, "call stack overflow"); break;
                }
                BasVal *args = (BasVal *)s_heap->zalloc(BAS_MAX_PARAMS * (uint32_t)sizeof(BasVal), s_owner_tid);
                if (!args) { bas_vm_error(vm, "out of memory"); break; }
                for (int i = (int)argc - 1; i >= 0; i--) { if (i < (int)BAS_MAX_PARAMS) args[i] = vm_pop(vm); else (void)vm_pop(vm); }

                const BasProcMeta *pm = &prog->procs[pidx];

                /* Resolve BYREF caller targets BEFORE pushing the new call frame */
                int32_t  ref_fr[BAS_MAX_PARAMS];
                uint32_t ref_vi[BAS_MAX_PARAMS];
                bool     has_ref[BAS_MAX_PARAMS];
                s_ms->memset(has_ref, 0, sizeof(has_ref));
                if (!pm->is_deffn) {
                    for (uint8_t i = 0; i < pm->param_cnt && i < argc && i < BAS_MAX_PARAMS; i++) {
                        if (brk[i] == 1U && !pm->param_byval[i]) {
                            int32_t rf = -1; uint32_t ri = 0U;
                            if (bas_var_resolve(vm, vm_str(vm, bro[i]), pm->param_is_str[i] != 0U, &rf, &ri)) {
                                has_ref[i] = true; ref_fr[i] = rf; ref_vi[i] = ri;
                            }
                        }
                    }
                }

                BasCallFrame *fr = &vm->call_stk[vm->call_sp++];
                s_ms->memset(fr, 0, sizeof(*fr));
                fr->ret_pc       = vm->pc;
                fr->saved_for_sp = vm->for_sp;
                fr->saved_sel_sp = vm->sel_sp;
                fr->is_func      = is_func;
                fr->is_deffn     = pm->is_deffn;
                fr->all_static   = pm->is_static;
                {
                    int pni = 0;
                    while (pm->name[pni] && pni < 31) { fr->proc_name[pni] = pm->name[pni]; pni++; }
                    fr->proc_name[pni] = 0;
                }

                if (pm->is_deffn) {
                    /* DEF FN shares module globals, saving/restoring only its return var & params */
                    if (is_func) {
                        int32_t fvi = bas_var_add_global(vm, pm->name, (int)s_ms->strlen(pm->name), pm->is_str);
                        if (fvi >= 0) {
                            fr->func_var_idx = (uint32_t)fvi;
                            BasVar *fv = &vm->vars[fvi];
                            BasSavedParam *sp = &fr->saved[fr->saved_cnt++];
                            sp->var_idx = (uint32_t)fvi; sp->is_str = fv->is_str;
                            sp->old_fval = fv->fval; sp->old_sval = fv->sval; sp->old_slen = fv->slen;
                            fv->fval = 0.0; fv->sval = NULL; fv->slen = 0U;
                        }
                    }
                    for (uint8_t i = 0; i < pm->param_cnt && i < BAS_MAX_PARAMS; i++) {
                        const char *pname = vm_str(vm, pm->param_name_off[i]);
                        char up[32]; int ui = 0;
                        while (pname[ui] && ui < 31) { up[ui] = s_ms->toupper(pname[ui]); ui++; }
                        up[ui] = 0;
                        int32_t pvi = bas_var_add_global(vm, up, ui, pm->param_is_str[i] != 0U);
                        if (pvi < 0) continue;
                        BasVar *pv = &vm->vars[pvi];
                        BasSavedParam *sp = &fr->saved[fr->saved_cnt++];
                        sp->var_idx = (uint32_t)pvi; sp->is_str = pv->is_str;
                        sp->old_fval = pv->fval; sp->old_sval = pv->sval; sp->old_slen = pv->slen;
                        pv->sval = NULL; pv->slen = 0U;
                        if (i < argc) {
                            if (pv->is_str) { pv->sval = bas_strdup_n(args[i].sval, args[i].slen); pv->slen = pv->sval ? (uint32_t)args[i].slen : 0U; }
                            else pv->fval = args[i].fval;
                        } else pv->fval = 0.0;
                    }
                } else {
                    /* SUB / FUNCTION: isolated local scope in fr->locals */
                    if (is_func) {
                        int32_t fvi = bas_var_add_local(vm, fr, pm->name, (int)s_ms->strlen(pm->name), pm->is_str);
                        if (fvi >= 0) fr->func_var_idx = (uint32_t)fvi;
                    }
                    for (uint8_t i = 0; i < pm->param_cnt && i < BAS_MAX_PARAMS; i++) {
                        const char *pname = vm_str(vm, pm->param_name_off[i]);
                        char up[32]; int ui = 0;
                        while (pname[ui] && ui < 31) { up[ui] = s_ms->toupper(pname[ui]); ui++; }
                        up[ui] = 0;
                        if (i < argc && brk[i] == 2U) {
                            /* Array parameter passed by alias (e.g. CALL Sort(arr())) */
                            if (fr->arr_alias_cnt < 8U) {
                                const char *tname = vm_str(vm, bro[i]);
                                int ti = 0;
                                while (tname[ti] && ti < 31) { fr->arr_alias_target[fr->arr_alias_cnt][ti] = s_ms->toupper(tname[ti]); ti++; }
                                fr->arr_alias_target[fr->arr_alias_cnt][ti] = 0;
                                s_ms->memcpy(fr->arr_alias_param[fr->arr_alias_cnt], up, (size_t)ui + 1U);
                                fr->arr_alias_cnt++;
                            }
                            continue;
                        }
                        int32_t pvi = bas_var_add_local(vm, fr, up, ui, pm->param_is_str[i] != 0U);
                        if (pvi < 0) continue;
                        BasVar *pv = &fr->locals[pvi];
                        if (i < argc) {
                            if (pv->is_str) { pv->sval = bas_strdup_n(args[i].sval, args[i].slen); pv->slen = pv->sval ? (uint32_t)args[i].slen : 0U; }
                            else pv->fval = args[i].fval;
                        } else pv->fval = 0.0;
                        if (has_ref[i]) {
                            BasSavedParam *sp = &fr->saved[fr->saved_cnt++];
                            sp->var_idx     = (uint32_t)pvi;
                            sp->is_str      = pv->is_str;
                            sp->is_byref    = true;
                            sp->ref_frame   = ref_fr[i];
                            sp->ref_var_idx = ref_vi[i];
                        }
                    }
                }
                s_heap->free(args);
                vm->pc = pm->entry_pc;
                break;
            }
            case OP_PROC_RET: {
                (void)vm_u8(vm);
                if (vm->call_sp == 0U) { vm->halted = true; break; }
                int32_t ret_frame = (int32_t)(--vm->call_sp);
                BasCallFrame *fr = &vm->call_stk[ret_frame];
                /* Unwind any FOR / SELECT blocks left open by EXIT SUB / EXIT FUNCTION */
                if (vm->for_sp > fr->saved_for_sp) vm->for_sp = fr->saved_for_sp;
                if (vm->sel_sp > fr->saved_sel_sp) vm->sel_sp = fr->saved_sel_sp;
                BasVal retv; s_ms->memset(&retv, 0, sizeof(retv));
                if (fr->is_deffn) {
                    if (fr->is_func && fr->func_var_idx < vm->var_cnt) {
                        const BasVar *fv = &vm->vars[fr->func_var_idx];
                        retv.is_str = fv->is_str;
                        if (fv->is_str && fv->sval) {
                            uint32_t sl = fv->slen; if (sl >= BAS_MAX_STR_LEN) sl = BAS_MAX_STR_LEN - 1U;
                            if (sl > 0U) s_ms->memcpy(retv.sval, fv->sval, sl);
                            retv.sval[sl] = 0; retv.slen = (uint16_t)sl;
                        } else retv.fval = fv->fval;
                    }
                    for (int i = (int)fr->saved_cnt - 1; i >= 0; i--) {
                        BasSavedParam *sp = &fr->saved[i];
                        BasVar *pv = &vm->vars[sp->var_idx];
                        if (pv->sval) s_heap->free(pv->sval);
                        pv->fval = sp->old_fval;
                        pv->sval = sp->old_sval;
                        pv->slen = sp->old_slen;
                        sp->old_sval = NULL;
                    }
                } else {
                    if (fr->is_func && fr->func_var_idx < fr->local_cnt) {
                        const BasVar *fv = &fr->locals[fr->func_var_idx];
                        retv.is_str = fv->is_str;
                        if (fv->is_str && fv->sval) {
                            uint32_t sl = fv->slen; if (sl >= BAS_MAX_STR_LEN) sl = BAS_MAX_STR_LEN - 1U;
                            if (sl > 0U) s_ms->memcpy(retv.sval, fv->sval, sl);
                            retv.sval[sl] = 0; retv.slen = (uint16_t)sl;
                        } else retv.fval = fv->fval;
                    }
                    /* Write back BYREF params to caller's variable (global or caller frame local) */
                    for (uint32_t i = 0; i < fr->saved_cnt; i++) {
                        BasSavedParam *sp = &fr->saved[i];
                        if (sp->is_byref && sp->var_idx < fr->local_cnt) {
                            BasVar *pv = &fr->locals[sp->var_idx];
                            BasVar *rv = bas_var_by_ref(vm, sp->ref_frame, sp->ref_var_idx);
                            if (rv) {
                                if (rv->is_str) {
                                    if (rv->sval) s_heap->free(rv->sval);
                                    rv->sval = pv->sval;
                                    rv->slen = pv->slen;
                                    pv->sval = NULL;
                                    pv->slen = 0U;
                                } else {
                                    rv->fval = pv->fval;
                                }
                            }
                        }
                    }
                    bas_arr_free_frame(vm, ret_frame);
                    bas_frame_free_locals(fr);
                }
                vm->pc = fr->ret_pc;
                if (fr->is_func) vm_push_val(vm, &retv);
                break;
            }

            case OP_ON_ERROR: vm->err_handler = vm_i32(vm); break;
            case OP_RESUME: {
                uint8_t mode = vm_u8(vm);
                uint32_t tgt = vm_u32(vm);
                vm->in_err_handler = false;
                vm->last_err = 0;
                if (mode == 0U)      vm->pc = vm->err_stmt_pc;
                else if (mode == 1U) vm->pc = vm->err_next_pc;
                else                 vm->pc = tgt;
                break;
            }
            case OP_ERROR_RAISE: {
                int32_t code = (int32_t)vm_pop_num(vm);
                bas_vm_error_code(vm, code, "user ERROR");
                break;
            }

            case OP_BUILTIN: {
                uint8_t fn_id = vm_u8(vm), argc = vm_u8(vm);
                vm_exec_builtin(vm, fn_id, argc);
                break;
            }
            case OP_CMD: {
                uint8_t cmd_id = vm_u8(vm), sub = vm_u8(vm);
                vm_exec_cmd(vm, cmd_id, sub);
                break;
            }
        }
    }
}

static bool bas_check_source_ex(const char *src, uint32_t src_len,
                                BasMemEstimate *est_out, char err_out[80]) {
    if (err_out) err_out[0] = 0;
    BasProg prog;
    s_ms->memset(&prog, 0, sizeof(prog));
    bool ok = bas_compile_source(src, src_len, false, &prog, err_out);
    if (ok && est_out) bas_estimate_mem(&prog, est_out);
    bas_prog_free(&prog);
    return ok;
}

static bool bas_check_source(const char *src, uint32_t src_len, char err_out[80]) {
    return bas_check_source_ex(src, src_len, NULL, err_out);
}

static bool bas_run_source(const char *src, uint32_t src_len, const char *file_path,
                           bool opt_mode, char err_out[80]) {
    if (err_out) err_out[0] = 0;
    BasProg prog;
    s_ms->memset(&prog, 0, sizeof(prog));

    bas_show_progress("BASIC: Preparing source...", 1U, 4U);
    uint32_t hash = bas_fnv1a((const uint8_t *)src, src_len);
    bool loaded = false;
    if (opt_mode && file_path && file_path[0]) {
        bas_show_progress("BASIC: Checking .BSC cache...", 2U, 4U);
        loaded = bas_bsc_try_load(file_path, src_len, hash, &prog);
        if (loaded) bas_show_progress("BASIC: Loaded .BSC bytecode!", 4U, 4U);
    }
    if (!loaded) {
        bas_show_progress("BASIC: Compiling bytecode...", 2U, 4U);
        char cerr[80]; cerr[0] = 0;
        if (!bas_compile_source(src, src_len, opt_mode, &prog, cerr)) {
            bas_show_progress(NULL, 0U, 0U);
            if (err_out) s_ms->memcpy(err_out, cerr, 80);
            if (cerr[0] && s_vga && s_vga->shell_puts) {
                s_vga->shell_puts("\n");
                s_vga->shell_puts(cerr);
                s_vga->shell_puts("\n");
            }
            return false;
        }
        if (opt_mode && file_path && file_path[0]) {
            bas_show_progress("BASIC: Saving .BSC bytecode...", 3U, 4U);
            bas_bsc_save(file_path, &prog);
        }
        bas_show_progress("BASIC: Ready", 4U, 4U);
    }

    /* Pre-flight memory estimation & OS free-RAM check before reserving Arena */
    BasMemEstimate est;
    bas_estimate_mem(&prog, &est);
    s_last_mem_est = est;
    uint32_t avail_bytes = 0U;
    if (!bas_arena_can_reserve(est.total_est_bytes, &avail_bytes)) {
        bas_show_progress(NULL, 0U, 0U);
        char merr[80]; int mp = 0; merr[0] = 0;
        s_ms->sb_append(merr, &mp, 80, "BASIC: insufficient memory (need ");
        s_ms->sb_u32(merr, &mp, 80, (est.total_est_bytes + 1023U) / 1024U);
        s_ms->sb_append(merr, &mp, 80, " KB, avail ");
        s_ms->sb_u32(merr, &mp, 80, avail_bytes / 1024U);
        s_ms->sb_append(merr, &mp, 80, " KB)");
        if (err_out) s_ms->memcpy(err_out, merr, 80);
        if (s_vga && s_vga->shell_puts) {
            s_vga->shell_puts("\n");
            s_vga->shell_puts(merr);
            s_vga->shell_puts("\n");
        }
        bas_prog_free(&prog);
        return false;
    }

    BasVm *vm = (BasVm *)s_heap->zalloc((uint32_t)sizeof(BasVm), s_owner_tid);
    if (!vm) {
        bas_show_progress(NULL, 0U, 0U);
        if (err_out) s_ms->memcpy(err_out, "BASIC: out of memory (VM)", 26);
        bas_prog_free(&prog);
        return false;
    }
    if (!bas_vm_init(vm, &prog, est.arena_reserve_bytes)) {
        bas_show_progress(NULL, 0U, 0U);
        if (err_out) s_ms->memcpy(err_out, vm->err_msg, 80);
        bas_vm_free(vm); s_heap->free(vm); bas_prog_free(&prog);
        return false;
    }
    bas_show_progress(NULL, 0U, 0U);

    bas_vm_exec(vm);

    if (vm->gfx_active) bas_gfx_leave(vm);

    bool ok = !vm->had_error;
    if (vm->had_error) {
        if (err_out) s_ms->memcpy(err_out, vm->err_msg, 80);
        s_vga->shell_puts("\n");
        s_vga->shell_puts(vm->err_msg);
        s_vga->shell_puts("\n");
    } else if (vm->aborted) {
        s_vga->shell_puts("\n[Break: Ctrl+Alt+Del]\n");
    }

    bas_vm_free(vm);
    s_heap->free(vm);
    bas_prog_free(&prog);
    return ok;
}
