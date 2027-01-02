/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: Full-Screen TUI IDE & SYS1 Entry Point
 * ========================================================================= */

static void bas_show_progress(const char *label, uint32_t cur, uint32_t tot) {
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
    s_ms->sb_char(line, &p, 81, ' ');
    s_ms->sb_append(line, &p, 81, label);
    while (p < 44) s_ms->sb_char(line, &p, 81, ' ');
    s_ms->sb_char(line, &p, 81, '[');
    for (uint32_t i = 0; i < 24U; i++) s_ms->sb_char(line, &p, 81, (i < fill) ? '#' : '-');
    s_ms->sb_append(line, &p, 81, "] ");
    s_ms->sb_u32(line, &p, 81, pct);
    s_ms->sb_char(line, &p, 81, '%');
    bas_pad_to_80(line, p);
    s_vga->print_at(24, 0, line, 0x30);
}

typedef struct {
    char    **lines;
    uint32_t *line_caps;
    uint32_t  line_cnt;
    uint32_t  line_cap;
    int       cur_r;
    int       cur_c;
    int       top_r;
    int       left_c;
    bool      dirty;
    char      path[96];
} BasEditor;

static bool bed_ensure_cap(BasEditor *ed, uint32_t need) {
    if (need <= ed->line_cap) return true;
    uint32_t ncap = ed->line_cap ? ed->line_cap * 2U : 32U;
    while (ncap < need) ncap *= 2U;
    char **nl = (char **)s_heap->realloc(ed->lines, ncap * (uint32_t)sizeof(char *), s_owner_tid);
    if (!nl) return false;
    ed->lines = nl;
    uint32_t *nc = (uint32_t *)s_heap->realloc(ed->line_caps, ncap * (uint32_t)sizeof(uint32_t), s_owner_tid);
    if (!nc) return false;
    ed->line_caps = nc;
    ed->line_cap = ncap;
    return true;
}

static char *bed_alloc_line(const char *s, size_t len, uint32_t *out_cap) {
    uint32_t cap = (uint32_t)(len + 1U);
    if (cap < 64U) cap = 64U;
    char *p = (char *)s_heap->alloc(cap, s_owner_tid);
    if (!p) return NULL;
    if (len > 0U && s) {
        for (size_t i = 0; i < len; i++) {
            p[i] = (s[i] == '\0') ? ' ' : s[i];
        }
    }
    p[len] = 0;
    if (out_cap) *out_cap = cap;
    return p;
}

static bool bed_ensure_line_cap(BasEditor *ed, uint32_t row, uint32_t need) {
    if (row >= ed->line_cnt) return false;
    if (need <= ed->line_caps[row]) return true;
    uint32_t ncap = ed->line_caps[row] ? ed->line_caps[row] * 2U : 64U;
    while (ncap < need) ncap *= 2U;
    char *np = (char *)s_heap->realloc(ed->lines[row], ncap, s_owner_tid);
    if (!np) return false;
    ed->lines[row] = np;
    ed->line_caps[row] = ncap;
    return true;
}

static void bed_clear(BasEditor *ed) {
    for (uint32_t i = 0; i < ed->line_cnt; i++) if (ed->lines[i]) s_heap->free(ed->lines[i]);
    ed->line_cnt = 0; ed->cur_r = 0; ed->cur_c = 0; ed->top_r = 0; ed->left_c = 0; ed->dirty = false;
    if (bed_ensure_cap(ed, 1U)) {
        uint32_t cap = 0U;
        ed->lines[0] = bed_alloc_line("", 0, &cap);
        if (ed->lines[0]) { ed->line_caps[0] = cap; ed->line_cnt = 1U; }
    }
}

static void bed_free(BasEditor *ed) {
    for (uint32_t i = 0; i < ed->line_cnt; i++) if (ed->lines[i]) s_heap->free(ed->lines[i]);
    if (ed->lines) { s_heap->free(ed->lines); ed->lines = NULL; }
    if (ed->line_caps) { s_heap->free(ed->line_caps); ed->line_caps = NULL; }
    ed->line_cnt = 0; ed->line_cap = 0;
}

