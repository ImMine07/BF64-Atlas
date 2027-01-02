#ifndef BF64_FS_INTERNAL_H
#define BF64_FS_INTERNAL_H

#include "bf64.h"

/* =========================================================================
 * BF64 Atlas b3.0 - Internal Shared Storage Engine Declarations
 *   Shared across fs_bffs.c, fs_legacy.c, and fs_sysmod.c
 * ========================================================================= */

extern uint8_t fs_sec_buf[512];
extern uint8_t fs_slot_buf[16384];

/* Low-level block & superblock helpers (fs_bffs.c) */
bool fs_blk_write(uint8_t dev_id, uint32_t lba, uint8_t cnt, const void *buf);
void fs_blk_flush(uint8_t dev_id);
bool fs_is_bf64_superblock(const uint8_t *buf);
bool fs_is_bffs_superblock(const uint8_t *buf);
void bffs_fat_invalidate(void);
bool fs_split_name_ext(const char *full, char out_base[25], char out_ext[9]);
bool fs_zero_and_verify_range(uint8_t dev_id, uint32_t start_lba, uint32_t total_cnt,
                              void (*progress_cb)(uint32_t cur, uint32_t tot),
                              bool is_verify_phase);

/* Core BFFS operations (fs_bffs.c) */
int  bffs_find_entry_in(const DriveInfo *di, uint16_t parent_id, const char *base, const char *ext,
                        bool wildcard, int *out_first_free, uint8_t out_ent64[BFFS_DIR_ENT_SIZE]);
bool bffs_ensure_dir(const DriveInfo *di, uint16_t parent_id, const char *name,
                     uint8_t extra_attr, uint16_t *out_dir_id);
bool bffs_write_file_2part_in(const DriveInfo *di, uint16_t parent_id,
                              const char *base, const char *ext,
                              uint8_t attr, const uint8_t *p1, uint32_t len1,
                              const uint8_t *p2, uint32_t len2,
                              void (*progress_cb)(uint32_t cur, uint32_t tot),
                              uint32_t *out_head);
bool bffs_write_file(const DriveInfo *di, const char *base, const char *ext,
                     const uint8_t *data, uint32_t size_bytes);
void bffs_remove_sys_legacy_in(const DriveInfo *di, uint16_t parent_id,
                               const char *base, const char *ext);
bool bffs_remove_entry_in(const DriveInfo *di, uint16_t parent_id,
                          const char *base, const char *ext, bool allow_empty_dir);
bool bffs_write_sys_file(const DriveInfo *di, const uint8_t *stage2_buf, uint32_t stage2_bytes,
                         const uint8_t *kernel_buf, uint32_t kernel_bytes,
                         void (*progress_cb)(uint32_t cur, uint32_t tot));
bool bffs_read_file(const DriveInfo *di, const uint8_t ent[BFFS_DIR_ENT_SIZE],
                    uint8_t *dst, uint32_t max_bytes);
bool bffs_format_internal(uint8_t dev_id, uint32_t sb_lba, uint32_t total_secs,
                          bool full_mode, bool unified_sys,
                          uint8_t vm_cfg, uint8_t shell_cfg,
                          uint16_t *files_out,
                          void (*phase_cb)(const char *msg),
                          void (*progress_cb)(uint32_t cur, uint32_t tot));
void fs_reset_all_vts_on_dev(uint8_t dev_id);

/* System module & installer helpers (fs_sysmod.c) */
uint8_t  fs_setup_floppy_dev(void);
uint32_t fs_atls_dir_lba(void);
uint32_t fs_sys_image_sectors(void);
bool     fs_read_floppy_sys_image(uint8_t *dst, uint32_t total_secs);
void     fs_build_unified_bffs_ptbl(uint8_t ptbl[64], uint32_t total_secs);
bool     fs_write_mbr(const uint8_t ptbl[64]);
bool     fs_install_atlas_sys_files(const DriveInfo *di, void (*phase_cb)(const char *msg),
                                      void (*progress_cb)(uint32_t cur, uint32_t tot));

#endif
