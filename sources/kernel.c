#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - Layer 1: 32-bit Protected Mode Kernel (C:\SYSTEM\BF64.SYS)
 *   - Hardware Init, POST, ACPI/APM Power Control, SYS1/ATLS Module Loader
 *   - Loads SETUP.SYS (floppy ATLS) or OS.SYS (C:\SYSTEM\OS.SYS) @ 0x0003C000
 *   - Bridges Layer 3 modules: C:\TOOL\BF.SYS & C:\TOOL\EDIT.SYS
 * ========================================================================= */

const Bf64VerStamp g_bf64_ver_stamp __attribute__((section(".rodata.bf64_ver"), used)) = {
    BF64_VER_MAGIC,
    BF64_VER_MAJOR,
    BF64_VER_MINOR,
    BF64_BUILD_YEAR,
    BF64_BUILD_SEQ,
    0
};

BootInfo g_boot_info;
uint8_t  g_vm_opt_mode      = 0;      /* 0 = Classic (default), 1 = Optimize (+ .BFC cache) */
uint8_t  g_basic_opt_mode   = 0;      /* 0 = Classic (live), 1 = Optimize (+ .BSC cache) */
uint8_t  g_vga12_full_copy  = 1;      /* 1 = Full Frame Copy (default), 0 = Dirty Blit (fast) */
uint8_t  g_shell_mode       = 0;      /* 0 = Classic Blue (default), 1 = Extended B/W */
uint8_t  g_shell_attr       = 0;      /* 0 = use g_shell_mode default, else custom (bg<<4)|fg */
char     g_cur_drive        = 0;      /* Current working drive (set to 'C' in kernel_main) */
uint16_t g_cur_dir_id       = 0;      /* Current BFFS directory ID (0 = root \) */
char     g_cur_dir_path[64];          /* Current directory path string (e.g. "\", "\TOOL") */

/* --- System Power & Reset Control --- */

void sys_reboot(void) {
    __asm__ volatile("cli");
    for (uint32_t i = 0; i < 100000U; i++) {
        if (!(inb(0x64) & 0x02)) break;
    }
    outb(0x64, 0xFE);
    uint8_t null_idt[6] = {0, 0, 0, 0, 0, 0};
    __asm__ volatile("lidt (%0); int $3" : : "r"(null_idt));
    for (;;) __asm__ volatile("hlt");
}

static void invoke_rm16_tramp(uint32_t mode, uint8_t bios_dl) {
    pic_restore_bios();
    vga_set_boot_direct(true);
    k_memcpy((void *)RM16_TRAMP_ADDR, g_rm16_tramp, g_rm16_tramp_size);
    typedef void (*rm16_fn_t)(uint32_t, uint32_t);
    rm16_fn_t fn = (rm16_fn_t)RM16_TRAMP_ADDR;
    fn(mode, (uint32_t)bios_dl);
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("hlt");
}

void sys_chainload_rm16(uint8_t bios_dl) {
    fs_set_shutdown_state(SHUTDOWN_CLEAN);
    invoke_rm16_tramp(0, bios_dl);
}

void sys_vga_bios_mode(uint8_t mode) {
    sched_lock();
    uint32_t fl;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(fl) :: "memory");
    uint8_t imr1 = inb(0x21);
    uint8_t imr2 = inb(0xA1);
    outb(0x21, 0xFF); io_wait();
    outb(0xA1, 0xFF); io_wait();
    k_memcpy((void *)RM16_TRAMP_ADDR, g_rm16_tramp, g_rm16_tramp_size);
    typedef void (*rm16_fn_t)(uint32_t, uint32_t);
    rm16_fn_t fn = (rm16_fn_t)RM16_TRAMP_ADDR;
    fn(2U, (uint32_t)mode);
    outb(0x21, imr1); io_wait();
    outb(0xA1, imr2); io_wait();
    __asm__ volatile("pushl %0; popfl" :: "r"(fl) : "memory", "cc");
    sched_unlock();
}

static bool acpi_checksum(const uint8_t *p, uint32_t len) {
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++) sum = (uint8_t)(sum + p[i]);
    return sum == 0;
}

static const uint8_t *acpi_find_rsdp_range(uint32_t start, uint32_t end) {
    for (uint32_t addr = start; addr + 20U <= end; addr += 16U) {
        const uint8_t *p = (const uint8_t *)addr;
        if (k_memcmp(p, "RSD PTR ", 8) == 0 && acpi_checksum(p, 20)) return p;
    }
    return NULL;
}

static void acpi_s5_poweroff(void) {
    volatile uintptr_t ebda_bda = 0x0000040EU;
    uint32_t ebda = (uint32_t)(*(const volatile uint16_t *)ebda_bda) << 4;
    const uint8_t *rsdp = NULL;
    if (ebda >= 0x80000U && ebda < 0xA0000U) {
        rsdp = acpi_find_rsdp_range(ebda, ebda + 1024U);
    }
    if (!rsdp) rsdp = acpi_find_rsdp_range(0x000E0000U, 0x00100000U);
    if (!rsdp) return;

    uint32_t rsdt_addr = pak_rd32(rsdp + 16);
    if (rsdt_addr == 0 || rsdt_addr >= 0xFFFF0000U) return;
    const uint8_t *rsdt = (const uint8_t *)rsdt_addr;
    if (k_memcmp(rsdt, "RSDT", 4) != 0) return;
    uint32_t rsdt_len = pak_rd32(rsdt + 4);
    if (rsdt_len < 36 || !acpi_checksum(rsdt, rsdt_len)) return;

    const uint8_t *fadt = NULL;
    uint32_t entries = (rsdt_len - 36U) >> 2;
    for (uint32_t i = 0; i < entries; i++) {
        uint32_t eaddr = pak_rd32(rsdt + 36U + i * 4U);
        if (eaddr == 0 || eaddr >= 0xFFFF0000U) continue;
        const uint8_t *tbl = (const uint8_t *)eaddr;
        if (k_memcmp(tbl, "FACP", 4) == 0) {
            uint32_t flen = pak_rd32(tbl + 4);
            if (flen >= 72 && acpi_checksum(tbl, flen)) { fadt = tbl; break; }
        }
    }
    if (!fadt) return;

    uint32_t dsdt_addr = pak_rd32(fadt + 40);
    uint32_t smi_cmd   = pak_rd32(fadt + 48);
    uint8_t  acpi_en   = fadt[52];
    uint32_t pm1a_cnt  = pak_rd32(fadt + 64);
    uint32_t pm1b_cnt  = pak_rd32(fadt + 68);
    if (pm1a_cnt == 0 || dsdt_addr == 0 || dsdt_addr >= 0xFFFF0000U) return;

    const uint8_t *dsdt = (const uint8_t *)dsdt_addr;
    if (k_memcmp(dsdt, "DSDT", 4) != 0) return;
    uint32_t dlen = pak_rd32(dsdt + 4);
    if (dlen < 44 || dlen > 0x00400000U) return;

    uint16_t slp_typa = 0, slp_typb = 0;
    bool found_s5 = false;
    for (uint32_t i = 36; i + 8 < dlen; i++) {
        if (k_memcmp(dsdt + i, "_S5_", 4) != 0) continue;
        uint8_t prev = dsdt[i - 1];
        if (prev != 0x08 && prev != 0x5C && prev != 0x5E) continue;
        const uint8_t *p = dsdt + i + 4;
        if (*p != 0x12) continue;
        p++;
        p += 1 + ((*p >> 6) & 3);
        p++;
        if (p + 4 > dsdt + dlen) continue;
        if (*p == 0x0A) p++;
        slp_typa = (uint16_t)(*p++) << 10;
        if (*p == 0x0A) p++;
        slp_typb = (uint16_t)(*p) << 10;
        found_s5 = true;
        break;
    }
    if (!found_s5) return;

    if ((inw((uint16_t)pm1a_cnt) & 1U) == 0 && smi_cmd != 0 && acpi_en != 0) {
        outb((uint16_t)smi_cmd, acpi_en);
        for (int t = 0; t < 100; t++) {
            if (inw((uint16_t)pm1a_cnt) & 1U) break;
            k_delay_ms(5);
        }
    }

    outw((uint16_t)pm1a_cnt, (uint16_t)(slp_typa | (1U << 13)));
    if (pm1b_cnt != 0) {
        outw((uint16_t)pm1b_cnt, (uint16_t)(slp_typb | (1U << 13)));
    }
    k_delay_ms(100);
}

void sys_shutdown(void) {
    acpi_s5_poweroff();
    outw(0x0604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    invoke_rm16_tramp(1, 0);
}

/* --- Layer 3: C:\TOOL\BF.SYS & C:\TOOL\EDIT.SYS Loaders --- */

static char cur_drive_get(void) {
    if (sched_is_active()) {
        VConsole *vc = vga_cur_vc();
        if (vc) return vc->cur_drive;
    }
    return g_cur_drive;
}

static const char *cur_dir_path_get(void) {
    if (sched_is_active()) {
        VConsole *vc = vga_cur_vc();
        if (vc) return vc->cur_dir_path;
    }
    return g_cur_dir_path;
}

static uint32_t get_ticks_fn(void) {
    return g_ticks;
}

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);
    io_wait();
    return inb(0x71);
}

