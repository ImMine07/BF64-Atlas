#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas - TUI File Manager (C:\TOOL\FM.SYS)
 *   - Relocatable SYS1 module (load_addr = 0, R_386_32)
 *   - Navigation: UP/DOWN, RIGHT/ENTER (open), LEFT/BS (parent dir)
 *   - Modern shortcuts: Ctrl+C Copy, Ctrl+X Cut, Ctrl+V Paste, Del Delete,
 *     F2 Rename, F3 Open With (APPS.DB), F4 New Folder, F5 Drive, ESC Exit
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "FM.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};

#define FM_MAX_ENTS   128U
#define FM_VIEW_TOP   4
#define FM_VIEW_ROWS  18
#define FM_MAX_DEPTH  16

#define FM_ATTR_HDR   0x1E
#define FM_ATTR_ROW   0x1F
#define FM_ATTR_DIR   0x1B
#define FM_ATTR_SEL   0x70
#define FM_ATTR_INFO  0x1E

static const OsHostApi    *s_host;
static const OsServiceApi *s_svc;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MousePakApi  *s_mouse;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;
static uint16_t            s_owner_tid;

typedef struct {
    char      letter;
    DriveInfo di;
} FmDriveItem;

static char        s_drv;
static bool        s_in_drives;
static char        s_scan_drv;
static FmDriveItem s_drives[16];
static uint32_t    s_drv_cnt;

static void fm_draw_body(void);
static uint16_t    s_dir_stack[FM_MAX_DEPTH];
static char        s_dir_names[FM_MAX_DEPTH][26];
static int         s_depth;
static FmDirEntry *s_ents;
static uint32_t    s_cnt;
static int         s_sel;
static int         s_top;
static char        s_clip_path[96];
static char        s_clip_name[36];
static bool        s_clip_cut;
static char        s_status[56];

static void fm_set_status(const char *msg) {
    int i = 0;
    if (msg) {
        while (msg[i] && i < (int)sizeof(s_status) - 1) {
            s_status[i] = msg[i];
            i++;
        }
    }
    s_status[i] = 0;
}

static void fm_append_drv(char *out, int *p, int max_len, char drv) {
    if (DRV_IS_RAM_CODE(drv)) {
        s_ms->sb_char(out, p, max_len, DRV_RAM_BASE_LTR(drv));
        s_ms->sb_char(out, p, max_len, 'R');
        return;
    }
    s_ms->sb_char(out, p, max_len, drv);
}

static void fm_build_cur_path(char out[96]) {
    int p = 0;
    out[0] = 0;
    if (s_in_drives) {
        s_ms->sb_append(out, &p, 96, "Computer (Drives)");
        return;
    }
    fm_append_drv(out, &p, 96, s_drv);
    s_ms->sb_char(out, &p, 96, ':');
    if (s_depth == 0) {
        s_ms->sb_char(out, &p, 96, '\\');
        return;
    }
    for (int i = 1; i <= s_depth; i++) {
        s_ms->sb_char(out, &p, 96, '\\');
        s_ms->sb_append(out, &p, 96, s_dir_names[i]);
    }
}

static void fm_build_item_path(const FmDirEntry *e, char out[96]) {
    int p = 0;
    out[0] = 0;
    fm_build_cur_path(out);
    while (out[p]) p++;
    if (p > 0 && out[p - 1] != '\\') s_ms->sb_char(out, &p, 96, '\\');
    s_ms->sb_append(out, &p, 96, e->base);
    if (!e->is_dir && e->ext[0]) {
        s_ms->sb_char(out, &p, 96, '.');
        s_ms->sb_append(out, &p, 96, e->ext);
    }
}

static void fm_sort_entries(void) {
    for (uint32_t i = 0; i < s_cnt; i++) {
        for (uint32_t j = i + 1U; j < s_cnt; j++) {
            bool swap = false;
            if (s_ents[i].is_dir != s_ents[j].is_dir) {
                swap = (!s_ents[i].is_dir && s_ents[j].is_dir);
            } else {
                int c = s_ms->strcasecmp(s_ents[i].base, s_ents[j].base);
                if (c > 0 || (c == 0 && s_ms->strcasecmp(s_ents[i].ext, s_ents[j].ext) > 0)) {
                    swap = true;
                }
            }
            if (swap) {
                FmDirEntry tmp = s_ents[i];
                s_ents[i] = s_ents[j];
                s_ents[j] = tmp;
            }
        }
    }
}

