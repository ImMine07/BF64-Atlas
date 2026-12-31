#include "../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Layer 2: Standalone Setup Installer (SETUP.SYS @ 0x0003C000)
 *   - Loaded directly from Setup floppy ATLS directory (LBA 129)
 *   - State-machine wizard: Hardware Probe -> Welcome (+ Tour) -> Action ->
 *     Options -> Confirm -> Execute -> Complete
 *   - Supports Clean Install (Quick/Full), Upgrade, Repair, BF64FS -> BFFS
 *     Migration, and Two-Step Uninstall
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "SETUP.SYS",
    OS_SYS_LOAD_ADDR,
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys */
    0, /* reloc_off (fixed-address) */
    0  /* reloc_count (fixed-address) */
};

/* --- Host & PAK API Handles --- */
static const SetupHostApi *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;

/* --- Installer State --- */
typedef enum {
    ACT_NONE = 0,
    ACT_UPGRADE,
    ACT_REPAIR,
    ACT_CLEAN_INSTALL,
    ACT_UNINSTALL
} SetupAction;

typedef enum {
    STEP_SCAN = 0,
    STEP_WELCOME,
    STEP_LICENSE,
    STEP_TOUR,
    STEP_ACTION,
    STEP_OPTIONS,
    STEP_CONFIRM,
    STEP_EXECUTE
} SetupStep;

typedef struct {
    uint32_t     total_secs;
    uint32_t     eff_secs;
    uint32_t     p1_lba;
    uint32_t     p1_cnt;
    uint32_t     p2_lba;
    uint8_t      det_fs;
    int          exist;         /* 0=none, 1=small sys, 2=legacy BF64FS, 3=Unified BFFS */
    bool         has_ver;
    Bf64VerStamp inst_ver;
    int          ver_cmp;       /* >0 installed newer, 0 same, <0 older */
    bool         newer_blocked;
    bool         allow_upgrade;
    SetupAction  action;
    bool         full_fmt;
    bool         migrate_to_bffs;
} SetupCtx;

typedef struct {
    SetupAction action;
    char        label[56];
    const char *desc;
} MenuItem;

/* --- Tour Content --- */
#define TOUR_PAGE_COUNT 5

static const char *const s_tour_pages[TOUR_PAGE_COUNT] = {
    /* Page 1: Architecture */
    "System Overview - " BF64_OS_NAME "\n\n"
    BF64_OS_NAME " is a 32-bit Protected Mode operating system\n"
    "built on a clean modular architecture:\n\n"
    "  * Core Kernel (\\SYSTEM\\" BFFS_SYS_FILENAME ")\n"
    "    250 Hz Stride Scheduler, Idle HLT, 4 VTs, PS/2 Mouse, BFFS v1.\n"
    "  * Session Shell & Terminals (\\SYSTEM\\OS.SYS, TERMINAL.SYS)\n"
    "    Multi-Terminal Session Manager, Watchdog, Permissions & PATH.\n"
    "  * Built-in Applications (\\TOOL\\*.SYS)\n"
    "    FM, TASK, BASIC, HTML, HELP, EDIT, BF, SETTINGS & Disk Tools.",

    /* Page 2: Memory & Storage */
    "32-Bit Memory Architecture & Unified BFFS Storage\n\n"
    "[32-Bit Flat Protected Mode Layout]\n"
    "  0x00100000+ High-RAM Kernel (\\SYSTEM\\" BFFS_SYS_FILENAME " + IDT)\n"
    "  E820 Heap   Dynamic Extended RAM Allocator (up to 3.5 GB)\n"
    "  Relocatable Concurrent SYS1, BF64APP1 & PAK1 Modules in Heap\n"
    "  VGA Modes   80x25 Text, Mode 13h (256-col), Mode 12h (640x480)\n\n"
    "[Unified BFFS v1 Directory Layout on C:]\n"
    "  C:\\SYSTEM   Kernel, OS Daemon, Shell, APPS.DB, PAK & HELP\n"
    "  C:\\TOOL     System Utilities & Interactive Applications",

    /* Page 3: Shell & Multitasking */
    "Command Reference (1/2) - Shell & Multitasking\n\n"
    "  Alt+F1..F4      Switch between 4 Virtual Terminals (VT1..4)\n"
    "  TASK [LIST]     Real-Time Task Manager or CLI snapshot\n"
    "  FM [PATH]       Full-Screen File Manager (Mouse + Keyboard)\n"
    "  KILL <TID>      Stop task  |  SYSTEM <CMD>  Elevate once\n"
    "  BASIC [FILE]    QBasic 1.1 & C64 BASIC VM + VGA Graphics IDE\n"
    "  HTML [FILE]     UTF-8 HTML Viewer (640x480 Mode 12h + Mouse)\n"
    "  HELP [TOPIC]    20-Chapter OS Manual (Tab for Contents)\n"
    "  EDIT / BF       Text Editor / Brainfuck IDE & Runtime\n"
    "  VER / SYSINFO   System version, memory & scheduler status",

    /* Page 4: Storage & Files */
    "Command Reference (2/2) - BFFS Directories & Storage\n\n"
    "  CD [PATH | X:]  Change directory (.., \\, \\TOOL, X:)\n"
    "  MKDIR / RMDIR   Create / Remove folder (MD / RD)\n"
    "  DIR [. | PATH]  List drives / current or target folder\n"
    "  RENAME / DEL    Rename or delete user files on BFFS\n"
    "  VOL [X:] RO|RW  Inspect or toggle read-only protection\n"
    "  APP / INSTALL   Manage installed apps in APPS.DB & C:\\APPS\n"
    "  FORMAT / DEFRAG / CONVERT  Disk maintenance utilities\n\n"
    "  System settings and PATH persist automatically on C:.",

    /* Page 5: Graphics, Mouse & Reliability */
    "Graphics, Input & System Reliability\n\n"
    "[PS/2 Mouse & Dual-Mode Controls]\n"
    "  Standard 3-button & IntelliMouse wheel are auto-detected.\n"
    "  HTML, HELP, FM & TASK support pointer click & wheel scroll.\n"
    "  Full keyboard navigation remains available at all times.\n\n"
    "[Before You Install]\n"
    "  ! Clean Install erases ALL data on Hard Disk 0.\n"
    "  ! Upgrade & Repair preserve user files and OS settings."
};

