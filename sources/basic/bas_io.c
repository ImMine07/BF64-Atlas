/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: Dynamic RAM, DOS VRAM, C64 MMIO & File I/O
 *   - DEF SEG = &HA000 -> VGA Mode 13h 320x200 VRAM (via vga256.pak)
 *   - DEF SEG = &HB800 -> VGA 80x25 Text VRAM (via vga.pak)
 *   - DEF SEG = 0      -> 64 KB default virtual RAM + C64 MMIO ($0400/$D800)
 *                         + automatic 64 KB heap growth on higher addresses
 * ========================================================================= */

/* C64 16-color palette mapped to standard VGA 4-bit color indices */
static const uint8_t k_c64_to_vga[16] = {
    0x00, 0x0F, 0x04, 0x0B, 0x05, 0x02, 0x01, 0x0E,
    0x06, 0x06, 0x0C, 0x08, 0x07, 0x0A, 0x09, 0x07
};

static bool bas_vmem_ensure(BasVm *vm, uint32_t addr) {
    if (addr < vm->vmem_size) return true;
    if (addr >= (16U * 1024U * 1024U)) {
        bas_vm_error(vm, "virtual RAM address out of range");
        return false;
    }
    uint32_t nsize = (addr + BAS_VMEM_SIZE) & ~(BAS_VMEM_SIZE - 1U);
    uint8_t *nb = (uint8_t *)bas_arena_realloc(vm, vm->vmem, nsize);
    if (!nb) {
        bas_vm_error(vm, "out of memory");
        return false;
    }
    s_ms->memset(nb + vm->vmem_size, 0, nsize - vm->vmem_size);
    vm->vmem = nb;
    vm->vmem_size = nsize;
    return true;
}

static uint8_t bas_peek(BasVm *vm, uint32_t addr) {
    /* DOS VGA VRAM direct read (DEF SEG = &HA000 -> vga12.pak or vga256.pak) */
    if (vm->def_seg == 0xA000U) {
        if (vm->gfx_active && vm->gfx_is_vga12 && s_v12 && s_v12->getpx &&
            addr < (uint32_t)(VGA12_W * VGA12_H)) {
            return s_v12->getpx((int)(addr % (uint32_t)VGA12_W), (int)(addr / (uint32_t)VGA12_W));
        }
        if (addr < BAS_GFX_BYTES) {
            if (vm->gfx_active && !vm->gfx_is_vga12 && s_gfx) {
                return s_gfx->getpx((int)(addr % BAS_GFX_W), (int)(addr / BAS_GFX_W));
            }
            return 0U;
        }
    }
    /* DOS 80x25 Text VRAM shadow read (DEF SEG = &HB800) */
    uint32_t a = vm->def_seg ? (vm->def_seg * 16U + addr) : addr;
    if (vm->def_seg == 0U) {
        /* C64 BASIC v2 MMIO compatibility */
        if (a == 0x00A2U) {
            uint32_t t = s_host->get_ticks ? s_host->get_ticks() : 0U;
            return (uint8_t)(t & 0xFFU);
        }
        if (a == 0x00C6U) {
            uint16_t k = 0;
            if (bas_next_key_nonblock(vm, &k)) {
                vm->last_key_ascii = (uint8_t)(k & 0xFFU);
                return 1U;
            }
            return vm->last_key_ascii ? 1U : 0U;
        }
        if (a == 0x00CBU) {
            uint8_t k = vm->last_key_ascii;
            vm->last_key_ascii = 0U;
            return k;
        }
    }
    if (!bas_vmem_ensure(vm, a)) return 0U;
    return vm->vmem[a];
}

