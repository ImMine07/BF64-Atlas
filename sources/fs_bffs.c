#include "fs_internal.h"

/* =========================================================================
 * BFFS v1 & Legacy BF64FS v2 (Read-Only + Migration) File System Engine
 *   - BFFS v1: 4 KB clusters (8 sectors), 24-char filenames, linked-list
 *     cluster allocation (Next-Cluster Table), Unified System + Data HDD
 *   - BF64FS v2: Read-only compatibility (DIR / LOAD / Probe) + in-place
 *     migration to BFFS (Setup Upgrade & Shell CONVERT X:)
 * ========================================================================= */

uint8_t fs_sec_buf[512];
uint8_t fs_slot_buf[16384];
static bool s_vol_ro_temp[MAX_ALL_DRIVES];

/* 1-sector Next-Cluster Table (FAT) cache for fast linked-list traversal */
static uint8_t  s_fat_sec[512];
static uint8_t  s_fat_dev   = 0xFF;
static uint32_t s_fat_lba   = 0xFFFFFFFFU;
static bool     s_fat_dirty = false;

/* Generic A-Z RAM Disk table (mounted via RAMDISK MOUNT <src> <dst>) */
typedef struct {
    uint8_t *img;
    uint32_t sectors;
    uint8_t  dev_id;
    uint8_t  fs_type;
    char     src_ltr;
    bool     mounted;
} RamDiskSlot;

static RamDiskSlot s_ramdisks[MAX_RAMDISKS];

static RamDiskSlot *ramdisk_find_by_dev(uint8_t dev_id) {
    for (uint32_t i = 0; i < MAX_RAMDISKS; i++) {
        if (s_ramdisks[i].mounted && s_ramdisks[i].img && s_ramdisks[i].dev_id == dev_id) {
            return &s_ramdisks[i];
        }
    }
    return NULL;
}

bool fs_letter_to_dev_id(char ltr, uint8_t *out_dev) {
    if (DRV_IS_RAM_CODE(ltr)) {
        *out_dev = (uint8_t)(DEV_RAM_BASE + (uint8_t)(DRV_RAM_BASE_LTR(ltr) - 'A'));
        return true;
    }
    ltr = k_toupper(ltr);
    if (ltr == 'A') { *out_dev = DEV_FLOPPY_A; return true; }
    if (ltr == 'B') { *out_dev = DEV_FLOPPY_B; return true; }
    if (ltr >= 'C' && ltr <= 'Z') { *out_dev = (uint8_t)(ltr - 'C'); return true; }
    return false;
}

char fs_dev_id_to_letter(uint8_t dev_id) {
    if (dev_id == DEV_FLOPPY_A) return 'A';
    if (dev_id == DEV_FLOPPY_B) return 'B';
    if (dev_id >= DEV_RAM_BASE && dev_id < MAX_ALL_DRIVES) {
        return DRV_RAM_CODE((char)('A' + (dev_id - DEV_RAM_BASE)));
    }
    if (dev_id < MAX_ATA_DRIVES) return (char)('C' + dev_id);
    return '?';
}

static void put_drive_label(char ltr) {
    if (DRV_IS_RAM_CODE(ltr)) {
        vga_shell_putchar(DRV_RAM_BASE_LTR(ltr));
        vga_shell_putchar('R');
        return;
    }
    vga_shell_putchar(ltr);
}

static bool parse_drive_prefix_str(const char *s, uint8_t *out_dev, uint32_t *out_skip) {
    if (!s || !s[0]) return false;
    char c0 = k_toupper(s[0]);
    if (c0 >= 'A' && c0 <= 'Z' && s[1] && k_toupper(s[1]) == 'R' && s[2] == ':') {
        *out_dev = (uint8_t)(DEV_RAM_BASE + (uint8_t)(c0 - 'A'));
        if (out_skip) *out_skip = 3U;
        return true;
    }
    if (s[1] == ':') {
        if (!fs_letter_to_dev_id(s[0], out_dev)) return false;
        if (out_skip) *out_skip = 2U;
        return true;
    }
    return false;
}

static bool blk_identify(uint8_t dev_id, uint32_t *out_secs) {
    RamDiskSlot *rd = ramdisk_find_by_dev(dev_id);
    if (rd) {
        if (out_secs) *out_secs = rd->sectors;
        return true;
    }
    if (dev_id < MAX_ATA_DRIVES) return ata_identify(dev_id, out_secs);
    if (dev_id == DEV_FLOPPY_A)  return fdc_probe(0, out_secs);
    if (dev_id == DEV_FLOPPY_B)  return fdc_probe(1, out_secs);
    return false;
}

bool fs_blk_read(uint8_t dev_id, uint32_t lba, uint8_t cnt, void *buf) {
    sched_heartbeat();
    RamDiskSlot *rd = ramdisk_find_by_dev(dev_id);
    if (rd) {
        if (cnt == 0 || lba >= rd->sectors || (uint32_t)cnt > rd->sectors - lba) return false;
        k_memcpy(buf, rd->img + lba * 512U, (uint32_t)cnt * 512U);
        return true;
    }
    if (dev_id < MAX_ATA_DRIVES) return ata_read_sectors(dev_id, lba, cnt, buf);
    if (dev_id == DEV_FLOPPY_A)  return fdc_read_sectors(0, lba, cnt, buf);
    if (dev_id == DEV_FLOPPY_B)  return fdc_read_sectors(1, lba, cnt, buf);
    return false;
}

bool fs_blk_write(uint8_t dev_id, uint32_t lba, uint8_t cnt, const void *buf) {
    sched_heartbeat();
    RamDiskSlot *rd = ramdisk_find_by_dev(dev_id);
    if (rd) {
        if (cnt == 0 || lba >= rd->sectors || (uint32_t)cnt > rd->sectors - lba) return false;
        k_memcpy(rd->img + lba * 512U, buf, (uint32_t)cnt * 512U);
        return true;
    }
    if (dev_id < MAX_ATA_DRIVES) return ata_write_sectors(dev_id, lba, cnt, buf);
    if (dev_id == DEV_FLOPPY_A || dev_id == DEV_FLOPPY_B) {
        uint8_t f = (uint8_t)(dev_id - DEV_FLOPPY_A);
        if (fdc_is_write_protected(f)) return false;
        return fdc_write_sectors(f, lba, cnt, buf);
    }
    return false;
}

void fs_blk_flush(uint8_t dev_id) {
    if (dev_id < MAX_ATA_DRIVES) ata_flush(dev_id);
}

bool fs_read_raw_sector(uint8_t dev_id, uint32_t lba, void *buf) {
    return fs_blk_read(dev_id, lba, 1, buf);
}

/* --- Superblock & Media Signatures --- */

bool fs_is_bf64_superblock(const uint8_t *buf) {
    return buf[0] == 'B' && buf[1] == 'F' && buf[2] == '6' && buf[3] == '4' &&
           buf[4] == 2 && pak_rd16(buf + 16) > 0;
}

bool fs_is_bffs_superblock(const uint8_t *buf) {
    return buf[0] == 'B' && buf[1] == 'F' && buf[2] == 'F' && buf[3] == 'S' &&
           buf[4] == 1 && pak_rd32(buf + 0x28) > 0 &&
           pak_rd16(buf + 0x2E) == BFFS_CLUSTER_SECS;
}

static bool is_bf64exec_sector(const uint8_t *buf) {
    return k_memcmp(buf + 3, "bf64exec", 8) == 0 && pak_rd16(buf + 0x1FE) == 0xAA55;
}

static bool is_bf64app_sector(const uint8_t *buf) {
    return k_memcmp(buf + 3, BF64_APP_SIG, 8) == 0;
}

/* --- BFFS FAT (Next-Cluster Linked-List Table) Cache --- */

void bffs_fat_invalidate(void) {
    s_fat_dev   = 0xFF;
    s_fat_lba   = 0xFFFFFFFFU;
    s_fat_dirty = false;
}

static bool bffs_fat_flush(void) {
    if (!s_fat_dirty || s_fat_dev == 0xFF) return true;
    if (!fs_blk_write(s_fat_dev, s_fat_lba, 1, s_fat_sec)) return false;
    s_fat_dirty = false;
    return true;
}

static bool bffs_fat_load(uint8_t dev_id, uint32_t lba) {
    if (s_fat_dev == dev_id && s_fat_lba == lba) return true;
    if (!bffs_fat_flush()) return false;
    if (!fs_blk_read(dev_id, lba, 1, s_fat_sec)) {
        bffs_fat_invalidate();
        return false;
    }
    s_fat_dev = dev_id;
    s_fat_lba = lba;
    s_fat_dirty = false;
    return true;
}

static bool bffs_fat_get(uint8_t dev_id, uint32_t fat_lba, uint32_t cl, uint32_t *out) {
    if (!bffs_fat_load(dev_id, fat_lba + (cl >> 7))) return false;
    *out = pak_rd32(s_fat_sec + ((cl & 127U) << 2));
    return true;
}

static bool bffs_fat_set(uint8_t dev_id, uint32_t fat_lba, uint32_t cl, uint32_t val) {
    if (!bffs_fat_load(dev_id, fat_lba + (cl >> 7))) return false;
    pak_wr32(s_fat_sec + ((cl & 127U) << 2), val);
    s_fat_dirty = true;
    return true;
}

/* --- Volume Discovery & Probing --- */

static uint32_t find_volume_base_lba(uint8_t dev_id, bool *out_bf64exec, bool *out_bf64app, char *out_title33) {
    if (out_bf64exec) *out_bf64exec = false;
    if (out_bf64app)  *out_bf64app  = false;
    if (!fs_blk_read(dev_id, 0, 1, fs_sec_buf)) return 0xFFFFFFFFU;
    if (is_bf64app_sector(fs_sec_buf)) {
        if (out_bf64app) *out_bf64app = true;
        if (out_title33) {
            const Bf64AppHeader *hdr = (const Bf64AppHeader *)(const void *)fs_sec_buf;
            k_memcpy(out_title33, hdr->title, 32);
            out_title33[32] = 0;
        }
        return 0;
    }
    if (is_bf64exec_sector(fs_sec_buf)) {
        if (out_bf64exec) *out_bf64exec = true;
        return 0;
    }
    if (fs_is_bffs_superblock(fs_sec_buf) || fs_is_bf64_superblock(fs_sec_buf)) return 0;

    if (dev_id < MAX_ATA_DRIVES && pak_rd16(fs_sec_buf + 0x1FE) == 0xAA55) {
        /* Pure Unified BFFS Disk: Single Partition 1 (type 0xBF, no P2, SB @ p1) */
        if (fs_sec_buf[0x1BE + 4] == 0xBF && fs_sec_buf[0x1CE + 4] == 0) {
            uint32_t p1 = pak_rd32(fs_sec_buf + 0x1BE + 8);
            if (p1 > 0) return p1;
        }
        /* Legacy 2-Partition HDD: Partition 2 (type 0xBF) */
        if (fs_sec_buf[0x1CE + 4] == 0xBF) {
            uint32_t p2 = pak_rd32(fs_sec_buf + 0x1CE + 8);
            if (p2 > 0) return p2;
        }
    }
    return 0;
}

static bool probe_bf64_count_cb(uint16_t slot, const uint8_t *ent, uint32_t dsec,
                                const uint8_t *sec512, void *ctx) {
    (void)slot; (void)dsec; (void)sec512;
    uint16_t *used = (uint16_t *)ctx;
    if (ent[0] == 1) (*used)++;
    return true;
}

const char *fs_get_ext(const char *name) {
    if (!name || !name[0]) return NULL;
    const char *last_dot = NULL;
    for (const char *p = name; *p; p++) {
        if (*p == '.') last_dot = p;
    }
    if (!last_dot || last_dot == name || last_dot[1] == 0) return NULL;
    return last_dot + 1;
}

bool fs_split_name_ext(const char *full, char out_base[25], char out_ext[9]) {
    if (!full || !full[0]) return false;
    const char *ext = fs_get_ext(full);
    size_t blen = 0, elen = 0;
    if (ext) {
        blen = (size_t)((ext - 1) - full);
        elen = k_strlen(ext);
    } else {
        blen = k_strlen(full);
        elen = 0;
    }
    if (blen == 0 || blen > BFFS_NAME_MAX || elen > BFFS_EXT_MAX) return false;
    for (size_t i = 0; i < blen; i++) out_base[i] = k_toupper(full[i]);
    out_base[blen] = 0;
    for (size_t i = 0; i < elen; i++) out_ext[i] = k_toupper(ext[i]);
    out_ext[elen] = 0;
    return true;
}

static bool is_sys_name_ext(const char *base, const char *ext) {
    if (k_strcasecmp(ext, BFFS_SYS_EXT) != 0) return false;
    return k_strcasecmp(base, BFFS_SYS_BASE) == 0 || k_strcasecmp(base, BFFS_LEGACY_SYS_BASE) == 0;
}

static void bffs_extract_name_ext(const uint8_t *ent, char out_base[25], char out_ext[9]) {
    char raw_n[25], raw_e[9];
    k_memcpy(raw_n, ent + 0x10, BFFS_NAME_MAX);
    raw_n[BFFS_NAME_MAX] = 0;
    k_memcpy(raw_e, ent + 0x28, BFFS_EXT_MAX);
    raw_e[BFFS_EXT_MAX] = 0;
    for (int i = (int)BFFS_NAME_MAX - 1; i >= 0 && (raw_n[i] == 0 || raw_n[i] == ' '); i--) raw_n[i] = 0;
    for (int i = (int)BFFS_EXT_MAX  - 1; i >= 0 && (raw_e[i] == 0 || raw_e[i] == ' '); i--) raw_e[i] = 0;
    if (raw_e[0] == 0 && fs_get_ext(raw_n) != NULL) {
        if (fs_split_name_ext(raw_n, out_base, out_ext)) return;
    }
    k_memcpy(out_base, raw_n, 25);
    k_memcpy(out_ext, raw_e, 9);
}

static void bffs_store_name_ext(uint8_t *ent, const char *base, const char *ext) {
    k_memset(ent + 0x10, 0, BFFS_NAME_MAX);
    k_memset(ent + 0x28, 0, BFFS_EXT_MAX);
    size_t blen = k_strlen(base);
    if (blen > BFFS_NAME_MAX) blen = BFFS_NAME_MAX;
    k_memcpy(ent + 0x10, base, blen);
    if (ext && ext[0]) {
        size_t elen = k_strlen(ext);
        if (elen > BFFS_EXT_MAX) elen = BFFS_EXT_MAX;
        k_memcpy(ent + 0x28, ext, elen);
    }
}

static bool bffs_scan_counts(const DriveInfo *di, uint16_t *out_files, uint32_t *out_clusters) {
    uint16_t files = 0;
    uint32_t cl_used = 0;
    uint8_t *dbuf = pak_dir_buf();
    if (!dbuf) return false;
    uint32_t dsec = 0;
    while (dsec < di->dir_secs) {
        uint32_t rem = di->dir_secs - dsec;
        uint8_t max_b = (di->ata_idx >= MAX_ATA_DRIVES) ? 8 : 32;
        uint8_t cnt = (rem > max_b) ? max_b : (uint8_t)rem;
        if (!fs_blk_read(di->ata_idx, di->dir_lba + dsec, cnt, dbuf)) return false;
        uint32_t ents = (uint32_t)cnt * 8U;
        for (uint32_t i = 0; i < ents; i++) {
            const uint8_t *ent = dbuf + i * BFFS_DIR_ENT_SIZE;
            if (ent[0] == 1) {
                files++;
                cl_used += pak_rd32(ent + 0x0C);
            }
        }
        dsec += cnt;
    }
    if (out_files) *out_files = files;
    if (out_clusters) *out_clusters = cl_used;
    return true;
}

bool fs_probe_drive(uint8_t dev_id, DriveInfo *out) {
    sched_lock();
    k_memset(out, 0, sizeof(*out));
    if (dev_id >= MAX_ALL_DRIVES) { sched_unlock(); return false; }
    out->ata_idx    = dev_id;
    out->letter     = fs_dev_id_to_letter(dev_id);
    out->is_ramdisk = (ramdisk_find_by_dev(dev_id) != NULL);
    out->is_floppy  = (!out->is_ramdisk) && (dev_id == DEV_FLOPPY_A || dev_id == DEV_FLOPPY_B);

    uint32_t secs = 0;
    if (!blk_identify(dev_id, &secs)) { sched_unlock(); return false; }
    out->present       = true;
    out->total_sectors = secs;
    if (out->is_floppy) {
        out->hw_ro = fdc_is_write_protected((uint8_t)(dev_id - DEV_FLOPPY_A));
    }
    out->sw_ro = s_vol_ro_temp[dev_id];

    bool is_exec = false, is_app = false;
    uint32_t base = find_volume_base_lba(dev_id, &is_exec, &is_app, out->app_title);
    if (base == 0xFFFFFFFFU) { sched_unlock(); return true; }
    out->base_lba    = base;
    out->is_bf64exec = is_exec;
    out->is_bf64app  = is_app;
    if (is_exec || is_app) {
        out->sw_ro = true;
        sched_unlock();
        return true;
    }

    if (!fs_blk_read(dev_id, base, 1, fs_sec_buf)) { sched_unlock(); return true; }

    if (fs_is_bffs_superblock(fs_sec_buf)) {
        uint32_t fat_lba  = pak_rd32(fs_sec_buf + 0x14);
        uint32_t fat_secs = pak_rd32(fs_sec_buf + 0x18);
        uint32_t dir_lba  = pak_rd32(fs_sec_buf + 0x1C);
        uint32_t dir_secs = pak_rd32(fs_sec_buf + 0x20);
        uint32_t data_lba = pak_rd32(fs_sec_buf + 0x24);
        uint32_t tot_cl   = pak_rd32(fs_sec_buf + 0x28);
        uint16_t max_sl   = pak_rd16(fs_sec_buf + 0x2C);
        if (fat_secs == 0 || dir_secs == 0 || max_sl == 0 ||
            fat_lba <= base || dir_lba < fat_lba + fat_secs ||
            data_lba < dir_lba + dir_secs || data_lba > secs ||
            tot_cl > (secs - data_lba) / BFFS_CLUSTER_SECS) {
            sched_unlock();
            return true;
        }
        out->formatted      = true;
        out->fs_type        = FS_BFFS;
        out->unified_sys    = (fs_sec_buf[7] & BFFS_FLAG_UNIFIED) != 0;
        if (fs_sec_buf[7] & BFFS_FLAG_RO) out->sw_ro = true;
        out->fat_lba        = fat_lba;
        out->fat_secs       = fat_secs;
        out->dir_lba        = dir_lba;
        out->dir_secs       = dir_secs;
        out->data_lba       = data_lba;
        out->total_clusters = tot_cl;
        out->max_slots      = max_sl;
        (void)bffs_scan_counts(out, &out->used_slots, &out->used_clusters);
        sched_unlock();
        return true;
    }

    if (fs_is_bf64_superblock(fs_sec_buf)) {
        out->formatted = true;
        out->fs_type   = FS_BF64FS;
        out->sw_ro     = true;
        out->data_lba  = pak_rd32(fs_sec_buf + 12);
        out->max_slots = pak_rd16(fs_sec_buf + 16);
        uint16_t used = 0;
        (void)pak_dir_scan(dev_id, base, out->max_slots, false, probe_bf64_count_cb, &used);
        out->used_slots = used;
        sched_unlock();
        return true;
    }

    sched_unlock();
    return true;
}

