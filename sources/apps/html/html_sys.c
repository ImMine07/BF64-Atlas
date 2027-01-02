#ifndef BF64_HOST_TEST
#include "../../bf64.h"
#else
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "bf64.h"
#endif

/* =========================================================================
 * BF64 Atlas b3.0 - Phase 10.1: HTML.SYS (C:\TOOL\HTML.SYS)
 *   - UTF-8 HTML Reader (English + Symbols/Special Chars; Korean later)
 *   - VGA Mode 12h (640x480x16) via vga12.pak with tag-based font scaling:
 *       h1 (24x48), h2 (16x32), h3 (12x24), h4/p (8x16), h5/h6/small (8x8)
 *   - Hyperlinks, #anchor jumps, Backspace history, F1 Info, F3 Open,
 *     and built-in UTF-8 test HTML documents (@demo / @page2)
 * ========================================================================= */

#ifndef BF64_HOST_TEST
const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "HTML.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};
#endif


#include "html_core.h"
/* =========================================================================
 * Built-in Embedded Test HTML Documents (@demo & @page2)
 * ========================================================================= */

static const char k_builtin_demo_htm[] =
    "\xEF\xBB\xBF"
    "<!DOCTYPE html>\n"
    "<html>\n"
    "<head><title>BF64 Atlas HTML Viewer</title></head>\n"
    "<body>\n"
    "<h1>BF64 Atlas HTML Viewer</h1>\n"
    "<p><b>HTML.SYS</b> renders UTF-8 documents natively in <i>VGA Mode 12h (640&times;480, 16 colors)</i>. "
    "Click links or use <u>Tab</u> &amp; <u>Enter</u> to navigate, and scroll with the mouse wheel or arrow keys.</p>\n"
    "<p>Quick jump: <a href=\"#symbols\">Unicode Symbols &rarr;</a> | "
    "<a href=\"#table\">Typography Reference &rarr;</a> | "
    "<a href=\"@page2\">Navigation Guide &raquo;</a></p>\n"
    "<hr>\n"
    "<h2>Heading Level 2 (16&times;32)</h2>\n"
    "<h3>Heading Level 3 (12&times;24)</h3>\n"
    "<h4>Heading Level 4 (8&times;16)</h4>\n"
    "<h5>Heading Level 5 (8&times;8 Bold)</h5>\n"
    "<h6>Heading Level 6 (8&times;8 Gray)</h6>\n"
    "<p>Regular body text with <small>small caption text (8&times;8)</small>, "
    "<b>bold emphasis</b>, <i>italic slant</i>, <u>underlined text</u>, and "
    "<code>inline code()</code>.</p>\n"
    "<blockquote>&ldquo;BF64 Atlas combines a 32-bit protected-mode kernel, "
    "fair preemptive multitasking, and native VGA graphics on a single 1.44 MB disk.&rdquo;</blockquote>\n"
    "<h3>Supported Document Features</h3>\n"
    "<ul>\n"
    "  <li>UTF-8 BOM &amp; 1&ndash;4 byte decoder (Latin, punctuation &amp; symbols)</li>\n"
    "  <li>HTML entities: &lt;tag&gt;, &amp;amp;, &copy;, &reg;, &trade;, &plusmn;</li>\n"
    "  <li>Hyperlinks, <code>#anchor</code> jumps, mouse click &amp; <b>Backspace</b> history</li>\n"
    "</ul>\n"
    "<ol>\n"
    "  <li>Press <b>Tab</b> (or point with the mouse) to select a hyperlink</li>\n"
    "  <li>Press <b>Enter</b> (or left-click) to open the link</li>\n"
    "  <li>Press <b>Backspace</b> (or right-click) to return to the previous page</li>\n"
    "</ol>\n"
    "<pre>/* Preformatted code block */\n"
    "int main(void) {\n"
    "    return 640 * 480; /* Mode 12h */\n"
    "}</pre>\n"
    "<hr>\n"
    "<h2 id=\"symbols\">UTF-8 Symbols &amp; Entities</h2>\n"
    "<p>Arrows: \xE2\x86\x90 \xE2\x86\x91 \xE2\x86\x92 \xE2\x86\x93 | "
    "Math: &plusmn; &times; &divide; &deg; &#x2248; &#x2264; &#x2265; &#x221E; &#x03C0; | "
    "Marks: &copy; &reg; &trade; &bull; &hellip; &#x2713;</p>\n"
    "<p>Box drawing: \xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80\xE2\x94\xAC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90 "
    "\xE2\x94\x82OK\xE2\x94\x82 "
    "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80\xE2\x94\xB4\xE2\x94\x80\xE2\x94\x80\xE2\x94\x98</p>\n"
    "<h2 id=\"table\">Typography Scale Reference</h2>\n"
    "<table>\n"
    "  <tr><th>Tag</th><th>Pixel Size</th><th>Style</th></tr>\n"
    "  <tr><td>h1</td><td>24&times;48 px</td><td>3x Bold Navy</td></tr>\n"
    "  <tr><td>h2</td><td>16&times;32 px</td><td>2x Bold Navy</td></tr>\n"
    "  <tr><td>h3</td><td>12&times;24 px</td><td>1.5x Bold Teal</td></tr>\n"
    "  <tr><td>p / h4</td><td>8&times;16 px</td><td>1x Normal</td></tr>\n"
    "  <tr><td>h5 / h6 / small</td><td>8&times;8 px</td><td>Compact</td></tr>\n"
    "</table>\n"
    "<p><a href=\"@page2\">Next: Open Navigation Guide &rarr;</a></p>\n"
    "</body></html>\n";