static bool bed_load_file(BasEditor *ed, const char *path) {
    if (!path || !path[0] || !s_host->fs_read_raw_file) return false;
    bas_show_progress("BASIC: Reading .BAS file...", 1U, 3U);
    uint32_t got = 0U;
    uint8_t *buf = bas_read_file_dyn(path, &got);
    if (!buf) return false;

    bas_show_progress("BASIC: Parsing lines...", 2U, 3U);
    BasEditor tmp;
    s_ms->memset(&tmp, 0, sizeof(tmp));

    uint32_t pos = 0;
    bool oom = false;
    while (pos < got) {
        uint32_t st = pos;
        while (pos < got && buf[pos] != '\n' && buf[pos] != '\r') pos++;
        uint32_t en = pos;
        if (pos < got) {
            if (buf[pos] == '\r' && pos + 1U < got && buf[pos + 1U] == '\n') pos += 2U;
            else pos++;
        }
        if (!bed_ensure_cap(&tmp, tmp.line_cnt + 1U)) { oom = true; break; }
        uint32_t lcap = 0U;
        char *ln = bed_alloc_line((const char *)(buf + st), en - st, &lcap);
        if (!ln) { oom = true; break; }
        tmp.lines[tmp.line_cnt] = ln;
        tmp.line_caps[tmp.line_cnt] = lcap;
        tmp.line_cnt++;
    }
    s_heap->free(buf);
    if (oom) {
        bed_free(&tmp);
        bas_show_progress(NULL, 0U, 0U);
        return false;
    }

    bed_free(ed);
    ed->lines     = tmp.lines;
    ed->line_caps = tmp.line_caps;
    ed->line_cnt  = tmp.line_cnt;
    ed->line_cap  = tmp.line_cap;

    bas_show_progress("BASIC: Loaded!", 3U, 3U);
    if (ed->line_cnt == 0U) bed_clear(ed);
    int pi = 0; while (path[pi] && pi < 95) { ed->path[pi] = path[pi]; pi++; }
    ed->path[pi] = 0;
    ed->cur_r = 0; ed->cur_c = 0; ed->top_r = 0; ed->left_c = 0; ed->dirty = false;
    return true;
}

static char *bed_serialize(const BasEditor *ed, uint32_t *out_len) {
    uint32_t tot = 1U;
    for (uint32_t i = 0; i < ed->line_cnt; i++) tot += (uint32_t)s_ms->strlen(ed->lines[i]) + 1U;
    char *buf = (char *)s_heap->alloc(tot, s_owner_tid);
    if (!buf) return NULL;
    uint32_t p = 0;
    for (uint32_t i = 0; i < ed->line_cnt; i++) {
        size_t n = s_ms->strlen(ed->lines[i]);
        if (n > 0U) { s_ms->memcpy(buf + p, ed->lines[i], n); p += (uint32_t)n; }
        buf[p++] = '\n';
    }
    buf[p] = 0;
    if (out_len) *out_len = p;
    return buf;
}

static bool bed_save_file(BasEditor *ed, const char *path) {
    if (!path || !path[0] || !s_host->fs_write_raw_file) return false;
    uint32_t len = 0;
    char *buf = bed_serialize(ed, &len);
    if (!buf) return false;
    int rc = s_host->fs_write_raw_file(path, (const uint8_t *)buf, len);
    s_heap->free(buf);
    if (rc != BF64_OK) return false;
    int pi = 0; while (path[pi] && pi < 95) { ed->path[pi] = path[pi]; pi++; }
    ed->path[pi] = 0; ed->dirty = false;
    return true;
}