static void fm_reload_drives(void) {
    s_drv_cnt = 0;
    s_cnt = 0;
    s_sel = -1;
    s_top = 0;
    if (s_host->fs_letter_to_dev_id && s_host->fs_probe_drive) {
        for (char ltr = 'A'; ltr <= 'Z' && s_drv_cnt < 16U; ltr++) {
            if (ltr <= 'F') {
                s_scan_drv = ltr;
                fm_draw_body();
            }
            uint8_t dev = 0;
            DriveInfo di;
            if (s_host->fs_letter_to_dev_id(ltr, &dev) &&
                s_host->fs_probe_drive(dev, &di)) {
                s_drives[s_drv_cnt].letter = ltr;
                s_drives[s_drv_cnt].di = di;
                s_drv_cnt++;
                s_cnt = s_drv_cnt;
                if (di.formatted && di.fs_type == FS_BFFS && s_host->fs_bg_prefetch_dir) {
                    s_host->fs_bg_prefetch_dir(dev, 0U);
                }
            }
        }
        for (char ltr = 'A'; ltr <= 'Z' && s_drv_cnt < 16U; ltr++) {
            char rcode = DRV_RAM_CODE(ltr);
            uint8_t dev = 0;
            DriveInfo di;
            if (s_host->fs_letter_to_dev_id(rcode, &dev) &&
                s_host->fs_probe_drive(dev, &di)) {
                s_drives[s_drv_cnt].letter = rcode;
                s_drives[s_drv_cnt].di = di;
                s_drv_cnt++;
                s_cnt = s_drv_cnt;
                if (di.formatted && di.fs_type == FS_BFFS && s_host->fs_bg_prefetch_dir) {
                    s_host->fs_bg_prefetch_dir(dev, 0U);
                }
            }
        }
    }
    s_scan_drv = 0;
    s_cnt = s_drv_cnt;
    s_sel = 0;
    s_top = 0;
}

static void fm_reload(void) {
    if (s_in_drives) {
        fm_reload_drives();
        return;
    }
    s_cnt = 0;
    uint16_t par = 0;
    uint16_t cur_id = s_dir_stack[s_depth];
    if (s_host->fs_list_dir &&
        s_host->fs_list_dir(s_drv, cur_id, s_ents, FM_MAX_ENTS, &s_cnt, &par)) {
        fm_sort_entries();
        if (s_host->fs_bg_prefetch_dir && s_host->fs_letter_to_dev_id) {
            uint8_t dev = 0;
            if (s_host->fs_letter_to_dev_id(s_drv, &dev)) {
                uint32_t pref = 0U;
                for (uint32_t i = 0; i < s_cnt && pref < 4U; i++) {
                    if (s_ents[i].is_dir && s_ents[i].dir_id != 0U) {
                        s_host->fs_bg_prefetch_dir(dev, s_ents[i].dir_id);
                        pref++;
                    }
                }
            }
        }
    } else {
        fm_set_status("Drive not ready or non-BFFS");
    }
    if (s_sel >= (int)s_cnt) s_sel = (s_cnt > 0) ? (int)s_cnt - 1 : 0;
    if (s_sel < 0) s_sel = 0;
    if (s_top > s_sel) s_top = s_sel;
    if (s_sel >= s_top + FM_VIEW_ROWS) s_top = s_sel - FM_VIEW_ROWS + 1;
    if (s_top < 0) s_top = 0;
}

static void fm_pad_append(char *dst, int *pos, int max, const char *s, int width) {
    int n = 0;
    while (s[n] && n < width) {
        s_ms->sb_char(dst, pos, max, s[n]);
        n++;
    }
    while (n < width) {
        s_ms->sb_char(dst, pos, max, ' ');
        n++;
    }
}

static void fm_pad_to_80(char line[81], int pos) {
    while (pos < 80) line[pos++] = ' ';
    line[80] = 0;
}

static void fm_draw_chrome(void) {
    s_tui->draw_base("BF64 Atlas - File Manager",
                     "ARROWS=Nav ENTER=Open F3=OpenWith ^C/^X/^V=Clip F2=Ren F4=Dir F5=Drv ESC");
    s_vga->fill_rect(22, 0, 22, 79, (char)0xC4, SM_TEXT);
    s_vga->cursor_enable(false);
}