/* --- Formatting & UI Helpers --- */
static void phase_cb(const char *msg) {
    s_vga->fill_rect(11, 10, 11, 69, ' ', SM_TEXT);
    s_vga->print_center(11, msg, SM_HDR);
}

static void fmt_ver_short(const Bf64VerStamp *v, char *out, int max) {
    int p = 0;
    out[0] = 0;
    s_ms->sb_char(out, &p, max, 'v');
    s_ms->sb_u32(out, &p, max, v->major);
    s_ms->sb_char(out, &p, max, '.');
    s_ms->sb_u32(out, &p, max, v->minor);
}

static void fmt_disk_size(uint32_t secs, char *out, int max) {
    int p = 0;
    out[0] = 0;
    uint32_t kb = secs >> 1;
    if (kb >= 2048U) {
        s_ms->sb_u32(out, &p, max, kb >> 10);
        s_ms->sb_append(out, &p, max, " MB (");
        s_ms->sb_u32(out, &p, max, kb);
        s_ms->sb_append(out, &p, max, " KB)");
    } else {
        s_ms->sb_u32(out, &p, max, kb);
        s_ms->sb_append(out, &p, max, " KB");
    }
}

static void fmt_installed_summary(const SetupCtx *ctx, char *out, int max) {
    int p = 0;
    out[0] = 0;
    if (ctx->exist <= 0) {
        s_ms->sb_append(out, &p, max, "None (Empty or Non-BF64 Disk)");
        return;
    }
    if (ctx->has_ver) {
        if (ctx->inst_ver.major >= 3U) {
            s_ms->sb_append(out, &p, max, BF64_OS_NAME);
        } else {
            char vs[16];
            fmt_ver_short(&ctx->inst_ver, vs, (int)sizeof(vs));
            s_ms->sb_append(out, &p, max, "BF64 ");
            s_ms->sb_append(out, &p, max, vs);
        }
    } else {
        s_ms->sb_append(out, &p, max, "Legacy BF64");
    }
    s_ms->sb_append(out, &p, max,
                    (ctx->det_fs == FS_BFFS) ? " (Unified BFFS)" : " (Legacy BF64FS)");
}

static bool wait_reboot_or_retry(const char *msg, uint8_t attr, bool allow_retry) {
    s_tui->clear_dialog();
    s_vga->print_center(10, msg, attr);
    s_kbd->flush();
    if (allow_retry) {
        s_vga->print_center(14, "Press R to retry Setup, or ENTER to reboot.", SM_YEL);
        s_tui->draw_status("R=Retry Setup   ENTER=Reboot");
        for (;;) {
            uint16_t k = s_kbd->getkey();
            if (k == 'r' || k == 'R') return true;
            if (k == KEY_ENTER) s_host->sys_reboot();
        }
    }
    s_vga->print_center(14, "Remove the Setup disk and press ENTER to reboot.", SM_YEL);
    s_tui->draw_status("ENTER=Reboot");
    while (s_kbd->getkey() != KEY_ENTER) {}
    s_host->sys_reboot();
    return false;
}

