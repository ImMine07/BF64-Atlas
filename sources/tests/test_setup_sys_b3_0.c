#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <setjmp.h>
#include <assert.h>

#undef toupper

#include "bf64.h"

/* Pull in setup_sys.c directly for host-side state machine verification */
#include "os/setup_sys.c"

static jmp_buf g_reboot_jmp;
static const uint16_t *g_keys = NULL;
static int g_key_idx = 0;
static int g_key_cnt = 0;

static int g_mock_exist = 0;
static bool g_mock_has_ver = false;
static Bf64VerStamp g_mock_ver = { BF64_VER_MAGIC, 3, 0, 2026, 43, 0 };
static int g_mock_ver_cmp = 0;
static uint8_t g_mock_fs = FS_NONE;

static int g_install_calls = 0;
static bool g_last_full = false;
static bool g_last_upgrade = false;
static bool g_last_migrate = false;
static int g_uninstall_calls = 0;

static void mock_cursor_enable(bool on) { (void)on; }
static void mock_cursor_set(int r, int c) { (void)r; (void)c; }
static void mock_fill_rect(int r0, int c0, int r1, int c1, char ch, uint8_t a) {
    (void)r0; (void)c0; (void)r1; (void)c1; (void)ch; (void)a;
}
static void mock_draw_box(int r0, int c0, int r1, int c1, uint8_t ba, uint8_t fa) {
    (void)r0; (void)c0; (void)r1; (void)c1; (void)ba; (void)fa;
}
static void mock_print_at(int r, int c, const char *s, uint8_t a) {
    (void)r; (void)c; (void)s; (void)a;
}
static void mock_print_center(int r, const char *s, uint8_t a) {
    (void)r; (void)s; (void)a;
}
static void mock_shell_putchar(char c) { (void)c; }
static void mock_shell_puts(const char *s) { (void)s; }

static uint16_t mock_getkey(void) {
    assert(g_key_idx < g_key_cnt);
    return g_keys[g_key_idx++];
}
static bool mock_check_esc(void) { return false; }
static void mock_flush(void) {}

static void mock_draw_base(const char *t, const char *s) { (void)t; (void)s; }
static void mock_draw_dialog(const char *t) { (void)t; }
static void mock_clear_dialog(void) {}
static void mock_draw_status(const char *s) { (void)s; }
static void mock_draw_2opt(int sel, const char *a, const char *b) { (void)sel; (void)a; (void)b; }
static void mock_draw_menu_row(int r, bool sel, const char *t) { (void)r; (void)sel; (void)t; }
static void mock_draw_bar_frame(void) {}
static void mock_update_bar(uint32_t cur, uint32_t tot) { (void)cur; (void)tot; }
static bool mock_wait_yn(void) {
    for (;;) {
        uint16_t k = mock_getkey();
        if (k == 'y' || k == 'Y') return true;
        if (k == 'n' || k == 'N' || k == KEY_ESC) return false;
    }
}
static bool mock_confirm_window(const char *wt, const char *bt, const char *w1,
                                const char *w2, const char *ask, const char *st) {
    (void)wt; (void)bt; (void)w1; (void)w2; (void)ask; (void)st;
    return mock_wait_yn();
}
static void mock_notice(const char *m, uint8_t ma, const char *s, uint8_t sa) {
    (void)m; (void)ma; (void)s; (void)sa;
}

static void mock_sb_char(char *dst, int *pos, int max_len, char ch) {
    if (*pos + 1 < max_len) { dst[(*pos)++] = ch; dst[*pos] = 0; }
}
static void mock_sb_append(char *dst, int *pos, int max_len, const char *src) {
    while (*src && *pos + 1 < max_len) dst[(*pos)++] = *src++;
    if (max_len > 0) dst[*pos] = 0;
}
static void mock_sb_u32(char *dst, int *pos, int max_len, uint32_t v) {
    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%u", v);
    mock_sb_append(dst, pos, max_len, tmp);
}

static const VgaPakApi g_vga_api = {
    1, mock_cursor_enable, mock_cursor_set, mock_fill_rect, mock_draw_box,
    mock_print_at, mock_print_center, mock_shell_putchar, mock_shell_puts
};
static const KbdPakApi g_kbd_api = { 1, mock_getkey, mock_check_esc, mock_flush, NULL };
static const TuiPakApi g_tui_api = {
    1, mock_draw_base, mock_draw_dialog, mock_clear_dialog, mock_draw_status,
    mock_draw_2opt, mock_draw_menu_row, mock_draw_bar_frame, mock_update_bar,
    mock_confirm_window, mock_notice, mock_wait_yn
};
static const MemStrPakApi g_ms_api = {
    1, memset, memcpy, memcmp, strlen, NULL, NULL, NULL, NULL,
    mock_sb_char, mock_sb_append, mock_sb_u32
};

static const void *mock_pak_get(const char *name) {
    if (strcmp(name, "vga.pak") == 0) return &g_vga_api;
    if (strcmp(name, "kbd.pak") == 0) return &g_kbd_api;
    if (strcmp(name, "tui.pak") == 0) return &g_tui_api;
    if (strcmp(name, "memstr.pak") == 0) return &g_ms_api;
    return NULL;
}

static const BF64PakRegistry g_pak_reg = {
    BF64_PAK_REG_MAGIC, BF64_PAK_ABI_VER, 0x030000, 4,
    mock_pak_get, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};

