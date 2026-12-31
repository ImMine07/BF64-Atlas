#include "../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Layer 2: Background OS Session Daemon (C:\SYSTEM\OS.SYS)
 *   - Installed at C:\SYSTEM\OS.SYS (BFFS SYSTEM, SYS1 @ 0x0003C000)
 *   - Owns C:\SYSTEM\TERMINAL.SYS (TERM#1..#4), mediates OsServiceApi
 *     (tools, PATH, PAKs, volume RO, RUN <X:> external media, power)
 *   - Utilities (HELP, SETTINGS, FORMAT, DEFRAG, CONVERT) live in C:\TOOL\*.SYS
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "OS.SYS",
    OS_SYS_LOAD_ADDR,
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys */
    0, /* Patched by build_img.py patch-sys */
    0, /* reloc_off (fixed-address) */
    0  /* reloc_count (fixed-address) */
};

static const OsHostApi    *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const MemStrPakApi *s_ms;
static os_sys_main_fn      s_term_entry = NULL;

static void os_exit_to_shell(void) {
    s_host->vga_init_shell();
    s_host->vga_print_shell_banner();
}

static bool os_daemon_alive(void) {
    if (!s_host) return false;
    return (!s_host->tid_alive) || s_host->tid_alive(TID_OS);
}

static void os_launch_exec(char target_letter) {
    if (!os_daemon_alive()) return;
    uint8_t dev_id = 0;
    DriveInfo di;
    s_host->ata_rescan();
    if (!s_host->fs_letter_to_dev_id(target_letter, &dev_id) || !s_host->fs_probe_drive(dev_id, &di)) {
        s_vga->shell_puts("error: device not found\n");
        return;
    }
    if (di.is_bf64app) {
        if (s_host->app_launch_bf64app && s_host->app_launch_bf64app(dev_id)) {
            os_exit_to_shell();
        }
        return;
    }
    if (!di.is_bf64exec) {
        s_vga->shell_puts("error: not a bf64exec or bf64app disk\n");
        return;
    }
    if (s_host->fs_probe_setup_floppy && s_host->launch_setup2_maint &&
        s_host->fs_probe_setup_floppy(dev_id, NULL)) {
        (void)s_host->launch_setup2_maint(dev_id);
        os_exit_to_shell();
        return;
    }
    if (!s_tui->confirm_window(BF64_OS_NAME " - Run External Media", "Boot bf64exec Media",
                               "16-bit bootable media (bf64exec) detected.",
                               "Switches CPU into 16-bit Real Mode compatibility mode.",
                               "Boot from this bf64exec disk? [Y/N]",
                               "Y=Boot Media   N/ESC=Cancel")) {
        os_exit_to_shell();
        return;
    }
    if (!s_host->fs_read_raw_sector(dev_id, 0, (void *)(uintptr_t)BOOTSEC_PHYS_ADDR)) {
        s_tui->notice("ERROR: Failed to read boot sector from media.", SM_RED,
                      "Press any key to return.", SM_YEL);
        os_exit_to_shell();
        return;
    }
    uint8_t bios_dl = (dev_id == DEV_FLOPPY_A) ? 0x00 : ((dev_id == DEV_FLOPPY_B) ? 0x01 : (uint8_t)(0x80 + dev_id));
    s_host->sys_chainload_rm16(bios_dl);
}

static void os_svc_exec_bf_shell(void) {
    if (!os_daemon_alive() || !s_host->bf_launch_shell) return;
    s_host->bf_launch_shell();
}

static void os_svc_exec_bf_run(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_bf_run_file) return;
    s_host->cmd_bf_run_file(arg);
}

static void os_svc_exec_edit(const char *initial_path) {
    if (!os_daemon_alive() || !s_host->edit_launch) return;
    s_host->edit_launch(initial_path);
}

static void os_svc_exec_run_file(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_run_file) return;
    s_host->cmd_run_file(arg);
}

static bool os_svc_exec_direct(const char *line) {
    if (!os_daemon_alive() || !s_host->fs_try_exec_direct) return false;
    return s_host->fs_try_exec_direct(line);
}

static void os_svc_exec_bg(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_bg) return;
    s_host->cmd_bg(arg);
}