static bool bed_prompt_path(const char *title, char out[96]) {
    s_tui->draw_dialog(title);
    s_tui->clear_dialog();
    s_vga->print_center(9, "Enter .BAS file path (e.g. GAME.BAS):", SM_HDR);
    s_tui->draw_status("ENTER=Confirm   ESC=Cancel");

    char buf[64];
    int len = 0; while (out[len] && len < 60) { buf[len] = out[len]; len++; }
    buf[len] = 0;

    for (;;) {
        s_vga->fill_rect(12, 14, 12, 65, ' ', 0x70);
        s_vga->print_at(12, 15, buf, 0x70);
        s_vga->cursor_enable(true);
        s_vga->cursor_set(12, 15 + len);

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) { s_vga->cursor_enable(false); return false; }
        if (k == KEY_ENTER) {
            if (len == 0) continue;
            buf[len] = 0;
            for (int i = 0; i <= len; i++) out[i] = s_ms->toupper(buf[i]);
            s_vga->cursor_enable(false);
            return true;
        }
        if (k == KEY_BS) { if (len > 0) buf[--len] = 0; }
        else if (k >= 0x21 && k <= 0x7E && len < 50) { buf[len++] = (char)k; buf[len] = 0; }
    }
}

static bool bas_get_opt_mode(void) {
    return (s_host->basic_opt_mode && *s_host->basic_opt_mode != 0);
}

static void bas_set_opt_mode(bool opt) {
    if (s_host->basic_opt_mode) *s_host->basic_opt_mode = opt ? 1U : 0U;
    if (s_host->fs_save_os_cfg) s_host->fs_save_os_cfg();
}

static void bed_mode_dialog(void) {
    int sel = bas_get_opt_mode() ? 1 : 0;
    for (;;) {
        s_tui->draw_base("BF64 Atlas - BASIC Bytecode VM Settings", "UP/DOWN=Select   ENTER=Save   ESC=Cancel");
        s_tui->draw_dialog("BASIC Execution Mode");
        s_vga->print_center(8, "Select QBasic 1.1 Bytecode VM execution mode:", SM_HDR);
        s_tui->draw_2opt(sel,
            "Classic         (Compile in RAM, no .BSC cache)",
            "Optimize + .BSC (Compiled .BSC v6 bytecode cache)");
        s_vga->print_center(15, "Saved permanently to OSCFG (BFFS Superblock).", SM_YEL);
        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) return;
        if (k == KEY_UP || k == KEY_DOWN || k == KEY_TAB) sel ^= 1;
        else if (k == KEY_ENTER) { bas_set_opt_mode(sel != 0); return; }
    }
}

