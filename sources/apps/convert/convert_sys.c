#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Standalone BFFS Migration Utility (C:\TOOL\CONVERT.SYS)
 *   - Relocatable SYS1 tool (kalloc + R_386_32)
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "CONVERT.SYS",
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

static void conv_phase_cb(const char *msg) {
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
        s_tui->draw_base(BF64_OS_NAME " - BFFS Migration Utility", "Scanning storage devices... Please wait.");
        s_tui->draw_dialog("BF64FS -> BFFS Migration");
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

            s_tui->draw_base(BF64_OS_NAME " - BFFS Migration Utility", "UP/DOWN=Select   ENTER=Continue   R=Refresh   ESC=Close");
            s_tui->draw_dialog("BF64FS -> BFFS Migration");
            s_vga->print_center(7, "Select a legacy BF64FS volume to migrate to BFFS.", SM_YEL);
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

static void convert_one_drive(const DriveInfo *di) {
    if (!di->formatted || di->fs_type != FS_BF64FS) {
        s_tui->notice("This drive is not a legacy BF64FS volume.", SM_YEL,
                      "Only legacy BF64FS volumes need conversion.", SM_TEXT);
        return;
    }
    bool unify = (di->ata_idx == 0 && di->base_lba == P2_DEFAULT_LBA);
    if (!s_tui->confirm_window(BF64_OS_NAME " - BFFS Migration Utility", "Migrate BF64FS -> BFFS",
                               "All existing files will be preserved in RAM and migrated.",
                               unify ? "C: will be upgraded to a Unified BFFS System Disk."
                                     : "The volume will be converted to BFFS (4 KB clusters).",
                               "Proceed with BFFS migration? [Y/N]",
                               "Y=Migrate   N/ESC=Cancel")) {
        return;
    }
    s_tui->draw_dialog("Migrating to BFFS...");
    s_tui->draw_bar_frame();
    s_host->tui_set_bar_label("Progress: ");
    uint16_t mig = 0;
    bool ok = s_host->fs_migrate_bf64fs_to_bffs(di->ata_idx, unify, &mig, conv_phase_cb, s_tui->update_bar);
    if (ok) {
        char msg[56];
        int p = 0; msg[0] = 0;
        s_ms->sb_append(msg, &p, (int)sizeof(msg), "Migration complete! Files migrated: ");
        s_ms->sb_u32(msg, &p, (int)sizeof(msg), mig);
        s_tui->notice(msg, SM_GRN, "Press any key to continue.", SM_YEL);
    } else {
        s_tui->notice("ERROR: BFFS migration failed.", SM_RED,
                      "Press any key to continue.", SM_YEL);
    }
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
        s_tui->draw_base(BF64_OS_NAME " - BFFS Migration Utility", "BF64FS -> BFFS Converter");
        s_tui->draw_dialog("BF64FS -> BFFS Migration");
        convert_one_drive(&di);
        return 1;
    }

    DriveInfo drvs[MAX_ALL_DRIVES];
    for (;;) {
        int idx = select_drive(drvs);
        if (idx < 0) break;
        convert_one_drive(&drvs[idx]);
    }
    return 1;
}
