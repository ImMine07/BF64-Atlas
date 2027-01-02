#include "../../sys_abi.h"

/* =========================================================================
 * BF64 Atlas - Built-in Text Editor (EDIT.SYS)
 *   - Installed on C: as a protected SYSTEM module (SYS1 @ 0x00068000)
 *   - Launch: EDIT [FILE], RUN EDIT.SYS, or EDIT.SYS
 *   - Features:
 *     * Full-screen 80x25 TUI editor (up to 160 lines x 75 cols)
 *     * BFFS file Open (Ctrl+O / F3) & Save (Ctrl+S / F2) + Save-As prompt
 *     * Auto-decodes line-numbered .BF binary records when opening
 *     * Plain text .BF files saved here are directly runnable via RUN / BF.SYS
 *     * Built-in Document Statistics (F1 / Ctrl+T) including BF op count
 *     * New Document (Ctrl+N / F4), Delete Line (Ctrl+K), ESC/Ctrl+Q Exit
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "EDIT.SYS",
    0, /* 0 = kalloc + R_386_32 relocatable */
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys (offset of sys_init) */
    0, /* reloc_off (patched by build_img.py --reloc) */
    0  /* reloc_count (patched by build_img.py --reloc) */
};

#define ED_INIT_LINES  256
#define ED_MAX_COLS    74
#define ED_VIEW_TOP    2
#define ED_VIEW_ROWS   20
#define ED_GUTTER_W    5

#define ED_ATTR_TEXT   0x1F /* Bright white on blue */
#define ED_ATTR_GUT    0x1B /* Bright cyan on blue */
#define ED_ATTR_GUT_A  0x1E /* Yellow on blue (active line number) */
#define ED_ATTR_INFO   0x1E

#define ED_INIT_IO_SZ  65536U
#define ED_OWNER_TID   3U

static const EditHostApi  *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;

static char   (*s_lines)[ED_MAX_COLS + 1];
static uint8_t *s_len;
static int      s_line_cap;
static int      s_line_cnt;
static int      s_cur_row;
static int      s_cur_col;
static int      s_pref_col;
static int      s_top_row;
static bool     s_modified;
static uint16_t s_owner_tid;
static char     s_filepath[64];
static char     s_status_msg[48];

static uint8_t *s_io_buf;
static uint32_t s_io_cap;

static bool ed_ensure_lines(int need) {
    if (need <= s_line_cap) return true;
    int ncap = (s_line_cap > 0) ? s_line_cap : ED_INIT_LINES;
    while (ncap < need) {
        if (ncap > 32768) return false;
        ncap *= 2;
    }
    char (*nl)[ED_MAX_COLS + 1] =
        (char (*)[ED_MAX_COLS + 1])s_heap->zalloc((uint32_t)ncap * (ED_MAX_COLS + 1U), s_owner_tid);
    uint8_t *nlen = (uint8_t *)s_heap->zalloc((uint32_t)ncap, s_owner_tid);
    if (!nl || !nlen) {
        if (nl)   s_heap->free(nl);
        if (nlen) s_heap->free(nlen);
        return false;
    }
    if (s_lines && s_line_cap > 0) {
        s_ms->memcpy(nl, s_lines, (size_t)s_line_cap * (ED_MAX_COLS + 1U));
        s_heap->free(s_lines);
    }
    if (s_len && s_line_cap > 0) {
        s_ms->memcpy(nlen, s_len, (size_t)s_line_cap);
        s_heap->free(s_len);
    }
    s_lines    = nl;
    s_len      = nlen;
    s_line_cap = ncap;
    return true;
}

static bool ed_ensure_io(uint32_t need) {
    if (need <= s_io_cap) return true;
    uint32_t ncap = (s_io_cap > 0) ? s_io_cap : ED_INIT_IO_SZ;
    while (ncap < need) {
        if (ncap > 1024U * 1024U) return false;
        ncap *= 2U;
    }
    uint8_t *nb = (uint8_t *)s_heap->zalloc(ncap, s_owner_tid);
    if (!nb) return false;
    if (s_io_buf) s_heap->free(s_io_buf);
    s_io_buf = nb;
    s_io_cap = ncap;
    return true;
}

/* --- Document Manipulation Helpers --- */