static void bed_draw(const BasEditor *ed, const char *status_msg) {
    char hdr[81]; int hp = 0; hdr[0] = 0;
    s_ms->sb_append(hdr, &hp, 81, " BASIC.SYS v2 - ");
    s_ms->sb_append(hdr, &hp, 81, ed->path[0] ? ed->path : "(Untitled.BAS)");
    if (ed->dirty) s_ms->sb_append(hdr, &hp, 81, " *");
    s_ms->sb_append(hdr, &hp, 81, bas_get_opt_mode() ? " [OPT+.BSC]" : " [Classic]");
    s_ms->sb_append(hdr, &hp, 81, " Ln ");
    s_ms->sb_u32(hdr, &hp, 81, (uint32_t)ed->cur_r + 1U);
    s_ms->sb_char(hdr, &hp, 81, '/');
    s_ms->sb_u32(hdr, &hp, 81, ed->line_cnt);
    s_ms->sb_append(hdr, &hp, 81, " Col ");
    s_ms->sb_u32(hdr, &hp, 81, (uint32_t)ed->cur_c + 1U);
    bas_pad_to_80(hdr, hp);
    s_vga->print_at(0, 0, hdr, 0x30);

    char sep[81];
    for (int i = 0; i < 80; i++) sep[i] = (char)0xC4;
    sep[80] = 0;
    s_vga->print_at(1, 0, sep, 0x1B);

    for (int i = 0; i < BAS_VIEW_ROWS; i++) {
        int r = ed->top_r + i;
        char row[81]; int rp = 0; row[0] = 0;
        if (r < (int)ed->line_cnt) {
            s_ms->sb_char(row, &rp, 81, ' ');
            int ll = (int)s_ms->strlen(ed->lines[r]);
            if (ed->left_c < ll) s_ms->sb_append(row, &rp, 81, ed->lines[r] + ed->left_c);
        }
        bas_pad_to_80(row, rp);
        s_vga->print_at(BAS_VIEW_TOP + i, 0, row, 0x1F);
    }

    s_vga->print_at(22, 0, sep, 0x1B);
    char foot[81]; int fp = 0; foot[0] = 0;
    if (status_msg && status_msg[0]) {
        s_ms->sb_char(foot, &fp, 81, ' ');
        s_ms->sb_append(foot, &fp, 81, status_msg);
    } else {
        s_ms->sb_append(foot, &fp, 81, " F5=Run F4=Check F6=Mode ^O=Open ^S=Save F2=SaveAs ^N=New ESC=Exit");
    }
    bas_pad_to_80(foot, fp);
    s_vga->print_at(23, 0, foot, 0x70);

    char sub[81]; int sp = 0; sub[0] = 0;
    s_ms->sb_append(sub, &sp, 81, " QBasic 1.1 Bytecode VM (+C64 Compat) | 64KB+ Dynamic Heap | VGA256");
    bas_pad_to_80(sub, sp);
    s_vga->print_at(24, 0, sub, 0x17);

    int vis_c = 1 + (ed->cur_c - ed->left_c);
    if (vis_c < 1) vis_c = 1;
    if (vis_c > 79) vis_c = 79;
    s_vga->cursor_enable(true);
    s_vga->cursor_set(BAS_VIEW_TOP + (ed->cur_r - ed->top_r), vis_c);
}

