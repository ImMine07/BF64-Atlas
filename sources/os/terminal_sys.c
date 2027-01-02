#include "../bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Layer 2: Per-VT Interactive Shell (C:\SYSTEM\TERMINAL.SYS)
 *   - Loaded at 0x00040000 (48 KB slot), spawned by OS.SYS as TERM#1..#4
 *   - Runs as PRIV_SYSTEM at rest/prompt; drops to PRIV_USER for normal cmds
 *   - SYSTEM <CMD> elevates command execution to PRIV_SYSTEM (KERNEL protected)
 *   - EXIT terminates current terminal; OS.SYS respawns on Alt+F1..F4 re-entry
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "TERMINAL.SYS",
    TERM_SYS_LOAD_ADDR,
    0,
    0,
    0,
    0,
    0
};

static const OsHostApi    *s_host = NULL;
static const OsServiceApi *s_svc  = NULL;
static const VgaPakApi    *s_vga  = NULL;
static const KbdPakApi    *s_kbd  = NULL;
static const MemStrPakApi *s_ms   = NULL;
static const KHeapPakApi  *s_heap = NULL;

static uint8_t term_cur_vt(void) {
    uint8_t vt = (s_host->cur_vt) ? s_host->cur_vt() : 0U;
    return (vt < VC_COUNT) ? vt : 0U;
}

static bool match_cmd(const char *in, const char *kw, const char **rest, bool exact) {
    while (*kw) {
        if (s_ms->toupper(*in) != *kw) return false;
        in++; kw++;
    }
    if (exact) {
        in = s_ms->skip_spaces(in);
        return *in == 0;
    }
    if (*in == 0 || *in == ' ' || *in == '"') {
        if (rest) *rest = in;
        return true;
    }
    return false;
}

static void term_put_drive(char ltr) {
    if (DRV_IS_RAM_CODE(ltr)) {
        s_vga->shell_putchar(DRV_RAM_BASE_LTR(ltr));
        s_vga->shell_putchar('R');
        return;
    }
    s_vga->shell_putchar(ltr);
}

static bool parse_drive_arg(const char *arg, char *out_ltr) {
    arg = s_ms->skip_spaces(arg);
    bool q = false;
    if (*arg == '"') { q = true; arg++; }
    char c0 = s_ms->toupper(arg[0]);
    char ltr = 0;
    if (c0 >= 'A' && c0 <= 'Z' && s_ms->toupper(arg[1]) == 'R' && arg[2] == ':') {
        ltr = DRV_RAM_CODE(c0);
        arg += 3;
    } else if (c0 >= 'A' && c0 <= 'Z' && arg[1] == ':') {
        ltr = c0;
        arg += 2;
    } else {
        return false;
    }
    if (q) {
        if (*arg != '"') return false;
        arg++;
    }
    arg = s_ms->skip_spaces(arg);
    if (*arg != 0) return false;
    *out_ltr = ltr;
    return true;
}

static void cmd_ver(void) {
    s_vga->shell_puts(BF64_VER_FULL "\n");
    s_vga->shell_puts("32-bit Protected Mode  |  Unified BFFS File System\n");
}

