#include "fs_internal.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Legacy BF64FS v2 Read-Only & In-Place Migration Engine
 * ========================================================================= */

/* --- BF64FS -> BFFS In-Place Migration (RAM-Staged, Zero Data Loss) --- */

typedef struct {
    char     name[13];
    uint16_t bytes;
    uint8_t  pad;
} MigRec;

typedef struct {
    uint8_t  dev_id;
    uint32_t data_lba;
    uint8_t *buf;
    uint32_t cap;
    uint32_t used;
    uint16_t count;
    bool     err;
    void (*progress_cb)(uint32_t cur, uint32_t tot);
    uint16_t total_files;
} MigStageCtx;

static bool mig_stage_cb(uint16_t slot, const uint8_t *ent, uint32_t dsec,
                         const uint8_t *sec512, void *ctx) {
    (void)dsec; (void)sec512;
    MigStageCtx *m = (MigStageCtx *)ctx;
    if (ent[0] != 1) return true;

    uint16_t bytes = pak_rd16(ent + 14);
    if (bytes > PROG_RAM_SIZE) bytes = PROG_RAM_SIZE;
    uint32_t need = (uint32_t)sizeof(MigRec) + bytes;
    if (m->used + need > m->cap) { m->err = true; return false; }

    MigRec rec;
    k_memset(&rec, 0, sizeof(rec));
    pak_extract_entry_name(ent, rec.name);
    rec.bytes = bytes;
    k_memcpy(m->buf + m->used, &rec, sizeof(rec));
    m->used += (uint32_t)sizeof(rec);

    if (bytes > 0) {
        uint8_t secs = (uint8_t)((bytes + 511U) >> 9);
        uint32_t slot_lba = m->data_lba + (uint32_t)(slot - 1U) * 32U;
        if (!fs_blk_read(m->dev_id, slot_lba, secs, fs_slot_buf)) { m->err = true; return false; }
        k_memcpy(m->buf + m->used, fs_slot_buf, bytes);
        m->used += bytes;
    }
    m->count++;
    if (m->progress_cb && m->total_files > 0) m->progress_cb(m->count, m->total_files);
    return true;
}

/* Read pristine 64 KB OS image (stage2 @ LBA 1 + kernel @ LBA 2..128) from Setup floppy.
 * Avoids baking live runtime-mutated .data (FAT cache, TUI label, FDC state) into BF64.SYS. */