static const char k_builtin_page2_htm[] =
    "<!DOCTYPE html>\n"
    "<html>\n"
    "<head><title>HTML Viewer Navigation Guide</title></head>\n"
    "<body>\n"
    "<h1>Navigation &amp; Shortcuts</h1>\n"
    "<p>You navigated here using a local hyperlink (<b>@page2</b>).</p>\n"
    "<blockquote>Press <b>Backspace</b> (or right-click) to return with your scroll position restored, "
    "or select the link below.</blockquote>\n"
    "<ul>\n"
    "  <li>Press <b>F1</b> for Document Properties</li>\n"
    "  <li>Press <b>F3</b> to open a local <code>.HTM</code> document from disk</li>\n"
    "  <li>Press <b>ESC</b> to return to the terminal</li>\n"
    "</ul>\n"
    "<p><a href=\"@demo\">&larr; Return to HTML Viewer Welcome Page</a></p>\n"
    "</body></html>\n";


static bool html_load_target(const char *target, HtmlDoc *doc) {
    if (!target || !target[0] ||
        s_ms->strcasecmp(target, "ABOUT:BLANK") == 0 ||
        s_ms->strcasecmp(target, "@BLANK") == 0) {
        html_parse_and_layout((const uint8_t *)"", 0U, "about:blank", doc);
        s_ms->memcpy(doc->title, "about:blank", 12U);
        return true;
    }
    if (s_ms->strcasecmp(target, "DEMO") == 0 || s_ms->strcasecmp(target, "@DEMO") == 0) {
        html_parse_and_layout((const uint8_t *)k_builtin_demo_htm,
                              (uint32_t)s_ms->strlen(k_builtin_demo_htm), "@demo", doc);
        return true;
    }
    if (s_ms->strcasecmp(target, "@PAGE2") == 0) {
        html_parse_and_layout((const uint8_t *)k_builtin_page2_htm,
                              (uint32_t)s_ms->strlen(k_builtin_page2_htm), "@page2", doc);
        return true;
    }
    uint32_t len = 0U;
    uint8_t *buf = html_read_file_dyn(target, &len);
    if (!buf) return false;
    html_parse_and_layout(buf, len, target, doc);
    s_heap->free(buf);
    return true;
}

static const MousePakApi *s_mouse;