uint8_t fs_vol_get_ro(uint8_t dev_id) {
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di)) return 0;
    if (di.hw_ro) return 2;
    if (di.sw_ro || di.is_bf64exec || di.is_bf64app || (di.formatted && di.fs_type == FS_BF64FS)) return 1;
    return 0;
}

int fs_vol_set_ro(uint8_t dev_id, bool ro, bool temp_only) {
    if (dev_id >= MAX_ALL_DRIVES) return BF64_ERR_INVALID;
    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.present) { sched_unlock(); return BF64_ERR_NOT_FOUND; }
    if (di.hw_ro) { sched_unlock(); return BF64_ERR_HW_RO; }
    if (temp_only) {
        s_vol_ro_temp[dev_id] = ro;
        sched_unlock();
        return BF64_OK;
    }
    if (!di.formatted || di.fs_type != FS_BFFS) { sched_unlock(); return BF64_ERR_RO; }
    if (!fs_blk_read(dev_id, di.base_lba, 1, fs_sec_buf)) { sched_unlock(); return BF64_ERR_IO; }
    if (ro) fs_sec_buf[7] |= BFFS_FLAG_RO;
    else    fs_sec_buf[7] &= (uint8_t)~BFFS_FLAG_RO;
    if (!fs_blk_write(dev_id, di.base_lba, 1, fs_sec_buf)) { sched_unlock(); return BF64_ERR_IO; }
    fs_blk_flush(dev_id);
    s_vol_ro_temp[dev_id] = ro;
    sched_unlock();
    return BF64_OK;
}

#define BFFS_SB_PATH_OFF 0x80U

static char s_exec_path[BF64_PATH_MAX_LEN] = BF64_DEFAULT_PATH;

const char *fs_path_get(void) {
    return s_exec_path;
}

void fs_path_reset(void) {
    const char *def = BF64_DEFAULT_PATH;
    size_t n = k_strlen(def);
    if (n >= BF64_PATH_MAX_LEN) n = BF64_PATH_MAX_LEN - 1U;
    k_memcpy(s_exec_path, def, n);
    s_exec_path[n] = 0;
    fs_save_os_cfg();
}

bool fs_path_set(const char *new_path) {
    if (!new_path) return false;
    const char *p = pak_skip_spaces(new_path);
    size_t len = k_strlen(p);
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
    if (len == 0 || len >= BF64_PATH_MAX_LEN) return false;

    char tmp[BF64_PATH_MAX_LEN];
    for (size_t i = 0; i < len; i++) {
        char c = p[i];
        if (c < 0x20 || c > 0x7E) return false;
        if (c == '/') c = '\\';
        tmp[i] = k_toupper(c);
    }
    tmp[len] = 0;
    k_memcpy(s_exec_path, tmp, len + 1U);
    fs_save_os_cfg();
    return true;
}

#define BFFS_SB_BASIC_OPT_OFF   0x100U
#define BFFS_SB_VGA12_FULL_OFF  0x101U
#define BFFS_SB_SHELL_ATTR_OFF  0x102U
#define BFFS_SB_SETUP_STAGE_OFF 0x103U

void fs_load_os_cfg(void) {
    sched_lock();
    g_vm_opt_mode     = 0;
    g_basic_opt_mode  = 0;
    g_vga12_full_copy = 1;
    g_shell_mode      = 0;
    g_shell_attr      = 0;
    {
        const char *def = BF64_DEFAULT_PATH;
        size_t dn = k_strlen(def);
        k_memcpy(s_exec_path, def, dn + 1U);
    }
    uint32_t secs = 0;
    if (!ata_identify(0, &secs)) { sched_unlock(); return; }
    uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
    if (base == 0xFFFFFFFFU) { sched_unlock(); return; }
    if (!ata_read_sectors(0, base, 1, fs_sec_buf)) { sched_unlock(); return; }
    if (!fs_is_bffs_superblock(fs_sec_buf) && !fs_is_bf64_superblock(fs_sec_buf)) { sched_unlock(); return; }
    if (fs_sec_buf[5] == 1) g_vm_opt_mode = 1;
    if (fs_sec_buf[6] == 1) g_shell_mode  = 1;
    if (fs_is_bffs_superblock(fs_sec_buf) && fs_sec_buf[BFFS_SB_BASIC_OPT_OFF] == 1) g_basic_opt_mode = 1;
    if (fs_is_bffs_superblock(fs_sec_buf) && fs_sec_buf[BFFS_SB_VGA12_FULL_OFF] == 2) g_vga12_full_copy = 0;
    if (fs_is_bffs_superblock(fs_sec_buf)) {
        uint8_t sa = fs_sec_buf[BFFS_SB_SHELL_ATTR_OFF];
        if (sa != 0U && ((sa >> 4) & 0x07U) != (sa & 0x0FU)) g_shell_attr = (uint8_t)(sa & 0x7FU);
    }
    if (fs_is_bffs_superblock(fs_sec_buf) && fs_sec_buf[BFFS_SB_PATH_OFF] >= 0x21 &&
        fs_sec_buf[BFFS_SB_PATH_OFF] <= 0x7E) {
        size_t i = 0;
        while (i < BF64_PATH_MAX_LEN - 1U && fs_sec_buf[BFFS_SB_PATH_OFF + i] >= 0x20 &&
               fs_sec_buf[BFFS_SB_PATH_OFF + i] <= 0x7E) {
            s_exec_path[i] = (char)fs_sec_buf[BFFS_SB_PATH_OFF + i];
            i++;
        }
        s_exec_path[i] = 0;
    }
    sched_unlock();
}

void fs_save_os_cfg(void) {
    sched_lock();
    uint32_t secs = 0;
    if (!ata_identify(0, &secs)) { sched_unlock(); return; }
    uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
    if (base == 0xFFFFFFFFU) { sched_unlock(); return; }
    if (!ata_read_sectors(0, base, 1, fs_sec_buf)) { sched_unlock(); return; }
    if (!fs_is_bffs_superblock(fs_sec_buf)) { sched_unlock(); return; } /* Legacy BF64FS is read-only */
    fs_sec_buf[5] = g_vm_opt_mode;
    fs_sec_buf[6] = g_shell_mode;
    fs_sec_buf[BFFS_SB_BASIC_OPT_OFF]  = g_basic_opt_mode;
    fs_sec_buf[BFFS_SB_VGA12_FULL_OFF] = g_vga12_full_copy ? 1U : 2U;
    fs_sec_buf[BFFS_SB_SHELL_ATTR_OFF] = (uint8_t)(g_shell_attr & 0x7FU);
    k_memset(fs_sec_buf + BFFS_SB_PATH_OFF, 0, BF64_PATH_MAX_LEN);
    size_t plen = k_strlen(s_exec_path);
    if (plen >= BF64_PATH_MAX_LEN) plen = BF64_PATH_MAX_LEN - 1U;
    k_memcpy(fs_sec_buf + BFFS_SB_PATH_OFF, s_exec_path, plen);
    if (ata_write_sectors(0, base, 1, fs_sec_buf)) ata_flush(0);
    sched_unlock();
}

uint8_t fs_get_setup_stage(void) {
    sched_lock();
    uint8_t st = 0;
    uint32_t secs = 0;
    if (ata_identify(0, &secs)) {
        uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
        if (base != 0xFFFFFFFFU && ata_read_sectors(0, base, 1, fs_sec_buf) &&
            fs_is_bffs_superblock(fs_sec_buf)) {
            st = fs_sec_buf[BFFS_SB_SETUP_STAGE_OFF];
        }
    }
    sched_unlock();
    return st;
}

void fs_set_setup_stage(uint8_t stage) {
    sched_lock();
    uint32_t secs = 0;
    if (ata_identify(0, &secs)) {
        uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
        if (base != 0xFFFFFFFFU && ata_read_sectors(0, base, 1, fs_sec_buf) &&
            fs_is_bffs_superblock(fs_sec_buf)) {
            if (fs_sec_buf[BFFS_SB_SETUP_STAGE_OFF] != stage) {
                fs_sec_buf[BFFS_SB_SETUP_STAGE_OFF] = stage;
                if (ata_write_sectors(0, base, 1, fs_sec_buf)) ata_flush(0);
            }
        }
    }
    sched_unlock();
}

#define BFFS_SB_SHUTDOWN_OFF 0x70U

uint8_t fs_get_shutdown_state(void) {
    sched_lock();
    uint8_t st = SHUTDOWN_CLEAN;
    uint32_t secs = 0;
    if (ata_identify(0, &secs)) {
        uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
        if (base != 0xFFFFFFFFU && ata_read_sectors(0, base, 1, fs_sec_buf) &&
            fs_is_bffs_superblock(fs_sec_buf)) {
            st = fs_sec_buf[BFFS_SB_SHUTDOWN_OFF];
            if (st > SHUTDOWN_DIRTY_PANIC) st = SHUTDOWN_DIRTY_POWER;
        }
    }
    sched_unlock();
    return st;
}

void fs_set_shutdown_state(uint8_t state) {
    sched_lock();
    uint32_t secs = 0;
    if (ata_identify(0, &secs)) {
        uint32_t base = find_volume_base_lba(0, NULL, NULL, NULL);
        if (base != 0xFFFFFFFFU && ata_read_sectors(0, base, 1, fs_sec_buf) &&
            fs_is_bffs_superblock(fs_sec_buf)) {
            fs_sec_buf[BFFS_SB_SHUTDOWN_OFF] = state;
            if (ata_write_sectors(0, base, 1, fs_sec_buf)) ata_flush(0);
        }
    }
    sched_unlock();
}

/* --- Low-Level Zero/Verify & Geometry Calculators --- */

bool fs_zero_and_verify_range(uint8_t dev_id, uint32_t start_lba, uint32_t total_cnt,
                              void (*progress_cb)(uint32_t cur, uint32_t tot),
                              bool is_verify_phase) {
    k_memset(fs_slot_buf, 0, sizeof(fs_slot_buf));
    uint32_t done = 0;
    uint8_t max_chunk = (dev_id >= MAX_ATA_DRIVES) ? 8 : 32;
    if (progress_cb) progress_cb(0, total_cnt);
    while (done < total_cnt) {
        uint8_t chunk = (total_cnt - done > max_chunk) ? max_chunk : (uint8_t)(total_cnt - done);
        if (!is_verify_phase) {
            if (!fs_blk_write(dev_id, start_lba + done, chunk, fs_slot_buf)) return false;
        } else {
            if (!fs_blk_read(dev_id, start_lba + done, chunk, fs_slot_buf)) return false;
            const uint32_t *w = (const uint32_t *)(const void *)fs_slot_buf;
            uint32_t words = (uint32_t)chunk * 128U;
            for (uint32_t i = 0; i < words; i++) {
                if (w[i] != 0) return false;
            }
        }
        done += chunk;
        if (progress_cb) progress_cb(done, total_cnt);
    }
    return true;
}

#ifdef BF64_HOST_TEST
void fs_calc_geom(uint32_t vol_secs, uint16_t *out_slots, uint16_t *out_dir_secs) {
    uint32_t avail = (vol_secs > 1) ? (vol_secs - 1) : 0;
    uint32_t slots = avail >> 5;
    if (slots > 65535U) slots = 65535U;
    while (slots > 0) {
        uint32_t dsecs = (slots + 31U) >> 5;
        if ((slots << 5) + dsecs <= avail) {
            *out_slots = (uint16_t)slots;
            *out_dir_secs = (uint16_t)dsecs;
            return;
        }
        slots--;
    }
    *out_slots = 0;
    *out_dir_secs = 0;
}
#endif

void bffs_calc_geom(uint32_t vol_secs, uint32_t *out_clusters, uint32_t *out_fat_secs, uint32_t *out_dir_secs) {
    uint32_t dsecs = (vol_secs <= 4096U) ? 8U :
                     (vol_secs <= 65536U) ? 32U :
                     (vol_secs <= 262144U) ? 64U : 128U;
    if (vol_secs <= 1U + dsecs + BFFS_CLUSTER_SECS + 1U) {
        *out_clusters = 0; *out_fat_secs = 0; *out_dir_secs = 0;
        return;
    }
    uint32_t avail = vol_secs - 1U - dsecs;
    uint32_t c = avail / BFFS_CLUSTER_SECS;
    while (c > 0) {
        uint32_t fsecs = (c + 1U + 127U) >> 7;
        if (fsecs + c * BFFS_CLUSTER_SECS <= avail) {
            *out_clusters = c;
            *out_fat_secs = fsecs;
            *out_dir_secs = dsecs;
            return;
        }
        c--;
    }
    *out_clusters = 0; *out_fat_secs = 0; *out_dir_secs = 0;
}

/* --- BFFS Core File Operations (4 KB Linked-List Clusters, 24-char Names) --- */

static bool bffs_free_chain(const DriveInfo *di, uint32_t head) {
    uint32_t cur = head;
    uint32_t guard = 0;
    while (cur >= 1U && cur <= di->total_clusters && guard < di->total_clusters) {
        uint32_t nxt = 0;
        if (!bffs_fat_get(di->ata_idx, di->fat_lba, cur, &nxt)) return false;
        if (!bffs_fat_set(di->ata_idx, di->fat_lba, cur, BFFS_CLUST_FREE)) return false;
        if (nxt == BFFS_CLUST_EOF || nxt == BFFS_CLUST_FREE) break;
        cur = nxt;
        guard++;
    }
    return true;
}

static uint32_t bffs_count_free_clusters(const DriveInfo *di) {
    uint32_t free_cnt = 0;
    for (uint32_t c = 1; c <= di->total_clusters; c++) {
        uint32_t v = 0;
        if (!bffs_fat_get(di->ata_idx, di->fat_lba, c, &v)) return 0;
        if (v == BFFS_CLUST_FREE) free_cnt++;
    }
    return free_cnt;
}

static uint32_t bffs_alloc_cluster(const DriveInfo *di, uint32_t start_hint) {
    if (start_hint < 1U || start_hint > di->total_clusters) start_hint = 1U;
    for (uint32_t pass = 0; pass < 2; pass++) {
        uint32_t lo = (pass == 0) ? start_hint : 1U;
        uint32_t hi = (pass == 0) ? di->total_clusters : (start_hint - 1U);
        for (uint32_t c = lo; c <= hi; c++) {
            uint32_t v = 0;
            if (!bffs_fat_get(di->ata_idx, di->fat_lba, c, &v)) return 0;
            if (v == BFFS_CLUST_FREE) {
                if (!bffs_fat_set(di->ata_idx, di->fat_lba, c, BFFS_CLUST_EOF)) return 0;
                return c;
            }
        }
    }
    return 0;
}

/* Find a file in BFFS directory by (base, ext). Returns entry index (0..max_files-1) or -1 if not found. */
static uint16_t s_bfc_dir_id[MAX_TASKS];

static uint16_t cur_bfc_dir_id(void) {
    return s_bfc_dir_id[sched_current_tid() % MAX_TASKS];
}

static void set_cur_bfc_dir_id(uint16_t dir_id) {
    s_bfc_dir_id[sched_current_tid() % MAX_TASKS] = dir_id;
}

uint16_t fs_get_bfc_dir_id(void) {
    return cur_bfc_dir_id();
}

void fs_set_bfc_dir_id(uint16_t dir_id) {
    set_cur_bfc_dir_id(dir_id);
}

static uint16_t bffs_entry_parent(const uint8_t *ent) {
    return pak_rd16(ent + 0x02);
}

static bool bffs_read_dir_entry(const DriveInfo *di, int ent_idx, uint8_t out_ent64[BFFS_DIR_ENT_SIZE]) {
    if (ent_idx < 0 || (uint32_t)(ent_idx >> 3) >= di->dir_secs) return false;
    uint32_t sec_lba = di->dir_lba + (uint32_t)(ent_idx >> 3);
    if (!fs_blk_read(di->ata_idx, sec_lba, 1, fs_sec_buf)) return false;
    k_memcpy(out_ent64, fs_sec_buf + ((ent_idx & 7) * BFFS_DIR_ENT_SIZE), BFFS_DIR_ENT_SIZE);
    return true;
}

int bffs_find_entry_in(const DriveInfo *di, uint16_t parent_id, const char *base, const char *ext,
                              bool wildcard, int *out_first_free, uint8_t out_ent64[BFFS_DIR_ENT_SIZE]) {
    if (out_first_free) *out_first_free = -1;
    uint8_t *dbuf = pak_dir_buf();
    if (!dbuf) return -2;
    uint32_t dsec = 0;
    int idx = 0;
    const char *want_ext = ext ? ext : "";
    while (dsec < di->dir_secs) {
        uint32_t rem = di->dir_secs - dsec;
        uint8_t max_b = (di->ata_idx >= MAX_ATA_DRIVES) ? 8 : 32;
        uint8_t cnt = (rem > max_b) ? max_b : (uint8_t)rem;
        if (!fs_blk_read(di->ata_idx, di->dir_lba + dsec, cnt, dbuf)) return -2;
        uint32_t ents = (uint32_t)cnt * 8U;
        for (uint32_t i = 0; i < ents; i++, idx++) {
            const uint8_t *ent = dbuf + i * BFFS_DIR_ENT_SIZE;
            if (ent[0] == 1) {
                if (bffs_entry_parent(ent) != parent_id) continue;
                char nm[25], ex[9];
                bffs_extract_name_ext(ent, nm, ex);
                if ((wildcard && !(ent[1] & (BFFS_ATTR_SYS | BFFS_ATTR_DIR))) ||
                    (!wildcard && k_strcasecmp(nm, base) == 0 && k_strcasecmp(ex, want_ext) == 0)) {
                    if (out_ent64) k_memcpy(out_ent64, ent, BFFS_DIR_ENT_SIZE);
                    return idx;
                }
            } else if (out_first_free && *out_first_free < 0) {
                *out_first_free = idx;
            }
        }
        dsec += cnt;
    }
    return -1;
}

static int bffs_dir_has_children(const DriveInfo *di, uint16_t dir_id) {
    uint8_t *dbuf = pak_dir_buf();
    if (!dbuf) return -1;
    uint32_t dsec = 0;
    while (dsec < di->dir_secs) {
        uint32_t rem = di->dir_secs - dsec;
        uint8_t max_b = (di->ata_idx >= MAX_ATA_DRIVES) ? 8 : 32;
        uint8_t cnt = (rem > max_b) ? max_b : (uint8_t)rem;
        if (!fs_blk_read(di->ata_idx, di->dir_lba + dsec, cnt, dbuf)) return -1;
        uint32_t ents = (uint32_t)cnt * 8U;
        for (uint32_t i = 0; i < ents; i++) {
            const uint8_t *ent = dbuf + i * BFFS_DIR_ENT_SIZE;
            if (ent[0] == 1 && bffs_entry_parent(ent) == dir_id) return 1;
        }
        dsec += cnt;
    }
    return 0;
}

static bool bffs_write_dir_entry(const DriveInfo *di, int ent_idx, const uint8_t ent64[BFFS_DIR_ENT_SIZE]) {
    uint32_t sec_lba = di->dir_lba + (uint32_t)(ent_idx >> 3);
    if (!fs_blk_read(di->ata_idx, sec_lba, 1, fs_sec_buf)) return false;
    k_memcpy(fs_sec_buf + ((ent_idx & 7) * BFFS_DIR_ENT_SIZE), ent64, BFFS_DIR_ENT_SIZE);
    return fs_blk_write(di->ata_idx, sec_lba, 1, fs_sec_buf);
}