static void fm_draw_body(void) {
    char curp[96];
    fm_build_cur_path(curp);
    char hdr[81];
    int hp = 0; hdr[0] = 0;
    s_ms->sb_append(hdr, &hp, 81, " Path: ");
    s_ms->sb_append(hdr, &hp, 81, curp);
    if (s_clip_path[0]) {
        s_ms->sb_append(hdr, &hp, 81, s_clip_cut ? "  [CUT: " : "  [COPY: ");
        s_ms->sb_append(hdr, &hp, 81, s_clip_name);
        s_ms->sb_char(hdr, &hp, 81, ']');
    }
    fm_pad_to_80(hdr, hp);
    s_vga->print_at(2, 0, hdr, FM_ATTR_HDR);

    char colhdr[81];
    int cp = 0; colhdr[0] = 0;
    s_ms->sb_append(colhdr, &cp, 81, s_in_drives
        ? " DRIVE   MEDIA        FORMAT      ACCESS    CAPACITY"
        : " NAME                       EXT       OWNER   SIZE");
    fm_pad_to_80(colhdr, cp);
    s_vga->print_at(3, 0, colhdr, 0x17);

    char blank[81];
    fm_pad_to_80(blank, 0);

    for (int i = 0; i < FM_VIEW_ROWS; i++) {
        int idx = s_top + i;
        int row = FM_VIEW_TOP + i;
        if (idx >= (int)s_cnt) {
            if (s_in_drives && s_scan_drv && idx == (int)s_cnt) {
                char msg[81];
                int mp = 0; msg[0] = 0;
                s_ms->sb_append(msg, &mp, 81, "  Loading drives... Scanning ");
                s_ms->sb_char(msg, &mp, 81, s_scan_drv);
                s_ms->sb_append(msg, &mp, 81, ":");
                fm_pad_to_80(msg, mp);
                s_vga->print_at(row, 0, msg, SM_YEL);
            } else if (s_cnt == 0 && i == 0) {
                char emp[81];
                int ep = 0; emp[0] = 0;
                s_ms->sb_append(emp, &ep, 81, s_in_drives ? "  (No drives detected)" : "  (Empty directory)");
                fm_pad_to_80(emp, ep);
                s_vga->print_at(row, 0, emp, 0x17);
            } else {
                s_vga->print_at(row, 0, blank, FM_ATTR_ROW);
            }
            continue;
        }

        if (s_in_drives) {
            const FmDriveItem *d = &s_drives[idx];
            uint8_t attr = (idx == s_sel) ? FM_ATTR_SEL : FM_ATTR_DIR;
            char line[81];
            int lp = 0; line[0] = 0;
            s_ms->sb_char(line, &lp, 81, ' ');
            char dl[5];
            int dp = 0; dl[0] = 0;
            fm_append_drv(dl, &dp, 5, d->letter);
            s_ms->sb_char(dl, &dp, 5, ':');
            fm_pad_append(line, &lp, 81, dl, 8);
            const char *dtype = d->di.is_ramdisk ? "RAM Disk"
                              : (d->di.is_floppy ? "Floppy" : "Hard Disk");
            fm_pad_append(line, &lp, 81, dtype, 13);
            const char *fmt = "UNFORMATTED";
            if (d->di.is_bf64app)       fmt = "BF64APP";
            else if (d->di.is_bf64exec) fmt = "BF64EXEC";
            else if (d->di.fs_type == FS_BFFS)   fmt = "BFFS";
            else if (d->di.fs_type == FS_BF64FS) fmt = "BF64FS";
            fm_pad_append(line, &lp, 81, fmt, 12);
            const char *acc = d->di.hw_ro ? "[HW-RO]" : (d->di.sw_ro ? "[SW-RO]" : "[RW]");
            fm_pad_append(line, &lp, 81, acc, 10);
            uint32_t kb = d->di.total_sectors >> 1;
            if (kb >= 2048U) {
                s_ms->sb_u32(line, &lp, 81, kb >> 10);
                s_ms->sb_append(line, &lp, 81, " MB");
            } else {
                s_ms->sb_u32(line, &lp, 81, kb);
                s_ms->sb_append(line, &lp, 81, " KB");
            }
            fm_pad_to_80(line, lp);
            s_vga->print_at(row, 0, line, attr);
            continue;
        }

        const FmDirEntry *e = &s_ents[idx];
        uint8_t attr = (idx == s_sel) ? FM_ATTR_SEL : (e->is_dir ? FM_ATTR_DIR : FM_ATTR_ROW);
        char line[81];
        int lp = 0; line[0] = 0;
        s_ms->sb_char(line, &lp, 81, ' ');
        fm_pad_append(line, &lp, 81, e->base, 27);
        fm_pad_append(line, &lp, 81, e->is_dir ? "<DIR>" : (e->ext[0] ? e->ext : "-"), 10);
        const char *own = (e->attr & BFFS_ATTR_KERN) ? "KERN" :
                          ((e->attr & BFFS_ATTR_SYS) ? "SYS" : "USR");
        fm_pad_append(line, &lp, 81, own, 8);
        if (e->is_dir) {
            s_ms->sb_append(line, &lp, 81, "-");
        } else {
            s_ms->sb_u32(line, &lp, 81, e->size);
            s_ms->sb_append(line, &lp, 81, " B");
        }
        fm_pad_to_80(line, lp);
        s_vga->print_at(row, 0, line, attr);
    }

    char info[81];
    int ip = 0; info[0] = 0;
    if (s_in_drives && s_scan_drv) {
        s_ms->sb_append(info, &ip, 81, " Loading drives... Scanning ");
        s_ms->sb_char(info, &ip, 81, s_scan_drv);
        s_ms->sb_append(info, &ip, 81, ": (please wait)");
    } else if (s_in_drives) {
        s_ms->sb_append(info, &ip, 81, " Drives: ");
        s_ms->sb_u32(info, &ip, 81, s_drv_cnt);
        s_ms->sb_append(info, &ip, 81, "  | ENTER/RIGHT=Open or Run   F5=Rescan");
    } else {
        s_ms->sb_append(info, &ip, 81, " Items: ");
        s_ms->sb_u32(info, &ip, 81, s_cnt);
        s_ms->sb_append(info, &ip, 81, "  | LEFT/BS at root=Drives   F5=Drives");
    }
    if (s_status[0]) {
        s_ms->sb_append(info, &ip, 81, "  | ");
        s_ms->sb_append(info, &ip, 81, s_status);
    }
    fm_pad_to_80(info, ip);
    s_vga->print_at(23, 0, info, FM_ATTR_INFO);
}