static uint8_t bcd_to_bin(uint8_t v) {
    return (uint8_t)((v & 0x0FU) + ((v >> 4) * 10U));
}

void rtc_read(RtcTime *out) {
    if (!out) return;
    uint8_t sec, min, hour, day, mon, yr, cent, regb;
    uint8_t sec2, min2, hour2, day2, mon2, yr2;

    for (int tries = 0; tries < 8; tries++) {
        for (uint32_t w = 0; w < 100000U; w++) {
            if ((cmos_read(0x0AU) & 0x80U) == 0U) break;
        }
        sec  = cmos_read(0x00U);
        min  = cmos_read(0x02U);
        hour = cmos_read(0x04U);
        day  = cmos_read(0x07U);
        mon  = cmos_read(0x08U);
        yr   = cmos_read(0x09U);
        cent = cmos_read(0x32U);
        regb = cmos_read(0x0BU);

        for (uint32_t w = 0; w < 100000U; w++) {
            if ((cmos_read(0x0AU) & 0x80U) == 0U) break;
        }
        sec2  = cmos_read(0x00U);
        min2  = cmos_read(0x02U);
        hour2 = cmos_read(0x04U);
        day2  = cmos_read(0x07U);
        mon2  = cmos_read(0x08U);
        yr2   = cmos_read(0x09U);
        if (sec == sec2 && min == min2 && hour == hour2 &&
            day == day2 && mon == mon2 && yr == yr2) {
            break;
        }
    }

    bool pm = ((hour & 0x80U) != 0U);
    hour &= 0x7FU;

    if ((regb & 0x04U) == 0U) {
        sec  = bcd_to_bin(sec);
        min  = bcd_to_bin(min);
        hour = bcd_to_bin(hour);
        day  = bcd_to_bin(day);
        mon  = bcd_to_bin(mon);
        yr   = bcd_to_bin(yr);
        cent = bcd_to_bin(cent);
    }

    if ((regb & 0x02U) == 0U) {
        if (pm && hour < 12U) hour = (uint8_t)(hour + 12U);
        else if (!pm && hour == 12U) hour = 0U;
    }

    uint16_t full_year = (cent >= 19U && cent <= 21U)
                       ? (uint16_t)((uint16_t)cent * 100U + yr)
                       : (uint16_t)(2000U + yr);
    if (mon < 1U || mon > 12U) mon = 1U;
    if (day < 1U || day > 31U) day = 1U;
    if (hour > 23U) hour = 0U;
    if (min > 59U)  min  = 0U;
    if (sec > 59U)  sec  = 0U;

    out->year  = full_year;
    out->month = mon;
    out->day   = day;
    out->hour  = hour;
    out->min   = min;
    out->sec   = sec;
    out->pad   = 0U;
}

static const BfSysApi *s_bf_api = NULL;
static BfHostApi       s_bf_host;

static const BfSysApi *bf_ensure_loaded(void) {
    sched_lock();
    if (s_bf_api) {
        const BfSysApi *ret = s_bf_api;
        sched_unlock();
        return ret;
    }

    void *entry = NULL;
    if (!fs_load_sys_module(BFFS_DIR_TOOL, "BF", "SYS", BF_SYS_LOAD_ADDR, BF_SYS_MAX_BYTES, &entry)) {
        sched_unlock();
        vga_shell_puts("error: missing system module \\TOOL\\BF.SYS\n");
        return NULL;
    }

    s_bf_host.abi_version     = SYS1_ABI_VER;
    s_bf_host.pak_reg         = bf64_pak_registry();
    s_bf_host.vm_opt_mode     = &g_vm_opt_mode;
    s_bf_host.cur_drive       = &g_cur_drive;
    s_bf_host.shell_put_u32   = vga_shell_put_u32;
    s_bf_host.shell_backspace = vga_shell_backspace;
    s_bf_host.init_shell      = vga_init_shell;
    s_bf_host.bfc_load        = fs_bfc_load;
    s_bf_host.bfc_save        = fs_bfc_save;
    s_bf_host.save_prog_arg   = fs_save_prog_buf;
    s_bf_host.load_prog_arg   = fs_load_prog_buf;
    s_bf_host.run_file_arg    = cmd_bf_run_file;
    s_bf_host.save_os_cfg     = fs_save_os_cfg;
    s_bf_host.cur_tid         = sched_current_tid;
    s_bf_host.cur_vt          = sched_current_vt;
    s_bf_host.get_cur_drive   = cur_drive_get;
    s_bf_host.read_file       = fs_read_raw_file;
    s_bf_host.write_file      = fs_write_raw_file;

    bf_sys_init_fn init_fn = (bf_sys_init_fn)entry;
    s_bf_api = init_fn(&s_bf_host);
    if (!s_bf_api || s_bf_api->abi_version != SYS1_ABI_VER) {
        s_bf_api = NULL;
        sched_unlock();
        vga_shell_puts("error: invalid system module \\TOOL\\BF.SYS\n");
        return NULL;
    }
    const BfSysApi *ret = s_bf_api;
    sched_unlock();
    return ret;
}

typedef struct {
    const BfSysApi  *api;
    const char      *src;
    const DriveInfo *di;
    const char      *base;
    const uint8_t   *raw;
    uint32_t         raw_sz;
    int              mode; /* 0=src, 1=file, 2=shell */
    uint16_t         bfc_dir_id;
} BfIsoArgs;

static void bf_iso_tramp(void *arg) {
    BfIsoArgs *a = (BfIsoArgs *)arg;
    if (a->mode == 0 && a->api->exec_src)        a->api->exec_src(a->src);
    else if (a->mode == 1 && a->api->exec_file)  a->api->exec_file(a->di, a->base, a->raw, a->raw_sz);
    else if (a->mode == 2 && a->api->run_shell)  a->api->run_shell();
}

static uint16_t bf_iso_tid(void) {
    uint16_t t = sched_current_tid();
    return (t >= 2U) ? t : TID_BF_SYS;
}

static void bf_iso_task_entry(void *arg) {
    BfIsoArgs *a = (BfIsoArgs *)arg;
    fs_set_bfc_dir_id(a->bfc_dir_id);
    (void)exc_run_isolated(bf_iso_tid(), "BF.SYS", bf_iso_tramp, a);
}

void exec_bf(const char *src) {
    const BfSysApi *api = bf_ensure_loaded();
    if (!api) return;
    BfIsoArgs a = { api, src, NULL, NULL, NULL, 0, 0, fs_get_bfc_dir_id() };
    (void)sched_run_child("BF.SYS", bf_iso_task_entry, &a, 0U, TID_BF_SYS);
    vga_shell_reset_attr();
}

void bf_exec_file_direct(const DriveInfo *di, const char *base,
                         const uint8_t *raw, uint32_t raw_sz) {
    const BfSysApi *api = bf_ensure_loaded();
    if (!api) return;
    BfIsoArgs a = { api, NULL, di, base, raw, raw_sz, 1, fs_get_bfc_dir_id() };
    bf_iso_task_entry(&a);
}

void bf_exec_file_via_sys(const DriveInfo *di, const char *base,
                          const uint8_t *raw, uint32_t raw_sz) {
    const BfSysApi *api = bf_ensure_loaded();
    if (!api) return;
    BfIsoArgs a = { api, NULL, di, base, raw, raw_sz, 1, fs_get_bfc_dir_id() };
    char tname[16];
    int tp = 0;
    tname[0] = 0;
    if (base && base[0]) {
        pak_sb_append(tname, &tp, (int)sizeof(tname), "BF:");
        pak_sb_append(tname, &tp, (int)sizeof(tname), base);
    } else {
        pak_sb_append(tname, &tp, (int)sizeof(tname), "BF.SYS");
    }
    (void)sched_run_child(tname, bf_iso_task_entry, &a, 0U, TID_BF_SYS);
    vga_shell_reset_attr();
}

void bf_launch_shell(void) {
    const BfSysApi *api = bf_ensure_loaded();
    if (!api) return;
    BfIsoArgs a = { api, NULL, NULL, NULL, NULL, 0, 2, fs_get_bfc_dir_id() };
    (void)sched_run_child("BF.SYS", bf_iso_task_entry, &a, 0U, TID_BF_SYS);
    vga_shell_reset_attr();
}

typedef struct {
    edit_sys_main_fn   fn;
    EditHostApi       *host;
    const char        *initial_path;
    bool               ok;
} EditIsoArgs;

static bool check_ext_ram_available(void) {
    KHeapStats hs;
    kheap_stats(&hs);
    if (!hs.is_extended) {
        vga_shell_puts("error: extended RAM (>1MB) required\n");
        return false;
    }
    return true;
}

static void shell_restore_after_app(bool ok) {
    vga_init_shell();
    vga_print_shell_banner();
    if (!ok) {
        const char *fmsg = exc_last_fault(sched_current_vt());
        if (fmsg && fmsg[0]) {
            vga_shell_puts(fmsg);
            vga_shell_putchar('\n');
        }
    }
}

static void edit_iso_tramp(void *arg) {
    EditIsoArgs *a = (EditIsoArgs *)arg;
    (void)a->fn(a->host, a->initial_path);
}

static void edit_iso_task_entry(void *arg) {
    EditIsoArgs *a = (EditIsoArgs *)arg;
    uint16_t my_tid = sched_current_tid();
    a->host->owner_tid = my_tid;
    a->ok = exc_run_isolated(my_tid, "EDIT.SYS", edit_iso_tramp, a);
}