static void html_render(const HtmlDoc *doc, int32_t scroll_y, int32_t sel_link,
                        bool show_info, const char *status_msg, const MouseState *ms) {
    html_render_viewport(doc, scroll_y, sel_link);

    /* Top chrome bar */
    s_v12->fill_rect(0, 0, VGA12_W, HTML_TOP_H, COL_NAVY);
    char hdr[80]; int hp = 0; hdr[0] = 0;
    s_ms->sb_append(hdr, &hp, (int)sizeof(hdr), "HTML.SYS - ");
    s_ms->sb_append(hdr, &hp, (int)sizeof(hdr), doc->title[0] ? doc->title : doc->path);
    html_draw_ascii_bar(8, 4, hdr, COL_WHITE, HST_BOLD);

    char pct[16]; int pp = 0; pct[0] = 0;
    int32_t max_sc = (doc->doc_h > HTML_VIEW_H) ? (doc->doc_h - HTML_VIEW_H) : 0;
    uint32_t pval = (max_sc > 0) ? (uint32_t)((scroll_y * 100) / max_sc) : 100U;
    s_ms->sb_u32(pct, &pp, (int)sizeof(pct), pval);
    s_ms->sb_char(pct, &pp, (int)sizeof(pct), '%');
    html_draw_ascii_bar(VGA12_W - 44, 4, pct, COL_YELLOW, HST_BOLD);

    /* Bottom status bar */
    s_v12->fill_rect(0, VGA12_H - HTML_BOT_H, VGA12_W, HTML_BOT_H, COL_LGRAY);
    s_v12->hline(0, VGA12_H - HTML_BOT_H, VGA12_W, COL_DGRAY);
    char bot[80]; int bp = 0; bot[0] = 0;
    if (status_msg && status_msg[0]) {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), status_msg);
    } else if (sel_link >= 0 && (uint32_t)sel_link < doc->link_cnt) {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "Link: ");
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), doc->links[sel_link].href);
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "  [ENTER=Open  TAB=Next  BS=Back]");
    } else {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "UP/DN/PgUp/PgDn=Scroll  TAB/ENT=Link  BS=Back  F1=Info  F3=Open  ESC=Exit");
    }
    html_draw_ascii_bar(8, VGA12_H - HTML_BOT_H + 4, bot, COL_BLACK, 0U);

    /* Optional F1 Document Info overlay */
    if (show_info) {
        int bx = 120, by = 130, bw = 400, bh = 180;
        s_v12->fill_rect(bx + 4, by + 4, bw, bh, COL_DGRAY);
        s_v12->fill_rect(bx, by, bw, bh, COL_WHITE);
        s_v12->fill_rect(bx, by, bw, 24, COL_NAVY);
        s_v12->hline(bx, by + bh - 1, bw, COL_NAVY);
        s_v12->fill_rect(bx, by, 2, bh, COL_NAVY);
        s_v12->fill_rect(bx + bw - 2, by, 2, bh, COL_NAVY);
        html_draw_ascii_bar(bx + 12, by + 4, "Document Info (F1 / ESC to close)", COL_WHITE, HST_BOLD);

        char line[64]; int lp = 0;
        lp = 0; line[0] = 0; s_ms->sb_append(line, &lp, 64, "Source : "); s_ms->sb_append(line, &lp, 64, doc->path);
        html_draw_ascii_bar(bx + 16, by + 40, line, COL_BLACK, 0U);
        lp = 0; line[0] = 0; s_ms->sb_append(line, &lp, 64, "Title  : "); s_ms->sb_append(line, &lp, 64, doc->title[0] ? doc->title : "(none)");
        html_draw_ascii_bar(bx + 16, by + 62, line, COL_BLACK, 0U);
        lp = 0; line[0] = 0; s_ms->sb_append(line, &lp, 64, "Bytes  : "); s_ms->sb_u32(line, &lp, 64, doc->src_bytes);
        s_ms->sb_append(line, &lp, 64, " B   Height: "); s_ms->sb_u32(line, &lp, 64, (uint32_t)doc->doc_h); s_ms->sb_append(line, &lp, 64, " px");
        html_draw_ascii_bar(bx + 16, by + 84, line, COL_BLACK, 0U);
        lp = 0; line[0] = 0; s_ms->sb_append(line, &lp, 64, "Spans  : "); s_ms->sb_u32(line, &lp, 64, doc->span_cnt);
        s_ms->sb_append(line, &lp, 64, "   Links: "); s_ms->sb_u32(line, &lp, 64, doc->link_cnt);
        s_ms->sb_append(line, &lp, 64, "   Anchors: "); s_ms->sb_u32(line, &lp, 64, doc->anchor_cnt);
        html_draw_ascii_bar(bx + 16, by + 106, line, COL_BLACK, 0U);
        html_draw_ascii_bar(bx + 16, by + 136, "Encoding: UTF-8 (English & Symbols) | Mode 12h", COL_TEAL, HST_BOLD);
    }

    if (s_mouse && ms && ms->present) {
        s_mouse->draw_cursor_gfx(ms->x, ms->y);
    }

    s_v12->flip();
}