static void draw_cancel_screen(void) {
    s_tui->draw_base(BF64_OS_NAME " - Setup", "Setup cancelled.");
    s_tui->draw_dialog(BF64_OS_NAME " Setup");
    wait_reboot_or_retry("Setup cancelled by user.", SM_YEL, true);
}

/* --- Step 1: Hardware & Existing OS Probe --- */
static bool step_scan_hardware(SetupCtx *ctx) {
    s_ms->memset(ctx, 0, sizeof(*ctx));
    s_tui->draw_base(BF64_OS_NAME " - Setup", "Scanning IDE/SATA storage controllers... Please wait.");
    s_tui->draw_dialog(BF64_OS_NAME " Setup");
    s_vga->print_center(11, "Detecting IDE/SATA Hard Disk 0...", SM_HDR);

    s_host->ata_rescan();
    if (!s_host->ata_identify(0, &ctx->total_secs) || ctx->total_secs == 0) {
        wait_reboot_or_retry("ERROR: No IDE/SATA Hard Disk 0 detected!", SM_RED, true);
        return false;
    }

    ctx->eff_secs = (ctx->total_secs > MAX_TARGET_SECTORS) ? MAX_TARGET_SECTORS : ctx->total_secs;
    ctx->det_fs = FS_NONE;
    ctx->exist = s_host->fs_detect_existing_c(&ctx->p1_lba, &ctx->p1_cnt, &ctx->p2_lba, &ctx->det_fs);

    if (ctx->exist > 0) {
        ctx->has_ver = s_host->fs_detect_installed_ver(ctx->exist, ctx->p1_lba, &ctx->inst_ver);
        ctx->ver_cmp = ctx->has_ver ? s_host->bf64_ver_cmp(&ctx->inst_ver, s_host->ver_stamp) : -1;
        ctx->newer_blocked = (ctx->has_ver && ctx->ver_cmp > 0);
        ctx->allow_upgrade = (ctx->exist >= 2) && !ctx->newer_blocked;
    }
    return true;
}

/* --- Step 2: Welcome & Disk Summary --- */
static SetupStep step_welcome(const SetupCtx *ctx) {
    char disk_line[64];
    char os_line[64];
    char tmp[40];
    int p = 0;

    fmt_disk_size(ctx->eff_secs, tmp, (int)sizeof(tmp));
    disk_line[0] = 0;
    s_ms->sb_append(disk_line, &p, (int)sizeof(disk_line), "Hard Disk 0 : ");
    s_ms->sb_append(disk_line, &p, (int)sizeof(disk_line), tmp);

    fmt_installed_summary(ctx, tmp, (int)sizeof(tmp));
    p = 0;
    os_line[0] = 0;
    s_ms->sb_append(os_line, &p, (int)sizeof(os_line), "Detected OS : ");
    s_ms->sb_append(os_line, &p, (int)sizeof(os_line), tmp);

    s_tui->draw_base(BF64_OS_NAME " - Setup (Stage 1)",
                     "ENTER=Continue   T=System Tour   R=Rescan Disk   ESC=Exit");
    s_vga->fill_rect(2, 0, 23, 79, ' ', SM_TEXT);

    s_vga->print_at(3, 4, "Welcome to " BF64_OS_NAME " Setup", SM_HDR);
    s_vga->print_at(5, 4, "Stage 1 prepares Hard Disk 0 and copies the core system package.", SM_TEXT);
    s_vga->print_at(6, 4, "After restart, graphical Setup will finish installing " BF64_OS_NAME ".", SM_TEXT);

    s_vga->draw_box(8, 4, 13, 75, SM_HDR, SM_TEXT);
    s_vga->print_at(8, 6, " Detected Environment ", SM_HDR);
    s_vga->print_at(10, 7, disk_line, SM_YEL);
    s_vga->print_at(11, 7, os_line, (ctx->exist > 0) ? SM_GRN : SM_TEXT);

    s_vga->print_at(15, 4, "Core files staged to C:\\SYSTEM during Stage 1:", SM_TEXT);
    s_vga->print_at(16, 6, "* KERNEL.SYS     - System Kernel (250 Hz Stride, BFFS v1)", SM_TEXT);
    s_vga->print_at(17, 6, "* SETUP2.SYS     - Graphical Setup & Maintenance Utility", SM_TEXT);
    s_vga->print_at(18, 6, "* BF64ATLAS.PKG  - Compressed System Modules, Tools & Manual", SM_TEXT);
    s_vga->print_at(19, 6, "  (Unpacked during Stage 2 alongside the interactive Tour)", SM_TEXT);

    s_vga->print_at(21, 4, "Press ENTER to review the license, T for Tour, or ESC to exit.", SM_YEL);

    s_kbd->flush();
    for (;;) {
        uint16_t k = s_kbd->getkey();
        if (k == KEY_ENTER || k == ' ') return STEP_LICENSE;
        if (k == 't' || k == 'T')       return STEP_TOUR;
        if (k == 'r' || k == 'R')       return STEP_SCAN;
        if (k == KEY_ESC) {
            draw_cancel_screen();
            return STEP_SCAN;
        }
    }
}