void edit_launch(const char *initial_path) {
    if (!check_ext_ram_available()) return;

    /* Pre-check permission / IN-USE before spawning TUI so denied actions cancel cleanly */
    int acc = fs_check_edit_access(initial_path);
    if (acc == BF64_ERR_ACCESS) {
        vga_shell_puts("error: permission denied (protected file)\n");
        return;
    }
    if (acc == BF64_ERR_IN_USE) {
        vga_shell_puts("error: file is in use\n");
        return;
    }

    void *mod_base = NULL;
    uint32_t mod_bytes = 0;
    void *entry = NULL;
    if (!fs_load_sys_module_reloc(BFFS_DIR_TOOL, "EDIT", "SYS", TID_KERNEL,
                                  &mod_base, &mod_bytes, &entry)) {
        vga_shell_puts("error: missing or invalid system module \\TOOL\\EDIT.SYS\n");
        return;
    }

    bool locked = fs_inuse_acquire_sys(BFFS_DIR_TOOL, "EDIT", "SYS");

    char drv = cur_drive_get();
    EditHostApi host;
    host.abi_version = SYS1_ABI_VER;
    host.pak_reg     = bf64_pak_registry();
    host.cur_drive   = &drv;
    host.read_file   = fs_read_raw_file;
    host.write_file  = fs_write_raw_file;
    host.owner_tid   = 0;

    EditIsoArgs a = { (edit_sys_main_fn)entry, &host, initial_path, false };
    bool ran = sched_run_child("EDIT.SYS", edit_iso_task_entry, &a, mod_bytes, 0U);
    if (locked) fs_inuse_release_sys(BFFS_DIR_TOOL, "EDIT", "SYS");
    kfree(mod_base);
    if (ran) shell_restore_after_app(a.ok);
}

typedef int (*bf64_app_entry_fn)(const BF64PakRegistry *, uint8_t);

typedef struct {
    bf64_app_entry_fn      entry;
    const BF64PakRegistry *reg;
    uint8_t                dev_id;
    const char            *name;
    bool                   ok;
} ExtAppIsoArgs;

static void ext_app_tramp(void *arg) {
    ExtAppIsoArgs *a = (ExtAppIsoArgs *)arg;
    (void)a->entry(a->reg, a->dev_id);
}

static void ext_app_task_entry(void *arg) {
    ExtAppIsoArgs *a = (ExtAppIsoArgs *)arg;
    a->ok = exc_run_isolated(sched_current_tid(), a->name, ext_app_tramp, a);
}

bool app_launch_bf64app(uint8_t dev_id) {
    if (!check_ext_ram_available()) return false;

    uint8_t sec0[512];
    if (!fs_read_raw_sector(dev_id, 0, sec0)) {
        vga_shell_puts("error: device not found\n");
        return false;
    }
    Bf64AppHeader hdr;
    k_memcpy(&hdr, sec0, sizeof(hdr));
    hdr.title[31] = 0;
    if (k_memcmp(hdr.sig, BF64_APP_SIG, 8) != 0 ||
        hdr.abi_version != BF64_PAK_ABI_VER ||
        hdr.code_sectors == 0 ||
        hdr.code_sectors > 1024U) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }
    uint32_t code_bytes = hdr.code_sectors * 512U;
    const char *app_name = hdr.title[0] ? hdr.title : "BF64APP";

    /* Relocatable kalloc BF64APP1 path (load_addr == 0) */
    if (hdr.load_addr == 0U) {
        uint32_t img_sz = hdr.image_size ? hdr.image_size : code_bytes;
        if (img_sz == 0 || img_sz > code_bytes || hdr.entry_off >= img_sz) {
            vga_shell_puts("error: invalid BF64APP header\n");
            return false;
        }
        if (hdr.reloc_count > 0U) {
            if (hdr.reloc_off < img_sz || hdr.reloc_off > code_bytes ||
                hdr.reloc_count > (code_bytes - hdr.reloc_off) / 4U) {
                vga_shell_puts("error: invalid BF64APP relocation table\n");
                return false;
            }
        }
        if (hdr.bss_size > 512U * 1024U || img_sz > 512U * 1024U - hdr.bss_size) {
            vga_shell_puts("error: BF64APP image too large\n");
            return false;
        }

        uint32_t runtime_sz = img_sz + hdr.bss_size;
        uint32_t alloc_sz   = (code_bytes > runtime_sz) ? code_bytes : runtime_sz;
        uint8_t *buf = (uint8_t *)kalloc(alloc_sz, TID_KERNEL);
        if (!buf) {
            vga_shell_puts("error: out of memory\n");
            return false;
        }

        uint32_t done = 0;
        while (done < hdr.code_sectors) {
            uint8_t cnt = (hdr.code_sectors - done > 8U) ? 8 : (uint8_t)(hdr.code_sectors - done);
            if (!fs_blk_read(dev_id, 1U + done, cnt, buf + done * 512U)) {
                kfree(buf);
                vga_shell_puts("error: device not found\n");
                return false;
            }
            done += cnt;
        }

        uint32_t base_addr = (uint32_t)(uintptr_t)buf;
        for (uint32_t i = 0; i < hdr.reloc_count; i++) {
            uint32_t roff = pak_rd32(buf + hdr.reloc_off + i * 4U);
            if (img_sz < 4U || roff > img_sz - 4U) {
                kfree(buf);
                vga_shell_puts("error: invalid BF64APP relocation entry\n");
                return false;
            }
            uint32_t val = pak_rd32(buf + roff);
            pak_wr32(buf + roff, val + base_addr);
        }
        if (hdr.bss_size > 0U) k_memset(buf + img_sz, 0, hdr.bss_size);

        ExtAppIsoArgs a = {
            (bf64_app_entry_fn)(uintptr_t)(buf + hdr.entry_off),
            bf64_pak_registry(),
            dev_id,
            app_name,
            false
        };

        bool ran = sched_run_child(app_name, ext_app_task_entry, &a, alloc_sz, 0U);
        kfree(buf);
        if (!ran) return false;
        if (!a.ok) {
            shell_restore_after_app(false);
            return false;
        }
        return true;
    }

    /* Legacy fixed-address BF64APP1 fallback */
    if (hdr.load_addr < APP_LOAD_ADDR ||
        hdr.load_addr >= APP_LOAD_ADDR + APP_MAX_BYTES ||
        hdr.code_sectors > APP_MAX_BYTES / 512U) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }
    uint32_t slot_avail = (APP_LOAD_ADDR + APP_MAX_BYTES) - hdr.load_addr;
    if (code_bytes > slot_avail ||
        hdr.bss_size > slot_avail - code_bytes ||
        hdr.entry_off >= code_bytes) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }

    uint8_t *dst = (uint8_t *)(uintptr_t)hdr.load_addr;
    uint32_t done = 0;
    while (done < hdr.code_sectors) {
        uint8_t cnt = (hdr.code_sectors - done > 8U) ? 8 : (uint8_t)(hdr.code_sectors - done);
        if (!fs_blk_read(dev_id, 1U + done, cnt, dst + done * 512U)) {
            vga_shell_puts("error: device not found\n");
            return false;
        }
        done += cnt;
    }
    if (hdr.bss_size > 0) k_memset(dst + code_bytes, 0, hdr.bss_size);

    ExtAppIsoArgs a = {
        (bf64_app_entry_fn)(uintptr_t)(hdr.load_addr + hdr.entry_off),
        bf64_pak_registry(),
        dev_id,
        app_name,
        false
    };

    bool ran = sched_run_child(app_name, ext_app_task_entry, &a, code_bytes + hdr.bss_size, 0U);
    if (!ran) return false;
    if (!a.ok) {
        shell_restore_after_app(false);
        return false;
    }
    return true;
}

