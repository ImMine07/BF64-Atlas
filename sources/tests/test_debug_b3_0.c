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

/* Simulated Disks: C: (drv 0, 16 MB), D: (drv 1, 8 MB), Floppy A: (1.44 MB) */
#define HDD0_SECS 32768U
#define HDD1_SECS 16384U
#define FLP_SECS  2880U
static uint8_t g_hdd0[HDD0_SECS * 512U];
static uint8_t g_hdd1[HDD1_SECS * 512U];
static uint8_t g_flp[FLP_SECS * 512U];
static uint8_t g_ext_heap[4 * 1024 * 1024];
static int     g_host_mig_fallback_calls = 0;

uint8_t *host_mig_stage_buf(uint32_t *out_cap) {
    g_host_mig_fallback_calls++;
    *out_cap = 0;
    return NULL;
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

static char   g_shell_out[8192];
static size_t g_shell_out_len = 0;
static void reset_out(void) { g_shell_out[0] = 0; g_shell_out_len = 0; }

static VConsole g_vcs[VC_COUNT];
static uint8_t  g_active_vt = 0;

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
uint16_t kbd_getkey(void) { return 'N'; }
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
    if (drv == 0) { *out = HDD0_SECS; return true; }
    if (drv == 1) { *out = HDD1_SECS; return true; }
    return false;
}
bool ata_read_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, void *buf) {
    if (drv == 0 && lba + cnt <= HDD0_SECS) { memcpy(buf, g_hdd0 + lba * 512U, cnt * 512U); return true; }
    if (drv == 1 && lba + cnt <= HDD1_SECS) { memcpy(buf, g_hdd1 + lba * 512U, cnt * 512U); return true; }
    return false;
}
bool ata_write_sectors(uint8_t drv, uint32_t lba, uint8_t cnt, const void *buf) {
    if (drv == 0 && lba + cnt <= HDD0_SECS) { memcpy(g_hdd0 + lba * 512U, buf, cnt * 512U); return true; }
    if (drv == 1 && lba + cnt <= HDD1_SECS) { memcpy(g_hdd1 + lba * 512U, buf, cnt * 512U); return true; }
    return false;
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

void exec_bf(const char *src) { (void)src; }
void bf_exec_file_via_sys(const DriveInfo *di, const char *base, const uint8_t *raw, uint32_t raw_sz) {
    (void)di; (void)base; (void)raw; (void)raw_sz;
}
void bf_exec_file_direct(const DriveInfo *di, const char *base, const uint8_t *raw, uint32_t raw_sz) {
    (void)di; (void)base; (void)raw; (void)raw_sz;
}
void bf_launch_shell(void) {}
void edit_launch(const char *p) { (void)p; }
bool sys_try_exec_sys_module(const char *base, const char *ext, const char *args) {
    (void)base; (void)ext; (void)args; return false;
}
bool sys_exec_sys_file(uint8_t dev_id, uint16_t parent_id,
                       const char *base, const char *ext, const char *args) {
    (void)dev_id; (void)parent_id; (void)base; (void)ext; (void)args; return false;
}
bool app_launch_bf64app_buf(const uint8_t *buf, uint32_t buf_bytes) {
    (void)buf; (void)buf_bytes; return false;
}

void *isr_stub_table[32] = {0};
void isr_spurious_stub(void) {}
void irq0_stub(void) {}
void irq_yield_stub(void) {}

static void dummy_task(void *arg) { (void)arg; }

static ExcFrame s_fake_f;
static void trigger_fake_exc(void *a) {
    (void)a;
    void *p = kalloc(4096U, TID_USER_APP);
    assert(p != NULL);
    idt_exception_handler(&s_fake_f);
}

static void load_floppy_img(void) {
    FILE *f = fopen("images/bf64_pm32.img", "rb");
    assert(f != NULL);
    size_t n = fread(g_flp, 1, sizeof(g_flp), f);
    fclose(f);
    assert(n == sizeof(g_flp));
}

/* Build a legacy BF64FS v2 2-partition disk on g_hdd0 with sample files */
static void build_legacy_bf64fs_disk(void) {
    memset(g_hdd0, 0, sizeof(g_hdd0));
    /* MBR with P1 (0xDA, LBA 1..128) and P2 (0xBF, LBA 129..End) */
    g_hdd0[0x1BE + 0] = 0x80;
    g_hdd0[0x1BE + 4] = 0xDA;
    pak_wr32(g_hdd0 + 0x1BE + 8,  1U);
    pak_wr32(g_hdd0 + 0x1BE + 12, P1_SECTORS);
    g_hdd0[0x1CE + 4] = 0xBF;
    pak_wr32(g_hdd0 + 0x1CE + 8,  P2_DEFAULT_LBA);
    pak_wr32(g_hdd0 + 0x1CE + 12, HDD0_SECS - P2_DEFAULT_LBA);
    pak_wr16(g_hdd0 + 0x1FE, 0xAA55);

    /* Put dummy recognizable stage2 + kernel bytes in P1 */
    memset(g_hdd0 + 512, 0x5A, P1_SECTORS * 512U);

    /* Legacy BF64FS v2 superblock at LBA 129 */
    uint32_t vol_secs = HDD0_SECS - P2_DEFAULT_LBA;
    uint16_t slots = 0, dsecs = 0;
    fs_calc_geom(vol_secs, &slots, &dsecs);
    uint8_t *sb = g_hdd0 + P2_DEFAULT_LBA * 512U;
    sb[0] = 'B'; sb[1] = 'F'; sb[2] = '6'; sb[3] = '4'; sb[4] = 2;
    sb[5] = 1; /* vm_opt_mode = 1 */
    sb[6] = 1; /* shell_mode = 1 */
    uint32_t data_lba = P2_DEFAULT_LBA + 1U + dsecs;
    pak_wr32(sb + 12, data_lba);
    pak_wr16(sb + 16, slots);

    /* Write 2 legacy files into slots 1 and 2 */
    uint8_t *dir = g_hdd0 + (P2_DEFAULT_LBA + 1U) * 512U;
    const char *f1 = "++++++++++[>+++++++<-]>.";
    dir[0] = 1;
    memcpy(dir + 1, "HELLO.BF", 8);
    pak_wr16(dir + 14, (uint16_t)strlen(f1));
    memcpy(g_hdd0 + data_lba * 512U, f1, strlen(f1));

    /* Second file: 10 KB pattern to also test bounded fs_load_prog_buf */
    dir[16 + 0] = 1;
    memcpy(dir + 16 + 1, "BIG10K.BF", 9);
    pak_wr16(dir + 16 + 14, 10240U);
    memset(g_hdd0 + (data_lba + 32U) * 512U, 'X', 10240U);
}

int main(void) {
    load_floppy_img();
    g_boot_info.boot_drive     = 0x00;
    g_boot_info.pad0           = 1;
    g_boot_info.kernel_sectors = pak_rd16(g_flp + 11);
    g_boot_info.atls_lba       = pak_rd16(g_flp + 13);
    g_boot_info.conv_ram_kb    = 640;
    g_boot_info.ext_ram_kb     = 15360;

    kheap_init(g_ext_heap, (uint32_t)sizeof(g_ext_heap), true);
    (void)pak_dir_buf();
    idt_init();
    sched_init();
    vga_vc_init();

    /* === TEST 1: Legacy BF64FS bounded fs_load_prog_buf (BUG #13) === */
    printf("[1] Testing BUG #13: fs_load_prog_buf legacy BF64FS buffer overflow guard...\n");
    build_legacy_bf64fs_disk();
    {
        struct { uint8_t buf[256]; uint32_t canary; } guarded;
        memset(guarded.buf, 0, sizeof(guarded.buf));
        guarded.canary = 0xDEADBEEFU;
        assert(fs_load_prog_buf("C:BIG10K.BF", guarded.buf, sizeof(guarded.buf)) == true);
        assert(guarded.canary == 0xDEADBEEFU); /* Zero overflow! */
        assert(guarded.buf[0] == 'X' && guarded.buf[254] == 'X' && guarded.buf[255] == 0);
    }

    /* === TEST 2: BF64FS -> BFFS migration uses kheap dynamically, zero leak, zero clobber (BUG #1, #8) === */
    printf("[2] Testing BUG #1 & #8: Dynamic kheap migration & staging (no 0x200000 clobber, 0 leak)...\n");
    {
        uint8_t *sentinel = (uint8_t *)kalloc(65536U, TID_KERNEL);
        assert(sentinel != NULL);
        memset(sentinel, 0xA7, 65536U);

        KHeapStats before, after;
        kheap_stats(&before);
        g_host_mig_fallback_calls = 0;

        uint16_t mig_cnt = 0;
        assert(fs_migrate_bf64fs_to_bffs(0, true, &mig_cnt, NULL, NULL) == true);
        assert(mig_cnt == 2);
        assert(g_host_mig_fallback_calls == 0); /* Allocated from kheap, never fallback! */

        /* Sentinel must be completely untouched */
        for (size_t i = 0; i < 65536U; i++) assert(sentinel[i] == 0xA7);
        kheap_stats(&after);
        assert(after.used_bytes == before.used_bytes); /* Zero heap leak! */
        kfree(sentinel);

        /* Verify migrated files & installed Atlas \SYSTEM + \TOOL modules */
        DriveInfo di;
        assert(fs_probe_drive(0, &di) && di.formatted && di.fs_type == FS_BFFS && di.unified_sys);
        uint8_t rbuf[12000];
        uint32_t rlen = 0;
        assert(fs_read_raw_file("C:HELLO.BF", rbuf, sizeof(rbuf), &rlen) == 0);
        assert(rlen == strlen("++++++++++[>+++++++<-]>."));
        assert(memcmp(rbuf, "++++++++++[>+++++++<-]>.", rlen) == 0);
        assert(fs_read_raw_file("C:BIG10K.BF", rbuf, sizeof(rbuf), &rlen) == 0);
        assert(rlen == 10240U && rbuf[0] == 'X' && rbuf[10239] == 'X');
    }

    /* === TEST 3: BUG #2 - BG <FILE.BF> heap ownership & zero leak on KILL === */
    printf("[3] Testing BUG #2: BG <FILE.BF> ownership transfer & 0-byte leak on KILL...\n");
    {
        KHeapStats h0, h1, h2;
        kheap_stats(&h0);
        reset_out();
        assert(fs_bg_launch_bf("C:HELLO.BF") == true);
        assert(strstr(g_shell_out, "started background task TID=") != NULL);
        kheap_stats(&h1);
        assert(h1.used_bytes > h0.used_bytes + 16384U); /* Stack + BgBfJob allocated */

        /* Extract spawned TID from output ("started background task TID=<tid> ...") */
        const char *p = strstr(g_shell_out, "TID=");
        assert(p != NULL);
        uint16_t bg_tid = (uint16_t)atoi(p + 4);
        assert(bg_tid >= 1U);
        assert(kheap_owner_bytes(bg_tid) >= PROG_RAM_SIZE); /* BgBfJob owned by bg_tid! */
        assert(sched_tid_alive(bg_tid) == true);

        /* Kill background task before it runs -> BOTH stack AND 16.5 KB BgBfJob must be reclaimed! */
        assert(sched_kill(bg_tid) == 0);
        assert(sched_tid_alive(bg_tid) == false);
        kheap_stats(&h2);
        assert(h2.used_bytes == h0.used_bytes); /* ZERO LEAK! */
    }

    /* === TEST 4: BUG #3 & #4 - Shifted software-INT ExcFrame normalization & exc_last_fault === */
    printf("[4] Testing BUG #3 & #4: Shifted INT $0x0C ExcFrame normalization & exc_last_fault()...\n");
    {
        memset(&s_fake_f, 0, sizeof(s_fake_f));
        /* Simulate software `int $0x0C` (no CPU error code pushed, ISR_ERR popped EIP into err_code) */
        s_fake_f.vector   = 0x0CU;       /* #SS */
        s_fake_f.err_code = 0x00068123U; /* Actual faulting EIP */
        s_fake_f.eip      = 0x00000008U; /* CS selector */
        s_fake_f.cs       = 0x00000202U; /* EFLAGS */
        s_fake_f.eflags   = 0xCAFEBABEU;

        reset_out();
        bool ok = exc_run_isolated(TID_USER_APP, "BF64 Panic", trigger_fake_exc, NULL);
        assert(ok == false);
        assert(kheap_owner_bytes(TID_USER_APP) == 0); /* 4 KB reclaimed */

        const char *fmsg = exc_last_fault(sched_current_vt());
        assert(fmsg != NULL);
        assert(strstr(fmsg, "#SS, vec 0x0C") != NULL);
        assert(strstr(fmsg, "EIP=0x00068123") != NULL); /* Normalized EIP, NOT 0x00000008! */
        assert(strstr(fmsg, "[FREED 4 KB]") != NULL);
    }

    /* === TEST 5: BUG #6 - fs_bfc_load rejects truncated/mismatched op_count === */
    printf("[5] Testing BUG #6: fs_bfc_load exact IR size validation...\n");
    {
        DriveInfo di;
        assert(fs_probe_drive(0, &di) && di.fs_type == FS_BFFS);
        BfcHeader hdr = { BFC_MAGIC, BFC_VERSION, 10U, 0x12345678U, 4U };
        uint32_t ir_ok[4] = { 1, 2, 3, 0 };
        assert(fs_bfc_save(&di, "TESTCACHE", &hdr, ir_ok, sizeof(ir_ok)) == true);

        BfcHeader rhdr;
        uint32_t rir[8];
        assert(fs_bfc_load(&di, "TESTCACHE", &rhdr, rir, sizeof(rir)) == true);
        assert(rhdr.op_count == 4U);

        /* Write corrupt BFC claiming 100 ops while only 16 bytes of IR exist */
        hdr.op_count = 100U;
        assert(fs_bfc_save(&di, "BADBFC", &hdr, ir_ok, sizeof(ir_ok)) == true);
        assert(fs_bfc_load(&di, "BADBFC", &rhdr, rir, sizeof(rir)) == false);
    }

    /* === TEST 6: BUG #11 & #12 - Directory cycle guard, VT path refresh, format VT reset, defrag === */
    printf("[6] Testing BUG #11 & #12: Dir cycle guard, VT path refresh, format reset & defrag...\n");
    {
        /* Format D: and test dir cycle + VT reset */
        assert(fs_format_drive(1, 0, HDD1_SECS, false, NULL, NULL, NULL) == true);
        cmd_cd_path("D:");
        assert(g_cur_drive == 'D' && g_cur_dir_id == 0);

        cmd_mkdir("ALPHA");
        cmd_mkdir("ALPHA\\BETA");
        cmd_cd_path("ALPHA");
        assert(strcmp(g_cur_dir_path, "\\ALPHA") == 0);

        /* Attempt cycle: RENAME D:\ALPHA D:\ALPHA\BETA\ALPHA */
        reset_out();
        cmd_rename_file("D:\\ALPHA D:\\ALPHA\\BETA\\ALPHA");
        assert(strstr(g_shell_out, "directory cycle") != NULL);

        /* Valid rename while inside directory -> cur_dir_path must refresh! */
        reset_out();
        cmd_rename_file("D:\\ALPHA D:\\GAMMA");
        assert(strstr(g_shell_out, "renamed ") != NULL);
        assert(strcmp(g_cur_dir_path, "\\GAMMA") == 0);

        /* Reformat D: while inside D:\GAMMA -> must reset back to D:\ (cur_dir_id == 0)! */
        assert(fs_format_drive(1, 0, HDD1_SECS, false, NULL, NULL, NULL) == true);
        assert(g_cur_dir_id == 0 && strcmp(g_cur_dir_path, "\\") == 0);

        /* Fragment & defrag D: */
        uint8_t blkA[5000], blkB[5000], blkC[9000];
        memset(blkA, 'A', sizeof(blkA));
        memset(blkB, 'B', sizeof(blkB));
        memset(blkC, 'C', sizeof(blkC));
        assert(fs_write_raw_file("D:FA.DAT", blkA, sizeof(blkA)) == 0);
        assert(fs_write_raw_file("D:FB.DAT", blkB, sizeof(blkB)) == 0);
        cmd_del_file("D:FA.DAT");
        assert(fs_write_raw_file("D:FC.DAT", blkC, sizeof(blkC)) == 0);

        uint16_t mv = 0, cln = 0;
        assert(fs_defrag_drive(1, 0, &mv, &cln, NULL) == true);
        uint8_t chk[9000];
        uint32_t rlen = 0;
        assert(fs_read_raw_file("D:FB.DAT", chk, sizeof(chk), &rlen) == 0 && rlen == sizeof(blkB) && chk[4999] == 'B');
        assert(fs_read_raw_file("D:FC.DAT", chk, sizeof(chk), &rlen) == 0 && rlen == sizeof(blkC) && chk[8999] == 'C');
    }

    /* === TEST 7: BUG #14 - Exclusive alias_owner reaping vs shared TID_BF_SYS preservation & cmd_kill overflow === */
    printf("[7] Testing BUG #14: Exclusive alias_owner reap, shared TID_BF_SYS keep & KILL overflow...\n");
    {
        /* Exclusive TID_USER_APP block MUST be reclaimed when killed */
        int app_t = sched_spawn("BF64 Panic", dummy_task, NULL, 0, 1, 3, PRIV_USER);
        assert(app_t > 0);
        sched_set_task_mem((uint16_t)app_t, 8192U, TID_USER_APP);
        void *app_mem = kalloc(32768U, TID_USER_APP);
        assert(app_mem != NULL && kheap_owner_bytes(TID_USER_APP) == 32768U);
        assert(sched_kill((uint16_t)app_t) == 0);
        assert(kheap_owner_bytes(TID_USER_APP) == 0); /* Reclaimed on KILL! */

        /* Shared TID_BF_SYS prog_ram MUST NOT be freed when a BF task exits/is killed */
        void *bf_pram = kalloc(16384U, TID_BF_SYS);
        assert(bf_pram != NULL);
        int bf_t = sched_spawn("BF.SYS", dummy_task, NULL, 0, 1, 3, PRIV_USER);
        assert(bf_t > 0);
        sched_set_task_mem((uint16_t)bf_t, 0U, TID_BF_SYS);
        assert(sched_kill((uint16_t)bf_t) == 0);
        assert(kheap_owner_bytes(TID_BF_SYS) == 16384U); /* Preserved! */
        kfree(bf_pram);

        /* cmd_kill overflow ("4294967296" wraps to 0 in naive uint32) must print invalid syntax */
        reset_out();
        cmd_kill("4294967296");
        assert(strstr(g_shell_out, "invalid syntax") != NULL);
    }

    /* === TEST 8: Verify g_preempt_lock balance === */
    assert(g_preempt_lock == 0);

    printf("ALL 8 DEBUG REGRESSION SUITES PASSED! (g_preempt_lock=0)\n");
    return 0;
}