/* --- Step 2b: MIT License Agreement --- */
static SetupStep step_license(void) {
    s_tui->draw_base(BF64_OS_NAME " - License Agreement (MIT)",
                     "ENTER/Y=I Agree   ESC/N=Decline & Back");
    s_vga->fill_rect(2, 0, 23, 79, ' ', SM_TEXT);

    s_vga->print_at(3, 4, "MIT License - " BF64_OS_NAME, SM_HDR);
    s_vga->draw_box(5, 4, 19, 75, SM_HDR, SM_TEXT);
    s_vga->print_at(6,  6, "Copyright (c) 2026 BF64 Atlas Contributors", SM_YEL);
    s_vga->print_at(8,  6, "Permission is hereby granted, free of charge, to any person", SM_TEXT);
    s_vga->print_at(9,  6, "obtaining a copy of this software and associated documentation", SM_TEXT);
    s_vga->print_at(10, 6, "files (the \"Software\"), to deal in the Software without", SM_TEXT);
    s_vga->print_at(11, 6, "restriction, including without limitation the rights to use,", SM_TEXT);
    s_vga->print_at(12, 6, "copy, modify, merge, publish, distribute, sublicense, and/or", SM_TEXT);
    s_vga->print_at(13, 6, "sell copies of the Software, subject to the MIT notice.", SM_TEXT);
    s_vga->print_at(15, 6, "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND,", SM_TEXT);
    s_vga->print_at(16, 6, "EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES", SM_TEXT);
    s_vga->print_at(17, 6, "OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND", SM_TEXT);
    s_vga->print_at(18, 6, "NONINFRINGEMENT.", SM_TEXT);

    s_vga->print_at(21, 4, "Do you accept the MIT License terms to continue Setup? [ENTER/Y]", SM_YEL);

    s_kbd->flush();
    for (;;) {
        uint16_t k = s_kbd->getkey();
        if (k == KEY_ENTER || k == ' ' || k == 'y' || k == 'Y') return STEP_ACTION;
        if (k == KEY_ESC || k == 'n' || k == 'N' || k == KEY_BS) return STEP_WELCOME;
    }
}

/* --- Step 3: Interactive System Tour --- */
static SetupStep step_tour(void) {
    int page = 0;
    s_kbd->flush();
    for (;;) {
        const char *st = (page == 0)
            ? "SPACE/RIGHT=Next   S=Skip to Setup   ESC=Back"
            : (page == TOUR_PAGE_COUNT - 1
                ? "SPACE/ENTER=Continue to Setup   LEFT=Prev   ESC=Back"
                : "SPACE/RIGHT=Next   LEFT=Prev   S=Skip   ESC=Back");
        s_tui->draw_base(BF64_OS_NAME " - System Tour", st);
        s_vga->fill_rect(2, 0, 23, 79, ' ', SM_TEXT);
        s_vga->print_at(3, 4, s_tour_pages[page], SM_TEXT);

        char pinfo[16] = "Page 1 of 5";
        pinfo[5] = (char)('1' + page);
        s_vga->print_at(22, 65, pinfo, SM_YEL);

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) return STEP_WELCOME;
        if (k == 's' || k == 'S') return STEP_ACTION;
        if (k == ' ' || k == KEY_ENTER || k == KEY_RIGHT) {
            if (page == TOUR_PAGE_COUNT - 1) return STEP_ACTION;
            page++;
        } else if (k == KEY_BS || k == KEY_LEFT) {
            if (page > 0) page--;
        }
    }
}