bool app_launch_bf64app_buf(const uint8_t *file_buf, uint32_t file_bytes) {
    if (!file_buf || file_bytes < 512U) {
        vga_shell_puts("error: invalid BF64APP file\n");
        return false;
    }
    if (!check_ext_ram_available()) return false;

    Bf64AppHeader hdr;
    k_memcpy(&hdr, file_buf, sizeof(hdr));
    hdr.title[31] = 0;
    if (k_memcmp(hdr.sig, BF64_APP_SIG, 8) != 0 ||
        hdr.abi_version != BF64_PAK_ABI_VER ||
        hdr.code_sectors == 0 ||
        hdr.code_sectors > 1024U) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }
    uint32_t code_bytes = hdr.code_sectors * 512U;
    if (file_bytes < 512U + code_bytes) {
        vga_shell_puts("error: truncated BF64APP image\n");
        return false;
    }
    const uint8_t *code_src = file_buf + 512U;
    const char *app_name = hdr.title[0] ? hdr.title : "BF64APP";
    uint8_t c_dev = 0;
    (void)fs_letter_to_dev_id('C', &c_dev);

    if (hdr.load_addr == 0U) {
        uint32_t img_sz = hdr.image_size ? hdr.image_size : code_bytes;
        if (img_sz == 0 || img_sz > code_bytes || hdr.entry_off >= img_sz) {
            vga_shell_puts("error: invalid BF64APP header\n");
            return false;
        }
        if (hdr.reloc_count > 0U) {
            if (hdr.reloc_off < img_sz || hdr.reloc_off > code_bytes ||
                hdr.reloc_count > (code_bytes - hdr.reloc_off) / 4U) {
                vga_shell_puts("error: invalid BF64APP relocation table\n");
                return false;
            }
        }
        if (hdr.bss_size > 512U * 1024U || img_sz > 512U * 1024U - hdr.bss_size) {
            vga_shell_puts("error: BF64APP image too large\n");
            return false;
        }

        uint32_t runtime_sz = img_sz + hdr.bss_size;
        uint32_t alloc_sz   = (code_bytes > runtime_sz) ? code_bytes : runtime_sz;
        uint8_t *buf = (uint8_t *)kalloc(alloc_sz, TID_KERNEL);
        if (!buf) {
            vga_shell_puts("error: out of memory\n");
            return false;
        }
        k_memcpy(buf, code_src, code_bytes);

        uint32_t base_addr = (uint32_t)(uintptr_t)buf;
        for (uint32_t i = 0; i < hdr.reloc_count; i++) {
            uint32_t roff = pak_rd32(buf + hdr.reloc_off + i * 4U);
            if (img_sz < 4U || roff > img_sz - 4U) {
                kfree(buf);
                vga_shell_puts("error: invalid BF64APP relocation entry\n");
                return false;
            }
            uint32_t val = pak_rd32(buf + roff);
            pak_wr32(buf + roff, val + base_addr);
        }
        if (hdr.bss_size > 0U) k_memset(buf + img_sz, 0, hdr.bss_size);

        ExtAppIsoArgs a = {
            (bf64_app_entry_fn)(uintptr_t)(buf + hdr.entry_off),
            bf64_pak_registry(),
            c_dev,
            app_name,
            false
        };
        bool ran = sched_run_child(app_name, ext_app_task_entry, &a, alloc_sz, 0U);
        kfree(buf);
        if (!ran) return false;
        if (!a.ok) {
            shell_restore_after_app(false);
            return false;
        }
        return true;
    }

    if (hdr.load_addr < APP_LOAD_ADDR ||
        hdr.load_addr >= APP_LOAD_ADDR + APP_MAX_BYTES ||
        hdr.code_sectors > APP_MAX_BYTES / 512U) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }
    uint32_t slot_avail = (APP_LOAD_ADDR + APP_MAX_BYTES) - hdr.load_addr;
    if (code_bytes > slot_avail ||
        hdr.bss_size > slot_avail - code_bytes ||
        hdr.entry_off >= code_bytes) {
        vga_shell_puts("error: invalid BF64APP header\n");
        return false;
    }
    uint8_t *dst = (uint8_t *)(uintptr_t)hdr.load_addr;
    k_memcpy(dst, code_src, code_bytes);
    if (hdr.bss_size > 0) k_memset(dst + code_bytes, 0, hdr.bss_size);

    ExtAppIsoArgs a = {
        (bf64_app_entry_fn)(uintptr_t)(hdr.load_addr + hdr.entry_off),
        bf64_pak_registry(),
        c_dev,
        app_name,
        false
    };
    bool ran = sched_run_child(app_name, ext_app_task_entry, &a, code_bytes + hdr.bss_size, 0U);
    if (!ran) return false;
    if (!a.ok) {
        shell_restore_after_app(false);
        return false;
    }
    return true;
}

static bool match_kw_k(const char *in, const char *kw, const char **rest) {
    while (*kw) {
        if (k_toupper(*in) != *kw) return false;
        in++; kw++;
    }
    if (*in == 0 || *in == ' ' || *in == '"') {
        if (rest) *rest = in;
        return true;
    }
    return false;
}

static OsHostApi s_os_host;

typedef struct {
    tool_sys_main_fn  fn;
    const OsHostApi  *host;
    const char       *args;
    const char       *name;
    int               rc;
    bool              ok;
} ToolIsoArgs;

static void tool_iso_tramp(void *arg) {
    ToolIsoArgs *a = (ToolIsoArgs *)arg;
    a->rc = a->fn(a->host, a->args);
}

static void tool_iso_task_entry(void *arg) {
    ToolIsoArgs *a = (ToolIsoArgs *)arg;
    a->ok = exc_run_isolated(sched_current_tid(), a->name, tool_iso_tramp, a);
}

bool sys_try_exec_sys_module(const char *base, const char *ext, const char *args) {
    if (!base || !ext || k_strcasecmp(ext, "SYS") != 0) return false;
    const char *a = args ? pak_skip_spaces(args) : "";
    if (k_strcasecmp(base, "BF") == 0) {
        if (*a == 0) {
            bf_launch_shell();
        } else {
            const char *sub = NULL;
            if (match_kw_k(a, "RUN", &sub)) {
                sub = pak_skip_spaces(sub);
                if (*sub == 0) vga_shell_puts("error: invalid syntax\n");
                else           cmd_bf_run_file(sub);
            } else {
                vga_shell_puts("error: invalid syntax\n");
            }
        }
        return true;
    }
    if (k_strcasecmp(base, "EDIT") == 0) {
        edit_launch(*a ? a : NULL);
        return true;
    }
    return false;
}

bool sys_exec_sys_file(uint8_t dev_id, uint16_t parent_id,
                       const char *base, const char *ext, const char *args) {
    if (!base || !ext || k_strcasecmp(ext, "SYS") != 0) return false;
    if (dev_id == 0 && sys_try_exec_sys_module(base, ext, args)) {
        return true;
    }
    if (!check_ext_ram_available()) return true;

    void *mod_base = NULL;
    uint32_t mod_bytes = 0;
    void *entry = NULL;
    if (!fs_load_sys_module_reloc_at(dev_id, parent_id, base, ext, TID_KERNEL,
                                     &mod_base, &mod_bytes, &entry)) {
        return false;
    }

    char tname[16];
    int tp = 0;
    tname[0] = 0;
    pak_sb_append(tname, &tp, (int)sizeof(tname), base);
    pak_sb_append(tname, &tp, (int)sizeof(tname), ".SYS");

    bool locked = fs_inuse_acquire(dev_id, parent_id, base, ext);
    ToolIsoArgs a = {
        (tool_sys_main_fn)entry,
        &s_os_host,
        args ? pak_skip_spaces(args) : "",
        tname,
        0,
        false
    };

    bool ran = sched_run_child(tname, tool_iso_task_entry, &a, mod_bytes, 0U);
    if (locked) fs_inuse_release(dev_id, parent_id, base, ext);
    kfree(mod_base);
    if (ran && (!a.ok || a.rc == 1)) {
        shell_restore_after_app(a.ok);
    }
    return true;
}

/* --- Pre-Boot 80x25 Console POST --- */

static bool run_ram_integrity_test(uint8_t *buf, size_t len) {
    uint32_t *p32 = (uint32_t *)buf;
    size_t n32 = len >> 2;
    for (size_t i = 0; i < n32; i++) p32[i] = 0x55555555U;
    for (size_t i = 0; i < n32; i++) if (p32[i] != 0x55555555U) return false;
    for (size_t i = 0; i < n32; i++) p32[i] = 0xAAAAAAAAU;
    for (size_t i = 0; i < n32; i++) if (p32[i] != 0xAAAAAAAAU) return false;
    k_memset(buf, 0, len);
    return true;
}

/* --- Graphical VGA Mode 12h (640x480 16-color) Boot Screen --- */

static void boot_draw_str_scaled(int x, int y, const char *s, uint8_t fg, int sx, int sy) {
    const uint8_t *font = vga12_font_8x16();
    if (!font || !s) return;
    while (*s) {
        uint8_t uc = (uint8_t)*s++;
        if (uc < 32U || uc > 126U) uc = (uint8_t)' ';
        const uint8_t *glyph = font + (uint32_t)uc * 32U;
        for (int row = 0; row < 16; row++) {
            uint8_t bits = glyph[row];
            if (!bits) continue;
            for (int col = 0; col < 8; col++) {
                if (bits & (0x80U >> col)) {
                    if (sx == 1 && sy == 1) {
                        vga12_putpx(x + col, y + row, fg);
                    } else {
                        vga12_fill_rect(x + col * sx, y + row * sy, sx, sy, fg);
                    }
                }
            }
        }
        x += 8 * sx;
    }
}

static void boot_draw_str_center(int y, const char *s, uint8_t fg, int sx, int sy) {
    int n = (int)k_strlen(s);
    int w = n * 8 * sx;
    boot_draw_str_scaled((VGA12_W - w) / 2, y, s, fg, sx, sy);
}