bool bffs_ensure_dir(const DriveInfo *di, uint16_t parent_id, const char *name,
                            uint8_t extra_attr, uint16_t *out_dir_id) {
    int free_idx = -1;
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int found = bffs_find_entry_in(di, parent_id, name, "", false, &free_idx, ent);
    if (found == -2) return false;
    if (found >= 0) {
        if (!(ent[1] & BFFS_ATTR_DIR)) return false;
        if (extra_attr && !(ent[1] & extra_attr)) {
            ent[1] |= extra_attr;
            if (!bffs_write_dir_entry(di, found, ent)) return false;
            fs_blk_flush(di->ata_idx);
        }
        if (out_dir_id) *out_dir_id = (uint16_t)(found + 1);
        return true;
    }
    if (free_idx < 0) return false;

    k_memset(ent, 0, sizeof(ent));
    ent[0] = 1;
    ent[1] = (uint8_t)(BFFS_ATTR_DIR | extra_attr);
    pak_wr16(ent + 0x02, parent_id);
    bffs_store_name_ext(ent, name, "");
    if (!bffs_write_dir_entry(di, free_idx, ent)) return false;
    fs_blk_flush(di->ata_idx);
    if (out_dir_id) *out_dir_id = (uint16_t)(free_idx + 1);
    return true;
}

static bool bffs_resolve_dir(const DriveInfo *di, uint16_t start_dir, const char *path,
                             uint16_t *out_dir_id) {
    uint16_t cur = start_dir;
    const char *p = path ? path : "";
    if (*p == '\\' || *p == '/') {
        cur = 0;
        while (*p == '\\' || *p == '/') p++;
    }
    while (*p) {
        char comp[26];
        int clen = 0;
        while (*p && *p != '\\' && *p != '/') {
            if (clen >= (int)BFFS_NAME_MAX) return false;
            comp[clen++] = k_toupper(*p++);
        }
        comp[clen] = 0;
        while (*p == '\\' || *p == '/') p++;
        if (clen == 0 || (clen == 1 && comp[0] == '.')) continue;
        if (clen == 2 && comp[0] == '.' && comp[1] == '.') {
            if (cur != 0) {
                uint8_t pent[BFFS_DIR_ENT_SIZE];
                if (!bffs_read_dir_entry(di, (int)cur - 1, pent) || pent[0] != 1) return false;
                cur = bffs_entry_parent(pent);
            }
            continue;
        }
        uint8_t dent[BFFS_DIR_ENT_SIZE];
        int idx = bffs_find_entry_in(di, cur, comp, "", false, NULL, dent);
        if (idx < 0 || !(dent[1] & BFFS_ATTR_DIR)) return false;
        cur = (uint16_t)(idx + 1);
    }
    if (out_dir_id) *out_dir_id = cur;
    return true;
}

static void bffs_build_path(const DriveInfo *di, uint16_t dir_id, char out_path[64]) {
    if (dir_id == 0) {
        out_path[0] = '\\';
        out_path[1] = 0;
        return;
    }
    char names[8][25];
    int depth = 0;
    uint16_t cur = dir_id;
    while (cur != 0 && depth < 8) {
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        if (!bffs_read_dir_entry(di, (int)cur - 1, ent) || ent[0] != 1) break;
        char ex[9];
        bffs_extract_name_ext(ent, names[depth], ex);
        depth++;
        cur = bffs_entry_parent(ent);
    }
    int pos = 0;
    out_path[0] = 0;
    for (int i = depth - 1; i >= 0; i--) {
        if (pos + 1 < 63) out_path[pos++] = '\\';
        for (int j = 0; names[i][j] && pos + 1 < 63; j++) {
            out_path[pos++] = names[i][j];
        }
    }
    if (pos == 0) out_path[pos++] = '\\';
    out_path[pos] = 0;
}

static bool bffs_resolve_parent_and_leaf(const DriveInfo *di, uint16_t start_dir, const char *raw_path,
                                         uint16_t *out_parent, char out_base[25], char out_ext[9]) {
    if (!raw_path || !raw_path[0]) return false;
    const char *last_sep = NULL;
    for (const char *p = raw_path; *p; p++) {
        if (*p == '\\' || *p == '/') last_sep = p;
    }
    uint16_t parent = start_dir;
    const char *leaf = raw_path;
    if (last_sep) {
        if (last_sep == raw_path) {
            parent = 0;
        } else {
            char dir_part[64];
            size_t dlen = (size_t)(last_sep - raw_path);
            if (dlen >= sizeof(dir_part)) return false;
            k_memcpy(dir_part, raw_path, dlen);
            dir_part[dlen] = 0;
            if (!bffs_resolve_dir(di, start_dir, dir_part, &parent)) return false;
        }
        leaf = last_sep + 1;
    }
    if (!leaf[0]) return false;
    if (!fs_split_name_ext(leaf, out_base, out_ext)) return false;
    if (out_parent) *out_parent = parent;
    return true;
}

static char *cur_drv_ptr(void) {
    if (sched_is_active()) {
        VConsole *vc = vga_cur_vc();
        if (vc) return &vc->cur_drive;
    }
    return &g_cur_drive;
}

static uint16_t *cur_dir_id_ptr(void) {
    if (sched_is_active()) {
        VConsole *vc = vga_cur_vc();
        if (vc) return &vc->cur_dir_id;
    }
    return &g_cur_dir_id;
}

static char *cur_dir_path_ptr(void) {
    if (sched_is_active()) {
        VConsole *vc = vga_cur_vc();
        if (vc) return vc->cur_dir_path;
    }
    return g_cur_dir_path;
}

static uint16_t cur_dir_for_dev(uint8_t dev_id) {
    uint8_t cur_dev = 0;
    if (fs_letter_to_dev_id(*cur_drv_ptr(), &cur_dev) && cur_dev == dev_id) {
        return *cur_dir_id_ptr();
    }
    return 0;
}

static bool any_vt_uses_dir(uint8_t dev_id, uint16_t dir_id) {
    if (dir_id == 0) return true;
    if (!sched_is_active()) return cur_dir_for_dev(dev_id) == dir_id;
    for (uint8_t i = 0; i < VC_COUNT; i++) {
        VConsole *vc = vga_get_vc(i);
        uint8_t vdev = 0;
        if (vc && fs_letter_to_dev_id(vc->cur_drive, &vdev) && vdev == dev_id && vc->cur_dir_id == dir_id) {
            return true;
        }
    }
    return false;
}

static void reset_vts_match(uint8_t dev_id, uint16_t dir_id, bool all) {
    if (!all && dir_id == 0) return;
    if (!sched_is_active()) {
        uint8_t cur_dev = 0;
        if (fs_letter_to_dev_id(g_cur_drive, &cur_dev) && cur_dev == dev_id &&
            (all || g_cur_dir_id == dir_id)) {
            g_cur_dir_id = 0;
            g_cur_dir_path[0] = '\\';
            g_cur_dir_path[1] = 0;
        }
        return;
    }
    for (uint8_t i = 0; i < VC_COUNT; i++) {
        VConsole *vc = vga_get_vc(i);
        uint8_t vdev = 0;
        if (vc && fs_letter_to_dev_id(vc->cur_drive, &vdev) && vdev == dev_id &&
            (all || vc->cur_dir_id == dir_id)) {
            vc->cur_dir_id = 0;
            vc->cur_dir_path[0] = '\\';
            vc->cur_dir_path[1] = 0;
        }
    }
}

static void reset_vts_in_dir(uint8_t dev_id, uint16_t dir_id) {
    reset_vts_match(dev_id, dir_id, false);
}

void fs_reset_all_vts_on_dev(uint8_t dev_id) {
    reset_vts_match(dev_id, 0, true);
}

static void fs_on_drive_unmounted(uint8_t dev_id) {
    sched_lock();
    if (dev_id < MAX_ALL_DRIVES) s_vol_ro_temp[dev_id] = false;
    if (s_fat_dev == dev_id) bffs_fat_invalidate();
    uint8_t cur_dev = 0;
    if (!sched_is_active()) {
        if (fs_letter_to_dev_id(g_cur_drive, &cur_dev) && cur_dev == dev_id) {
            g_cur_drive       = 'C';
            g_cur_dir_id      = 0;
            g_cur_dir_path[0] = '\\';
            g_cur_dir_path[1] = 0;
        }
    } else {
        for (uint8_t i = 0; i < VC_COUNT; i++) {
            VConsole *vc = vga_get_vc(i);
            uint8_t vdev = 0;
            if (vc && fs_letter_to_dev_id(vc->cur_drive, &vdev) && vdev == dev_id) {
                vc->cur_drive       = 'C';
                vc->cur_dir_id      = 0;
                vc->cur_dir_path[0] = '\\';
                vc->cur_dir_path[1] = 0;
            }
        }
    }
    sched_unlock();
}

/* Copy any A-Z disk (BFFS or BF64FS, <= 16 MB) into RAM and mount on a free A-Z drive letter.
 * Returns:  0 = mounted OK
 *          -1 = source drive not ready or read failed
 *          -2 = unsupported FS (not BFFS or BF64FS)
 *          -3 = out of memory (or disk > 16 MB)
 *          -4 = aborted (ESC)
 *          -5 = invalid or identical source/destination drive
 *          -6 = destination drive is already in use
 *          -7 = maximum concurrent RAM disks reached */
int fs_ramdisk_mount(char src_ltr, char dst_ltr, void (*progress_cb)(uint32_t cur, uint32_t tot),
                     uint32_t *out_kb, uint8_t *out_fs_type) {
    if (!DRV_IS_RAM_CODE(src_ltr)) src_ltr = k_toupper(src_ltr);
    if (!DRV_IS_RAM_CODE(dst_ltr)) dst_ltr = k_toupper(dst_ltr);
    /* RAMDISK A A -> AR:, RAMDISK Z Z -> ZR: */
    if (!DRV_IS_RAM_CODE(src_ltr) && !DRV_IS_RAM_CODE(dst_ltr) &&
        src_ltr >= 'A' && src_ltr <= 'Z' && src_ltr == dst_ltr) {
        dst_ltr = DRV_RAM_CODE(src_ltr);
    }
    uint8_t src_dev = 0, dst_dev = 0;
    if (!fs_letter_to_dev_id(src_ltr, &src_dev) || !fs_letter_to_dev_id(dst_ltr, &dst_dev) ||
        src_dev == dst_dev) {
        return -5;
    }

    /* Ensure destination drive letter is free and we have an available RAM disk slot */
    int free_slot = -1;
    sched_lock();
    for (uint32_t i = 0; i < MAX_RAMDISKS; i++) {
        if (!s_ramdisks[i].mounted && free_slot < 0) free_slot = (int)i;
    }
    bool dst_busy = (ramdisk_find_by_dev(dst_dev) != NULL);
    sched_unlock();
    if (dst_busy) return -6;
    if (free_slot < 0) return -7;

    uint32_t dst_secs = 0;
    if (blk_identify(dst_dev, &dst_secs)) return -6;

    /* Probe source drive & verify supported filesystem (BFFS or BF64FS) */
    DriveInfo sdi;
    if (!fs_probe_drive(src_dev, &sdi) || !sdi.present || sdi.total_sectors == 0U) return -1;
    if (!sdi.formatted || (sdi.fs_type != FS_BFFS && sdi.fs_type != FS_BF64FS)) return -2;

    uint32_t total_secs = sdi.total_sectors;
    if (out_kb) *out_kb = total_secs >> 1;
    if (out_fs_type) *out_fs_type = sdi.fs_type;

    /* Cap single RAM disk at 16 MB (32768 sectors) to protect kernel heap */
    if (total_secs > 32768U) return -3;

    uint8_t *img = (uint8_t *)kalloc(total_secs * 512U, TID_KERNEL);
    if (!img) return -3;

    /* Stream source image: 18 secs (9 KB = 1 full ISA-DMA track) for floppy, 32 secs for HDD/RAM */
    uint8_t chunk_max = sdi.is_floppy ? 18U : 32U;
    uint32_t done = 0U;
    if (progress_cb) progress_cb(0U, total_secs);
    while (done < total_secs) {
        if (kbd_check_esc()) {
            kfree(img);
            return -4;
        }
        uint32_t rem = total_secs - done;
        uint8_t cnt = (rem > chunk_max) ? chunk_max : (uint8_t)rem;
        if (!fs_blk_read(src_dev, done, cnt, img + done * 512U)) {
            /* Single-sector fallback for marginal floppy tracks */
            bool ok = true;
            for (uint8_t s = 0; s < cnt; s++) {
                if (!fs_blk_read(src_dev, done + s, 1U, img + (done + s) * 512U)) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                kfree(img);
                return -1;
            }
        }
        done += cnt;
        if (progress_cb) progress_cb(done, total_secs);
        sched_heartbeat();
    }

    sched_lock();
    if (s_ramdisks[free_slot].mounted || ramdisk_find_by_dev(dst_dev) != NULL) {
        sched_unlock();
        kfree(img);
        return -6;
    }
    s_ramdisks[free_slot].img     = img;
    s_ramdisks[free_slot].sectors = total_secs;
    s_ramdisks[free_slot].dev_id  = dst_dev;
    s_ramdisks[free_slot].fs_type = sdi.fs_type;
    s_ramdisks[free_slot].src_ltr = src_ltr;
    s_ramdisks[free_slot].mounted = true;
    sched_unlock();
    return 0;
}

bool fs_ramdisk_unmount(char dst_ltr, uint32_t *out_kb) {
    uint8_t dst_dev = 0;
    if (!fs_letter_to_dev_id(dst_ltr, &dst_dev)) return false;

    uint8_t *old_img = NULL;
    uint32_t old_kb = 0U;
    sched_lock();
    RamDiskSlot *rd = ramdisk_find_by_dev(dst_dev);
    if (rd) {
        old_img     = rd->img;
        old_kb      = rd->sectors >> 1;
        rd->img     = NULL;
        rd->sectors = 0U;
        rd->dev_id  = 0U;
        rd->fs_type = FS_NONE;
        rd->src_ltr = 0;
        rd->mounted = false;
    }
    sched_unlock();
    if (!old_img) return false;
    kfree(old_img);
    fs_on_drive_unmounted(dst_dev);
    if (out_kb) *out_kb = old_kb;
    return true;
}

uint32_t fs_ramdisk_unmount_all(void) {
    uint32_t cnt = 0U;
    for (uint32_t i = 0; i < MAX_RAMDISKS; i++) {
        sched_lock();
        bool mnt = s_ramdisks[i].mounted && (s_ramdisks[i].img != NULL);
        char ltr = mnt ? fs_dev_id_to_letter(s_ramdisks[i].dev_id) : 0;
        sched_unlock();
        if (mnt && fs_ramdisk_unmount(ltr, NULL)) cnt++;
    }
    return cnt;
}

bool fs_ramdisk_info(uint32_t slot, char *out_dst, char *out_src, uint32_t *out_kb, uint8_t *out_fs_type) {
    if (slot >= MAX_RAMDISKS) return false;
    sched_lock();
    bool mnt = s_ramdisks[slot].mounted && (s_ramdisks[slot].img != NULL);
    if (mnt) {
        if (out_dst)     *out_dst     = fs_dev_id_to_letter(s_ramdisks[slot].dev_id);
        if (out_src)     *out_src     = s_ramdisks[slot].src_ltr;
        if (out_kb)      *out_kb      = s_ramdisks[slot].sectors >> 1;
        if (out_fs_type) *out_fs_type = s_ramdisks[slot].fs_type;
    }
    sched_unlock();
    return mnt;
}

static void refresh_vts_path(const DriveInfo *di, uint8_t dev_id) {
    if (!sched_is_active()) {
        uint8_t cur_dev = 0;
        if (fs_letter_to_dev_id(g_cur_drive, &cur_dev) && cur_dev == dev_id && g_cur_dir_id != 0) {
            bffs_build_path(di, g_cur_dir_id, g_cur_dir_path);
        }
        return;
    }
    for (uint8_t i = 0; i < VC_COUNT; i++) {
        VConsole *vc = vga_get_vc(i);
        uint8_t vdev = 0;
        if (vc && fs_letter_to_dev_id(vc->cur_drive, &vdev) && vdev == dev_id && vc->cur_dir_id != 0) {
            bffs_build_path(di, vc->cur_dir_id, vc->cur_dir_path);
        }
    }
}

static bool fs_has_sys_priv(void) {
    return sched_current_priv() >= PRIV_SYSTEM;
}

static bool fs_has_kern_priv(void) {
    return sched_current_priv() >= PRIV_KERNEL;
}

bool bffs_write_file_2part_in(const DriveInfo *di, uint16_t parent_id,
                                     const char *base, const char *ext,
                                     uint8_t attr, const uint8_t *p1, uint32_t len1,
                                     const uint8_t *p2, uint32_t len2,
                                     void (*progress_cb)(uint32_t cur, uint32_t tot),
                                     uint32_t *out_head) {
    bffs_fat_invalidate();
    int free_idx = -1;
    uint8_t old_ent[BFFS_DIR_ENT_SIZE];
    int found = bffs_find_entry_in(di, parent_id, base, ext, false, &free_idx, old_ent);
    if (found == -2) return false;
    if (found >= 0 && (old_ent[1] & BFFS_ATTR_DIR)) return false;
    if (found >= 0 && (old_ent[1] & BFFS_ATTR_KERN) && !(attr & BFFS_ATTR_KERN)) return false;
    if (found >= 0 && !(attr & BFFS_ATTR_SYS) && (old_ent[1] & BFFS_ATTR_SYS)) return false;

    int target = (found >= 0) ? found : free_idx;
    if (target < 0) return false;

    uint32_t total_sz = len1 + len2;
    uint32_t need = (total_sz == 0) ? 1U : ((total_sz + BFFS_CLUSTER_BYTES - 1U) >> 12);
    uint32_t old_clusters = (found >= 0) ? pak_rd32(old_ent + 0x0C) : 0U;
    if (need > bffs_count_free_clusters(di) + old_clusters) return false;

    if (found >= 0) {
        uint32_t oh = pak_rd32(old_ent + 0x04);
        if (oh >= 1U && !bffs_free_chain(di, oh)) return false;
    }

    uint32_t head = 0, prev = 0, hint = 1, written = 0;
    if (progress_cb) progress_cb(0, need);
    for (uint32_t i = 0; i < need; i++) {
        uint32_t cl = bffs_alloc_cluster(di, hint);
        if (cl == 0) {
            if (head) (void)bffs_free_chain(di, head);
            (void)bffs_fat_flush();
            return false;
        }
        if (head == 0) head = cl;
        else if (!bffs_fat_set(di->ata_idx, di->fat_lba, prev, cl)) goto write_fail;
        prev = cl;
        hint = cl + 1U;

        k_memset(fs_slot_buf, 0, BFFS_CLUSTER_BYTES);
        uint32_t chunk = (written < total_sz) ? (total_sz - written) : 0U;
        if (chunk > BFFS_CLUSTER_BYTES) chunk = BFFS_CLUSTER_BYTES;
        uint32_t pos = 0;
        if (chunk > 0 && written < len1) {
            uint32_t r1 = len1 - written;
            uint32_t c1 = (chunk < r1) ? chunk : r1;
            k_memcpy(fs_slot_buf, p1 + written, c1);
            pos     += c1;
            written += c1;
        }
        if (pos < chunk) {
            uint32_t c2 = chunk - pos;
            k_memcpy(fs_slot_buf + pos, p2 + (written - len1), c2);
            written += c2;
        }
        uint32_t cl_lba = di->data_lba + (cl - 1U) * BFFS_CLUSTER_SECS;
        if (!fs_blk_write(di->ata_idx, cl_lba, BFFS_CLUSTER_SECS, fs_slot_buf)) goto write_fail;
        if (progress_cb) progress_cb(i + 1U, need);
    }
    if (!bffs_fat_flush()) { bffs_fat_invalidate(); return false; }

    uint8_t ent[BFFS_DIR_ENT_SIZE];
    k_memset(ent, 0, sizeof(ent));
    ent[0] = 1;
    ent[1] = attr;
    pak_wr16(ent + 0x02, parent_id);
    pak_wr32(ent + 0x04, head);
    pak_wr32(ent + 0x08, total_sz);
    pak_wr32(ent + 0x0C, need);
    bffs_store_name_ext(ent, base, ext);
    if (!bffs_write_dir_entry(di, target, ent)) goto write_fail;
    if (out_head) *out_head = head;
    fs_blk_flush(di->ata_idx);
    return true;

write_fail:
    if (head) (void)bffs_free_chain(di, head);
    if (!bffs_fat_flush()) bffs_fat_invalidate();
    return false;
}