/* --- Step 4: Action Selection Menu --- */
static int build_action_menu(const SetupCtx *ctx, MenuItem items[3]) {
    int n = 0;
    if (ctx->exist <= 0) {
        items[n].action = ACT_CLEAN_INSTALL;
        int p = 0; items[n].label[0] = 0;
        s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                        "[1] Clean Install " BF64_OS_NAME " (Unified BFFS)");
        items[n].desc = "Creates a Unified BFFS volume and installs all system modules.";
        n++;
        return n;
    }

    if (ctx->allow_upgrade) {
        bool is_repair = (ctx->has_ver && ctx->ver_cmp == 0);
        items[n].action = is_repair ? ACT_REPAIR : ACT_UPGRADE;
        int p = 0; items[n].label[0] = 0;
        s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label), "[1] ");
        if (is_repair) {
            s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                            "Repair " BF64_OS_NAME " (Keep Data)");
            items[n].desc = "Reinstalls OS & system apps; preserves user files & settings.";
        } else if (ctx->has_ver) {
            if (ctx->inst_ver.major >= 3U) {
                s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                                "Update " BF64_OS_NAME " (Keep Data)");
            } else {
                char vs[16];
                fmt_ver_short(&ctx->inst_ver, vs, (int)sizeof(vs));
                s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label), "Upgrade ");
                s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label), vs);
                s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label), " -> " BF64_OS_NAME " (Keep Data)");
            }
            items[n].desc = (ctx->exist == 3)
                ? "Updates OS & system apps; preserves user files & settings."
                : "Upgrades OS; offers BF64FS -> BFFS migration (Keep Data).";
        } else {
            s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                            "Upgrade Legacy BF64 -> " BF64_OS_NAME " (Keep Data)");
            items[n].desc = "Upgrades Legacy BF64; offers BF64FS -> BFFS migration.";
        }
        n++;
    }

    {
        items[n].action = ACT_CLEAN_INSTALL;
        int p = 0; items[n].label[0] = 0;
        s_ms->sb_char(items[n].label, &p, (int)sizeof(items[n].label), '[');
        s_ms->sb_char(items[n].label, &p, (int)sizeof(items[n].label), (char)('1' + n));
        s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                        "] Clean Install (Unified BFFS, Erase Disk)");
        items[n].desc = "Formats Hard Disk 0 as Unified BFFS and erases all existing data.";
        n++;
    }

    {
        items[n].action = ACT_UNINSTALL;
        int p = 0; items[n].label[0] = 0;
        s_ms->sb_char(items[n].label, &p, (int)sizeof(items[n].label), '[');
        s_ms->sb_char(items[n].label, &p, (int)sizeof(items[n].label), (char)('1' + n));
        s_ms->sb_append(items[n].label, &p, (int)sizeof(items[n].label),
                        "] Uninstall " BF64_OS_NAME " (Remove from Disk)");
        items[n].desc = "Removes bootloader, kernel, and file system from Hard Disk 0.";
        n++;
    }

    return n;
}

static SetupStep step_action(SetupCtx *ctx) {
    MenuItem items[3];
    int count = build_action_menu(ctx, items);

    /* On a blank disk, skip redundant 1-item menu and go directly to Clean Install options */
    if (ctx->exist <= 0) {
        ctx->action = ACT_CLEAN_INSTALL;
        return STEP_OPTIONS;
    }

    int sel = 0;
    if (ctx->action != ACT_NONE) {
        for (int i = 0; i < count; i++) {
            if (items[i].action == ctx->action) { sel = i; break; }
        }
    }

    char hdr_line[64];
    char os_sum[48];
    int hp = 0;
    fmt_installed_summary(ctx, os_sum, (int)sizeof(os_sum));
    hdr_line[0] = 0;
    s_ms->sb_append(hdr_line, &hp, (int)sizeof(hdr_line), "Installed: ");
    s_ms->sb_append(hdr_line, &hp, (int)sizeof(hdr_line), os_sum);

    s_kbd->flush();
    for (;;) {
        s_tui->draw_base(BF64_OS_NAME " - Select Action",
                         (count == 2) ? "UP/DOWN=Select   ENTER/1-2=Choose   ESC=Back"
                                      : "UP/DOWN=Select   ENTER/1-3=Choose   ESC=Back");
        s_tui->draw_dialog(BF64_OS_NAME " Setup");
        s_vga->print_center(8, hdr_line, SM_YEL);

        for (int i = 0; i < count; i++) {
            s_host->tui_draw_menu_row(10 + i, sel == i, items[i].label);
        }

        if (ctx->newer_blocked) {
            s_vga->print_center(14, "Newer OS version installed; Upgrade is disabled.", SM_RED);
        } else if (ctx->exist == 1) {
            s_vga->print_center(14, "System partition < 64 KB; Clean Install required.", SM_RED);
        }
        s_vga->print_center(16, items[sel].desc, SM_YEL);

        uint16_t k = s_kbd->getkey();
        if (k == KEY_ESC) return STEP_WELCOME;
        if (k == KEY_UP && sel > 0)         { sel--; continue; }
        if (k == KEY_DOWN && sel + 1 < count) { sel++; continue; }
        if (k >= '1' && k < (uint16_t)('1' + count)) {
            sel = (int)(k - '1');
            ctx->action = items[sel].action;
            return STEP_OPTIONS;
        }
        if (k == KEY_ENTER) {
            ctx->action = items[sel].action;
            return STEP_OPTIONS;
        }
    }
}

