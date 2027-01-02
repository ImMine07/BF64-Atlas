#define BF64_HOST_TEST 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <assert.h>
#include "bf64.h"

/* Host replacements for 32-bit inline asm memstr.pak */
void *k_memset(void *dst, int val, size_t n) { return memset(dst, val, n); }
void *k_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
int   k_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
size_t k_strlen(const char *s) { return strlen(s); }
char k_toupper(char c) { return (char)toupper((unsigned char)c); }
int  k_strcasecmp(const char *a, const char *b) { return strcasecmp(a, b); }
void k_u32_to_str(uint32_t v, char *buf) { sprintf(buf, "%u", v); }
const char *pak_skip_spaces(const char *s) { while (*s == ' ') s++; return s; }
void pak_sb_char(char *dst, int *pos, int max, char c) { if (*pos + 1 < max) { dst[(*pos)++] = c; dst[*pos] = 0; } }
void pak_sb_append(char *dst, int *pos, int max, const char *s) { while (*s) pak_sb_char(dst, pos, max, *s++); }
void pak_sb_u32(char *dst, int *pos, int max, uint32_t v) { char b[16]; k_u32_to_str(v, b); pak_sb_append(dst, pos, max, b); }

/* Simulated 16 MB HDD (32768 sectors) + 1.44 MB Setup Floppy */
#define HDD_SECS 32768U
#define FLP_SECS 2880U
static uint8_t g_hdd[HDD_SECS * 512U];
static uint8_t g_flp[FLP_SECS * 512U];
static uint8_t g_mig_stage[2 * 1024 * 1024];
static uint8_t g_ext_heap[6 * 1024 * 1024];

uint8_t *host_mig_stage_buf(uint32_t *out_cap) {
    *out_cap = (uint32_t)sizeof(g_mig_stage);
    return g_mig_stage;
}

/* Kernel globals & mocks */
BootInfo g_boot_info;
uint8_t  g_vm_opt_mode = 0;
uint8_t  g_basic_opt_mode = 0;
uint8_t  g_vga12_full_copy = 1;
uint8_t  g_shell_mode  = 0;
uint8_t  g_shell_attr  = 0;
char     g_cur_drive   = 'C';
uint16_t g_cur_dir_id  = 0;
char     g_cur_dir_path[64] = "\\";

uint8_t  g_mbr_template[512] = {0};
const uint8_t g_rm16_tramp[16]    = {0};
const uint32_t g_rm16_tramp_size  = 16;

static char g_shell_out[8192];
static size_t g_shell_out_len = 0;
static void reset_out(void) { g_shell_out[0] = 0; g_shell_out_len = 0; }

/* Simulated VConsoles (4 VTs) */
static VConsole g_vcs[VC_COUNT];
static uint8_t  g_active_vt = 0;
static uint16_t g_next_key  = 'N';

void vga_vc_init(void) {
    memset(g_vcs, 0, sizeof(g_vcs));
    for (uint8_t i = 0; i < VC_COUNT; i++) {
        g_vcs[i].cur_drive = 'C';
        g_vcs[i].cur_dir_id = 0;
        strcpy(g_vcs[i].cur_dir_path, "\\");
    }
    g_active_vt = 0;
}
void vga_switch_vt(uint8_t vt) { if (vt < VC_COUNT) g_active_vt = vt; }
uint8_t vga_active_vt(void) { return g_active_vt; }
VConsole *vga_get_vc(uint8_t vt) { return &g_vcs[vt < VC_COUNT ? vt : 0]; }
VConsole *vga_cur_vc(void) { return &g_vcs[sched_current_vt()]; }
void vga_set_boot_direct(bool d) { (void)d; }
void kbd_poll_once(void) {}
void kbd_flush(void) {}
uint16_t kbd_getkey(void) { return g_next_key; }
bool kbd_check_esc(void) { return false; }

void vga_shell_putchar(char c) {
    if (g_shell_out_len + 1 < sizeof(g_shell_out)) {
        g_shell_out[g_shell_out_len++] = c;
        g_shell_out[g_shell_out_len] = 0;
    }
}
void vga_shell_puts(const char *s) { while (*s) vga_shell_putchar(*s++); }
void vga_shell_put_u32(uint32_t v) { char b[16]; k_u32_to_str(v, b); vga_shell_puts(b); }
void vga_shell_put_u32_pad(uint32_t v, int w) {
    char b[16]; k_u32_to_str(v, b);
    vga_shell_puts(b);
    for (int i = (int)strlen(b); i < w; i++) vga_shell_putchar(' ');
}
void vga_cursor_enable(bool on) { (void)on; }
void vga_fill_rect(int r0, int c0, int r1, int c1, char ch, uint8_t attr) {
    (void)r0; (void)c0; (void)r1; (void)c1; (void)ch; (void)attr;
}
void vga_print_at(int r, int c, const char *s, uint8_t attr) { (void)r; (void)c; (void)s; (void)attr; }
void vga_print_center(int r, const char *s, uint8_t attr) { (void)r; (void)s; (void)attr; }
void sys_reboot(void) {}

void ata_init(void) {}
void ata_rescan(void) {}
bool ata_identify(uint8_t drv, uint32_t *out) {
    if (drv != 0) return false;
    *out = HDD_SECS;
    return true;
}
bool ata_read_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, void *buf) {
    if (drv != 0 || lba + cnt > HDD_SECS) return false;
    memcpy(buf, g_hdd + lba * 512U, cnt * 512U);
    return true;
}
static uint32_t g_hdd_write_secs = 0;
static char     g_phase_log[2048];
static void reset_phase_log(void) { g_phase_log[0] = 0; }
static void phase_log_cb(const char *msg) {
    if (!msg) return;
    size_t cur = strlen(g_phase_log);
    size_t n = strlen(msg);
    if (cur + n + 2 < sizeof(g_phase_log)) {
        memcpy(g_phase_log + cur, msg, n);
        g_phase_log[cur + n] = '\n';
        g_phase_log[cur + n + 1] = 0;
    }
}

bool ata_write_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, const void *buf) {
    if (drv != 0 || lba + cnt > HDD_SECS) return false;
    memcpy(g_hdd + lba * 512U, buf, cnt * 512U);
    g_hdd_write_secs += cnt;
    return true;
}
void ata_flush(uint8_t drv) { (void)drv; }

bool fdc_probe(uint8_t drv, uint32_t *out) {
    if (drv != 0) return false;
    *out = FLP_SECS;
    return true;
}
bool fdc_read_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, void *buf) {
    if (drv != 0 || lba + cnt > FLP_SECS) return false;
    memcpy(buf, g_flp + lba * 512U, cnt * 512U);
    return true;
}
bool fdc_write_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, const void *buf) {
    if (drv != 0 || lba + cnt > FLP_SECS) return false;
    memcpy(g_flp + lba * 512U, buf, cnt * 512U);
    return true;
}
bool fdc_is_write_protected(uint8_t drv) { (void)drv; return false; }

static uint32_t s_rd_prog_calls = 0;
static uint32_t s_rd_prog_last_cur = 0;
static uint32_t s_rd_prog_last_tot = 0;
static void test_rd_prog_cb(uint32_t cur, uint32_t tot) {
    s_rd_prog_calls++;
    s_rd_prog_last_cur = cur;
    s_rd_prog_last_tot = tot;
}