static bool bffs_write_file_in(const DriveInfo *di, uint16_t parent_id, const char *base, const char *ext,
                               const uint8_t *data, uint32_t size_bytes) {
    return bffs_write_file_2part_in(di, parent_id, base, ext, BFFS_ATTR_BF, data, size_bytes, NULL, 0, NULL, NULL);
}

bool bffs_write_file(const DriveInfo *di, const char *base, const char *ext,
                            const uint8_t *data, uint32_t size_bytes) {
    return bffs_write_file_in(di, 0, base, ext, data, size_bytes);
}

void bffs_remove_sys_legacy_in(const DriveInfo *di, uint16_t parent_id,
                               const char *base, const char *ext) {
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(di, parent_id, base, ext, false, NULL, ent);
    if (idx >= 0 && (ent[1] & BFFS_ATTR_SYS) && !(ent[1] & BFFS_ATTR_DIR)) {
        uint32_t head = pak_rd32(ent + 0x04);
        if (head >= 1U) {
            (void)bffs_free_chain(di, head);
            (void)bffs_fat_flush();
        }
        k_memset(ent, 0, sizeof(ent));
        (void)bffs_write_dir_entry(di, idx, ent);
    }
}

bool bffs_remove_entry_in(const DriveInfo *di, uint16_t parent_id,
                          const char *base, const char *ext, bool allow_empty_dir) {
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(di, parent_id, base, ext, false, NULL, ent);
    if (idx < 0) return false;
    if (ent[1] & BFFS_ATTR_DIR) {
        if (!allow_empty_dir) return false;
        if (bffs_dir_has_children(di, (uint16_t)(idx + 1)) != 0) return false;
    } else {
        uint32_t head = pak_rd32(ent + 0x04);
        if (head >= 1U) {
            if (!bffs_free_chain(di, head) || !bffs_fat_flush()) return false;
        }
    }
    k_memset(ent, 0, sizeof(ent));
    return bffs_write_dir_entry(di, idx, ent);
}

/* Write protected OS image C:\SYSTEM\KERNEL.SYS ([stage2] + [kernel], up to 14 MB) */
bool bffs_write_sys_file(const DriveInfo *di, const uint8_t *stage2_buf, uint32_t stage2_bytes,
                         const uint8_t *kernel_buf, uint32_t kernel_bytes,
                         void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    uint16_t sys_dir_id = 0;
    if (!bffs_ensure_dir(di, 0, BFFS_DIR_SYSTEM, BFFS_ATTR_SYS, &sys_dir_id)) return false;

    /* Clean up legacy root \BF64.SYS and \SYSTEM\BF64.SYS when upgrading to KERNEL.SYS */
    bffs_remove_sys_legacy_in(di, 0,          BFFS_LEGACY_SYS_BASE, BFFS_SYS_EXT);
    bffs_remove_sys_legacy_in(di, sys_dir_id, BFFS_LEGACY_SYS_BASE, BFFS_SYS_EXT);

    uint32_t head = 0;
    if (!bffs_write_file_2part_in(di, sys_dir_id, BFFS_SYS_BASE, BFFS_SYS_EXT,
                                  (uint8_t)(BFFS_ATTR_SYS | BFFS_ATTR_KERN),
                                  stage2_buf, stage2_bytes, kernel_buf, kernel_bytes,
                                  progress_cb, &head)) {
        return false;
    }

    /* Record sys_first_cluster and exact sys_sectors in BFFS Superblock */
    uint32_t sys_secs = (stage2_bytes + kernel_bytes + 511U) >> 9;
    if (!fs_blk_read(di->ata_idx, di->base_lba, 1, fs_sec_buf)) return false;
    fs_sec_buf[7] |= BFFS_FLAG_UNIFIED;
    pak_wr32(fs_sec_buf + 0x0C, head);
    pak_wr32(fs_sec_buf + 0x10, sys_secs);
    if (!fs_blk_write(di->ata_idx, di->base_lba, 1, fs_sec_buf)) return false;
    fs_blk_flush(di->ata_idx);
    return true;
}

static bool bffs_read_file_2part(const DriveInfo *di, const uint8_t ent[BFFS_DIR_ENT_SIZE],
                                 uint8_t *p1, uint32_t len1, uint8_t *p2, uint32_t len2,
                                 uint32_t *out_done) {
    bffs_fat_invalidate();
    uint32_t cur = pak_rd32(ent + 0x04);
    uint32_t sz  = pak_rd32(ent + 0x08);
    uint32_t cap = len1 + len2;
    if (sz > cap) sz = cap;
    uint32_t done = 0, guard = 0;
    while (done < sz && cur >= 1U && cur <= di->total_clusters && guard < di->total_clusters) {
        uint32_t cl_lba = di->data_lba + (cur - 1U) * BFFS_CLUSTER_SECS;
        if (!fs_blk_read(di->ata_idx, cl_lba, BFFS_CLUSTER_SECS, fs_slot_buf)) return false;
        uint32_t take = sz - done;
        if (take > BFFS_CLUSTER_BYTES) take = BFFS_CLUSTER_BYTES;
        uint32_t pos = 0;
        if (done < len1) {
            uint32_t r1 = len1 - done;
            uint32_t c1 = (take < r1) ? take : r1;
            k_memcpy(p1 + done, fs_slot_buf, c1);
            pos  += c1;
            done += c1;
        }
        if (pos < take) {
            uint32_t c2 = take - pos;
            k_memcpy(p2 + (done - len1), fs_slot_buf + pos, c2);
            done += c2;
        }
        uint32_t nxt = 0;
        if (!bffs_fat_get(di->ata_idx, di->fat_lba, cur, &nxt)) return false;
        if (nxt == BFFS_CLUST_EOF || nxt == BFFS_CLUST_FREE) break;
        cur = nxt;
        guard++;
    }
    if (out_done) *out_done = done;
    return true;
}

bool bffs_read_file(const DriveInfo *di, const uint8_t ent[BFFS_DIR_ENT_SIZE],
                           uint8_t *dst, uint32_t max_bytes) {
    return bffs_read_file_2part(di, ent, dst, max_bytes, NULL, 0, NULL);
}

bool fs_bfc_load(const DriveInfo *di, const char *bfc_base, BfcHeader *out_hdr,
                 void *ir_buf, uint32_t max_ir_bytes) {
    if (!di || di->fs_type != FS_BFFS || !bfc_base || !bfc_base[0] || !out_hdr || !ir_buf) return false;
    sched_lock();
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(di, cur_bfc_dir_id(), bfc_base, "BFC", false, NULL, ent);
    if (idx < 0 || (ent[1] & (BFFS_ATTR_SYS | BFFS_ATTR_DIR))) { sched_unlock(); return false; }

    uint32_t total_sz = pak_rd32(ent + 0x08);
    uint32_t hdr_sz = (uint32_t)sizeof(BfcHeader);
    if (total_sz <= hdr_sz || total_sz - hdr_sz > max_ir_bytes) { sched_unlock(); return false; }

    uint32_t done = 0;
    uint32_t ir_sz = total_sz - hdr_sz;
    bool ok = bffs_read_file_2part(di, ent, (uint8_t *)out_hdr, hdr_sz,
                                   (uint8_t *)ir_buf, ir_sz, &done) &&
              (done == total_sz) &&
              (out_hdr->op_count <= (max_ir_bytes >> 2)) &&
              ((out_hdr->op_count << 2) == ir_sz);
    sched_unlock();
    return ok;
}

bool fs_bfc_save(const DriveInfo *di, const char *bfc_base, const BfcHeader *hdr,
                 const void *ir_buf, uint32_t ir_bytes) {
    if (!di || di->fs_type != FS_BFFS || di->hw_ro || di->sw_ro ||
        !bfc_base || !bfc_base[0] || !hdr || !ir_buf || ir_bytes == 0) return false;
    sched_lock();
    bool ok = bffs_write_file_2part_in(di, cur_bfc_dir_id(), bfc_base, "BFC", BFFS_ATTR_BF,
                                       (const uint8_t *)hdr, (uint32_t)sizeof(BfcHeader),
                                       (const uint8_t *)ir_buf, ir_bytes, NULL, NULL);
    sched_unlock();
    return ok;
}


/* --- BFFS Format & Defragmenter --- */

bool bffs_format_internal(uint8_t dev_id, uint32_t sb_lba, uint32_t total_secs,
                                 bool full_mode, bool unified_sys,
                                 uint8_t vm_cfg, uint8_t shell_cfg,
                                 uint16_t *files_out,
                                 void (*phase_cb)(const char *msg),
                                 void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    bffs_fat_invalidate();
    if (total_secs > MAX_TARGET_SECTORS) total_secs = MAX_TARGET_SECTORS;
    if (total_secs <= sb_lba + 20U) return false;
    uint32_t vol_secs = total_secs - sb_lba;
    uint32_t total_clusters = 0, fat_secs = 0, dir_secs = 0;
    bffs_calc_geom(vol_secs, &total_clusters, &fat_secs, &dir_secs);
    if (total_clusters == 0) return false;

    uint32_t meta_secs = 1U + fat_secs + dir_secs;
    uint32_t wipe_cnt = full_mode ? vol_secs : meta_secs;
    if (phase_cb) phase_cb(full_mode ? "Erasing all sectors (Full Format)..."
                                     : "Initializing BFFS metadata (Quick Format)...");
    if (!fs_zero_and_verify_range(dev_id, sb_lba, wipe_cnt, progress_cb, false)) return false;

    if (phase_cb) phase_cb(full_mode ? "Verifying disk surface..."
                                     : "Verifying BFFS metadata...");
    if (!fs_zero_and_verify_range(dev_id, sb_lba, wipe_cnt, progress_cb, true)) return false;

    k_memset(fs_sec_buf, 0, 512);
    fs_sec_buf[0] = 'B'; fs_sec_buf[1] = 'F'; fs_sec_buf[2] = 'F'; fs_sec_buf[3] = 'S';
    fs_sec_buf[4] = 1;
    fs_sec_buf[5] = vm_cfg;
    fs_sec_buf[6] = shell_cfg;
    fs_sec_buf[7] = unified_sys ? BFFS_FLAG_UNIFIED : 0;
    pak_wr32(fs_sec_buf + 0x08, sb_lba);
    pak_wr32(fs_sec_buf + 0x0C, 0U); /* sys_first_cluster (set by bffs_write_sys_file) */
    pak_wr32(fs_sec_buf + 0x10, 0U);
    pak_wr32(fs_sec_buf + 0x14, sb_lba + 1U);
    pak_wr32(fs_sec_buf + 0x18, fat_secs);
    pak_wr32(fs_sec_buf + 0x1C, sb_lba + 1U + fat_secs);
    pak_wr32(fs_sec_buf + 0x20, dir_secs);
    pak_wr32(fs_sec_buf + 0x24, sb_lba + 1U + fat_secs + dir_secs);
    pak_wr32(fs_sec_buf + 0x28, total_clusters);
    pak_wr16(fs_sec_buf + 0x2C, (uint16_t)(dir_secs * 8U));
    pak_wr16(fs_sec_buf + 0x2E, BFFS_CLUSTER_SECS);
    {
        const char *lbl = BF64_OS_NAME " BFFS VOLUME";
        size_t llen = k_strlen(lbl);
        if (llen > 24U) llen = 24U;
        k_memcpy(fs_sec_buf + 0x30, lbl, llen);
    }

    if (!fs_blk_write(dev_id, sb_lba, 1, fs_sec_buf)) return false;
    fs_blk_flush(dev_id);

    if (files_out) *files_out = (uint16_t)(dir_secs * 8U);
    return true;
}

bool fs_format_drive(uint8_t dev_id, uint32_t base_lba, uint32_t total_secs, bool full_mode,
                     uint16_t *slots_out, void (*phase_cb)(const char *msg),
                     void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    sched_lock();
    bool ok = bffs_format_internal(dev_id, base_lba, total_secs, full_mode, false,
                                   0, 0, slots_out, phase_cb, progress_cb);
    if (ok) fs_reset_all_vts_on_dev(dev_id);
    sched_unlock();
    return ok;
}

/* Permutation swap (a <-> b) of two 4 KB clusters in BFFS (handles 100% full disks cleanly) */
static bool bffs_swap_clusters(const DriveInfo *di, uint32_t a, uint32_t b) {
    uint32_t val_a = 0, val_b = 0;
    if (!bffs_fat_get(di->ata_idx, di->fat_lba, a, &val_a)) return false;
    if (!bffs_fat_get(di->ata_idx, di->fat_lba, b, &val_b)) return false;

    uint32_t lba_a = di->data_lba + (a - 1U) * BFFS_CLUSTER_SECS;
    uint32_t lba_b = di->data_lba + (b - 1U) * BFFS_CLUSTER_SECS;
    if (val_a != BFFS_CLUST_FREE) {
        if (!fs_blk_read(di->ata_idx, lba_a, BFFS_CLUSTER_SECS, fs_slot_buf)) return false;
    }
    if (!fs_blk_read(di->ata_idx, lba_b, BFFS_CLUSTER_SECS, fs_slot_buf + BFFS_CLUSTER_BYTES)) return false;
    if (!fs_blk_write(di->ata_idx, lba_a, BFFS_CLUSTER_SECS, fs_slot_buf + BFFS_CLUSTER_BYTES)) return false;
    if (val_a != BFFS_CLUST_FREE) {
        if (!fs_blk_write(di->ata_idx, lba_b, BFFS_CLUSTER_SECS, fs_slot_buf)) return false;
    }

    /* Relabel all directory heads pointing to a or b */
    for (uint32_t ds = 0; ds < di->dir_secs; ds++) {
        if (!fs_blk_read(di->ata_idx, di->dir_lba + ds, 1, fs_sec_buf)) return false;
        bool dirty = false;
        for (int i = 0; i < 8; i++) {
            uint8_t *ent = fs_sec_buf + i * BFFS_DIR_ENT_SIZE;
            if (ent[0] == 1) {
                uint32_t fc = pak_rd32(ent + 0x04);
                if (fc == a)      { pak_wr32(ent + 0x04, b); dirty = true; }
                else if (fc == b) { pak_wr32(ent + 0x04, a); dirty = true; }
            }
        }
        if (dirty && !fs_blk_write(di->ata_idx, di->dir_lba + ds, 1, fs_sec_buf)) return false;
    }

    /* Keep Superblock sys_first_cluster in sync if BF64.SYS head moved */
    if (di->unified_sys) {
        if (!fs_blk_read(di->ata_idx, di->base_lba, 1, fs_sec_buf)) return false;
        uint32_t sc = pak_rd32(fs_sec_buf + 0x0C);
        if (sc == a || sc == b) {
            pak_wr32(fs_sec_buf + 0x0C, (sc == a) ? b : a);
            if (!fs_blk_write(di->ata_idx, di->base_lba, 1, fs_sec_buf)) return false;
        }
    }

    /* Relabel all FAT next-pointers pointing to a or b */
    for (uint32_t c = 1; c <= di->total_clusters; c++) {
        uint32_t v = 0;
        if (!bffs_fat_get(di->ata_idx, di->fat_lba, c, &v)) return false;
        if (v == a)      { if (!bffs_fat_set(di->ata_idx, di->fat_lba, c, b)) return false; }
        else if (v == b) { if (!bffs_fat_set(di->ata_idx, di->fat_lba, c, a)) return false; }
    }

    /* Swap FAT[a] and FAT[b] */
    uint32_t new_a = 0, new_b = 0;
    if (!bffs_fat_get(di->ata_idx, di->fat_lba, a, &new_a)) return false;
    if (!bffs_fat_get(di->ata_idx, di->fat_lba, b, &new_b)) return false;
    if (!bffs_fat_set(di->ata_idx, di->fat_lba, a, new_b)) return false;
    if (!bffs_fat_set(di->ata_idx, di->fat_lba, b, new_a)) return false;
    return bffs_fat_flush();
}

bool fs_defrag_drive(uint8_t dev_id, uint32_t base_lba, uint16_t *moved_out, uint16_t *cleaned_out,
                     void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    (void)base_lba;
    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.formatted || di.fs_type != FS_BFFS) {
        sched_unlock();
        return false;
    }

    bffs_fat_invalidate();
    uint32_t next_target = 1;
    uint16_t moved = 0;
    uint32_t tot = di.used_clusters ? di.used_clusters : 1U;
    uint32_t done = 0;
    if (progress_cb) progress_cb(0, tot);

    for (uint32_t idx = 0; idx < di.max_slots && next_target <= di.total_clusters; idx++) {
        uint32_t sec_lba = di.dir_lba + (idx >> 3);
        if (!fs_blk_read(dev_id, sec_lba, 1, fs_sec_buf)) { sched_unlock(); return false; }
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        k_memcpy(ent, fs_sec_buf + ((idx & 7U) * BFFS_DIR_ENT_SIZE), BFFS_DIR_ENT_SIZE);
        if (ent[0] != 1 || (ent[1] & BFFS_ATTR_DIR)) continue;

        uint32_t cur = pak_rd32(ent + 0x04);
        uint32_t guard = 0;
        while (cur >= 1U && cur <= di.total_clusters && next_target <= di.total_clusters &&
               guard < di.total_clusters) {
            if (cur != next_target) {
                if (!bffs_swap_clusters(&di, next_target, cur)) { sched_unlock(); return false; }
                cur = next_target;
                moved++;
            }
            uint32_t nxt = 0;
            if (!bffs_fat_get(dev_id, di.fat_lba, cur, &nxt)) { sched_unlock(); return false; }
            next_target++;
            done++;
            if (progress_cb) progress_cb(done, tot);
            if (nxt == BFFS_CLUST_EOF || nxt == BFFS_CLUST_FREE) break;
            cur = nxt;
            guard++;
        }
    }
    bffs_fat_flush();
    if (moved > 0) fs_blk_flush(dev_id);
    sched_unlock();
    if (moved_out) *moved_out = moved;
    if (cleaned_out) *cleaned_out = 0;
    return true;
}


/* --- Shell Disk Commands: DIR, CD, MKDIR, RMDIR, SAVE, LOAD, DEL, RENAME, RUN --- */

static void print_name_ext(const char *base, const char *ext) {
    vga_shell_puts(base);
    if (ext && ext[0]) {
        vga_shell_putchar('.');
        vga_shell_puts(ext);
    }
}

/* Parse a single shell token (quoted or unquoted), returning updated pointer */
static bool parse_token(const char **pp, char *out, int max_len) {
    const char *p = pak_skip_spaces(*pp);
    if (*p == 0) return false;
    bool quoted = false;
    if (*p == '"') { quoted = true; p++; }
    int len = 0;
    while (*p) {
        if (quoted && *p == '"') { p++; quoted = false; break; }
        if (!quoted && (*p == ' ' || *p == ',')) break;
        if (len < max_len) out[len++] = k_toupper(*p);
        else return false;
        p++;
    }
    if (quoted || len == 0) return false;
    out[len] = 0;
    *pp = p;
    return true;
}