static void ed_clear_doc(void) {
    if (s_lines && s_line_cap > 0) {
        s_ms->memset(s_lines, 0, (size_t)s_line_cap * (ED_MAX_COLS + 1U));
    }
    if (s_len && s_line_cap > 0) {
        s_ms->memset(s_len, 0, (size_t)s_line_cap);
    }
    s_line_cnt = 1;
    s_cur_row  = 0;
    s_cur_col  = 0;
    s_pref_col = 0;
    s_top_row  = 0;
    s_modified = false;
}

static void ed_set_status(const char *msg) {
    size_t n = msg ? s_ms->strlen(msg) : 0;
    if (n >= sizeof(s_status_msg)) n = sizeof(s_status_msg) - 1;
    if (n > 0) s_ms->memcpy(s_status_msg, msg, n);
    s_status_msg[n] = 0;
}

static void ed_set_path(const char *path) {
    size_t n = 0;
    if (path) {
        while (path[n] && n + 1 < sizeof(s_filepath)) {
            s_filepath[n] = s_ms->toupper(path[n]);
            n++;
        }
    }
    s_filepath[n] = 0;
}

static void ed_load_from_bytes(const uint8_t *raw, uint32_t sz) {
    ed_clear_doc();
    if (!raw || sz == 0) return;

    /* Detect line-numbered .BF binary record format ([len][lo][hi][text][0]...0) */
    bool is_rec = false;
    if (sz >= 5U && raw[0] >= 4U) {
        uint32_t p = 0;
        is_rec = true;
        while (p < sz && raw[p] != 0) {
            uint8_t rlen = raw[p];
            if (rlen < 4U || p + rlen > sz || raw[p + rlen - 1U] != 0) {
                is_rec = false;
                break;
            }
            p += rlen;
        }
        if (is_rec && p == 0) is_rec = false;
    }

    int row = 0;
    if (is_rec) {
        uint32_t p = 0;
        while (p < sz && raw[p] != 0) {
            if (!ed_ensure_lines(row + 1)) break;
            uint8_t rlen = raw[p];
            const char *s = (const char *)(raw + p + 3U);
            int col = 0;
            while (*s) {
                char c = *s++;
                if (c >= 0x20 && c <= 0x7E) {
                    if (col >= ED_MAX_COLS) {
                        s_lines[row][col] = 0;
                        s_len[row] = (uint8_t)col;
                        if (!ed_ensure_lines(row + 2)) break;
                        row++;
                        col = 0;
                    }
                    s_lines[row][col++] = c;
                }
            }
            s_lines[row][col] = 0;
            s_len[row] = (uint8_t)col;
            row++;
            p += rlen;
        }
        s_line_cnt = (row > 0) ? row : 1;
        return;
    }

    int col = 0;
    for (uint32_t i = 0; i < sz; i++) {
        if (!ed_ensure_lines(row + 1)) break;
        char c = (char)raw[i];
        if (c == '\r') continue;
        if (c == '\n') {
            s_lines[row][col] = 0;
            s_len[row] = (uint8_t)col;
            row++;
            col = 0;
        } else if (c == '\t') {
            int sp = 4 - (col & 3);
            while (sp-- > 0 && col < ED_MAX_COLS) s_lines[row][col++] = ' ';
        } else if (c >= 0x20 && c <= 0x7E) {
            if (col < ED_MAX_COLS) s_lines[row][col++] = c;
        }
    }
    if (ed_ensure_lines(row + 1)) {
        s_lines[row][col] = 0;
        s_len[row] = (uint8_t)col;
        s_line_cnt = row + 1;
    } else {
        s_line_cnt = (row > 0) ? row : 1;
    }
}

static uint32_t ed_flatten(void) {
    uint32_t need = 16U;
    for (int r = 0; r < s_line_cnt; r++) need += (uint32_t)s_len[r] + 1U;
    (void)ed_ensure_io(need);

    uint32_t pos = 0;
    for (int r = 0; r < s_line_cnt; r++) {
        int len = s_len[r];
        if (pos + (uint32_t)len + 2U >= s_io_cap) break;
        if (len > 0) {
            s_ms->memcpy(s_io_buf + pos, s_lines[r], (size_t)len);
            pos += (uint32_t)len;
        }
        if (r + 1 < s_line_cnt) {
            s_io_buf[pos++] = '\n';
        }
    }
    s_io_buf[pos] = 0;
    return pos;
}