static void fm_draw_all(void) {
    fm_draw_chrome();
    fm_draw_body();
}

static bool fm_prompt_text(const char *title, const char *prompt, char out[40]) {
    s_tui->draw_dialog(title);
    s_tui->clear_dialog();
    s_vga->print_center(9, prompt, SM_HDR);
    s_tui->draw_status("ENTER=Confirm   ESC=Cancel");

    char buf[40];
    int len = 0;
    while (out[len] && len < 34) { buf[len] = out[len]; len++; }
    buf[len] = 0;

    for (;;) {
        s_vga->fill_rect(12, 20, 12, 60, ' ', 0x70);
        s_vga->print_at(12, 21, buf, 0x70);
        s_vga->cursor_enable(true);
        s_vga->cursor_set(12, 21 + len);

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
        else if (k >= 0x21 && k <= 0x7E && len < 34) {
            buf[len++] = (char)k;
            buf[len] = 0;
        }
    }
}

static void fm_show_err(const char *title, int rc) {
    s_tui->draw_dialog(title);
    if (rc == BF64_ERR_ACCESS) {
        s_tui->notice("Access denied (protected KERN/SYS file).", SM_RED,
                      "Press any key to continue.", SM_YEL);
    } else if (rc == BF64_ERR_IN_USE) {
        s_tui->notice("File is currently in use by a running task.", SM_RED,
                      "Press any key to continue.", SM_YEL);
    } else if (rc == BF64_ERR_HW_RO || rc == BF64_ERR_RO) {
        s_tui->notice("Target drive is read-only / write-protected.", SM_RED,
                      "Press any key to continue.", SM_YEL);
    } else {
        s_tui->notice("Operation failed (invalid name, not found, or disk full).", SM_RED,
                      "Press any key to continue.", SM_YEL);
    }
}

static void fm_open_with_app(const char *app_name, const char *full_path) {
    if (!s_svc) return;
    if (s_ms->strcasecmp(app_name, "EDIT") == 0) {
        if (s_svc->exec_edit) s_svc->exec_edit(full_path);
        s_kbd->flush();
        return;
    }
    if (s_ms->strcasecmp(app_name, "BF") == 0) {
        s_host->vga_init_shell();
        if (s_svc->exec_bf_run) s_svc->exec_bf_run(full_path);
        s_vga->shell_puts("\n--- Press any key to return to File Manager ---");
        (void)s_kbd->getkey();
        s_kbd->flush();
        return;
    }
    char cmd[128];
    int cp = 0; cmd[0] = 0;
    s_ms->sb_append(cmd, &cp, (int)sizeof(cmd), app_name);
    s_ms->sb_char(cmd, &cp, (int)sizeof(cmd), ' ');
    s_ms->sb_append(cmd, &cp, (int)sizeof(cmd), full_path);
    s_host->vga_init_shell();
    if (s_svc->exec_direct) (void)s_svc->exec_direct(cmd);
    s_kbd->flush();
}

