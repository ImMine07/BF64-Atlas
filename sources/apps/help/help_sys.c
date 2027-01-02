#ifndef BF64_HOST_TEST
#include "../../bf64.h"
#else
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "bf64.h"
#endif

/* =========================================================================
 * BF64 Atlas b3.0 - Phase 10.2: HELP.SYS (C:\TOOL\HELP.SYS)
 *   - HTML-based Help Viewer on VGA Mode 12h (vga12.pak, shared html_core.h)
 *   - Reads unified .HLP Help Package (BHP1 format: C:\SYSTEM\HELP\ATLAS.HLP)
 *     bundling all HTML help topics and the Table of Contents index
 *   - Press Tab to toggle the Table of Contents (Index) sidebar
 * ========================================================================= */

#ifndef BF64_HOST_TEST
const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "HELP.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};
#endif

#include "../html/html_core.h"

#define HELP_DEFAULT_PKG    "C:\\SYSTEM\\HELP\\ATLAS.HLP"
#define HELP_TOC_W          204
#define HELP_TOC_HDR_H      24
#define HELP_TOC_ROW_H      20
#define HELP_HIST_MAX       16

typedef struct {
    uint8_t            *raw;
    uint32_t            raw_len;
    const HelpPkgHeader *hdr;
    const HelpPkgEnt    *ents;
    uint16_t            count;
    char                pkg_path[96];
    char                pkg_title[32];
} HelpPkg;

typedef struct {
    int32_t topic_idx;
    int32_t scroll_y;
    int32_t sel_link;
} HelpHistEnt;

static const char k_help_fallback_htm[] =
    "<!DOCTYPE html><html><head><title>BF64 Atlas Help - Quick Reference</title></head><body>"
    "<h1>BF64 Atlas Help</h1>"
    "<p><b>Notice:</b> Help package <code>C:\\SYSTEM\\HELP\\ATLAS.HLP</code> could not be loaded.</p>"
    "<p>Run <b>SETUP</b> repair from the Atlas installation disk to restore the help package.</p>"
    "<hr><h2>Quick Command Reference</h2>"
    "<ul>"
    "<li><code>DIR</code>, <code>CD</code>, <code>MKDIR</code>, <code>DEL</code>, <code>TYPE</code> &mdash; Filesystem</li>"
    "<li><code>BF</code>, <code>BASIC</code>, <code>HTML</code>, <code>EDIT</code>, <code>FM</code>, <code>TASK</code> &mdash; Tools</li>"
    "<li><code>SETTINGS</code>, <code>FORMAT</code>, <code>DEFRAG</code>, <code>CONVERT</code> &mdash; System</li>"
    "<li><code>REBOOT</code>, <code>SHUTDOWN</code> &mdash; Power</li>"
    "</ul>"
    "<p>Press <b>ESC</b> to exit.</p>"
    "</body></html>";

#ifdef BF64_HOST_TEST
static char     s_test_last_topic[32];
static uint16_t s_test_pkg_count;
static uint32_t s_test_toc_toggles;
static bool     s_test_used_fallback;
const char *help_sys_test_last_topic(void) { return s_test_last_topic; }
uint16_t    help_sys_test_pkg_count(void)  { return s_test_pkg_count; }
uint32_t    help_sys_test_toc_toggles(void){ return s_test_toc_toggles; }
bool        help_sys_test_used_fallback(void) { return s_test_used_fallback; }
#endif