static void boot_splash_draw(uint32_t pct, const char *status) {
    if (pct > 100U) pct = 100U;
    vga12_clear(0U); /* Deep black canvas */

    /* Subtle top and bottom chrome bars */
    vga12_fill_rect(0, 0, VGA12_W, 6, 1U);
    vga12_hline(0, 6, VGA12_W, 11U);
    vga12_hline(0, VGA12_H - 36, VGA12_W, 8U);

    /* Centered 3x brand wordmark with subtle drop shadow (text-only) */
    boot_draw_str_scaled((VGA12_W - 10 * 24) / 2 + 2, 152 + 2, "BF64 ATLAS", 1U, 3, 3);
    boot_draw_str_scaled((VGA12_W - 10 * 24) / 2,     152,     "BF64 ATLAS", 15U, 3, 3);

    /* Edition subtitle */
    boot_draw_str_center(216, BF64_OS_NAME "  -  32-bit Operating System", 11U, 1, 1);

    /* Sleek progress track */
    const int bx = 170, by = 290, bw = 300, bh = 14;
    vga12_fill_rect(bx, by, bw, bh, 0U);
    vga12_hline(bx, by, bw, 8U);
    vga12_hline(bx, by + bh - 1, bw, 8U);
    vga12_fill_rect(bx, by, 1, bh, 8U);
    vga12_fill_rect(bx + bw - 1, by, 1, bh, 8U);

    int inner_w = bw - 4;
    int fill_w  = (int)(((uint32_t)inner_w * pct) / 100U);
    if (fill_w > 0) {
        vga12_fill_rect(bx + 2, by + 2, fill_w, bh - 4, 9U);
        vga12_fill_rect(bx + 2, by + 2, fill_w, 3,      11U);
    }

    /* Live boot status text */
    if (status && status[0]) {
        boot_draw_str_center(320, status, 7U, 1, 1);
    }

    /* Footer */
    boot_draw_str_scaled(18, VGA12_H - 25, "Build " BF64_BUILD_STR, 8U, 1, 1);
    boot_draw_str_center(VGA12_H - 25, "Press ESC for POST details", 8U, 1, 1);
    boot_draw_str_scaled(VGA12_W - 250, VGA12_H - 25, "Copyright (c) 2026 BF64 Atlas", 8U, 1, 1);

    vga12_flip();
}

static bool boot_splash_check_esc(void) {
    uint16_t k = 0;
    while (kbd_try_getkey(&k)) {
        if (k == KEY_ESC || k == KEY_TAB) return true;
    }
    return false;
}

static void boot_splash_animate(bool *splash_on, uint32_t from_pct, uint32_t to_pct,
                                const char *status, uint32_t step_ms) {
    if (!splash_on || !*splash_on) return;
    const uint32_t steps = 4U;
    for (uint32_t i = 1U; i <= steps; i++) {
        if (boot_splash_check_esc()) {
            vga12_leave();
            *splash_on = false;
            vga_cursor_enable(false);
            vga_fill_rect(0, 0, 24, 79, ' ', CON_TEXT);
            vga_print_at(0, 0, BF64_VER_FULL " - Verbose POST", CON_HDR);
            return;
        }
        uint32_t pct = from_pct + ((to_pct - from_pct) * i) / steps;
        boot_splash_draw(pct, status);
        if (step_ms > 0U) k_delay_ms(step_ms);
    }
}

static void run_boot_post(bool floppy_mode) {
    vga_cursor_enable(false);
    kbd_flush();

    /* Enter graphical Boot Screen (falls back to text POST if low RAM or ESC pressed) */
    bool splash_on = vga12_enter();
    if (splash_on) {
        boot_splash_draw(5U, "Starting " BF64_OS_NAME "...");
    } else {
        vga_fill_rect(6, 0, 24, 79, ' ', CON_TEXT);
        vga_print_at(7, 0, "[Protected Mode Check]", CON_SKIP);
    }

    /* [1/4] 32-bit Protected Mode */
    uint32_t cr0 = 0;
    uint16_t cs = 0, ds = 0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %%cs, %0"  : "=r"(cs));
    __asm__ volatile("mov %%ds, %0"  : "=r"(ds));
    bool pm_ok = ((cr0 & 1U) != 0) && (cs == 0x08) && (ds == 0x10);
    if (!pm_ok) {
        if (splash_on) { vga12_leave(); splash_on = false; }
        vga_fill_rect(6, 0, 24, 79, ' ', CON_TEXT);
        vga_print_at(8, 0, "[1/4] 32-bit Protected Mode .................. [FAIL]", CON_FAIL);
        vga_print_at(10, 0, "PROTECTED MODE CHECK FAILED. SYSTEM HALTED.", CON_FAIL);
        __asm__ volatile("cli");
        for (;;) __asm__ volatile("hlt");
    }
    if (!splash_on) {
        vga_print_at(8, 0, "[1/4] 32-bit Protected Mode .................. ", CON_TEXT);
        vga_print_at(8, 47, "[OK]", CON_OK);
    }

    /* [2/4] System Memory */
    uint32_t total_kb = (g_boot_info.e820_total_kb > 0U)
                      ? g_boot_info.e820_total_kb
                      : (g_boot_info.conv_ram_kb + g_boot_info.ext_ram_kb);
    if (!splash_on) {
        vga_print_at(9, 0, "[2/4] System Memory .......................... ", CON_TEXT);
        char kbuf[16];
        if (total_kb >= 16384U) {
            k_u32_to_str(total_kb >> 10, kbuf);
            vga_print_at(9, 47, kbuf, CON_TEXT);
            int col = 47 + (int)k_strlen(kbuf);
            vga_print_at(9, col, " MB ", CON_TEXT);
            vga_print_at(9, col + 4, "[OK]", CON_OK);
        } else {
            k_u32_to_str(total_kb, kbuf);
            vga_print_at(9, 47, kbuf, CON_TEXT);
            int col = 47 + (int)k_strlen(kbuf);
            vga_print_at(9, col, " KB ", CON_TEXT);
            vga_print_at(9, col + 4, "[OK]", CON_OK);
        }
    } else {
        boot_splash_animate(&splash_on, 5U, 30U, "Checking Protected Mode & System Memory...", 35U);
    }

    /* [3/4] Extended Heap & 32-bit IDT */
    KHeapStats hs;
    kheap_stats(&hs);
    bool mem_ok = false;
    if (hs.total_bytes >= 65536U) {
        void *probe = kalloc(65536U, TID_KERNEL);
        if (probe) {
            mem_ok = run_ram_integrity_test((uint8_t *)probe, 65536U);
            kfree(probe);
        }
    }
    if (!mem_ok) {
        if (splash_on) { vga12_leave(); splash_on = false; }
        vga_fill_rect(6, 0, 24, 79, ' ', CON_TEXT);
        vga_print_at(10, 0, "[3/4] Extended Heap & 32-bit IDT ............. [FAIL]", CON_FAIL);
        vga_print_at(12, 0, "MEMORY CHECK FAILED. SYSTEM HALTED.", CON_FAIL);
        __asm__ volatile("cli");
        for (;;) __asm__ volatile("hlt");
    }
    if (!splash_on) {
        vga_print_at(10, 0, "[3/4] Extended Heap & 32-bit IDT ............. ", CON_TEXT);
        const char *hmsg = hs.is_extended
            ? ((g_boot_info.e820_entries > 0U) ? "[OK] (E820 Heap, IDT)" : "[OK] (1MB+ Heap, IDT)")
            : "[OK] (LowRAM, IDT)";
        vga_print_at(10, 47, hmsg, CON_OK);
    } else {
        boot_splash_animate(&splash_on, 30U, 55U, "Initializing Storage & File System...", 35U);
    }

    /* [4/4] Storage & File System Check */
    if (floppy_mode) {
        uint32_t secs = 0;
        bool has_hd = ata_identify(0, &secs);
        if (splash_on) {
            boot_splash_animate(&splash_on, 55U, 100U, "Starting " BF64_OS_NAME " Setup...", 45U);
            if (splash_on) vga12_leave();
        } else {
            vga_print_at(11, 0, "[4/4] Storage & File System Check ............ ", CON_TEXT);
            vga_print_at(11, 47, has_hd ? "[OK] (Hard Disk 0)" : "[NONE]", has_hd ? CON_OK : CON_SKIP);
            vga_print_at(13, 0, "Loading " BF64_OS_NAME " Setup (SETUP.SYS)...", CON_HDR);
            k_delay_ms(300);
        }
        return;
    }

    DriveInfo c_drv;
    const char *fs_msg = "[NONE]";
    uint8_t fs_attr = CON_TEXT;
    if (fs_probe_drive(0, &c_drv)) {
        if (c_drv.formatted && c_drv.fs_type == FS_BFFS) {
            uint16_t mv = 0, cln = 0;
            if (fs_defrag_drive(0, c_drv.base_lba, &mv, &cln, NULL)) {
                fs_msg = mv ? "[OK] (BFFS, Optimized)" : "[OK] (BFFS)";
                fs_attr = CON_OK;
            } else {
                fs_msg = "[SKIP]";
                fs_attr = CON_SKIP;
            }
        } else if (c_drv.formatted && c_drv.fs_type == FS_BF64FS) {
            fs_msg = "[OK] (BF64FS Read-Only)";
            fs_attr = CON_SKIP;
        } else {
            fs_msg = "[UNFORMATTED]";
            fs_attr = CON_SKIP;
        }
    }

    fs_load_os_cfg();
    uint8_t stg = fs_get_setup_stage();

    if (splash_on) {
        const char *fin_msg = "Starting " BF64_OS_NAME "...";
        if (stg == SETUP_STAGE_INSTALL)     fin_msg = "Starting Stage 2 Graphical Setup...";
        else if (stg == SETUP_STAGE_UPDATE) fin_msg = "Starting System Update...";
        boot_splash_animate(&splash_on, 55U, 100U, fin_msg, 50U);
        if (splash_on) {
            k_delay_ms(180);
            vga12_leave();
        }
    }
    if (!splash_on) {
        vga_print_at(11, 0, "[4/4] Storage & File System Check ............ ", CON_TEXT);
        vga_print_at(11, 47, fs_msg, fs_attr);
        if (stg == SETUP_STAGE_INSTALL) {
            vga_print_at(13, 0, "Loading " BF64_OS_NAME " Stage 2 Setup (\\SYSTEM\\SETUP2.SYS)...", CON_HDR);
        } else if (stg == SETUP_STAGE_UPDATE) {
            vga_print_at(13, 0, "Loading " BF64_OS_NAME " Update (\\SYSTEM\\SETUP2.SYS)...", CON_HDR);
        } else {
            vga_print_at(13, 0, "Loading " BF64_OS_NAME " (\\SYSTEM\\OS.SYS)...", CON_HDR);
        }
        k_delay_ms(300);
    }
}