static void bas_poke(BasVm *vm, uint32_t addr, uint8_t val) {
    /* DOS VGA VRAM direct write (DEF SEG = &HA000 -> vga12.pak or vga256.pak) */
    if (vm->def_seg == 0xA000U) {
        if (vm->gfx_active && vm->gfx_is_vga12 && s_v12 && s_v12->putpx &&
            addr < (uint32_t)(VGA12_W * VGA12_H)) {
            s_v12->putpx((int)(addr % (uint32_t)VGA12_W), (int)(addr / (uint32_t)VGA12_W), val & 0x0FU);
            return;
        }
        if (addr < BAS_GFX_BYTES) {
            if (vm->gfx_active && !vm->gfx_is_vga12 && s_gfx) {
                s_gfx->putpx((int)(addr % BAS_GFX_W), (int)(addr / BAS_GFX_W), val);
            }
            return;
        }
    }
    /* DOS 80x25 Text VRAM direct write (DEF SEG = &HB800) */
    if (vm->def_seg == 0xB800U && addr < 4000U) {
        uint32_t a = 0xB8000U + addr;
        if (!bas_vmem_ensure(vm, a | 1U)) return;
        vm->vmem[a] = val;
        uint32_t cell = addr / 2U;
        int row = (int)(cell / 80U);
        int col = (int)(cell % 80U);
        uint8_t chv  = vm->vmem[0xB8000U + cell * 2U];
        uint8_t attr = vm->vmem[0xB8000U + cell * 2U + 1U];
        if (attr == 0U) attr = 0x07U;
        char s[2] = { (chv >= 32 && chv <= 126) ? (char)chv : ' ', 0 };
        s_vga->print_at(row, col, s, attr);
        return;
    }

    uint32_t a = vm->def_seg ? (vm->def_seg * 16U + addr) : addr;
    if (!bas_vmem_ensure(vm, a)) return;
    vm->vmem[a] = val;

    /* C64 BASIC v2 MMIO compatibility (DEF SEG = 0) */
    if (vm->def_seg == 0U) {
        if (a >= 0x0400U && a < 0x0400U + 1000U) {
            uint16_t off = (uint16_t)(a - 0x0400U);
            int row = (int)(off / 40U), col = (int)(off % 40U);
            char ch = (val >= 32 && val <= 126) ? (char)val : (val == 0 ? ' ' : (char)(val < 32 ? val + 64 : '?'));
            uint8_t fg = k_c64_to_vga[vm->vmem[0xD800U + off] & 0x0FU];
            uint8_t bg = k_c64_to_vga[vm->vmem[0xD021U] & 0x0FU];
            char s[2] = { ch, 0 };
            s_vga->print_at(row, col, s, (uint8_t)(((bg & 0x07U) << 4) | (fg & 0x0FU)));
        } else if (a >= 0xD800U && a < 0xD800U + 1000U) {
            uint16_t off = (uint16_t)(a - 0xD800U);
            int row = (int)(off / 40U), col = (int)(off % 40U);
            uint8_t chv = vm->vmem[0x0400U + off];
            char ch = (chv >= 32 && chv <= 126) ? (char)chv : ' ';
            uint8_t fg = k_c64_to_vga[val & 0x0FU];
            uint8_t bg = k_c64_to_vga[vm->vmem[0xD021U] & 0x0FU];
            char s[2] = { ch, 0 };
            s_vga->print_at(row, col, s, (uint8_t)(((bg & 0x07U) << 4) | (fg & 0x0FU)));
        } else if (a == 0xD021U || a == 0xD020U) {
            vm->bg_color = k_c64_to_vga[val & 0x0FU] & 0x07U;
        }
    }
}

/* --- File I/O Helpers --- */

static void bas_file_close(BasVm *vm, uint32_t slot) {
    if (slot >= BAS_MAX_FILES) return;
    BasFile *f = &vm->files[slot];
    if (f->mode == 0) return;
    if ((f->mode == 2 || f->mode == 3 || ((f->mode == 4 || f->mode == 5) && f->dirty)) &&
        s_host->fs_write_raw_file) {
        (void)s_host->fs_write_raw_file(f->path, (const uint8_t *)(f->buf ? f->buf : ""), f->len);
    }
    if (f->buf) { s_heap->free(f->buf); f->buf = NULL; }
    f->mode = 0; f->dirty = false; f->rec_len = 0; f->len = 0; f->cap = 0; f->pos = 0; f->path[0] = 0;
}

static void bas_file_append(BasFile *f, const char *data, uint32_t n) {
    if (!f || n == 0U) return;
    if (f->len + n + 1U > f->cap) {
        uint32_t ncap = f->cap ? (f->cap * 2U) : 256U;
        while (ncap < f->len + n + 1U) ncap *= 2U;
        char *nb = (char *)s_heap->realloc(f->buf, ncap, s_owner_tid);
        if (!nb) return;
        f->buf = nb; f->cap = ncap;
    }
    s_ms->memcpy(f->buf + f->len, data, n);
    f->len += n;
    f->buf[f->len] = 0;
}

/* --- Text / Graphics Output & PRINT USING --- */