static void ed_ensure_visible(void) {
    if (s_cur_row < s_top_row) {
        s_top_row = s_cur_row;
    } else if (s_cur_row >= s_top_row + ED_VIEW_ROWS) {
        s_top_row = s_cur_row - ED_VIEW_ROWS + 1;
    }
    if (s_top_row < 0) s_top_row = 0;
}

static void ed_move_left(void) {
    if (s_cur_col > 0) {
        s_cur_col--;
    } else if (s_cur_row > 0) {
        s_cur_row--;
        s_cur_col = s_len[s_cur_row];
    }
    s_pref_col = s_cur_col;
}

static void ed_move_right(void) {
    if (s_cur_col < s_len[s_cur_row]) {
        s_cur_col++;
    } else if (s_cur_row + 1 < s_line_cnt) {
        s_cur_row++;
        s_cur_col = 0;
    }
    s_pref_col = s_cur_col;
}

static void ed_move_vertical(int delta) {
    int nr = s_cur_row + delta;
    if (nr < 0) nr = 0;
    if (nr >= s_line_cnt) nr = s_line_cnt - 1;
    s_cur_row = nr;
    s_cur_col = (s_pref_col <= s_len[s_cur_row]) ? s_pref_col : s_len[s_cur_row];
}

static void ed_insert_char(char ch) {
    int len = s_len[s_cur_row];
    if (len >= ED_MAX_COLS) return;
    for (int i = len; i >= s_cur_col; i--) {
        s_lines[s_cur_row][i + 1] = s_lines[s_cur_row][i];
    }
    s_lines[s_cur_row][s_cur_col] = ch;
    s_len[s_cur_row] = (uint8_t)(len + 1);
    s_cur_col++;
    s_pref_col = s_cur_col;
    s_modified = true;
}

static void ed_insert_newline(void) {
    if (!ed_ensure_lines(s_line_cnt + 1)) {
        ed_set_status("Out of memory");
        return;
    }
    for (int r = s_line_cnt; r > s_cur_row + 1; r--) {
        s_ms->memcpy(s_lines[r], s_lines[r - 1], ED_MAX_COLS + 1);
        s_len[r] = s_len[r - 1];
    }
    s_line_cnt++;

    int old_len = s_len[s_cur_row];
    int tail = old_len - s_cur_col;
    if (tail > 0) {
        s_ms->memcpy(s_lines[s_cur_row + 1], s_lines[s_cur_row] + s_cur_col, (size_t)tail);
    }
    s_lines[s_cur_row + 1][tail] = 0;
    s_len[s_cur_row + 1] = (uint8_t)tail;

    s_lines[s_cur_row][s_cur_col] = 0;
    s_len[s_cur_row] = (uint8_t)s_cur_col;

    s_cur_row++;
    s_cur_col = 0;
    s_pref_col = 0;
    s_modified = true;
}

static void ed_backspace(void) {
    if (s_cur_col > 0) {
        int len = s_len[s_cur_row];
        for (int i = s_cur_col - 1; i < len; i++) {
            s_lines[s_cur_row][i] = s_lines[s_cur_row][i + 1];
        }
        s_len[s_cur_row] = (uint8_t)(len - 1);
        s_cur_col--;
        s_pref_col = s_cur_col;
        s_modified = true;
    } else if (s_cur_row > 0) {
        int prev_len = s_len[s_cur_row - 1];
        int cur_len  = s_len[s_cur_row];
        if (prev_len + cur_len > ED_MAX_COLS) return;
        if (cur_len > 0) {
            s_ms->memcpy(s_lines[s_cur_row - 1] + prev_len, s_lines[s_cur_row], (size_t)cur_len);
        }
        s_lines[s_cur_row - 1][prev_len + cur_len] = 0;
        s_len[s_cur_row - 1] = (uint8_t)(prev_len + cur_len);

        for (int r = s_cur_row; r + 1 < s_line_cnt; r++) {
            s_ms->memcpy(s_lines[r], s_lines[r + 1], ED_MAX_COLS + 1);
            s_len[r] = s_len[r + 1];
        }
        s_line_cnt--;
        s_cur_row--;
        s_cur_col = prev_len;
        s_pref_col = s_cur_col;
        s_modified = true;
    }
}