static void fm_open_default(const FmDirEntry *e) {
    if (e->is_dir) {
        if (s_depth + 1 < FM_MAX_DEPTH) {
            s_depth++;
            s_dir_stack[s_depth] = e->dir_id;
            int i = 0;
            while (e->base[i] && i < 24) { s_dir_names[s_depth][i] = e->base[i]; i++; }
            s_dir_names[s_depth][i] = 0;
            s_sel = 0;
            s_top = 0;
            fm_reload();
        }
        return;
    }

    char full[96];
    fm_build_item_path(e, full);

    if (s_ms->strcasecmp(e->ext, "SYS") == 0 || s_ms->strcasecmp(e->ext, "APP") == 0) {
        s_host->vga_init_shell();
        if (s_svc && s_svc->exec_direct) (void)s_svc->exec_direct(full);
        s_kbd->flush();
        return;
    }

    char app[20];
    app[0] = 0;
    if (e->ext[0] && s_host->fs_apps_find_by_ext && s_host->fs_apps_find_by_ext(e->ext, app)) {
        fm_open_with_app(app, full);
        return;
    }
    fm_open_with_app("EDIT", full);
}

static void fm_open_with_dialog(const FmDirEntry *e) {
    if (e->is_dir || !s_host->fs_apps_list_entries) return;
    AppDbEntry *apps = (AppDbEntry *)s_heap->zalloc(APPS_DB_MAX * (uint32_t)sizeof(AppDbEntry), s_owner_tid);
    if (!apps) return;
    uint32_t acnt = s_host->fs_apps_list_entries(apps, APPS_DB_MAX);
    if (acnt == 0) {
        s_heap->free(apps);
        fm_set_status("No apps in APPS.DB");
        return;
    }

    int asel = 0;
    int atop = 0;
    const int vis = 8;
    for (;;) {
        s_tui->draw_dialog("Open With (APPS.DB)");
        s_tui->clear_dialog();
        s_vga->print_center(7, "Select application to open file:", SM_HDR);
        for (int i = 0; i < vis; i++) {
            int idx = atop + i;
            if (idx >= (int)acnt) break;
            char row[44];
            int rp = 0; row[0] = 0;
            fm_pad_append(row, &rp, (int)sizeof(row), apps[idx].app_name, 14);
            s_ms->sb_append(row, &rp, (int)sizeof(row), apps[idx].exec_path);
            uint8_t a = (idx == asel) ? 0x70 : SM_TEXT;
            s_vga->fill_rect(9 + i, 16, 9 + i, 63, ' ', a);
            s_vga->print_at(9 + i, 17, row, a);
        }
        s_tui->draw_status("UP/DOWN=Select   ENTER=Open   ESC=Cancel");

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) { s_heap->free(apps); return; }
        if (k == KEY_UP && asel > 0) {
            asel--;
            if (asel < atop) atop = asel;
        } else if (k == KEY_DOWN && asel + 1 < (int)acnt) {
            asel++;
            if (asel >= atop + vis) atop = asel - vis + 1;
        } else if (k == KEY_ENTER) {
            char chosen[20];
            s_ms->memcpy(chosen, apps[asel].app_name, sizeof(chosen));
            s_heap->free(apps);
            char full[96];
            fm_build_item_path(e, full);
            fm_open_with_app(chosen, full);
            return;
        }
    }
}