static void mock_ata_rescan(void) {}
static bool mock_ata_identify(uint8_t dev, uint32_t *out_secs) {
    (void)dev;
    *out_secs = 65536;
    return true;
}
static int mock_detect_c(uint32_t *p1, uint32_t *p1c, uint32_t *p2, uint8_t *fs) {
    *p1 = 2048; *p1c = 128; *p2 = 2176; *fs = g_mock_fs;
    return g_mock_exist;
}
static bool mock_detect_ver(int exist, uint32_t p1, Bf64VerStamp *out) {
    (void)exist; (void)p1;
    *out = g_mock_ver;
    return g_mock_has_ver;
}
static int mock_ver_cmp(const Bf64VerStamp *a, const Bf64VerStamp *b) {
    (void)a; (void)b;
    return g_mock_ver_cmp;
}
static bool mock_install(bool full_mode, bool upgrade_only, bool migrate_to_bffs,
                         void (*phase_cb_fn)(const char *),
                         void (*prog_cb)(uint32_t, uint32_t)) {
    g_install_calls++;
    g_last_full = full_mode;
    g_last_upgrade = upgrade_only;
    g_last_migrate = migrate_to_bffs;
    if (phase_cb_fn) phase_cb_fn("Installing...");
    if (prog_cb) prog_cb(100, 100);
    return true;
}
static bool mock_uninstall(void (*phase_cb_fn)(const char *)) {
    g_uninstall_calls++;
    if (phase_cb_fn) phase_cb_fn("Removing...");
    return true;
}
static void mock_reboot(void) { longjmp(g_reboot_jmp, 1); }
static void mock_set_bar_label(const char *l) { (void)l; }

static void run_scenario(const uint16_t *keys, int cnt) {
    static const Bf64VerStamp cur_ver = { BF64_VER_MAGIC, 3, 0, 2026, 43, 0 };
    SetupHostApi host;
    memset(&host, 0, sizeof(host));
    host.abi_version = SYS1_ABI_VER;
    host.pak_reg = &g_pak_reg;
    host.ver_stamp = &cur_ver;
    host.ata_rescan = mock_ata_rescan;
    host.ata_identify = mock_ata_identify;
    host.fs_detect_existing_c = mock_detect_c;
    host.fs_detect_installed_ver = mock_detect_ver;
    host.bf64_ver_cmp = mock_ver_cmp;
    host.fs_install_hdd = mock_install;
    host.fs_uninstall_hdd = mock_uninstall;
    host.sys_reboot = mock_reboot;
    host.tui_draw_menu_row = mock_draw_menu_row;
    host.tui_set_bar_label = mock_set_bar_label;

    g_keys = keys;
    g_key_idx = 0;
    g_key_cnt = cnt;
    g_install_calls = 0;
    g_uninstall_calls = 0;

    if (setjmp(g_reboot_jmp) == 0) {
        sys_init(&host);
        assert(0 && "sys_init should reboot on completion");
    }
    assert(g_key_idx == g_key_cnt);
}

int main(void) {
    /* 1. Blank disk: Welcome -> Tour (next, prev, skip) -> Full format -> Confirm Y -> Reboot */
    g_mock_exist = 0; g_mock_has_ver = false; g_mock_fs = FS_NONE;
    {
        const uint16_t keys[] = { 't', KEY_RIGHT, KEY_LEFT, 's', KEY_DOWN, KEY_ENTER, 'y', KEY_ENTER };
        run_scenario(keys, (int)(sizeof(keys) / sizeof(keys[0])));
        assert(g_install_calls == 1 && g_last_full == true && g_last_upgrade == false && g_last_migrate == false);
    }

    /* 2. Legacy BF64FS (exist=2, older): Welcome -> License(Y) -> Upgrade -> Migrate -> Confirm N -> Keep -> Confirm Y -> Reboot */
    g_mock_exist = 2; g_mock_has_ver = true; g_mock_ver_cmp = -1; g_mock_fs = FS_BF64FS;
    {
        const uint16_t keys[] = { KEY_ENTER, 'y', '1', '1', 'n', '2', 'y', KEY_ENTER };
        run_scenario(keys, (int)(sizeof(keys) / sizeof(keys[0])));
        assert(g_install_calls == 1 && g_last_full == false && g_last_upgrade == true && g_last_migrate == false);
    }

    /* 3. Unified BFFS same version (exist=3, ver_cmp=0): Welcome -> License(N->back, ENTER, Y) -> Repair -> Confirm Y -> Reboot */
    g_mock_exist = 3; g_mock_has_ver = true; g_mock_ver_cmp = 0; g_mock_fs = FS_BFFS;
    {
        const uint16_t keys[] = { KEY_ENTER, 'n', KEY_ENTER, 'y', KEY_ENTER, 'y', KEY_ENTER };
        run_scenario(keys, (int)(sizeof(keys) / sizeof(keys[0])));
        assert(g_install_calls == 1 && g_last_full == false && g_last_upgrade == true && g_last_migrate == false);
    }

    /* 4. Newer version installed (ver_cmp=+1): Welcome -> License(Y) -> Upgrade blocked -> [2] Uninstall -> 2-step Y/Y -> Reboot */
    g_mock_exist = 3; g_mock_has_ver = true; g_mock_ver_cmp = 1; g_mock_fs = FS_BFFS;
    {
        const uint16_t keys[] = { KEY_ENTER, 'y', '2', 'y', 'y', KEY_ENTER };
        run_scenario(keys, (int)(sizeof(keys) / sizeof(keys[0])));
        assert(g_uninstall_calls == 1 && g_install_calls == 0);
    }

    printf("ALL SETUP.SYS STATE-MACHINE TESTS PASSED!\n");
    return 0;
}