static void ed_delete(void) {
    int len = s_len[s_cur_row];
    if (s_cur_col < len) {
        for (int i = s_cur_col; i < len; i++) {
            s_lines[s_cur_row][i] = s_lines[s_cur_row][i + 1];
        }
        s_len[s_cur_row] = (uint8_t)(len - 1);
        s_modified = true;
    } else if (s_cur_row + 1 < s_line_cnt) {
        int next_len = s_len[s_cur_row + 1];
        if (len + next_len > ED_MAX_COLS) return;
        if (next_len > 0) {
            s_ms->memcpy(s_lines[s_cur_row] + len, s_lines[s_cur_row + 1], (size_t)next_len);
        }
        s_lines[s_cur_row][len + next_len] = 0;
        s_len[s_cur_row] = (uint8_t)(len + next_len);

        for (int r = s_cur_row + 1; r + 1 < s_line_cnt; r++) {
            s_ms->memcpy(s_lines[r], s_lines[r + 1], ED_MAX_COLS + 1);
            s_len[r] = s_len[r + 1];
        }
        s_line_cnt--;
        s_modified = true;
    }
}

static void ed_delete_line(void) {
    if (s_line_cnt <= 1) {
        s_lines[0][0] = 0;
        s_len[0] = 0;
        s_cur_col = 0;
        s_pref_col = 0;
        s_modified = true;
        return;
    }
    for (int r = s_cur_row; r + 1 < s_line_cnt; r++) {
        s_ms->memcpy(s_lines[r], s_lines[r + 1], ED_MAX_COLS + 1);
        s_len[r] = s_len[r + 1];
    }
    s_line_cnt--;
    if (s_cur_row >= s_line_cnt) s_cur_row = s_line_cnt - 1;
    if (s_cur_col > s_len[s_cur_row]) s_cur_col = s_len[s_cur_row];
    s_pref_col = s_cur_col;
    s_modified = true;
}

/* --- TUI Rendering & Dialogs --- */

static void ed_draw_line_row(int screen_r, int doc_r) {
    s_vga->fill_rect(screen_r, 0, screen_r, 79, ' ', ED_ATTR_TEXT);
    if (doc_r >= s_line_cnt) {
        s_vga->print_at(screen_r, 0, "   ~", ED_ATTR_GUT);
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
    s_vga->print_at(screen_r, 0, gbuf, (doc_r == s_cur_row) ? ED_ATTR_GUT_A : ED_ATTR_GUT);
    s_vga->print_at(screen_r, ED_GUTTER_W, s_lines[doc_r], ED_ATTR_TEXT);
}

static void ed_draw_info_bar(void) {
    s_vga->fill_rect(22, 0, 22, 79, (char)0xC4, SM_TEXT);
    s_vga->fill_rect(23, 0, 23, 79, ' ', SM_TEXT);

    char info[80];
    int pos = 0;
    info[0] = 0;
    s_ms->sb_append(info, &pos, (int)sizeof(info), " ");
    s_ms->sb_append(info, &pos, (int)sizeof(info), s_filepath[0] ? s_filepath : "[Untitled]");
    if (s_modified) s_ms->sb_append(info, &pos, (int)sizeof(info), " *");
    s_ms->sb_append(info, &pos, (int)sizeof(info), "  | Ln ");
    s_ms->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)(s_cur_row + 1));
    s_ms->sb_char(info, &pos, (int)sizeof(info), '/');
    s_ms->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)s_line_cnt);
    s_ms->sb_append(info, &pos, (int)sizeof(info), " Col ");
    s_ms->sb_u32(info, &pos, (int)sizeof(info), (uint32_t)(s_cur_col + 1));
    if (s_status_msg[0]) {
        s_ms->sb_append(info, &pos, (int)sizeof(info), "  | ");
        s_ms->sb_append(info, &pos, (int)sizeof(info), s_status_msg);
    }
    s_vga->print_at(23, 0, info, ED_ATTR_INFO);
}