/* Parse optional drive prefix + raw path token (with optional legacy ,8 suffix) */
static bool parse_drive_raw_path(const char *arg, uint8_t *out_dev, char out_raw[64], bool *out_has_drv) {
    const char *p = arg;
    char tok[64];
    if (!parse_token(&p, tok, 62)) return false;
    p = pak_skip_spaces(p);
    if (*p == ',') {
        p++;
        while (*p == ' ' || (*p >= '0' && *p <= '9')) p++;
    }
    if (*p != 0) return false;

    const char *raw = tok;
    bool has_drv = false;
    uint32_t dskip = 0U;
    if (parse_drive_prefix_str(tok, out_dev, &dskip)) {
        raw = tok + dskip;
        has_drv = true;
    } else if ((tok[0] && tok[1] == ':') || (tok[0] && tok[1] && tok[2] == ':')) {
        return false;
    } else {
        if (!fs_letter_to_dev_id(*cur_drv_ptr(), out_dev)) return false;
    }
    size_t rlen = k_strlen(raw);
    if (rlen >= 64U) return false;
    k_memcpy(out_raw, raw, rlen + 1U);
    if (out_has_drv) *out_has_drv = has_drv;
    return true;
}

static bool resolve_bffs_file_path(const DriveInfo *di, uint8_t drv, const char *raw_path,
                                   uint16_t *out_parent, char out_base[25], char out_ext[9]) {
    uint16_t start_dir = cur_dir_for_dev(drv);
    return bffs_resolve_parent_and_leaf(di, start_dir, raw_path, out_parent, out_base, out_ext);
}

void cmd_dir_all(void) {
    ata_init();
    vga_shell_puts("DRIVES (FS, USED/TOTAL KB):\n");
    int found = 0;
    char line[64];
    for (int idx = 0; idx < (int)MAX_ALL_DRIVES; idx++) {
        uint8_t dev_id = pak_drive_slot_to_dev_id(idx);
        DriveInfo di;
        if (!fs_probe_drive(dev_id, &di)) continue;
        found++;
        pak_format_drive_summary(&di, line, (int)sizeof(line));
        vga_shell_puts(line);
        vga_shell_putchar('\n');
    }
    if (found == 0) vga_shell_puts("NO DRIVES DETECTED.\n");
}

typedef struct {
    uint16_t used;
    bool     brk;
} DirListCtx;

static bool bf64_dir_list_cb(uint16_t slot, const uint8_t *ent, uint32_t dsec,
                             const uint8_t *sec512, void *ctx) {
    (void)slot; (void)dsec; (void)sec512;
    DirListCtx *c = (DirListCtx *)ctx;
    if (ent[0] == 1) {
        if (kbd_check_esc()) { c->brk = true; return false; }
        c->used++;
        vga_shell_put_u32_pad(pak_rd16(ent + 14), 6);
        vga_shell_putchar('"');
        char nm[13], base[25], ext[9];
        pak_extract_entry_name(ent, nm);
        if (fs_split_name_ext(nm, base, ext)) {
            vga_shell_puts(base);
            if (ext[0]) {
                vga_shell_puts("\" ");
                vga_shell_puts(ext);
                vga_shell_putchar('\n');
            } else {
                vga_shell_puts("\"\n");
            }
        } else {
            vga_shell_puts(nm);
            vga_shell_puts("\"\n");
        }
    }
    return true;
}

static void dir_list_bffs_dir(const DriveInfo *di, uint16_t dir_id) {
    sched_lock();
    char pbuf[64];
    bffs_build_path(di, dir_id, pbuf);
    put_drive_label(di->letter);
    vga_shell_putchar(':');
    vga_shell_puts(pbuf);
    vga_shell_puts(di->hw_ro ? " [HW-RO]\n" : (di->sw_ro ? " [SW-RO]\n" : " [RW]\n"));
    vga_shell_puts("NAME                      EXT       OWNER  SIZE\n");

    uint8_t *dbuf = pak_dir_buf();
    if (!dbuf) { sched_unlock(); vga_shell_puts("error: out of memory\n"); return; }
    uint32_t dsec = 0;
    while (dsec < di->dir_secs) {
        if (kbd_check_esc()) { sched_unlock(); vga_shell_puts("^C (interrupted)\n"); return; }
        uint32_t rem = di->dir_secs - dsec;
        uint8_t max_b = di->is_floppy ? 8 : 32;
        uint8_t cnt = (rem > max_b) ? max_b : (uint8_t)rem;
        if (!fs_blk_read(di->ata_idx, di->dir_lba + dsec, cnt, dbuf)) {
            sched_unlock();
            vga_shell_puts("error: device not found\n");
            return;
        }
        uint32_t ents = (uint32_t)cnt * 8U;
        for (uint32_t i = 0; i < ents; i++) {
            const uint8_t *ent = dbuf + i * BFFS_DIR_ENT_SIZE;
            if (ent[0] == 1 && bffs_entry_parent(ent) == dir_id) {
                if (kbd_check_esc()) { sched_unlock(); vga_shell_puts("^C (interrupted)\n"); return; }
                char nm[25], ex[9];
                bffs_extract_name_ext(ent, nm, ex);
                const char *ext_col = (ent[1] & BFFS_ATTR_DIR) ? "<DIR>" : (ex[0] ? ex : "-");
                const char *own_col = (ent[1] & BFFS_ATTR_KERN) ? "KERN"
                                    : (ent[1] & BFFS_ATTR_SYS)  ? "SYS" : "USR";

                /* NAME (26) | EXT (10) | OWNER (7) | SIZE */
                int nlen = (int)k_strlen(nm);
                vga_shell_puts(nm);
                while (nlen++ < 26) vga_shell_putchar(' ');

                int elen = (int)k_strlen(ext_col);
                vga_shell_puts(ext_col);
                while (elen++ < 10) vga_shell_putchar(' ');

                int olen = (int)k_strlen(own_col);
                vga_shell_puts(own_col);
                while (olen++ < 7) vga_shell_putchar(' ');

                if (ent[1] & BFFS_ATTR_DIR) {
                    vga_shell_puts("-\n");
                } else {
                    vga_shell_put_u32(pak_rd32(ent + 0x08));
                    vga_shell_putchar('\n');
                }
            }
        }
        dsec += cnt;
    }
    sched_unlock();
    uint32_t free_cl = (di->total_clusters > di->used_clusters) ? (di->total_clusters - di->used_clusters) : 0U;
    vga_shell_put_u32(free_cl << 2);
    vga_shell_puts(" KB free.\n");
}

static bool fs_check_writable(const DriveInfo *di) {
    if (di->hw_ro) {
        vga_shell_puts("error: disk is write-protected (HW-RO)\n");
        return false;
    }
    if (di->fs_type != FS_BFFS) {
        vga_shell_puts("error: read-only BF64FS (run CONVERT ");
        vga_shell_putchar(di->letter);
        vga_shell_puts(":)\n");
        return false;
    }
    if (di->sw_ro && !fs_has_sys_priv()) {
        vga_shell_puts("error: volume is read-only (SW-RO)\n");
        return false;
    }
    return true;
}

void cmd_dir_drive(char ltr) {
    uint8_t dev_id = 0;
    if (!fs_letter_to_dev_id(ltr, &dev_id)) { vga_shell_puts("error: device not found\n"); return; }
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di)) { vga_shell_puts("error: device not found\n"); return; }

    if (di.is_bf64app) {
        vga_shell_puts("BF64APP: ");
        vga_shell_puts(di.app_title[0] ? di.app_title : "32-BIT APP");
        vga_shell_puts(di.hw_ro ? " [HW-RO]\n" : " [SW-RO]\n");
        return;
    }
    if (di.is_bf64exec) {
        vga_shell_puts(di.hw_ro ? "BF64EXEC BOOT DISK [HW-RO]\n" : "BF64EXEC BOOT DISK [SW-RO]\n");
        return;
    }
    if (!di.formatted) {
        vga_shell_puts("error: device not found\n");
        return;
    }

    if (di.fs_type == FS_BFFS) {
        dir_list_bffs_dir(&di, cur_dir_for_dev(dev_id));
        return;
    }

    /* Legacy BF64FS (Read-Only) */
    vga_shell_puts(di.hw_ro ? "BF64FS LEGACY [HW-RO]\n" : "BF64FS LEGACY [SW-RO]\n");
    DirListCtx ctx = { 0, false };
    sched_lock();
    int rc = pak_dir_scan(di.ata_idx, di.base_lba, di.max_slots, true, bf64_dir_list_cb, &ctx);
    sched_unlock();
    if (rc == PAK_DIR_BREAK || ctx.brk) { vga_shell_puts("^C (interrupted)\n"); return; }
    if (rc == PAK_DIR_IOERR) { vga_shell_puts("error: device not found\n"); return; }
    vga_shell_put_u32(di.max_slots - ctx.used);
    vga_shell_puts(" slots free (read-only; run CONVERT to upgrade).\n");
}

void cmd_dir_path(const char *arg) {
    arg = pak_skip_spaces(arg);
    if (*arg == 0) {
        cmd_dir_all();
        return;
    }
    uint8_t dev_id = 0;
    char raw[64];
    bool has_drv = false;
    if (!parse_drive_raw_path(arg, &dev_id, raw, &has_drv)) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    if (raw[0] == 0) {
        cmd_dir_drive(fs_dev_id_to_letter(dev_id));
        return;
    }
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    if (di.fs_type != FS_BFFS) {
        if (raw[0] == '.' && raw[1] == 0) {
            cmd_dir_drive(di.letter);
        } else {
            vga_shell_puts("error: directory not found\n");
        }
        return;
    }
    uint16_t start_dir = has_drv ? 0 : cur_dir_for_dev(dev_id);
    uint16_t target_dir = 0;
    sched_lock();
    bool ok = bffs_resolve_dir(&di, start_dir, raw, &target_dir);
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: directory not found\n");
        return;
    }
    dir_list_bffs_dir(&di, target_dir);
}

void cmd_cd_drive(char ltr) {
    ltr = k_toupper(ltr);
    uint8_t dev_id = 0;
    DriveInfo di;
    if (!fs_letter_to_dev_id(ltr, &dev_id) || !fs_probe_drive(dev_id, &di)) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    *cur_drv_ptr() = ltr;
    *cur_dir_id_ptr() = 0;
    char *dp = cur_dir_path_ptr();
    dp[0] = '\\';
    dp[1] = 0;
}

void cmd_cd_path(const char *arg) {
    arg = pak_skip_spaces(arg);
    if (*arg == 0) {
        put_drive_label(*cur_drv_ptr());
        vga_shell_putchar(':');
        vga_shell_puts(cur_dir_path_ptr());
        vga_shell_putchar('\n');
        return;
    }
    uint8_t dev_id = 0;
    char raw[64];
    bool has_drv = false;
    if (!parse_drive_raw_path(arg, &dev_id, raw, &has_drv)) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di)) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    if (raw[0] == 0) {
        cmd_cd_drive(di.letter);
        return;
    }
    if (!di.formatted || di.fs_type != FS_BFFS) {
        if ((raw[0] == '\\' || raw[0] == '/') && raw[1] == 0) {
            cmd_cd_drive(di.letter);
        } else {
            vga_shell_puts("error: directory not found\n");
        }
        return;
    }
    uint16_t start_dir = has_drv ? 0 : cur_dir_for_dev(dev_id);
    uint16_t new_dir = 0;
    sched_lock();
    bool ok = bffs_resolve_dir(&di, start_dir, raw, &new_dir);
    if (ok) {
        *cur_drv_ptr() = di.letter;
        *cur_dir_id_ptr() = new_dir;
        bffs_build_path(&di, new_dir, cur_dir_path_ptr());
    }
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: directory not found\n");
    } else {
        fs_bg_prefetch_dir(dev_id, new_dir);
    }
}

void cmd_mkdir(const char *arg) {
    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(arg, &drv, raw, NULL) || raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    if (!fs_check_writable(&di)) return;
    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext) || ext[0] != 0) {
        sched_unlock();
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    uint8_t chk[BFFS_DIR_ENT_SIZE];
    int existing = bffs_find_entry_in(&di, parent, base, "", false, NULL, chk);
    if (existing == -2) { sched_unlock(); vga_shell_puts("error: device not found\n"); return; }
    if (existing >= 0) {
        bool is_sys = ((chk[1] & BFFS_ATTR_SYS) != 0) && !fs_has_sys_priv();
        sched_unlock();
        vga_shell_puts(is_sys ? "error: permission denied (system file)\n"
                              : "error: file already exists\n");
        return;
    }
    bool ok = bffs_ensure_dir(&di, parent, base, 0, NULL);
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: disk full or write failed\n");
        return;
    }
    vga_shell_puts("created dir ");
    vga_shell_puts(base);
    vga_shell_putchar('\n');
}

#define FS_INUSE_MAX 32U

typedef struct {
    uint8_t  dev_id;
    uint16_t parent_dir_id;
    uint16_t refcnt;
    char     base[25];
    char     ext[9];
} FsInUseEntry;

static FsInUseEntry s_inuse[FS_INUSE_MAX];

void fs_inuse_init(void) {
    k_memset(s_inuse, 0, sizeof(s_inuse));
}

static bool inuse_check_locked(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext) {
    if (!base || base[0] == 0) return false;
    const char *e = ext ? ext : "";
    for (uint32_t i = 0; i < FS_INUSE_MAX; i++) {
        if (s_inuse[i].refcnt > 0 &&
            s_inuse[i].dev_id == dev_id &&
            s_inuse[i].parent_dir_id == parent_dir_id &&
            k_strcasecmp(s_inuse[i].base, base) == 0 &&
            k_strcasecmp(s_inuse[i].ext, e) == 0) {
            return true;
        }
    }
    return false;
}

bool fs_inuse_acquire(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext) {
    if (!base || base[0] == 0) return false;
    const char *e = ext ? ext : "";
    sched_lock();
    int free_idx = -1;
    for (uint32_t i = 0; i < FS_INUSE_MAX; i++) {
        if (s_inuse[i].refcnt > 0) {
            if (s_inuse[i].dev_id == dev_id &&
                s_inuse[i].parent_dir_id == parent_dir_id &&
                k_strcasecmp(s_inuse[i].base, base) == 0 &&
                k_strcasecmp(s_inuse[i].ext, e) == 0) {
                if (s_inuse[i].refcnt < 0xFFFFU) s_inuse[i].refcnt++;
                sched_unlock();
                return true;
            }
        } else if (free_idx < 0) {
            free_idx = (int)i;
        }
    }
    if (free_idx < 0) { sched_unlock(); return false; }
    FsInUseEntry *slot = &s_inuse[free_idx];
    k_memset(slot, 0, sizeof(*slot));
    slot->dev_id = dev_id;
    slot->parent_dir_id = parent_dir_id;
    slot->refcnt = 1U;
    size_t bl = k_strlen(base);
    if (bl > 24U) bl = 24U;
    k_memcpy(slot->base, base, bl);
    slot->base[bl] = 0;
    size_t el = k_strlen(e);
    if (el > 8U) el = 8U;
    k_memcpy(slot->ext, e, el);
    slot->ext[el] = 0;
    sched_unlock();
    return true;
}

void fs_inuse_release(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext) {
    if (!base || base[0] == 0) return;
    const char *e = ext ? ext : "";
    sched_lock();
    for (uint32_t i = 0; i < FS_INUSE_MAX; i++) {
        if (s_inuse[i].refcnt > 0 &&
            s_inuse[i].dev_id == dev_id &&
            s_inuse[i].parent_dir_id == parent_dir_id &&
            k_strcasecmp(s_inuse[i].base, base) == 0 &&
            k_strcasecmp(s_inuse[i].ext, e) == 0) {
            s_inuse[i].refcnt--;
            if (s_inuse[i].refcnt == 0) k_memset(&s_inuse[i], 0, sizeof(s_inuse[i]));
            break;
        }
    }
    sched_unlock();
}

bool fs_inuse_check(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext) {
    sched_lock();
    bool busy = inuse_check_locked(dev_id, parent_dir_id, base, ext);
    sched_unlock();
    return busy;
}

static bool fs_inuse_resolve_sys_dir(const DriveInfo *di, const char *dir_name, uint16_t *out_parent) {
    uint16_t cur = 0;
    if (!dir_name || dir_name[0] == 0) {
        *out_parent = 0;
        return true;
    }
    const char *p = dir_name;
    while (*p == '/' || *p == '\\') p++;
    while (*p) {
        char seg[25];
        int n = 0;
        while (*p && *p != '/' && *p != '\\') {
            if (n < 24) seg[n++] = *p;
            p++;
        }
        seg[n] = 0;
        while (*p == '/' || *p == '\\') p++;
        if (n == 0) continue;
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        int idx = bffs_find_entry_in(di, cur, seg, "", false, NULL, ent);
        if (idx < 0 || !(ent[1] & BFFS_ATTR_DIR)) return false;
        cur = (uint16_t)(idx + 1);
    }
    *out_parent = cur;
    return true;
}

bool fs_inuse_acquire_sys(const char *dir_name, const char *base, const char *ext) {
    DriveInfo di;
    if (!fs_probe_drive(0U, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;
    sched_lock();
    uint16_t parent = 0;
    bool ok = fs_inuse_resolve_sys_dir(&di, dir_name, &parent);
    sched_unlock();
    if (!ok) return false;
    return fs_inuse_acquire(0U, parent, base, ext);
}

void fs_inuse_release_sys(const char *dir_name, const char *base, const char *ext) {
    DriveInfo di;
    if (!fs_probe_drive(0U, &di) || !di.formatted || di.fs_type != FS_BFFS) return;
    sched_lock();
    uint16_t parent = 0;
    bool ok = fs_inuse_resolve_sys_dir(&di, dir_name, &parent);
    sched_unlock();
    if (!ok) return;
    fs_inuse_release(0U, parent, base, ext);
}

int fs_check_edit_access(const char *path) {
    if (!path || path[0] == 0) return BF64_OK;
    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(path, &drv, raw, NULL) || raw[0] == 0) return BF64_OK;
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) return BF64_OK;
    if (di.fs_type != FS_BFFS) return BF64_OK;

    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) {
        sched_unlock();
        return BF64_OK;
    }
    if (is_sys_name_ext(base, ext) && !fs_has_kern_priv()) {
        sched_unlock();
        return BF64_ERR_ACCESS;
    }
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, parent, base, ext, false, NULL, ent);
    if (idx == -2) { sched_unlock(); return BF64_ERR_IO; }
    if (idx >= 0) {
        if (ent[1] & BFFS_ATTR_DIR) { sched_unlock(); return BF64_ERR_ACCESS; }
        if ((ent[1] & BFFS_ATTR_KERN) && !fs_has_kern_priv()) { sched_unlock(); return BF64_ERR_ACCESS; }
        if ((ent[1] & BFFS_ATTR_SYS)  && !fs_has_sys_priv())  { sched_unlock(); return BF64_ERR_ACCESS; }
        if (inuse_check_locked(drv, parent, base, ext))       { sched_unlock(); return BF64_ERR_IN_USE; }
    }
    sched_unlock();
    return BF64_OK;
}

