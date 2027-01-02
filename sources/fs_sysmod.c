#include "fs_internal.h"

/* =========================================================================
 * BF64 Atlas b3.0 - SYS1 Module Loader, ATLS Payload & HDD Installer
 * ========================================================================= */

/* --- BF64 Atlas SYS1 Module Loader & ATLS Floppy Payload Installer --- */

static bool validate_and_finish_sys1_load(uint8_t *dst, uint32_t file_sz,
                                          uint32_t expected_addr, uint32_t max_bytes,
                                          void **out_entry) {
    const SysBinHeader *hdr = (const SysBinHeader *)(const void *)dst;
    if (hdr->magic != SYS1_MAGIC || hdr->abi_version != SYS1_ABI_VER) return false;
    if (hdr->load_addr != expected_addr) return false;
    if (hdr->image_size < (uint32_t)sizeof(SysBinHeader) || hdr->image_size > file_sz) return false;
    if (hdr->bss_size > max_bytes - hdr->image_size) return false;
    if (hdr->entry_off < (uint32_t)sizeof(SysBinHeader) || hdr->entry_off >= hdr->image_size) return false;
    if (hdr->bss_size > 0) {
        k_memset(dst + hdr->image_size, 0, hdr->bss_size);
    }
    *out_entry = (void *)(uintptr_t)(expected_addr + hdr->entry_off);
    return true;
}

bool fs_load_sys_module(const char *dir_name, const char *base, const char *ext,
                        uint32_t expected_addr, uint32_t max_bytes, void **out_entry) {
    if (!base || !base[0] || !ext || !ext[0] || !out_entry || max_bytes < sizeof(SysBinHeader)) {
        return false;
    }
    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) { sched_unlock(); return false; }

    uint16_t parent_id = 0;
    if (dir_name && dir_name[0]) {
        uint8_t dent[BFFS_DIR_ENT_SIZE];
        int didx = bffs_find_entry_in(&di, 0, dir_name, "", false, NULL, dent);
        if (didx < 0 || !(dent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
        parent_id = (uint16_t)(didx + 1);
    }

    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, parent_id, base, ext, false, NULL, ent);
    if (idx < 0 || !(ent[1] & BFFS_ATTR_SYS) || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }

    uint32_t file_sz = pak_rd32(ent + 0x08);
    if (file_sz < (uint32_t)sizeof(SysBinHeader) || file_sz > max_bytes) { sched_unlock(); return false; }

    volatile uintptr_t dst_addr = (uintptr_t)expected_addr;
    uint8_t *dst = (uint8_t *)dst_addr;
    bool ok = bffs_read_file(&di, ent, dst, file_sz) &&
              validate_and_finish_sys1_load(dst, file_sz, expected_addr, max_bytes, out_entry);
    sched_unlock();
    if (ok) (void)fs_inuse_acquire(0, parent_id, base, ext);
    return ok;
}

bool fs_load_sys_module_reloc_at(uint8_t dev_id, uint16_t parent_id,
                                 const char *base, const char *ext,
                                 uint16_t owner_tid, void **out_base,
                                 uint32_t *out_total_bytes, void **out_entry) {
    if (!base || !base[0] || !ext || !ext[0] || !out_base || !out_entry) return false;
    *out_base = NULL;
    if (out_total_bytes) *out_total_bytes = 0;
    *out_entry = NULL;

    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.formatted || di.fs_type != FS_BFFS) { sched_unlock(); return false; }

    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, parent_id, base, ext, false, NULL, ent);
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }

    uint32_t file_sz = pak_rd32(ent + 0x08);
    if (file_sz < (uint32_t)sizeof(SysBinHeader) || file_sz > 512U * 1024U) { sched_unlock(); return false; }

    SysBinHeader hdr;
    if (!bffs_read_file(&di, ent, (uint8_t *)&hdr, (uint32_t)sizeof(hdr))) {
        sched_unlock();
        return false;
    }
    if (hdr.magic != SYS1_MAGIC || hdr.abi_version != SYS1_ABI_VER || hdr.load_addr != 0U) {
        sched_unlock();
        return false;
    }
    if (hdr.image_size < (uint32_t)sizeof(SysBinHeader) || hdr.image_size > file_sz ||
        hdr.entry_off < (uint32_t)sizeof(SysBinHeader) || hdr.entry_off >= hdr.image_size) {
        sched_unlock();
        return false;
    }
    if (hdr.reloc_off < hdr.image_size || hdr.reloc_off > file_sz ||
        hdr.reloc_count > (file_sz - hdr.reloc_off) / 4U) {
        sched_unlock();
        return false;
    }
    if (hdr.bss_size > 512U * 1024U || hdr.image_size > 512U * 1024U - hdr.bss_size) {
        sched_unlock();
        return false;
    }

    uint32_t runtime_sz = hdr.image_size + hdr.bss_size;
    uint32_t alloc_sz   = (file_sz > runtime_sz) ? file_sz : runtime_sz;
    uint8_t *buf = (uint8_t *)kalloc(alloc_sz, owner_tid);
    if (!buf) { sched_unlock(); return false; }

    if (!bffs_read_file(&di, ent, buf, file_sz)) {
        kfree(buf);
        sched_unlock();
        return false;
    }
    sched_unlock();

    uint32_t base_addr = (uint32_t)(uintptr_t)buf;
    for (uint32_t i = 0; i < hdr.reloc_count; i++) {
        uint32_t roff = pak_rd32(buf + hdr.reloc_off + i * 4U);
        if (hdr.image_size < 4U || roff > hdr.image_size - 4U) {
            kfree(buf);
            return false;
        }
        uint32_t val = pak_rd32(buf + roff);
        pak_wr32(buf + roff, val + base_addr);
    }
    if (hdr.bss_size > 0) {
        k_memset(buf + hdr.image_size, 0, hdr.bss_size);
    }

    *out_base = buf;
    if (out_total_bytes) *out_total_bytes = alloc_sz;
    *out_entry = (void *)(buf + hdr.entry_off);
    return true;
}