static void cmd_sysinfo(void) {
    uint32_t total_kb = (s_host->boot_info->e820_total_kb > 0U)
                      ? s_host->boot_info->e820_total_kb
                      : (s_host->boot_info->conv_ram_kb + s_host->boot_info->ext_ram_kb);
    uint32_t stat_cnt = 0, dyn_cnt = 0;
    if (s_host->pak_reg) {
        char nm[16];
        uint32_t fl = 0, ver = 0;
        for (uint32_t i = 0; s_host->pak_reg->list(i, nm, &fl, &ver); i++) {
            if (fl & PAK_FLAG_DYNAMIC) dyn_cnt++;
            else stat_cnt++;
        }
    }
    KHeapStats hs;
    s_host->kheap_stats(&hs);
    uint32_t ticks = s_host->get_ticks ? s_host->get_ticks() : 0U;
    uint8_t  priv  = s_host->cur_priv  ? s_host->cur_priv()  : PRIV_USER;

    s_vga->shell_puts("SYSTEM INFORMATION - " BF64_VER_FULL "\n");
    s_vga->shell_puts("  System       : " BF64_OS_NAME " (32-bit Protected Mode)\n");
    s_vga->shell_puts("  Build        : " BF64_BUILD_STR "\n");
    s_vga->shell_puts("  System RAM   : ");
    if (total_kb >= 16384U) {
        s_host->vga_shell_put_u32(total_kb >> 10);
        s_vga->shell_puts(" MB (");
        s_host->vga_shell_put_u32(total_kb);
        s_vga->shell_puts(s_host->boot_info->e820_entries > 0U ? " KB, E820)\n" : " KB)\n");
    } else {
        s_host->vga_shell_put_u32(total_kb);
        s_vga->shell_puts(s_host->boot_info->e820_entries > 0U ? " KB (E820)\n" : " KB\n");
    }
    uint32_t h_used_kb = hs.used_bytes >> 10;
    uint32_t h_tot_kb  = hs.total_bytes >> 10;
    uint32_t h_free_kb = hs.free_bytes >> 10;
    s_vga->shell_puts("  Dynamic Heap : ");
    if (h_tot_kb >= 16384U) {
        if (h_used_kb >= 16384U) {
            s_host->vga_shell_put_u32(h_used_kb >> 10); s_vga->shell_puts(" MB / ");
        } else {
            s_host->vga_shell_put_u32(h_used_kb); s_vga->shell_puts(" KB / ");
        }
        s_host->vga_shell_put_u32(h_tot_kb >> 10); s_vga->shell_puts(" MB (");
        s_host->vga_shell_put_u32(h_free_kb >> 10); s_vga->shell_puts(" MB free, ");
    } else {
        s_host->vga_shell_put_u32(h_used_kb); s_vga->shell_puts(" / ");
        s_host->vga_shell_put_u32(h_tot_kb); s_vga->shell_puts(" KB (");
        s_host->vga_shell_put_u32(h_free_kb); s_vga->shell_puts(" KB free, ");
    }
    s_host->vga_shell_put_u32(hs.used_blocks);
    s_vga->shell_puts(hs.is_extended
        ? (s_host->boot_info->e820_entries > 0U ? " blks, E820)\n" : " blks, 1MB+)\n")
        : " blks, LowRAM)\n");
    s_vga->shell_puts("  Scheduler    : PIT 250 Hz Stride Fair (4 Terminals: Alt+F1..F4)\n");
    s_vga->shell_puts("  Session      : VT"); s_host->vga_shell_put_u32((uint32_t)term_cur_vt() + 1U);
    s_vga->shell_puts(priv >= PRIV_SYSTEM ? " (SYSTEM) | Uptime: " : " (USER) | Uptime: ");
    s_host->vga_shell_put_u32(ticks / SCHED_HZ); s_vga->shell_puts("s\n");
    const char *theme = *s_host->shell_mode ? "Extended (White on Black)\n" : "Classic (Light Blue on Blue)\n";
    if (s_host->shell_attr && *s_host->shell_attr != 0U) {
        uint8_t sa = *s_host->shell_attr;
        if (sa == 0x19U)      theme = "Classic (Light Blue on Blue)\n";
        else if (sa == 0x0FU) theme = "Extended (White on Black)\n";
        else if (sa == 0x0EU) theme = "Amber (Yellow on Black)\n";
        else if (sa == 0x0AU) theme = "Matrix (Green on Black)\n";
        else if (sa == 0x1BU) theme = "Ocean (Cyan on Blue)\n";
        else                  theme = "Custom Color Scheme\n";
    }
    s_vga->shell_puts("  Terminal     : "); s_vga->shell_puts(theme);
    bool is_full = (!s_host->vga12_full_copy || *s_host->vga12_full_copy != 0U);
    s_vga->shell_puts("  Display Mode : ");
    s_vga->shell_puts(is_full ? "Full Frame Copy (Recommended)\n" : "Dirty Region Blit\n");
    const AudioPakApi *aud = (s_host->pak_reg && s_host->pak_reg->get)
                           ? (const AudioPakApi *)s_host->pak_reg->get("audio.pak") : NULL;
    s_vga->shell_puts("  Audio Device : ");
    s_vga->shell_puts((aud && aud->device_name) ? aud->device_name() : "None");
    s_vga->shell_puts("\n");
    s_vga->shell_puts("  Modules      : "); s_host->vga_shell_put_u32(stat_cnt);
    s_vga->shell_puts(" Built-in, "); s_host->vga_shell_put_u32(dyn_cnt);
    s_vga->shell_puts(" Loaded\n");
}