static void bas_print_str(BasVm *vm, const char *s) {
    if (!s) return;
    if (vm->gfx_active) {
        uint8_t col = (vm->fg_color != 0U) ? vm->fg_color : 15U;
        int max_cols = vm->gfx_is_vga12 ? 80 : 40;
        int max_rows = vm->gfx_is_vga12 ? 30 : 25;
        int cell_h   = vm->gfx_is_vga12 ? 16 : 8;
        for (size_t i = 0; s[i]; i++) {
            if (s[i] == '\n') {
                vm->cur_row++; vm->cur_col = 0;
                if (vm->cur_row >= max_rows) vm->cur_row = 0;
            } else if (s[i] == '\r') {
                vm->cur_col = 0;
            } else if (s[i] == '\b') {
                if (vm->cur_col > 0) vm->cur_col--;
                else if (vm->cur_row > 0) { vm->cur_row--; vm->cur_col = max_cols - 1; }
            } else {
                if (vm->cur_row >= 0 && vm->cur_row < max_rows && vm->cur_col >= 0 && vm->cur_col < max_cols) {
                    int gx = vm->cur_col * 8, gy = vm->cur_row * cell_h;
                    char ch[2] = { s[i], 0 };
                    if (vm->gfx_is_vga12 && s_v12) {
                        if (s_v12->fill_rect) s_v12->fill_rect(gx, gy, 8, 16, vm->bg_color & 0x0FU);
                        if (s_v12->draw_text) s_v12->draw_text(gx, gy, ch, col & 0x0FU);
                    } else if (s_gfx) {
                        if (s_gfx->box) s_gfx->box(gx, gy, gx + 7, gy + 7, vm->bg_color, true);
                        if (s_gfx->draw_text) s_gfx->draw_text(gx, gy, ch, col);
                    }
                }
                vm->cur_col++;
                if (vm->cur_col >= max_cols) {
                    vm->cur_col = 0; vm->cur_row++;
                    if (vm->cur_row >= max_rows) vm->cur_row = 0;
                }
            }
        }
        if (vm->gfx_is_vga12 && !vm->gfx_double_buf && s_v12 && s_v12->flip) s_v12->flip();
        return;
    }
    if (vm->use_cursor_pos) {
        uint8_t attr = (uint8_t)(((vm->bg_color & 0x07U) << 4) | (vm->fg_color & 0x0FU));
        for (size_t i = 0; s[i]; i++) {
            if (s[i] == '\n') {
                vm->cur_row++; vm->cur_col = 0;
                if (vm->cur_row >= 25) vm->cur_row = 24;
            } else if (s[i] == '\r') {
                vm->cur_col = 0;
            } else if (s[i] == '\b') {
                if (vm->cur_col > 0) vm->cur_col--;
                else if (vm->cur_row > 0) { vm->cur_row--; vm->cur_col = 79; }
            } else {
                if (vm->cur_row >= 0 && vm->cur_row < 25 && vm->cur_col >= 0 && vm->cur_col < 80) {
                    char ch[2] = { s[i], 0 };
                    s_vga->print_at(vm->cur_row, vm->cur_col, ch, attr);
                }
                vm->cur_col++;
                if (vm->cur_col >= 80) {
                    vm->cur_col = 0; vm->cur_row++;
                    if (vm->cur_row >= 25) vm->cur_row = 24;
                }
            }
        }
        if (s_vga->cursor_set) s_vga->cursor_set(vm->cur_row, vm->cur_col);
    } else {
        for (size_t i = 0; s[i]; i++) {
            if ((uint8_t)s[i] == 147U) {
                s_host->vga_init_shell();
                vm->cur_row = 0; vm->cur_col = 0;
            } else if (s[i] == '\b') {
                s_vga->shell_puts("\b");
                if (vm->cur_col > 0) vm->cur_col--;
                else if (vm->cur_row > 0) { vm->cur_row--; vm->cur_col = 79; }
            } else if (s[i] == '\r') {
                s_vga->shell_puts("\r");
                vm->cur_col = 0;
            } else {
                char ch[2] = { s[i], 0 };
                s_vga->shell_puts(ch);
                if (s[i] == '\n') {
                    vm->cur_col = 0;
                    if (vm->cur_row < 24) vm->cur_row++;
                } else {
                    vm->cur_col++;
                    if (vm->cur_col >= 80) {
                        vm->cur_col = 0;
                        if (vm->cur_row < 24) vm->cur_row++;
                    }
                }
            }
        }
    }
}

static void bas_emit_out(BasVm *vm, int fslot, const char *s) {
    if (fslot >= 0 && fslot < (int)BAS_MAX_FILES &&
        (vm->files[fslot].mode == 2 || vm->files[fslot].mode == 3)) {
        bas_file_append(&vm->files[fslot], s, (uint32_t)s_ms->strlen(s));
    } else {
        bas_print_str(vm, s);
    }
}