bool fs_load_sys_module_reloc(const char *dir_name, const char *base, const char *ext,
                              uint16_t owner_tid, void **out_base,
                              uint32_t *out_total_bytes, void **out_entry) {
    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) { sched_unlock(); return false; }
    uint16_t parent_id = 0;
    if (dir_name && dir_name[0]) {
        uint8_t dent[BFFS_DIR_ENT_SIZE];
        int didx = bffs_find_entry_in(&di, 0, dir_name, "", false, NULL, dent);
        if (didx < 0 || !(dent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
        parent_id = (uint16_t)(didx + 1);
    }
    sched_unlock();
    return fs_load_sys_module_reloc_at(0, parent_id, base, ext, owner_tid,
                                       out_base, out_total_bytes, out_entry);
}

bool fs_read_sys_pak(const char *pak_name, uint8_t **out_buf, uint32_t *out_bytes) {
    if (!pak_name || !pak_name[0] || !out_buf || !out_bytes) return false;
    *out_buf = NULL;
    *out_bytes = 0;

    char base[25], ext[9];
    int bi = 0, ei = 0;
    bool in_ext = false;
    for (const char *p = pak_name; *p; p++) {
        if (*p == '.' && !in_ext) { in_ext = true; continue; }
        if (!in_ext) { if (bi < 24) base[bi++] = k_toupper(*p); }
        else         { if (ei < 8)  ext[ei++]  = k_toupper(*p); }
    }
    base[bi] = 0;
    ext[ei]  = 0;
    if (bi == 0) return false;
    if (ei == 0) { ext[0] = 'P'; ext[1] = 'A'; ext[2] = 'K'; ext[3] = 0; }

    sched_lock();
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) { sched_unlock(); return false; }

    uint8_t dent[BFFS_DIR_ENT_SIZE];
    int sidx = bffs_find_entry_in(&di, 0, BFFS_DIR_SYSTEM, "", false, NULL, dent);
    if (sidx < 0 || !(dent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
    uint16_t sys_id = (uint16_t)(sidx + 1);

    int pidx = bffs_find_entry_in(&di, sys_id, "PAK", "", false, NULL, dent);
    if (pidx < 0 || !(dent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
    uint16_t pak_id = (uint16_t)(pidx + 1);

    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(&di, pak_id, base, ext, false, NULL, ent);
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }

    uint32_t file_sz = pak_rd32(ent + 0x08);
    if (file_sz < (uint32_t)sizeof(PakBinHeader) || file_sz > 256U * 1024U) { sched_unlock(); return false; }

    uint8_t *buf = (uint8_t *)kalloc(file_sz, TID_KERNEL);
    if (!buf) { sched_unlock(); return false; }
    bool ok = bffs_read_file(&di, ent, buf, file_sz);
    sched_unlock();
    if (!ok) {
        kfree(buf);
        return false;
    }
    *out_buf = buf;
    *out_bytes = file_sz;
    return true;
}

uint8_t fs_setup_floppy_dev(void) {
    return (g_boot_info.boot_drive == 1) ? DEV_FLOPPY_B : DEV_FLOPPY_A;
}

uint32_t fs_atls_dir_lba(void) {
    return g_boot_info.atls_lba ? g_boot_info.atls_lba : ATLS_DIR_LBA;
}

uint32_t fs_sys_image_sectors(void) {
    uint32_t ksecs = g_boot_info.kernel_sectors ? (uint32_t)g_boot_info.kernel_sectors : 127U;
    if (ksecs > KERNEL_MAX_SECTORS) ksecs = KERNEL_MAX_SECTORS;
    return STAGE2_SECTORS + ksecs;
}

bool fs_load_atls_module(const char *base, const char *ext,
                         uint32_t expected_addr, uint32_t max_bytes, void **out_entry) {
    if (!base || !ext || !out_entry || max_bytes < sizeof(SysBinHeader)) return false;
    sched_lock();

    uint8_t fdev = fs_setup_floppy_dev();
    uint8_t dir_sec[512];
    if (!fs_blk_read(fdev, fs_atls_dir_lba(), 1, dir_sec)) { sched_unlock(); return false; }

    AtlasFloppyDir dir;
    k_memcpy(&dir, dir_sec, sizeof(dir));
    if (dir.magic != ATLS_MAGIC || dir.version != 1U || dir.count > ATLS_MAX_FILES) { sched_unlock(); return false; }

    for (uint32_t i = 0; i < dir.count; i++) {
        const AtlasPayloadEnt *pe = &dir.entries[i];
        char pbase[13], pext[5];
        k_memcpy(pbase, pe->base, 12); pbase[12] = 0;
        k_memcpy(pext,  pe->ext,  4);  pext[4]   = 0;
        if (k_strcasecmp(pbase, base) != 0 || k_strcasecmp(pext, ext) != 0) continue;
        if (pe->size_bytes < (uint32_t)sizeof(SysBinHeader) || pe->size_bytes > max_bytes) { sched_unlock(); return false; }

        volatile uintptr_t dst_addr = (uintptr_t)expected_addr;
        uint8_t *dst = (uint8_t *)dst_addr;
        uint32_t secs = (pe->size_bytes + 511U) >> 9;
        uint32_t done = 0;
        while (done < secs) {
            uint8_t chunk = (secs - done > 8U) ? 8 : (uint8_t)(secs - done);
            if (!fs_blk_read(fdev, pe->lba + done, chunk, dst + done * 512U)) { sched_unlock(); return false; }
            done += chunk;
        }
        bool ok = validate_and_finish_sys1_load(dst, pe->size_bytes, expected_addr, max_bytes, out_entry);
        sched_unlock();
        return ok;
    }
    sched_unlock();
    return false;
}

static uint32_t s_repair_checked  = 0;
static uint32_t s_repair_repaired = 0;
static uint32_t s_repair_skipped  = 0;
static bool     s_install_is_repair = false;

void fs_set_install_is_repair(bool is_repair) {
    s_install_is_repair = is_repair;
}

void fs_last_repair_stats(uint32_t *checked, uint32_t *repaired, uint32_t *skipped) {
    if (checked)  *checked  = s_repair_checked;
    if (repaired) *repaired = s_repair_repaired;
    if (skipped)  *skipped  = s_repair_skipped;
}

static uint32_t fs_fnv1a_32(const uint8_t *buf, uint32_t len) {
    uint32_t h = 2166136261U;
    for (uint32_t i = 0; i < len; i++) {
        h ^= buf[i];
        h *= 16777619U;
    }
    return h;
}

static bool bffs_file_matches_fnv1a(const DriveInfo *di, uint16_t dir_id,
                                    const char *base, const char *ext,
                                    uint8_t req_attr, uint32_t expected_sz,
                                    uint32_t expected_hash) {
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(di, dir_id, base, ext, false, NULL, ent);
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) return false;
    if ((ent[1] & req_attr) != req_attr) return false;
    if (pak_rd32(ent + 0x08) != expected_sz) return false;

    uint8_t *vbuf = (uint8_t *)kalloc(expected_sz, TID_KERNEL);
    if (!vbuf) return false;
    bool rok = bffs_read_file(di, ent, vbuf, expected_sz);
    bool match = rok && (fs_fnv1a_32(vbuf, expected_sz) == expected_hash);
    kfree(vbuf);
    return match;
}

static void fmt_phase_file(char out[48], const char *verb, const char *base, const char *ext) {
    int mp = 0;
    out[0] = 0;
    pak_sb_append(out, &mp, 48, verb);
    pak_sb_append(out, &mp, 48, base);
    if (ext && ext[0]) {
        pak_sb_char(out, &mp, 48, '.');
        pak_sb_append(out, &mp, 48, ext);
    }
    pak_sb_append(out, &mp, 48, "...");
}

#define PKG1_MAGIC     0x31474B50U /* "PKG1" */
#define PKG1_HDR_SIZE  16U
#define PKG1_ENT_SIZE  48U

static bool s_installed_pkg1 = false;

static bool lzss_decompress_buf(const uint8_t *comp, uint32_t comp_sz, uint8_t *out, uint32_t raw_sz) {
    uint32_t i = 0U, o = 0U;
    while (o < raw_sz && i < comp_sz) {
        uint8_t flags = comp[i++];
        for (uint32_t bit = 0; bit < 8U && o < raw_sz && i < comp_sz; bit++) {
            if ((flags & (1U << bit)) == 0U) {
                out[o++] = comp[i++];
            } else {
                if (i + 1U >= comp_sz) return false;
                uint8_t lo = comp[i++];
                uint8_t hi = comp[i++];
                uint32_t dist = ((uint32_t)lo | (((uint32_t)(hi & 0x0FU)) << 8)) + 1U;
                uint32_t len  = ((uint32_t)(hi >> 4)) + 3U;
                if (dist > o) return false;
                for (uint32_t k = 0; k < len && o < raw_sz; k++) {
                    out[o] = out[o - dist];
                    o++;
                }
            }
        }
    }
    return o == raw_sz;
}

static bool pkg1_ensure_dirs(const DriveInfo *di, uint16_t *sys_id, uint16_t *tool_id,
                             uint16_t *pak_id, uint16_t *html_id, uint16_t *help_id) {
    if (!bffs_ensure_dir(di, 0, BFFS_DIR_SYSTEM, BFFS_ATTR_SYS, sys_id))  return false;
    if (!bffs_ensure_dir(di, 0, BFFS_DIR_TOOL,   BFFS_ATTR_SYS, tool_id)) return false;
    if (!bffs_ensure_dir(di, *sys_id, "PAK",     BFFS_ATTR_SYS, pak_id))  return false;
    if (!bffs_ensure_dir(di, *sys_id, "HELP",    BFFS_ATTR_SYS, help_id)) return false;
    if (!bffs_ensure_dir(di, 0, "HTML",          0U,            html_id)) return false;
    return true;
}

static bool pkg1_extract_entry_di(const DriveInfo *di,
                                  uint16_t sys_dir_id, uint16_t tool_dir_id,
                                  uint16_t pak_dir_id, uint16_t html_dir_id, uint16_t help_dir_id,
                                  const uint8_t *pkg, uint32_t pkg_size, uint16_t idx,
                                  bool repair_only, char out_name[32], bool *out_skipped) {
    if (out_skipped) *out_skipped = false;
    if (out_name) out_name[0] = 0;
    if (!di || !pkg || pkg_size < PKG1_HDR_SIZE) return false;
    if (pak_rd32(pkg) != PKG1_MAGIC || pak_rd16(pkg + 4U) != 1U) return false;
    uint16_t count = pak_rd16(pkg + 6U);
    if (idx >= count || PKG1_HDR_SIZE + (uint32_t)count * PKG1_ENT_SIZE > pkg_size) return false;

    const uint8_t *e = pkg + PKG1_HDR_SIZE + (uint32_t)idx * PKG1_ENT_SIZE;
    char base[17], ext[9];
    k_memcpy(base, e + 0x00U, 16U); base[16] = 0;
    k_memcpy(ext,  e + 0x10U, 8U);  ext[8]   = 0;
    uint8_t  tdir     = e[0x18U];
    uint8_t  ctype    = e[0x19U];
    uint32_t data_off = pak_rd32(e + 0x1CU);
    uint32_t comp_sz  = pak_rd32(e + 0x20U);
    uint32_t raw_sz   = pak_rd32(e + 0x24U);
    uint32_t exp_chk  = pak_rd32(e + 0x28U);
    if (raw_sz == 0U || data_off > pkg_size || comp_sz > pkg_size - data_off || raw_sz > 524288U) return false;

    if (out_name) {
        int np = 0;
        pak_sb_append(out_name, &np, 32, base);
        if (ext[0]) {
            pak_sb_char(out_name, &np, 32, '.');
            pak_sb_append(out_name, &np, 32, ext);
        }
    }

    uint16_t dst_dir = 0;
    uint8_t dst_attr = BFFS_ATTR_SYS;
    if (tdir == ATLS_DIR_SYSTEM)           dst_dir = sys_dir_id;
    else if (tdir == ATLS_DIR_TOOL)        dst_dir = tool_dir_id;
    else if (tdir == ATLS_DIR_SYSTEM_PAK)  dst_dir = pak_dir_id;
    else if (tdir == ATLS_DIR_HTML)      { dst_dir = html_dir_id; dst_attr = 0U; }
    else if (tdir == ATLS_DIR_SYSTEM_HELP) dst_dir = help_dir_id;

    if (repair_only && bffs_file_matches_fnv1a(di, dst_dir, base, ext, dst_attr, raw_sz, exp_chk)) {
        if (out_skipped) *out_skipped = true;
        return true;
    }

    uint8_t *raw = NULL;
    bool free_raw = false;
    if (ctype == 1U) {
        raw = (uint8_t *)kalloc(raw_sz, TID_KERNEL);
        if (!raw) return false;
        free_raw = true;
        if (!lzss_decompress_buf(pkg + data_off, comp_sz, raw, raw_sz)) {
            kfree(raw);
            return false;
        }
    } else if (ctype == 0U && comp_sz == raw_sz) {
        raw = (uint8_t *)(uintptr_t)(pkg + data_off);
    } else {
        return false;
    }

    bool ok = (fs_fnv1a_32(raw, raw_sz) == exp_chk);
    if (ok) {
        ok = bffs_write_file_2part_in(di, dst_dir, base, ext, dst_attr,
                                      raw, raw_sz, NULL, 0, NULL, NULL);
    }
    if (free_raw) kfree(raw);
    return ok;
}

static bool fs_install_atlas_sys_files_ex(const DriveInfo *di, bool selective,
                                          void (*phase_cb)(const char *msg),
                                          void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    if (!di || di->fs_type != FS_BFFS) return false;
    s_installed_pkg1 = false;
    if (g_boot_info.boot_drive >= 0x80) return true; /* HDD-initiated CONVERT: no setup floppy required */

    uint8_t fdev = fs_setup_floppy_dev();
    uint8_t dir_sec[512];
    if (!fs_blk_read(fdev, fs_atls_dir_lba(), 1, dir_sec)) return false;

    AtlasFloppyDir dir;
    k_memcpy(&dir, dir_sec, sizeof(dir));
    if (dir.magic != ATLS_MAGIC || dir.version != 1U || dir.count > ATLS_MAX_FILES) {
        return false;
    }

    uint16_t sys_dir_id = 0, tool_dir_id = 0, pak_dir_id = 0, html_dir_id = 0, help_dir_id = 0;
    if (!pkg1_ensure_dirs(di, &sys_dir_id, &tool_dir_id, &pak_dir_id, &html_dir_id, &help_dir_id)) {
        return false;
    }

    /* Clean up any legacy Step-1 root copies when upgrading */
    bffs_remove_sys_legacy_in(di, 0, "OS",   "SYS");
    bffs_remove_sys_legacy_in(di, 0, "BF",   "SYS");
    bffs_remove_sys_legacy_in(di, 0, "EDIT", "SYS");

    uint32_t stage_cap = 524288U;
    uint8_t *stage = (uint8_t *)kalloc(stage_cap, TID_KERNEL);
    bool heap_stage = (stage != NULL);
    if (!stage) {
        stage_cap = 131072U;
#ifdef BF64_HOST_TEST
        static uint8_t s_atlas_stage[131072];
        stage = s_atlas_stage;
#else
        volatile uintptr_t stage_addr = BF_WORK_PROG_ADDR;
        stage = (uint8_t *)stage_addr;
#endif
    }

    bool ok = true;
    bool wrote_any = false;
    for (uint32_t i = 0; i < dir.count; i++) {
        const AtlasPayloadEnt *pe = &dir.entries[i];
        if (!pe->install_hdd || pe->size_bytes == 0 || pe->size_bytes > stage_cap) continue;

        char base[13], ext[5];
        k_memcpy(base, pe->base, 12); base[12] = 0;
        k_memcpy(ext,  pe->ext,  4);  ext[4]   = 0;

        uint16_t dst_dir = 0;
        uint8_t dst_attr = BFFS_ATTR_SYS;
        if (pe->target_dir == ATLS_DIR_SYSTEM)           dst_dir = sys_dir_id;
        else if (pe->target_dir == ATLS_DIR_TOOL)        dst_dir = tool_dir_id;
        else if (pe->target_dir == ATLS_DIR_SYSTEM_PAK)  dst_dir = pak_dir_id;
        else if (pe->target_dir == ATLS_DIR_HTML)      { dst_dir = html_dir_id; dst_attr = 0U; }
        else if (pe->target_dir == ATLS_DIR_SYSTEM_HELP) dst_dir = help_dir_id;

        uint32_t secs = (pe->size_bytes + 511U) >> 9;
        uint32_t done = 0;
        while (done < secs) {
            uint8_t chunk = (secs - done > 18U) ? 18 : (uint8_t)(secs - done);
            if (!fs_blk_read(fdev, pe->lba + done, chunk, stage + done * 512U)) {
                ok = false;
                break;
            }
            done += chunk;
            if (progress_cb && !selective) progress_cb(done, secs);
        }
        if (!ok) break;

        bool is_pkg = (pe->size_bytes >= PKG1_HDR_SIZE && pak_rd32(stage) == PKG1_MAGIC);

        /* Selective repair/upgrade on an existing unified BFFS: unpack PKG1 directly */
        if (selective && is_pkg) {
            uint16_t pcnt = pak_rd16(stage + 6U);
            for (uint16_t pi = 0; pi < pcnt; pi++) {
                char fn[32];
                bool skipped = false;
                if (!pkg1_extract_entry_di(di, sys_dir_id, tool_dir_id, pak_dir_id,
                                           html_dir_id, help_dir_id,
                                           stage, pe->size_bytes, pi,
                                           true, fn, &skipped)) {
                    ok = false;
                    break;
                }
                s_repair_checked++;
                if (phase_cb) {
                    char msg[48];
                    fmt_phase_file(msg, "Checking ", fn, "");
                    phase_cb(msg);
                }
                if (skipped) {
                    s_repair_skipped++;
                } else {
                    s_repair_repaired++;
                    wrote_any = true;
                    if (phase_cb) {
                        char msg[48];
                        fmt_phase_file(msg, s_install_is_repair ? "Repairing " : "Updating ", fn, "");
                        phase_cb(msg);
                    }
                }
                if (progress_cb) progress_cb((uint32_t)pi + 1U, (uint32_t)pcnt);
            }
            if (!ok) break;
            continue;
        }

        s_repair_checked++;
        if (selective) {
            if (phase_cb) {
                char msg[48];
                fmt_phase_file(msg, "Checking ", base, ext);
                phase_cb(msg);
            }
            uint32_t expected_hash = fs_fnv1a_32(stage, pe->size_bytes);
            if (bffs_file_matches_fnv1a(di, dst_dir, base, ext, dst_attr,
                                        pe->size_bytes, expected_hash)) {
                s_repair_skipped++;
                if (progress_cb) progress_cb(1, 1);
                continue;
            }
        }

        if (phase_cb) {
            char msg[48];
            const char *verb = selective ? (s_install_is_repair ? "Repairing " : "Updating ") : "Copying ";
            fmt_phase_file(msg, verb, base, ext);
            phase_cb(msg);
        }

        if (!bffs_write_file_2part_in(di, dst_dir, base, ext, dst_attr,
                                      stage, pe->size_bytes, NULL, 0, progress_cb, NULL)) {
            ok = false;
            break;
        }
        if (is_pkg) s_installed_pkg1 = true;
        s_repair_repaired++;
        wrote_any = true;
    }
    if (heap_stage) kfree(stage);
    if (ok) {
        (void)fs_apps_register_builtins(di);
        if (wrote_any || !selective) fs_blk_flush(di->ata_idx);
    }
    return ok;
}

bool fs_install_atlas_sys_files(const DriveInfo *di, void (*phase_cb)(const char *msg),
                                void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    return fs_install_atlas_sys_files_ex(di, false, phase_cb, progress_cb);
}


bool fs_read_floppy_sys_image(uint8_t *dst, uint32_t total_secs) {
    uint8_t fdev = fs_setup_floppy_dev();
    for (uint32_t s = 0; s < total_secs; s += 8U) {
        uint8_t cnt = (total_secs - s > 8U) ? 8 : (uint8_t)(total_secs - s);
        if (!fs_blk_read(fdev, 1U + s, cnt, dst + s * 512U)) return false;
    }
    return true;
}

void fs_build_unified_bffs_ptbl(uint8_t ptbl[64], uint32_t total_secs) {
    k_memset(ptbl, 0, 64);
    ptbl[0] = 0x80; ptbl[2] = 0x02; ptbl[4] = 0xBF;
    ptbl[5] = 0xFE; ptbl[6] = 0xFF; ptbl[7] = 0xFF;
    pak_wr32(ptbl + 8,  1U);
    pak_wr32(ptbl + 12, total_secs - 1U);
}

bool fs_write_mbr(const uint8_t ptbl[64]) {
    k_memcpy(fs_sec_buf, g_mbr_template, 512);
    k_memcpy(fs_sec_buf + 0x1BE, ptbl, 64);
    pak_wr16(fs_sec_buf + 0x1FE, 0xAA55);
    return ata_write_sectors(0, 0, 1, fs_sec_buf);
}


/* --- HDD Detection, Installer (Pure Unified BFFS) & Uninstaller --- */

/* Returns:
 *   0 = none
 *   1 = BF64FS found (P1 < 128 sectors, upgrade unavailable)
 *   2 = Legacy BF64FS found (P1 >= 128 sectors, upgrade + BFFS migration OK)
 *   3 = Pure Unified BFFS found (single P1 0xBF, SB @ LBA 1, upgrade OK)
 */
int fs_detect_existing_c(uint32_t *p1_lba, uint32_t *p1_cnt, uint32_t *p2_lba, uint8_t *out_fs_type) {
    if (out_fs_type) *out_fs_type = FS_NONE;
    uint32_t secs = 0;
    if (!ata_identify(0, &secs)) return 0;
    if (!ata_read_sectors(0, 0, 1, fs_sec_buf)) return 0;

    if (fs_is_bf64_superblock(fs_sec_buf)) {
        if (p1_lba) *p1_lba = 0;
        if (p1_cnt) *p1_cnt = 0;
        if (p2_lba) *p2_lba = 0;
        if (out_fs_type) *out_fs_type = FS_BF64FS;
        return DISK_INST_LEGACY_SMALL;
    }
    if (pak_rd16(fs_sec_buf + 0x1FE) != 0xAA55) return 0;

    /* Check Pure Unified BFFS Disk: single active Partition 1 (type 0xBF, P2 empty, SB @ l1) */
    if (fs_sec_buf[0x1BE + 4] == 0xBF && fs_sec_buf[0x1CE + 4] == 0) {
        uint32_t l1 = pak_rd32(fs_sec_buf + 0x1BE + 8);
        uint32_t c1 = pak_rd32(fs_sec_buf + 0x1BE + 12);
        if (l1 >= 1U && c1 > P1_SECTORS + 20U) {
            if (ata_read_sectors(0, l1, 1, fs_sec_buf) && fs_is_bffs_superblock(fs_sec_buf)) {
                if (p1_lba) *p1_lba = l1;
                if (p1_cnt) *p1_cnt = c1;
                if (p2_lba) *p2_lba = l1;
                if (out_fs_type) *out_fs_type = FS_BFFS;
                return DISK_INST_UNIFIED_BFFS;
            }
        }
        return 0;
    }

    /* Check Legacy 2-Partition BF64FS Disk */
    if (fs_sec_buf[0x1BE + 4] != 0xDA || fs_sec_buf[0x1CE + 4] != 0xBF) return 0;
    uint32_t l1 = pak_rd32(fs_sec_buf + 0x1BE + 8);
    uint32_t c1 = pak_rd32(fs_sec_buf + 0x1BE + 12);
    uint32_t l2 = pak_rd32(fs_sec_buf + 0x1CE + 8);
    if (l2 == 0) return 0;
    if (!ata_read_sectors(0, l2, 1, fs_sec_buf)) return 0;
    if (!fs_is_bf64_superblock(fs_sec_buf)) return 0;

    if (p1_lba) *p1_lba = l1;
    if (p1_cnt) *p1_cnt = c1;
    if (p2_lba) *p2_lba = l2;
    if (out_fs_type) *out_fs_type = FS_BF64FS;
    if (l1 >= 1U && c1 >= P1_SECTORS && l1 + P1_SECTORS <= l2) return DISK_INST_LEGACY_BF64FS;
    return DISK_INST_LEGACY_SMALL;
}

int bf64_ver_cmp(const Bf64VerStamp *a, const Bf64VerStamp *b) {
    if (a->major != b->major) return (a->major < b->major) ? -1 : 1;
    if (a->minor != b->minor) return (a->minor < b->minor) ? -1 : 1;
    if (a->build_year != b->build_year) return (a->build_year < b->build_year) ? -1 : 1;
    if (a->build_seq != b->build_seq) return (a->build_seq < b->build_seq) ? -1 : 1;
    return 0;
}

static bool scan_bfvr_in_sector(uint32_t lba, Bf64VerStamp *out_ver) {
    if (!ata_read_sectors(0, lba, 1, fs_sec_buf)) return false;
    for (uint32_t off = 0; off + (uint32_t)sizeof(Bf64VerStamp) <= 512U; off += 4U) {
        if (pak_rd32(fs_sec_buf + off) == BF64_VER_MAGIC) {
            Bf64VerStamp tmp;
            k_memcpy(&tmp, fs_sec_buf + off, sizeof(tmp));
            if (tmp.major > 0 && tmp.major < 100 && tmp.build_year >= 2020 && tmp.build_year <= 2100) {
                *out_ver = tmp;
                return true;
            }
        }
    }
    return false;
}

bool fs_detect_installed_ver(int exist, uint32_t p1_lba, Bf64VerStamp *out_ver) {
    if (!out_ver || exist <= 0) return false;

    if (exist == 3) {
        /* Unified BFFS: check 4-sector Stage 2 (+4) first, then legacy 1-sector Stage 2 (+1) */
        if (!ata_read_sectors(0, p1_lba, 1, fs_sec_buf)) return false;
        if (!fs_is_bffs_superblock(fs_sec_buf)) return false;
        uint32_t sys_cl   = pak_rd32(fs_sec_buf + 0x0C);
        uint32_t data_lba = pak_rd32(fs_sec_buf + 0x24);
        uint32_t tot_cl   = pak_rd32(fs_sec_buf + 0x28);
        if (sys_cl < 1U || sys_cl > tot_cl) return false;
        uint32_t cl0_lba = data_lba + (sys_cl - 1U) * BFFS_CLUSTER_SECS;
        if (scan_bfvr_in_sector(cl0_lba + STAGE2_SECTORS, out_ver)) return true;
        return scan_bfvr_in_sector(cl0_lba + 1U, out_ver);
    }

    /* Legacy 2-Partition HDD: check +4 then +1 */
    if (p1_lba == 0) return false;
    if (scan_bfvr_in_sector(p1_lba + STAGE2_SECTORS, out_ver)) return true;
    return scan_bfvr_in_sector(p1_lba + 1U, out_ver);
}

bool fs_install_hdd(bool full_mode, bool upgrade_only, bool migrate_to_bffs,
                    void (*phase_cb)(const char *msg),
                    void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    sched_lock();
    s_repair_checked  = 0;
    s_repair_repaired = 0;
    s_repair_skipped  = 0;
    bool ok = false;
    uint8_t *sys_buf = NULL;
    bool heap_sys = false;

    uint32_t total_secs = 0;
    if (!ata_identify(0, &total_secs)) goto done;
    if (total_secs > MAX_TARGET_SECTORS) total_secs = MAX_TARGET_SECTORS;
    if (total_secs < 256U) goto done;

    uint8_t saved_ptbl[64];
    uint32_t p1_lba = 1;
    int exist = 0;

    if (upgrade_only) {
        uint32_t det_p1 = 0, det_cnt = 0, det_p2 = 0;
        uint8_t fs_t = FS_NONE;
        exist = fs_detect_existing_c(&det_p1, &det_cnt, &det_p2, &fs_t);
        if (exist < 2) goto done;
        p1_lba = det_p1;

        /* Case A: Legacy BF64FS + user opted to migrate -> full unified BFFS migration */
        if (exist == 2 && migrate_to_bffs) {
            sched_unlock();
            return fs_migrate_bf64fs_to_bffs(0, true, NULL, phase_cb, progress_cb);
        }
    }

    /* Stage pristine stage2+kernel from Setup floppy BEFORE modifying HDD */
    uint32_t sys_secs  = fs_sys_image_sectors();
    uint32_t sys_bytes = sys_secs * 512U;
    if (phase_cb) phase_cb("Reading pristine " BFFS_SYS_FILENAME " from Setup disk...");
    sys_buf = (uint8_t *)kalloc(sys_bytes, TID_KERNEL);
    if (sys_buf) {
        heap_sys = true;
    } else if (sys_bytes <= 114688U) {
#ifdef BF64_HOST_TEST
        static uint8_t s_host_sys_buf[114688];
        sys_buf = s_host_sys_buf;
#else
        volatile uintptr_t low_addr = BF_WORK_PROG_ADDR;
        sys_buf = (uint8_t *)low_addr;
#endif
    } else {
        goto done;
    }
    if (!fs_read_floppy_sys_image(sys_buf, sys_secs)) goto done;

    if (upgrade_only) {
        /* Case B: Already Pure Unified BFFS -> FNV-1a selective check & repair (0 B written if intact) */
        if (exist == 3) {
            DriveInfo di;
            if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) goto done;
            if (!ata_read_sectors(0, 0, 1, fs_sec_buf)) goto done;
            k_memcpy(saved_ptbl, fs_sec_buf + 0x1BE, 64);

            /* Only rewrite MBR if boot code or signature actually differs */
            uint8_t expect_mbr[512];
            k_memcpy(expect_mbr, g_mbr_template, 512);
            k_memcpy(expect_mbr + 0x1BE, saved_ptbl, 64);
            pak_wr16(expect_mbr + 0x1FE, 0xAA55);
            if (k_memcmp(fs_sec_buf, expect_mbr, 512) != 0) {
                if (phase_cb) {
                    phase_cb(s_install_is_repair ? "Repairing MBR boot loader..."
                                                 : "Updating MBR boot loader...");
                }
                if (!fs_write_mbr(saved_ptbl)) goto done;
            }

            if (phase_cb) phase_cb("Checking " BFFS_SYS_FILENAME "...");
            uint16_t sys_dir_id = 0;
            uint8_t sdent[BFFS_DIR_ENT_SIZE];
            int sidx = bffs_find_entry_in(&di, 0, BFFS_DIR_SYSTEM, "", false, NULL, sdent);
            bool kern_ok = false;
            if (sidx >= 0 && (sdent[1] & BFFS_ATTR_DIR)) {
                sys_dir_id = (uint16_t)(sidx + 1);
                uint32_t expect_khash = fs_fnv1a_32(sys_buf, sys_bytes);
                kern_ok = bffs_file_matches_fnv1a(&di, sys_dir_id, BFFS_SYS_BASE, BFFS_SYS_EXT,
                                                  (uint8_t)(BFFS_ATTR_SYS | BFFS_ATTR_KERN),
                                                  sys_bytes, expect_khash);
            }
            s_repair_checked++;
            if (kern_ok) {
                s_repair_skipped++;
                if (progress_cb) progress_cb(1, 1);
            } else {
                if (phase_cb) {
                    phase_cb(s_install_is_repair ? "Repairing " BFFS_SYS_FILENAME "..."
                                                 : "Updating " BFFS_SYS_FILENAME "...");
                }
                if (!bffs_write_sys_file(&di, sys_buf, STAGE2_BYTES,
                                         sys_buf + STAGE2_BYTES, sys_bytes - STAGE2_BYTES, progress_cb)) goto done;
                s_repair_repaired++;
            }
            if (heap_sys) { kfree(sys_buf); sys_buf = NULL; heap_sys = false; }
            ok = fs_install_atlas_sys_files_ex(&di, true, phase_cb, progress_cb);
            goto done;
        }

        /* Case C: Legacy BF64FS, user declined migration -> only valid if sys image fits in P1 (64 KB) */
        if (sys_secs > P1_SECTORS) goto done;
        if (!ata_read_sectors(0, 0, 1, fs_sec_buf)) goto done;
        k_memcpy(saved_ptbl, fs_sec_buf + 0x1BE, 64);
        if (phase_cb) phase_cb("Updating legacy Partition 1 (64 KB)...");
        if (!fs_zero_and_verify_range(0, p1_lba, P1_SECTORS, progress_cb, false)) goto done;
        if (phase_cb) phase_cb("Verifying legacy Partition 1...");
        if (!fs_zero_and_verify_range(0, p1_lba, P1_SECTORS, progress_cb, true)) goto done;

        if (phase_cb) phase_cb("Copying " BFFS_SYS_FILENAME "...");
        if (!fs_write_mbr(saved_ptbl)) goto done;
        for (uint32_t s = 0; s < sys_secs; ) {
            uint8_t chunk = (sys_secs - s > 32U) ? 32 : (uint8_t)(sys_secs - s);
            if (!ata_write_sectors(0, p1_lba + s, chunk, sys_buf + s * 512U)) goto done;
            s += chunk;
            if (progress_cb) progress_cb(s, sys_secs);
        }
        ata_flush(0);
        ok = true;
        goto done;
    }

    /* Clean Install: Pure Unified BFFS (LBA 0 = MBR, LBA 1..End = BFFS with KERNEL.SYS) */
    if (!bffs_format_internal(0, 1U, total_secs, full_mode, true,
                              g_vm_opt_mode, g_shell_mode, NULL, phase_cb, progress_cb)) {
        goto done;
    }
    fs_build_unified_bffs_ptbl(saved_ptbl, total_secs);
    if (!fs_write_mbr(saved_ptbl)) goto done;
    ata_flush(0);

    DriveInfo di;
    if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) goto done;
    if (phase_cb) phase_cb("Installing " BFFS_SYS_FILENAME "...");
    if (!bffs_write_sys_file(&di, sys_buf, STAGE2_BYTES,
                             sys_buf + STAGE2_BYTES, sys_bytes - STAGE2_BYTES, progress_cb)) goto done;
    s_repair_checked++;
    s_repair_repaired++;
    if (heap_sys) { kfree(sys_buf); sys_buf = NULL; heap_sys = false; }
    ok = fs_install_atlas_sys_files_ex(&di, false, phase_cb, progress_cb);
    if (ok && s_installed_pkg1) {
        fs_set_setup_stage(2U);
    }

done:
    s_install_is_repair = false;
    if (heap_sys) kfree(sys_buf);
    sched_unlock();
    return ok;
}