/* --- Step 5: Operation-Specific Options --- */
static SetupStep step_options(SetupCtx *ctx) {
    ctx->full_fmt = false;
    ctx->migrate_to_bffs = false;

    if (ctx->action == ACT_CLEAN_INSTALL) {
        int m = 0;
        s_kbd->flush();
        for (;;) {
            s_tui->draw_base(BF64_OS_NAME " - Format Options",
                             "UP/DOWN=Select   ENTER/1-2=Continue   ESC=Back");
            s_tui->draw_dialog("Unified BFFS Format");
            s_vga->print_center(8, "Select format mode for Hard Disk 0:", SM_HDR);
            s_tui->draw_2opt(m, "[1] Format Unified Volume using BFFS (Quick)",
                                "[2] Format Unified Volume using BFFS (Full)");
            s_vga->print_center(15, m == 0
                ? "Quick: initializes BFFS & installs \\SYSTEM and \\TOOL."
                : "Full: securely zeroes all sectors before installation.", SM_YEL);

            uint16_t k = s_kbd->getkey();
            if (k == KEY_ESC) return (ctx->exist > 0) ? STEP_ACTION : STEP_WELCOME;
            if (k == KEY_UP)   { m = 0; continue; }
            if (k == KEY_DOWN) { m = 1; continue; }
            if (k == '1')      { m = 0; ctx->full_fmt = false; return STEP_CONFIRM; }
            if (k == '2')      { m = 1; ctx->full_fmt = true;  return STEP_CONFIRM; }
            if (k == KEY_ENTER) {
                ctx->full_fmt = (m == 1);
                return STEP_CONFIRM;
            }
        }
    }

    if (ctx->action == ACT_UPGRADE && ctx->exist == 2) {
        int m = 0;
        s_kbd->flush();
        for (;;) {
            s_tui->draw_base(BF64_OS_NAME " - BFFS Migration",
                             "UP/DOWN=Select   ENTER/1-2=Continue   ESC=Back");
            s_tui->draw_dialog("Legacy BF64FS Detected");
            s_vga->print_center(8, "Legacy BF64FS on C: is Read-Only in " BF64_OS_NAME ".", SM_YEL);
            s_tui->draw_2opt(m, "[1] Migrate C: to Unified BFFS (Recommended)",
                                "[2] Keep Legacy BF64FS (Read-Only)");
            s_vga->print_center(15, m == 0
                ? "Converts files to BFFS (4 KB clusters, folders) & keeps data."
                : "Updates OS only; existing user files remain Read-Only.", SM_TEXT);

            uint16_t k = s_kbd->getkey();
            if (k == KEY_ESC) return STEP_ACTION;
            if (k == KEY_UP)   { m = 0; continue; }
            if (k == KEY_DOWN) { m = 1; continue; }
            if (k == '1')      { ctx->migrate_to_bffs = true;  return STEP_CONFIRM; }
            if (k == '2')      { ctx->migrate_to_bffs = false; return STEP_CONFIRM; }
            if (k == KEY_ENTER) {
                ctx->migrate_to_bffs = (m == 0);
                return STEP_CONFIRM;
            }
        }
    }

    return STEP_CONFIRM;
}