static void bed_run_ide(const char *initial_path) {
    BasEditor ed;
    s_ms->memset(&ed, 0, sizeof(ed));
    bed_clear(&ed);
    char msg[78]; msg[0] = 0;

    if (initial_path && initial_path[0]) {
        if (!bed_load_file(&ed, initial_path)) {
            int pi = 0; while (initial_path[pi] && pi < 95) { ed.path[pi] = initial_path[pi]; pi++; }
            ed.path[pi] = 0;
            int mp = 0; s_ms->sb_append(msg, &mp, 78, "New file: "); s_ms->sb_append(msg, &mp, 78, ed.path);
        }
    }

    for (;;) {
        if (ed.cur_r < ed.top_r) ed.top_r = ed.cur_r;
        if (ed.cur_r >= ed.top_r + BAS_VIEW_ROWS) ed.top_r = ed.cur_r - BAS_VIEW_ROWS + 1;
        int llen = (int)s_ms->strlen(ed.lines[ed.cur_r]);
        if (ed.cur_c > llen) ed.cur_c = llen;
        if (ed.cur_c < ed.left_c) ed.left_c = ed.cur_c;
        if (ed.cur_c >= ed.left_c + BAS_EDIT_COLS) ed.left_c = ed.cur_c - BAS_EDIT_COLS + 1;

        bed_draw(&ed, msg);
        msg[0] = 0;
        uint16_t k = s_kbd->getkey();

        if (k == KEY_ESC || k == 0x11) {
            if (!ed.dirty) break;
            if (s_tui->confirm_window("BF64 Atlas - BASIC IDE", "Exit BASIC IDE",
                                      "The current BASIC program has unsaved changes.",
                                      "Press N to return and save with Ctrl+S / F2.",
                                      "Discard changes and exit? [Y/N]",
                                      "Y=Exit without Saving   N/ESC=Keep Editing")) {
                break;
            }
            continue;
        } else if (k == KEY_UP) {
            if (ed.cur_r > 0) ed.cur_r--;
        } else if (k == KEY_DOWN) {
            if (ed.cur_r + 1 < (int)ed.line_cnt) ed.cur_r++;
        } else if (k == KEY_LEFT) {
            if (ed.cur_c > 0) ed.cur_c--;
        } else if (k == KEY_RIGHT) {
            if (ed.cur_c < llen) ed.cur_c++;
        } else if (k == KEY_HOME) {
            ed.cur_c = 0;
        } else if (k == KEY_END) {
            ed.cur_c = llen;
        } else if (k == KEY_PGUP) {
            ed.cur_r -= BAS_VIEW_ROWS; if (ed.cur_r < 0) ed.cur_r = 0;
        } else if (k == KEY_PGDN) {
            ed.cur_r += BAS_VIEW_ROWS; if (ed.cur_r >= (int)ed.line_cnt) ed.cur_r = (int)ed.line_cnt - 1;
        } else if (k == KEY_F1) {
            const OsServiceApi *svc = s_host->os_svc_slot ? *s_host->os_svc_slot : NULL;
            if (svc && svc->exec_direct) {
                (void)svc->exec_direct("HELP BASIC");
                s_kbd->flush();
            }
        } else if (k == KEY_F4) {
            uint32_t slen = 0;
            char *src = bed_serialize(&ed, &slen);
            if (src) {
                char err[80];
                bool ok = bas_check_source(src, slen, err);
                s_heap->free(src);
                int mp = 0;
                if (ok) s_ms->sb_append(msg, &mp, 78, "Check OK: syntax & compatibility verified");
                else    s_ms->sb_append(msg, &mp, 78, err[0] ? err : "Check failed");
            }
        } else if (k == KEY_F5) {
            uint32_t slen = 0;
            char *src = bed_serialize(&ed, &slen);
            if (src) {
                s_vga->cursor_enable(true);
                s_host->vga_init_shell();
                char err[80];
                (void)bas_run_source(src, slen, ed.dirty ? NULL : ed.path, bas_get_opt_mode(), err);
                s_heap->free(src);
                s_vga->shell_puts("\n--- Press any key to return to BASIC IDE ---");
                (void)s_kbd->getkey();
                s_kbd->flush();
            }
        } else if (k == KEY_F6) {
            bed_mode_dialog();
            s_kbd->flush();
        } else if (k == 0x0F /* Ctrl+O */) {
            if (ed.dirty && !s_tui->confirm_window("BF64 Atlas - BASIC IDE", "Open BASIC File",
                                                   "Unsaved changes will be lost.",
                                                   "Press N to cancel and save first.",
                                                   "Discard changes and open? [Y/N]",
                                                   "Y=Discard & Open   N/ESC=Cancel")) {
                continue;
            }
            char p[96]; p[0] = 0;
            if (bed_prompt_path("Open BASIC File", p)) {
                if (!bed_load_file(&ed, p)) { int mp = 0; s_ms->sb_append(msg, &mp, 78, "Open failed (Not found / OOM)"); }
            }
        } else if (k == 0x13 /* Ctrl+S */) {
            if (!ed.path[0]) {
                char p[96]; p[0] = 0;
                if (bed_prompt_path("Save BASIC File", p)) {
                    int mp = 0; s_ms->sb_append(msg, &mp, 78, bed_save_file(&ed, p) ? "Saved OK" : "Save failed (RO/Access)");
                }
            } else {
                int mp = 0; s_ms->sb_append(msg, &mp, 78, bed_save_file(&ed, ed.path) ? "Saved OK" : "Save failed (RO/Access)");
            }
        } else if (k == KEY_F2) {
            char p[96]; int pi = 0; while (ed.path[pi] && pi < 95) { p[pi] = ed.path[pi]; pi++; } p[pi] = 0;
            if (bed_prompt_path("Save As...", p)) {
                int mp = 0; s_ms->sb_append(msg, &mp, 78, bed_save_file(&ed, p) ? "Saved OK" : "Save failed (RO/Access)");
            }
        } else if (k == 0x0E /* Ctrl+N */) {
            if (!ed.dirty || s_tui->confirm_window("BF64 Atlas - BASIC IDE", "New BASIC Program",
                                                   "Unsaved changes will be lost.",
                                                   "Press N to cancel and save first.",
                                                   "Discard changes? [Y/N]",
                                                   "Y=Discard   N/ESC=Cancel")) {
                bed_clear(&ed); ed.path[0] = 0;
            }
        } else if (k == KEY_ENTER) {
            if (bed_ensure_cap(&ed, ed.line_cnt + 1U)) {
                uint32_t tcap = 0U;
                char *tail = bed_alloc_line(ed.lines[ed.cur_r] + ed.cur_c, (size_t)(llen - ed.cur_c), &tcap);
                if (tail) {
                    ed.lines[ed.cur_r][ed.cur_c] = 0;
                    for (uint32_t j = ed.line_cnt; j > (uint32_t)ed.cur_r + 1U; j--) {
                        ed.lines[j] = ed.lines[j - 1U];
                        ed.line_caps[j] = ed.line_caps[j - 1U];
                    }
                    ed.lines[ed.cur_r + 1] = tail;
                    ed.line_caps[ed.cur_r + 1] = tcap;
                    ed.line_cnt++; ed.cur_r++; ed.cur_c = 0; ed.dirty = true;
                }
            }
        } else if (k == KEY_BS) {
            if (ed.cur_c > 0) {
                char *ln = ed.lines[ed.cur_r];
                for (int i = ed.cur_c - 1; i < llen; i++) ln[i] = ln[i + 1];
                ed.cur_c--; ed.dirty = true;
            } else if (ed.cur_r > 0) {
                char *cur = ed.lines[ed.cur_r];
                int plen = (int)s_ms->strlen(ed.lines[ed.cur_r - 1]);
                int clen = (int)s_ms->strlen(cur);
                if (bed_ensure_line_cap(&ed, (uint32_t)(ed.cur_r - 1), (uint32_t)(plen + clen + 1))) {
                    char *prev = ed.lines[ed.cur_r - 1];
                    s_ms->memcpy(prev + plen, cur, (size_t)clen + 1U);
                    s_heap->free(cur);
                    for (uint32_t j = (uint32_t)ed.cur_r; j + 1U < ed.line_cnt; j++) {
                        ed.lines[j] = ed.lines[j + 1U];
                        ed.line_caps[j] = ed.line_caps[j + 1U];
                    }
                    ed.line_cnt--; ed.cur_r--; ed.cur_c = plen; ed.dirty = true;
                }
            }
        } else if (k == KEY_DEL) {
            if (ed.cur_c < llen) {
                char *ln = ed.lines[ed.cur_r];
                for (int i = ed.cur_c; i < llen; i++) ln[i] = ln[i + 1];
                ed.dirty = true;
            }
        } else if (k >= 0x20 && k <= 0x7E) {
            if (bed_ensure_line_cap(&ed, (uint32_t)ed.cur_r, (uint32_t)(llen + 2))) {
                char *ln = ed.lines[ed.cur_r];
                for (int i = llen + 1; i > ed.cur_c; i--) ln[i] = ln[i - 1];
                ln[ed.cur_c++] = (char)k; ed.dirty = true;
            }
        }
    }

    bed_free(&ed);
    s_vga->cursor_enable(true);
    s_host->vga_init_shell();
}

