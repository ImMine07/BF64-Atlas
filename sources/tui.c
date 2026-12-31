#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - Kernel TUI Primitives (exported to OS/Setup/Apps via tui.pak)
 *   - Authentic XP-style blue header (no gray top bar; gray status bar @ row 24)
 * ========================================================================= */

static const char *s_bar_label    = "Sectors processed: ";
static uint32_t    s_last_bar_pct = 0xFFFFFFFFU;

void tui_set_bar_label(const char *label) {
    s_bar_label = (label && label[0]) ? label : "Sectors processed: ";
}

void tui_draw_status(const char *status) {
    vga_fill_rect(24, 0, 24, 79, ' ', SM_BAR);
    vga_print_at(24, 2, status, SM_BAR);
}

void tui_draw_base(const char *win_title, const char *status) {
    vga_cursor_enable(false);
    vga_fill_rect(0, 0, 23, 79, ' ', SM_TEXT);
    vga_print_at(0, 1, win_title, SM_HDR);
    int ulen = (int)k_strlen(win_title) + 1;
    if (ulen > 78) ulen = 78;
    vga_fill_rect(1, 0, 1, ulen, (char)0xCD, SM_TEXT);
    tui_draw_status(status);
}

void tui_draw_dialog(const char *box_title) {
    vga_draw_box(5, 8, 20, 71, SM_HDR, SM_TEXT);
    if (box_title && box_title[0]) {
        vga_print_center(5, box_title, SM_HDR);
    }
}

void tui_clear_dialog(void) {
    vga_fill_rect(6, 9, 19, 70, ' ', SM_TEXT);
}

void tui_draw_2opt(int sel, const char *opt0, const char *opt1) {
    pak_tui_draw_menu_row(11, sel == 0, opt0);
    pak_tui_draw_menu_row(12, sel == 1, opt1);
}

static uint32_t s_bar_spin = 0U;

void tui_draw_bar_frame(void) {
    s_last_bar_pct = 0xFFFFFFFFU;
    s_bar_spin     = 0U;
    vga_draw_box(13, 14, 15, 65, SM_TEXT, SM_TEXT);
}

void tui_update_bar(uint32_t cur, uint32_t tot) {
    sched_heartbeat();
    uint32_t pct = (tot > 0) ? ((cur * 100U) / tot) : 100U;
    if (pct > 100U) pct = 100U;
    if (cur > 0 && cur < tot && pct == s_last_bar_pct && (cur & 0x07U) != 0) {
        return;
    }
    s_last_bar_pct = pct;
    s_bar_spin++;

    static const char k_spin[4] = { '|', '/', '-', '\\' };
    int full_blocks = (int)(pct / 2U);
    bool half_block = ((pct & 1U) != 0U) && (full_blocks < 50);
    if (full_blocks > 0) {
        vga_fill_rect(14, 15, 14, 15 + full_blocks - 1, (char)0xDB, SM_YEL);
    }
    if (half_block) {
        vga_fill_rect(14, 15 + full_blocks, 14, 15 + full_blocks, (char)0xDD, SM_YEL);
        if (full_blocks + 1 < 50) {
            vga_fill_rect(14, 15 + full_blocks + 1, 14, 64, (char)0xB0, SM_TEXT);
        }
    } else if (full_blocks < 50) {
        vga_fill_rect(14, 15 + full_blocks, 14, 64, (char)0xB0, SM_TEXT);
    }

    char line[60];
    int idx = 0;
    line[0] = 0;
    if (cur < tot) {
        pak_sb_char(line, &idx, (int)sizeof(line), '[');
        pak_sb_char(line, &idx, (int)sizeof(line), k_spin[s_bar_spin & 3U]);
        pak_sb_append(line, &idx, (int)sizeof(line), "] ");
    }
    pak_sb_append(line, &idx, (int)sizeof(line), s_bar_label);
    pak_sb_u32(line, &idx, (int)sizeof(line), cur);
    pak_sb_append(line, &idx, (int)sizeof(line), " / ");
    pak_sb_u32(line, &idx, (int)sizeof(line), tot);
    pak_sb_append(line, &idx, (int)sizeof(line), " (");
    pak_sb_u32(line, &idx, (int)sizeof(line), pct);
    pak_sb_append(line, &idx, (int)sizeof(line), "%)");
    vga_fill_rect(16, 10, 16, 69, ' ', SM_TEXT);
    vga_print_center(16, line, SM_YEL);

    if (sched_is_active()) {
        kbd_poll_once();
        sched_yield();
    }
}

bool tui_confirm_window(const char *win_title, const char *box_title,
                        const char *warn1, const char *warn2,
                        const char *ask, const char *status) {
    tui_draw_base(win_title, status);
    tui_draw_dialog(box_title);
    vga_print_center(9,  warn1, SM_YEL);
    vga_print_center(11, warn2, SM_TEXT);
    vga_print_center(15, ask,   SM_HDR);
    return pak_tui_wait_yn();
}
