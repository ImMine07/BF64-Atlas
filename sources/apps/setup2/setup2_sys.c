#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - SETUP2.SYS (C:\SYSTEM\SETUP2.SYS)
 *   - VGA Mode 12h (640x480 16-color) GUI Installer & Maintenance Utility
 *   - Mode 1 ("STAGE2"): Extracts C:\SYSTEM\BF64ATLAS.PKG alongside the
 *     interactive OS Tour, then runs Personalization (Terminal Colors &
 *     System Options) before entering OS.SYS + TERMINAL.SYS.
 *   - Mode 2 ("MAINT A" / "MAINT B"): Launched by RUN A: inside OS.SYS to
 *     Repair or Update C: from a BF64 Atlas Setup floppy.
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "SETUP2.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};

/* VGA 16-color indices */
#define C_BLACK   0
#define C_BLUE    1
#define C_GREEN   2
#define C_CYAN    3
#define C_RED     4
#define C_MAG     5
#define C_BROWN   6
#define C_LGRAY   7
#define C_DGRAY   8
#define C_LBLUE   9
#define C_LGREEN  10
#define C_LCYAN   11
#define C_LRED    12
#define C_LMAG    13
#define C_YELLOW  14
#define C_WHITE   15

static const OsHostApi    *s_host;
static const Vga12PakApi  *s_g;
static const KbdPakApi    *s_kbd;
static const MousePakApi  *s_mouse;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;
static const uint8_t      *s_font;

typedef struct {
    int x, y, w, h;
} Rect;

static bool pt_in(int x, int y, Rect r) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void draw_rect_border(int x, int y, int w, int h, uint8_t col) {
    s_g->hline(x, y, w, col);
    s_g->hline(x, y + h - 1, w, col);
    s_g->fill_rect(x, y, 1, h, col);
    s_g->fill_rect(x + w - 1, y, 1, h, col);
}

static void draw_char(int x, int y, char ch, uint8_t fg, int bg) {
    uint8_t uc = (uint8_t)ch;
    if (uc < 32U || uc > 126U) uc = (uint8_t)' ';
    const uint8_t *glyph = s_font + (uint32_t)uc * 32U;
    for (int row = 0; row < 16; row++) {
        uint8_t bits = glyph[row];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80U >> col)) {
                s_g->putpx(x + col, y + row, fg);
            } else if (bg >= 0) {
                s_g->putpx(x + col, y + row, (uint8_t)bg);
            }
        }
    }
}

static void draw_str(int x, int y, const char *s, uint8_t fg, int bg) {
    while (s && *s) {
        draw_char(x, y, *s++, fg, bg);
        x += 8;
    }
}

static void draw_str_center(int cx, int y, const char *s, uint8_t fg, int bg) {
    int n = 0;
    while (s && s[n]) n++;
    draw_str(cx - (n * 8) / 2, y, s, fg, bg);
}

static void draw_button(Rect r, const char *label, bool active, bool primary) {
    uint8_t bg = active ? (primary ? C_LBLUE : C_BLUE) : C_LGRAY;
    uint8_t fg = active ? C_WHITE : C_BLACK;
    s_g->fill_rect(r.x, r.y, r.w, r.h, bg);
    draw_rect_border(r.x, r.y, r.w, r.h, active ? C_YELLOW : C_DGRAY);
    draw_str_center(r.x + r.w / 2, r.y + (r.h - 16) / 2, label, fg, -1);
}

static void draw_progress_bar(int x, int y, int w, int h, uint32_t cur, uint32_t tot) {
    s_g->fill_rect(x, y, w, h, C_BLACK);
    draw_rect_border(x, y, w, h, C_DGRAY);
    uint32_t pct = (tot > 0U) ? (cur * 100U) / tot : 100U;
    if (pct > 100U) pct = 100U;
    int inner_w = w - 4;
    int fill_w  = (int)(((uint32_t)inner_w * pct) / 100U);
    if (fill_w > 0) s_g->fill_rect(x + 2, y + 2, fill_w, h - 4, C_LBLUE);

    char pbuf[16];
    int p = 0; pbuf[0] = 0;
    s_ms->sb_u32(pbuf, &p, 16, pct);
    s_ms->sb_char(pbuf, &p, 16, '%');
    draw_str_center(x + w / 2, y + (h - 16) / 2, pbuf, C_WHITE, -1);
}

static void draw_chrome(const char *title, const char *footer, int active_step, bool is_maint) {
    s_g->clear(C_BLUE);
    /* Top title bar */
    s_g->fill_rect(0, 0, VGA12_W, 34, C_BLACK);
    s_g->hline(0, 34, VGA12_W, C_LCYAN);
    draw_str(16, 9, title, C_WHITE, -1);
    draw_str(VGA12_W - 144, 9, "Build " BF64_BUILD_STR, C_LGRAY, -1);

    /* Left sidebar */
    s_g->fill_rect(0, 35, 164, VGA12_H - 65, C_BLACK);
    s_g->fill_rect(164, 35, 2, VGA12_H - 65, C_DGRAY);

    if (!is_maint) {
        static const char *const k_steps[4] = {
            "1. Install & Tour",
            "2. Terminal Color",
            "3. System Options",
            "4. Ready"
        };
        draw_str(14, 54, "SETUP STAGE 2", C_LCYAN, -1);
        s_g->hline(14, 74, 136, C_DGRAY);
        for (int i = 0; i < 4; i++) {
            int sy = 92 + i * 38;
            if (i == active_step) {
                s_g->fill_rect(8, sy - 6, 148, 28, C_BLUE);
                draw_rect_border(8, sy - 6, 148, 28, C_LCYAN);
                draw_str(14, sy, k_steps[i], C_YELLOW, -1);
            } else if (i < active_step) {
                draw_str(14, sy, k_steps[i], C_LGREEN, -1);
            } else {
                draw_str(14, sy, k_steps[i], C_LGRAY, -1);
            }
        }
    } else {
        draw_str(14, 54, "MAINTENANCE", C_LCYAN, -1);
        s_g->hline(14, 74, 136, C_DGRAY);
        draw_str(14, 92,  "Setup Media", C_WHITE, -1);
        draw_str(14, 112, "Detected", C_LGREEN, -1);
        draw_str(14, 148, "Choose an", C_LGRAY, -1);
        draw_str(14, 166, "action on", C_LGRAY, -1);
        draw_str(14, 184, "the right.", C_LGRAY, -1);
    }

    /* Main card container with subtle drop shadow */
    s_g->fill_rect(184, 52, 446, 388, C_BLACK);
    s_g->fill_rect(180, 48, 446, 388, C_WHITE);
    draw_rect_border(180, 48, 446, 388, C_DGRAY);

    /* Bottom footer bar */
    s_g->fill_rect(0, VGA12_H - 30, VGA12_W, 30, C_BLACK);
    s_g->hline(0, VGA12_H - 30, VGA12_W, C_DGRAY);
    draw_str(14, VGA12_H - 22, footer, C_LGRAY, -1);
}