static bool html_prompt_open(char out[96]) {
    char buf[64];
    int len = 0;
    buf[0] = 0;
    for (;;) {
        int bx = 110, by = 170, bw = 420, bh = 110;
        s_v12->fill_rect(bx + 4, by + 4, bw, bh, COL_DGRAY);
        s_v12->fill_rect(bx, by, bw, bh, COL_WHITE);
        s_v12->fill_rect(bx, by, bw, 24, COL_NAVY);
        s_v12->hline(bx, by + bh - 1, bw, COL_NAVY);
        s_v12->fill_rect(bx, by, 2, bh, COL_NAVY);
        s_v12->fill_rect(bx + bw - 2, by, 2, bh, COL_NAVY);
        html_draw_ascii_bar(bx + 12, by + 4, "Open HTML File (e.g. DEMO.HTM or @demo)", COL_WHITE, HST_BOLD);
        s_v12->fill_rect(bx + 16, by + 42, bw - 32, 24, COL_LGRAY);
        html_draw_ascii_bar(bx + 22, by + 46, buf, COL_BLACK, 0U);
        s_v12->fill_rect(bx + 22 + len * 8, by + 46, 8, 16, COL_NAVY);
        html_draw_ascii_bar(bx + 16, by + 80, "ENTER=Open   ESC=Cancel", COL_DGRAY, 0U);
        s_v12->flip();

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) return false;
        if (k == KEY_ENTER) {
            if (len == 0) continue;
            buf[len] = 0;
            for (int i = 0; i <= len; i++) out[i] = buf[i];
            return true;
        }
        if (k == KEY_BS) { if (len > 0) buf[--len] = 0; }
        else if (k >= 0x21 && k <= 0x7E && len < 46) { buf[len++] = (char)k; buf[len] = 0; }
    }
}

/* =========================================================================
 * SYS1 Entry Point
 * ========================================================================= */