/* --- Stage 2 GUI Setup & RUN A: Maintenance Package APIs --- */

static bool read_floppy_atls(uint8_t dev_id, AtlasFloppyDir *out_dir, uint16_t *out_ksecs, uint16_t *out_atls_lba) {
    uint8_t bsec[512];
    if (!fs_blk_read(dev_id, 0, 1, bsec)) return false;
    if (k_memcmp(bsec + 3, "bf64exec", 8) != 0 || pak_rd16(bsec + 0x1FE) != 0xAA55) return false;
    uint16_t ksecs = pak_rd16(bsec + 11);
    uint16_t al = pak_rd16(bsec + 13);
    if (ksecs == 0 || al < 1U + STAGE2_SECTORS || al >= 2880U) return false;
    uint8_t dsec[512];
    if (!fs_blk_read(dev_id, al, 1, dsec)) return false;
    AtlasFloppyDir dir;
    k_memcpy(&dir, dsec, sizeof(dir));
    if (dir.magic != ATLS_MAGIC || dir.version != 1U || dir.count == 0 || dir.count > ATLS_MAX_FILES) return false;
    if (out_dir)      *out_dir      = dir;
    if (out_ksecs)    *out_ksecs    = ksecs;
    if (out_atls_lba) *out_atls_lba = al;
    return true;
}