static void present_with_cursor(const MouseState *ms) {
    if (s_mouse && ms && ms->present) {
        s_mouse->draw_cursor_gfx(ms->x, ms->y);
    }
    s_g->flip();
}

static uint16_t poll_input(MouseState *ms) {
    if (s_mouse) s_mouse->poll(ms);
    else s_ms->memset(ms, 0, sizeof(*ms));
    uint16_t k = 0;
    if (s_host->kbd_try_getkey) {
        (void)s_host->kbd_try_getkey(&k);
    }
    return k;
}

static void idle_wait_slice(void) {
    uint32_t t0 = s_host->get_ticks ? s_host->get_ticks() : 0U;
    if (s_host->sched_sleep_ticks) s_host->sched_sleep_ticks(3U);
    else if (s_host->sched_yield)  s_host->sched_yield();
    if (s_host->k_delay_ms && s_host->get_ticks && s_host->get_ticks() == t0) {
        s_host->k_delay_ms(8U);
    }
}

/* =========================================================================
 * Stage 2 Step 1: Extract BF64ATLAS.PKG + Interactive OS Tour Simultaneously
 * ========================================================================= */

typedef struct {
    const char *heading;
    const char *lines[7];
} TourSlide;

static const TourSlide k_tour_slides[4] = {
    {
        "Welcome to BF64 Atlas",
        {
            "A modular 32-bit operating system built for speed:",
            " - Preemptive 250 Hz stride scheduler & idle HLT",
            " - Four independent virtual terminals (Alt+F1..F4)",
            " - Automatic task watchdog & fault isolation",
            " - Native PS/2 mouse and scroll wheel support",
            " - Clean separation of kernel, shell, and tools",
            ""
        }
    },
    {
        "Unified BFFS Storage & RAMDISK",
        {
            "Fast, resilient storage designed for BF64 Atlas:",
            " - 4 KB clusters with 24-character file names",
            " - Three-tier access protection (KERN > SYS > USR)",
            " - Background cache worker for smooth browsing",
            " - RAMDISK mounts any drive to RAM (AR: - ZR:)",
            "   for instant floppy and disk access",
            ""
        }
    },
    {
        "Built-in Applications & Manual",
        {
            "Everything you need is ready right after Setup:",
            " - BASIC: Graphics (Mode 13h/12h), RTC & Editor",
            " - HTML & HELP: 640x480 UTF-8 document viewer",
            "   with a 20-chapter manual (press Tab for TOC)",
            " - FM: Visual File Manager & drive browser",
            " - TASK, EDIT, BF, SETTINGS, FORMAT & DEFRAG",
            ""
        }
    },
    {
        "Simple Maintenance Anytime",
        {
            "Keep your installation healthy with one command:",
            " - Insert the BF64 Atlas Setup disk and run:",
            "     RUN A:",
            " - Repair missing or damaged system files",
            " - Update seamlessly to newer builds",
            " - User files, settings & C:\\APPS stay intact",
            ""
        }
    }
};

static bool run_stage2_extract_and_tour(void) {
    uint8_t *pkg = NULL;
    uint32_t pkg_sz = 0U;
    uint16_t pkg_cnt = 0U;
    bool pkg_ok = s_host->fs_pkg_load_from_c &&
                  s_host->fs_pkg_load_from_c(&pkg, &pkg_sz, &pkg_cnt);

    uint16_t cur = 0U;
    bool done_extract = (!pkg_ok || pkg_cnt == 0U);
    bool extract_err = !pkg_ok;
    char cur_file[32];
    cur_file[0] = 0;

    int slide = 0;
    uint32_t last_auto_tick = s_host->get_ticks ? s_host->get_ticks() : 0U;
    bool user_nav = false;

    const Rect btn_prev = { 196, 314, 96, 28 };
    const Rect btn_next = { 300, 314, 96, 28 };
    const Rect btn_cont = { 490, 396, 122, 30 };

    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool dirty = true;

    for (;;) {
        /* Extract 1 file per iteration so UI, mouse, and tour stay responsive */
        if (!done_extract && pkg && cur < pkg_cnt) {
            bool skp = false;
            if (!s_host->fs_pkg_extract_entry(pkg, pkg_sz, cur, false, cur_file, &skp)) {
                extract_err = true;
                done_extract = true;
            } else {
                cur++;
                if (cur >= pkg_cnt) {
                    done_extract = true;
                    if (s_host->fs_delete_system_file) {
                        (void)s_host->fs_delete_system_file("BF64ATLAS", "PKG");
                    }
                }
            }
            dirty = true;
        }

        /* Auto-advance tour slide every ~6 seconds if user hasn't manually navigated */
        if (!user_nav && s_host->get_ticks) {
            uint32_t now = s_host->get_ticks();
            if ((uint32_t)(now - last_auto_tick) >= (SCHED_HZ * 6U)) {
                last_auto_tick = now;
                slide = (slide + 1) & 3;
                dirty = true;
            }
        }

        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;

        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;
        if (k == KEY_LEFT || (click && pt_in(ms.x, ms.y, btn_prev))) {
            slide = (slide + 3) & 3;
            user_nav = true;
            dirty = true;
        } else if (k == KEY_RIGHT || (click && pt_in(ms.x, ms.y, btn_next))) {
            slide = (slide + 1) & 3;
            user_nav = true;
            dirty = true;
        } else if (done_extract && (k == KEY_ENTER || k == ' ' || (click && pt_in(ms.x, ms.y, btn_cont)))) {
            if (pkg && s_heap) s_heap->free(pkg);
            return !extract_err;
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " Setup - Stage 2",
                        done_extract ? "LEFT/RIGHT=Tour   ENTER/Click=Continue to Personalization"
                                     : "Extracting BF64ATLAS.PKG... Browse Tour with LEFT/RIGHT or Mouse",
                        0, false);

            /* Tour card */
            const TourSlide *ts = &k_tour_slides[slide];
            draw_str(196, 62, ts->heading, C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);
            for (int i = 0; i < 7; i++) {
                if (ts->lines[i][0]) draw_str(196, 94 + i * 24, ts->lines[i], C_BLACK, -1);
            }

            /* Tour navigation + slide indicator */
            draw_button(btn_prev, "< Prev", false, false);
            draw_button(btn_next, "Next >", false, false);
            char pind[16] = "Slide 1 / 4";
            pind[6] = (char)('1' + slide);
            draw_str(414, 320, pind, C_DGRAY, -1);

            /* Extraction progress panel */
            s_g->hline(196, 352, 414, C_LGRAY);
            if (extract_err) {
                draw_str(196, 360, "ERROR: Failed to extract BF64ATLAS.PKG!", C_RED, -1);
            } else if (done_extract) {
                draw_str(196, 360, "Extraction complete! All OS modules verified.", C_GREEN, -1);
            } else {
                char msg[52];
                int mp = 0; msg[0] = 0;
                s_ms->sb_append(msg, &mp, 52, "Extracting: ");
                s_ms->sb_append(msg, &mp, 52, cur_file[0] ? cur_file : "BF64ATLAS.PKG");
                draw_str(196, 360, msg, C_BLACK, -1);
            }
            draw_progress_bar(196, 396, 282, 30, cur, pkg_cnt ? pkg_cnt : 1U);
            draw_button(btn_cont, done_extract ? "Continue >" : "Wait...", done_extract, true);

            present_with_cursor(&ms);
            dirty = false;
        } else if (done_extract) {
            idle_wait_slice();
        }
    }
}