/* --- Step 6: Pre-Execution Confirmation --- */
static SetupStep step_confirm(const SetupCtx *ctx) {
    s_kbd->flush();

    if (ctx->action == ACT_UNINSTALL) {
        if (!s_tui->confirm_window(BF64_OS_NAME " - Uninstall", "Uninstall (Step 1 of 2)",
                                   "WARNING: Uninstall " BF64_OS_NAME " from Hard Disk 0",
                                   "Removes MBR bootloader, OS kernel & BFFS/BF64FS volume.",
                                   "Continue with OS removal? [Y/N]",
                                   "Y=Continue   N/ESC=Back")) {
            return STEP_ACTION;
        }
        s_kbd->flush();
        if (!s_tui->confirm_window(BF64_OS_NAME " - Uninstall", "Final Confirmation (Step 2 of 2)",
                                   "FINAL CHECK: Permanent OS & Data Removal",
                                   "All " BF64_OS_NAME " system files and user files will be lost!",
                                   "Confirm permanent removal of " BF64_OS_NAME "? [Y/N]",
                                   "Y=Uninstall   N/ESC=Back")) {
            return STEP_ACTION;
        }
        return STEP_EXECUTE;
    }

    if (ctx->action == ACT_CLEAN_INSTALL) {
        const char *mode_msg = ctx->full_fmt
            ? "Mode: Unified BFFS (Full Zero-Fill) + \\SYSTEM & \\TOOL"
            : "Mode: Unified BFFS (Quick Format) + \\SYSTEM & \\TOOL";
        if (!s_tui->confirm_window(BF64_OS_NAME " - Confirm Install", "Confirm Clean Install",
                                   "WARNING: ALL existing data on Hard Disk 0 will be erased!",
                                   mode_msg,
                                   "Start Clean Installation now? [Y/N]",
                                   "Y=Install   N/ESC=Back")) {
            return STEP_OPTIONS;
        }
        return STEP_EXECUTE;
    }

    if (ctx->action == ACT_REPAIR) {
        if (!s_tui->confirm_window(BF64_OS_NAME " - Confirm Repair", "Confirm Selective Repair",
                                   "Checks system files via FNV-1a; repairs only missing/corrupt.",
                                   "User files, settings & C:\\APPS\\ apps are preserved.",
                                   "Proceed with " BF64_OS_NAME " selective repair? [Y/N]",
                                   "Y=Repair   N/ESC=Back")) {
            return STEP_ACTION;
        }
        return STEP_EXECUTE;
    }

    /* ACT_UPGRADE */
    const char *sub_msg = ctx->migrate_to_bffs
        ? "Upgrades OS and migrates Legacy BF64FS -> Unified BFFS."
        : ((ctx->exist == 3)
            ? "Updates changed system files; user data & C:\\APPS\\ kept."
            : "Upgrades OS only; Legacy BF64FS files kept (Read-Only).");
    if (!s_tui->confirm_window(BF64_OS_NAME " - Confirm Upgrade", "Confirm Upgrade",
                               "Upgrade to " BF64_OS_NAME " (Preserve User Data)",
                               sub_msg,
                               "Proceed with " BF64_OS_NAME " upgrade? [Y/N]",
                               "Y=Upgrade   N/ESC=Back")) {
        return (ctx->exist == 2) ? STEP_OPTIONS : STEP_ACTION;
    }
    return STEP_EXECUTE;
}