bool fs_probe_setup_floppy(uint8_t dev_id, Bf64VerStamp *out_ver) {
    sched_lock();
    AtlasFloppyDir dir;
    uint16_t ksecs = 0, al = 0;
    bool ok = read_floppy_atls(dev_id, &dir, &ksecs, &al);
    if (!ok) { sched_unlock(); return false; }

    /* Must contain BF64ATLAS.PKG (or SETUP2.SYS) to be recognized as a BF64 Atlas Setup disk */
    bool has_pkg = false;
    for (uint32_t i = 0; i < dir.count; i++) {
        char base[13], ext[5];
        k_memcpy(base, dir.entries[i].base, 12); base[12] = 0;
        k_memcpy(ext,  dir.entries[i].ext,  4);  ext[4]   = 0;
        if (k_strcasecmp(base, "BF64ATLAS") == 0 && k_strcasecmp(ext, "PKG") == 0) {
            has_pkg = true;
            break;
        }
    }
    if (!has_pkg) { sched_unlock(); return false; }

    if (out_ver) {
        k_memset(out_ver, 0, sizeof(*out_ver));
        /* Scan first 4 kernel sectors for BFVR version stamp */
        uint8_t ksec[512];
        bool found = false;
        for (uint32_t s = 0; s < 4U && s < ksecs && !found; s++) {
            if (!fs_blk_read(dev_id, 1U + STAGE2_SECTORS + s, 1, ksec)) break;
            for (uint32_t off = 0; off + sizeof(Bf64VerStamp) <= 512U; off += 4U) {
                if (pak_rd32(ksec + off) == BF64_VER_MAGIC) {
                    k_memcpy(out_ver, ksec + off, sizeof(Bf64VerStamp));
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            out_ver->magic      = BF64_VER_MAGIC;
            out_ver->major      = BF64_VER_MAJOR;
            out_ver->minor      = BF64_VER_MINOR;
            out_ver->build_year = BF64_BUILD_YEAR;
            out_ver->build_seq  = BF64_BUILD_SEQ;
        }
    }
    sched_unlock();
    return true;
}

bool fs_pkg_load_from_c(uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count) {
    if (!out_buf || !out_size || !out_count) return false;
    *out_buf = NULL; *out_size = 0; *out_count = 0;

    DriveInfo di;
    if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) return false;

    sched_lock();
    uint16_t sys_dir_id = 0;
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int sidx = bffs_find_entry_in(&di, 0, BFFS_DIR_SYSTEM, "", false, NULL, ent);
    if (sidx < 0 || !(ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
    sys_dir_id = (uint16_t)(sidx + 1);

    int pidx = bffs_find_entry_in(&di, sys_dir_id, "BF64ATLAS", "PKG", false, NULL, ent);
    if (pidx < 0 || (ent[1] & BFFS_ATTR_DIR)) { sched_unlock(); return false; }
    uint32_t sz = pak_rd32(ent + 0x08);
    if (sz < PKG1_HDR_SIZE || sz > 524288U) { sched_unlock(); return false; }

    uint8_t *buf = (uint8_t *)kalloc(sz, TID_KERNEL);
    if (!buf) { sched_unlock(); return false; }
    bool ok = bffs_read_file(&di, ent, buf, sz) &&
              pak_rd32(buf) == PKG1_MAGIC && pak_rd16(buf + 4U) == 1U;
    sched_unlock();
    if (!ok) { kfree(buf); return false; }

    *out_buf   = buf;
    *out_size  = sz;
    *out_count = pak_rd16(buf + 6U);
    return true;
}

bool fs_pkg_load_from_floppy(uint8_t dev_id, uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count) {
    if (!out_buf || !out_size || !out_count) return false;
    *out_buf = NULL; *out_size = 0; *out_count = 0;

    sched_lock();
    AtlasFloppyDir dir;
    if (!read_floppy_atls(dev_id, &dir, NULL, NULL)) { sched_unlock(); return false; }

    const AtlasPayloadEnt *pe = NULL;
    for (uint32_t i = 0; i < dir.count; i++) {
        char base[13], ext[5];
        k_memcpy(base, dir.entries[i].base, 12); base[12] = 0;
        k_memcpy(ext,  dir.entries[i].ext,  4);  ext[4]   = 0;
        if (k_strcasecmp(base, "BF64ATLAS") == 0 && k_strcasecmp(ext, "PKG") == 0) {
            pe = &dir.entries[i];
            break;
        }
    }
    if (!pe || pe->size_bytes < PKG1_HDR_SIZE || pe->size_bytes > 524288U) {
        sched_unlock();
        return false;
    }

    uint32_t secs = (pe->size_bytes + 511U) >> 9;
    uint8_t *buf = (uint8_t *)kalloc(secs * 512U, TID_KERNEL);
    if (!buf) { sched_unlock(); return false; }
    uint32_t done = 0;
    bool ok = true;
    while (done < secs) {
        uint8_t chunk = (secs - done > 18U) ? 18 : (uint8_t)(secs - done);
        if (!fs_blk_read(dev_id, pe->lba + done, chunk, buf + done * 512U)) { ok = false; break; }
        done += chunk;
    }
    sched_unlock();
    if (!ok || pak_rd32(buf) != PKG1_MAGIC || pak_rd16(buf + 4U) != 1U) {
        kfree(buf);
        return false;
    }
    *out_buf   = buf;
    *out_size  = pe->size_bytes;
    *out_count = pak_rd16(buf + 6U);
    return true;
}

bool fs_pkg_extract_entry(const uint8_t *pkg, uint32_t pkg_size, uint16_t idx,
                          bool repair_only, char out_name[32], bool *out_skipped) {
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) return false;
    sched_lock();
    uint16_t sys_id = 0, tool_id = 0, pak_id = 0, html_id = 0, help_id = 0;
    bool ok = pkg1_ensure_dirs(&di, &sys_id, &tool_id, &pak_id, &html_id, &help_id);
    if (ok) {
        ok = pkg1_extract_entry_di(&di, sys_id, tool_id, pak_id, html_id, help_id,
                                   pkg, pkg_size, idx, repair_only, out_name, out_skipped);
        if (ok && idx + 1U == pak_rd16(pkg + 6U)) {
            (void)fs_apps_register_builtins(&di);
            fs_blk_flush(0);
        }
    }
    sched_unlock();
    return ok;
}

bool fs_maint_update_kernel_from_floppy(uint8_t dev_id, bool repair_only, bool *out_skipped) {
    if (out_skipped) *out_skipped = false;
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) return false;

    sched_lock();
    AtlasFloppyDir dir;
    uint16_t ksecs = 0;
    if (!read_floppy_atls(dev_id, &dir, &ksecs, NULL)) { sched_unlock(); return false; }

    uint32_t sys_secs  = STAGE2_SECTORS + (uint32_t)ksecs;
    uint32_t sys_bytes = sys_secs * 512U;
    uint8_t *sys_buf = (uint8_t *)kalloc(sys_bytes, TID_KERNEL);
    if (!sys_buf) { sched_unlock(); return false; }

    bool ok = true;
    for (uint32_t s = 0; s < sys_secs; ) {
        uint8_t cnt = (sys_secs - s > 18U) ? 18 : (uint8_t)(sys_secs - s);
        if (!fs_blk_read(dev_id, 1U + s, cnt, sys_buf + s * 512U)) { ok = false; break; }
        s += cnt;
    }
    if (ok) {
        uint16_t sys_dir_id = 0;
        uint8_t sdent[BFFS_DIR_ENT_SIZE];
        int sidx = bffs_find_entry_in(&di, 0, BFFS_DIR_SYSTEM, "", false, NULL, sdent);
        bool skip = false;
        if (repair_only && sidx >= 0 && (sdent[1] & BFFS_ATTR_DIR)) {
            sys_dir_id = (uint16_t)(sidx + 1);
            uint32_t khash = fs_fnv1a_32(sys_buf, sys_bytes);
            skip = bffs_file_matches_fnv1a(&di, sys_dir_id, BFFS_SYS_BASE, BFFS_SYS_EXT,
                                           (uint8_t)(BFFS_ATTR_SYS | BFFS_ATTR_KERN),
                                           sys_bytes, khash);
        }
        if (skip) {
            if (out_skipped) *out_skipped = true;
        } else {
            ok = bffs_write_sys_file(&di, sys_buf, STAGE2_BYTES,
                                     sys_buf + STAGE2_BYTES, sys_bytes - STAGE2_BYTES, NULL);
            if (ok) fs_blk_flush(0);
        }
    }
    kfree(sys_buf);
    sched_unlock();
    return ok;
}

bool fs_delete_system_file(const char *base, const char *ext) {
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || di.fs_type != FS_BFFS) return false;
    sched_lock();
    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int sidx = bffs_find_entry_in(&di, 0, BFFS_DIR_SYSTEM, "", false, NULL, ent);
    bool ok = false;
    if (sidx >= 0 && (ent[1] & BFFS_ATTR_DIR)) {
        bffs_remove_sys_legacy_in(&di, (uint16_t)(sidx + 1), base, ext);
        fs_blk_flush(0);
        ok = true;
    }
    sched_unlock();
    return ok;
}