void exec_bf(const char *src) { (void)src; }
void bf_exec_file_via_sys(const DriveInfo *di, const char *base, const uint8_t *raw, uint32_t raw_sz) {
    (void)di; (void)base; (void)raw; (void)raw_sz;
}
void bf_exec_file_direct(const DriveInfo *di, const char *base, const uint8_t *raw, uint32_t raw_sz) {
    (void)di; (void)base; (void)raw; (void)raw_sz;
}
void bf_launch_shell(void) {}
void edit_launch(const char *p) { (void)p; }
static char g_last_exec_sys[32];
bool sys_try_exec_sys_module(const char *base, const char *ext, const char *args) {
    (void)base; (void)ext; (void)args; return false;
}
bool sys_exec_sys_file(uint8_t dev_id, uint16_t parent_id,
                       const char *base, const char *ext, const char *args) {
    (void)dev_id; (void)parent_id; (void)args;
    snprintf(g_last_exec_sys, sizeof(g_last_exec_sys), "%s.%s", base ? base : "", ext ? ext : "");
    return true;
}
bool app_launch_bf64app_buf(const uint8_t *buf, uint32_t buf_bytes) {
    (void)buf; (void)buf_bytes;
    snprintf(g_last_exec_sys, sizeof(g_last_exec_sys), "BF64APP.APP");
    return true;
}

void *isr_stub_table[32] = {0};
void isr_spurious_stub(void) {}
void irq0_stub(void) {}
void irq_yield_stub(void) {}

static ExcFrame s_fake_f;
static void fault_fn(void *a) {
    (void)a;
    void *p = kalloc(4096U, TID_USER_APP);
    assert(p != NULL);
    sched_lock();
    idt_exception_handler(&s_fake_f);
}

static void dummy_task(void *arg) { (void)arg; }

/* Load real built bf64_pm32.img into simulated floppy A: */
static void load_floppy_img(void) {
    FILE *f = fopen("images/bf64_pm32.img", "rb");
    assert(f != NULL);
    size_t n = fread(g_flp, 1, sizeof(g_flp), f);
    fclose(f);
    assert(n == sizeof(g_flp));
}

static void run_stage2_extract(void) {
    assert(fs_get_setup_stage() == 2U);
    uint8_t *pkg = NULL;
    uint32_t psz = 0;
    uint16_t pcnt = 0;
    assert(fs_pkg_load_from_c(&pkg, &psz, &pcnt) && pcnt == 17U);
    for (uint16_t pi = 0; pi < pcnt; pi++) {
        char fn[32];
        bool skp = false;
        assert(fs_pkg_extract_entry(pkg, psz, pi, false, fn, &skp) && !skp);
    }
    kfree(pkg);
    assert(fs_delete_system_file("BF64ATLAS", "PKG"));
    fs_set_setup_stage(0U);
    assert(fs_get_setup_stage() == 0U);
}