static void bas_print_using_vals(BasVm *vm, int fslot, const char *fmt,
                                 const BasVal *vals, uint32_t argc, bool newline) {
    if (!fmt || !fmt[0]) return;
    const char *fp = fmt;
    for (uint32_t vi = 0; vi < argc; vi++) {
        const BasVal *v = &vals[vi];
        bool used = false;
        while (!used) {
            if (!*fp) fp = fmt;
            if (*fp == '_' && fp[1]) {
                char lit[2] = { fp[1], 0 }; bas_emit_out(vm, fslot, lit); fp += 2;
            } else if (*fp == '!') {
                char out[2] = { v->sval[0] ? v->sval[0] : ' ', 0 };
                bas_emit_out(vm, fslot, out); fp++; used = true;
            } else if (*fp == '&') {
                bas_emit_out(vm, fslot, v->sval); fp++; used = true;
            } else if (*fp == '\\') {
                const char *q = fp + 1;
                while (*q && *q != '\\') q++;
                int w = (int)(q - fp) + (*q == '\\' ? 1 : 0);
                if (w > 120) w = 120;
                char out[128];
                int sl = (int)s_ms->strlen(v->sval);
                for (int i = 0; i < w; i++) out[i] = (i < sl) ? v->sval[i] : ' ';
                out[w] = 0;
                bas_emit_out(vm, fslot, out);
                fp = (*q == '\\') ? (q + 1) : q;
                used = true;
            } else if (*fp == '#' || (*fp == '+' && (fp[1] == '#' || fp[1] == '.')) ||
                       (*fp == '$' && fp[1] == '$') || (*fp == '.' && fp[1] == '#')) {
                bool show_plus = false, show_dollar = false, use_comma = false;
                if (*fp == '+') { show_plus = true; fp++; }
                if (*fp == '$' && fp[1] == '$') { show_dollar = true; fp += 2; }
                int int_w = 0, frac_w = 0;
                bool has_dot = false;
                while (*fp == '#' || *fp == ',') { if (*fp == ',') use_comma = true; int_w++; fp++; }
                if (*fp == '.') { has_dot = true; fp++; while (*fp == '#') { frac_w++; fp++; } }
                if (int_w == 0 && !has_dot) int_w = 1;
                double val = v->fval;
                bool neg = (val < 0.0);
                if (neg) val = -val;
                double scale = 1.0;
                for (int k = 0; k < frac_w; k++) scale *= 10.0;
                uint32_t rounded = (uint32_t)(val * scale + 0.5);
                uint32_t scale_u = (uint32_t)scale;
                uint32_t whole = (scale_u > 0U) ? (rounded / scale_u) : rounded;
                uint32_t frac  = (scale_u > 0U) ? (rounded % scale_u) : 0U;

                char wbuf[32]; s_ms->u32_to_str(whole, wbuf);
                int wl = (int)s_ms->strlen(wbuf);
                char num[64]; int np = 0;
                if (neg) num[np++] = '-'; else if (show_plus) num[np++] = '+';
                if (show_dollar) num[np++] = '$';
                for (int i = 0; i < wl && np < 48; i++) {
                    if (use_comma && i > 0 && ((wl - i) % 3) == 0) num[np++] = ',';
                    num[np++] = wbuf[i];
                }
                int pad = int_w + (show_plus ? 1 : 0) + (show_dollar ? 1 : 0) - np;
                if (pad < 0) pad = 0;
                char out[80]; int op = 0;
                for (int i = 0; i < pad && op < 70; i++) out[op++] = ' ';
                for (int i = 0; i < np && op < 70; i++) out[op++] = num[i];
                if (has_dot && op < 72) {
                    out[op++] = '.';
                    char fbuf[16];
                    for (int k = frac_w - 1; k >= 0; k--) { fbuf[k] = (char)('0' + (frac % 10U)); frac /= 10U; }
                    for (int k = 0; k < frac_w && op < 78; k++) out[op++] = fbuf[k];
                }
                out[op] = 0;
                bas_emit_out(vm, fslot, out);
                used = true;
            } else {
                char lit[2] = { *fp++, 0 }; bas_emit_out(vm, fslot, lit);
                if (!*fp) break;
            }
        }
    }
    while (*fp && *fp != '#' && *fp != '!' && *fp != '&' && *fp != '\\') {
        if (*fp == '_' && fp[1]) { char lit[2] = { fp[1], 0 }; bas_emit_out(vm, fslot, lit); fp += 2; }
        else { char lit[2] = { *fp++, 0 }; bas_emit_out(vm, fslot, lit); }
    }
    if (newline) bas_emit_out(vm, fslot, "\n");
}