static void help_copy_str(char *dst, int cap, const char *src) {
    int i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static void help_pkg_free(HelpPkg *pkg) {
    if (pkg->raw) { s_heap->free(pkg->raw); pkg->raw = NULL; }
    pkg->raw_len = 0;
    pkg->hdr = NULL;
    pkg->ents = NULL;
    pkg->count = 0;
}

static bool help_pkg_load(const char *path, HelpPkg *pkg) {
    s_ms->memset(pkg, 0, sizeof(*pkg));
    help_copy_str(pkg->pkg_path, (int)sizeof(pkg->pkg_path), path);

    uint32_t len = 0U;
    uint8_t *buf = html_read_file_dyn(path, &len);
    if (!buf || len < (uint32_t)sizeof(HelpPkgHeader)) {
        if (buf) s_heap->free(buf);
        return false;
    }

    const HelpPkgHeader *hdr = (const HelpPkgHeader *)(const void *)buf;
    if (hdr->magic != BHP1_MAGIC || hdr->version != BHP1_VERSION ||
        hdr->count == 0U || hdr->count > BHP1_MAX_TOPICS ||
        hdr->total_size > len ||
        hdr->index_off < (uint32_t)sizeof(HelpPkgHeader) ||
        hdr->index_off + (uint32_t)hdr->count * (uint32_t)sizeof(HelpPkgEnt) > hdr->total_size) {
        s_heap->free(buf);
        return false;
    }

    const HelpPkgEnt *ents = (const HelpPkgEnt *)(const void *)(buf + hdr->index_off);
    for (uint16_t i = 0; i < hdr->count; i++) {
        if (ents[i].data_len == 0U || ents[i].data_off + ents[i].data_len > hdr->total_size) {
            s_heap->free(buf);
            return false;
        }
    }

    pkg->raw     = buf;
    pkg->raw_len = len;
    pkg->hdr     = hdr;
    pkg->ents    = ents;
    pkg->count   = hdr->count;
    s_ms->memcpy(pkg->pkg_title, hdr->pkg_title, sizeof(pkg->pkg_title) - 1U);
    pkg->pkg_title[sizeof(pkg->pkg_title) - 1U] = 0;
    return true;
}

static int32_t help_pkg_find_topic(const HelpPkg *pkg, const char *name) {
    if (!pkg || !pkg->ents || pkg->count == 0U || !name || !name[0]) return -1;
    char key[24];
    int k = 0;
    while (name[k] && name[k] != '#' && name[k] != '.' && k < 23) {
        key[k] = name[k];
        k++;
    }
    key[k] = 0;
    if (k == 0) return -1;

    for (uint16_t i = 0; i < pkg->count; i++) {
        char ent_t[17];
        s_ms->memcpy(ent_t, pkg->ents[i].topic, 16U);
        ent_t[16] = 0;
        if (s_ms->strcasecmp(ent_t, key) == 0) return (int32_t)i;
    }
    return -1;
}

static bool help_open_topic_idx(const HelpPkg *pkg, int32_t idx, HtmlDoc *doc) {
    if (!pkg || !pkg->ents || idx < 0 || idx >= (int32_t)pkg->count) return false;
    const HelpPkgEnt *e = &pkg->ents[idx];
    char topic_name[17];
    s_ms->memcpy(topic_name, e->topic, 16U);
    topic_name[16] = 0;

    char vpath[96];
    int vp = 0; vpath[0] = 0;
    s_ms->sb_append(vpath, &vp, (int)sizeof(vpath), pkg->pkg_path);
    s_ms->sb_append(vpath, &vp, (int)sizeof(vpath), "::");
    s_ms->sb_append(vpath, &vp, (int)sizeof(vpath), topic_name);

    html_parse_and_layout(pkg->raw + e->data_off, e->data_len, vpath, doc);
    if (!doc->title[0]) {
        char tbuf[25];
        s_ms->memcpy(tbuf, e->title, 24U);
        tbuf[24] = 0;
        help_copy_str(doc->title, (int)sizeof(doc->title), tbuf);
    }
#ifdef BF64_HOST_TEST
    help_copy_str(s_test_last_topic, (int)sizeof(s_test_last_topic), topic_name);
#endif
    return true;
}

static int32_t help_find_anchor_y(const HtmlDoc *doc, const char *anchor) {
    if (!doc || !anchor || !anchor[0]) return -1;
    for (uint32_t i = 0; i < doc->anchor_cnt; i++) {
        if (s_ms->strcasecmp(doc->anchors[i].name, anchor) == 0) {
            return doc->anchors[i].y;
        }
    }
    return -1;
}

static void help_render_toc(const HelpPkg *pkg, int32_t cur_idx, int32_t toc_sel, int32_t toc_scroll) {
    int x0 = 0;
    int y0 = HTML_VIEW_Y;
    int w  = HELP_TOC_W;
    int h  = HTML_VIEW_H;

    /* Drop shadow & panel background */
    s_v12->fill_rect(x0 + w, y0, 4, h, COL_DGRAY);
    s_v12->fill_rect(x0, y0, w, h, COL_LGRAY);
    s_v12->fill_rect(x0 + w - 2, y0, 2, h, COL_NAVY);

    /* Drawer header */
    s_v12->fill_rect(x0, y0, w - 2, HELP_TOC_HDR_H, COL_TEAL);
    html_draw_ascii_bar(x0 + 8, y0 + 4, "Contents (Tab=Close)", COL_WHITE, HST_BOLD);

    /* Topic list */
    int list_y = y0 + HELP_TOC_HDR_H + 4;
    int vis_rows = (h - HELP_TOC_HDR_H - 28) / HELP_TOC_ROW_H;
    if (vis_rows < 1) vis_rows = 1;

    if (!pkg || pkg->count == 0U) {
        html_draw_ascii_bar(x0 + 10, list_y + 4, "(No package index)", COL_DGRAY, 0U);
    } else {
        for (int r = 0; r < vis_rows; r++) {
            int32_t idx = toc_scroll + r;
            if (idx >= (int32_t)pkg->count) break;
            int ry = list_y + r * HELP_TOC_ROW_H;
            bool is_sel = (idx == toc_sel);
            bool is_cur = (idx == cur_idx);
            if (is_sel) {
                s_v12->fill_rect(x0 + 4, ry, w - 10, HELP_TOC_ROW_H - 2, COL_NAVY);
            } else if (is_cur) {
                s_v12->fill_rect(x0 + 4, ry, w - 10, HELP_TOC_ROW_H - 2, COL_WHITE);
            }

            char label[28];
            int lp = 0; label[0] = 0;
            s_ms->sb_append(label, &lp, (int)sizeof(label), is_cur ? "> " : "  ");
            char tbuf[25];
            s_ms->memcpy(tbuf, pkg->ents[idx].title, 24U);
            tbuf[24] = 0;
            if (tbuf[0]) {
                s_ms->sb_append(label, &lp, 23, tbuf);
            } else {
                char kbuf[17];
                s_ms->memcpy(kbuf, pkg->ents[idx].topic, 16U);
                kbuf[16] = 0;
                s_ms->sb_append(label, &lp, 23, kbuf);
            }
            uint8_t fg = is_sel ? COL_YELLOW : (is_cur ? COL_NAVY : COL_BLACK);
            html_draw_ascii_bar(x0 + 6, ry + 1, label, fg, (is_sel || is_cur) ? HST_BOLD : 0U);
        }
    }

    /* Footer hint inside drawer */
    s_v12->hline(x0, y0 + h - 22, w - 2, COL_DGRAY);
    char foot[32]; int fp = 0; foot[0] = 0;
    s_ms->sb_append(foot, &fp, (int)sizeof(foot), "ENT=Open ");
    if (pkg && pkg->count > 0U) {
        s_ms->sb_char(foot, &fp, (int)sizeof(foot), '(');
        s_ms->sb_u32(foot, &fp, (int)sizeof(foot), (uint32_t)(toc_sel + 1));
        s_ms->sb_char(foot, &fp, (int)sizeof(foot), '/');
        s_ms->sb_u32(foot, &fp, (int)sizeof(foot), (uint32_t)pkg->count);
        s_ms->sb_char(foot, &fp, (int)sizeof(foot), ')');
    }
    html_draw_ascii_bar(x0 + 8, y0 + h - 19, foot, COL_NAVY, 0U);
}

static const MousePakApi *s_mouse;

static void help_render(const HelpPkg *pkg, const HtmlDoc *doc, int32_t cur_idx,
                        int32_t scroll_y, int32_t sel_link,
                        bool toc_open, int32_t toc_sel, int32_t toc_scroll,
                        bool show_info, const char *status_msg, const MouseState *ms) {
    html_render_viewport(doc, scroll_y, sel_link);

    if (toc_open) {
        help_render_toc(pkg, cur_idx, toc_sel, toc_scroll);
    }

    /* Top chrome bar */
    s_v12->fill_rect(0, 0, VGA12_W, HTML_TOP_H, COL_NAVY);
    char hdr[80]; int hp = 0; hdr[0] = 0;
    s_ms->sb_append(hdr, &hp, (int)sizeof(hdr), "HELP - ");
    s_ms->sb_append(hdr, &hp, (int)sizeof(hdr), doc->title[0] ? doc->title : "BF64 Atlas Help");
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
    } else if (toc_open) {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "TOC: UP/DN=Select  ENTER=Open Topic  TAB/ESC=Close Contents");
    } else if (sel_link >= 0 && (uint32_t)sel_link < doc->link_cnt) {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "Link: ");
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), doc->links[sel_link].href);
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "  [ENTER=Open  TAB=Contents  BS=Back]");
    } else {
        s_ms->sb_append(bot, &bp, (int)sizeof(bot), "TAB=Contents  UP/DN=Scroll  LT/RT=Link  BS=Back  H=Home  F1=Info  ESC=Exit");
    }
    html_draw_ascii_bar(8, VGA12_H - HTML_BOT_H + 4, bot, COL_BLACK, 0U);

    /* Optional F1 Package & Topic Info overlay */
    if (show_info) {
        int bx = 110, by = 120, bw = 420, bh = 196;
        s_v12->fill_rect(bx + 4, by + 4, bw, bh, COL_DGRAY);
        s_v12->fill_rect(bx, by, bw, bh, COL_WHITE);
        s_v12->fill_rect(bx, by, bw, 24, COL_NAVY);
        s_v12->hline(bx, by + bh - 1, bw, COL_NAVY);
        s_v12->fill_rect(bx, by, 2, bh, COL_NAVY);
        s_v12->fill_rect(bx + bw - 2, by, 2, bh, COL_NAVY);
        html_draw_ascii_bar(bx + 12, by + 4, "Help Package Info (F1 / ESC to close)", COL_WHITE, HST_BOLD);

        char line[64]; int lp = 0;
        lp = 0; line[0] = 0;
        s_ms->sb_append(line, &lp, 64, "Package: ");
        s_ms->sb_append(line, &lp, 64, pkg->pkg_path[0] ? pkg->pkg_path : "(offline)");
        html_draw_ascii_bar(bx + 16, by + 38, line, COL_BLACK, 0U);

        lp = 0; line[0] = 0;
        s_ms->sb_append(line, &lp, 64, "Title  : ");
        s_ms->sb_append(line, &lp, 64, pkg->pkg_title[0] ? pkg->pkg_title : "Offline Quick Reference");
        html_draw_ascii_bar(bx + 16, by + 60, line, COL_BLACK, 0U);

        lp = 0; line[0] = 0;
        s_ms->sb_append(line, &lp, 64, "Topics : ");
        s_ms->sb_u32(line, &lp, 64, (uint32_t)pkg->count);
        s_ms->sb_append(line, &lp, 64, "   Pkg Size: ");
        s_ms->sb_u32(line, &lp, 64, pkg->raw_len);
        s_ms->sb_append(line, &lp, 64, " B");
        html_draw_ascii_bar(bx + 16, by + 82, line, COL_BLACK, 0U);

        lp = 0; line[0] = 0;
        s_ms->sb_append(line, &lp, 64, "Current: ");
        s_ms->sb_append(line, &lp, 64, doc->title[0] ? doc->title : "(none)");
        html_draw_ascii_bar(bx + 16, by + 104, line, COL_BLACK, 0U);

        lp = 0; line[0] = 0;
        s_ms->sb_append(line, &lp, 64, "Spans  : ");
        s_ms->sb_u32(line, &lp, 64, doc->span_cnt);
        s_ms->sb_append(line, &lp, 64, "   Links: ");
        s_ms->sb_u32(line, &lp, 64, doc->link_cnt);
        s_ms->sb_append(line, &lp, 64, "   Bytes: ");
        s_ms->sb_u32(line, &lp, 64, doc->src_bytes);
        html_draw_ascii_bar(bx + 16, by + 126, line, COL_BLACK, 0U);

        html_draw_ascii_bar(bx + 16, by + 156, "Format: BHP1 v1 (.HLP) | UTF-8 HTML | Mode 12h", COL_TEAL, HST_BOLD);
    }

    if (s_mouse && ms && ms->present) {
        s_mouse->draw_cursor_gfx(ms->x, ms->y);
    }

    s_v12->flip();
}