#define HIST_MAX 8
static char s_hist[VC_COUNT][HIST_MAX][244];
static int  s_hist_cnt[VC_COUNT];

static void hist_push(uint8_t vt, const char *line) {
    if (!line || !*line) return;
    int cnt = s_hist_cnt[vt];
    if (cnt > 0 && s_ms->strcasecmp(s_hist[vt][cnt - 1], line) == 0) return;
    size_t n = s_ms->strlen(line) + 1;
    if (n > 244) n = 244;
    if (cnt < HIST_MAX) {
        s_ms->memcpy(s_hist[vt][cnt], line, n);
        s_hist_cnt[vt] = cnt + 1;
    } else {
        for (int i = 0; i < HIST_MAX - 1; i++) s_ms->memcpy(s_hist[vt][i], s_hist[vt][i + 1], 244);
        s_ms->memcpy(s_hist[vt][HIST_MAX - 1], line, n);
    }
}

static void shell_replace_input(char *input, int *len, const char *replacement) {
    while (*len > 0) {
        (*len)--;
        s_host->vga_shell_backspace();
    }
    if (!replacement) return;
    while (*replacement && *len < 240) {
        input[(*len)++] = *replacement;
        s_vga->shell_putchar(*replacement);
        replacement++;
    }
}

static void put_2d(uint32_t v) {
    s_vga->shell_putchar((char)('0' + (v / 10U) % 10U));
    s_vga->shell_putchar((char)('0' + (v % 10U)));
}

static void cmd_date(void) {
    if (!s_host->rtc_read) { s_vga->shell_puts("error: RTC unavailable\n"); return; }
    RtcTime rt;
    s_host->rtc_read(&rt);
    s_host->vga_shell_put_u32((uint32_t)rt.year);
    s_vga->shell_putchar('-');
    put_2d((uint32_t)rt.month);
    s_vga->shell_putchar('-');
    put_2d((uint32_t)rt.day);
    s_vga->shell_putchar('\n');
}

static void cmd_time(void) {
    if (!s_host->rtc_read) { s_vga->shell_puts("error: RTC unavailable\n"); return; }
    RtcTime rt;
    s_host->rtc_read(&rt);
    put_2d((uint32_t)rt.hour);
    s_vga->shell_putchar(':');
    put_2d((uint32_t)rt.min);
    s_vga->shell_putchar(':');
    put_2d((uint32_t)rt.sec);
    s_vga->shell_putchar('\n');
}

static void cmd_type(const char *arg) {
    arg = s_ms->skip_spaces(arg);
    if (!*arg) { s_vga->shell_puts("usage: TYPE <file>\n"); return; }
    if (!s_host->fs_read_raw_file || !s_heap) { s_vga->shell_puts("error: not supported\n"); return; }
    uint16_t tid = s_host->sched_current_tid ? s_host->sched_current_tid() : TID_USER_APP;
    uint32_t cap = 32768U;
    uint8_t *buf = (uint8_t *)s_heap->alloc(cap, tid);
    if (!buf) { s_vga->shell_puts("error: out of memory\n"); return; }
    uint32_t got = 0U;
    int rc = s_host->fs_read_raw_file(arg, buf, cap, &got);
    if (rc != BF64_OK) {
        s_heap->free(buf);
        if (rc == BF64_ERR_ACCESS) s_vga->shell_puts("error: permission denied\n");
        else                       s_vga->shell_puts("error: file not found\n");
        return;
    }
    int lines = 0;
    for (uint32_t i = 0; i < got; i++) {
        uint8_t ch = buf[i];
        if (ch == '\r') continue;
        if (ch == '\t') { s_vga->shell_puts("    "); continue; }
        if (ch == '\n') {
            s_vga->shell_putchar('\n');
            lines++;
            if (lines >= 22 && i + 1U < got) {
                s_vga->shell_puts("-- More (SPACE/ENTER=Next, ESC=Stop) --");
                uint16_t mk = s_kbd->getkey();
                s_vga->shell_putchar('\n');
                if (mk == KEY_ESC || mk == 'q' || mk == 'Q') break;
                lines = 0;
            }
        } else if (ch >= 0x20U && ch <= 0x7EU) {
            s_vga->shell_putchar((char)ch);
        } else {
            s_vga->shell_putchar('.');
        }
    }
    if (got > 0U && buf[got - 1U] != '\n') s_vga->shell_putchar('\n');
    s_heap->free(buf);
}