static void ed_redraw_all(void) {
    s_tui->draw_base("BF64 Atlas - Text Editor",
                     "F1=Stats F2=Save F5=SaveAs F3=Open F4=New ESC=Exit");
    for (int i = 0; i < ED_VIEW_ROWS; i++) {
        ed_draw_line_row(ED_VIEW_TOP + i, s_top_row + i);
    }
    ed_draw_info_bar();
    s_vga->cursor_enable(true);
    s_vga->cursor_set(ED_VIEW_TOP + (s_cur_row - s_top_row), ED_GUTTER_W + s_cur_col);
}

static bool ed_prompt_filename(const char *title, const char *prompt, char out_path[64]) {
    s_tui->draw_dialog(title);
    s_tui->clear_dialog();
    s_vga->print_center(9, prompt, SM_HDR);

    char hint[58];
    int hp = 0; hint[0] = 0;
    s_ms->sb_append(hint, &hp, (int)sizeof(hint), "Default drive: ");
    s_ms->sb_char(hint, &hp, (int)sizeof(hint), *s_host->cur_drive);
    s_ms->sb_append(hint, &hp, (int)sizeof(hint), ":  (e.g. NOTE.TXT, HELLO.BF)");
    s_vga->print_center(11, hint, SM_YEL);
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
            for (int i = 0; i <= len; i++) out_path[i] = s_ms->toupper(buf[i]);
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

static bool ed_do_save(bool prompt_if_empty) {
    char target[64];
    s_ms->memcpy(target, s_filepath, sizeof(target));
    if (!target[0] || !prompt_if_empty) {
        const char *dlg_title = prompt_if_empty ? "Save File" : "Save File As";
        const char *dlg_prompt = prompt_if_empty ? "Enter filename to save:" : "Enter new filename to save as:";
        if (!ed_prompt_filename(dlg_title, dlg_prompt, target)) {
            return false;
        }
    }

    uint32_t bytes = ed_flatten();
    int rc = s_host->write_file(target, s_io_buf, bytes);
    if (rc == 0) {
        ed_set_path(target);
        s_modified = false;
        ed_set_status(prompt_if_empty ? "Saved" : "Saved As");
        return true;
    }

    s_tui->draw_dialog("Save Failed");
    if (rc == 2) {
        s_tui->notice("Access denied: cannot overwrite protected file.", SM_RED,
                      "Choose a user filename instead.", SM_YEL);
    } else if (rc == 5) {
        s_tui->notice("File is currently in use by a running task.", SM_RED,
                      "Close or stop the task before overwriting.", SM_YEL);
    } else if (rc == 6) {
        s_tui->notice("Target media is hardware write-protected.", SM_RED,
                      "Save to a writable drive instead.", SM_YEL);
    } else if (rc == 3) {
        s_tui->notice("Target drive is read-only.", SM_RED,
                      "Use CONVERT or save to a writable BFFS drive.", SM_YEL);
    } else {
        s_tui->notice("Unable to save file (invalid name or disk full).", SM_RED,
                      "Check drive letter, filename, and free space.", SM_YEL);
    }
    return false;
}

static int ed_do_open(const char *path_or_null) {
    char target[64];
    target[0] = 0;
    if (path_or_null && path_or_null[0]) {
        int i = 0;
        while (path_or_null[i] && i < (int)sizeof(target) - 1) {
            target[i] = s_ms->toupper(path_or_null[i]);
            i++;
        }
        target[i] = 0;
    } else {
        if (s_modified) {
            if (!s_tui->confirm_window("BF64 Atlas - Text Editor", "Open File",
                                       "The current document has unsaved changes.",
                                       "Opening another file will discard unsaved edits.",
                                       "Discard changes and open file? [Y/N]",
                                       "Y=Continue   N/ESC=Cancel")) {
                return -1;
            }
        }
        if (!ed_prompt_filename("Open File", "Enter filename to open:", target)) {
            return -1;
        }
    }

    uint32_t bytes = 0;
    int rc = s_host->read_file(target, s_io_buf, s_io_cap - 1U, &bytes);
    if (rc == 0) {
        ed_set_path(target);
        ed_load_from_bytes(s_io_buf, bytes);
        ed_set_status("Loaded");
        return 0;
    } else if (rc == 1 && path_or_null && path_or_null[0]) {
        /* Opening a non-existent filename via `EDIT NEWFILE.TXT` starts a new file with that name */
        ed_clear_doc();
        ed_set_path(target);
        ed_set_status("New file");
        return 0;
    } else {
        s_tui->draw_dialog("Open Failed");
        if (rc == 2) {
            s_tui->notice("Access denied: protected file cannot be edited.", SM_RED,
                          "Action cancelled.", SM_YEL);
        } else if (rc == 5) {
            s_tui->notice("File is currently in use by a running task.", SM_RED,
                          "Action cancelled.", SM_YEL);
        } else if (rc == 1) {
            s_tui->notice("File not found on target drive.", SM_RED,
                          "Check the filename and try again.", SM_YEL);
        } else {
            s_tui->notice("Unable to read file (invalid path or drive error).", SM_RED,
                          "Press any key to return.", SM_YEL);
        }
        return rc;
    }
}

static bool ed_is_bf_op(char c) {
    return c == '>' || c == '<' || c == '+' || c == '-' ||
           c == '.' || c == ',' || c == '[' || c == ']';
}

static void ed_show_stats(void) {
    s_tui->draw_dialog("Document Statistics");
    uint32_t len = ed_flatten();
    uint32_t words = 0, bf_ops = 0;
    bool in_w = false;
    for (uint32_t i = 0; i < len; i++) {
        char c = (char)s_io_buf[i];
        if (ed_is_bf_op(c)) bf_ops++;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            in_w = false;
        } else if (!in_w) {
            in_w = true;
            words++;
        }
    }

    char l1[64], l2[64];
    int p = 0; l1[0] = 0;
    s_ms->sb_append(l1, &p, (int)sizeof(l1), "Lines: ");
    s_ms->sb_u32(l1, &p, (int)sizeof(l1), (uint32_t)s_line_cnt);
    s_ms->sb_append(l1, &p, (int)sizeof(l1), "   Words: ");
    s_ms->sb_u32(l1, &p, (int)sizeof(l1), words);
    s_ms->sb_append(l1, &p, (int)sizeof(l1), "   Bytes: ");
    s_ms->sb_u32(l1, &p, (int)sizeof(l1), len);

    p = 0; l2[0] = 0;
    s_ms->sb_append(l2, &p, (int)sizeof(l2), "Brainfuck Ops: ");
    s_ms->sb_u32(l2, &p, (int)sizeof(l2), bf_ops);
    s_ms->sb_append(l2, &p, (int)sizeof(l2), "   (Ctrl+K: Del line)");

    s_tui->notice(l1, SM_GRN, l2, SM_YEL);
}