bool fs_load_sys_module_reloc_floppy(uint8_t dev_id, const char *base, const char *ext,
                                     uint16_t owner_tid, void **out_base,
                                     uint32_t *out_total_bytes, void **out_entry) {
    if (!base || !base[0] || !ext || !ext[0] || !out_base || !out_entry) return false;
    *out_base = NULL;
    if (out_total_bytes) *out_total_bytes = 0U;
    *out_entry = NULL;

    sched_lock();
    AtlasFloppyDir dir;
    if (!read_floppy_atls(dev_id, &dir, NULL, NULL)) { sched_unlock(); return false; }

    const AtlasPayloadEnt *pe = NULL;
    for (uint32_t i = 0; i < dir.count; i++) {
        char eb[13], ee[5];
        k_memcpy(eb, dir.entries[i].base, 12); eb[12] = 0;
        k_memcpy(ee, dir.entries[i].ext,  4);  ee[4]  = 0;
        if (k_strcasecmp(eb, base) == 0 && k_strcasecmp(ee, ext) == 0) {
            pe = &dir.entries[i];
            break;
        }
    }
    if (!pe || pe->size_bytes < (uint32_t)sizeof(SysBinHeader) || pe->size_bytes > 512U * 1024U) {
        sched_unlock();
        return false;
    }

    uint32_t file_sz = pe->size_bytes;
    uint32_t secs    = (file_sz + 511U) >> 9;
    uint8_t *raw     = (uint8_t *)kalloc(secs * 512U, TID_KERNEL);
    if (!raw) { sched_unlock(); return false; }

    bool ok = true;
    for (uint32_t s = 0; s < secs; ) {
        uint8_t cnt = (secs - s > 18U) ? 18 : (uint8_t)(secs - s);
        if (!fs_blk_read(dev_id, pe->lba + s, cnt, raw + s * 512U)) { ok = false; break; }
        s += cnt;
    }
    sched_unlock();
    if (!ok) { kfree(raw); return false; }

    SysBinHeader hdr;
    k_memcpy(&hdr, raw, sizeof(hdr));
    if (hdr.magic != SYS1_MAGIC || hdr.abi_version != SYS1_ABI_VER || hdr.load_addr != 0U ||
        hdr.image_size < (uint32_t)sizeof(SysBinHeader) || hdr.image_size > file_sz ||
        hdr.entry_off < (uint32_t)sizeof(SysBinHeader) || hdr.entry_off >= hdr.image_size ||
        hdr.reloc_off < hdr.image_size || hdr.reloc_off > file_sz ||
        hdr.reloc_count > (file_sz - hdr.reloc_off) / 4U ||
        hdr.bss_size > 512U * 1024U || hdr.image_size > 512U * 1024U - hdr.bss_size) {
        kfree(raw);
        return false;
    }

    uint32_t runtime_sz = hdr.image_size + hdr.bss_size;
    uint32_t alloc_sz   = (file_sz > runtime_sz) ? file_sz : runtime_sz;
    uint8_t *buf = (uint8_t *)kalloc(alloc_sz, owner_tid);
    if (!buf) { kfree(raw); return false; }
    k_memcpy(buf, raw, file_sz);
    kfree(raw);

    uint32_t base_addr = (uint32_t)(uintptr_t)buf;
    for (uint32_t i = 0; i < hdr.reloc_count; i++) {
        uint32_t roff = pak_rd32(buf + hdr.reloc_off + i * 4U);
        if (hdr.image_size < 4U || roff > hdr.image_size - 4U) {
            kfree(buf);
            return false;
        }
        uint32_t val = pak_rd32(buf + roff);
        pak_wr32(buf + roff, val + base_addr);
    }
    if (hdr.bss_size > 0U) {
        k_memset(buf + hdr.image_size, 0, hdr.bss_size);
    }

    *out_base = buf;
    if (out_total_bytes) *out_total_bytes = alloc_sz;
    *out_entry = (void *)(buf + hdr.entry_off);
    return true;
}