bool fs_migrate_bf64fs_to_bffs(uint8_t dev_id, bool unify_sys_hdd, uint16_t *migrated_out,
                               void (*phase_cb)(const char *msg),
                               void (*progress_cb)(uint32_t cur, uint32_t tot)) {
    sched_lock();
    bool ok = false;
    uint8_t *stage_buf = NULL;
    uint32_t stage_cap = 0;
    bool heap_stage = false;

    DriveInfo di;
    if (!fs_probe_drive(dev_id, &di) || !di.formatted || di.fs_type != FS_BF64FS) goto done;

    /* Preserve OS settings from legacy BF64FS superblock */
    uint8_t vm_cfg = 0, shell_cfg = 0;
    if (!fs_blk_read(dev_id, di.base_lba, 1, fs_sec_buf)) goto done;
    vm_cfg    = (fs_sec_buf[5] == 1) ? 1 : 0;
    shell_cfg = (fs_sec_buf[6] == 1) ? 1 : 0;

    /* Allocate RAM staging buffer safely via kheap (never clobbering active 0x00200000 heap) */
    {
        KHeapStats hs;
        kheap_stats(&hs);
        uint32_t want = 0;
        if (hs.largest_free > 131072U) {
            want = hs.largest_free - 65536U;
            if (want > 2U * 1024U * 1024U) want = 2U * 1024U * 1024U;
            want &= ~4095U;
        }
        if (want >= 81920U) {
            stage_buf = (uint8_t *)kalloc(want, TID_KERNEL);
            if (stage_buf) {
                stage_cap = want;
                heap_stage = true;
            }
        }
    }
    if (!stage_buf) {
#ifdef BF64_HOST_TEST
        extern uint8_t *host_mig_stage_buf(uint32_t *out_cap);
        stage_buf = host_mig_stage_buf(&stage_cap);
#else
        if (!sched_is_active()) {
            volatile uintptr_t low_addr = PAK_DYN_BASE;
            stage_buf = (uint8_t *)low_addr;
            stage_cap = PAK_DYN_MAX + APP_MAX_BYTES;
        }
#endif
    }
    if (!stage_buf || stage_cap < 16384U) goto done;

    bool do_unify = (unify_sys_hdd && dev_id == 0 && di.base_lba == P2_DEFAULT_LBA);
    uint8_t *sys_img = NULL;
    uint32_t sys_secs = fs_sys_image_sectors();
    uint32_t sys_bytes = sys_secs * 512U;
    uint8_t *file_buf = stage_buf;
    uint32_t file_cap = stage_cap;

    if (do_unify) {
        if (stage_cap < sys_bytes + 16384U) goto done;
        sys_img  = stage_buf;
        file_buf = stage_buf + sys_bytes;
        file_cap = stage_cap - sys_bytes;

        /* Capture pristine OS image (stage2 + kernel) for KERNEL.SYS */
        if (g_boot_info.boot_drive < 0x80) {
            if (!fs_read_floppy_sys_image(sys_img, sys_secs)) goto done;
        } else {
            /* Booted from HDD (CONVERT C:): back up clean legacy P1 from disk */
            sys_secs = P1_SECTORS;
            sys_bytes = P1_SECTORS * 512U;
            for (uint32_t s = 0; s < P1_SECTORS; s += 32U) {
                uint8_t cnt = (P1_SECTORS - s > 32U) ? 32 : (uint8_t)(P1_SECTORS - s);
                if (!ata_read_sectors(0, 1U + s, cnt, sys_img + s * 512U)) goto done;
            }
        }
    }

    /* Phase 1: Read & stage all BF64FS files into RAM before touching disk */
    if (phase_cb) phase_cb("Reading existing BF64FS files into memory...");
    MigStageCtx m = { dev_id, di.data_lba, file_buf, file_cap, 0, 0, false, progress_cb, di.used_slots };
    int rc = pak_dir_scan(dev_id, di.base_lba, di.max_slots, false, mig_stage_cb, &m);
    if (rc == PAK_DIR_IOERR || m.err) goto done;

    /* Phase 2: Quick-format target volume as pure BFFS v1 (SB @ LBA 1 if unified C:) */
    uint32_t target_sb_lba = do_unify ? 1U : di.base_lba;
    if (!bffs_format_internal(dev_id, target_sb_lba, di.total_sectors, false, do_unify,
                              vm_cfg, shell_cfg, NULL, phase_cb, progress_cb)) {
        goto done;
    }

    /* If unifying C:, install BFFS-aware MBR + single active 0xBF partition (LBA 1..End) */
    if (do_unify) {
        uint32_t eff_secs = (di.total_sectors > MAX_TARGET_SECTORS) ? MAX_TARGET_SECTORS : di.total_sectors;
        uint8_t ptbl[64];
        fs_build_unified_bffs_ptbl(ptbl, eff_secs);
        if (!fs_write_mbr(ptbl)) goto done;
        ata_flush(0);
    }

    /* Phase 3: Write KERNEL.SYS (if unified C:) + all staged user files into pure BFFS */
    DriveInfo new_di;
    if (!fs_probe_drive(dev_id, &new_di) || new_di.fs_type != FS_BFFS) goto done;

    if (do_unify) {
        if (phase_cb) phase_cb("Installing " BFFS_SYS_FILENAME "...");
        if (!bffs_write_sys_file(&new_di, sys_img, STAGE2_BYTES,
                                 sys_img + STAGE2_BYTES, sys_bytes - STAGE2_BYTES, progress_cb)) goto done;
        if (!fs_install_atlas_sys_files(&new_di, phase_cb, progress_cb)) goto done;
    }

    if (phase_cb) phase_cb("Writing migrated files to BFFS (4 KB clusters)...");
    if (progress_cb) progress_cb(0, m.count ? m.count : 1U);
    uint32_t off = 0;
    for (uint16_t i = 0; i < m.count; i++) {
        MigRec rec;
        k_memcpy(&rec, file_buf + off, sizeof(rec));
        off += (uint32_t)sizeof(rec);
        char mbase[25], mext[9];
        if (!fs_split_name_ext(rec.name, mbase, mext)) {
            k_memcpy(mbase, rec.name, 13);
            mext[0] = 0;
        }
        if (!bffs_write_file(&new_di, mbase, mext, file_buf + off, rec.bytes)) goto done;
        off += rec.bytes;
        if (progress_cb) progress_cb(i + 1U, m.count);
    }
    fs_blk_flush(dev_id);
    fs_reset_all_vts_on_dev(dev_id);
    if (migrated_out) *migrated_out = m.count;
    ok = true;

done:
    if (heap_stage) kfree(stage_buf);
    sched_unlock();
    return ok;
}