int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host = host;
    s_svc  = host->os_svc_slot ? *host->os_svc_slot : NULL;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd   = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_mouse = (const MousePakApi *)host->pak_reg->get("mouse.pak");
    s_ms    = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap  = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms || !s_heap) return -2;
    s_owner_tid = (host->sched_current_tid && host->sched_current_tid())
                ? host->sched_current_tid() : TID_USER_APP;

    s_ents = (FmDirEntry *)s_heap->zalloc(FM_MAX_ENTS * (uint32_t)sizeof(FmDirEntry), s_owner_tid);
    if (!s_ents) return -3;

    s_drv = host->get_cur_drive ? host->get_cur_drive() : 'C';
    if (args && args[0]) {
        char a0 = s_ms->toupper(args[0]);
        if (a0 >= 'A' && a0 <= 'Z' && s_ms->toupper(args[1]) == 'R' && args[2] == ':') {
            s_drv = DRV_RAM_CODE(a0);
        } else if (args[1] == ':') {
            s_drv = a0;
        }
    }
    if (!DRV_IS_VALID_CODE(s_drv)) s_drv = 'C';

    s_in_drives = false;
    s_scan_drv = 0;
    s_drv_cnt = 0;
    s_depth = 0;
    s_dir_stack[0] = 0;
    s_dir_names[0][0] = 0;
    s_sel = 0;
    s_top = 0;
    s_clip_path[0] = 0;
    s_clip_name[0] = 0;
    s_clip_cut = false;
    fm_set_status("Ready");
    fm_reload();
    fm_draw_all();

    bool mouse_on = (s_mouse && s_mouse->is_present && s_mouse->is_present() && s_host->kbd_try_getkey);
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    if (mouse_on) {
        s_mouse->set_bounds(640, 400);
        s_mouse->poll(&ms);
    }

    for (;;) {
        uint16_t k = KEY_NONE;
        if (mouse_on) {
            bool got_k = s_host->kbd_try_getkey(&k);
            s_mouse->poll(&ms);
            bool m_redraw = false;
            if (ms.dx != 0 || ms.dy != 0) {
                s_vga->cursor_enable(true);
                s_vga->cursor_set(ms.y / 16, ms.x / 8);
            }
            if (ms.dz != 0 && s_cnt > 0U) {
                s_sel -= (int)ms.dz * 2;
                if (s_sel < 0) s_sel = 0;
                if (s_sel >= (int)s_cnt) s_sel = (int)s_cnt - 1;
                m_redraw = true;
            }
            if (!got_k && (ms.pressed & MOUSE_BTN_RIGHT)) {
                k = KEY_BS;
                got_k = true;
            } else if (!got_k && (ms.pressed & MOUSE_BTN_LEFT)) {
                int mrow = ms.y / 16;
                if (mrow >= FM_VIEW_TOP && mrow < FM_VIEW_TOP + FM_VIEW_ROWS) {
                    int idx = s_top + (mrow - FM_VIEW_TOP);
                    if (idx >= 0 && idx < (int)s_cnt) {
                        if (idx == s_sel) {
                            k = KEY_ENTER;
                            got_k = true;
                        } else {
                            s_sel = idx;
                            m_redraw = true;
                        }
                    }
                }
            }
            if (!got_k) {
                if (m_redraw) {
                    if (s_sel < s_top) s_top = s_sel;
                    if (s_sel >= s_top + FM_VIEW_ROWS) s_top = s_sel - FM_VIEW_ROWS + 1;
                    if (s_top < 0) s_top = 0;
                    fm_draw_body();
                } else if (s_host->sched_sleep_ticks) {
                    s_host->sched_sleep_ticks(2U);
                } else if (s_host->sched_yield) {
                    s_host->sched_yield();
                }
                continue;
            }
        } else {
            k = s_kbd->getkey();
        }
        bool need_chrome = false;
        s_status[0] = 0;

        if (k == KEY_ESC || k == 0x11 /* Ctrl+Q */) {
            break;
        } else if (k == KEY_F1) {
            if (s_svc && s_svc->exec_direct) {
                (void)s_svc->exec_direct("HELP FM");
                s_kbd->flush();
                need_chrome = true;
            }
        } else if (k == KEY_UP) {
            if (s_sel > 0) s_sel--;
        } else if (k == KEY_DOWN) {
            if (s_sel + 1 < (int)s_cnt) s_sel++;
        } else if (k == KEY_HOME) {
            s_sel = 0;
        } else if (k == KEY_END) {
            s_sel = (s_cnt > 0) ? (int)s_cnt - 1 : 0;
        } else if (k == KEY_PGUP) {
            s_sel -= (FM_VIEW_ROWS - 2);
            if (s_sel < 0) s_sel = 0;
        } else if (k == KEY_PGDN) {
            s_sel += (FM_VIEW_ROWS - 2);
            if (s_sel >= (int)s_cnt) s_sel = (s_cnt > 0) ? (int)s_cnt - 1 : 0;
        } else if (k == KEY_LEFT || k == KEY_BS) {
            if (!s_in_drives) {
                if (s_depth > 0) {
                    s_depth--;
                    s_sel = 0;
                    s_top = 0;
                    fm_reload();
                } else {
                    char prev_drv = s_drv;
                    s_in_drives = true;
                    s_sel = 0;
                    s_top = 0;
                    fm_reload_drives();
                    for (uint32_t i = 0; i < s_drv_cnt; i++) {
                        if (s_drives[i].letter == prev_drv) { s_sel = (int)i; break; }
                    }
                }
            }
        } else if (k == KEY_RIGHT || k == KEY_ENTER) {
            if (s_in_drives) {
                if (s_cnt > 0 && s_sel < (int)s_drv_cnt) {
                    const FmDriveItem *d = &s_drives[s_sel];
                    if (d->di.formatted && d->di.fs_type == FS_BFFS) {
                        s_drv = d->letter;
                        s_in_drives = false;
                        s_depth = 0;
                        s_dir_stack[0] = 0;
                        s_sel = 0;
                        s_top = 0;
                        fm_reload();
                    } else if (d->di.is_bf64app || d->di.is_bf64exec) {
                        s_host->vga_init_shell();
                        if (s_svc && s_svc->launch_exec) s_svc->launch_exec(d->letter);
                        s_kbd->flush();
                        fm_draw_chrome();
                        need_chrome = false;
                        fm_reload_drives();
                    } else {
                        s_tui->draw_dialog("Drive Not Browsable");
                        s_tui->notice("This disk is not formatted as Unified BFFS.", SM_YEL,
                                      "Use FORMAT or CONVERT, or RUN external app disks.", SM_TEXT);
                        need_chrome = true;
                    }
                }
            } else if (s_cnt > 0) {
                bool was_dir = s_ents[s_sel].is_dir;
                fm_open_default(&s_ents[s_sel]);
                if (!was_dir) need_chrome = true;
                fm_reload();
            }
        } else if (k == KEY_F5) {
            s_in_drives = true;
            s_sel = 0;
            s_top = 0;
            fm_reload_drives();
            fm_set_status("Drives rescanned");
        } else if (!s_in_drives && (k == 'b' || k == 'B')) {
            if (s_cnt > 0 && !s_ents[s_sel].is_dir && s_svc && s_svc->exec_bg &&
                s_ms->strcasecmp(s_ents[s_sel].ext, "BF") == 0) {
                char fpath[96];
                fm_build_item_path(&s_ents[s_sel], fpath);
                s_svc->exec_bg(fpath);
                fm_set_status("Started in background child task (check TASK)");
            } else {
                fm_set_status("Select a .BF file to run in background (B)");
            }
        } else if (!s_in_drives && (k == 0x03 /* Ctrl+C */ || k == 0x18 /* Ctrl+X */)) {
            if (s_cnt > 0 && !s_ents[s_sel].is_dir) {
                fm_build_item_path(&s_ents[s_sel], s_clip_path);
                int np = 0; s_clip_name[0] = 0;
                s_ms->sb_append(s_clip_name, &np, (int)sizeof(s_clip_name), s_ents[s_sel].base);
                if (s_ents[s_sel].ext[0]) {
                    s_ms->sb_char(s_clip_name, &np, (int)sizeof(s_clip_name), '.');
                    s_ms->sb_append(s_clip_name, &np, (int)sizeof(s_clip_name), s_ents[s_sel].ext);
                }
                s_clip_cut = (k == 0x18);
                fm_set_status(s_clip_cut ? "Cut to clipboard" : "Copied to clipboard");
            } else {
                fm_set_status("Select a file to copy/cut");
            }
        } else if (!s_in_drives && k == 0x16 /* Ctrl+V */) {
            if (s_clip_path[0] && s_clip_name[0]) {
                char dst[96];
                int dp = 0; dst[0] = 0;
                fm_build_cur_path(dst);
                while (dst[dp]) dp++;
                if (dp > 0 && dst[dp - 1] != '\\') s_ms->sb_char(dst, &dp, (int)sizeof(dst), '\\');
                s_ms->sb_append(dst, &dp, (int)sizeof(dst), s_clip_name);

                int rc = s_clip_cut
                    ? (s_host->fs_move_file ? s_host->fs_move_file(s_clip_path, dst) : BF64_ERR_INVALID)
                    : (s_host->fs_copy_file ? s_host->fs_copy_file(s_clip_path, dst) : BF64_ERR_INVALID);
                if (rc == BF64_OK) {
                    if (s_clip_cut) { s_clip_path[0] = 0; s_clip_name[0] = 0; s_clip_cut = false; }
                    fm_set_status("Pasted OK");
                    fm_reload();
                } else {
                    fm_show_err("Paste Failed", rc);
                    need_chrome = true;
                }
            } else {
                fm_set_status("Clipboard is empty");
            }
        } else if (!s_in_drives && (k == KEY_F3 || k == 'o' || k == 'O')) {
            if (s_cnt > 0 && !s_ents[s_sel].is_dir) {
                fm_open_with_dialog(&s_ents[s_sel]);
                need_chrome = true;
                fm_reload();
            }
        } else if (!s_in_drives && k == KEY_F2) {
            if (s_cnt > 0) {
                char newn[40];
                int np = 0; newn[0] = 0;
                s_ms->sb_append(newn, &np, (int)sizeof(newn), s_ents[s_sel].base);
                if (!s_ents[s_sel].is_dir && s_ents[s_sel].ext[0]) {
                    s_ms->sb_char(newn, &np, (int)sizeof(newn), '.');
                    s_ms->sb_append(newn, &np, (int)sizeof(newn), s_ents[s_sel].ext);
                }
                if (fm_prompt_text("Rename Item", "Enter new name:", newn)) {
                    char oldp[96], newp[96], cmd[200];
                    fm_build_item_path(&s_ents[s_sel], oldp);
                    int p2 = 0; newp[0] = 0;
                    fm_build_cur_path(newp);
                    while (newp[p2]) p2++;
                    if (p2 > 0 && newp[p2 - 1] != '\\') s_ms->sb_char(newp, &p2, (int)sizeof(newp), '\\');
                    s_ms->sb_append(newp, &p2, (int)sizeof(newp), newn);
                    int cp = 0; cmd[0] = 0;
                    s_ms->sb_append(cmd, &cp, (int)sizeof(cmd), oldp);
                    s_ms->sb_char(cmd, &cp, (int)sizeof(cmd), ' ');
                    s_ms->sb_append(cmd, &cp, (int)sizeof(cmd), newp);
                    if (s_host->cmd_rename_file) s_host->cmd_rename_file(cmd);
                    fm_set_status("Renamed");
                    fm_reload();
                }
                need_chrome = true;
            }
        } else if (!s_in_drives && (k == KEY_F4 || k == 'n' || k == 'N')) {
            char dname[40];
            dname[0] = 0;
            if (fm_prompt_text("New Folder", "Enter folder name:", dname)) {
                char full[96];
                int fp = 0; full[0] = 0;
                fm_build_cur_path(full);
                while (full[fp]) fp++;
                if (fp > 0 && full[fp - 1] != '\\') s_ms->sb_char(full, &fp, (int)sizeof(full), '\\');
                s_ms->sb_append(full, &fp, (int)sizeof(full), dname);
                if (s_host->cmd_mkdir) s_host->cmd_mkdir(full);
                fm_set_status("Folder created");
                fm_reload();
            }
            need_chrome = true;
        } else if (!s_in_drives && k == KEY_DEL) {
            if (s_cnt > 0) {
                char full[96];
                fm_build_item_path(&s_ents[s_sel], full);
                if (s_tui->confirm_window("BF64 Atlas - File Manager", "Delete Item",
                                          full,
                                          "Protected KERN/SYS and IN-USE items cannot be deleted.",
                                          "Delete this item? [Y/N]",
                                          "Y=Delete   N/ESC=Cancel")) {
                    if (s_ents[s_sel].is_dir) {
                        if (s_host->cmd_rmdir) s_host->cmd_rmdir(full);
                    } else {
                        if (s_host->cmd_del_file) s_host->cmd_del_file(full);
                    }
                    fm_set_status("Delete requested");
                    fm_reload();
                }
                need_chrome = true;
            }
        }

        if (s_sel < s_top) s_top = s_sel;
        if (s_sel >= s_top + FM_VIEW_ROWS) s_top = s_sel - FM_VIEW_ROWS + 1;
        if (s_top < 0) s_top = 0;
        if (need_chrome) {
            if (mouse_on) {
                s_mouse->set_bounds(640, 400);
                s_mouse->poll(&ms);
            }
            fm_draw_chrome();
        }
        fm_draw_body();
    }

    s_heap->free(s_ents);
    s_vga->cursor_enable(true);
    s_host->vga_init_shell();
    return 0;
}
