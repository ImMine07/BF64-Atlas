#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Standalone System Settings (C:\TOOL\SETTINGS.SYS)
 *   - Relocatable SYS1 tool (kalloc + R_386_32)
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "SETTINGS.SYS",
    0, /* relocatable */
    0,
    0,
    0,
    0,
    0
};

int sys_init(const OsHostApi *host, const char *args) {
    (void)args;
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return 0;
    const TuiPakApi    *tui = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    const VgaPakApi    *vga = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    const KbdPakApi    *kbd = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    const MemStrPakApi *ms  = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    if (!tui || !vga || !kbd || !ms) return 0;

    int cat = 0;
    for (;;) {
        tui->draw_base(BF64_OS_NAME " - System Settings", "UP/DOWN=Select   ENTER/1-3=Open   ESC=Close");
        tui->draw_dialog("System Settings");
        vga->print_center(7, "Select a settings category:", SM_HDR);
        tui->draw_menu_row(9,  cat == 0, "[1] Shell Appearance");
        tui->draw_menu_row(10, cat == 1, "[2] Graphics Blit Mode (Mode 12h)");
        tui->draw_menu_row(11, cat == 2, "[3] System Info");
        bool is_full = (host->vga12_full_copy && *host->vga12_full_copy != 0);
        const char *cur_str;
        if (cat == 0) {
            cur_str = *host->shell_mode ? "Active: Extended Console (Black/White)"
                                        : "Active: Classic BF64 (Blue Screen)";
        } else if (cat == 1) {
            cur_str = is_full ? "Active: Full Frame Copy (153 KB/frame)"
                              : "Active: Dirty Blit (Changed Regions Only)";
        } else {
            cur_str = "View OS name, build number, heap, IDT & PATH.";
        }
        vga->print_center(15, cur_str, SM_YEL);

        uint16_t k = kbd->getkey();
        if (k == KEY_ESC) break;
        if (k == KEY_F1) {
            const OsServiceApi *svc = host->os_svc_slot ? *host->os_svc_slot : NULL;
            if (svc && svc->exec_direct) {
                (void)svc->exec_direct("HELP SETTINGS");
                kbd->flush();
            }
            continue;
        }
        if (k == KEY_UP   && cat > 0) { cat--; continue; }
        if (k == KEY_DOWN && cat < 2) { cat++; continue; }
        if (k == '1') cat = 0;
        else if (k == '2') cat = 1;
        else if (k == '3') cat = 2;
        else if (k != KEY_ENTER) continue;

        /* Submenu: [2] Graphics Blit Mode (VGA Mode 12h: HTML.SYS & HELP.SYS) */
        if (cat == 1) {
            int gsel = (host->vga12_full_copy && *host->vga12_full_copy != 0) ? 1 : 0;
            for (;;) {
                bool cur_full = (host->vga12_full_copy && *host->vga12_full_copy != 0);
                tui->draw_base(BF64_OS_NAME " - Graphics Blit Mode",
                               "UP/DOWN=Select   ENTER/1/2=Save   ESC/BS=Back");
                tui->draw_dialog("Graphics Blit Mode (Mode 12h)");
                vga->print_center(8, "Select HTML.SYS / HELP.SYS framebuffer copy mode:", SM_HDR);
                vga->print_center(9, cur_full ? "Active: Full Frame Copy (Default, 153 KB)"
                                              : "Active: Dirty Blit (Fast)", SM_YEL);
                tui->draw_2opt(gsel, "[1] Dirty Blit       (Changed Regions Only)",
                                     "[2] Full Frame Copy  (Default, Full 153 KB)");
                vga->print_center(15, gsel == 0 ? "Fastest for mouse cursor & partial updates."
                                                : "Copies full 640x480 buffer every frame.", SM_YEL);

                uint16_t sk = kbd->getkey();
                if (sk == KEY_ESC || sk == KEY_BS) break;
                if (sk == KEY_UP)   { gsel = 0; continue; }
                if (sk == KEY_DOWN) { gsel = 1; continue; }
                if (sk == '1') gsel = 0;
                else if (sk == '2') gsel = 1;
                else if (sk != KEY_ENTER) continue;

                if (host->vga12_full_copy) *host->vga12_full_copy = (uint8_t)gsel;
                host->fs_save_os_cfg();
                tui->notice(gsel == 0 ? "Graphics mode set to Dirty Blit (Fast)."
                                      : "Graphics mode set to Full Frame Copy.", SM_GRN,
                            "Saved to C: (persists across reboot).", SM_YEL);
                break;
            }
            continue;
        }

        /* Submenu: [3] System Info */
        if (cat == 2) {
            uint32_t total_kb = (host->boot_info->e820_total_kb > 0U)
                              ? host->boot_info->e820_total_kb
                              : (host->boot_info->conv_ram_kb + host->boot_info->ext_ram_kb);
            char ram_line[56];
            int rp = 0; ram_line[0] = 0;
            ms->sb_append(ram_line, &rp, (int)sizeof(ram_line), "System RAM   : ");
            if (total_kb >= 16384U) {
                ms->sb_u32(ram_line, &rp, (int)sizeof(ram_line), total_kb >> 10);
                ms->sb_append(ram_line, &rp, (int)sizeof(ram_line),
                              host->boot_info->e820_entries > 0U ? " MB (E820)" : " MB");
            } else {
                ms->sb_u32(ram_line, &rp, (int)sizeof(ram_line), total_kb);
                ms->sb_append(ram_line, &rp, (int)sizeof(ram_line), " KB");
            }

            char heap_line[56];
            int hp = 0; heap_line[0] = 0;
            KHeapStats hs;
            host->kheap_stats(&hs);
            uint32_t h_used_kb = hs.used_bytes >> 10;
            uint32_t h_tot_kb  = hs.total_bytes >> 10;
            ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), "Dynamic Heap : ");
            if (h_tot_kb >= 16384U) {
                if (h_used_kb >= 16384U) {
                    ms->sb_u32(heap_line, &hp, (int)sizeof(heap_line), h_used_kb >> 10);
                    ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), "M / ");
                } else {
                    ms->sb_u32(heap_line, &hp, (int)sizeof(heap_line), h_used_kb);
                    ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), "K / ");
                }
                ms->sb_u32(heap_line, &hp, (int)sizeof(heap_line), h_tot_kb >> 10);
                ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), " MB (");
            } else {
                ms->sb_u32(heap_line, &hp, (int)sizeof(heap_line), h_used_kb);
                ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), " / ");
                ms->sb_u32(heap_line, &hp, (int)sizeof(heap_line), h_tot_kb);
                ms->sb_append(heap_line, &hp, (int)sizeof(heap_line), " KB (");
            }
            ms->sb_append(heap_line, &hp, (int)sizeof(heap_line),
                          hs.is_extended ? (host->boot_info->e820_entries > 0U ? "E820)" : "1MB+)") : "LowRAM)");

            char path_line[56];
            int pp = 0; path_line[0] = 0;
            ms->sb_append(path_line, &pp, (int)sizeof(path_line), "Search PATH  : ");
            ms->sb_append(path_line, &pp, (int)sizeof(path_line),
                          host->fs_path_get ? host->fs_path_get() : BF64_DEFAULT_PATH);

            const char *theme_lbl = *host->shell_mode ? "Extended (White on Black)" : "Classic (Light Blue on Blue)";
            if (host->shell_attr && *host->shell_attr != 0U) {
                uint8_t sa = *host->shell_attr;
                if (sa == 0x19U)      theme_lbl = "Classic (Light Blue on Blue)";
                else if (sa == 0x0FU) theme_lbl = "Extended (White on Black)";
                else if (sa == 0x0EU) theme_lbl = "Amber (Yellow on Black)";
                else if (sa == 0x0AU) theme_lbl = "Matrix (Green on Black)";
                else if (sa == 0x1BU) theme_lbl = "Ocean (Cyan on Blue)";
                else                  theme_lbl = "Custom Color Scheme";
            }

            tui->draw_base(BF64_OS_NAME " - System Info", "ESC/ENTER=Back");
            tui->draw_dialog("System Information");
            vga->print_at(7,  13, "OS Edition   : " BF64_OS_NAME, SM_HDR);
            vga->print_at(8,  13, "Build Number : " BF64_BUILD_STR, SM_YEL);
            vga->print_at(9,  13, "Architecture : 32-bit Protected Mode (x86)", SM_TEXT);
            vga->print_at(10, 13, "Scheduler    : PIT 250 Hz Stride + 4 VTs (Alt+F1..F4)", SM_TEXT);
            vga->print_at(11, 13, "File System  : BFFS v1 (4 KB Clusters)", SM_TEXT);
            vga->print_at(12, 13, ram_line, SM_TEXT);
            vga->print_at(13, 13, heap_line, SM_TEXT);
            {
                char tline[56]; int tp = 0; tline[0] = 0;
                ms->sb_append(tline, &tp, (int)sizeof(tline), "Terminal     : ");
                ms->sb_append(tline, &tp, (int)sizeof(tline), theme_lbl);
                vga->print_at(14, 13, tline, SM_TEXT);
            }
            vga->print_at(15, 13, is_full ? "Display Mode : Full Frame Copy (Recommended)"
                                          : "Display Mode : Dirty Region Blit", SM_TEXT);
            vga->print_at(16, 13, path_line, SM_TEXT);
            vga->print_center(18, "Press ESC or ENTER to return.", SM_YEL);
            for (;;) {
                uint16_t sk = kbd->getkey();
                if (sk == KEY_ESC || sk == KEY_BS || sk == KEY_ENTER) break;
            }
            continue;
        }

        /* Submenu: [1] Shell Appearance (Presets + Custom BG/FG) */
        uint8_t bg = 1, fg = 9;
        if (host->shell_attr && *host->shell_attr != 0U) {
            bg = (uint8_t)((*host->shell_attr >> 4) & 0x07U);
            fg = (uint8_t)(*host->shell_attr & 0x0FU);
        } else if (*host->shell_mode) {
            bg = 0; fg = 15;
        }
        static const char *const k_cnames[16] = {
            "Black", "Blue", "Green", "Cyan", "Red", "Magenta", "Brown", "Light Gray",
            "Dark Gray", "Light Blue", "Light Green", "Light Cyan", "Light Red", "Light Magenta", "Yellow", "White"
        };
        for (;;) {
            uint8_t attr = (uint8_t)(((bg & 0x07U) << 4) | (fg & 0x0FU));
            tui->draw_base(BF64_OS_NAME " - Terminal Colors",
                           "1-5=Preset  UP/DN=BG  LT/RT=FG  ENTER=Save  ESC=Back");
            tui->draw_dialog("Terminal Colors & Theme");
            vga->print_center(7, "1:Classic  2:Extended  3:Amber  4:Matrix  5:Ocean", SM_YEL);

            char line_bg[48], line_fg[48];
            int p = 0; line_bg[0] = 0;
            ms->sb_append(line_bg, &p, 48, "Background (UP/DOWN)   : ");
            ms->sb_append(line_bg, &p, 48, k_cnames[bg & 7U]);
            p = 0; line_fg[0] = 0;
            ms->sb_append(line_fg, &p, 48, "Text Color (LEFT/RIGHT): ");
            ms->sb_append(line_fg, &p, 48, k_cnames[fg & 15U]);

            vga->print_at(9,  16, line_bg, SM_HDR);
            vga->print_at(10, 16, line_fg, SM_HDR);
            vga->print_center(12, "Live Terminal Preview:", SM_TEXT);
            vga->fill_rect(13, 18, 15, 61, ' ', attr);
            vga->print_at(14, 21, "C:\\> DIR   BF64 Atlas Terminal", attr);
            vga->print_center(17, "Press ENTER to save & apply, or ESC to cancel.", SM_YEL);

            uint16_t sk = kbd->getkey();
            if (sk == KEY_ESC || sk == KEY_BS) break;
            if (sk == '1') { bg = 1; fg = 9;  continue; }
            if (sk == '2') { bg = 0; fg = 15; continue; }
            if (sk == '3') { bg = 0; fg = 14; continue; }
            if (sk == '4') { bg = 0; fg = 10; continue; }
            if (sk == '5') { bg = 1; fg = 11; continue; }
            if (sk == KEY_UP) {
                bg = (uint8_t)((bg + 7U) & 7U);
                if (bg == fg) bg = (uint8_t)((bg + 7U) & 7U);
                continue;
            }
            if (sk == KEY_DOWN) {
                bg = (uint8_t)((bg + 1U) & 7U);
                if (bg == fg) bg = (uint8_t)((bg + 1U) & 7U);
                continue;
            }
            if (sk == KEY_LEFT) {
                fg = (uint8_t)((fg + 15U) & 15U);
                if (fg == bg) fg = (uint8_t)((fg + 15U) & 15U);
                continue;
            }
            if (sk == KEY_RIGHT) {
                fg = (uint8_t)((fg + 1U) & 15U);
                if (fg == bg) fg = (uint8_t)((fg + 1U) & 15U);
                continue;
            }
            if (sk != KEY_ENTER) continue;

            if (host->shell_attr) *host->shell_attr = attr;
            *host->shell_mode = (bg == 0U) ? 1U : 0U;
            host->fs_save_os_cfg();
            tui->notice("Terminal colors saved to C:.", SM_GRN, "Press any key to continue.", SM_YEL);
            break;
        }
    }
    return 1;
}