static bool bffs_dir_has_inuse_file(const DriveInfo *di, uint16_t dir_id, int depth) {
    if (depth > 8) return false;
    for (uint32_t idx = 0; idx < di->max_slots; idx++) {
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        if (!bffs_read_dir_entry(di, (int)idx, ent)) return true;
        if (ent[0] != 1 || bffs_entry_parent(ent) != dir_id) continue;
        if (ent[1] & BFFS_ATTR_DIR) {
            if (bffs_dir_has_inuse_file(di, (uint16_t)(idx + 1U), depth + 1)) return true;
        } else {
            char nm[25], ex[9];
            bffs_extract_name_ext(ent, nm, ex);
            if (inuse_check_locked(di->ata_idx, dir_id, nm, ex)) return true;
        }
    }
    return false;
}

static bool bffs_dir_has_kern_file(const DriveInfo *di, uint16_t dir_id, int depth) {
    if (depth > 8) return false;
    for (uint32_t idx = 0; idx < di->max_slots; idx++) {
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        if (!bffs_read_dir_entry(di, (int)idx, ent)) return true;
        if (ent[0] != 1 || bffs_entry_parent(ent) != dir_id) continue;
        if (ent[1] & BFFS_ATTR_KERN) return true;
        if (ent[1] & BFFS_ATTR_DIR) {
            if (bffs_dir_has_kern_file(di, (uint16_t)(idx + 1U), depth + 1)) return true;
        }
    }
    return false;
}

static bool bffs_purge_dir_children(const DriveInfo *di, uint16_t dir_id, int depth) {
    if (depth > 8) return true;
    bffs_fat_invalidate();
    for (uint32_t idx = 0; idx < di->max_slots; idx++) {
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        if (!bffs_read_dir_entry(di, (int)idx, ent)) return false;
        if (ent[0] != 1 || bffs_entry_parent(ent) != dir_id) continue;
        if (ent[1] & BFFS_ATTR_DIR) {
            uint16_t sub_id = (uint16_t)(idx + 1U);
            reset_vts_in_dir(di->ata_idx, sub_id);
            if (!bffs_purge_dir_children(di, sub_id, depth + 1)) return false;
        } else {
            uint32_t head = pak_rd32(ent + 0x04);
            if (head >= 1U && (!bffs_free_chain(di, head) || !bffs_fat_flush())) return false;
        }
        k_memset(ent, 0, sizeof(ent));
        if (!bffs_write_dir_entry(di, (int)idx, ent)) return false;
    }
    return true;
}

void cmd_rmdir(const char *arg) {
    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(arg, &drv, raw, NULL) || raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    if (!fs_check_writable(&di)) return;
    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext) || ext[0] != 0) {
        sched_unlock();
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, parent, base, "", false, NULL, ent);
    if (idx == -2) { sched_unlock(); vga_shell_puts("error: device not found\n"); return; }
    if (idx < 0 || !(ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); vga_shell_puts("error: directory not found\n"); return; }
    bool is_sys = fs_has_sys_priv();
    if ((ent[1] & BFFS_ATTR_SYS) && !is_sys) {
        sched_unlock();
        vga_shell_puts("error: permission denied (system file)\n");
        return;
    }
    uint16_t dir_id = (uint16_t)(idx + 1);
    if (!fs_has_kern_priv() && bffs_dir_has_kern_file(&di, dir_id, 0)) {
        sched_unlock();
        vga_shell_puts("error: permission denied (kernel file)\n");
        return;
    }
    if (bffs_dir_has_inuse_file(&di, dir_id, 0)) {
        sched_unlock();
        vga_shell_puts("error: file is in use\n");
        return;
    }
    if (any_vt_uses_dir(drv, dir_id)) {
        if (!is_sys) {
            sched_unlock();
            vga_shell_puts("error: directory is in use\n");
            return;
        }
        reset_vts_in_dir(drv, dir_id);
    }
    int has_ch = bffs_dir_has_children(&di, dir_id);
    if (has_ch < 0) { sched_unlock(); vga_shell_puts("error: device not found\n"); return; }
    if (has_ch > 0) {
        if (!is_sys) {
            sched_unlock();
            vga_shell_puts("error: directory not empty\n");
            return;
        }
        if (!bffs_purge_dir_children(&di, dir_id, 0)) {
            sched_unlock();
            vga_shell_puts("error: device not found\n");
            return;
        }
    }

    k_memset(ent, 0, sizeof(ent));
    bool ok = bffs_write_dir_entry(&di, idx, ent);
    if (ok) fs_blk_flush(drv);
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    vga_shell_puts("removed dir ");
    vga_shell_puts(base);
    vga_shell_putchar('\n');
}

typedef struct {
    const char *name;
    bool        wildcard;
    uint16_t    found_slot;
    uint16_t    found_size;
} Bf64FindCtx;

static bool bf64_find_cb(uint16_t slot, const uint8_t *ent, uint32_t dsec,
                         const uint8_t *sec512, void *ctx) {
    (void)dsec; (void)sec512;
    Bf64FindCtx *c = (Bf64FindCtx *)ctx;
    if (ent[0] == 1) {
        char en[13];
        pak_extract_entry_name(ent, en);
        if (c->wildcard || k_strcasecmp(en, c->name) == 0) {
            c->found_slot = slot;
            c->found_size = pak_rd16(ent + 14);
            return false;
        }
    }
    return true;
}

bool fs_save_prog_buf(const char *arg, const uint8_t *buf, uint16_t bytes) {
    uint8_t drv = 0;
    char raw[64];
    if (!buf || !parse_drive_raw_path(arg, &drv, raw, NULL) || raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return false;
    }
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return false;
    }
    if (!fs_check_writable(&di)) return false;

    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) {
        sched_unlock();
        vga_shell_puts("error: invalid syntax\n");
        return false;
    }
    uint8_t chk_ent[BFFS_DIR_ENT_SIZE];
    int existing = bffs_find_entry_in(&di, parent, base, ext, false, NULL, chk_ent);
    sched_unlock();

    if (existing == -2) { vga_shell_puts("error: device not found\n"); return false; }
    bool target_is_dir  = (existing >= 0 && (chk_ent[1] & BFFS_ATTR_DIR) != 0);
    bool target_is_kern = is_sys_name_ext(base, ext) ||
                          (existing >= 0 && (chk_ent[1] & BFFS_ATTR_KERN) != 0);
    bool target_is_sys  = target_is_kern ||
                          (existing >= 0 && (chk_ent[1] & BFFS_ATTR_SYS) != 0);
    if (target_is_dir) {
        vga_shell_puts("error: file already exists\n");
        return false;
    }
    if (target_is_kern && !fs_has_kern_priv()) {
        vga_shell_puts("error: permission denied (kernel file)\n");
        return false;
    }
    if (target_is_sys && !fs_has_sys_priv()) {
        vga_shell_puts("error: permission denied (system file)\n");
        return false;
    }
    if (fs_inuse_check(drv, parent, base, ext)) {
        vga_shell_puts("error: file is in use\n");
        return false;
    }

    uint8_t attr = target_is_kern ? (uint8_t)(BFFS_ATTR_SYS | BFFS_ATTR_KERN)
                 : (target_is_sys ? BFFS_ATTR_SYS : BFFS_ATTR_BF);
    sched_lock();
    bool ok = bffs_write_file_2part_in(&di, parent, base, ext, attr, buf, bytes, NULL, 0, NULL, NULL);
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: disk full or write failed\n");
        return false;
    }
    vga_shell_puts("saved ");
    print_name_ext(base, ext);
    vga_shell_putchar('\n');
    return true;
}

bool fs_load_prog_buf(const char *arg, uint8_t *buf, uint32_t max_bytes) {
    uint8_t drv = 0;
    char raw[64];
    if (!buf || max_bytes == 0 || !parse_drive_raw_path(arg, &drv, raw, NULL) || raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return false;
    }
    if (raw[0] == '$' && raw[1] == 0) {
        cmd_dir_drive(fs_dev_id_to_letter(drv));
        return true;
    }
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return false;
    }

    uint32_t lim = (max_bytes > 0) ? (max_bytes - 1U) : 0U;
    if (lim > PROG_LIMIT) lim = PROG_LIMIT;

    if (di.fs_type == FS_BFFS) {
        sched_lock();
        uint16_t parent = 0;
        char base[25], ext[9];
        if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) {
            sched_unlock();
            vga_shell_puts("error: invalid syntax\n");
            return false;
        }

        bool wild = (base[0] == '*' && base[1] == 0 && ext[0] == 0);
        uint8_t ent[BFFS_DIR_ENT_SIZE];
        int idx = bffs_find_entry_in(&di, parent, base, ext, wild, NULL, ent);
        if (idx == -2) { sched_unlock(); vga_shell_puts("error: device not found\n"); return false; }
        if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); vga_shell_puts("error: file not found\n"); return false; }
        if ((ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv()) {
            sched_unlock();
            vga_shell_puts("error: permission denied (system file)\n");
            return false;
        }
        vga_shell_puts("loading ");
        print_name_ext(base, ext);
        vga_shell_puts("...\n");
        k_memset(buf, 0, max_bytes);
        bool ok = bffs_read_file(&di, ent, buf, lim);
        sched_unlock();
        if (!ok) {
            vga_shell_puts("error: device not found\n");
            return false;
        }
        buf[lim] = 0;
        return true;
    }

    /* Legacy BF64FS (Read-Only Load) */
    bool wild = (raw[0] == '*' && raw[1] == 0);
    Bf64FindCtx fc = { raw, wild, 0, 0 };
    sched_lock();
    int rc = pak_dir_scan(drv, di.base_lba, di.max_slots, false, bf64_find_cb, &fc);
    if (rc == PAK_DIR_IOERR) {
        sched_unlock();
        vga_shell_puts("error: device not found\n");
        return false;
    }
    if (fc.found_slot == 0) {
        sched_unlock();
        vga_shell_puts("error: file not found\n");
        return false;
    }

    vga_shell_puts("loading ");
    vga_shell_puts(raw);
    vga_shell_puts("...\n");
    k_memset(buf, 0, max_bytes);
    uint32_t slot_lba = di.data_lba + (uint32_t)(fc.found_slot - 1U) * 32U;
    bool ok = fs_blk_read(drv, slot_lba, 32, fs_slot_buf);
    if (ok) {
        uint32_t copy_sz = (lim < (uint32_t)sizeof(fs_slot_buf)) ? lim : (uint32_t)sizeof(fs_slot_buf);
        k_memcpy(buf, fs_slot_buf, copy_sz);
    }
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: device not found\n");
        return false;
    }
    buf[lim] = 0;
    return true;
}

int fs_read_raw_file(const char *path, uint8_t *buf, uint32_t max_bytes, uint32_t *out_bytes) {
    if (out_bytes) *out_bytes = 0;
    if (!path || !buf || max_bytes == 0) return 4;

    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(path, &drv, raw, NULL) || raw[0] == 0) return 4;

    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) return 4;

    sched_lock();
    if (di.fs_type == FS_BFFS) {
        uint16_t parent = 0;
        char base[25], ext[9];
        if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) { sched_unlock(); return 4; }
        if (is_sys_name_ext(base, ext) && !fs_has_sys_priv()) { sched_unlock(); return 2; }

        uint8_t ent[BFFS_DIR_ENT_SIZE];
        int idx = bffs_find_entry_in(&di, parent, base, ext, false, NULL, ent);
        if (idx == -2) { sched_unlock(); return 4; }
        if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return 1; }
        if ((ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv() && k_strcasecmp(ext, "HLP") != 0) {
            sched_unlock();
            return BF64_ERR_ACCESS;
        }
        if (inuse_check_locked(drv, parent, base, ext)) { sched_unlock(); return BF64_ERR_IN_USE; }

        uint32_t fsz = pak_rd32(ent + 0x08);
        uint32_t to_read = (fsz > max_bytes) ? max_bytes : fsz;
        uint32_t done = 0;
        if (to_read > 0 && !bffs_read_file_2part(&di, ent, buf, to_read, NULL, 0, &done)) {
            sched_unlock();
            return 4;
        }
        sched_unlock();
        if (out_bytes) *out_bytes = done;
        return 0;
    }

    /* Legacy BF64FS (Read-Only) */
    Bf64FindCtx fc = { raw, false, 0, 0 };
    if (pak_dir_scan(drv, di.base_lba, di.max_slots, false, bf64_find_cb, &fc) == PAK_DIR_IOERR) {
        sched_unlock();
        return 4;
    }
    if (fc.found_slot == 0) { sched_unlock(); return 1; }
    uint32_t slot_lba = di.data_lba + (uint32_t)(fc.found_slot - 1U) * 32U;
    uint32_t fsz = fc.found_size;
    if (fsz > max_bytes) fsz = max_bytes;
    if (!fs_blk_read(drv, slot_lba, 32, fs_slot_buf)) { sched_unlock(); return 4; }
    if (fsz > sizeof(fs_slot_buf)) fsz = (uint32_t)sizeof(fs_slot_buf);
    k_memcpy(buf, fs_slot_buf, fsz);
    sched_unlock();
    if (out_bytes) *out_bytes = fsz;
    return 0;
}

int fs_write_raw_file(const char *path, const uint8_t *buf, uint32_t bytes) {
    if (!path || (!buf && bytes > 0U)) return BF64_ERR_IO;

    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(path, &drv, raw, NULL) || raw[0] == 0) return BF64_ERR_IO;

    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) return BF64_ERR_IO;
    if (di.hw_ro) return BF64_ERR_HW_RO;
    if (di.fs_type != FS_BFFS || (di.sw_ro && !fs_has_sys_priv())) return BF64_ERR_RO;

    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) { sched_unlock(); return BF64_ERR_IO; }

    uint8_t chk_ent[BFFS_DIR_ENT_SIZE];
    int existing = bffs_find_entry_in(&di, parent, base, ext, false, NULL, chk_ent);
    if (existing == -2) { sched_unlock(); return BF64_ERR_IO; }
    if (existing >= 0 && (chk_ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return BF64_ERR_ACCESS; }
    bool target_kern = is_sys_name_ext(base, ext) ||
                       (existing >= 0 && (chk_ent[1] & BFFS_ATTR_KERN) != 0);
    bool target_sys  = target_kern ||
                       (existing >= 0 && (chk_ent[1] & BFFS_ATTR_SYS) != 0);
    if (target_kern && !fs_has_kern_priv()) { sched_unlock(); return BF64_ERR_ACCESS; }
    if (target_sys  && !fs_has_sys_priv())  { sched_unlock(); return BF64_ERR_ACCESS; }
    if (inuse_check_locked(drv, parent, base, ext)) { sched_unlock(); return BF64_ERR_IN_USE; }

    uint8_t attr = target_kern ? (uint8_t)(BFFS_ATTR_SYS | BFFS_ATTR_KERN)
                 : (target_sys ? BFFS_ATTR_SYS : BFFS_ATTR_BF);
    bool ok = bffs_write_file_2part_in(&di, parent, base, ext, attr, buf, bytes, NULL, 0, NULL, NULL);
    sched_unlock();
    return ok ? BF64_OK : BF64_ERR_IO;
}

void cmd_del_file(const char *arg) {
    uint8_t drv = 0;
    char raw[64];
    if (!parse_drive_raw_path(arg, &drv, raw, NULL) || raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted) { vga_shell_puts("error: device not found\n"); return; }
    if (!fs_check_writable(&di)) return;

    sched_lock();
    uint16_t parent = 0;
    char base[25], ext[9];
    if (!resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) {
        sched_unlock();
        vga_shell_puts("error: file not found\n");
        return;
    }
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, parent, base, ext, false, NULL, ent);
    sched_unlock();

    if (idx == -2) { vga_shell_puts("error: device not found\n"); return; }
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) { vga_shell_puts("error: file not found\n"); return; }
    if (((ent[1] & BFFS_ATTR_KERN) || is_sys_name_ext(base, ext)) && !fs_has_kern_priv()) {
        vga_shell_puts("error: permission denied (kernel file)\n");
        return;
    }
    if ((ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv()) {
        vga_shell_puts("error: permission denied (system file)\n");
        return;
    }
    if (fs_inuse_check(drv, parent, base, ext)) {
        vga_shell_puts("error: file is in use\n");
        return;
    }

    sched_lock();
    bffs_fat_invalidate();
    idx = bffs_find_entry_in(&di, parent, base, ext, false, NULL, ent);
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) {
        sched_unlock();
        vga_shell_puts("error: file not found\n");
        return;
    }
    if (!bffs_free_chain(&di, pak_rd32(ent + 0x04)) || !bffs_fat_flush()) {
        sched_unlock();
        vga_shell_puts("error: device not found\n");
        return;
    }
    k_memset(ent, 0, sizeof(ent));
    bool ok = bffs_write_dir_entry(&di, idx, ent);
    if (ok) fs_blk_flush(drv);
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: device not found\n");
        return;
    }

    vga_shell_puts("deleted ");
    print_name_ext(base, ext);
    vga_shell_putchar('\n');
}