/* --- Layer 2 Launchers (SETUP.SYS from Floppy ATLS, OS.SYS from C:\SYSTEM\OS.SYS) --- */

static void boot_halt_error(const char *msg) {
    vga12_leave();
    vga_print_at(15, 0, msg, CON_FAIL);
    vga_print_at(17, 0, "Press ENTER to reboot.", CON_SKIP);
    while (kbd_getkey() != KEY_ENTER) {}
    sys_reboot();
}

static void launch_setup_sys(void) {
    void *entry = NULL;
    if (!fs_load_atls_module("SETUP", "SYS", OS_SYS_LOAD_ADDR, SETUP_SYS_MAX_BYTES, &entry)) {
        boot_halt_error("FATAL: Unable to load SETUP.SYS from Setup floppy.");
    }
    static SetupHostApi sh;
    sh.abi_version            = SYS1_ABI_VER;
    sh.pak_reg                = bf64_pak_registry();
    sh.boot_info              = &g_boot_info;
    sh.ver_stamp              = &g_bf64_ver_stamp;
    sh.ata_rescan             = ata_rescan;
    sh.ata_identify           = ata_identify;
    sh.fs_detect_existing_c   = fs_detect_existing_c;
    sh.fs_detect_installed_ver = fs_detect_installed_ver;
    sh.bf64_ver_cmp           = bf64_ver_cmp;
    sh.fs_install_hdd         = fs_install_hdd;
    sh.fs_uninstall_hdd       = fs_uninstall_hdd;
    sh.sys_reboot             = sys_reboot;
    sh.tui_draw_menu_row      = pak_tui_draw_menu_row;
    sh.tui_set_bar_label      = tui_set_bar_label;
    sh.fs_last_repair_stats   = fs_last_repair_stats;
    sh.fs_set_install_is_repair = fs_set_install_is_repair;
    sh.fs_stage_update_from_floppy = fs_stage_update_from_floppy;

    exc_set_context(TID_OS, "SETUP.SYS");
    setup_sys_main_fn fn = (setup_sys_main_fn)entry;
    fn(&sh);
    sys_reboot();
}

static const OsServiceApi *s_os_svc   = NULL;
static os_sys_main_fn      s_os_entry = NULL;

static bool os_run_child_task(const char *name, void (*fn)(void *), void *arg) {
    return sched_run_child(name, fn, arg, 0U, 0U);
}

static void os_daemon_tramp(void *arg) {
    (void)arg;
    if (s_os_entry) s_os_entry(&s_os_host);
}

static void os_daemon_entry(void *arg) {
    (void)arg;
    bool ok = exc_run_isolated(TID_OS, BF64_OS_FILENAME, os_daemon_tramp, NULL);
    if (!ok) {
        sched_set_os_exit_reason(OS_EXIT_FAULT);
    } else if (sched_get_os_exit_reason() == OS_EXIT_NONE) {
        sched_set_os_exit_reason(OS_EXIT_NORMAL);
    }
}

static void show_abnormal_shutdown_notice(uint8_t prev_state) {
    vga_set_boot_direct(true);
    vga_cursor_enable(false);
    kbd_flush();

    tui_draw_base(BF64_OS_NAME " - System Recovery Notice", "Press ENTER or ESC to continue booting...");
    tui_draw_dialog("Abnormal System Shutdown Detected");
    vga_print_center(8, BF64_OS_NAME " did not shut down cleanly on the last session.", SM_RED);

    const char *cause = "Cause : Unexpected power loss or hard reset";
    if (prev_state == SHUTDOWN_DIRTY_OS_KILL) {
        cause = "Cause : OS.SYS (TID 1) was terminated (SYSTEM KILL 1)";
    } else if (prev_state == SHUTDOWN_DIRTY_OS_FAULT) {
        cause = "Cause : OS.SYS runtime exception or missing TERMINAL.SYS";
    } else if (prev_state == SHUTDOWN_DIRTY_PANIC) {
        cause = "Cause : Kernel Panic (fatal system exception)";
    }
    vga_print_center(10, cause, SM_HDR);
    vga_print_center(12, "Always use REBOOT or SHUTDOWN to exit cleanly.", SM_TEXT);
    vga_print_center(13, "System services are ready to resume normally.", SM_TEXT);
    vga_print_center(16, "Press ENTER or ESC to continue...", SM_YEL);

    for (;;) {
        uint16_t k = kbd_getkey();
        if (k == KEY_ENTER || k == KEY_ESC || k == ' ') break;
    }
}

static void os_handle_exit_and_reboot(uint8_t reason) {
    vga_set_boot_direct(true);
    vga_cursor_enable(false);

    if (reason == OS_EXIT_NORMAL) {
        fs_set_shutdown_state(SHUTDOWN_CLEAN);
    } else if (reason == OS_EXIT_KILLED) {
        fs_set_shutdown_state(SHUTDOWN_DIRTY_OS_KILL);
    } else {
        fs_set_shutdown_state(SHUTDOWN_DIRTY_OS_FAULT);
    }

    vga_fill_rect(0, 0, 24, 79, ' ', CON_TEXT);
    vga_print_center(11, (reason == OS_EXIT_NORMAL) ? "OS.SYS has exited." : "OS.SYS terminated unexpectedly.", CON_HDR);
    vga_print_center(13, "Restarting " BF64_OS_NAME "...", CON_SKIP);
    k_delay_ms(400);
    sys_reboot();
}

static char s_rd_prog_src = 'A';
static char s_rd_prog_dst = 'R';

static void ramdisk_put_drv(char code) {
    if (DRV_IS_RAM_CODE(code)) {
        vga_shell_putchar(DRV_RAM_BASE_LTR(code));
        vga_shell_putchar('R');
        return;
    }
    vga_shell_putchar(code);
}

static void ramdisk_prog_cb(uint32_t cur, uint32_t tot) {
    uint32_t pct = (tot > 0U) ? (cur * 100U) / tot : 100U;
    if (pct > 100U) pct = 100U;
    uint32_t fill = (pct * 20U) / 100U;
    char bar[23];
    bar[0] = '[';
    for (uint32_t i = 0; i < 20U; i++) {
        bar[1U + i] = (i < fill) ? '#' : '-';
    }
    bar[21] = ']';
    bar[22] = 0;

    vga_shell_puts("\rMounting ");
    ramdisk_put_drv(s_rd_prog_src);
    vga_shell_puts(": -> ");
    ramdisk_put_drv(s_rd_prog_dst);
    vga_shell_puts(": ");
    vga_shell_puts(bar);
    vga_shell_putchar(' ');
    if (pct < 10U) vga_shell_puts("  ");
    else if (pct < 100U) vga_shell_putchar(' ');
    vga_shell_put_u32(pct);
    vga_shell_puts("% (ESC)  ");
}

static const char *ramdisk_fs_label(uint8_t fst) {
    if (fst == FS_BFFS)   return "BFFS";
    if (fst == FS_BF64FS) return "BF64FS";
    return "UNKNOWN";
}

static void ramdisk_print_usage(void) {
    vga_shell_puts("Usage: RAMDISK [MOUNT] <A-Z> <A-Z>  |  RAMDISK UNMOUNT <drv|ALL>  |  RAMDISK STATUS\n");
    vga_shell_puts("  Tip: RAMDISK A A mounts A: to AR:, RAMDISK Z Z mounts Z: to ZR:\n");
}

static void ramdisk_print_status(void) {
    uint32_t cnt = 0U;
    for (uint32_t i = 0; i < MAX_RAMDISKS; i++) {
        char dst = 0, src = 0;
        uint32_t kb = 0U;
        uint8_t fst = FS_NONE;
        if (fs_ramdisk_info(i, &dst, &src, &kb, &fst)) {
            ramdisk_put_drv(dst);
            vga_shell_puts(": <- ");
            ramdisk_put_drv(src);
            vga_shell_puts(": (");
            vga_shell_put_u32(kb);
            vga_shell_puts(" KB RAM disk, ");
            vga_shell_puts(ramdisk_fs_label(fst));
            vga_shell_puts(")\n");
            cnt++;
        }
    }
    if (cnt == 0U) vga_shell_puts("No RAM disks mounted.\n");
    ramdisk_print_usage();
}