#ifndef BF64_HOST_TEST
int sys_init(const OsHostApi *host, const char *args) __attribute__((section(".text.entry")));
#endif
int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host  = host;
    s_v12   = (const Vga12PakApi *)host->pak_reg->get("vga12.pak");
    s_vga   = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd   = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_ms    = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap  = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    s_mouse = (const MousePakApi *)host->pak_reg->get("mouse.pak");
    if (!s_v12 || !s_vga || !s_kbd || !s_ms || !s_heap || !s_heap->realloc) return -2;
    s_owner_tid = (host->sched_current_tid && host->sched_current_tid())
                ? host->sched_current_tid() : TID_USER_APP;

    HtmlDoc *doc = (HtmlDoc *)s_heap->zalloc((uint32_t)sizeof(HtmlDoc), s_owner_tid);
    HtmlHistEnt *hist = (HtmlHistEnt *)s_heap->zalloc(16U * (uint32_t)sizeof(HtmlHistEnt), s_owner_tid);
    if (!doc || !hist) {
        if (doc) s_heap->free(doc);
        if (hist) s_heap->free(hist);
        s_vga->shell_puts("error: out of memory\n");
        return -3;
    }

    const char *p = args ? s_ms->skip_spaces(args) : "";
    if (!html_load_target(p, doc)) {
        s_vga->shell_puts("error: file not found: ");
        s_vga->shell_puts(p);
        s_vga->shell_puts("\n");
        html_doc_free(doc);
        s_heap->free(doc);
        s_heap->free(hist);
        return 0;
    }

    if (!s_v12->enter()) {
        s_vga->shell_puts("error: VGA Mode 12h unavailable\n");
        html_doc_free(doc);
        s_heap->free(doc);
        s_heap->free(hist);
        return -4;
    }
    if (s_host->fs_bg_prefetch_dir) s_host->fs_bg_prefetch_dir(0U, 0U);

    bool mouse_on = (s_mouse && s_mouse->is_present && s_mouse->is_present());
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    if (mouse_on) {
        s_mouse->set_bounds(VGA12_W, VGA12_H);
        s_mouse->poll(&ms);
    }

    int32_t scroll_y      = 0;
    int32_t scroll_target = 0;
    int32_t sel_link      = (doc->link_cnt > 0U) ? 0 : -1;
    uint32_t hist_sp      = 0U;
    bool show_info        = false;
    bool has_try_key      = (s_host->kbd_try_getkey != NULL);
    bool need_render      = true;
    char status[80]; status[0] = 0;

    for (;;) {
        int32_t max_sc = (doc->doc_h > HTML_VIEW_H) ? (doc->doc_h - HTML_VIEW_H) : 0;
        if (scroll_target < 0) scroll_target = 0;
        if (scroll_target > max_sc) scroll_target = max_sc;
        if (scroll_y < 0) scroll_y = 0;
        if (scroll_y > max_sc) scroll_y = max_sc;

        bool animating = html_smooth_step(&scroll_y, scroll_target, max_sc, has_try_key);
        if (need_render || animating) {
            html_render(doc, scroll_y, sel_link, show_info, status, mouse_on ? &ms : NULL);
            status[0] = 0;
            need_render = false;
        }

        uint16_t k = KEY_NONE;
        if (animating) {
            if (!s_host->kbd_try_getkey(&k)) {
                if (mouse_on) {
                    s_mouse->poll(&ms);
                    if (ms.dz != 0) scroll_target -= (int32_t)ms.dz * 48;
                }
                continue;
            }
            need_render = true;
        } else if (mouse_on && has_try_key) {
            bool got_k = s_host->kbd_try_getkey(&k);
            s_mouse->poll(&ms);
            bool m_evt = false;
            if (ms.dx != 0 || ms.dy != 0) m_evt = true;
            if (ms.dz != 0) {
                scroll_target -= (int32_t)ms.dz * 48;
                m_evt = true;
            }
            if (!got_k && (ms.pressed & MOUSE_BTN_RIGHT)) {
                k = KEY_BS;
                got_k = true;
            } else if (!got_k && (ms.pressed & MOUSE_BTN_LEFT)) {
                if (show_info) {
                    show_info = false;
                    m_evt = true;
                } else {
                    int32_t hit = html_hit_test_link(doc, scroll_y, ms.x, ms.y);
                    if (hit >= 0) {
                        sel_link = hit;
                        k = KEY_ENTER;
                        got_k = true;
                    }
                }
            }
            if (!got_k) {
                if (m_evt) {
                    need_render = true;
                } else if (s_host->sched_sleep_ticks) {
                    s_host->sched_sleep_ticks(2U);
                } else if (s_host->sched_yield) {
                    s_host->sched_yield();
                }
                continue;
            }
            need_render = true;
        } else {
            k = s_kbd->getkey();
            need_render = true;
        }
        if (show_info) {
            if (k == KEY_ESC || k == KEY_F1 || k == KEY_ENTER) show_info = false;
            continue;
        }
        if (k == KEY_ESC || k == 0x11 || k == KEY_CTRL_ALT_DEL) {
            break;
        } else if (k == KEY_UP) {
            scroll_target -= 32;
        } else if (k == KEY_DOWN) {
            scroll_target += 32;
        } else if (k == KEY_PGUP) {
            scroll_target -= 384;
        } else if (k == KEY_PGDN) {
            scroll_target += 384;
        } else if (k == KEY_HOME) {
            scroll_target = 0;
        } else if (k == KEY_END) {
            scroll_target = max_sc;
        } else if (k == KEY_TAB || k == KEY_RIGHT) {
            if (doc->link_cnt > 0U) {
                sel_link = (sel_link + 1) % (int32_t)doc->link_cnt;
                int32_t ly = doc->links[sel_link].y;
                if (ly < scroll_target || ly >= scroll_target + HTML_VIEW_H - 32) scroll_target = ly - 48;
            }
        } else if (k == KEY_LEFT) {
            if (doc->link_cnt > 0U) {
                sel_link = (sel_link <= 0) ? ((int32_t)doc->link_cnt - 1) : (sel_link - 1);
                int32_t ly = doc->links[sel_link].y;
                if (ly < scroll_target || ly >= scroll_target + HTML_VIEW_H - 32) scroll_target = ly - 48;
            }
        } else if (k == KEY_ENTER) {
            if (sel_link >= 0 && (uint32_t)sel_link < doc->link_cnt) {
                char href[96];
                int hi = 0;
                while (doc->links[sel_link].href[hi] && hi < 95) { href[hi] = doc->links[sel_link].href[hi]; hi++; }
                href[hi] = 0;
                if (hist_sp < 16U) {
                    int pi = 0; while (doc->path[pi] && pi < 95) { hist[hist_sp].path[pi] = doc->path[pi]; pi++; }
                    hist[hist_sp].path[pi] = 0;
                    hist[hist_sp].scroll_y = scroll_target;
                    hist[hist_sp].sel_link = sel_link;
                    hist_sp++;
                }
                if (href[0] == '#') {
                    bool found = false;
                    for (uint32_t a = 0; a < doc->anchor_cnt; a++) {
                        if (s_ms->strcasecmp(doc->anchors[a].name, href + 1) == 0) {
                            scroll_target = doc->anchors[a].y - 8;
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        if (hist_sp > 0U) hist_sp--;
                        int sp = 0; s_ms->sb_append(status, &sp, 80, "Anchor not found: "); s_ms->sb_append(status, &sp, 80, href);
                    }
                } else {
                    if (html_load_target(href, doc)) {
                        scroll_y = 0;
                        scroll_target = 0;
                        sel_link = (doc->link_cnt > 0U) ? 0 : -1;
                    } else {
                        if (hist_sp > 0U) hist_sp--;
                        int sp = 0; s_ms->sb_append(status, &sp, 80, "Cannot open: "); s_ms->sb_append(status, &sp, 80, href);
                    }
                }
            }
        } else if (k == KEY_BS) {
            if (hist_sp > 0U) {
                hist_sp--;
                if (s_ms->strcasecmp(hist[hist_sp].path, doc->path) != 0) {
                    (void)html_load_target(hist[hist_sp].path, doc);
                    scroll_y = hist[hist_sp].scroll_y;
                }
                scroll_target = hist[hist_sp].scroll_y;
                sel_link = hist[hist_sp].sel_link;
            }
        } else if (k == KEY_F1) {
            show_info = true;
        } else if (k == KEY_F3) {
            char np[96]; np[0] = 0;
            if (html_prompt_open(np)) {
                if (hist_sp < 16U) {
                    int pi = 0; while (doc->path[pi] && pi < 95) { hist[hist_sp].path[pi] = doc->path[pi]; pi++; }
                    hist[hist_sp].path[pi] = 0;
                    hist[hist_sp].scroll_y = scroll_target;
                    hist[hist_sp].sel_link = sel_link;
                    hist_sp++;
                }
                if (html_load_target(np, doc)) {
                    scroll_y = 0;
                    scroll_target = 0;
                    sel_link = (doc->link_cnt > 0U) ? 0 : -1;
                } else {
                    if (hist_sp > 0U) hist_sp--;
                    int sp = 0; s_ms->sb_append(status, &sp, 80, "File not found: "); s_ms->sb_append(status, &sp, 80, np);
                }
            }
        }
    }

    s_v12->leave();
    html_doc_free(doc);
    s_heap->free(doc);
    s_heap->free(hist);
    return 0;
}