bool fs_stage_update_from_floppy(uint8_t dev_id, void (*phase_cb)(const char *msg),
                                 void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;

    sched_lock();
    AtlasFloppyDir dir;
    uint16_t ksecs = 0;
    if (!read_floppy_atls(dev_id, &dir, &ksecs, NULL)) { sched_unlock(); return false; }

    /* Step 1: Update MBR boot code if changed + stage new KERNEL.SYS */
    if (phase_cb) phase_cb("Staging " BFFS_SYS_FILENAME " from floppy...");
    if (progress_cb) progress_cb(0U, 100U);

    uint8_t cur_mbr[512];
    if (ata_read_sectors(0, 0, 1, cur_mbr)) {
        uint8_t exp_mbr[512];
        k_memcpy(exp_mbr, g_mbr_template, 512);
        k_memcpy(exp_mbr + 0x1BE, cur_mbr + 0x1BE, 64);
        pak_wr16(exp_mbr + 0x1FE, 0xAA55);
        if (k_memcmp(cur_mbr, exp_mbr, 512) != 0) {
            (void)fs_write_mbr(cur_mbr + 0x1BE);
        }
    }

    uint32_t sys_secs  = STAGE2_SECTORS + (uint32_t)ksecs;
    uint32_t sys_bytes = sys_secs * 512U;
    uint8_t *sys_buf = (uint8_t *)kalloc(sys_bytes, TID_KERNEL);
    if (!sys_buf) { sched_unlock(); return false; }

    bool ok = true;
    for (uint32_t s = 0; s < sys_secs; ) {
        uint8_t cnt = (sys_secs - s > 18U) ? 18 : (uint8_t)(sys_secs - s);
        if (!fs_blk_read(dev_id, 1U + s, cnt, sys_buf + s * 512U)) { ok = false; break; }
        s += cnt;
        if (progress_cb) progress_cb((s * 30U) / sys_secs, 100U);
    }
    if (ok) {
        ok = bffs_write_sys_file(&di, sys_buf, STAGE2_BYTES,
                                 sys_buf + STAGE2_BYTES, sys_bytes - STAGE2_BYTES, NULL);
    }
    kfree(sys_buf);
    if (!ok) { sched_unlock(); return false; }
    if (progress_cb) progress_cb(35U, 100U);

    /* Step 2: Copy SETUP2.SYS and BF64ATLAS.PKG (compressed) to C:\SYSTEM\ */
    uint16_t sys_dir_id = 0;
    if (!bffs_ensure_dir(&di, 0, BFFS_DIR_SYSTEM, BFFS_ATTR_SYS, &sys_dir_id)) {
        sched_unlock();
        return false;
    }

    bool staged_pkg = false;
    for (uint32_t i = 0; i < dir.count; i++) {
        const AtlasPayloadEnt *pe = &dir.entries[i];
        if (!pe->install_hdd || pe->size_bytes == 0U || pe->size_bytes > 524288U) continue;
        char base[13], ext[5];
        k_memcpy(base, pe->base, 12); base[12] = 0;
        k_memcpy(ext,  pe->ext,  4);  ext[4]   = 0;

        bool is_setup2 = (k_strcasecmp(base, "SETUP2") == 0 && k_strcasecmp(ext, "SYS") == 0);
        bool is_pkg    = (k_strcasecmp(base, "BF64ATLAS") == 0 && k_strcasecmp(ext, "PKG") == 0);
        if (!is_setup2 && !is_pkg) continue;

        if (phase_cb) {
            char msg[48];
            fmt_phase_file(msg, "Staging ", base, ext);
            phase_cb(msg);
        }

        uint32_t secs = (pe->size_bytes + 511U) >> 9;
        uint8_t *buf  = (uint8_t *)kalloc(secs * 512U, TID_KERNEL);
        if (!buf) { ok = false; break; }
        for (uint32_t s = 0; s < secs; ) {
            uint8_t cnt = (secs - s > 18U) ? 18 : (uint8_t)(secs - s);
            if (!fs_blk_read(dev_id, pe->lba + s, cnt, buf + s * 512U)) { ok = false; break; }
            s += cnt;
            if (progress_cb && is_pkg) {
                progress_cb(45U + (s * 45U) / secs, 100U);
            }
        }
        if (ok && is_pkg && (pe->size_bytes < PKG1_HDR_SIZE || pak_rd32(buf) != PKG1_MAGIC)) {
            ok = false;
        }
        if (ok) {
            ok = bffs_write_file_2part_in(&di, sys_dir_id, base, ext, BFFS_ATTR_SYS,
                                          buf, pe->size_bytes, NULL, 0, NULL, NULL);
        }
        kfree(buf);
        if (!ok) break;
        if (is_pkg) staged_pkg = true;
        if (progress_cb) progress_cb(is_setup2 ? 45U : 95U, 100U);
    }

    if (ok && staged_pkg) {
        fs_blk_flush(0);
        sched_unlock();
        fs_set_setup_stage(SETUP_STAGE_UPDATE);
        fs_set_shutdown_state(SHUTDOWN_CLEAN);
        if (progress_cb) progress_cb(100U, 100U);
        return true;
    }

    sched_unlock();
    return false;
}