static bool ramdisk_next_word(const char **pp, char *out, uint32_t max_len) {
    const char *p = *pp;
    while (*p == ' ') p++;
    if (*p == 0) { *pp = p; return false; }
    uint32_t n = 0;
    while (*p && *p != ' ') {
        if (n + 1U < max_len) out[n++] = *p;
        p++;
    }
    out[n] = 0;
    *pp = p;
    return n > 0;
}

static bool ramdisk_word_eq(const char *w, const char *kw) {
    uint32_t i = 0;
    while (kw[i]) {
        if (k_toupper(w[i]) != k_toupper(kw[i])) return false;
        i++;
    }
    return w[i] == 0;
}

static char ramdisk_parse_drive_tok(const char *tok, bool allow_ram_suffix) {
    if (!tok || !tok[0]) return 0;
    char c0 = k_toupper(tok[0]);
    if (c0 < 'A' || c0 > 'Z') return 0;
    if (tok[1] == 0 || (tok[1] == ':' && tok[2] == 0)) return c0;
    if (allow_ram_suffix && k_toupper(tok[1]) == 'R' &&
        (tok[2] == 0 || (tok[2] == ':' && tok[3] == 0))) {
        return DRV_RAM_CODE(c0);
    }
    return 0;
}

static void ramdisk_do_mount(const char *tok1, const char *tok2) {
    char src = ramdisk_parse_drive_tok(tok1, true);
    char dst = ramdisk_parse_drive_tok(tok2, true);
    if (!src || !dst) {
        vga_shell_puts("error: specify drive letters A-Z (e.g. RAMDISK A A or RAMDISK MOUNT A R)\n");
        return;
    }
    /* RAMDISK A A -> AR:, RAMDISK Z Z -> ZR: */
    if (!DRV_IS_RAM_CODE(src) && !DRV_IS_RAM_CODE(dst) && src == dst) {
        dst = DRV_RAM_CODE(src);
    }

    s_rd_prog_src = src;
    s_rd_prog_dst = dst;
    uint32_t kb = 0U;
    uint8_t fst = FS_NONE;
    int rc = fs_ramdisk_mount(src, dst, ramdisk_prog_cb, &kb, &fst);
    vga_shell_puts("\r                                                                \r");
    if (rc == 0) {
        ramdisk_put_drv(dst);
        vga_shell_puts(": mounted from ");
        ramdisk_put_drv(src);
        vga_shell_puts(": (");
        vga_shell_put_u32(kb);
        vga_shell_puts(" KB RAM disk, ");
        vga_shell_puts(ramdisk_fs_label(fst));
        vga_shell_puts(")\n");
    } else if (rc == -2) {
        vga_shell_puts("error: only BFFS or BF64FS disks can be mounted to RAM\n");
    } else if (rc == -3) {
        vga_shell_puts("error: out of memory");
        if (kb > 0U) {
            vga_shell_puts(" (need ");
            vga_shell_put_u32(kb);
            vga_shell_puts(" KB, max 16384 KB)");
        }
        vga_shell_putchar('\n');
    } else if (rc == -4) {
        vga_shell_puts("RAMDISK MOUNT aborted (ESC).\n");
    } else if (rc == -5) {
        vga_shell_puts("error: invalid source/destination drive\n");
    } else if (rc == -6) {
        vga_shell_puts("error: target drive ");
        ramdisk_put_drv(dst);
        vga_shell_puts(": is already in use\n");
    } else if (rc == -7) {
        vga_shell_puts("error: maximum RAM disk slots in use (unmount one first)\n");
    } else {
        vga_shell_puts("error: source drive ");
        ramdisk_put_drv(src);
        vga_shell_puts(": not ready or read failed\n");
    }
}

void cmd_ramdisk(const char *arg) {
    const char *p = arg ? arg : "";
    char sub[16], tok1[16], tok2[16], extra[8];

    if (!ramdisk_next_word(&p, sub, sizeof(sub)) ||
        ramdisk_word_eq(sub, "STATUS") || ramdisk_word_eq(sub, "LIST")) {
        ramdisk_print_status();
        return;
    }

    if (ramdisk_word_eq(sub, "MOUNT")) {
        if (!ramdisk_next_word(&p, tok1, sizeof(tok1)) ||
            !ramdisk_next_word(&p, tok2, sizeof(tok2)) ||
            ramdisk_next_word(&p, extra, sizeof(extra))) {
            ramdisk_print_usage();
            return;
        }
        ramdisk_do_mount(tok1, tok2);
        return;
    }

    if (ramdisk_word_eq(sub, "UNMOUNT") || ramdisk_word_eq(sub, "UMOUNT")) {
        if (!ramdisk_next_word(&p, tok1, sizeof(tok1)) || ramdisk_word_eq(tok1, "ALL")) {
            uint32_t n = fs_ramdisk_unmount_all();
            if (n > 0U) {
                vga_shell_puts("Unmounted ");
                vga_shell_put_u32(n);
                vga_shell_puts(" RAM disk(s).\n");
            } else {
                vga_shell_puts("No RAM disks mounted.\n");
            }
            return;
        }
        if (ramdisk_next_word(&p, extra, sizeof(extra))) {
            ramdisk_print_usage();
            return;
        }
        char dst = ramdisk_parse_drive_tok(tok1, true);
        if (!dst) {
            vga_shell_puts("error: specify drive letter (A-Z, AR-ZR) or ALL\n");
            return;
        }
        uint32_t kb = 0U;
        char actual = dst;
        bool ok = fs_ramdisk_unmount(dst, &kb);
        if (!ok && !DRV_IS_RAM_CODE(dst)) {
            actual = DRV_RAM_CODE(dst);
            ok = fs_ramdisk_unmount(actual, &kb);
        }
        if (ok) {
            ramdisk_put_drv(actual);
            vga_shell_puts(": unmounted (");
            vga_shell_put_u32(kb);
            vga_shell_puts(" KB freed)\n");
        } else {
            ramdisk_put_drv(dst);
            vga_shell_puts(": is not a mounted RAM disk\n");
        }
        return;
    }

    /* Shorthand: RAMDISK <src> <dst> (e.g. RAMDISK A A -> AR:, RAMDISK Z Z -> ZR:, RAMDISK A R -> R:) */
    if (ramdisk_next_word(&p, tok1, sizeof(tok1)) && !ramdisk_next_word(&p, extra, sizeof(extra))) {
        ramdisk_do_mount(sub, tok1);
        return;
    }

    ramdisk_print_usage();
}

typedef int (*setup2_entry_fn)(const OsHostApi *host, const char *args);

static bool launch_setup2_sys(const char *args) {
    void *base_alloc = NULL;
    void *entry_ptr  = NULL;
    uint32_t total_bytes = 0U;
    if (!fs_load_sys_module_reloc(BFFS_DIR_SYSTEM, "SETUP2", "SYS", TID_KERNEL,
                                  &base_alloc, &total_bytes, &entry_ptr)) {
        return false;
    }
    uint8_t prev_priv = sched_current_priv();
    sched_set_current_priv(PRIV_KERNEL);
    int rc = ((setup2_entry_fn)entry_ptr)(&s_os_host, args);
    sched_set_current_priv(prev_priv);
    kfree(base_alloc);
    return rc == 0;
}

bool launch_setup2_maintenance(uint8_t dev_id) {
    const char *arg = (dev_id == DEV_FLOPPY_B) ? "MAINT B" : "MAINT A";
    void *base_alloc = NULL;
    void *entry_ptr  = NULL;
    uint32_t total_bytes = 0U;
    if (fs_load_sys_module_reloc_floppy(dev_id, "SETUP2", "SYS", TID_KERNEL,
                                        &base_alloc, &total_bytes, &entry_ptr)) {
        uint8_t prev_priv = sched_current_priv();
        sched_set_current_priv(PRIV_KERNEL);
        int rc = ((setup2_entry_fn)entry_ptr)(&s_os_host, arg);
        sched_set_current_priv(prev_priv);
        kfree(base_alloc);
        return rc == 0;
    }
    return launch_setup2_sys(arg);
}