static bool split_two_paths(const char *arg, char a[96], char b[96]) {
    arg = s_ms->skip_spaces(arg);
    int i = 0;
    while (*arg && *arg != ' ' && i < 95) a[i++] = *arg++;
    a[i] = 0;
    arg = s_ms->skip_spaces(arg);
    int j = 0;
    while (*arg && *arg != ' ' && j < 95) b[j++] = *arg++;
    b[j] = 0;
    return (i > 0 && j > 0);
}

static void cmd_copy_move(const char *arg, bool is_move) {
    char src[96], dst[96];
    if (!split_two_paths(arg, src, dst)) {
        s_vga->shell_puts(is_move ? "usage: MOVE <src> <dst>\n" : "usage: COPY <src> <dst>\n");
        return;
    }
    int rc = is_move
        ? (s_host->fs_move_file ? s_host->fs_move_file(src, dst) : BF64_ERR_INVALID)
        : (s_host->fs_copy_file ? s_host->fs_copy_file(src, dst) : BF64_ERR_INVALID);
    if (rc == BF64_OK) {
        s_vga->shell_puts(is_move ? "moved ok\n" : "copied ok\n");
    } else if (rc == BF64_ERR_ACCESS) {
        s_vga->shell_puts("error: permission denied\n");
    } else if (rc == BF64_ERR_IN_USE) {
        s_vga->shell_puts("error: file is in use\n");
    } else if (rc == BF64_ERR_HW_RO || rc == BF64_ERR_RO) {
        s_vga->shell_puts("error: volume is read-only\n");
    } else if (rc == BF64_ERR_NOT_FOUND) {
        s_vga->shell_puts("error: file not found\n");
    } else {
        s_vga->shell_puts("error: operation failed\n");
    }
}

static uint16_t term_resolve_dir_id(char drv, const char *dpath) {
    if (!s_host->fs_list_dir || !s_heap || !dpath) return 0U;
    uint16_t tid = s_host->sched_current_tid ? s_host->sched_current_tid() : TID_USER_APP;
    FmDirEntry *ents = (FmDirEntry *)s_heap->alloc(64U * (uint32_t)sizeof(FmDirEntry), tid);
    if (!ents) return 0U;
    uint16_t cur = 0U;
    const char *p = dpath;
    while (*p == '\\' || *p == '/') p++;
    while (*p) {
        char seg[26];
        int si = 0;
        while (*p && *p != '\\' && *p != '/' && si < 25) seg[si++] = *p++;
        seg[si] = 0;
        while (*p == '\\' || *p == '/') p++;
        if (si == 0) break;
        uint32_t cnt = 0U;
        uint16_t par = 0U;
        if (!s_host->fs_list_dir(drv, cur, ents, 64U, &cnt, &par)) break;
        bool found = false;
        for (uint32_t i = 0; i < cnt; i++) {
            if (ents[i].is_dir && s_ms->strcasecmp(ents[i].base, seg) == 0) {
                cur = ents[i].dir_id;
                found = true;
                break;
            }
        }
        if (!found) break;
    }
    s_heap->free(ents);
    return cur;
}

static void tab_try_candidate(const char *cand, const char *prefix, int plen,
                              char best[40], int *match_cnt, bool is_dir, bool *best_is_dir) {
    for (int i = 0; i < plen; i++) {
        if (s_ms->toupper(cand[i]) != s_ms->toupper(prefix[i])) return;
    }
    if (*match_cnt == 0) {
        int j = 0;
        while (cand[j] && j < 38) { best[j] = cand[j]; j++; }
        best[j] = 0;
        *best_is_dir = is_dir;
    } else {
        int j = 0;
        while (best[j] && cand[j] && s_ms->toupper(best[j]) == s_ms->toupper(cand[j])) j++;
        best[j] = 0;
        *best_is_dir = false;
    }
    (*match_cnt)++;
}