bool fs_uninstall_hdd(void (*phase_cb)(const char *msg)) {
    sched_lock();
    bffs_fat_invalidate();
    uint32_t p1_lba = 0, p1_cnt = 0, p2_lba = 0;
    int st = fs_detect_existing_c(&p1_lba, &p1_cnt, &p2_lba, NULL);
    if (st == 0) { sched_unlock(); return false; }

    bool ok = false;
    if (phase_cb) phase_cb("Removing boot loader, " BFFS_SYS_FILENAME " & BFFS/BF64FS metadata...");
    if (!fs_zero_and_verify_range(0, 0, 1, NULL, false)) goto done;
    if (!fs_zero_and_verify_range(0, 0, 1, NULL, true)) goto done;

    if (st == 3) {
        if (!fs_zero_and_verify_range(0, p1_lba, 1, NULL, false)) goto done;
        if (!fs_zero_and_verify_range(0, p1_lba, 1, NULL, true)) goto done;
    } else {
        if (p1_lba > 0) {
            if (!fs_zero_and_verify_range(0, p1_lba, P1_SECTORS, NULL, false)) goto done;
            if (!fs_zero_and_verify_range(0, p1_lba, P1_SECTORS, NULL, true)) goto done;
        }
        if (p2_lba > 0) {
            if (!fs_zero_and_verify_range(0, p2_lba, 1, NULL, false)) goto done;
            if (!fs_zero_and_verify_range(0, p2_lba, 1, NULL, true)) goto done;
        }
    }
    ata_flush(0);
    bffs_fat_invalidate();
    ok = true;

done:
    sched_unlock();
    return ok;
}