static void ed_free_buffers(void) {
    if (s_lines)  { s_heap->free(s_lines);  s_lines = NULL; }
    if (s_len)    { s_heap->free(s_len);    s_len = NULL; }
    if (s_io_buf) { s_heap->free(s_io_buf); s_io_buf = NULL; }
    s_line_cap = 0;
    s_io_cap = 0;
}

/* --- SYS1 Entry Point --- */

int sys_init(const EditHostApi *host, const char *initial_path) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host = host;

    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd  = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_ms   = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms || !s_heap) return -2;

    s_owner_tid = host->owner_tid ? host->owner_tid : ED_OWNER_TID;
    s_lines = NULL;
    s_len = NULL;
    s_line_cap = 0;
    s_io_buf = NULL;
    s_io_cap = 0;
    if (!ed_ensure_lines(ED_INIT_LINES) || !ed_ensure_io(ED_INIT_IO_SZ)) {
        ed_free_buffers();
        return -3;
    }

    ed_clear_doc();
    s_filepath[0] = 0;
    s_status_msg[0] = 0;

    if (initial_path && initial_path[0]) {
        int open_rc = ed_do_open(initial_path);
        if (open_rc == 2 || open_rc == 5) {
            ed_free_buffers();
            s_vga->cursor_enable(true);
            return -open_rc;
        }
    } else {
        ed_set_status("Ready");
    }

    ed_redraw_all();

    for (;;) {
        uint16_t k = s_kbd->getkey();
        int prev_top = s_top_row;
        int prev_row = s_cur_row;
        bool need_full = false;
        bool line_dirty = false;
        s_status_msg[0] = 0;

        if (k == KEY_ESC || k == 0x11 /* Ctrl+Q */) {
            if (!s_modified) break;
            if (s_tui->confirm_window("BF64 Atlas - Text Editor", "Exit Text Editor",
                                      "The current document has unsaved changes.",
                                      "Press N to return and save with F2 / Ctrl+S.",
                                      "Discard changes and exit? [Y/N]",
                                      "Y=Exit without Saving   N/ESC=Keep Editing")) {
                break;
            }
            ed_redraw_all();
            continue;
        } else if (k == KEY_F1 || k == 0x14 /* Ctrl+T */) {
            ed_show_stats();
            ed_redraw_all();
            continue;
        } else if (k == KEY_F2 || k == 0x13 /* Ctrl+S */) {
            (void)ed_do_save(true);
            ed_redraw_all();
            continue;
        } else if (k == KEY_F5 || k == 0x01 /* Ctrl+A */) {
            (void)ed_do_save(false);
            ed_redraw_all();
            continue;
        } else if (k == KEY_F3 || k == 0x0F /* Ctrl+O */) {
            ed_do_open(NULL);
            ed_redraw_all();
            continue;
        } else if (k == KEY_F4 || k == 0x0E /* Ctrl+N */) {
            if (!s_modified || s_tui->confirm_window("BF64 Atlas - Text Editor", "New Document",
                                                     "Clear all text in the current buffer?",
                                                     "Unsaved changes will be lost.",
                                                     "Start a blank document? [Y/N]",
                                                     "Y=Clear Buffer   N/ESC=Cancel")) {
                ed_clear_doc();
                s_filepath[0] = 0;
                ed_set_status("New");
            }
            ed_redraw_all();
            continue;
        } else if (k == 0x0B /* Ctrl+K */) {
            ed_delete_line();
            need_full = true;
        } else if (k == KEY_LEFT) {
            ed_move_left();
        } else if (k == KEY_RIGHT) {
            ed_move_right();
        } else if (k == KEY_UP) {
            ed_move_vertical(-1);
        } else if (k == KEY_DOWN) {
            ed_move_vertical(1);
        } else if (k == KEY_HOME) {
            s_cur_col = 0;
            s_pref_col = 0;
        } else if (k == KEY_END) {
            s_cur_col = s_len[s_cur_row];
            s_pref_col = s_cur_col;
        } else if (k == KEY_PGUP) {
            ed_move_vertical(-(ED_VIEW_ROWS - 2));
        } else if (k == KEY_PGDN) {
            ed_move_vertical(ED_VIEW_ROWS - 2);
        } else if (k == KEY_ENTER) {
            ed_insert_newline();
            need_full = true;
        } else if (k == KEY_BS) {
            int old_cnt = s_line_cnt;
            ed_backspace();
            if (s_line_cnt != old_cnt) need_full = true;
            else line_dirty = true;
        } else if (k == KEY_DEL) {
            int old_cnt = s_line_cnt;
            ed_delete();
            if (s_line_cnt != old_cnt) need_full = true;
            else line_dirty = true;
        } else if (k == KEY_TAB) {
            int spaces = 4 - (s_cur_col & 3);
            while (spaces-- > 0) ed_insert_char(' ');
            line_dirty = true;
        } else if (k >= 0x20 && k <= 0x7E) {
            ed_insert_char((char)k);
            line_dirty = true;
        }

        ed_ensure_visible();
        if (need_full || s_top_row != prev_top) {
            for (int i = 0; i < ED_VIEW_ROWS; i++) {
                ed_draw_line_row(ED_VIEW_TOP + i, s_top_row + i);
            }
        } else {
            if (prev_row != s_cur_row && prev_row >= s_top_row && prev_row < s_top_row + ED_VIEW_ROWS) {
                ed_draw_line_row(ED_VIEW_TOP + (prev_row - s_top_row), prev_row);
            }
            if (line_dirty || prev_row != s_cur_row) {
                ed_draw_line_row(ED_VIEW_TOP + (s_cur_row - s_top_row), s_cur_row);
            }
        }
        ed_draw_info_bar();
        s_vga->cursor_set(ED_VIEW_TOP + (s_cur_row - s_top_row), ED_GUTTER_W + s_cur_col);
    }

    ed_free_buffers();
    s_vga->cursor_enable(true);
    return 0;
}