static void shell_tab_complete(char *input, int *len, char drv, const char *dpath) {
    static const char *const k_cmds[] = {
        "APP", "APPS", "BASIC", "BF", "BG", "CD", "CLS", "CONVERT", "COPY",
        "DATE", "DEFRAG", "DEL", "DIR", "EDIT", "EXIT", "FM", "FORMAT",
        "HELP", "HTML", "INSTALL", "KILL", "MKDIR", "MOVE", "PAKS", "PATH",
        "RAMDISK", "REBOOT", "RENAME", "RMDIR", "RUN", "SETTINGS", "SHUTDOWN", "SYSINFO",
        "SYSTEM", "TASK", "TIME", "TYPE", "UNINSTALL", "VER", "VOL"
    };
    input[*len] = 0;
    int tok_start = *len;
    while (tok_start > 0 && input[tok_start - 1] != ' ') tok_start--;
    const char *prefix = input + tok_start;
    int plen = *len - tok_start;
    if (plen <= 0 || plen >= 38) return;

    char best[40];
    best[0] = 0;
    int matches = 0;
    bool best_is_dir = false;

    /* Match commands when completing the first word */
    bool first_word = true;
    for (int i = 0; i < tok_start; i++) {
        if (input[i] != ' ') { first_word = false; break; }
    }
    if (first_word) {
        for (uint32_t i = 0; i < (uint32_t)(sizeof(k_cmds) / sizeof(k_cmds[0])); i++) {
            tab_try_candidate(k_cmds[i], prefix, plen, best, &matches, false, &best_is_dir);
        }
    }

    /* Match files and subdirectories in the current directory */
    if (s_host->fs_list_dir && s_heap) {
        uint16_t tid = s_host->sched_current_tid ? s_host->sched_current_tid() : TID_USER_APP;
        FmDirEntry *ents = (FmDirEntry *)s_heap->alloc(64U * (uint32_t)sizeof(FmDirEntry), tid);
        if (ents) {
            uint16_t dir_id = term_resolve_dir_id(drv, dpath);
            uint32_t cnt = 0U;
            uint16_t par = 0U;
            if (s_host->fs_list_dir(drv, dir_id, ents, 64U, &cnt, &par)) {
                for (uint32_t i = 0; i < cnt; i++) {
                    char fname[36];
                    int fp = 0; fname[0] = 0;
                    s_ms->sb_append(fname, &fp, (int)sizeof(fname), ents[i].base);
                    if (!ents[i].is_dir && ents[i].ext[0]) {
                        s_ms->sb_char(fname, &fp, (int)sizeof(fname), '.');
                        s_ms->sb_append(fname, &fp, (int)sizeof(fname), ents[i].ext);
                    }
                    tab_try_candidate(fname, prefix, plen, best, &matches, ents[i].is_dir != 0U, &best_is_dir);
                }
            }
            s_heap->free(ents);
        }
    }

    if (matches == 0) return;
    int blen = (int)s_ms->strlen(best);
    if (blen < plen) return;

    char updated[244];
    int up = 0; updated[0] = 0;
    for (int i = 0; i < tok_start && up < 238; i++) updated[up++] = input[i];
    for (int i = 0; i < blen && up < 238; i++) updated[up++] = best[i];
    if (matches == 1 && up < 239) {
        updated[up++] = best_is_dir ? '\\' : ' ';
    }
    updated[up] = 0;
    shell_replace_input(input, len, updated);
}