/* --- Step 7: Execute Install / Upgrade / Repair / Uninstall --- */
static SetupStep step_execute(const SetupCtx *ctx) {
    if (ctx->action == ACT_UNINSTALL) {
        s_tui->draw_base(BF64_OS_NAME " - Uninstall", "Removing " BF64_OS_NAME "... Please wait.");
        s_tui->draw_dialog("Uninstall " BF64_OS_NAME);
        bool ok = s_host->fs_uninstall_hdd(phase_cb);
        if (ok) {
            wait_reboot_or_retry(BF64_OS_NAME " has been removed from Hard Disk 0.", SM_GRN, false);
        } else {
            wait_reboot_or_retry("ERROR: Uninstall failed (HDD I/O error).", SM_RED, true);
        }
        return STEP_SCAN;
    }

    bool upgrade = (ctx->action == ACT_UPGRADE || ctx->action == ACT_REPAIR);
    const char *status_msg = (ctx->action == ACT_REPAIR)
        ? "Please wait while Setup verifies & repairs " BF64_OS_NAME "..."
        : (upgrade ? "Please wait while Setup upgrades " BF64_OS_NAME "..."
                   : "Please wait while Setup installs " BF64_OS_NAME "...");

    s_tui->draw_base(BF64_OS_NAME " - Setup", status_msg);
    s_tui->draw_dialog(BF64_OS_NAME " Setup");

    char disk_sz[32];
    char line[64];
    int p = 0;
    fmt_disk_size(ctx->eff_secs, disk_sz, (int)sizeof(disk_sz));
    line[0] = 0;
    s_ms->sb_append(line, &p, (int)sizeof(line), "Target: Hard Disk 0 (");
    s_ms->sb_append(line, &p, (int)sizeof(line), disk_sz);
    s_ms->sb_append(line, &p, (int)sizeof(line), ")");
    s_vga->print_center(8, line, SM_YEL);

    s_tui->draw_bar_frame();
    s_host->tui_set_bar_label("Progress: ");

    bool staged_upd = (ctx->action == ACT_UPGRADE && ctx->exist == 3 &&
                       !ctx->migrate_to_bffs && s_host->fs_stage_update_from_floppy != NULL);
    bool ok = false;
    if (staged_upd) {
        uint8_t fdev = (s_host->boot_info && s_host->boot_info->boot_drive == 0x01U)
                     ? DEV_FLOPPY_B : DEV_FLOPPY_A;
        ok = s_host->fs_stage_update_from_floppy(fdev, phase_cb, s_tui->update_bar);
    } else {
        if (s_host->fs_set_install_is_repair) {
            s_host->fs_set_install_is_repair(ctx->action == ACT_REPAIR);
        }
        ok = s_host->fs_install_hdd(ctx->full_fmt, upgrade, ctx->migrate_to_bffs,
                                    phase_cb, s_tui->update_bar);
    }
    if (ok) {
        char done_buf[72];
        const char *done_msg = "Stage 1 complete! Remove floppy to boot Stage 2 VGA Setup.";
        if (staged_upd) {
            done_msg = "Update staged! Remove floppy to reboot & apply in VGA mode.";
        } else if (ctx->action == ACT_REPAIR) {
            if (s_host->fs_last_repair_stats) {
                uint32_t chk = 0, rep = 0, skp = 0;
                s_host->fs_last_repair_stats(&chk, &rep, &skp);
                int dp = 0;
                done_buf[0] = 0;
                if (rep == 0U) {
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), "All ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), skp);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " system files verified OK (0 repaired).");
                } else {
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), "Repair done: ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), rep);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " repaired, ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), skp);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " OK (C:\\APPS kept).");
                }
                done_msg = done_buf;
            } else {
                done_msg = BF64_OS_NAME " repair completed. User data preserved.";
            }
        } else if (upgrade) {
            if (ctx->migrate_to_bffs) {
                done_msg = BF64_OS_NAME " upgrade & BFFS migration completed.";
            } else if (s_host->fs_last_repair_stats) {
                uint32_t chk = 0, rep = 0, skp = 0;
                s_host->fs_last_repair_stats(&chk, &rep, &skp);
                int dp = 0;
                done_buf[0] = 0;
                if (rep == 0U) {
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), "All ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), skp);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " system files already up to date.");
                } else {
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), "Upgrade done: ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), rep);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " updated, ");
                    s_ms->sb_u32(done_buf, &dp, (int)sizeof(done_buf), skp);
                    s_ms->sb_append(done_buf, &dp, (int)sizeof(done_buf), " current.");
                }
                done_msg = done_buf;
            } else {
                done_msg = BF64_OS_NAME " upgrade completed. User data preserved.";
            }
        }
        wait_reboot_or_retry(done_msg, SM_GRN, false);
    } else {
        wait_reboot_or_retry("ERROR: Installation/Migration failed (HDD I/O error).", SM_RED, true);
    }
    return STEP_SCAN;
}

/* --- Entry Point --- */
void sys_init(const SetupHostApi *host) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return;
    s_host = host;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd  = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_ms   = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms) return;

    SetupCtx ctx;
    SetupStep step = STEP_SCAN;

    for (;;) {
        switch (step) {
        case STEP_SCAN:
            step = step_scan_hardware(&ctx) ? STEP_WELCOME : STEP_SCAN;
            break;
        case STEP_WELCOME:
            step = step_welcome(&ctx);
            break;
        case STEP_LICENSE:
            step = step_license();
            break;
        case STEP_TOUR:
            step = step_tour();
            break;
        case STEP_ACTION:
            step = step_action(&ctx);
            break;
        case STEP_OPTIONS:
            step = step_options(&ctx);
            break;
        case STEP_CONFIRM:
            step = step_confirm(&ctx);
            break;
        case STEP_EXECUTE:
            step = step_execute(&ctx);
            break;
        }
    }
}