static void os_svc_cmd_paks(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_paks) return;
    s_host->cmd_paks(arg);
}

static const void *os_svc_get_pak(const char *name) {
    if (!os_daemon_alive() || !s_host->pak_reg || !s_host->pak_reg->get) return NULL;
    return s_host->pak_reg->get(name);
}

static uint8_t os_svc_vol_get_ro(uint8_t dev_id) {
    if (!os_daemon_alive() || !s_host->fs_vol_get_ro) return 0;
    return s_host->fs_vol_get_ro(dev_id);
}

static int os_svc_vol_set_ro(uint8_t dev_id, bool ro, bool temp_only) {
    if (!os_daemon_alive() || !s_host->fs_vol_set_ro) return BF64_ERR_INVALID;
    return s_host->fs_vol_set_ro(dev_id, ro, temp_only);
}

static const char *os_svc_path_get(void) {
    if (!os_daemon_alive() || !s_host->fs_path_get) return BF64_DEFAULT_PATH;
    return s_host->fs_path_get();
}

static bool os_svc_path_set(const char *new_path) {
    if (!os_daemon_alive() || !s_host->fs_path_set) return false;
    return s_host->fs_path_set(new_path);
}

static void os_svc_path_reset(void) {
    if (!os_daemon_alive() || !s_host->fs_path_reset) return;
    s_host->fs_path_reset();
}

static void os_svc_launch_help(void)     { (void)os_svc_exec_direct("HELP"); }
static void os_svc_launch_settings(void) { (void)os_svc_exec_direct("SETTINGS"); }
static void os_svc_launch_format(char l) {
    char cmd[12] = "FORMAT";
    if (l) { cmd[6] = ' '; cmd[7] = l; cmd[8] = ':'; cmd[9] = 0; }
    (void)os_svc_exec_direct(cmd);
}
static void os_svc_launch_defrag(char l) {
    char cmd[12] = "DEFRAG";
    if (l) { cmd[6] = ' '; cmd[7] = l; cmd[8] = ':'; cmd[9] = 0; }
    (void)os_svc_exec_direct(cmd);
}
static void os_svc_launch_convert(char l) {
    char cmd[14] = "CONVERT";
    if (l) { cmd[7] = ' '; cmd[8] = l; cmd[9] = ':'; cmd[10] = 0; }
    (void)os_svc_exec_direct(cmd);
}

static void os_svc_reboot(void) {
    if (!os_daemon_alive()) return;
    if (s_host->fs_set_shutdown_state) s_host->fs_set_shutdown_state(SHUTDOWN_CLEAN);
    s_vga->fill_rect(0, 0, 24, 79, ' ', CON_TEXT);
    s_vga->cursor_enable(false);
    s_vga->print_center(11, "Restarting " BF64_OS_NAME "...", CON_HDR);
    s_host->k_delay_ms(300);
    s_host->sys_reboot();
}

static void os_svc_shutdown(void) {
    if (!os_daemon_alive()) return;
    if (s_host->fs_set_shutdown_state) s_host->fs_set_shutdown_state(SHUTDOWN_CLEAN);
    s_vga->fill_rect(0, 0, 24, 79, ' ', CON_TEXT);
    s_vga->cursor_enable(false);
    s_vga->print_center(11, "Shutting down " BF64_OS_NAME "...", CON_HDR);
    s_host->k_delay_ms(200);
    s_host->sys_shutdown();
    s_vga->print_center(13, "It is now safe to turn off your computer.", CON_SKIP);
    for (;;) __asm__ volatile("hlt");
}

static void os_svc_cmd_app(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_app) return;
    s_host->cmd_app(arg);
}

static void os_svc_cmd_install(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_install) return;
    s_host->cmd_install(arg);
}

static void os_svc_cmd_uninstall(const char *arg) {
    if (!os_daemon_alive() || !s_host->cmd_uninstall) return;
    s_host->cmd_uninstall(arg);
}