static bool term_exec_line(const char *p, bool as_system) {
    const char *arg = NULL;
    char drv_ltr = 0;

    if (match_cmd(p, "SYSTEM", &arg, false)) {
        arg = s_ms->skip_spaces(arg);
        if (*arg == 0) {
            s_vga->shell_puts("usage: SYSTEM <command>\n");
            return false;
        }
        return term_exec_line(arg, true);
    }

    if (match_cmd(p, "EXIT", NULL, true)) {
        return true;
    }

    /* Keep TERM#N at PRIV_SYSTEM while viewing PS so its own PRIV shows SYS */
    if (match_cmd(p, "PS", NULL, true)) {
        if (s_host->cmd_tasks) s_host->cmd_tasks();
        return false;
    }

    /* Drop to PRIV_USER for normal commands; keep PRIV_SYSTEM when prefixed with SYSTEM */
    uint8_t prev = s_host->cur_priv ? s_host->cur_priv() : PRIV_SYSTEM;
    if (s_host->set_priv) s_host->set_priv(as_system ? PRIV_SYSTEM : PRIV_USER);

    /* Built-in shell commands; standalone tools (HELP, SETTINGS, FORMAT, DEFRAG, CONVERT, BF, EDIT) resolve via PATH */
    if (match_cmd(p, "CLS", NULL, true))            { s_host->vga_init_shell(); }
    else if (match_cmd(p, "VER", NULL, true))       { cmd_ver(); }
    else if (match_cmd(p, "SYSINFO", NULL, true) ||
             match_cmd(p, "MEM", NULL, true))       { cmd_sysinfo(); }
    else if (match_cmd(p, "KILL", &arg, false))     { if (s_host->cmd_kill) s_host->cmd_kill(arg); }
    else if (match_cmd(p, "BG", &arg, false))       { if (s_svc->exec_bg) s_svc->exec_bg(arg); }
    else if (match_cmd(p, "PAKS", &arg, false))     { if (s_svc->cmd_paks) s_svc->cmd_paks(arg); }
    else if (match_cmd(p, "PATH", &arg, false)) {
        arg = s_ms->skip_spaces(arg);
        if (*arg == 0) {
            s_vga->shell_puts("PATH=");
            s_vga->shell_puts(s_svc->path_get ? s_svc->path_get() : BF64_DEFAULT_PATH);
            s_vga->shell_putchar('\n');
        } else if (match_cmd(arg, "RESET", NULL, true)) {
            if (s_svc->path_reset) s_svc->path_reset();
            s_vga->shell_puts("PATH=");
            s_vga->shell_puts(s_svc->path_get ? s_svc->path_get() : BF64_DEFAULT_PATH);
            s_vga->shell_putchar('\n');
        } else {
            if (s_svc->path_set && s_svc->path_set(arg)) {
                s_vga->shell_puts("PATH=");
                s_vga->shell_puts(s_svc->path_get ? s_svc->path_get() : arg);
                s_vga->shell_putchar('\n');
            } else {
                s_vga->shell_puts("error: invalid path\n");
            }
        }
    }
    else if (match_cmd(p, "CONFIG", NULL, true)) {
        if (!s_svc->exec_direct || !s_svc->exec_direct("SETTINGS")) {
            s_vga->shell_puts("error: missing module SETTINGS.SYS\n");
        }
    }
    else if (match_cmd(p, "REBOOT", NULL, true))    { if (s_svc->reboot) s_svc->reboot(); }
    else if (match_cmd(p, "SHUTDOWN", NULL, true))  { if (s_svc->shutdown) s_svc->shutdown(); }
    else if (match_cmd(p, "CD", &arg, false))       { s_host->cmd_cd_path(arg); }
    else if (match_cmd(p, "MKDIR", &arg, false) ||
             match_cmd(p, "MD", &arg, false))       { s_host->cmd_mkdir(arg); }
    else if (match_cmd(p, "RMDIR", &arg, false) ||
             match_cmd(p, "RD", &arg, false))       { s_host->cmd_rmdir(arg); }
    else if (parse_drive_arg(p, &drv_ltr)) {
        char dstr[4];
        if (DRV_IS_RAM_CODE(drv_ltr)) {
            dstr[0] = DRV_RAM_BASE_LTR(drv_ltr); dstr[1] = 'R'; dstr[2] = ':'; dstr[3] = 0;
        } else {
            dstr[0] = drv_ltr; dstr[1] = ':'; dstr[2] = 0;
        }
        s_host->cmd_cd_path(dstr);
    }
    else if (match_cmd(p, "RUN", &arg, false)) {
        arg = s_ms->skip_spaces(arg);
        if (*arg == 0) {
            s_vga->shell_puts("error: invalid syntax\n");
        } else if (parse_drive_arg(arg, &drv_ltr)) {
            if (s_svc->launch_exec) s_svc->launch_exec(drv_ltr);
        } else {
            if (s_svc->exec_run_file) s_svc->exec_run_file(arg);
        }
    }
    else if (match_cmd(p, "VOL", &arg, false)) {
        arg = s_ms->skip_spaces(arg);
        char vltr = (s_host->get_cur_drive) ? s_host->get_cur_drive() : *s_host->cur_drive;
        if (!DRV_IS_VALID_CODE(vltr)) vltr = 'C';
        char a0 = s_ms->toupper(arg[0]);
        if (a0 >= 'A' && a0 <= 'Z' && s_ms->toupper(arg[1]) == 'R' && arg[2] == ':') {
            vltr = DRV_RAM_CODE(a0);
            arg = s_ms->skip_spaces(arg + 3);
        } else if (arg[0] && arg[1] == ':') {
            vltr = a0;
            arg = s_ms->skip_spaces(arg + 2);
        }
        uint8_t vdev = 0;
        if (!s_host->fs_letter_to_dev_id(vltr, &vdev)) {
            s_vga->shell_puts("error: device not found\n");
        } else if (*arg == 0) {
            DriveInfo vdi;
            if (!s_host->fs_probe_drive(vdev, &vdi) || !vdi.present) {
                s_vga->shell_puts("error: device not found\n");
            } else {
                uint8_t ro = s_svc->vol_get_ro ? s_svc->vol_get_ro(vdev) : 0;
                s_vga->shell_puts("volume ");
                term_put_drive(vltr);
                s_vga->shell_puts(": ");
                if (vdi.is_ramdisk) s_vga->shell_puts("[RAM] ");
                s_vga->shell_puts(vdi.is_bf64exec ? "BF64EXEC " :
                                  (vdi.is_bf64app ? "BF64APP " :
                                  (vdi.formatted ? (vdi.fs_type == FS_BFFS ? "BFFS " : "BF64FS ") : "RAW ")));
                s_vga->shell_puts(ro == 2 ? "[HW-RO]\n" : (ro == 1 ? "[SW-RO]\n" : "[RW]\n"));
            }
        } else if (match_cmd(arg, "RO", &arg, false)) {
            arg = s_ms->skip_spaces(arg);
            bool temp = (arg[0] == '/' && s_ms->toupper(arg[1]) == 'T' && *s_ms->skip_spaces(arg + 2) == 0);
            if (*arg != 0 && !temp) {
                s_vga->shell_puts("error: invalid syntax\n");
            } else if (!s_svc->vol_set_ro) {
                s_vga->shell_puts("error: not supported\n");
            } else {
                int rc = s_svc->vol_set_ro(vdev, true, temp);
                if (rc == BF64_OK) {
                    s_vga->shell_puts("volume ");
                    term_put_drive(vltr);
                    s_vga->shell_puts(temp ? ": set [SW-RO] (temp)\n" : ": set [SW-RO]\n");
                } else if (rc == BF64_ERR_HW_RO) {
                    s_vga->shell_puts("error: disk is write-protected (HW-RO)\n");
                } else {
                    s_vga->shell_puts("error: volume is read-only (SW-RO)\n");
                }
            }
        } else if (match_cmd(arg, "RW", NULL, true)) {
            if (!s_svc->vol_set_ro) {
                s_vga->shell_puts("error: not supported\n");
            } else {
                int rc = s_svc->vol_set_ro(vdev, false, false);
                if (rc == BF64_OK) {
                    s_vga->shell_puts("volume ");
                    term_put_drive(vltr);
                    s_vga->shell_puts(": set [RW]\n");
                } else if (rc == BF64_ERR_HW_RO) {
                    s_vga->shell_puts("error: disk is write-protected (HW-RO)\n");
                } else {
                    s_vga->shell_puts("error: volume is read-only (SW-RO)\n");
                }
            }
        } else {
            s_vga->shell_puts("error: invalid syntax\n");
        }
    }
    else if (match_cmd(p, "APPS", NULL, true))      { if (s_svc->cmd_app) s_svc->cmd_app("LIST"); }
    else if (match_cmd(p, "APP", &arg, false))      { if (s_svc->cmd_app) s_svc->cmd_app(arg); }
    else if (match_cmd(p, "INSTALL", &arg, false))  { if (s_svc->cmd_install) s_svc->cmd_install(arg); }
    else if (match_cmd(p, "UNINSTALL", &arg, false)){ if (s_svc->cmd_uninstall) s_svc->cmd_uninstall(arg); }
    else if (match_cmd(p, "DATE", NULL, true))      { cmd_date(); }
    else if (match_cmd(p, "TIME", NULL, true))      { cmd_time(); }
    else if (match_cmd(p, "TYPE", &arg, false))     { cmd_type(arg); }
    else if (match_cmd(p, "COPY", &arg, false) ||
             match_cmd(p, "CP", &arg, false))       { cmd_copy_move(arg, false); }
    else if (match_cmd(p, "MOVE", &arg, false) ||
             match_cmd(p, "MV", &arg, false))       { cmd_copy_move(arg, true); }
    else if (match_cmd(p, "RAMDISK", &arg, false))  { if (s_host->cmd_ramdisk) s_host->cmd_ramdisk(arg); }
    else if (match_cmd(p, "DIR", &arg, false))      { s_host->cmd_dir_path(arg); }
    else if (match_cmd(p, "RENAME", &arg, false))   { s_host->cmd_rename_file(arg); }
    else if (match_cmd(p, "DEL", &arg, false) ||
             match_cmd(p, "SCRATCH", &arg, false))  { s_host->cmd_del_file(arg); }
    else if (s_svc->exec_direct && s_svc->exec_direct(p)) {
        /* Executed valid .SYS / .APP program directly via OS.SYS */
    }
    else {
        s_vga->shell_puts("error: unknown command\n");
    }

    if (s_host->set_priv) s_host->set_priv(prev);
    return false;
}