void cmd_rename_file(const char *arg) {
    char tok1[64], tok2[64];
    const char *p = arg;
    if (!parse_token(&p, tok1, 62) || !parse_token(&p, tok2, 62)) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    p = pak_skip_spaces(p);
    if (*p != 0) { vga_shell_puts("error: invalid syntax\n"); return; }

    uint8_t drv1 = 0;
    const char *old_raw = tok1;
    uint32_t dskip1 = 0U;
    if (parse_drive_prefix_str(tok1, &drv1, &dskip1)) {
        if (tok1[dskip1] == 0) {
            vga_shell_puts("error: invalid syntax\n");
            return;
        }
        old_raw = tok1 + dskip1;
    } else if ((tok1[0] && tok1[1] == ':') || (tok1[0] && tok1[1] && tok1[2] == ':')) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    } else {
        if (!fs_letter_to_dev_id(*cur_drv_ptr(), &drv1)) {
            vga_shell_puts("error: invalid syntax\n");
            return;
        }
    }
    const char *new_raw = tok2;
    uint8_t drv2 = 0;
    uint32_t dskip2 = 0U;
    if (parse_drive_prefix_str(tok2, &drv2, &dskip2)) {
        if (drv2 != drv1 || tok2[dskip2] == 0) {
            vga_shell_puts("error: invalid syntax\n");
            return;
        }
        new_raw = tok2 + dskip2;
    } else if ((tok2[0] && tok2[1] == ':') || (tok2[0] && tok2[1] && tok2[2] == ':')) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }

    DriveInfo di;
    if (!fs_probe_drive(drv1, &di) || !di.formatted) {
        vga_shell_puts("error: device not found\n");
        return;
    }
    if (!fs_check_writable(&di)) return;

    sched_lock();
    uint16_t old_parent = 0, new_parent = 0;
    char old_base[25], old_ext[9], new_base[25], new_ext[9];
    if (!resolve_bffs_file_path(&di, drv1, old_raw, &old_parent, old_base, old_ext) ||
        !resolve_bffs_file_path(&di, drv1, new_raw, &new_parent, new_base, new_ext)) {
        sched_unlock();
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    uint8_t old_ent[BFFS_DIR_ENT_SIZE];
    int old_idx = bffs_find_entry_in(&di, old_parent, old_base, old_ext, false, NULL, old_ent);
    uint8_t new_ent[BFFS_DIR_ENT_SIZE];
    int new_idx = (old_idx >= 0) ? bffs_find_entry_in(&di, new_parent, new_base, new_ext, false, NULL, new_ent) : -1;
    sched_unlock();

    if ((is_sys_name_ext(old_base, old_ext) || is_sys_name_ext(new_base, new_ext)) && !fs_has_kern_priv()) {
        vga_shell_puts("error: permission denied (kernel file)\n");
        return;
    }
    if (old_idx == -2 || new_idx == -2) { vga_shell_puts("error: device not found\n"); return; }
    if (old_idx < 0)   { vga_shell_puts("error: file not found\n"); return; }
    if ((old_ent[1] & BFFS_ATTR_KERN) && !fs_has_kern_priv()) {
        vga_shell_puts("error: permission denied (kernel file)\n");
        return;
    }
    if ((old_ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv()) {
        vga_shell_puts("error: permission denied (system file)\n");
        return;
    }
    if (old_ent[1] & BFFS_ATTR_DIR) {
        sched_lock();
        bool dir_busy = bffs_dir_has_inuse_file(&di, (uint16_t)(old_idx + 1), 0);
        sched_unlock();
        if (dir_busy) {
            vga_shell_puts("error: file is in use\n");
            return;
        }
    } else if (fs_inuse_check(drv1, old_parent, old_base, old_ext)) {
        vga_shell_puts("error: file is in use\n");
        return;
    }
    if ((old_ent[1] & BFFS_ATTR_DIR) && new_ext[0] != 0) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    if (new_idx >= 0) {
        if ((new_ent[1] & BFFS_ATTR_KERN) && !fs_has_kern_priv()) vga_shell_puts("error: permission denied (kernel file)\n");
        else if ((new_ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv()) vga_shell_puts("error: permission denied (system file)\n");
        else vga_shell_puts("error: file already exists\n");
        return;
    }

    sched_lock();
    old_idx = bffs_find_entry_in(&di, old_parent, old_base, old_ext, false, NULL, old_ent);
    if (old_idx < 0) { sched_unlock(); vga_shell_puts("error: file not found\n"); return; }
    if (old_ent[1] & BFFS_ATTR_DIR) {
        uint16_t old_dir_id = (uint16_t)(old_idx + 1);
        uint16_t walk = new_parent;
        for (int depth = 0; walk != 0 && depth < 16; depth++) {
            if (walk == old_dir_id) {
                sched_unlock();
                vga_shell_puts("error: invalid move (directory cycle)\n");
                return;
            }
            uint8_t pent[BFFS_DIR_ENT_SIZE];
            if (!bffs_read_dir_entry(&di, (int)walk - 1, pent) || pent[0] != 1) break;
            walk = bffs_entry_parent(pent);
        }
    }
    pak_wr16(old_ent + 0x02, new_parent);
    bffs_store_name_ext(old_ent, new_base, new_ext);
    bool ok = bffs_write_dir_entry(&di, old_idx, old_ent);
    if (ok) {
        fs_blk_flush(drv1);
        if (old_ent[1] & BFFS_ATTR_DIR) refresh_vts_path(&di, drv1);
    }
    sched_unlock();
    if (!ok) {
        vga_shell_puts("error: device not found\n");
        return;
    }

    vga_shell_puts("renamed ");
    print_name_ext(old_base, old_ext);
    vga_shell_puts(" -> ");
    print_name_ext(new_base, new_ext);
    vga_shell_putchar('\n');
}

static bool load_bf_raw_bytes(const DriveInfo *di, const char *full,
                              int bffs_idx, const uint8_t ent[BFFS_DIR_ENT_SIZE],
                              uint16_t legacy_slot, uint16_t legacy_sz,
                              uint8_t *dst_buf, uint32_t *out_sz) {
    uint32_t raw_sz = 0;
    k_memset(dst_buf, 0, PROG_RAM_SIZE);
    sched_lock();
    if (di->fs_type == FS_BFFS) {
        if (bffs_idx < 0) { sched_unlock(); vga_shell_puts("error: file not found\n"); return false; }
        raw_sz = pak_rd32(ent + 0x08);
        if (raw_sz > PROG_LIMIT) raw_sz = PROG_LIMIT;
        if (!bffs_read_file(di, ent, dst_buf, raw_sz)) {
            sched_unlock();
            vga_shell_puts("error: device not found\n");
            return false;
        }
    } else {
        uint16_t slot = legacy_slot;
        raw_sz = legacy_sz;
        if (slot == 0) {
            Bf64FindCtx fc = { full, false, 0, 0 };
            if (pak_dir_scan(di->ata_idx, di->base_lba, di->max_slots, false, bf64_find_cb, &fc) == PAK_DIR_IOERR) {
                sched_unlock();
                vga_shell_puts("error: device not found\n");
                return false;
            }
            if (fc.found_slot == 0) { sched_unlock(); vga_shell_puts("error: file not found\n"); return false; }
            slot = fc.found_slot;
            raw_sz = fc.found_size;
        }
        if (raw_sz > PROG_LIMIT) raw_sz = PROG_LIMIT;
        uint32_t slot_lba = di->data_lba + (uint32_t)(slot - 1U) * 32U;
        if (!fs_blk_read(di->ata_idx, slot_lba, 32, dst_buf)) {
            sched_unlock();
            vga_shell_puts("error: device not found\n");
            return false;
        }
    }
    sched_unlock();
    *out_sz = raw_sz;
    return true;
}

static void run_bf_from_drive(const DriveInfo *di, uint16_t parent_id, const char *base, const char *full,
                              int bffs_idx, const uint8_t ent[BFFS_DIR_ENT_SIZE],
                              uint16_t legacy_slot, uint16_t legacy_sz) {
    uint16_t owner = sched_current_tid();
    uint8_t *raw_buf = (uint8_t *)kalloc(PROG_RAM_SIZE, owner);
    bool heap_alloc = (raw_buf != NULL);
    if (!raw_buf) {
#ifdef BF64_HOST_TEST
        static uint8_t s_raw_buf[PROG_RAM_SIZE];
        raw_buf = s_raw_buf;
#else
        volatile uintptr_t raw_addr = (uintptr_t)(BF_WORK_EXEC_ADDR + 16384U);
        raw_buf = (uint8_t *)raw_addr;
#endif
    }

    uint32_t raw_sz = 0;
    if (load_bf_raw_bytes(di, full, bffs_idx, ent, legacy_slot, legacy_sz, raw_buf, &raw_sz)) {
        bool locked = (di->fs_type == FS_BFFS) && fs_inuse_acquire(di->ata_idx, parent_id, base, "BF");
        set_cur_bfc_dir_id(parent_id);
        bf_exec_file_via_sys(di, base, raw_buf, raw_sz);
        if (locked) fs_inuse_release(di->ata_idx, parent_id, base, "BF");
    }
    if (heap_alloc) kfree(raw_buf);
}

static bool bffs_validate_sys1_header(const DriveInfo *di, const uint8_t ent[BFFS_DIR_ENT_SIZE]) {
    uint32_t file_sz = pak_rd32(ent + 0x08);
    if (file_sz < (uint32_t)sizeof(SysBinHeader)) return false;

    SysBinHeader hdr;
    uint32_t done = 0;
    sched_lock();
    bool rok = bffs_read_file_2part(di, ent, (uint8_t *)&hdr, (uint32_t)sizeof(hdr), NULL, 0, &done);
    sched_unlock();
    if (!rok || done != (uint32_t)sizeof(hdr)) return false;
    if (hdr.magic != SYS1_MAGIC || hdr.abi_version != SYS1_ABI_VER) return false;
    if (hdr.image_size < (uint32_t)sizeof(SysBinHeader) || hdr.image_size > file_sz) return false;
    if (hdr.entry_off < (uint32_t)sizeof(SysBinHeader) || hdr.entry_off >= hdr.image_size) return false;

    if (hdr.load_addr == 0U) {
        if (hdr.reloc_off < hdr.image_size || hdr.reloc_off > file_sz) return false;
        if (hdr.reloc_count > (file_sz - hdr.reloc_off) / 4U) return false;
        if (hdr.bss_size > 512U * 1024U || hdr.image_size > 512U * 1024U - hdr.bss_size) return false;
        return true;
    }

    uint32_t slot_max = 0;
    if (hdr.load_addr == BF_SYS_LOAD_ADDR)        slot_max = BF_SYS_MAX_BYTES;
    else if (hdr.load_addr == EDIT_SYS_LOAD_ADDR) slot_max = EDIT_SYS_MAX_BYTES;
    else if (hdr.load_addr == OS_SYS_LOAD_ADDR)   slot_max = OS_SYS_MAX_BYTES;
    else if (hdr.load_addr == TERM_SYS_LOAD_ADDR) slot_max = TERM_SYS_MAX_BYTES;
    else return false;

    if (hdr.image_size > slot_max || hdr.bss_size > slot_max - hdr.image_size) return false;
    return true;
}

static bool has_path_sep(const char *tok) {
    for (const char *p = tok; *p; p++) {
        if (*p == ':' || *p == '\\' || *p == '/') return true;
    }
    return false;
}

static bool resolve_exec_in_dir(uint8_t drv, const char *dir_path,
                                const char *base, const char *ext,
                                DriveInfo *out_di, uint16_t *out_parent,
                                uint8_t out_ent[BFFS_DIR_ENT_SIZE]) {
    DriveInfo di;
    if (!fs_probe_drive(drv, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;
    sched_lock();
    uint16_t cur = 0;
    if (dir_path && dir_path[0]) {
        const char *p = dir_path;
        while (*p == '/' || *p == '\\') p++;
        while (*p) {
            char seg[25];
            int n = 0;
            while (*p && *p != '/' && *p != '\\') {
                if (n < 24) seg[n++] = *p;
                p++;
            }
            seg[n] = 0;
            while (*p == '/' || *p == '\\') p++;
            if (n == 0) continue;
            uint8_t dent[BFFS_DIR_ENT_SIZE];
            int didx = bffs_find_entry_in(&di, cur, seg, "", false, NULL, dent);
            if (didx < 0 || !(dent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
            cur = (uint16_t)(didx + 1);
        }
    }
    int idx = bffs_find_entry_in(&di, cur, base, ext, false, NULL, out_ent);
    sched_unlock();
    if (idx < 0 || (out_ent[1] & BFFS_ATTR_DIR)) return false;
    *out_di = di;
    *out_parent = cur;
    return true;
}

/* Resolve executable token via explicit path, current dir, or PATH (auto-completing .SYS) */
static bool resolve_exec_target(const char *line, bool allow_path_search,
                                DriveInfo *out_di, uint16_t *out_parent,
                                char out_base[25], char out_ext[9],
                                uint8_t out_ent[BFFS_DIR_ENT_SIZE],
                                const char **out_rest, bool *out_kern_denied) {
    if (out_kern_denied) *out_kern_denied = false;
    const char *p = line;
    char tok[64];
    if (!parse_token(&p, tok, 62)) return false;
    if (out_rest) *out_rest = pak_skip_spaces(p);

    bool explicit_path = has_path_sep(tok);
    uint8_t drv = 0;
    const char *raw = tok;
    uint32_t dskip = 0U;
    if (parse_drive_prefix_str(tok, &drv, &dskip)) {
        if (tok[dskip] == 0) return false;
        raw = tok + dskip;
    } else if ((tok[0] && tok[1] == ':') || (tok[0] && tok[1] && tok[2] == ':')) {
        return false;
    } else {
        if (!fs_letter_to_dev_id(*cur_drv_ptr(), &drv)) return false;
    }

    /* 1. Try explicit path or current working directory first */
    DriveInfo di;
    if (fs_probe_drive(drv, &di) && di.formatted && di.fs_type == FS_BFFS) {
        sched_lock();
        uint16_t parent = 0;
        char base[25], ext[9];
        if (resolve_bffs_file_path(&di, drv, raw, &parent, base, ext)) {
            if (ext[0] == 0) { ext[0] = 'S'; ext[1] = 'Y'; ext[2] = 'S'; ext[3] = 0; }
            if (is_sys_name_ext(base, ext) && !fs_has_kern_priv()) {
                sched_unlock();
                if (out_kern_denied) *out_kern_denied = true;
                return false;
            }
            int idx = bffs_find_entry_in(&di, parent, base, ext, false, NULL, out_ent);
            sched_unlock();
            if (idx >= 0 && !(out_ent[1] & BFFS_ATTR_DIR)) {
                *out_di = di;
                *out_parent = parent;
                k_memcpy(out_base, base, 25);
                k_memcpy(out_ext,  ext,  9);
                return true;
            }
        } else {
            sched_unlock();
        }
    }

    /* 2. If bare name (no path/drive), search semicolon-separated PATH directories */
    if (!allow_path_search || explicit_path) return false;

    char base[25], ext[9];
    int bi = 0, ei = 0;
    bool in_ext = false;
    for (const char *q = raw; *q; q++) {
        if (*q == '.' && !in_ext) { in_ext = true; continue; }
        if (!in_ext) { if (bi < 24) base[bi++] = k_toupper(*q); }
        else         { if (ei < 8)  ext[ei++]  = k_toupper(*q); }
    }
    base[bi] = 0;
    ext[ei]  = 0;
    if (bi == 0) return false;
    if (ei == 0) { ext[0] = 'S'; ext[1] = 'Y'; ext[2] = 'S'; ext[3] = 0; }
    if (is_sys_name_ext(base, ext) && !fs_has_kern_priv()) {
        if (out_kern_denied) *out_kern_denied = true;
        return false;
    }

    const char *pp = s_exec_path;
    for (int iter = 0; *pp && iter < 8; iter++) {
        while (*pp == ';' || *pp == ' ') pp++;
        if (!*pp) break;
        char entry[64];
        int en = 0;
        while (*pp && *pp != ';') {
            if (en < 63) entry[en++] = *pp;
            pp++;
        }
        while (en > 0 && entry[en - 1] == ' ') en--;
        entry[en] = 0;
        if (en == 0) continue;

        uint8_t pdrv = 0; /* default C: */
        const char *dpath = entry;
        uint32_t pskip = 0U;
        if (parse_drive_prefix_str(entry, &pdrv, &pskip)) {
            dpath = entry + pskip;
        } else if ((entry[0] && entry[1] == ':') || (entry[0] && entry[1] && entry[2] == ':')) {
            continue;
        }
        if (resolve_exec_in_dir(pdrv, dpath, base, ext, out_di, out_parent, out_ent)) {
            k_memcpy(out_base, base, 25);
            k_memcpy(out_ext,  ext,  9);
            return true;
        }
    }

    /* 3. Fallback: look up registered app name in C:\SYSTEM\APPS.DB */
    if (!in_ext) {
        char app_path[64];
        if (fs_apps_lookup_exec(base, app_path)) {
            uint8_t c_dev = 0;
            DriveInfo cdi;
            if (fs_letter_to_dev_id('C', &c_dev) &&
                fs_probe_drive(c_dev, &cdi) && cdi.formatted && cdi.fs_type == FS_BFFS) {
                sched_lock();
                uint16_t ap_parent = 0;
                char ap_base[25], ap_ext[9];
                if (resolve_bffs_file_path(&cdi, c_dev, app_path, &ap_parent, ap_base, ap_ext)) {
                    int idx = bffs_find_entry_in(&cdi, ap_parent, ap_base, ap_ext, false, NULL, out_ent);
                    sched_unlock();
                    if (idx >= 0 && !(out_ent[1] & BFFS_ATTR_DIR)) {
                        *out_di = cdi;
                        *out_parent = ap_parent;
                        k_memcpy(out_base, ap_base, 25);
                        k_memcpy(out_ext,  ap_ext,  9);
                        return true;
                    }
                } else {
                    sched_unlock();
                }
            }
        }
    }
    return false;
}

static bool exec_bffs_app_file(const DriveInfo *di, uint16_t parent, const char *base,
                               const uint8_t ent[BFFS_DIR_ENT_SIZE]) {
    uint32_t sz = pak_rd32(ent + 0x08);
    if (sz < 512U || sz > 512U * 1024U) {
        vga_shell_puts("error: invalid program (bad header)\n");
        return true;
    }
    uint8_t *buf = (uint8_t *)kalloc(sz, TID_KERNEL);
    if (!buf) {
        vga_shell_puts("error: out of memory\n");
        return true;
    }
    sched_lock();
    bool ok = bffs_read_file(di, ent, buf, sz);
    sched_unlock();
    if (!ok) {
        kfree(buf);
        vga_shell_puts("error: device not found\n");
        return true;
    }
    bool locked = fs_inuse_acquire(di->ata_idx, parent, base, "APP");
    (void)app_launch_bf64app_buf(buf, sz);
    if (locked) fs_inuse_release(di->ata_idx, parent, base, "APP");
    kfree(buf);
    return true;
}

void cmd_run_file(const char *arg) {
    DriveInfo di;
    uint16_t parent = 0;
    char base[25], ext[9];
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    const char *rest = NULL;
    bool kern_denied = false;

    if (!resolve_exec_target(arg, true, &di, &parent, base, ext, ent, &rest, &kern_denied)) {
        if (kern_denied) vga_shell_puts("error: permission denied (kernel file)\n");
        else             vga_shell_puts("error: file not found\n");
        return;
    }
    if (k_strcasecmp(ext, "BF") == 0) {
        vga_shell_puts("error: unsupported file type (use BF RUN)\n");
        return;
    }
    if (k_strcasecmp(ext, "APP") == 0) {
        (void)exec_bffs_app_file(&di, parent, base, ent);
        return;
    }
    if (k_strcasecmp(ext, "SYS") != 0) {
        vga_shell_puts("error: unsupported file type\n");
        return;
    }
    if (!bffs_validate_sys1_header(&di, ent)) {
        vga_shell_puts("error: invalid program (bad header)\n");
        return;
    }
    if (sys_exec_sys_file(di.ata_idx, parent, base, ext, rest)) {
        return;
    }
    vga_shell_puts("error: unsupported system module\n");
}

typedef struct {
    DriveInfo di;
    uint16_t  parent;
    char      raw[64];
    char      base[25];
    uint8_t   ent[BFFS_DIR_ENT_SIZE];
    int       bffs_idx;
    uint16_t  legacy_slot;
    uint16_t  legacy_sz;
} BfTarget;

static bool resolve_bf_target(const char *arg, BfTarget *t) {
    uint8_t drv = 0;
    k_memset(t, 0, sizeof(*t));
    t->bffs_idx = -1;
    if (!parse_drive_raw_path(arg, &drv, t->raw, NULL) || t->raw[0] == 0) {
        vga_shell_puts("error: invalid syntax\n");
        return false;
    }
    if (!fs_probe_drive(drv, &t->di) || !t->di.formatted) {
        vga_shell_puts("error: device not found\n");
        return false;
    }

    char ext[9];
    sched_lock();
    if (t->di.fs_type == FS_BFFS) {
        if (!resolve_bffs_file_path(&t->di, drv, t->raw, &t->parent, t->base, ext)) {
            sched_unlock();
            vga_shell_puts("error: file not found\n");
            return false;
        }
        if (is_sys_name_ext(t->base, ext) && !fs_has_kern_priv()) {
            sched_unlock();
            vga_shell_puts("error: permission denied (kernel file)\n");
            return false;
        }
        t->bffs_idx = bffs_find_entry_in(&t->di, t->parent, t->base, ext, false, NULL, t->ent);
        sched_unlock();
        if (t->bffs_idx == -2) { vga_shell_puts("error: device not found\n"); return false; }
        if (t->bffs_idx < 0 || (t->ent[1] & BFFS_ATTR_DIR)) { vga_shell_puts("error: file not found\n"); return false; }
        if ((t->ent[1] & BFFS_ATTR_SYS) && !fs_has_sys_priv()) {
            vga_shell_puts("error: permission denied (system file)\n");
            return false;
        }
    } else {
        if (!fs_split_name_ext(t->raw, t->base, ext)) { sched_unlock(); vga_shell_puts("error: invalid syntax\n"); return false; }
        Bf64FindCtx fc = { t->raw, false, 0, 0 };
        int rc = pak_dir_scan(drv, t->di.base_lba, t->di.max_slots, false, bf64_find_cb, &fc);
        sched_unlock();
        if (rc == PAK_DIR_IOERR) { vga_shell_puts("error: device not found\n"); return false; }
        if (fc.found_slot == 0)  { vga_shell_puts("error: file not found\n"); return false; }
        t->legacy_slot = fc.found_slot;
        t->legacy_sz   = fc.found_size;
    }

    if (ext[0] == 0) { vga_shell_puts("error: file extension required\n"); return false; }
    if (k_strcasecmp(ext, "BF") != 0) { vga_shell_puts("error: unsupported file type\n"); return false; }
    return true;
}

void cmd_bf_run_file(const char *arg) {
    BfTarget t;
    if (!resolve_bf_target(arg, &t)) return;
    run_bf_from_drive(&t.di, t.parent, t.base, t.raw, t.bffs_idx, t.ent, t.legacy_slot, t.legacy_sz);
}

typedef struct {
    DriveInfo di;
    uint16_t  parent_id;
    bool      inuse_locked;
    char      base[25];
    uint32_t  raw_sz;
    uint8_t   src[PROG_RAM_SIZE];
} BgBfJob;

static void bg_bf_task_entry(void *arg) {
    BgBfJob *job = (BgBfJob *)arg;
    if (!job) return;
    set_cur_bfc_dir_id(job->parent_id);
    bf_exec_file_direct(&job->di, job->base, job->src, job->raw_sz);
    if (job->inuse_locked) fs_inuse_release(job->di.ata_idx, job->parent_id, job->base, "BF");
    kfree(job);
}

bool fs_bg_launch_bf(const char *arg) {
    BfTarget t;
    if (!resolve_bf_target(arg, &t)) return false;

    BgBfJob *job = (BgBfJob *)kalloc((uint32_t)sizeof(BgBfJob), TID_KERNEL);
    if (!job) {
        vga_shell_puts("error: out of memory\n");
        return false;
    }
    job->di = t.di;
    job->parent_id = t.parent;
    job->inuse_locked = false;
    k_memcpy(job->base, t.base, sizeof(job->base));
    if (!load_bf_raw_bytes(&t.di, t.raw, t.bffs_idx, t.ent, t.legacy_slot, t.legacy_sz, job->src, &job->raw_sz)) {
        kfree(job);
        return false;
    }

    if (t.di.fs_type == FS_BFFS) {
        job->inuse_locked = fs_inuse_acquire(t.di.ata_idx, t.parent, t.base, "BF");
    }

    char tname[16];
    int tp = 0;
    tname[0] = 0;
    pak_sb_append(tname, &tp, (int)sizeof(tname), "BF:");
    pak_sb_append(tname, &tp, (int)sizeof(tname), t.base);

    sched_lock();
    int tid = sched_spawn(tname, bg_bf_task_entry, job,
                          sched_current_vt(), 2U, 2U, sched_current_priv());
    if (tid >= 0) {
        kheap_set_owner(job, (uint16_t)tid);
    }
    sched_unlock();
    if (tid < 0) {
        if (job->inuse_locked) fs_inuse_release(t.di.ata_idx, t.parent, t.base, "BF");
        kfree(job);
        vga_shell_puts("error: task table full or out of memory\n");
        return false;
    }
    vga_shell_puts("started background task TID=");
    vga_shell_put_u32((uint32_t)tid);
    vga_shell_puts(" (");
    vga_shell_puts(t.base);
    vga_shell_puts(".BF)\n");
    return true;
}

bool fs_try_exec_direct(const char *line) {
    DriveInfo di;
    uint16_t parent = 0;
    char base[25], ext[9];
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    const char *rest = NULL;
    bool kern_denied = false;

    if (!resolve_exec_target(line, true, &di, &parent, base, ext, ent, &rest, &kern_denied)) {
        if (kern_denied) {
            vga_shell_puts("error: permission denied (kernel file)\n");
            return true;
        }
        return false;
    }

    if (k_strcasecmp(ext, "BF") == 0) {
        vga_shell_puts("error: unsupported file type (use BF RUN)\n");
        return true;
    }
    if (k_strcasecmp(ext, "APP") == 0) {
        return exec_bffs_app_file(&di, parent, base, ent);
    }
    if (k_strcasecmp(ext, "SYS") != 0) {
        vga_shell_puts("error: unsupported file type\n");
        return true;
    }
    if (!bffs_validate_sys1_header(&di, ent)) {
        vga_shell_puts("error: invalid program (bad header)\n");
        return true;
    }
    if (sys_exec_sys_file(di.ata_idx, parent, base, ext, rest)) {
        return true;
    }
    vga_shell_puts("error: unsupported system module\n");
    return true;
}

/* --- Phase 8: FM.SYS Directory Enumeration, Copy & Move --- */

bool fs_list_dir(char drv_ltr, uint16_t dir_id, FmDirEntry *out, uint32_t max_entries,
                 uint32_t *out_count, uint16_t *out_parent_id) {
    if (out_count) *out_count = 0U;
    if (out_parent_id) *out_parent_id = 0U;
    uint8_t dev_id = 0;
    if (!fs_letter_to_dev_id(drv_ltr, &dev_id)) return false;

    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;

    uint32_t cnt = 0U;
    uint16_t par = 0U;
    sched_lock();
    for (uint32_t s = 0; s < di.dir_secs; s++) {
        if (!fs_blk_read(dev_id, di.dir_lba + s, 1, fs_sec_buf)) {
            sched_unlock();
            return false;
        }
        for (uint32_t e = 0; e < 8U; e++) {
            uint32_t slot = s * 8U + e;
            const uint8_t *ent = fs_sec_buf + e * BFFS_DIR_ENT_SIZE;
            if (ent[0] != 1U) continue;
            uint16_t ent_parent = pak_rd16(ent + 2);
            if (dir_id > 0U && slot + 1U == (uint32_t)dir_id) {
                par = ent_parent;
            }
            if (ent_parent != dir_id) continue;
            if (out && cnt < max_entries) {
                FmDirEntry *dst = &out[cnt];
                k_memset(dst, 0, sizeof(*dst));
                int bi = 0;
                while (bi < 24 && ent[16 + bi]) { dst->base[bi] = (char)ent[16 + bi]; bi++; }
                dst->base[bi] = 0;
                int ei = 0;
                while (ei < 8 && ent[40 + ei]) { dst->ext[ei] = (char)ent[40 + ei]; ei++; }
                dst->ext[ei] = 0;
                dst->size   = pak_rd32(ent + 0x08);
                dst->attr   = ent[1];
                dst->is_dir = (ent[1] & BFFS_ATTR_DIR) ? 1U : 0U;
                dst->dir_id = (uint16_t)(slot + 1U);
                cnt++;
            }
        }
    }
    sched_unlock();

    if (out_count) *out_count = cnt;
    if (out_parent_id) *out_parent_id = par;
    return true;
}

int fs_copy_file(const char *src_path, const char *dst_path) {
    if (!src_path || !src_path[0] || !dst_path || !dst_path[0]) return BF64_ERR_INVALID;
    uint32_t cap = 131072U;
    uint8_t *buf = (uint8_t *)kalloc(cap, TID_KERNEL);
    if (!buf) return BF64_ERR_NO_MEM;
    uint32_t bytes = 0U;
    for (;;) {
        int rrc = fs_read_raw_file(src_path, buf, cap, &bytes);
        if (rrc != BF64_OK) {
            kfree(buf);
            return rrc;
        }
        if (bytes < cap || cap >= (4U * 1024U * 1024U)) break;
        uint32_t ncap = cap * 2U;
        uint8_t *nb = (uint8_t *)krealloc(buf, ncap, TID_KERNEL);
        if (!nb) {
            kfree(buf);
            return BF64_ERR_NO_MEM;
        }
        buf = nb;
        cap = ncap;
    }
    int wrc = fs_write_raw_file(dst_path, buf, bytes);
    kfree(buf);
    return wrc;
}

int fs_move_file(const char *src_path, const char *dst_path) {
    if (!src_path || !src_path[0] || !dst_path || !dst_path[0]) return BF64_ERR_INVALID;

    /* Validate source drive, permissions, and same-file check BEFORE copying */
    uint8_t sdrv = 0, ddrv = 0;
    char sraw[64], draw[64];
    if (!parse_drive_raw_path(src_path, &sdrv, sraw, NULL) || !sraw[0]) return BF64_ERR_INVALID;
    if (!parse_drive_raw_path(dst_path, &ddrv, draw, NULL) || !draw[0]) return BF64_ERR_INVALID;

    DriveInfo sdi, ddi;
    if (!fs_probe_drive(sdrv, &sdi) || !sdi.formatted || sdi.fs_type != FS_BFFS) return BF64_ERR_IO;
    if (sdi.hw_ro) return BF64_ERR_HW_RO;
    if (sdi.sw_ro && !fs_has_sys_priv()) return BF64_ERR_RO;
    if (!fs_probe_drive(ddrv, &ddi) || !ddi.formatted || ddi.fs_type != FS_BFFS) return BF64_ERR_IO;

    sched_lock();
    uint16_t spar = 0, dpar = 0;
    char sbase[25], sext[9], dbase[25], dext[9];
    uint8_t sent[BFFS_DIR_ENT_SIZE];
    int sidx = -1;
    if (resolve_bffs_file_path(&sdi, sdrv, sraw, &spar, sbase, sext)) {
        sidx = bffs_find_entry_in(&sdi, spar, sbase, sext, false, NULL, sent);
    }
    if (sidx < 0 || (sent[1] & BFFS_ATTR_DIR)) {
        sched_unlock();
        return BF64_ERR_NOT_FOUND;
    }
    if ((sent[1] & BFFS_ATTR_KERN) && !fs_has_kern_priv()) { sched_unlock(); return BF64_ERR_ACCESS; }
    if ((sent[1] & BFFS_ATTR_SYS)  && !fs_has_sys_priv())  { sched_unlock(); return BF64_ERR_ACCESS; }
    if (fs_inuse_check(sdrv, spar, sbase, sext))           { sched_unlock(); return BF64_ERR_IN_USE; }

    /* Same-file move is a safe no-op (prevents deleting the file after self-overwrite) */
    if (resolve_bffs_file_path(&ddi, ddrv, draw, &dpar, dbase, dext)) {
        if (sdrv == ddrv && spar == dpar &&
            k_strcasecmp(sbase, dbase) == 0 && k_strcasecmp(sext, dext) == 0) {
            sched_unlock();
            return BF64_OK;
        }
    }
    sched_unlock();

    int crc = fs_copy_file(src_path, dst_path);
    if (crc != BF64_OK) return crc;

    /* Remove source file after verified copy */
    sched_lock();
    sidx = bffs_find_entry_in(&sdi, spar, sbase, sext, false, NULL, sent);
    if (sidx < 0 || (sent[1] & BFFS_ATTR_DIR)) {
        sched_unlock();
        return BF64_ERR_NOT_FOUND;
    }
    bffs_fat_invalidate();
    if (!bffs_free_chain(&sdi, pak_rd32(sent + 0x04)) || !bffs_fat_flush()) {
        sched_unlock();
        return BF64_ERR_IO;
    }
    k_memset(sent, 0, sizeof(sent));
    bool ok = bffs_write_dir_entry(&sdi, sidx, sent);
    if (ok) fs_blk_flush(sdrv);
    sched_unlock();
    return ok ? BF64_OK : BF64_ERR_IO;
}

/* =========================================================================
 * Background Maintenance Worker Thread (BG_CACHE)
 *   - Runs directory integrity checks, block prefetching, and async flushes
 *     in a dedicated background child thread without stalling foreground UI
 * ========================================================================= */

#define BG_CACHE_QMAX       16U
#define BG_DIR_CACHE_SLOTS  8U
#define BG_JOB_DIR_CHECK    1U
#define BG_JOB_FLUSH        2U
#define BG_JOB_WRITE_FILE   3U

typedef struct {
    uint8_t  type;
    uint8_t  dev_id;
    uint16_t dir_id;
    uint8_t *data;
    uint32_t data_len;
    char     path[96];
} BgCacheJob;

typedef struct {
    uint8_t  valid;
    uint8_t  dev_id;
    uint16_t dir_id;
    uint16_t entry_cnt;
    uint16_t pad;
} BgDirCacheEnt;

static BgCacheJob    s_bg_q[BG_CACHE_QMAX];
static uint8_t       s_bg_q_head = 0U;
static uint8_t       s_bg_q_tail = 0U;
static uint32_t      s_bg_done   = 0U;
static bool          s_bg_started = false;
static uint16_t      s_bg_tid     = 0U;
static BgDirCacheEnt s_bg_dir_cache[BG_DIR_CACHE_SLOTS];
static uint8_t       s_bg_dir_next = 0U;

static void bg_enqueue_job(uint8_t type, uint8_t dev_id, uint16_t dir_id) {
    sched_lock();
    /* Deduplicate identical queued jobs */
    uint8_t idx = s_bg_q_tail;
    while (idx != s_bg_q_head) {
        if (s_bg_q[idx].type == type && s_bg_q[idx].dev_id == dev_id &&
            s_bg_q[idx].dir_id == dir_id) {
            sched_unlock();
            return;
        }
        idx = (uint8_t)((idx + 1U) & (BG_CACHE_QMAX - 1U));
    }
    uint8_t next = (uint8_t)((s_bg_q_head + 1U) & (BG_CACHE_QMAX - 1U));
    if (next != s_bg_q_tail) {
        k_memset(&s_bg_q[s_bg_q_head], 0, sizeof(BgCacheJob));
        s_bg_q[s_bg_q_head].type   = type;
        s_bg_q[s_bg_q_head].dev_id = dev_id;
        s_bg_q[s_bg_q_head].dir_id = dir_id;
        s_bg_q_head = next;
    }
    sched_unlock();
    if (s_bg_tid) sched_wake_tid(s_bg_tid);
}

void fs_bg_prefetch_dir(uint8_t dev_id, uint16_t dir_id) {
    bg_enqueue_job(BG_JOB_DIR_CHECK, dev_id, dir_id);
}

void fs_bg_request_flush(uint8_t dev_id) {
    bg_enqueue_job(BG_JOB_FLUSH, dev_id, 0U);
}

int fs_bg_write_file(const char *path, const uint8_t *buf, uint32_t bytes) {
    if (!path || !path[0] || (!buf && bytes > 0U)) return BF64_ERR_INVALID;
    /* Fall back to synchronous write when BG_CACHE worker is not running */
    if (!s_bg_started || !sched_is_active()) {
        return fs_write_raw_file(path, buf, bytes);
    }
    uint8_t *copy = NULL;
    if (bytes > 0U) {
        copy = (uint8_t *)kalloc(bytes, TID_KERNEL);
        if (!copy) return fs_write_raw_file(path, buf, bytes);
        k_memcpy(copy, buf, bytes);
    }
    sched_lock();
    uint8_t next = (uint8_t)((s_bg_q_head + 1U) & (BG_CACHE_QMAX - 1U));
    if (next == s_bg_q_tail) {
        sched_unlock();
        if (copy) kfree(copy);
        return fs_write_raw_file(path, buf, bytes);
    }
    BgCacheJob *j = &s_bg_q[s_bg_q_head];
    k_memset(j, 0, sizeof(*j));
    j->type     = BG_JOB_WRITE_FILE;
    j->data     = copy;
    j->data_len = bytes;
    size_t plen = k_strlen(path);
    if (plen >= sizeof(j->path)) plen = sizeof(j->path) - 1U;
    k_memcpy(j->path, path, plen);
    j->path[plen] = 0;
    s_bg_q_head = next;
    sched_unlock();
    if (s_bg_tid) sched_wake_tid(s_bg_tid);
    return BF64_OK;
}

void fs_bg_cache_stats(uint32_t *out_done, uint32_t *out_queued) {
    sched_lock();
    uint32_t qcnt = (uint32_t)((s_bg_q_head - s_bg_q_tail) & (BG_CACHE_QMAX - 1U));
    uint32_t dcnt = s_bg_done;
    sched_unlock();
    if (out_done)   *out_done   = dcnt;
    if (out_queued) *out_queued = qcnt;
}

bool fs_bg_cache_step_once(void) {
    BgCacheJob job;
    sched_lock();
    if (s_bg_q_head == s_bg_q_tail) {
        sched_unlock();
        return false;
    }
    job = s_bg_q[s_bg_q_tail];
    s_bg_q_tail = (uint8_t)((s_bg_q_tail + 1U) & (BG_CACHE_QMAX - 1U));
    sched_unlock();

    if (job.type == BG_JOB_WRITE_FILE) {
        (void)fs_write_raw_file(job.path, job.data, job.data_len);
        if (job.data) kfree(job.data);
        sched_lock();
        s_bg_done++;
        sched_unlock();
        return true;
    }

    if (job.type == BG_JOB_FLUSH) {
        sched_lock();
        fs_blk_flush(job.dev_id);
        s_bg_done++;
        sched_unlock();
        return true;
    }

    if (job.type == BG_JOB_DIR_CHECK) {
        DriveInfo di;
        if (fs_probe_drive(job.dev_id, &di) && di.formatted && di.fs_type == FS_BFFS) {
            uint16_t count = 0U;
            uint32_t dir_secs = (di.max_slots * BFFS_DIR_ENT_SIZE + 511U) / 512U;
            uint8_t sec[512];
            for (uint32_t s = 0; s < dir_secs; s++) {
                sched_lock();
                bool rok = fs_blk_read(job.dev_id, di.dir_lba + s, 1, sec);
                sched_unlock();
                if (!rok) break;
                for (uint32_t o = 0; o < 512U; o += BFFS_DIR_ENT_SIZE) {
                    if (sec[o] == 1U && pak_rd16(sec + o + 2U) == job.dir_id) {
                        count++;
                    }
                }
                if (sched_is_active()) sched_yield();
            }
            sched_lock();
            uint8_t slot = s_bg_dir_next;
            for (uint8_t i = 0; i < BG_DIR_CACHE_SLOTS; i++) {
                if (s_bg_dir_cache[i].valid &&
                    s_bg_dir_cache[i].dev_id == job.dev_id &&
                    s_bg_dir_cache[i].dir_id == job.dir_id) {
                    slot = i;
                    break;
                }
            }
            if (slot == s_bg_dir_next) {
                s_bg_dir_next = (uint8_t)((s_bg_dir_next + 1U) % BG_DIR_CACHE_SLOTS);
            }
            s_bg_dir_cache[slot].valid     = 1U;
            s_bg_dir_cache[slot].dev_id    = job.dev_id;
            s_bg_dir_cache[slot].dir_id    = job.dir_id;
            s_bg_dir_cache[slot].entry_cnt = count;
            s_bg_done++;
            sched_unlock();
            return true;
        }
        sched_lock();
        s_bg_done++;
        sched_unlock();
        return true;
    }
    return false;
}

static void bg_cache_worker_entry(void *arg) {
    (void)arg;
    for (;;) {
        if (!fs_bg_cache_step_once()) {
            sched_sleep_ticks(0U); /* 0% CPU sleep until woken by new job */
        }
    }
}

void fs_bg_cache_start(void) {
    if (s_bg_started) return;
    s_bg_started = true;
    bg_enqueue_job(BG_JOB_DIR_CHECK, 0U, 0U);
    int tid = sched_spawn("BG_CACHE", bg_cache_worker_entry, NULL, 0xFFU, 2U, 1U, PRIV_SYSTEM);
    if (tid > 0) s_bg_tid = (uint16_t)tid;
}