/* =========================================================================
 * Stage 2 Step 2: Terminal Color Personalization (Presets + Custom BG/FG)
 * ========================================================================= */

typedef struct {
    const char *name;
    uint8_t     bg;
    uint8_t     fg;
} TermPreset;

static const TermPreset k_term_presets[5] = {
    { "Classic",  C_BLUE,  C_LBLUE  },
    { "Extended", C_BLACK, C_WHITE  },
    { "Amber",    C_BLACK, C_YELLOW },
    { "Matrix",   C_BLACK, C_LGREEN },
    { "Ocean",    C_BLUE,  C_LCYAN  }
};

static void run_stage2_terminal_colors(uint8_t *io_bg, uint8_t *io_fg) {
    uint8_t bg = *io_bg & 0x07U;
    uint8_t fg = *io_fg & 0x0FU;
    if (bg == fg) fg = (bg == C_BLACK) ? C_WHITE : C_YELLOW;

    const Rect btn_next = { 494, 396, 118, 30 };
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool dirty = true;

    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k >= '1' && k <= '5') {
            int idx = (int)(k - '1');
            bg = k_term_presets[idx].bg;
            fg = k_term_presets[idx].fg;
            dirty = true;
        } else if (k == KEY_UP) {
            bg = (uint8_t)((bg + 7U) & 7U);
            if (bg == fg) bg = (uint8_t)((bg + 7U) & 7U);
            dirty = true;
        } else if (k == KEY_DOWN) {
            bg = (uint8_t)((bg + 1U) & 7U);
            if (bg == fg) bg = (uint8_t)((bg + 1U) & 7U);
            dirty = true;
        } else if (k == KEY_LEFT) {
            fg = (uint8_t)((fg + 15U) & 15U);
            if (fg == bg) fg = (uint8_t)((fg + 15U) & 15U);
            dirty = true;
        } else if (k == KEY_RIGHT) {
            fg = (uint8_t)((fg + 1U) & 15U);
            if (fg == bg) fg = (uint8_t)((fg + 1U) & 15U);
            dirty = true;
        } else if (k == KEY_ENTER || (click && pt_in(ms.x, ms.y, btn_next))) {
            *io_bg = bg;
            *io_fg = fg;
            return;
        }

        if (click) {
            /* Preset buttons */
            for (int i = 0; i < 5; i++) {
                Rect pr = { 196 + i * 84, 96, 78, 26 };
                if (pt_in(ms.x, ms.y, pr)) {
                    bg = k_term_presets[i].bg;
                    fg = k_term_presets[i].fg;
                    dirty = true;
                }
            }
            /* Background swatches (8 colors) */
            for (int c = 0; c < 8; c++) {
                Rect sr = { 196 + c * 26, 158, 22, 22 };
                if (pt_in(ms.x, ms.y, sr) && (uint8_t)c != fg) {
                    bg = (uint8_t)c;
                    dirty = true;
                }
            }
            /* Foreground swatches (2 rows x 8 colors) */
            for (int c = 0; c < 16; c++) {
                Rect sr = { 196 + (c & 7) * 26, 214 + (c >> 3) * 26, 22, 22 };
                if (pt_in(ms.x, ms.y, sr) && (uint8_t)c != bg) {
                    fg = (uint8_t)c;
                    dirty = true;
                }
            }
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " Setup - Stage 2",
                        "1-5=Preset   UP/DOWN=BG   LEFT/RIGHT=FG   Click Swatch   ENTER=Next",
                        1, false);

            draw_str(196, 62, "Personalize Terminal Colors", C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            for (int i = 0; i < 5; i++) {
                Rect pr = { 196 + i * 84, 96, 78, 26 };
                bool match = (bg == k_term_presets[i].bg && fg == k_term_presets[i].fg);
                draw_button(pr, k_term_presets[i].name, match, false);
            }

            /* Left column: BG & FG swatches */
            draw_str(196, 136, "Background (0-7):", C_BLACK, -1);
            for (int c = 0; c < 8; c++) {
                int sx = 196 + c * 26, sy = 158;
                s_g->fill_rect(sx, sy, 22, 22, (uint8_t)c);
                draw_rect_border(sx, sy, 22, 22, ((uint8_t)c == bg) ? C_YELLOW : C_DGRAY);
                if ((uint8_t)c == bg) draw_rect_border(sx + 1, sy + 1, 20, 20, C_WHITE);
            }

            draw_str(196, 192, "Text Color (0-15):", C_BLACK, -1);
            for (int c = 0; c < 16; c++) {
                int sx = 196 + (c & 7) * 26, sy = 214 + (c >> 3) * 26;
                s_g->fill_rect(sx, sy, 22, 22, (uint8_t)c);
                draw_rect_border(sx, sy, 22, 22, ((uint8_t)c == fg) ? C_YELLOW : C_DGRAY);
                if ((uint8_t)c == fg) draw_rect_border(sx + 1, sy + 1, 20, 20, C_BLACK);
            }

            /* Right column: Live Terminal Preview */
            draw_str(420, 136, "Live Preview:", C_BLACK, -1);
            s_g->fill_rect(420, 158, 192, 132, bg);
            draw_rect_border(420, 158, 192, 132, C_DGRAY);
            draw_str(428, 168, "BF64 Atlas",      fg, bg);
            draw_str(428, 188, "C:\\> DIR",        fg, bg);
            draw_str(428, 208, "SYSTEM   <DIR>",   fg, bg);
            draw_str(428, 228, "TOOL     <DIR>",   fg, bg);
            draw_str(428, 248, "C:\\> _",          fg, bg);

            draw_str(196, 316, "Colors can be changed anytime in SETTINGS.", C_DGRAY, -1);
            draw_button(btn_next, "Next >", true, true);

            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

/* =========================================================================
 * Stage 2 Step 3: System Options (Graphics Blit, BF VM, BASIC Cache)
 * ========================================================================= */

static bool run_stage2_options(uint8_t *io_vga12, uint8_t *io_bf, uint8_t *io_bas) {
    int sel = 0;
    const Rect btn_back = { 196, 396, 100, 30 };
    const Rect btn_next = { 494, 396, 118, 30 };

    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool dirty = true;

    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_UP)        { sel = (sel + 2) % 3; dirty = true; }
        else if (k == KEY_DOWN) { sel = (sel + 1) % 3; dirty = true; }
        else if (k == KEY_LEFT || k == KEY_RIGHT || k == ' ') {
            if (sel == 0) *io_vga12 ^= 1U;
            else if (sel == 1) *io_bf ^= 1U;
            else *io_bas ^= 1U;
            dirty = true;
        } else if (k == KEY_ESC || k == KEY_BS || (click && pt_in(ms.x, ms.y, btn_back))) {
            return false;
        } else if (k == KEY_ENTER || (click && pt_in(ms.x, ms.y, btn_next))) {
            return true;
        }

        if (click) {
            for (int r = 0; r < 3; r++) {
                Rect rr = { 196, 104 + r * 72, 414, 56 };
                if (pt_in(ms.x, ms.y, rr)) {
                    sel = r;
                    if (r == 0) *io_vga12 ^= 1U;
                    else if (r == 1) *io_bf ^= 1U;
                    else *io_bas ^= 1U;
                    dirty = true;
                }
            }
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " Setup - Stage 2",
                        "UP/DOWN=Select   SPACE/Click=Toggle   ESC=Back   ENTER=Next",
                        2, false);

            draw_str(196, 62, "System Performance & Display Options", C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            const char *titles[3] = {
                "Graphics Display Mode (VGA 640x480):",
                "BF Execution Engine (.BFC Cache):",
                "BASIC Runtime Engine (.BSC Cache):"
            };
            const char *vals[3] = {
                *io_vga12 ? "Full Frame Copy (Recommended)"    : "Dirty Region Blit (Low Bandwidth)",
                *io_bf    ? "Cached Bytecode (.BFC)"           : "Standard Interpreter (Default)",
                *io_bas   ? "Cached Bytecode (.BSC)"           : "Standard Interpreter (Default)"
            };

            for (int r = 0; r < 3; r++) {
                int ry = 104 + r * 72;
                s_g->fill_rect(196, ry, 414, 56, (r == sel) ? C_LCYAN : C_LGRAY);
                draw_rect_border(196, ry, 414, 56, (r == sel) ? C_BLUE : C_DGRAY);
                draw_str(208, ry + 8,  titles[r], C_BLACK, -1);
                draw_str(208, ry + 30, vals[r],   C_BLUE,  -1);
            }

            draw_button(btn_back, "< Back", false, false);
            draw_button(btn_next, "Next >", true, true);
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

/* =========================================================================
 * Stage 2 Step 4: Finish -> Enter OS.SYS + TERMINAL.SYS
 * ========================================================================= */

static void run_stage2_finish(uint8_t bg, uint8_t fg, uint8_t vga12, uint8_t bf, uint8_t bas) {
    const Rect btn_start = { 430, 392, 182, 34 };
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool dirty = true;

    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_ENTER || k == ' ' || (click && pt_in(ms.x, ms.y, btn_start))) {
            return;
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " Setup - Complete",
                        "Press ENTER or click [Start BF64 Atlas] to launch the system",
                        3, false);

            draw_str(196, 62, "BF64 Atlas Setup is Complete!", C_GREEN, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            draw_str(196, 102, "Your system is configured and ready to use:", C_BLACK, -1);
            draw_str(196, 134, "* All system modules installed & verified", C_BLACK, -1);
            draw_str(196, 160, vga12 ? "* Display : Full Frame Copy (Recommended)"
                                     : "* Display : Dirty Region Blit", C_BLACK, -1);
            draw_str(196, 186, bf    ? "* BF Engine: Cached Bytecode (.BFC)"
                                     : "* BF Engine: Standard Interpreter", C_BLACK, -1);
            draw_str(196, 212, bas   ? "* BASIC    : Cached Bytecode (.BSC)"
                                     : "* BASIC    : Standard Interpreter", C_BLACK, -1);

            draw_str(196, 248, "Selected Terminal Appearance:", C_BLACK, -1);
            s_g->fill_rect(196, 272, 220, 46, bg);
            draw_rect_border(196, 272, 220, 46, C_DGRAY);
            draw_str(206, 287, "C:\\> Welcome to BF64!", fg, bg);

            draw_str(196, 344, "Click below to enter BF64 Atlas.", C_DGRAY, -1);
            draw_button(btn_start, "Start BF64 Atlas", true, true);
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

/* =========================================================================
 * Maintenance Mode (RUN A: / RUN B: from inside OS.SYS -> Repair / Update)
 * ========================================================================= */

static void fmt_ver_str(const Bf64VerStamp *v, char *out, int max_len) {
    int p = 0; out[0] = 0;
    if (v->major >= 3U) {
        s_ms->sb_append(out, &p, max_len, "Build ");
    } else {
        s_ms->sb_char(out, &p, max_len, 'v');
        s_ms->sb_u32(out, &p, max_len, v->major);
        s_ms->sb_char(out, &p, max_len, '.');
        s_ms->sb_u32(out, &p, max_len, v->minor);
        s_ms->sb_append(out, &p, max_len, " Build ");
    }
    s_ms->sb_u32(out, &p, max_len, v->build_year);
    s_ms->sb_char(out, &p, max_len, '.');
    uint32_t seq = v->build_seq;
    for (uint32_t div = 10000U; div >= 10U; div /= 10U) {
        if (seq < div) s_ms->sb_char(out, &p, max_len, '0');
    }
    s_ms->sb_u32(out, &p, max_len, seq);
}

static void run_maint_execute(uint8_t fdev, bool repair_only) {
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));

    draw_chrome(BF64_OS_NAME " Maintenance",
                "Please wait... Reading Setup media", 0, true);
    draw_str(196, 62, repair_only ? "Repairing System Files..." : "Updating BF64 Atlas...", C_BLUE, -1);
    s_g->hline(196, 82, 414, C_LGRAY);
    draw_str(196, 120, "Reading KERNEL.SYS & BF64ATLAS.PKG from floppy...", C_BLACK, -1);
    draw_progress_bar(196, 180, 414, 30, 0U, 100U);
    present_with_cursor(&ms);

    uint32_t checked = 0U, written = 0U, skipped = 0U;
    bool ok = true;

    /* 1. Kernel check/update */
    if (s_host->fs_maint_update_kernel_from_floppy) {
        bool kskip = false;
        ok = s_host->fs_maint_update_kernel_from_floppy(fdev, repair_only, &kskip);
        checked++;
        if (kskip) skipped++;
        else if (ok) written++;
    }

    /* 2. Load PKG1 from floppy and apply */
    uint8_t *pkg = NULL;
    uint32_t pkg_sz = 0U;
    uint16_t pkg_cnt = 0U;
    if (ok && s_host->fs_pkg_load_from_floppy) {
        ok = s_host->fs_pkg_load_from_floppy(fdev, &pkg, &pkg_sz, &pkg_cnt);
    } else {
        ok = false;
    }

    if (ok && pkg) {
        for (uint16_t i = 0; i < pkg_cnt; i++) {
            char fname[32];
            bool skp = false;
            if (!s_host->fs_pkg_extract_entry(pkg, pkg_sz, i, repair_only, fname, &skp)) {
                ok = false;
                break;
            }
            checked++;
            if (skp) skipped++;
            else written++;

            draw_chrome(BF64_OS_NAME " Maintenance",
                        repair_only ? "Verifying and repairing system modules..."
                                    : "Updating system modules from Setup floppy...",
                        0, true);
            draw_str(196, 62, repair_only ? "Repairing System Files..." : "Updating BF64 Atlas...", C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);
            char msg[52];
            int mp = 0; msg[0] = 0;
            s_ms->sb_append(msg, &mp, 52, skp ? "Verified OK: " : (repair_only ? "Repaired: " : "Updated: "));
            s_ms->sb_append(msg, &mp, 52, fname);
            draw_str(196, 120, msg, C_BLACK, -1);
            draw_progress_bar(196, 180, 414, 30, (uint32_t)i + 1U, (uint32_t)pkg_cnt);
            present_with_cursor(&ms);
        }
    }
    if (pkg && s_heap) s_heap->free(pkg);

    /* Result screen */
    const Rect btn_done = { 462, 392, 150, 32 };
    bool dirty = true;
    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;
        if (k == KEY_ENTER || k == KEY_ESC || k == ' ' || (click && pt_in(ms.x, ms.y, btn_done))) {
            return;
        }
        if (dirty) {
            draw_chrome(BF64_OS_NAME " Maintenance - Result",
                        "Press ENTER/ESC or click [Return to OS]", 0, true);
            draw_str(196, 62, ok ? (repair_only ? "System Repair Complete" : "System Update Complete")
                                 : "Maintenance Error", ok ? C_GREEN : C_RED, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            if (ok) {
                char s1[64], s2[64];
                int p = 0; s1[0] = 0;
                s_ms->sb_append(s1, &p, 64, "Checked: ");
                s_ms->sb_u32(s1, &p, 64, checked);
                s_ms->sb_append(s1, &p, 64, "   Written: ");
                s_ms->sb_u32(s1, &p, 64, written);
                s_ms->sb_append(s1, &p, 64, "   Intact: ");
                s_ms->sb_u32(s1, &p, 64, skipped);

                p = 0; s2[0] = 0;
                s_ms->sb_append(s2, &p, 64, "C:\\APPS and all user files were preserved.");
                draw_str(196, 118, s1, C_BLACK, -1);
                draw_str(196, 148, s2, C_BLUE,  -1);
                if (!repair_only && written > 0U) {
                    draw_str(196, 186, "Tip: Reboot (REBOOT) to load the updated KERNEL.SYS.", C_DGRAY, -1);
                }
            } else {
                draw_str(196, 118, "Failed to read Setup floppy or write to C:.", C_RED, -1);
                draw_str(196, 148, "Check that the Setup floppy is inserted and retry.", C_BLACK, -1);
            }
            draw_button(btn_done, "Return to OS", true, true);
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

static char s_stage_phase[56];

static void draw_stage_update_progress(uint32_t cur, uint32_t tot) {
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    if (s_mouse) s_mouse->poll(&ms);
    draw_chrome(BF64_OS_NAME " Update - Staging",
                "Copying update package from Setup floppy to C:\\SYSTEM\\...", 0, true);
    draw_str(196, 62, "Staging Update Package...", C_BLUE, -1);
    s_g->hline(196, 82, 414, C_LGRAY);
    draw_str(196, 120, s_stage_phase[0] ? s_stage_phase : "Preparing update...", C_BLACK, -1);
    draw_str(196, 146, "User files, settings, and C:\\APPS will be preserved.", C_DGRAY, -1);
    draw_progress_bar(196, 184, 414, 30, cur, tot ? tot : 100U);
    present_with_cursor(&ms);
}

static void maint_stage_phase_cb(const char *msg) {
    int p = 0; s_stage_phase[0] = 0;
    s_ms->sb_append(s_stage_phase, &p, (int)sizeof(s_stage_phase), msg ? msg : "");
}

static void maint_stage_prog_cb(uint32_t cur, uint32_t tot) {
    draw_stage_update_progress(cur, tot);
}

static void run_maint_stage_update(uint8_t fdev) {
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    s_stage_phase[0] = 0;
    maint_stage_phase_cb("Reading Setup floppy...");
    draw_stage_update_progress(0U, 100U);

    bool ok = false;
    if (s_host->fs_stage_update_from_floppy) {
        ok = s_host->fs_stage_update_from_floppy(fdev, maint_stage_phase_cb, maint_stage_prog_cb);
    }

    const Rect btn_reboot = { 462, 392, 150, 32 };
    const Rect btn_later  = { 300, 392, 148, 32 };
    bool dirty = true;
    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (ok) {
            if (k == KEY_ENTER || k == ' ' || (click && pt_in(ms.x, ms.y, btn_reboot))) {
                s_g->leave();
                if (s_host->sys_reboot) s_host->sys_reboot();
                return;
            }
            if (k == KEY_ESC || (click && pt_in(ms.x, ms.y, btn_later))) {
                return;
            }
        } else {
            if (k == KEY_ENTER || k == KEY_ESC || k == ' ' || (click && pt_in(ms.x, ms.y, btn_reboot))) {
                return;
            }
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " Update - Staged",
                        ok ? "Remove floppy disk, then press ENTER / click [Reboot Now]"
                           : "Press ENTER/ESC or click [Return to OS]", 0, true);
            draw_str(196, 62, ok ? "Update Package Staged (Step 1 of 2)"
                                 : "Update Staging Failed", ok ? C_GREEN : C_RED, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            if (ok) {
                draw_str(196, 112, "Staged to C:\\SYSTEM\\:", C_BLACK, -1);
                draw_str(212, 134, "- KERNEL.SYS, SETUP2.SYS, BF64ATLAS.PKG", C_BLUE, -1);
                draw_str(196, 174, "Next Steps:", C_BLACK, -1);
                draw_str(212, 198, "1. Remove the Setup floppy from drive A:/B:.", C_BLACK, -1);
                draw_str(212, 220, "2. Reboot to unpack & apply the update in VGA.", C_BLACK, -1);
                draw_str(212, 242, "3. System will reboot once more into updated OS.", C_BLACK, -1);
                draw_str(196, 286, "All user files, settings & C:\\APPS are preserved.", C_GREEN, -1);
                draw_button(btn_later,  "Later (ESC)", false, false);
                draw_button(btn_reboot, "Reboot Now",  true,  true);
            } else {
                draw_str(196, 118, "Failed to stage update from Setup floppy.", C_RED, -1);
                draw_str(196, 148, "Check that the Setup floppy is inserted and retry.", C_BLACK, -1);
                draw_button(btn_reboot, "Return to OS", true, true);
            }
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

static void draw_update_chrome(const char *footer, int active_step) {
    s_g->clear(C_BLUE);
    s_g->fill_rect(0, 0, VGA12_W, 34, C_BLACK);
    s_g->hline(0, 34, VGA12_W, C_LCYAN);
    draw_str(16, 9, BF64_OS_NAME " - System Update", C_WHITE, -1);
    draw_str(VGA12_W - 144, 9, "Build " BF64_BUILD_STR, C_LGRAY, -1);

    s_g->fill_rect(0, 35, 164, VGA12_H - 65, C_BLACK);
    s_g->fill_rect(164, 35, 2, VGA12_H - 65, C_DGRAY);
    static const char *const k_usteps[3] = {
        "1. Stage Package",
        "2. Unpack & Apply",
        "3. Final Reboot"
    };
    draw_str(14, 54, "SYSTEM UPDATE", C_LCYAN, -1);
    s_g->hline(14, 74, 136, C_DGRAY);
    for (int i = 0; i < 3; i++) {
        int sy = 96 + i * 42;
        if (i == active_step) {
            s_g->fill_rect(8, sy - 6, 148, 28, C_BLUE);
            draw_rect_border(8, sy - 6, 148, 28, C_LCYAN);
            draw_str(14, sy, k_usteps[i], C_YELLOW, -1);
        } else if (i < active_step) {
            draw_str(14, sy, k_usteps[i], C_LGREEN, -1);
        } else {
            draw_str(14, sy, k_usteps[i], C_LGRAY, -1);
        }
    }

    s_g->fill_rect(184, 52, 446, 388, C_BLACK);
    s_g->fill_rect(180, 48, 446, 388, C_WHITE);
    draw_rect_border(180, 48, 446, 388, C_DGRAY);

    s_g->fill_rect(0, VGA12_H - 30, VGA12_W, 30, C_BLACK);
    s_g->hline(0, VGA12_H - 30, VGA12_W, C_DGRAY);
    draw_str(14, VGA12_H - 22, footer, C_LGRAY, -1);
}

static bool run_stage3_offline_update(void) {
    uint8_t *pkg = NULL;
    uint32_t pkg_sz = 0U;
    uint16_t pkg_cnt = 0U;
    bool loaded = s_host->fs_pkg_load_from_c &&
                  s_host->fs_pkg_load_from_c(&pkg, &pkg_sz, &pkg_cnt);

    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool ok = loaded && pkg_cnt > 0U;
    uint16_t cur = 0U;

    if (ok) {
        for (cur = 0U; cur < pkg_cnt; cur++) {
            char fname[32];
            bool skp = false;
            if (!s_host->fs_pkg_extract_entry(pkg, pkg_sz, cur, false, fname, &skp)) {
                ok = false;
                break;
            }
            if (s_mouse) s_mouse->poll(&ms);
            draw_update_chrome("Applying system update... Please do not power off.", 1);
            draw_str(196, 62, "Unpacking & Applying Update...", C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            char line[56];
            int lp = 0; line[0] = 0;
            s_ms->sb_append(line, &lp, 56, "Installing (");
            s_ms->sb_u32(line, &lp, 56, (uint32_t)cur + 1U);
            s_ms->sb_char(line, &lp, 56, '/');
            s_ms->sb_u32(line, &lp, 56, (uint32_t)pkg_cnt);
            s_ms->sb_append(line, &lp, 56, "): ");
            s_ms->sb_append(line, &lp, 56, fname);
            draw_str(196, 124, line, C_BLACK, -1);
            draw_str(196, 154, "Decompressing LZSS & verifying FNV-1a checksums...", C_DGRAY, -1);
            draw_progress_bar(196, 200, 414, 32, (uint32_t)cur + 1U, (uint32_t)pkg_cnt);
            draw_str(196, 260, "All user files, settings & C:\\APPS are preserved.", C_BLUE, -1);
            present_with_cursor(&ms);
        }
    }

    if (pkg && s_heap) s_heap->free(pkg);
    if (ok) {
        if (s_host->fs_delete_system_file) (void)s_host->fs_delete_system_file("BF64ATLAS", "PKG");
        if (s_host->fs_set_setup_stage)    s_host->fs_set_setup_stage(SETUP_STAGE_NONE);
    }

    /* Final Reboot screen */
    const Rect btn_reboot = { 462, 392, 150, 32 };
    bool dirty = true;
    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_ENTER || k == ' ' || (click && pt_in(ms.x, ms.y, btn_reboot))) {
            return ok;
        }

        if (dirty) {
            draw_update_chrome(ok ? "Press ENTER or click [Reboot Now] to start updated OS"
                                  : "Update failed. Press ENTER to reboot.", 2);
            draw_str(196, 62, ok ? "BF64 Atlas Update Complete!"
                                 : "Update Application Failed", ok ? C_GREEN : C_RED, -1);
            s_g->hline(196, 82, 414, C_LGRAY);

            if (ok) {
                draw_str(196, 118, "Updated to " BF64_VER_FULL, C_BLACK, -1);
                draw_str(196, 150, "All system modules were unpacked and verified.", C_BLUE, -1);
                draw_str(196, 180, "Temporary package C:\\SYSTEM\\BF64ATLAS.PKG removed.", C_DGRAY, -1);
                draw_str(196, 224, "A final reboot will now start the updated OS.", C_BLACK, -1);
                draw_progress_bar(196, 268, 414, 28, 100U, 100U);
            } else {
                draw_str(196, 118, "Could not unpack C:\\SYSTEM\\BF64ATLAS.PKG.", C_RED, -1);
                draw_str(196, 148, "Boot the Setup floppy to repair your installation.", C_BLACK, -1);
            }
            draw_button(btn_reboot, "Reboot Now", true, true);
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

static int ver_cmp(const Bf64VerStamp *a, const Bf64VerStamp *b) {
    if (a->major != b->major) return (a->major < b->major) ? -1 : 1;
    if (a->minor != b->minor) return (a->minor < b->minor) ? -1 : 1;
    if (a->build_year != b->build_year) return (a->build_year < b->build_year) ? -1 : 1;
    if (a->build_seq != b->build_seq) return (a->build_seq < b->build_seq) ? -1 : 1;
    return 0;
}

static void run_maint_uninstall(void) {
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    const Rect btn_cancel = { 286, 392, 148, 32 };
    const Rect btn_remove = { 446, 392, 166, 32 };
    int sel = 0; /* 0 = Cancel (safe default), 1 = Remove */
    bool dirty = true;
    bool confirmed = false;

    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_ESC || k == 'n' || k == 'N') return;
        if (k == KEY_LEFT || k == KEY_RIGHT || k == KEY_TAB) { sel = 1 - sel; dirty = true; }
        else if (k == 'y' || k == 'Y') { confirmed = true; break; }
        else if (k == KEY_ENTER || k == ' ') {
            if (sel == 1) { confirmed = true; break; }
            return;
        }
        if (click) {
            if (pt_in(ms.x, ms.y, btn_cancel)) return;
            if (pt_in(ms.x, ms.y, btn_remove)) { confirmed = true; break; }
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " - Remove BF64",
                        "LEFT/RIGHT=Select   Y/ENTER=Confirm   ESC=Cancel", 0, true);
            draw_str(196, 62, "Confirm: Remove BF64 Atlas", C_RED, -1);
            s_g->hline(196, 82, 414, C_RED);

            s_g->fill_rect(196, 102, 414, 126, C_LGRAY);
            draw_rect_border(196, 102, 414, 126, C_RED);
            draw_str(210, 116, "WARNING: This action cannot be undone!", C_RED, -1);
            draw_str(210, 144, "The MBR boot loader, KERNEL.SYS, and BFFS", C_BLACK, -1);
            draw_str(210, 166, "file system metadata on Hard Disk 0 (C:)", C_BLACK, -1);
            draw_str(210, 188, "will be permanently removed.", C_BLACK, -1);

            draw_str(196, 250, "Are you sure you want to remove BF64 Atlas?", C_BLACK, -1);

            draw_button(btn_cancel, "Cancel (ESC)", sel == 0, false);
            s_g->fill_rect(btn_remove.x, btn_remove.y, btn_remove.w, btn_remove.h,
                           (sel == 1) ? C_RED : C_LGRAY);
            draw_rect_border(btn_remove.x, btn_remove.y, btn_remove.w, btn_remove.h,
                             (sel == 1) ? C_YELLOW : C_RED);
            draw_str_center(btn_remove.x + btn_remove.w / 2, btn_remove.y + 8,
                            "Remove BF64", (sel == 1) ? C_WHITE : C_RED, -1);

            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }

    if (!confirmed) return;

    draw_chrome(BF64_OS_NAME " - Removing...",
                "Removing bootloader, kernel & file system from Hard Disk 0...", 0, true);
    draw_str(196, 62, "Removing BF64 Atlas...", C_RED, -1);
    s_g->hline(196, 82, 414, C_LGRAY);
    draw_str(196, 124, "Erasing MBR, KERNEL.SYS and BFFS superblock...", C_BLACK, -1);
    draw_progress_bar(196, 184, 414, 30, 50U, 100U);
    present_with_cursor(&ms);

    bool ok = s_host->fs_uninstall_hdd ? s_host->fs_uninstall_hdd(NULL) : false;

    const Rect btn_done = { 462, 392, 150, 32 };
    dirty = true;
    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_ENTER || k == ' ' || (click && pt_in(ms.x, ms.y, btn_done))) {
            if (ok) {
                s_g->leave();
                if (s_host->sys_reboot) s_host->sys_reboot();
            }
            return;
        }
        if (!ok && k == KEY_ESC) return;

        if (dirty) {
            draw_chrome(BF64_OS_NAME " - Remove BF64",
                        ok ? "Press ENTER or click [Reboot Now]"
                           : "Press ENTER/ESC to return to OS", 0, true);
            draw_str(196, 62, ok ? "BF64 Atlas Removed" : "Removal Failed",
                     ok ? C_GREEN : C_RED, -1);
            s_g->hline(196, 82, 414, C_LGRAY);
            if (ok) {
                draw_str(196, 120, "BF64 Atlas has been removed from Hard Disk 0.", C_BLACK, -1);
                draw_str(196, 150, "Please reboot your computer now.", C_BLUE, -1);
                draw_progress_bar(196, 194, 414, 28, 100U, 100U);
                draw_button(btn_done, "Reboot Now", true, true);
            } else {
                draw_str(196, 120, "Could not uninstall BF64 Atlas from C:.", C_RED, -1);
                draw_button(btn_done, "Return to OS", true, true);
            }
            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

static void run_maint_menu(uint8_t fdev) {
    Bf64VerStamp cur_v, flp_v;
    s_ms->memset(&cur_v, 0, sizeof(cur_v));
    s_ms->memset(&flp_v, 0, sizeof(flp_v));
    bool has_cur = s_host->fs_detect_installed_ver && s_host->fs_detect_installed_ver(3, 1U, &cur_v);
    bool has_flp = s_host->fs_probe_setup_floppy && s_host->fs_probe_setup_floppy(fdev, &flp_v);

    /* Option 1 mode: 0 = Repair (same build), 1 = Update (disk newer), -1 = Disabled (disk older) */
    int opt1_mode = 0;
    if (has_cur && has_flp) {
        int cmp = ver_cmp(&flp_v, &cur_v);
        if (cmp > 0)      opt1_mode = 1;
        else if (cmp < 0) opt1_mode = -1;
        else              opt1_mode = 0;
    }

    char cur_s[40] = "Installed  : (Unknown)";
    char flp_s[40] = "Setup Media: (Unknown)";
    if (has_cur) {
        int p = 0; cur_s[0] = 0;
        s_ms->sb_append(cur_s, &p, 40, "Installed  : ");
        char vs[28]; fmt_ver_str(&cur_v, vs, 28);
        s_ms->sb_append(cur_s, &p, 40, vs);
    }
    if (has_flp) {
        int p = 0; flp_s[0] = 0;
        s_ms->sb_append(flp_s, &p, 40, "Setup Media: ");
        char vs[28]; fmt_ver_str(&flp_v, vs, 28);
        s_ms->sb_append(flp_s, &p, 40, vs);
    }

    int sel = (opt1_mode >= 0) ? 0 : 2; /* 0 = Opt1, 1 = Remove BF64, 2 = Cancel */
    const Rect r_opt[3] = {
        { 196, 174, 414, 64 },
        { 196, 250, 414, 64 },
        { 196, 336, 160, 34 }
    };

    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    bool dirty = true;

    for (;;) {
        int16_t prev_x = ms.x, prev_y = ms.y;
        uint16_t k = poll_input(&ms);
        if (ms.x != prev_x || ms.y != prev_y) dirty = true;
        bool click = (ms.pressed & MOUSE_BTN_LEFT) != 0U;

        if (k == KEY_UP) {
            sel = (sel + 2) % 3;
            if (sel == 0 && opt1_mode < 0) sel = 2;
            dirty = true;
        } else if (k == KEY_DOWN) {
            sel = (sel + 1) % 3;
            if (sel == 0 && opt1_mode < 0) sel = 1;
            dirty = true;
        } else if (k == KEY_ESC) {
            return;
        } else if (k == '1' && opt1_mode >= 0) {
            if (opt1_mode == 0) run_maint_execute(fdev, true);
            else                run_maint_stage_update(fdev);
            return;
        } else if (k == '2') {
            run_maint_uninstall();
            return;
        } else if (k == KEY_ENTER || k == ' ') {
            if (sel == 0 && opt1_mode >= 0) {
                if (opt1_mode == 0) run_maint_execute(fdev, true);
                else                run_maint_stage_update(fdev);
            } else if (sel == 1) {
                run_maint_uninstall();
            }
            return;
        }

        if (click) {
            if (opt1_mode >= 0 && pt_in(ms.x, ms.y, r_opt[0])) {
                if (opt1_mode == 0) run_maint_execute(fdev, true);
                else                run_maint_stage_update(fdev);
                return;
            }
            if (pt_in(ms.x, ms.y, r_opt[1])) { run_maint_uninstall(); return; }
            if (pt_in(ms.x, ms.y, r_opt[2])) { return; }
        }

        if (dirty) {
            draw_chrome(BF64_OS_NAME " - Setup Maintenance",
                        "UP/DOWN=Select   ENTER/Click=Run   ESC=Cancel", 0, true);

            draw_str(196, 62, "BF64 Atlas Setup Media Detected", C_BLUE, -1);
            s_g->hline(196, 82, 414, C_LGRAY);
            draw_str(196, 98,  cur_s, C_BLACK, -1);
            draw_str(196, 120, flp_s, (opt1_mode < 0) ? C_RED : C_GREEN, -1);
            draw_str(196, 146, (opt1_mode < 0)
                               ? "Older Setup disk detected (Update/Repair disabled)."
                               : "Choose a maintenance action:",
                     (opt1_mode < 0) ? C_RED : C_DGRAY, -1);

            /* Card 1: Repair (same), Update (newer), or Disabled (older) */
            if (opt1_mode < 0) {
                s_g->fill_rect(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, C_LGRAY);
                draw_rect_border(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, C_DGRAY);
                draw_str(210, 184, "[1] Update / Repair (Unavailable)", C_DGRAY, -1);
                draw_str(210, 208, "Setup disk is older than the installed build.", C_DGRAY, -1);
            } else if (opt1_mode == 1) {
                s_g->fill_rect(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, (sel == 0) ? C_LCYAN : C_LGRAY);
                draw_rect_border(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, (sel == 0) ? C_BLUE : C_DGRAY);
                draw_str(210, 184, "[1] Update BF64 Atlas", C_BLACK, -1);
                draw_str(210, 208, "Stages update, restarts to apply, then reboots.", C_BLUE, -1);
            } else {
                s_g->fill_rect(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, (sel == 0) ? C_LCYAN : C_LGRAY);
                draw_rect_border(r_opt[0].x, r_opt[0].y, r_opt[0].w, r_opt[0].h, (sel == 0) ? C_BLUE : C_DGRAY);
                draw_str(210, 184, "[1] Repair BF64 Atlas", C_BLACK, -1);
                draw_str(210, 208, "Verifies integrity and restores missing files.", C_BLUE, -1);
            }

            /* Card 2: Remove BF64 */
            s_g->fill_rect(r_opt[1].x, r_opt[1].y, r_opt[1].w, r_opt[1].h, (sel == 1) ? C_LCYAN : C_LGRAY);
            draw_rect_border(r_opt[1].x, r_opt[1].y, r_opt[1].w, r_opt[1].h, (sel == 1) ? C_RED : C_DGRAY);
            draw_str(210, 260, "[2] Remove BF64 Atlas", C_RED, -1);
            draw_str(210, 284, "Removes system files and boot loader from C:.", C_BLACK, -1);

            /* Cancel button */
            draw_button(r_opt[2], "Cancel (ESC)", sel == 2, false);

            present_with_cursor(&ms);
            dirty = false;
        } else {
            idle_wait_slice();
        }
    }
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host  = host;
    s_g     = (const Vga12PakApi *)host->pak_reg->get("vga12.pak");
    s_kbd   = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_mouse = (const MousePakApi *)host->pak_reg->get("mouse.pak");
    s_ms    = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap  = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_g || !s_kbd || !s_ms) return -2;

    if (!s_g->enter()) return -3;
    s_font = s_g->font_8x16();
    if (!s_font) {
        s_g->leave();
        return -4;
    }

    if (s_mouse && s_mouse->is_present()) {
        s_mouse->set_bounds(VGA12_W, VGA12_H);
    }
    s_kbd->flush();

    char mode_ch = args ? s_ms->toupper(args[0]) : 'S';
    int rc = 0;
    if (mode_ch == 'M') {
        uint8_t fdev = DEV_FLOPPY_A;
        const char *p = args;
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
        if (s_ms->toupper(*p) == 'B') fdev = DEV_FLOPPY_B;
        run_maint_menu(fdev);
    } else if (mode_ch == 'U') {
        if (!run_stage3_offline_update()) rc = -5;
    } else {
        /* Stage 2: Extract + Tour -> Personalize -> Options -> Ready */
        bool ok = run_stage2_extract_and_tour();
        if (ok) {
            uint8_t bg = C_BLUE, fg = C_LBLUE;
            if (host->shell_attr && *host->shell_attr != 0U) {
                bg = (uint8_t)((*host->shell_attr >> 4) & 0x07U);
                fg = (uint8_t)(*host->shell_attr & 0x0FU);
            } else if (host->shell_mode && *host->shell_mode != 0U) {
                bg = C_BLACK; fg = C_WHITE;
            }
            uint8_t vga12 = host->vga12_full_copy ? *host->vga12_full_copy : 1U;
            uint8_t bf    = host->vm_opt_mode     ? *host->vm_opt_mode     : 0U;
            uint8_t bas   = host->basic_opt_mode  ? *host->basic_opt_mode  : 0U;

            for (;;) {
                run_stage2_terminal_colors(&bg, &fg);
                if (run_stage2_options(&vga12, &bf, &bas)) break;
            }
            run_stage2_finish(bg, fg, vga12, bf, bas);

            if (host->shell_attr)      *host->shell_attr      = (uint8_t)(((bg & 0x07U) << 4) | (fg & 0x0FU));
            if (host->shell_mode)      *host->shell_mode      = (bg == C_BLACK) ? 1U : 0U;
            if (host->vga12_full_copy) *host->vga12_full_copy = vga12;
            if (host->vm_opt_mode)     *host->vm_opt_mode     = bf;
            if (host->basic_opt_mode)  *host->basic_opt_mode  = bas;
            if (host->fs_save_os_cfg)  host->fs_save_os_cfg();
            if (host->fs_set_setup_stage) host->fs_set_setup_stage(SETUP_STAGE_NONE);
        }
    }

    s_g->leave();
    s_kbd->flush();
    return rc;
}