void sys_init(const OsHostApi *host) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->os_svc_slot) return;
    s_host = host;
    s_svc  = *host->os_svc_slot;
    if (!s_svc || !s_svc->get_pak) return;

    /* Obtain PAK interfaces through OS.SYS service mediation */
    s_vga  = (const VgaPakApi *)s_svc->get_pak("vga.pak");
    s_kbd  = (const KbdPakApi *)s_svc->get_pak("kbd.pak");
    s_ms   = (const MemStrPakApi *)s_svc->get_pak("memstr.pak");
    s_heap = (const KHeapPakApi *)s_svc->get_pak("kheap.pak");
    if (!s_vga || !s_kbd || !s_ms) return;

    uint8_t vt = term_cur_vt();
    s_host->vga_init_shell();
    s_host->vga_print_shell_banner();

    char input[244];
    for (;;) {
        char drv = s_host->get_cur_drive ? s_host->get_cur_drive() : *s_host->cur_drive;
        if (!DRV_IS_VALID_CODE(drv)) drv = 'C';
        const char *dpath = s_host->get_cur_dir_path ? s_host->get_cur_dir_path() : s_host->cur_dir_path;

        s_host->vga_shell_reset_attr();
        s_vga->shell_putchar('\n');
        term_put_drive(drv);
        s_vga->shell_putchar(':');
        s_vga->shell_puts(dpath);
        s_vga->shell_puts("> ");

        int len = 0;
        int hist_pos = s_hist_cnt[vt];
        for (;;) {
            uint16_t k = s_kbd->getkey();
            if (k == KEY_ENTER) {
                input[len] = 0;
                s_vga->shell_putchar('\n');
                break;
            } else if (k == KEY_TAB) {
                shell_tab_complete(input, &len, drv, dpath);
            } else if (k == KEY_BS) {
                if (len > 0) {
                    len--;
                    s_host->vga_shell_backspace();
                }
            } else if (k == KEY_ESC) {
                shell_replace_input(input, &len, NULL);
                hist_pos = s_hist_cnt[vt];
            } else if (k == KEY_UP) {
                if (s_hist_cnt[vt] > 0 && hist_pos > 0) {
                    hist_pos--;
                    shell_replace_input(input, &len, s_hist[vt][hist_pos]);
                }
            } else if (k == KEY_DOWN) {
                if (hist_pos + 1 < s_hist_cnt[vt]) {
                    hist_pos++;
                    shell_replace_input(input, &len, s_hist[vt][hist_pos]);
                } else if (hist_pos < s_hist_cnt[vt]) {
                    hist_pos = s_hist_cnt[vt];
                    shell_replace_input(input, &len, NULL);
                }
            } else if (k >= 0x20 && k <= 0x7E && len < 240) {
                input[len++] = (char)k;
                s_vga->shell_putchar((char)k);
            }
        }

        const char *p = s_ms->skip_spaces(input);
        if (*p == 0) continue;
        hist_push(vt, p);
        if (term_exec_line(p, false)) break;
    }
}