static void launch_os_sys(void) {
    OsHostApi *oh = &s_os_host;
    oh->abi_version                 = SYS1_ABI_VER;
    oh->pak_reg                     = bf64_pak_registry();
    oh->boot_info                   = &g_boot_info;
    oh->vm_opt_mode                 = &g_vm_opt_mode;
    oh->shell_mode                  = &g_shell_mode;
    oh->cur_drive                   = &g_cur_drive;
    oh->cur_dir_path                = g_cur_dir_path;
    oh->vga_init_shell              = vga_init_shell;
    oh->vga_print_shell_banner      = vga_print_shell_banner;
    oh->vga_shell_reset_attr        = vga_shell_reset_attr;
    oh->vga_shell_put_u32           = vga_shell_put_u32;
    oh->vga_shell_backspace         = vga_shell_backspace;
    oh->ata_rescan                  = ata_rescan;
    oh->fs_letter_to_dev_id         = fs_letter_to_dev_id;
    oh->fs_probe_drive              = fs_probe_drive;
    oh->fs_save_os_cfg              = fs_save_os_cfg;
    oh->fs_format_drive             = fs_format_drive;
    oh->fs_defrag_drive             = fs_defrag_drive;
    oh->fs_migrate_bf64fs_to_bffs   = fs_migrate_bf64fs_to_bffs;
    oh->fs_read_raw_sector          = fs_read_raw_sector;
    oh->fs_blk_read                 = fs_blk_read;
    oh->cmd_dir_all                 = cmd_dir_all;
    oh->cmd_dir_path                = cmd_dir_path;
    oh->cmd_cd_path                 = cmd_cd_path;
    oh->cmd_mkdir                   = cmd_mkdir;
    oh->cmd_rmdir                   = cmd_rmdir;
    oh->cmd_del_file                = cmd_del_file;
    oh->cmd_rename_file             = cmd_rename_file;
    oh->cmd_run_file                = cmd_run_file;
    oh->cmd_bf_run_file             = cmd_bf_run_file;
    oh->fs_try_exec_direct          = fs_try_exec_direct;
    oh->cmd_paks                    = cmd_paks;
    oh->bf_launch_shell             = bf_launch_shell;
    oh->edit_launch                 = edit_launch;
    oh->app_launch_bf64app          = app_launch_bf64app;
    oh->sys_reboot                  = sys_reboot;
    oh->sys_shutdown                = sys_shutdown;
    oh->sys_chainload_rm16          = sys_chainload_rm16;
    oh->k_delay_ms                  = k_delay_ms;
    oh->pak_drive_slot_to_dev_id    = pak_drive_slot_to_dev_id;
    oh->pak_format_drive_summary    = pak_format_drive_summary;
    oh->tui_set_bar_label           = tui_set_bar_label;
    oh->kheap_stats                 = kheap_stats;
    oh->cur_vt                      = sched_current_vt;
    oh->get_cur_drive               = cur_drive_get;
    oh->get_cur_dir_path            = cur_dir_path_get;
    oh->cur_priv                    = sched_current_priv;
    oh->set_priv                    = sched_set_current_priv;
    oh->get_ticks                   = get_ticks_fn;
    oh->cmd_tasks                   = cmd_tasks;
    oh->cmd_kill                    = cmd_kill;
    oh->cmd_bg                      = cmd_bg;
    oh->run_child_task              = os_run_child_task;
    oh->fs_vol_get_ro               = fs_vol_get_ro;
    oh->fs_vol_set_ro               = fs_vol_set_ro;
    oh->active_vt                   = vga_active_vt;
    oh->vga_vt_puts                 = vga_vt_puts;
    oh->vt_has_term                 = sched_vt_has_term;
    oh->spawn_vt_term               = sched_spawn_vt_term;
    oh->sched_yield                 = sched_yield;
    oh->fs_load_sys_module          = fs_load_sys_module;
    oh->register_vt_launcher        = sched_register_vt_launcher;
    oh->tid_alive                   = sched_tid_alive;
    oh->os_svc_slot                 = &s_os_svc;
    oh->fs_path_get                 = fs_path_get;
    oh->fs_path_set                 = fs_path_set;
    oh->fs_path_reset               = fs_path_reset;
    oh->set_os_exit_reason          = sched_set_os_exit_reason;
    oh->fs_set_shutdown_state       = fs_set_shutdown_state;
    oh->cmd_app                     = cmd_app;
    oh->cmd_install                 = cmd_install;
    oh->cmd_uninstall               = cmd_uninstall;
    oh->fs_list_dir                 = fs_list_dir;
    oh->fs_copy_file                = fs_copy_file;
    oh->fs_move_file                = fs_move_file;
    oh->fs_apps_list_entries        = fs_apps_list_entries;
    oh->fs_apps_find_by_ext         = fs_apps_find_by_ext;
    oh->sched_snapshot              = sched_snapshot;
    oh->sched_kill_tid              = sched_kill;
    oh->kbd_try_getkey              = kbd_try_getkey;
    oh->basic_opt_mode              = &g_basic_opt_mode;
    oh->fs_read_raw_file            = fs_read_raw_file;
    oh->fs_write_raw_file           = fs_write_raw_file;
    oh->vga_set_bios_mode           = sys_vga_bios_mode;
    oh->sched_current_tid           = sched_current_tid;
    oh->sched_check_unresponsive    = sched_check_unresponsive;
    oh->fs_bg_prefetch_dir          = fs_bg_prefetch_dir;
    oh->fs_bg_request_flush         = fs_bg_request_flush;
    oh->fs_bg_write_file            = fs_bg_write_file;
    oh->fs_bg_cache_stats           = fs_bg_cache_stats;
    oh->sched_sleep_ticks           = sched_sleep_ticks;
    oh->vga12_full_copy             = &g_vga12_full_copy;
    oh->rtc_read                    = rtc_read;
    oh->cmd_ramdisk                 = cmd_ramdisk;
    oh->shell_attr                  = &g_shell_attr;
    oh->fs_set_setup_stage          = fs_set_setup_stage;
    oh->fs_probe_setup_floppy       = fs_probe_setup_floppy;
    oh->fs_detect_installed_ver     = fs_detect_installed_ver;
    oh->fs_pkg_load_from_c          = fs_pkg_load_from_c;
    oh->fs_pkg_load_from_floppy     = fs_pkg_load_from_floppy;
    oh->fs_pkg_extract_entry        = fs_pkg_extract_entry;
    oh->fs_maint_update_kernel_from_floppy = fs_maint_update_kernel_from_floppy;
    oh->fs_delete_system_file       = fs_delete_system_file;
    oh->launch_setup2_maint         = launch_setup2_maintenance;
    oh->fs_stage_update_from_floppy = fs_stage_update_from_floppy;
    oh->fs_uninstall_hdd            = fs_uninstall_hdd;

    /* Stage 2 Setup (first HDD boot after Stage 1) or Stage 3 Offline Update (first reboot after staging) */
    uint8_t setup_stg = fs_get_setup_stage();
    if (setup_stg == SETUP_STAGE_INSTALL) {
        if (!launch_setup2_sys("STAGE2")) {
            boot_halt_error("FATAL: Stage 2 Setup (C:\\SYSTEM\\SETUP2.SYS) failed. Boot Setup floppy to repair.");
        }
        fs_load_os_cfg();
    } else if (setup_stg == SETUP_STAGE_UPDATE) {
        if (!launch_setup2_sys("UPDATE")) {
            boot_halt_error("FATAL: Update application (C:\\SYSTEM\\SETUP2.SYS) failed. Boot Setup floppy to repair.");
        }
        /* Second reboot to boot cleanly into the newly applied OS */
        fs_set_shutdown_state(SHUTDOWN_CLEAN);
        sys_reboot();
    }

    /* Detect previous abnormal shutdown (power loss, panic, OS.SYS kill/fault) and arm dirty flag */
    uint8_t prev_shutdown = fs_get_shutdown_state();
    fs_set_shutdown_state(SHUTDOWN_DIRTY_POWER);
    if (prev_shutdown != SHUTDOWN_CLEAN) {
        show_abnormal_shutdown_notice(prev_shutdown);
    }

    void *os_ep = NULL;
    if (!fs_load_sys_module(BFFS_DIR_SYSTEM, "OS", "SYS", OS_SYS_LOAD_ADDR, OS_SYS_MAX_BYTES, &os_ep)) {
        boot_halt_error("FATAL: Missing or invalid C:\\SYSTEM\\OS.SYS. Boot Setup floppy to repair.");
    }
    (void)fs_inuse_acquire_sys(BFFS_DIR_SYSTEM, "KERNEL", "SYS");
    s_os_entry = (os_sys_main_fn)os_ep;
    s_os_svc   = NULL;

    /* Initialize 4 virtual monitors; spawn OS.SYS daemon (TID 1) which loads & owns TERMINAL.SYS */
    vga_vc_init();
    sched_set_daemon_managed(true);
    if (sched_spawn(BF64_OS_FILENAME, os_daemon_entry, NULL, 0xFFU, 0U, 2U, PRIV_SYSTEM) >= 0) {
        fs_bg_cache_start();
        sched_start_multitasking();
        os_handle_exit_and_reboot(sched_get_os_exit_reason());
    }

    /* Fallback if low RAM prevented spawning multitasking stacks */
    vga_set_boot_direct(true);
    exc_set_context(TID_OS, BF64_OS_FILENAME);
    s_os_entry(&s_os_host);
    os_handle_exit_and_reboot(sched_get_os_exit_reason() ? sched_get_os_exit_reason() : OS_EXIT_NORMAL);
}

/* --- Kernel Entry Point --- */

void kernel_main(BootInfo *bi) {
    /* Enable native x87 FPU (clear EM/TS, set MP/NE) for floating-point math */
    {
        uint32_t cr0 = 0;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        cr0 = (cr0 & ~((1U << 2) | (1U << 3))) | (1U << 1) | (1U << 5);
        __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
        __asm__ volatile("fninit");
    }
    if (bi) g_boot_info = *bi;
    g_cur_drive = 'C';
    g_cur_dir_id = 0;
    g_cur_dir_path[0] = '\\';
    g_cur_dir_path[1] = 0;

    idt_init();
    kheap_init_from_bootinfo();
    sched_init();
    kbd_flush();
    mouse_init();
    ata_init();
    audio_init();
    fs_inuse_init();
    pak_registry_init();

    bool floppy_boot = (g_boot_info.boot_drive < 0x80);
    run_boot_post(floppy_boot);

    if (floppy_boot) {
        launch_setup_sys();
    } else {
        launch_os_sys();
    }
}