int main(void) {
    load_floppy_img();
    g_boot_info.boot_drive     = 0x00; /* Setup floppy */
    g_boot_info.kernel_sectors = pak_rd16(g_flp + 11);
    g_boot_info.atls_lba       = pak_rd16(g_flp + 13);
    g_boot_info.conv_ram_kb    = 640;
    g_boot_info.ext_ram_kb     = 15360;

    kheap_init(g_ext_heap, (uint32_t)sizeof(g_ext_heap), true);
    sched_init();
    vga_vc_init();

    /* === Test 1: Step 5 Scheduler, KERNEL.SYS 3-Tier Privilege & Lazy VT Activation === */
    printf("[1] Testing KERNEL.SYS 3-Tier Privilege, Lazy VT Spawn & Permissions...\n");
    assert(sched_current_tid() == TID_KERNEL);
    assert(sched_current_priv() == PRIV_KERNEL);

    sched_register_vt_launcher(dummy_task);
    assert(sched_ensure_vt_task(0U) == true); /* Boot starts ONLY VT1 */
    reset_out();
    cmd_tasks();
    assert(strstr(g_shell_out, "KERNEL.SYS") != NULL);
    assert(strstr(g_shell_out, "KERN") != NULL);
    assert(strstr(g_shell_out, "TERM#1") != NULL);
    assert(strstr(g_shell_out, "TERM#2") == NULL); /* VT2 not started yet! */
    assert(strstr(g_shell_out, "TERM#3") == NULL);
    assert(strstr(g_shell_out, "TERM#4") == NULL);

    /* Activate VT2 (simulating Alt+F2) -> TERM#2 spawns lazily */
    assert(sched_ensure_vt_task(1U) == true);
    assert(sched_ensure_vt_task(1U) == true); /* Idempotent */
    reset_out();
    cmd_tasks();
    assert(strstr(g_shell_out, "TERM#2") != NULL);
    assert(strstr(g_shell_out, "TERM#3") == NULL); /* VT3 still off! */

    /* Activate VT3 & VT4, plus USER/SYSTEM BG tasks */
    assert(sched_ensure_vt_task(2U) == true);
    assert(sched_ensure_vt_task(3U) == true);
    int bg_u = sched_spawn("USER_BG", dummy_task, NULL, 0, 1, 2, PRIV_USER);
    int bg_s = sched_spawn("SYS_BG",  dummy_task, NULL, 0, 1, 2, PRIV_SYSTEM);
    assert(bg_u > 0 && bg_s > 0);

    KHeapStats hs_before;
    kheap_stats(&hs_before);
    assert(hs_before.used_bytes >= 6U * TASK_STACK_BYTES);

    /* Simulate running as PRIV_USER */
    sched_set_current_priv(PRIV_USER);
    assert(sched_kill(TID_KERNEL) == -2);        /* KERNEL.SYS protected */
    assert(sched_kill(5U) == -4);                /* Priority-0 TERM#2 protected from USER */
    assert(sched_kill((uint16_t)bg_s) == -4);    /* PRIV_SYSTEM task protected from USER */
    assert(sched_kill((uint16_t)bg_u) == 0);     /* USER can kill USER BG task */
    assert(sched_kill((uint16_t)bg_u) == -1);    /* Already reaped */

    /* Elevate to PRIV_SYSTEM: can kill SYS_BG & TERM#4, but TID 0 (KERNEL.SYS) stays protected! */
    sched_set_current_priv(PRIV_SYSTEM);
    assert(sched_kill(TID_KERNEL) == -2);        /* KERNEL.SYS strictly protected even from SYSTEM */
    assert(sched_kill((uint16_t)bg_s) == 0);
    assert(sched_kill(7U) == 0);

    KHeapStats hs_after;
    kheap_stats(&hs_after);
    assert(hs_after.used_bytes < hs_before.used_bytes); /* 3 stacks freed */

    /* Verify external 32-bit BF64APP task visibility & accurate MEM(KB) accounting */
    int app_tid = sched_spawn("BF64 Panic", dummy_task, NULL, 0, 1, 3, PRIV_USER);
    assert(app_tid > 0);
    sched_set_task_mem((uint16_t)app_tid, 8192U, TID_USER_APP);
    void *app_blk = kalloc(65536U, TID_USER_APP);
    assert(app_blk != NULL);
    reset_out();
    cmd_tasks();
    assert(strstr(g_shell_out, "BF64 Panic") != NULL);
    /* 32 KB stack + 8 KB static + 64 KB TID_USER_APP heap = 104 KB */
    assert(strstr(g_shell_out, "104\n") != NULL);
    kfree(app_blk);
    assert(sched_kill((uint16_t)app_tid) == 0);

    /* Test TASKS command output */
    reset_out();
    cmd_tasks();
    assert(strstr(g_shell_out, "KERNEL.SYS") != NULL);
    assert(strstr(g_shell_out, "TERM#1") != NULL);
    assert(strstr(g_shell_out, "TERM#2") != NULL);
    assert(strstr(g_shell_out, "TERM#3") != NULL);
    assert(strstr(g_shell_out, "TERM#4") == NULL);
    assert(strstr(g_shell_out, "250 Hz") != NULL);

    /* Test preempt lock suppresses timer switch */
    sched_start_multitasking(); /* sets s_sched_active = true in host test */
    uint32_t fake_esp = 0x12345678U;
    sched_lock();
    assert(sched_irq0_tick(fake_esp) == fake_esp); /* Locked -> no switch */
    sched_unlock();
    assert(sched_irq0_tick(fake_esp) != fake_esp); /* Unlocked -> switched to TERM#1 (VT0)! */
    assert(sched_current_vt() == 0);

    /* SYSTEM KILL <self> is also unblocked (returns 0 in host test) */
    sched_set_current_priv(PRIV_SYSTEM);
    assert(sched_kill(sched_current_tid()) == 0);

    /* === Test 2: Phase 3 3-Tier BFFS Privilege (KERN > SYS > USR) === */
    printf("[2] Testing 3-Tier BFFS File & Directory Permissions (KERN > SYS > USR)...\n");
    assert(fs_install_hdd(false, false, false, NULL, NULL));
    /* Stage 1 sets setup_stage=2 and copies BF64ATLAS.PKG; run Stage 2 LZSS extraction */
    run_stage2_extract();

    /* Switch to PRIV_USER (default) */
    sched_set_current_priv(PRIV_USER);
    reset_out();
    cmd_del_file("\\TOOL\\EDIT.SYS");
    assert(strstr(g_shell_out, "permission denied (system file)") != NULL);

    reset_out();
    cmd_rename_file("\\TOOL\\EDIT.SYS \\TOOL\\EDIT2.SYS");
    assert(strstr(g_shell_out, "permission denied (system file)") != NULL);

    reset_out();
    cmd_rmdir("\\SYSTEM");
    assert(strstr(g_shell_out, "permission denied (system file)") != NULL);

    uint8_t rbuf[256];
    uint32_t rbytes = 0;
    assert(fs_read_raw_file("\\TOOL\\EDIT.SYS", rbuf, sizeof(rbuf), &rbytes) == 2);
    assert(fs_write_raw_file("\\TOOL\\EDIT.SYS", rbuf, 16) == 2);

    /* Phase 10.2: PRIV_USER can read C:\SYSTEM\HELP\ATLAS.HLP (BHP1, 20 topics), but cannot overwrite it */
    {
        static uint8_t hlp_hdr[64];
        uint32_t hlp_got = 0;
        assert(fs_read_raw_file("C:\\SYSTEM\\HELP\\ATLAS.HLP", hlp_hdr, sizeof(hlp_hdr), &hlp_got) == BF64_OK);
        assert(hlp_got == sizeof(hlp_hdr));
        const HelpPkgHeader *hh = (const HelpPkgHeader *)(const void *)hlp_hdr;
        assert(hh->magic == BHP1_MAGIC && hh->version == BHP1_VERSION && hh->count == 20U);
        assert(fs_write_raw_file("C:\\SYSTEM\\HELP\\ATLAS.HLP", hlp_hdr, 16) == BF64_ERR_ACCESS);
    }

    /* Verify Phase 3.1 DIR output: NAME | EXT | OWNER | SIZE */
    reset_out();
    cmd_dir_path("\\SYSTEM");
    assert(strstr(g_shell_out, "NAME") != NULL && strstr(g_shell_out, "EXT") != NULL &&
           strstr(g_shell_out, "OWNER") != NULL && strstr(g_shell_out, "SIZE") != NULL);
    assert(strstr(g_shell_out, "KERNEL") != NULL && strstr(g_shell_out, "SYS") != NULL &&
           strstr(g_shell_out, "KERN") != NULL);

    /* Elevate to PRIV_SYSTEM */
    sched_set_current_priv(PRIV_SYSTEM);
    assert(fs_read_raw_file("\\TOOL\\EDIT.SYS", rbuf, sizeof(rbuf), &rbytes) == 0);
    assert(rbytes == sizeof(rbuf));

    /* Rename and delete SYSTEM file (\TOOL\EDIT.SYS) */
    reset_out();
    cmd_rename_file("\\TOOL\\EDIT.SYS \\TOOL\\EDIT2.SYS");
    assert(strstr(g_shell_out, "renamed ") != NULL);

    reset_out();
    cmd_del_file("\\TOOL\\EDIT2.SYS");
    assert(strstr(g_shell_out, "deleted ") != NULL);

    /* Core OS file (\SYSTEM\OS.SYS) deletes under SYSTEM */
    reset_out();
    cmd_del_file("\\SYSTEM\\OS.SYS");
    assert(strstr(g_shell_out, "deleted ") != NULL);
    assert(fs_read_raw_file("\\SYSTEM\\OS.SYS", rbuf, sizeof(rbuf), &rbytes) == 1); /* Gone! */

    /* KERNEL.SYS (BFFS_ATTR_KERN) is strictly protected even under PRIV_SYSTEM! */
    reset_out();
    cmd_del_file("\\SYSTEM\\KERNEL.SYS");
    assert(strstr(g_shell_out, "permission denied (kernel file)") != NULL);
    assert(fs_write_raw_file("\\SYSTEM\\KERNEL.SYS", rbuf, 16) == BF64_ERR_ACCESS);
    reset_out();
    cmd_rename_file("\\SYSTEM\\KERNEL.SYS \\SYSTEM\\K2.SYS");
    assert(strstr(g_shell_out, "permission denied (kernel file)") != NULL);

    /* SYSTEM RMDIR \SYSTEM is blocked because it contains KERNEL.SYS (BFFS_ATTR_KERN)! */
    reset_out();
    cmd_rmdir("\\SYSTEM");
    assert(strstr(g_shell_out, "permission denied (kernel file)") != NULL);
    assert(fs_read_raw_file("\\SYSTEM\\KERNEL.SYS", rbuf, sizeof(rbuf), &rbytes) == 0);

    /* SYSTEM RMDIR on a non-kernel SYSTEM dir (\TOOL) succeeds even when VT0 is inside it */
    cmd_cd_path("\\TOOL");
    assert(strcmp(vga_get_vc(0)->cur_dir_path, "\\TOOL") == 0);
    reset_out();
    cmd_rmdir("\\TOOL");
    assert(strstr(g_shell_out, "removed dir ") != NULL);
    assert(strcmp(vga_get_vc(0)->cur_dir_path, "\\") == 0); /* VT0 auto-reset to root */
    reset_out();
    cmd_cd_path("\\TOOL");
    assert(strstr(g_shell_out, "directory not found") != NULL);

    /* Revert to PRIV_USER -> remaining SYSTEM file (\SYSTEM\TERMINAL.SYS) blocked again */
    sched_set_current_priv(PRIV_USER);
    reset_out();
    cmd_del_file("\\SYSTEM\\TERMINAL.SYS");
    assert(strstr(g_shell_out, "permission denied (system file)") != NULL);

    /* === Test 3: Multi-VT Independent Working Directories & BG <FILE.BF> === */
    printf("[3] Testing Multi-VT Independent Working Dirs & BG <FILE.BF>...\n");
    /* Currently on VT0 (TERM#1): CD to \SYSTEM */
    assert(sched_current_vt() == 0);
    cmd_cd_path("\\SYSTEM");
    assert(strcmp(vga_get_vc(0)->cur_dir_path, "\\SYSTEM") == 0);
    assert(strcmp(vga_get_vc(1)->cur_dir_path, "\\") == 0); /* VT1 unaffected! */

    /* Save HELLO.BF in root and launch BG HELLO.BF */
    cmd_cd_path("\\");
    const char *bf_code = "++++++++[>++++++<-]>.";
    assert(fs_write_raw_file("HELLO.BF", (const uint8_t *)bf_code, (uint32_t)strlen(bf_code)) == 0);
    reset_out();
    assert(fs_bg_launch_bf("HELLO.BF") == true);
    assert(strstr(g_shell_out, "started background task TID=") != NULL);

    reset_out();
    cmd_tasks();
    assert(strstr(g_shell_out, "BF:HELLO") != NULL);

    /* Also test BG DEMO via cmd_bg */
    reset_out();
    cmd_bg("DEMO");
    assert(strstr(g_shell_out, "started background task TID=") != NULL);

    /* === Test 4: Isolated Task Fault Recovery Restores Preempt Lock === */
    printf("[4] Testing Step 4 + Step 5 Fault Recovery & Preempt Lock Restore...\n");
    uint32_t lock_before = g_preempt_lock;
    assert(lock_before == 0);
    memset(&s_fake_f, 0, sizeof(s_fake_f));
    s_fake_f.vector = 0; /* #DE */
    s_fake_f.eip    = 0x0004C123U;
    reset_out();
    bool ok = exc_run_isolated(TID_USER_APP, "LOCK_FAULT", fault_fn, NULL);
    assert(!ok);
    assert(g_preempt_lock == 0); /* Preempt lock restored! */
    assert(kheap_owner_bytes(TID_USER_APP) == 0); /* Heap reclaimed! */
    assert(strstr(g_shell_out, "fault: task terminated (#DE") != NULL);

    /* === Test 5: Phase 4 IN-USE Protection, Cancel-on-Deny, Relocatable SYS1 & SYSTEM\PAK === */
    printf("[5] Testing Phase 4 IN-USE Protection, Cancel-on-Deny & Relocatable Loaders...\n");
    fs_inuse_init();
    assert(fs_install_hdd(false, false, false, NULL, NULL));
    run_stage2_extract();

    /* Cancel-on-deny: PRIV_USER editing SYSTEM/OS.SYS must return BF64_ERR_ACCESS */
    sched_set_current_priv(PRIV_USER);
    assert(fs_check_edit_access("SYSTEM/OS.SYS") == BF64_ERR_ACCESS);
    assert(fs_check_edit_access("SYSTEM/KERNEL.SYS") == BF64_ERR_ACCESS);
    assert(fs_check_edit_access("NEWUSER.TXT") == BF64_OK);

    /* Acquire IN-USE on C:\SYSTEM\OS.SYS -> blocked even under PRIV_SYSTEM */
    assert(fs_inuse_acquire_sys("SYSTEM", "OS", "SYS") == true);
    sched_set_current_priv(PRIV_SYSTEM);
    assert(fs_check_edit_access("SYSTEM/OS.SYS") == BF64_ERR_IN_USE);
    assert(fs_write_raw_file("\\SYSTEM\\OS.SYS", (const uint8_t *)"X", 1) == BF64_ERR_IN_USE);
    assert(fs_read_raw_file("\\SYSTEM\\OS.SYS", rbuf, sizeof(rbuf), &rbytes) == BF64_ERR_IN_USE);
    reset_out();
    cmd_del_file("\\SYSTEM\\OS.SYS");
    assert(strstr(g_shell_out, "file is in use") != NULL);
    reset_out();
    cmd_rename_file("\\SYSTEM\\OS.SYS \\SYSTEM\\OS2.SYS");
    assert(strstr(g_shell_out, "file is in use") != NULL);
    reset_out();
    cmd_rmdir("\\SYSTEM");
    assert(strstr(g_shell_out, "file is in use") != NULL || strstr(g_shell_out, "kernel file") != NULL);

    /* Release IN-USE -> PRIV_SYSTEM access restored */
    fs_inuse_release_sys("SYSTEM", "OS", "SYS");
    assert(fs_check_edit_access("SYSTEM/OS.SYS") == BF64_OK);

    /* Relocatable SYS1: load two concurrent EDIT.SYS instances into distinct kheap buffers */
    void *base1 = NULL, *entry1 = NULL, *base2 = NULL, *entry2 = NULL;
    uint32_t sz1 = 0, sz2 = 0;
    assert(fs_load_sys_module_reloc("TOOL", "EDIT", "SYS", 200U, &base1, &sz1, &entry1));
    assert(fs_load_sys_module_reloc("TOOL", "EDIT", "SYS", 201U, &base2, &sz2, &entry2));
    assert(base1 != NULL && base2 != NULL && base1 != base2);
    assert(entry1 != NULL && entry2 != NULL && entry1 != entry2);
    assert(sz1 == sz2 && sz1 >= sizeof(SysBinHeader));
    kfree(base1);
    kfree(base2);
    assert(kheap_owner_bytes(200U) == 0 && kheap_owner_bytes(201U) == 0);

    /* C:\SYSTEM\PAK\EDITSTAT.PAK installed by Setup and readable via fs_read_sys_pak */
    uint8_t *pak_buf = NULL;
    uint32_t pak_sz = 0;
    assert(fs_read_sys_pak("editstat.pak", &pak_buf, &pak_sz));
    assert(pak_buf != NULL && pak_sz >= sizeof(PakBinHeader));
    PakBinHeader phdr;
    memcpy(&phdr, pak_buf, sizeof(phdr));
    assert(phdr.magic == BF64_PAK_REG_MAGIC && phdr.load_addr == 0U && phdr.reloc_count > 0U);
    kfree(pak_buf);

    /* === Test 6: Phase 5 Persistent PATH, Split C:\TOOL\*.SYS & OS.SYS Exit Reason === */
    printf("[6] Testing Phase 5 Persistent PATH, Split Tools & OS.SYS Exit Reason...\n");
    fs_load_os_cfg();
    assert(strcmp(fs_path_get(), BF64_DEFAULT_PATH) == 0);
    assert(fs_path_set("c:/mybin;c:/tool") == true);
    assert(strcmp(fs_path_get(), "C:\\MYBIN;C:\\TOOL") == 0);
    /* Verify persistence across reload */
    fs_load_os_cfg();
    assert(strcmp(fs_path_get(), "C:\\MYBIN;C:\\TOOL") == 0);
    fs_path_reset();
    assert(strcmp(fs_path_get(), BF64_DEFAULT_PATH) == 0);

    /* All 5 split tools resolve via PATH from root C:\ */
    cmd_cd_path("\\");
    g_last_exec_sys[0] = 0;
    assert(fs_try_exec_direct("HELP") == true && strcmp(g_last_exec_sys, "HELP.SYS") == 0);
    assert(fs_try_exec_direct("SETTINGS") == true && strcmp(g_last_exec_sys, "SETTINGS.SYS") == 0);
    assert(fs_try_exec_direct("FORMAT D:") == true && strcmp(g_last_exec_sys, "FORMAT.SYS") == 0);
    assert(fs_try_exec_direct("DEFRAG") == true && strcmp(g_last_exec_sys, "DEFRAG.SYS") == 0);
    assert(fs_try_exec_direct("CONVERT") == true && strcmp(g_last_exec_sys, "CONVERT.SYS") == 0);

    /* Deleting HELP.SYS under PRIV_SYSTEM causes graceful unknown-command fallback */
    sched_set_current_priv(PRIV_SYSTEM);
    cmd_del_file("\\TOOL\\HELP.SYS");
    assert(fs_try_exec_direct("HELP") == false);

    /* Verify OS.SYS abnormal termination tracking & persistent BFFS shutdown state */
    assert(fs_get_shutdown_state() == SHUTDOWN_CLEAN);
    fs_set_shutdown_state(SHUTDOWN_DIRTY_POWER);
    assert(fs_get_shutdown_state() == SHUTDOWN_DIRTY_POWER);
    fs_set_shutdown_state(SHUTDOWN_DIRTY_OS_KILL);
    assert(fs_get_shutdown_state() == SHUTDOWN_DIRTY_OS_KILL);
    fs_set_shutdown_state(SHUTDOWN_DIRTY_OS_FAULT);
    assert(fs_get_shutdown_state() == SHUTDOWN_DIRTY_OS_FAULT);
    fs_set_shutdown_state(SHUTDOWN_DIRTY_PANIC);
    assert(fs_get_shutdown_state() == SHUTDOWN_DIRTY_PANIC);
    fs_set_shutdown_state(SHUTDOWN_CLEAN);
    assert(fs_get_shutdown_state() == SHUTDOWN_CLEAN);

    sched_init();
    int os_tid = sched_spawn(BF64_OS_FILENAME, dummy_task, NULL, 0xFFU, 0U, 2U, PRIV_SYSTEM);
    assert(os_tid == (int)TID_OS);
    sched_set_current_priv(PRIV_SYSTEM);
    assert(sched_kill(TID_OS) == 0);
    assert(sched_get_os_exit_reason() == OS_EXIT_KILLED);

    /* === Test 7: Phase 6 APPS.DB, APP LIST/INFO, INSTALL & UNINSTALL === */
    printf("[7] Testing Phase 6 APPS.DB, APP LIST/INFO, INSTALL & UNINSTALL...\n");
    fs_inuse_init();
    assert(fs_install_hdd(false, false, false, NULL, NULL));
    run_stage2_extract();
    cmd_cd_path("\\");
    sched_set_current_priv(PRIV_USER);

    /* Built-in C:\TOOL\*.SYS apps auto-registered in C:\SYSTEM\APPS.DB */
    reset_out();
    cmd_app("LIST");
    assert(strstr(g_shell_out, "BF") != NULL);
    assert(strstr(g_shell_out, "EDIT") != NULL);
    assert(strstr(g_shell_out, "HELP") != NULL);
    assert(strstr(g_shell_out, "SETTINGS") != NULL);
    assert(strstr(g_shell_out, "FORMAT") != NULL);
    assert(strstr(g_shell_out, "DEFRAG") != NULL);
    assert(strstr(g_shell_out, "CONVERT") != NULL);

    reset_out();
    cmd_app("INFO EDIT");
    assert(strstr(g_shell_out, "\\TOOL\\EDIT.SYS") != NULL);
    assert(strstr(g_shell_out, "BUILTIN") != NULL);

    /* Stage a user-owned .SYS binary (MYSRC.SYS) and install it under PRIV_USER */
    static uint8_t hbuf[32768];
    sched_set_current_priv(PRIV_SYSTEM);
    uint32_t hbytes = 0;
    assert(fs_read_raw_file("\\TOOL\\HELP.SYS", hbuf, sizeof(hbuf), &hbytes) == 0 && hbytes > 0);
    sched_set_current_priv(PRIV_USER);
    assert(fs_write_raw_file("MYSRC.SYS", hbuf, hbytes) == 0);

    reset_out();
    cmd_install("MYSRC.SYS MYHELP");
    assert(strstr(g_shell_out, "installed MYHELP -> C:\\APPS\\MYHELP\\MYHELP.SYS") != NULL);

    /* Direct execution resolves MYHELP via APPS.DB fallback even though \APPS\MYHELP is not in PATH */
    g_last_exec_sys[0] = 0;
    assert(fs_try_exec_direct("MYHELP") == true);
    assert(strcmp(g_last_exec_sys, "MYHELP.SYS") == 0);

    /* Built-in system app uninstall blocked under PRIV_USER */
    reset_out();
    cmd_uninstall("EDIT");
    assert(strstr(g_shell_out, "permission denied (system app)") != NULL);

    /* Verify lookup path & clean uninstall */
    uint8_t c_dev = 0;
    assert(fs_letter_to_dev_id('C', &c_dev));
    DriveInfo cdi;
    assert(fs_probe_drive(c_dev, &cdi) && cdi.formatted);
    assert(fs_apps_lookup_exec("MYHELP", (char *)rbuf));
    assert(strcmp((const char *)rbuf, "\\APPS\\MYHELP\\MYHELP.SYS") == 0);
    /* Uninstall MYHELP cleanly */
    reset_out();
    cmd_uninstall("MYHELP");
    assert(strstr(g_shell_out, "uninstalled MYHELP") != NULL);
    assert(fs_apps_lookup_exec("MYHELP", (char *)rbuf) == false);
    assert(fs_try_exec_direct("MYHELP") == false);

    /* === Test 8: Phase 7 FNV-1a Selective Repair (0 B written if intact, C:\APPS preserved) === */
    printf("[8] Testing Phase 7 FNV-1a Selective Repair & C:\\APPS Preservation...\n");
    /* Install a user app (KEPTAPP) and a user file (USERNOTE.TXT) before Repair */
    reset_out();
    cmd_install("MYSRC.SYS KEPTAPP");
    assert(strstr(g_shell_out, "installed KEPTAPP -> C:\\APPS\\KEPTAPP\\KEPTAPP.SYS") != NULL);
    const char *note = "Preserve me across repair!";
    assert(fs_write_raw_file("USERNOTE.TXT", (const uint8_t *)note, (uint32_t)strlen(note)) == 0);

    /* 8a) Healthy disk Repair -> 0 files repaired, 0 HDD sectors written! */
    g_hdd_write_secs = 0;
    reset_phase_log();
    assert(fs_install_hdd(false, true, false, phase_log_cb, NULL));
    uint32_t r_chk = 0, r_rep = 0, r_skp = 0;
    fs_last_repair_stats(&r_chk, &r_rep, &r_skp);
    assert(r_chk >= 11U && r_rep == 0U && r_skp == r_chk);
    assert(g_hdd_write_secs == 0U);
    assert(strstr(g_phase_log, "Checking KERNEL.SYS...") != NULL);
    assert(strstr(g_phase_log, "Checking EDIT.SYS...") != NULL);
    assert(strstr(g_phase_log, "Repairing ") == NULL);

    /* 8b) Delete HELP.SYS and corrupt DEFRAG.SYS -> Repair uses "Repairing ..." wording! */
    sched_set_current_priv(PRIV_SYSTEM);
    cmd_del_file("\\TOOL\\HELP.SYS");
    assert(fs_write_raw_file("\\TOOL\\DEFRAG.SYS", (const uint8_t *)"CORRUPT!", 8) == 0);
    sched_set_current_priv(PRIV_USER);

    g_hdd_write_secs = 0;
    reset_phase_log();
    fs_set_install_is_repair(true);
    assert(fs_install_hdd(false, true, false, phase_log_cb, NULL));
    fs_last_repair_stats(&r_chk, &r_rep, &r_skp);
    assert(r_rep == 2U && r_skp == r_chk - 2U && g_hdd_write_secs > 0U);
    assert(strstr(g_phase_log, "Repairing HELP.SYS...") != NULL);
    assert(strstr(g_phase_log, "Repairing DEFRAG.SYS...") != NULL);
    assert(strstr(g_phase_log, "Repairing EDIT.SYS...") == NULL);
    assert(strstr(g_phase_log, "Repairing KERNEL.SYS...") == NULL);

    /* 8c) Upgrade mode uses "Updating ..." wording (distinct from Repair)! */
    sched_set_current_priv(PRIV_SYSTEM);
    cmd_del_file("\\TOOL\\HELP.SYS");
    sched_set_current_priv(PRIV_USER);
    reset_phase_log();
    fs_set_install_is_repair(false);
    assert(fs_install_hdd(false, true, false, phase_log_cb, NULL));
    assert(strstr(g_phase_log, "Updating HELP.SYS...") != NULL);
    assert(strstr(g_phase_log, "Repairing HELP.SYS...") == NULL);

    /* 8d) Verify C:\APPS\KEPTAPP & USERNOTE.TXT survived intact, and follow-up Repair writes 0 sectors */
    assert(fs_apps_lookup_exec("KEPTAPP", (char *)rbuf));
    assert(strcmp((const char *)rbuf, "\\APPS\\KEPTAPP\\KEPTAPP.SYS") == 0);
    assert(fs_read_raw_file("USERNOTE.TXT", rbuf, sizeof(rbuf) - 1U, &rbytes) == 0);
    rbuf[rbytes] = 0;
    assert(strcmp((const char *)rbuf, note) == 0);

    g_hdd_write_secs = 0;
    assert(fs_install_hdd(false, true, false, NULL, NULL));
    fs_last_repair_stats(&r_chk, &r_rep, &r_skp);
    assert(r_rep == 0U && g_hdd_write_secs == 0U);

    /* 8e) Floppy SETUP2.SYS reloc loader + Staged 2-reboot Update (setup_stage=3 -> unpack -> setup_stage=0) */
    {
        void *fbase = NULL, *fep = NULL;
        uint32_t ftot = 0U;
        assert(fs_load_sys_module_reloc_floppy(DEV_FLOPPY_A, "SETUP2", "SYS", TID_KERNEL, &fbase, &ftot, &fep));
        assert(fbase != NULL && fep != NULL && ftot >= 1024U);
        kfree(fbase);

        assert(fs_stage_update_from_floppy(DEV_FLOPPY_A, NULL, NULL));
        assert(fs_get_setup_stage() == SETUP_STAGE_UPDATE);
        uint8_t *upkg = NULL;
        uint32_t upsz = 0U;
        uint16_t upcnt = 0U;
        assert(fs_pkg_load_from_c(&upkg, &upsz, &upcnt) && upcnt == 17U);
        for (uint16_t pi = 0; pi < upcnt; pi++) {
            char fn[32];
            bool skp = false;
            assert(fs_pkg_extract_entry(upkg, upsz, pi, false, fn, &skp) && !skp);
        }
        kfree(upkg);
        assert(fs_delete_system_file("BF64ATLAS", "PKG"));
        fs_set_setup_stage(SETUP_STAGE_NONE);
        assert(fs_get_setup_stage() == SETUP_STAGE_NONE);
        assert(fs_apps_lookup_exec("KEPTAPP", (char *)rbuf));
        assert(fs_read_raw_file("USERNOTE.TXT", rbuf, sizeof(rbuf) - 1U, &rbytes) == 0);
    }

    /* === Test 9: Phase 8 FM.SYS & TASK.SYS APIs (list_dir, copy/move, APPS.DB ext, sched_snapshot) === */
    printf("[9] Testing Phase 8 FM.SYS & TASK.SYS APIs and ABI v2...\n");
    assert(SYS1_ABI_VER == 2U);
    assert(fs_try_exec_direct("FM") == true && strcmp(g_last_exec_sys, "FM.SYS") == 0);
    assert(fs_try_exec_direct("TASK LIST") == true && strcmp(g_last_exec_sys, "TASK.SYS") == 0);

    FmDirEntry ents[64];
    uint32_t ecnt = 0;
    uint16_t epar = 0;
    assert(fs_list_dir('C', 0, ents, 64, &ecnt, &epar) && ecnt >= 3U);

    assert(fs_copy_file("C:\\USERNOTE.TXT", "C:\\COPYNOTE.TXT") == BF64_OK);
    assert(fs_move_file("C:\\COPYNOTE.TXT", "C:\\MOVED.TXT") == BF64_OK);
    assert(fs_read_raw_file("C:\\COPYNOTE.TXT", rbuf, sizeof(rbuf), &rbytes) == BF64_ERR_NOT_FOUND);
    assert(fs_read_raw_file("C:\\MOVED.TXT", rbuf, sizeof(rbuf) - 1U, &rbytes) == BF64_OK);
    rbuf[rbytes] = 0;
    assert(strcmp((const char *)rbuf, note) == 0);

    char assoc_app[20];
    assert(fs_apps_find_by_ext("TXT", assoc_app) && strcmp(assoc_app, "EDIT") == 0);
    assert(fs_apps_find_by_ext("BF", assoc_app) && strcmp(assoc_app, "BF") == 0);
    AppDbEntry app_list[APPS_DB_MAX];
    assert(fs_apps_list_entries(app_list, APPS_DB_MAX) >= 9U);

    TaskSnap tsnap[MAX_TASKS];
    uint32_t ttot = 0;
    assert(sched_snapshot(tsnap, MAX_TASKS, &ttot) >= 1U);

    /* === Test 10: Phase 9.1 E820 BootInfo & krealloc() === */
    printf("[10] Testing Phase 9.1 E820 BootInfo & krealloc()...\n");
    assert(sizeof(BootInfo) == 32U);
    {
        KHeapStats h0, h1;
        kheap_stats(&h0);

        /* 10a) krealloc(NULL, n) == kalloc(n) */
        uint8_t *a = (uint8_t *)krealloc(NULL, 64U, 9U);
        assert(a != NULL);
        for (uint32_t i = 0; i < 64U; i++) a[i] = (uint8_t)(i ^ 0xA5U);
        assert(kheap_owner_bytes(9U) >= 64U);

        /* 10b) Shrink in-place keeps same pointer and data */
        uint8_t *a_shrunk = (uint8_t *)krealloc(a, 24U, 9U);
        assert(a_shrunk == a);
        for (uint32_t i = 0; i < 24U; i++) assert(a_shrunk[i] == (uint8_t)(i ^ 0xA5U));

        /* 10c) Grow in-place into adjacent freed tail */
        uint8_t *a_grown = (uint8_t *)krealloc(a_shrunk, 128U, 9U);
        assert(a_grown == a);
        for (uint32_t i = 0; i < 24U; i++) assert(a_grown[i] == (uint8_t)(i ^ 0xA5U));

        /* 10d) Pin a neighbor block so next grow must relocate & preserve owner_tid */
        uint8_t *pin = (uint8_t *)kalloc(64U, 10U);
        assert(pin != NULL);
        uint8_t *a_reloc = (uint8_t *)krealloc(a_grown, 512U, 9U);
        assert(a_reloc != NULL && a_reloc != a_grown);
        for (uint32_t i = 0; i < 24U; i++) assert(a_reloc[i] == (uint8_t)(i ^ 0xA5U));
        assert(kheap_owner_bytes(9U) >= 512U);

        /* 10e) OOM krealloc returns NULL and leaves original block & data intact */
        assert(krealloc(a_reloc, 0x7FFFFFF0U, 9U) == NULL);
        for (uint32_t i = 0; i < 24U; i++) assert(a_reloc[i] == (uint8_t)(i ^ 0xA5U));

        /* 10f) krealloc(ptr, 0) frees block; 0-byte leak verified */
        assert(krealloc(a_reloc, 0U, 9U) == NULL);
        assert(kheap_owner_bytes(9U) == 0U);
        kfree(pin);
        kheap_stats(&h1);
        assert(h1.used_bytes == h0.used_bytes && h1.used_blocks == h0.used_blocks);
    }

    printf("[11] Testing OS Watchdog (Unresponsive Task Detection & Reclaim)...\n");
    {
        sched_init();
        sched_start_multitasking();
        int os_tid = sched_spawn("OS.SYS", dummy_task, NULL, 0xFFU, 0U, 2U, PRIV_SYSTEM);
        assert(os_tid == (int)TID_OS);
        int h_tid = sched_spawn("HUNGAPP", dummy_task, NULL, 0U, 1U, 3U, PRIV_USER);
        assert(h_tid > (int)TID_OS);
        void *app_mem = kalloc(4096U, (uint16_t)h_tid);
        assert(app_mem != NULL && kheap_owner_bytes((uint16_t)h_tid) >= 4096U);

        /* Switch into HUNGAPP via sched_irq0_tick and simulate responsive heartbeat first */
        uint32_t esp = 0x12340000U;
        int hb_ctr = 0;
        for (int i = 0; i < 600; i++) {
            esp = sched_irq0_tick(esp);
            if (sched_current_tid() == (uint16_t)h_tid && ++hb_ctr >= 50) {
                sched_heartbeat();
                hb_ctr = 0;
            }
        }
        assert(sched_find_unresponsive_vt(0U) == 0U);

        /* Now burn >= SCHED_HANG_TICKS with zero heartbeat -> watchdog flags HUNGAPP */
        for (int i = 0; i < (int)SCHED_HANG_TICKS + 100; i++) {
            esp = sched_irq0_tick(esp);
        }
        /* Switch back to OS.SYS (TID_OS) so OS daemon runs sched_check_unresponsive() */
        while (sched_current_tid() != TID_OS) {
            esp = sched_irq0_tick(esp);
        }
        assert(sched_find_unresponsive_vt(0U) == (uint16_t)h_tid);
        assert(sched_check_unresponsive() == true);
        assert(sched_find_unresponsive_vt(0U) == 0U);
        assert(kheap_owner_bytes((uint16_t)h_tid) == 0U);
    }

    printf("[12] Testing BG_CACHE Background Worker (Dir Check, Deduplication & Flush)...\n");
    {
        uint32_t done0 = 0, q0 = 0, done1 = 0, q1 = 0;
        while (fs_bg_cache_step_once()) {}
        fs_bg_cache_stats(&done0, &q0);
        assert(q0 == 0U);
        fs_bg_prefetch_dir(0U, 0U);
        fs_bg_prefetch_dir(0U, 0U); /* duplicate should be coalesced */
        fs_bg_request_flush(0U);
        fs_bg_cache_stats(&done1, &q1);
        assert(q1 == 2U);
        assert(fs_bg_cache_step_once() == true);
        assert(fs_bg_cache_step_once() == true);
        assert(fs_bg_cache_step_once() == false);
        fs_bg_cache_stats(&done1, &q1);
        assert(q1 == 0U && done1 == done0 + 2U);

        /* Verify fs_bg_write_file writes cleanly (sync fallback when BG_CACHE not spawned in host test) */
        const char *bg_msg = "BG_ASYNC_OK";
        assert(fs_bg_write_file("C:\\BGWRITE.TXT", (const uint8_t *)bg_msg, 11U) == BF64_OK);
        uint8_t bg_rbuf[32];
        uint32_t bg_rlen = 0U;
        assert(fs_read_raw_file("C:\\BGWRITE.TXT", bg_rbuf, sizeof(bg_rbuf), &bg_rlen) == BF64_OK);
        assert(bg_rlen == 11U && memcmp(bg_rbuf, bg_msg, 11U) == 0);
    }

    printf("[13] Testing PIT 250 Hz + Stride (vruntime) Fair Scheduler (6:4:1)...\n");
    {
        assert(SCHED_HZ == 250U);
        assert(SCHED_STRIDE_SCALE == 1200U);
        sched_init();
        sched_start_multitasking();
        int t_sys = sched_spawn("SYS_HI",  dummy_task, NULL, 0U, 0U, 1U, PRIV_SYSTEM); /* weight 6 */
        int t_fg  = sched_spawn("FG_APP",  dummy_task, NULL, 0U, 1U, 1U, PRIV_USER);   /* weight 4 */
        int t_bg  = sched_spawn("BG_WORK", dummy_task, NULL, 0U, 2U, 1U, PRIV_USER);   /* weight 1 */
        assert(t_sys > 0 && t_fg > 0 && t_bg > 0);
        uint32_t esp = 0x20000000U;
        uint32_t sys_t = 0U, fg_t = 0U, bg_t = 0U;
        for (int i = 0; i < 220; i++) {
            esp = sched_irq0_tick(esp);
            uint16_t c = sched_current_tid();
            if (c == (uint16_t)t_sys) sys_t++;
            else if (c == (uint16_t)t_fg) fg_t++;
            else if (c == (uint16_t)t_bg) bg_t++;
        }
        /* Out of 220 ticks with 6:4:1 weights -> ~120 : 80 : 20 */
        assert(bg_t  >= 18U && bg_t  <= 22U);
        assert(fg_t  >= 76U && fg_t  <= 84U);
        assert(sys_t >= 116U && sys_t <= 124U);
    }

    printf("[14] Testing Idle Sleep/Wake (TASK_WAIT -> KERNEL.SYS Idle hlt -> Wake)...\n");
    {
        sched_init();
        sched_start_multitasking();
        int sleeper = sched_spawn("SLEEPER", dummy_task, NULL, 0U, 1U, 1U, PRIV_USER);
        assert(sleeper > 0);
        uint32_t esp = 0x30000000U;
        /* Switch into sleeper */
        esp = sched_irq0_tick(esp);
        assert(sched_current_tid() == (uint16_t)sleeper);

        /* Sleep for 5 ticks -> immediately transitions to TASK_WAIT; next tick runs TID_KERNEL */
        sched_sleep_ticks(5U);
        uint32_t kern_idle_ticks = 0U;
        for (int i = 0; i < 4; i++) {
            esp = sched_irq0_tick(esp);
            if (sched_current_tid() == TID_KERNEL) kern_idle_ticks++;
        }
        assert(kern_idle_ticks == 4U);

        /* On 5th tick, wake_tick expires -> SLEEPER wakes and gets scheduled */
        esp = sched_irq0_tick(esp);
        assert(sched_current_tid() == (uint16_t)sleeper);

        /* Indefinite sleep (0 ticks) -> wakes immediately on explicit sched_wake_tid */
        sched_sleep_ticks(0U);
        esp = sched_irq0_tick(esp);
        assert(sched_current_tid() == TID_KERNEL);
        sched_wake_tid((uint16_t)sleeper);
        esp = sched_irq0_tick(esp);
        assert(sched_current_tid() == (uint16_t)sleeper);

        /* 32-bit wraparound regression: g_ticks + ticks == 0 must not sleep forever */
        g_ticks = 0xFFFFFFFCU;
        sched_sleep_ticks(4U);
        for (int i = 0; i < 6; i++) esp = sched_irq0_tick(esp);
        assert(sched_current_tid() == (uint16_t)sleeper);
        g_ticks = 100U;
    }

    printf("[15] Testing Phase 10.4 PS/2 Mouse Driver (3-byte & 4-byte IntelliMouse)...\n");
    {
        MouseState ms;
        /* 3-byte standard packet mode */
        mouse_host_configure(true, false);
        assert(mouse_is_present() == true);
        mouse_set_bounds(640, 480);
        mouse_poll(&ms);
        assert(ms.x == 320 && ms.y == 240 && ms.present == 1U);

        /* Resync test: byte without bit 3 (0x08) must be ignored */
        mouse_feed_byte(0x00U);
        /* Valid 3-byte packet: Left button + dx=+15, dy=+10 (screen dy = -10) */
        mouse_feed_byte(0x09U); /* bit3 | MOUSE_BTN_LEFT */
        mouse_feed_byte(15U);
        mouse_feed_byte(10U);
        mouse_poll(&ms);
        assert(ms.x == 335 && ms.y == 230);
        assert(ms.dx == 15 && ms.dy == -10 && ms.dz == 0);
        assert((ms.buttons & MOUSE_BTN_LEFT) != 0U);
        assert((ms.pressed & MOUSE_BTN_LEFT) != 0U);

        /* Holding left button on next packet must NOT re-trigger edge pressed */
        mouse_feed_byte(0x09U);
        mouse_feed_byte(0U);
        mouse_feed_byte(0U);
        mouse_poll(&ms);
        assert((ms.buttons & MOUSE_BTN_LEFT) != 0U);
        assert(ms.pressed == 0U);

        /* 4-byte IntelliMouse wheel mode: negative dx (-20), scroll down (+1 raw -> dz = -1), right click */
        mouse_host_configure(true, true);
        mouse_set_bounds(640, 480);
        mouse_poll(&ms);
        mouse_feed_byte(0x1AU); /* bit3 | x_sign(0x10) | MOUSE_BTN_RIGHT(0x02) */
        mouse_feed_byte((uint8_t)(-20));
        mouse_feed_byte(0U);
        mouse_feed_byte(0x01U); /* wheel down -> dz = -1 */
        mouse_poll(&ms);
        assert(ms.x == 300 && ms.y == 240 && ms.dx == -20 && ms.dz == -1);
        assert((ms.pressed & MOUSE_BTN_RIGHT) != 0U);

        /* Bounds clamping */
        mouse_set_bounds(100, 80);
        mouse_poll(&ms);
        assert(ms.x == 99 && ms.y == 79);
    }

    printf("[16] Testing Generic A-Z & AR:-ZR: RAMDISK (A A -> AR:, Z Z -> ZR:, A R -> R:, progress, unmount)...\n");
    {
        /* Format A: as BFFS */
        uint16_t flp_slots = 0;
        assert(fs_format_drive(DEV_FLOPPY_A, 0, FLP_SECS, false, &flp_slots, NULL, NULL));

        /* Mounting onto busy C: must fail (-6) */
        assert(fs_ramdisk_mount('A', 'C', NULL, NULL, NULL) == -6);

        /* RAMDISK A A -> mounts A: onto AR: with progress callback */
        uint32_t kb = 0;
        uint8_t fst = FS_NONE;
        s_rd_prog_calls = 0;
        assert(fs_ramdisk_mount('A', 'A', test_rd_prog_cb, &kb, &fst) == 0);
        assert(kb == (FLP_SECS >> 1) && fst == FS_BFFS);
        assert(s_rd_prog_calls > 10U && s_rd_prog_last_cur == FLP_SECS && s_rd_prog_last_tot == FLP_SECS);

        /* Second RAMDISK A A onto already-mounted AR: must fail (-6) */
        assert(fs_ramdisk_mount('A', 'A', NULL, NULL, NULL) == -6);

        uint8_t ar_dev = 0;
        assert(fs_letter_to_dev_id(DRV_RAM_CODE('A'), &ar_dev) && ar_dev == DEV_RAM_BASE);
        DriveInfo di_ar;
        assert(fs_probe_drive(ar_dev, &di_ar));
        assert(di_ar.present && di_ar.formatted && di_ar.fs_type == FS_BFFS);
        assert(di_ar.letter == DRV_RAM_CODE('A') && di_ar.is_ramdisk && !di_ar.is_floppy);

        /* Switch to AR: and write a file; verify A: does NOT have it */
        cmd_cd_path("AR:");
        assert(vga_get_vc(sched_current_vt())->cur_drive == DRV_RAM_CODE('A'));
        const char *msg = "hello ramdisk";
        assert(fs_write_raw_file("AR:\\RAMTEST.TXT", (const uint8_t *)msg, 13U) == BF64_OK);

        uint8_t rbuf[32];
        uint32_t rlen = 0;
        assert(fs_read_raw_file("AR:\\RAMTEST.TXT", rbuf, sizeof(rbuf), &rlen) == BF64_OK);
        assert(rlen == 13U && memcmp(rbuf, msg, 13U) == 0);
        assert(fs_read_raw_file("A:\\RAMTEST.TXT", rbuf, sizeof(rbuf), &rlen) != BF64_OK);

        /* Mount A: -> Z:, then RAMDISK Z Z -> mounts Z: onto ZR: */
        assert(fs_ramdisk_mount('A', 'Z', NULL, NULL, NULL) == 0);
        assert(fs_ramdisk_mount('Z', 'Z', NULL, NULL, NULL) == 0);
        uint8_t zr_dev = 0;
        assert(fs_letter_to_dev_id(DRV_RAM_CODE('Z'), &zr_dev) && zr_dev == (DEV_RAM_BASE + 25U));
        DriveInfo di_zr;
        assert(fs_probe_drive(zr_dev, &di_zr) && di_zr.letter == DRV_RAM_CODE('Z') && di_zr.is_ramdisk);
        cmd_cd_path("ZR:");
        assert(vga_get_vc(sched_current_vt())->cur_drive == DRV_RAM_CODE('Z'));

        /* Unmount ZR:, Z:, AR: -> frees memory, drives disappear, active VT returns to C:\ */
        uint32_t freed_kb = 0;
        assert(fs_ramdisk_unmount(DRV_RAM_CODE('Z'), &freed_kb) && freed_kb == (FLP_SECS >> 1));
        assert(vga_get_vc(sched_current_vt())->cur_drive == 'C');
        assert(!fs_probe_drive(zr_dev, &di_zr));
        assert(fs_ramdisk_unmount('Z', NULL));
        assert(fs_ramdisk_unmount(DRV_RAM_CODE('A'), NULL));
        assert(!fs_probe_drive(ar_dev, &di_ar));
    }

    printf("ALL STEP 5, STEP 6, MULTI-VT, PHASE 4-10.4, WATCHDOG, BG_CACHE, STRIDE, IDLE, MOUSE & RAMDISK TESTS PASSED!\n");
    return 0;
}