/* =========================================================================
 * SYS1 Entry Point
 * ========================================================================= */

#ifndef BF64_HOST_TEST
int sys_init(const OsHostApi *host, const char *args) __attribute__((section(".text.entry")));
#endif
int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host = host;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_gfx  = (const Vga256PakApi *)host->pak_reg->get("vga256.pak");
    s_v12  = (const Vga12PakApi *)host->pak_reg->get("vga12.pak");
    s_audio= (const AudioPakApi *)host->pak_reg->get("audio.pak");
    s_kbd  = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_ms   = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms || !s_heap || !s_heap->realloc) return -2;
    s_owner_tid = (host->sched_current_tid && host->sched_current_tid())
                ? host->sched_current_tid() : TID_USER_APP;

    const char *p = args ? s_ms->skip_spaces(args) : "";
    const char *after = NULL;

    if (bas_kw_match(p, "MODE", &after)) {
        const char *m = s_ms->skip_spaces(after);
        if (bas_kw_match(m, "CLASSIC", NULL)) {
            bas_set_opt_mode(false);
            s_vga->shell_puts("BASIC mode: Classic (RAM bytecode, no .BSC cache)\n");
        } else if (bas_kw_match(m, "OPT", NULL) || bas_kw_match(m, "OPTIMIZE", NULL)) {
            bas_set_opt_mode(true);
            s_vga->shell_puts("BASIC mode: Optimize + .BSC v6 bytecode cache\n");
        } else {
            s_vga->shell_puts(bas_get_opt_mode()
                ? "BASIC mode: Optimize + .BSC v6 bytecode cache\n"
                : "BASIC mode: Classic (RAM bytecode)\n");
        }
        return 0;
    }

    if (bas_kw_match(p, "CHECK", &after)) {
        const char *fpath = s_ms->skip_spaces(after);
        if (!*fpath) { s_vga->shell_puts("usage: BASIC CHECK <FILE.BAS>\n"); return 0; }
        uint32_t got = 0U;
        uint8_t *buf = bas_read_file_dyn(fpath, &got);
        if (!buf) {
            s_vga->shell_puts("error: file not found\n");
            return 0;
        }
        char err[80];
        BasMemEstimate est;
        bool ok = bas_check_source_ex((const char *)buf, got, &est, err);
        s_heap->free(buf);
        if (ok) {
            uint32_t avail = 0U;
            bool fits = bas_arena_can_reserve(est.total_est_bytes, &avail);
            char msg[96]; int mp = 0; msg[0] = 0;
            s_ms->sb_append(msg, &mp, 96, "BASIC CHECK OK: ");
            s_ms->sb_append(msg, &mp, 96, fpath);
            s_ms->sb_append(msg, &mp, 96, " (Est. RAM: ");
            s_ms->sb_u32(msg, &mp, 96, (est.total_est_bytes + 1023U) / 1024U);
            s_ms->sb_append(msg, &mp, 96, " KB, Avail: ");
            s_ms->sb_u32(msg, &mp, 96, avail / 1024U);
            s_ms->sb_append(msg, &mp, 96, fits ? " KB)\n" : " KB [LOW MEM])\n");
            s_vga->shell_puts(msg);
        } else {
            s_vga->shell_puts("BASIC CHECK FAIL: ");
            s_vga->shell_puts(err[0] ? err : "unknown error");
            s_vga->shell_puts("\n");
        }
        return 0;
    }

    if (bas_kw_match(p, "RUN", &after)) {
        const char *fpath = s_ms->skip_spaces(after);
        if (!*fpath) { s_vga->shell_puts("usage: BASIC RUN <FILE.BAS>\n"); return 0; }
        bas_show_progress("BASIC: Reading .BAS file...", 1U, 4U);
        uint32_t got = 0U;
        uint8_t *buf = bas_read_file_dyn(fpath, &got);
        if (!buf) {
            bas_show_progress(NULL, 0U, 0U);
            s_vga->shell_puts("error: file not found\n");
            return 0;
        }
        char err[80];
        (void)bas_run_source((const char *)buf, got, fpath, bas_get_opt_mode(), err);
        s_heap->free(buf);
        return 0;
    }

    bed_run_ide(p);
    return 0;
}