static const OsServiceApi s_os_svc = {
    os_svc_launch_help,
    os_svc_launch_settings,
    os_svc_launch_format,
    os_svc_launch_defrag,
    os_svc_launch_convert,
    os_launch_exec,
    os_svc_exec_bf_shell,
    os_svc_exec_bf_run,
    os_svc_exec_edit,
    os_svc_exec_run_file,
    os_svc_exec_direct,
    os_svc_exec_bg,
    os_svc_cmd_paks,
    os_svc_get_pak,
    os_svc_vol_get_ro,
    os_svc_vol_set_ro,
    os_svc_path_get,
    os_svc_path_set,
    os_svc_path_reset,
    os_svc_cmd_app,
    os_svc_cmd_install,
    os_svc_cmd_uninstall,
    os_svc_reboot,
    os_svc_shutdown
};

static void os_term_entry(void *arg) {
    (void)arg;
    if (s_term_entry) s_term_entry(s_host);
}

/* --- Background OS.SYS Daemon (TID 1, PRIV_SYSTEM, VT Session & Terminal Owner) --- */

void sys_init(const OsHostApi *host) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return;
    s_host = host;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_ms   = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    if (!s_tui || !s_vga || !s_ms) {
        if (s_host->set_os_exit_reason) s_host->set_os_exit_reason(OS_EXIT_FAULT);
        return;
    }

    if (s_host->os_svc_slot) {
        *s_host->os_svc_slot = &s_os_svc;
    }

    /* OS.SYS directly loads and owns C:\SYSTEM\TERMINAL.SYS */
    void *term_ep = NULL;
    if (!s_host->fs_load_sys_module ||
        !s_host->fs_load_sys_module(BFFS_DIR_SYSTEM, "TERMINAL", "SYS",
                                    TERM_SYS_LOAD_ADDR, TERM_SYS_MAX_BYTES, &term_ep)) {
        if (s_host->set_os_exit_reason) s_host->set_os_exit_reason(OS_EXIT_FAULT);
        return;
    }
    s_term_entry = (os_sys_main_fn)term_ep;
    if (s_host->register_vt_launcher) {
        s_host->register_vt_launcher(os_term_entry);
    }

    bool vt_was_alive[VC_COUNT];
    bool vt_wait_reenter[VC_COUNT];
    for (uint8_t v = 0; v < VC_COUNT; v++) {
        vt_was_alive[v]    = false;
        vt_wait_reenter[v] = false;
    }

    /* Start initial terminal on VT1 (parent_tid = TID_OS) */
    if (s_host->spawn_vt_term && s_host->spawn_vt_term(0U) >= 0) {
        vt_was_alive[0] = true;
    }

    uint8_t last_avt = s_host->active_vt ? s_host->active_vt() : 0U;
    for (;;) {
        uint8_t avt = s_host->active_vt ? s_host->active_vt() : 0U;
        if (avt >= VC_COUNT) avt = 0U;

        /* Detect exited or killed terminal sessions */
        for (uint8_t v = 0; v < VC_COUNT; v++) {
            bool alive = s_host->vt_has_term ? s_host->vt_has_term(v) : true;
            if (vt_was_alive[v] && !alive) {
                if (v == avt) {
                    if (s_host->vga_vt_puts) {
                        s_host->vga_vt_puts(v, "\nterminal closed. switch VT (Alt+F1..F4) and return to reopen.\n");
                    }
                    vt_wait_reenter[v] = true;
                } else {
                    vt_wait_reenter[v] = false;
                }
            }
            vt_was_alive[v] = alive;
        }

        /* Leaving a closed VT arms it for automatic respawn on next re-entry */
        if (avt != last_avt) {
            if (last_avt < VC_COUNT) vt_wait_reenter[last_avt] = false;
            last_avt = avt;
        }

        /* Lazily start or respawn TERM#(avt+1) when entering an inactive VT */
        if (!vt_was_alive[avt] && !vt_wait_reenter[avt]) {
            if (s_host->spawn_vt_term && s_host->spawn_vt_term(avt) >= 0) {
                vt_was_alive[avt] = true;
            }
        }

        /* Spend a slice of OS daemon time checking for unresponsive user programs */
        if (s_host->sched_check_unresponsive) {
            (void)s_host->sched_check_unresponsive();
        }

        if (s_host->sched_sleep_ticks) s_host->sched_sleep_ticks(8U);
        else if (s_host->sched_yield)  s_host->sched_yield();
    }
}