static bool help_looks_like_path(const char *tok) {
    if (!tok) return false;
    for (int i = 0; tok[i]; i++) {
        if (tok[i] == '.' || tok[i] == '\\' || tok[i] == '/' || tok[i] == ':') return true;
    }
    return false;
}

static void help_parse_args(const char *args, char out_pkg[96], char out_topic[32]) {
    help_copy_str(out_pkg, 96, HELP_DEFAULT_PKG);
    help_copy_str(out_topic, 32, "INDEX");
    if (!args) return;

    const char *p = args;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return;

    char tok1[96];
    int i = 0;
    while (*p && *p != ' ' && *p != '\t' && i < 95) tok1[i++] = *p++;
    tok1[i] = 0;

    while (*p == ' ' || *p == '\t') p++;
    char tok2[32];
    int j = 0;
    while (*p && *p != ' ' && *p != '\t' && j < 31) tok2[j++] = *p++;
    tok2[j] = 0;

    if (help_looks_like_path(tok1)) {
        help_copy_str(out_pkg, 96, tok1);
        if (tok2[0]) help_copy_str(out_topic, 32, tok2);
    } else {
        help_copy_str(out_topic, 32, tok1);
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

#ifdef BF64_HOST_TEST
    s_test_last_topic[0] = 0;
    s_test_pkg_count = 0;
    s_test_toc_toggles = 0;
    s_test_used_fallback = false;
#endif

    char pkg_path[96];
    char init_topic[32];
    help_parse_args(args, pkg_path, init_topic);

    HelpPkg pkg;
    bool pkg_ok = help_pkg_load(pkg_path, &pkg);
    if (!pkg_ok && s_ms->strcasecmp(pkg_path, HELP_DEFAULT_PKG) != 0) {
        pkg_ok = help_pkg_load(HELP_DEFAULT_PKG, &pkg);
    }

    HtmlDoc doc;
    s_ms->memset(&doc, 0, sizeof(doc));
    int32_t cur_idx = -1;
    char status_msg[64];
    status_msg[0] = 0;

    if (pkg_ok) {
#ifdef BF64_HOST_TEST
        s_test_pkg_count = pkg.count;
#endif
        int32_t tidx = help_pkg_find_topic(&pkg, init_topic);
        if (tidx < 0) {
            tidx = help_pkg_find_topic(&pkg, "INDEX");
            if (tidx < 0) tidx = 0;
            if (s_ms->strcasecmp(init_topic, "INDEX") != 0) {
                int sp = 0; status_msg[0] = 0;
                s_ms->sb_append(status_msg, &sp, (int)sizeof(status_msg), "Topic not found: ");
                s_ms->sb_append(status_msg, &sp, (int)sizeof(status_msg), init_topic);
            }
        }
        cur_idx = tidx;
        (void)help_open_topic_idx(&pkg, cur_idx, &doc);
    } else {
#ifdef BF64_HOST_TEST
        s_test_used_fallback = true;
#endif
        html_parse_and_layout((const uint8_t *)k_help_fallback_htm,
                              (uint32_t)s_ms->strlen(k_help_fallback_htm),
                              "fallback", &doc);
    }

    if (!s_v12->enter()) {
        html_doc_free(&doc);
        help_pkg_free(&pkg);
        return -3;
    }
    if (s_host->fs_bg_prefetch_dir) s_host->fs_bg_prefetch_dir(0U, 0U);

    bool mouse_on = (s_mouse && s_mouse->is_present && s_mouse->is_present());
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    if (mouse_on) {
        s_mouse->set_bounds(VGA12_W, VGA12_H);
        s_mouse->poll(&ms);
    }

    HelpHistEnt hist[HELP_HIST_MAX];
    int hist_top = 0;
    int32_t scroll_y      = 0;
    int32_t scroll_target = 0;
    int32_t sel_link      = -1;
    bool toc_open         = false;
    int32_t toc_sel       = (cur_idx >= 0) ? cur_idx : 0;
    int32_t toc_scroll    = 0;
    bool show_info        = false;
    bool has_try_key      = (s_host->kbd_try_getkey != NULL);
    bool need_render      = true;
    int vis_toc_rows      = (HTML_VIEW_H - HELP_TOC_HDR_H - 28) / HELP_TOC_ROW_H;
    if (vis_toc_rows < 1) vis_toc_rows = 1;

    for (;;) {
        int32_t max_sc = (doc.doc_h > HTML_VIEW_H) ? (doc.doc_h - HTML_VIEW_H) : 0;
        if (scroll_target < 0) scroll_target = 0;
        if (scroll_target > max_sc) scroll_target = max_sc;
        if (scroll_y < 0) scroll_y = 0;
        if (scroll_y > max_sc) scroll_y = max_sc;

        bool animating = html_smooth_step(&scroll_y, scroll_target, max_sc, has_try_key);

        if (toc_sel < 0) toc_sel = 0;
        if (pkg.count > 0U && toc_sel >= (int32_t)pkg.count) toc_sel = (int32_t)pkg.count - 1;
        if (toc_sel < toc_scroll) toc_scroll = toc_sel;
        if (toc_sel >= toc_scroll + vis_toc_rows) toc_scroll = toc_sel - vis_toc_rows + 1;
        if (toc_scroll < 0) toc_scroll = 0;

        if (need_render || animating) {
            help_render(&pkg, &doc, cur_idx, scroll_y, sel_link,
                        toc_open, toc_sel, toc_scroll, show_info, status_msg,
                        mouse_on ? &ms : NULL);
            status_msg[0] = 0;
            need_render = false;
        }

        uint16_t k = KEY_NONE;
        if (animating && !toc_open && !show_info) {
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
                if (toc_open) {
                    toc_sel -= (int32_t)ms.dz;
                } else {
                    scroll_target -= (int32_t)ms.dz * 48;
                }
                m_evt = true;
            }
            if (!got_k && (ms.pressed & MOUSE_BTN_RIGHT)) {
                k = toc_open ? KEY_ESC : KEY_BS;
                got_k = true;
            } else if (!got_k && (ms.pressed & MOUSE_BTN_LEFT)) {
                if (show_info) {
                    show_info = false;
                    m_evt = true;
                } else if (toc_open) {
                    if (ms.x >= HELP_TOC_W) {
                        toc_open = false;
                        m_evt = true;
                    } else if (ms.y >= HTML_VIEW_Y + HELP_TOC_HDR_H + 4) {
                        int r = (ms.y - (HTML_VIEW_Y + HELP_TOC_HDR_H + 4)) / HELP_TOC_ROW_H;
                        int32_t idx = toc_scroll + r;
                        if (r >= 0 && r < vis_toc_rows && idx >= 0 && idx < (int32_t)pkg.count) {
                            toc_sel = idx;
                            k = KEY_ENTER;
                            got_k = true;
                        }
                    }
                } else {
                    int32_t hit = html_hit_test_link(&doc, scroll_y, ms.x, ms.y);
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
            if (k == KEY_F1 || k == KEY_ESC || k == KEY_ENTER) show_info = false;
            continue;
        }

        if (toc_open) {
            if (k == KEY_TAB || k == KEY_ESC) {
                toc_open = false;
#ifdef BF64_HOST_TEST
                if (k == KEY_TAB) s_test_toc_toggles++;
#endif
            } else if (k == KEY_UP) {
                if (toc_sel > 0) toc_sel--;
            } else if (k == KEY_DOWN) {
                if (pkg.count > 0U && toc_sel + 1 < (int32_t)pkg.count) toc_sel++;
            } else if (k == KEY_PGUP) {
                toc_sel -= vis_toc_rows;
                if (toc_sel < 0) toc_sel = 0;
            } else if (k == KEY_PGDN) {
                if (pkg.count > 0U) {
                    toc_sel += vis_toc_rows;
                    if (toc_sel >= (int32_t)pkg.count) toc_sel = (int32_t)pkg.count - 1;
                }
            } else if (k == KEY_HOME) {
                toc_sel = 0;
            } else if (k == KEY_END) {
                if (pkg.count > 0U) toc_sel = (int32_t)pkg.count - 1;
            } else if (k == KEY_ENTER) {
                if (pkg_ok && toc_sel >= 0 && toc_sel < (int32_t)pkg.count) {
                    if (cur_idx >= 0 && cur_idx != toc_sel && hist_top < HELP_HIST_MAX) {
                        hist[hist_top].topic_idx = cur_idx;
                        hist[hist_top].scroll_y  = scroll_target;
                        hist[hist_top].sel_link  = sel_link;
                        hist_top++;
                    }
                    cur_idx = toc_sel;
                    (void)help_open_topic_idx(&pkg, cur_idx, &doc);
                    scroll_y = 0;
                    scroll_target = 0;
                    sel_link = -1;
                }
                toc_open = false;
            }
            continue;
        }

        if (k == KEY_ESC) break;

        if (k == KEY_TAB) {
            toc_open = true;
            if (cur_idx >= 0) toc_sel = cur_idx;
#ifdef BF64_HOST_TEST
            s_test_toc_toggles++;
#endif
        } else if (k == KEY_F1) {
            show_info = true;
        } else if (k == KEY_UP) {
            scroll_target -= 32;
        } else if (k == KEY_DOWN) {
            scroll_target += 32;
        } else if (k == KEY_PGUP) {
            scroll_target -= (HTML_VIEW_H - 48);
        } else if (k == KEY_PGDN) {
            scroll_target += (HTML_VIEW_H - 48);
        } else if (k == KEY_HOME) {
            scroll_target = 0;
        } else if (k == KEY_END) {
            scroll_target = max_sc;
        } else if (k == KEY_RIGHT) {
            if (doc.link_cnt > 0U) {
                sel_link = (sel_link + 1) % (int32_t)doc.link_cnt;
                int32_t ly = doc.links[sel_link].y;
                if (ly < scroll_target || ly > scroll_target + HTML_VIEW_H - 40) {
                    scroll_target = ly - 40;
                }
            }
        } else if (k == KEY_LEFT) {
            if (doc.link_cnt > 0U) {
                sel_link = (sel_link <= 0) ? ((int32_t)doc.link_cnt - 1) : (sel_link - 1);
                int32_t ly = doc.links[sel_link].y;
                if (ly < scroll_target || ly > scroll_target + HTML_VIEW_H - 40) {
                    scroll_target = ly - 40;
                }
            }
        } else if (k == 'h' || k == 'H') {
            if (pkg_ok) {
                int32_t hidx = help_pkg_find_topic(&pkg, "INDEX");
                if (hidx < 0) hidx = 0;
                if (cur_idx >= 0 && cur_idx != hidx && hist_top < HELP_HIST_MAX) {
                    hist[hist_top].topic_idx = cur_idx;
                    hist[hist_top].scroll_y  = scroll_target;
                    hist[hist_top].sel_link  = sel_link;
                    hist_top++;
                }
                cur_idx = hidx;
                (void)help_open_topic_idx(&pkg, cur_idx, &doc);
                scroll_y = 0;
                scroll_target = 0;
                sel_link = -1;
            }
        } else if (k == KEY_ENTER) {
            if (sel_link >= 0 && (uint32_t)sel_link < doc.link_cnt) {
                const char *href = doc.links[sel_link].href;
                if (href[0] == '#') {
                    int32_t ay = help_find_anchor_y(&doc, href + 1);
                    if (ay >= 0) scroll_target = ay - 8;
                    else help_copy_str(status_msg, (int)sizeof(status_msg), "Anchor not found");
                } else if (pkg_ok) {
                    const char *hash = NULL;
                    for (int hi = 0; href[hi]; hi++) {
                        if (href[hi] == '#') { hash = href + hi + 1; break; }
                    }
                    int32_t nidx = help_pkg_find_topic(&pkg, href);
                    if (nidx >= 0) {
                        if (cur_idx >= 0 && hist_top < HELP_HIST_MAX) {
                            hist[hist_top].topic_idx = cur_idx;
                            hist[hist_top].scroll_y  = scroll_target;
                            hist[hist_top].sel_link  = sel_link;
                            hist_top++;
                        }
                        cur_idx = nidx;
                        (void)help_open_topic_idx(&pkg, cur_idx, &doc);
                        scroll_y = 0;
                        scroll_target = 0;
                        sel_link = -1;
                        if (hash && hash[0]) {
                            int32_t ay = help_find_anchor_y(&doc, hash);
                            if (ay >= 0) { scroll_y = ay - 8; scroll_target = ay - 8; }
                        }
                    } else {
                        int sp = 0; status_msg[0] = 0;
                        s_ms->sb_append(status_msg, &sp, (int)sizeof(status_msg), "Topic not in package: ");
                        s_ms->sb_append(status_msg, &sp, (int)sizeof(status_msg), href);
                    }
                }
            }
        } else if (k == KEY_BS) {
            if (pkg_ok && hist_top > 0) {
                hist_top--;
                cur_idx = hist[hist_top].topic_idx;
                (void)help_open_topic_idx(&pkg, cur_idx, &doc);
                scroll_y = hist[hist_top].scroll_y;
                scroll_target = hist[hist_top].scroll_y;
                sel_link = hist[hist_top].sel_link;
            }
        }
    }

    s_v12->leave();
    html_doc_free(&doc);
    help_pkg_free(&pkg);
    return 0;
}
