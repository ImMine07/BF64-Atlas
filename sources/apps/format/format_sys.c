#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Standalone Disk Format Utility (C:\TOOL\FORMAT.SYS)
 *   - Relocatable SYS1 tool (kalloc + R_386_32)
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "FORMAT.SYS",
    0, /* relocatable */
    0,
    0,
    0,
    0,
    0
};

static const OsHostApi    *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;

static void fmt_phase_cb(const char *msg) {
    s_vga->fill_rect(11, 10, 11, 69, ' ', SM_TEXT);
    s_vga->print_center(11, msg, SM_HDR);
}

static bool parse_drive_arg(const char *arg, char *out_ltr) {
    const char *p = s_ms->skip_spaces(arg);
    if (!p[0] || p[1] != ':') return false;
    char c = s_ms->toupper(p[0]);
    if (c < 'A' || c > 'Z') return false;
    if (*s_ms->skip_spaces(p + 2) != 0) return false;
    *out_ltr = c;
    return true;
}

static int select_drive(DriveInfo drvs[MAX_ALL_DRIVES]) {
    int cnt = 0, sel = 0, top = 0;
    for (;;) {
        s_tui->draw_base(BF64_OS_NAME " - Disk Format Utility", "Scanning storage devices... Please wait.");
        s_tui->draw_dialog("Disk Format Utility");
        s_vga->print_center(11, "Scanning IDE, SATA, and Floppy drives...", SM_HDR);
        s_host->ata_rescan();
        cnt = 0;
        for (int idx = 0; idx < (int)MAX_ALL_DRIVES; idx++) {
            uint8_t dev_id = s_host->pak_drive_slot_to_dev_id(idx);
            if (s_host->fs_probe_drive(dev_id, &drvs[cnt])) cnt++;
        }
        if (sel >= cnt) sel = 0;
        top = 0;

        for (;;) {
            if (sel < top) top = sel;
            if (sel >= top + 6) top = sel - 5;

            s_tui->draw_base(BF64_OS_NAME " - Disk Format Utility", "UP/DOWN=Select   ENTER=Continue   R=Refresh   ESC=Close");
            s_tui->draw_dialog("Disk Format Utility");
            s_vga->print_center(7, "Select a volume and press ENTER to format.", SM_YEL);
            s_vga->print_at(9, 12, "AVAILABLE VOLUMES (FILE SYSTEM, USED/TOTAL KB):", SM_HDR);

            if (cnt == 0) {
                s_vga->print_center(13, "No drives detected.", SM_RED);
            } else {
                for (int r = 0; r < 6 && (top + r) < cnt; r++) {
                    int idx = top + r;
                    char line[56];
                    s_host->pak_format_drive_summary(&drvs[idx], line, (int)sizeof(line));
                    int row = 11 + r;
                    uint8_t attr = (idx == sel) ? 0x70 : SM_TEXT;
                    s_vga->fill_rect(row, 12, row, 67, ' ', attr);
                    s_vga->print_at(row, 13, (idx == sel) ? "> " : "  ", attr);
                    s_vga->print_at(row, 15, line, attr);
                }
            }

            uint16_t k = s_kbd->getkey();
            if (k == KEY_ESC) return -1;
            if (k == 'r' || k == 'R') break;
            if (k == KEY_UP   && sel > 0)       sel--;
            if (k == KEY_DOWN && sel + 1 < cnt) sel++;
            if (k == KEY_ENTER && cnt > 0) return sel;
        }
    }
}

static bool format_one_drive(const DriveInfo *di) {
    bool is_sys_priv = (s_host->cur_priv && s_host->cur_priv() >= PRIV_SYSTEM);
    if (di->ata_idx == 0 && !is_sys_priv) {
        s_tui->notice("ERROR: C: is the protected System Drive.", SM_RED,
                      "Use SYSTEM FORMAT C: or boot Setup floppy.", SM_YEL);
        return false;
    }
    if ((di->is_bf64exec || di->is_bf64app) && !is_sys_priv) {
        s_tui->notice("ERROR: Protected bf64exec / bf64app media!", SM_RED,
                      "Use SYSTEM FORMAT to override media protection.", SM_YEL);
        return false;
    }

    int mode = 0;
    for (;;) {
        s_tui->draw_dialog("Format Options");
        char h[48];
        int p = 0; h[0] = 0;
        s_ms->sb_append(h, &p, (int)sizeof(h), "Target Drive: ");
        s_ms->sb_char(h, &p, (int)sizeof(h), di->letter);
        s_ms->sb_append(h, &p, (int)sizeof(h), ":  (BFFS v1, 4 KB Clusters)");
        s_vga->print_center(8, h, SM_HDR);
        s_tui->draw_2opt(mode, "[1] Quick Format (BFFS)", "[2] Full Format (Zero + Verify)");
        s_tui->draw_status("UP/DOWN=Select   ENTER/1/2=Continue   ESC=Back");
        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) return false;
        if (k == KEY_UP) mode = 0;
        else if (k == KEY_DOWN) mode = 1;
        else if (k == '1') mode = 0;
        else if (k == '2') mode = 1;
        else if (k == KEY_ENTER) break;
    }

    if (!s_tui->confirm_window(BF64_OS_NAME " - Disk Format Utility",
                               di->ata_idx == 0 ? "Confirm SYSTEM Format (C:)" : "Confirm Format",
                               di->ata_idx == 0
                                   ? "WARNING: Formatting C: erases OS files (" BFFS_SYS_FILENAME ", OS.SYS)!"
                                   : "WARNING: All files on this drive will be erased!",
                               "The volume will be formatted using BFFS v1.",
                               "Proceed with BFFS format? [Y/N]",
                               "Y=Format   N/ESC=Cancel")) {
        return false;
    }

    s_tui->draw_dialog("Formatting Volume...");
    s_tui->draw_bar_frame();
    s_host->tui_set_bar_label("Progress: ");
    uint16_t files_out = 0;
    bool ok = s_host->fs_format_drive(di->ata_idx, di->base_lba, di->total_sectors, (mode == 1),
                                      &files_out, fmt_phase_cb, s_tui->update_bar);
    if (ok) {
        s_tui->notice("BFFS format completed successfully.", SM_GRN,
                      "Press any key to continue.", SM_YEL);
    } else {
        s_tui->notice("ERROR: Format failed (I/O or media error).", SM_RED,
                      "Press any key to continue.", SM_YEL);
    }
    return ok;
}

int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return 0;
    s_host = host;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd  = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_ms   = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms) return 0;

    const char *a = args ? s_ms->skip_spaces(args) : "";
    if (*a != 0) {
        char ltr = 0;
        if (!parse_drive_arg(a, &ltr)) {
            s_vga->shell_puts("error: invalid syntax\n");
            return 0;
        }
        uint8_t dev_id = 0;
        DriveInfo di;
        if (!s_host->fs_letter_to_dev_id(ltr, &dev_id) || !s_host->fs_probe_drive(dev_id, &di)) {
            s_vga->shell_puts("error: device not found\n");
            return 0;
        }
        s_tui->draw_base(BF64_OS_NAME " - Disk Format Utility", "Disk Format Utility");
        s_tui->draw_dialog("Disk Format Utility");
        (void)format_one_drive(&di);
        return 1;
    }

    DriveInfo drvs[MAX_ALL_DRIVES];
    for (;;) {
        int idx = select_drive(drvs);
        if (idx < 0) break;
        (void)format_one_drive(&drvs[idx]);
    }
    return 1;
}
