#ifndef BF64_H
#define BF64_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "pak/pak_abi.h"
#include "sys_abi.h"
#include "bf64_paths.h"

/* =========================================================================
 * BF64 b3.0 'Atlas' (32-bit Protected Mode) Core Definitions
 * ========================================================================= */

#define BF64_VER_MAJOR      3
#define BF64_VER_MINOR      0
#define BF64_BUILD_YEAR     2027
#define BF64_BUILD_SEQ      23
#define BF64_OS_NAME        "BF64 Atlas"
#define BF64_VERSION        "Atlas"
#define BF64_CODENAME       "Atlas"
#define BF64_BUILD_STR      "2027.00023"
#define BF64_VER_FULL       "BF64 Atlas (Build 2027.00023)"
#define BF64_VER_MAGIC      0x52564642U /* "BFVR" */

#define BFC_MAGIC           0x31434642U /* "BFC1" */
#define BFC_VERSION         1U

#define MAX_TARGET_SECTORS  2100000U
#define PROG_RAM_SIZE       16384U
#define PROG_LIMIT          16128U
#define EXEC_BUF_SIZE       32768U
#define TAPE_SIZE           32768U      /* 32 KB circular tape */
#define OPT_IR_MAX_OPS      8192U       /* 32 KB IR buffer (4 bytes/op) */
#define OPT_STK_MAX         1024U
#define OPT_MAP_MAX         512U

/* File system types & BFFS v1 geometry */
#define FS_NONE             0U
#define FS_BF64FS           1U          /* Legacy BF64FS v2 (read-only + migrate) */
#define FS_BFFS             2U          /* BFFS v1 (4 KB linked-list clusters, 24-char names) */

#define BFFS_CLUSTER_SECS   8U          /* 4096 bytes per cluster */
#define BFFS_CLUSTER_BYTES  4096U
#define BFFS_NAME_MAX       24U         /* Base filename max (excluding extension) */
#define BFFS_EXT_MAX        8U          /* Extension max (excluding dot, stored at +0x28) */
#define BFFS_DIR_ENT_SIZE   64U         /* 8 entries per 512 B sector */
#define BFFS_CLUST_FREE     0x00000000U
#define BFFS_CLUST_EOF      0xFFFFFFFFU
#define BFFS_FLAG_UNIFIED   0x01U       /* Unified bootable BFFS volume (KERNEL.SYS inside BFFS) */
#define BFFS_FLAG_RO        0x02U       /* Persistent software read-only volume (SW-RO) */
#define BFFS_ATTR_BF        0x01U       /* User file */
#define BFFS_ATTR_SYS       0x02U       /* Protected OS system file/folder */
#define BFFS_ATTR_DIR       0x04U       /* Directory entry (parent_id @ +0x02..0x03) */
#define BFFS_ATTR_KERN      0x08U       /* Kernel-only protected file (KERNEL.SYS) */
#define RM16_TRAMP_ADDR     0x00006000U
#define BOOTSEC_PHYS_ADDR   0x00007C00U
#define STAGE2_PHYS_ADDR    0x00007E00U
#define STAGE2_SECTORS      4U          /* 2048 B Stage 2 high-RAM loader */
#define STAGE2_BYTES        (STAGE2_SECTORS * 512U)
#define KERNEL_PHYS_ADDR    0x00100000U /* High-RAM kernel base (1 MB+) */
#define KERNEL_MAX_SECTORS  28672U      /* 14 MB x86 architectural ceiling (below 15-16 MB ISA hole) */
#define P1_SECTORS          128U        /* Legacy 2-partition BF64FS Partition 1 size (64 KB) */
#define BFFS_SYS_BYTES      (P1_SECTORS * 512U) /* Legacy 64 KB default when kernel_sectors==0 */
#define P2_DEFAULT_LBA      129U
#define MAX_ATA_DRIVES      24U         /* C:..Z: */
#define DEV_FLOPPY_A        24U
#define DEV_FLOPPY_B        25U
#define DEV_RAM_BASE        26U         /* 26..51 = AR:..ZR: (RAM mirror drives) */
#define MAX_ALL_DRIVES      52U         /* A:..Z: (0..25) + AR:..ZR: (26..51) */
#define MAX_RAMDISKS        4U          /* Up to 4 concurrent RAM disks */
#define DRV_RAM_CODE(ltr)   ((char)(0x80U + (uint8_t)((ltr) - 'A')))
#define DRV_IS_RAM_CODE(c)  ((uint8_t)(c) >= 0x80U && (uint8_t)(c) < 0x9AU)
#define DRV_RAM_BASE_LTR(c) ((char)('A' + ((uint8_t)(c) - 0x80U)))
#define DRV_IS_VALID_CODE(c) (((c) >= 'A' && (c) <= 'Z') || DRV_IS_RAM_CODE(c))

/* Kernel console & shell VGA attributes (TUI SM_* & KEY_* live in pak/pak_abi.h) */
#define CON_TEXT            0x07
#define CON_HDR             0x0F
#define CON_OK              0x0A
#define CON_FAIL            0x0C
#define CON_SKIP            0x0E

#define SHELL_CLASSIC_ATTR  0x19        /* Classic BF64: light blue on blue */
#define SHELL_EXT_ATTR      0x0F        /* Extended Console: bright white on black */

typedef struct __attribute__((packed)) BootInfo_s {
    uint8_t  boot_drive;
    uint8_t  pad0;          /* A20 OK flag (1 if enabled) */
    uint16_t kernel_sectors;
    uint32_t conv_ram_kb;
    uint32_t ext_ram_kb;
    uint32_t atls_lba;
    uint32_t e820_base;     /* Largest usable E820 region >= 1 MB (32-bit phys base) */
    uint32_t e820_size;     /* Usable bytes below 4 GB in that region */
    uint32_t e820_total_kb; /* Total usable RAM KB (< 4 GB) reported by E820 */
    uint8_t  e820_entries;  /* Number of E820 entries scanned (0 if unsupported) */
    uint8_t  e820_pad[3];
} BootInfo;

typedef struct DriveInfo_s {
    bool     present;
    char     letter;        /* 'A'..'Z' */
    uint8_t  ata_idx;       /* 0..23=C:..Z: (IDE/SATA), 24=A:, 25=B: (Floppy) */
    uint8_t  fs_type;       /* FS_NONE, FS_BF64FS, FS_BFFS */
    bool     is_floppy;
    bool     is_bf64exec;
    bool     is_bf64app;
    bool     unified_sys;   /* True for unified BFFS bootable system volume */
    bool     hw_ro;         /* Hardware write-protected media (FDC ST3 bit 6 WP) */
    bool     sw_ro;         /* Software read-only volume (BFFS_FLAG_RO or /T) */
    char     app_title[33];
    uint32_t total_sectors;
    uint32_t base_lba;      /* Volume superblock LBA */
    bool     formatted;
    uint32_t fat_lba;       /* BFFS Next-Cluster Table LBA */
    uint32_t fat_secs;      /* BFFS Next-Cluster Table sectors */
    uint32_t dir_lba;       /* BFFS Root Directory LBA */
    uint32_t dir_secs;      /* BFFS Root Directory sectors */
    uint32_t data_lba;      /* Data start LBA (Cluster 1 / Slot 1) */
    uint32_t total_clusters;/* BFFS total 4 KB clusters */
    uint32_t used_clusters; /* BFFS used 4 KB clusters */
    uint16_t max_slots;     /* BF64FS max slots / BFFS max files */
    uint16_t used_slots;    /* BF64FS used slots / BFFS used files */
    bool     is_ramdisk;    /* True when mounted as a RAM disk via RAMDISK MOUNT */
} DriveInfo;

typedef struct __attribute__((packed)) Bf64VerStamp_s {
    uint32_t magic;         /* BF64_VER_MAGIC ("BFVR") */
    uint16_t major;
    uint16_t minor;
    uint16_t build_year;
    uint32_t build_seq;
    uint16_t reserved;
} Bf64VerStamp;

typedef struct __attribute__((packed)) BfcHeader_s {
    uint32_t magic;         /* BFC_MAGIC ("BFC1") */
    uint32_t version;       /* BFC_VERSION (1) */
    uint32_t src_size;
    uint32_t src_checksum;
    uint32_t op_count;
} BfcHeader;

/* Global OS state */
extern BootInfo g_boot_info;
extern uint8_t  g_vm_opt_mode;      /* 0 = Classic (default), 1 = Optimize (+ .BFC cache) */
extern uint8_t  g_basic_opt_mode;   /* 0 = Classic (live), 1 = Optimize (+ .BSC cache) */
extern uint8_t  g_vga12_full_copy;  /* 1 = Full Frame Copy (default), 0 = Dirty Blit (fast) */
extern uint8_t  g_shell_mode;       /* 0 = Classic Blue (default), 1 = Extended B/W */
extern uint8_t  g_shell_attr;       /* 0 = use g_shell_mode default, else custom (bg<<4)|fg */
extern char     g_cur_drive;        /* Current working drive ('A'..'Z', default 'C') */
extern uint8_t  g_mbr_template[512]; /* Embedded HDD MBR from mbr.bin */
extern const uint8_t g_rm16_tramp[]; /* Embedded 32->16-bit Real Mode trampoline */
extern const uint32_t g_rm16_tramp_size;
extern const Bf64VerStamp g_bf64_ver_stamp;

/* Inline x86 port I/O */
static inline uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outb(uint16_t port, uint8_t v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint16_t inw(uint16_t port) {
    uint16_t v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outw(uint16_t port, uint16_t v) {
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outl(uint16_t port, uint32_t v) {
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}
static inline void io_wait(void) {
    outb(0x80, 0);
}

/* Reusable feature packs (pak/<feature>.pak) */
#include "pak/bf64_pak.h"

/* System control (kernel.c) */
void  sys_reboot(void);
void  sys_shutdown(void);
void  sys_chainload_rm16(uint8_t bios_dl);
void  sys_vga_bios_mode(uint8_t mode);

/* vga.c */
void vga_cursor_enable(bool on);
void vga_cursor_set(int row, int col);
void vga_fill_rect(int r0, int c0, int r1, int c1, char ch, uint8_t attr);
void vga_draw_box(int r0, int c0, int r1, int c1, uint8_t border_attr, uint8_t fill_attr);
void vga_print_at(int row, int col, const char *s, uint8_t attr);
void vga_print_center(int row, const char *s, uint8_t attr);
void vga_init_console_black(void);
void vga_shell_reset_attr(void);
void vga_init_shell(void);
void vga_shell_putchar(char c);
void vga_shell_puts(const char *s);
void vga_shell_put_u32(uint32_t v);
void vga_shell_put_u32_pad(uint32_t v, int width);
void vga_shell_backspace(void);
void vga_print_shell_banner(void);
/* Kernel VGA 256-color (Mode 13h 320x200x256) driver (vga.c) */
bool     vga_gfx_enter(bool double_buf);
void     vga_gfx_leave(void);
bool     vga_gfx_is_active(void);
uint16_t vga_gfx_owner_tid(void);
void     vga_gfx_set_double_buf(bool on);
void     vga_gfx_clear(uint8_t col);
void     vga_gfx_flip(void);
void     vga_gfx_putpx(int x, int y, uint8_t col);
uint8_t  vga_gfx_getpx(int x, int y);
void     vga_gfx_line(int x0, int y0, int x1, int y1, uint8_t col);
void     vga_gfx_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled);
void     vga_gfx_circle(int cx, int cy, int r, uint8_t col);
void     vga_gfx_paint(int sx, int sy, uint8_t fill_col, uint8_t border_col);
void     vga_gfx_draw_text(int x, int y, const char *txt, uint8_t col);
void     vga_gfx_set_pal(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8);
void     vga_gfx_reset_pal(void);
uint8_t  vga_gfx_rgb_to_idx(int r, int g, int b);
uint8_t *vga_gfx_backbuf(void);
bool     vga12_enter(void);
void     vga12_leave(void);
bool     vga12_is_active(void);
void     vga12_clear(uint8_t col);
void     vga12_flip(void);
void     vga12_putpx(int x, int y, uint8_t col);
void     vga12_hline(int x, int y, int w, uint8_t col);
void     vga12_fill_rect(int x, int y, int w, int h, uint8_t col);
const uint8_t *vga12_font_8x16(void);
uint8_t  vga12_getpx(int x, int y);
void     vga12_line(int x0, int y0, int x1, int y1, uint8_t col);
void     vga12_box(int x0, int y0, int x1, int y1, uint8_t col, bool filled);
void     vga12_circle(int cx, int cy, int r, uint8_t col);
void     vga12_paint(int sx, int sy, uint8_t fill_col, uint8_t border_col);
void     vga12_draw_text(int x, int y, const char *txt, uint8_t col);
void     vga12_set_pal(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8);
void     vga12_blit_linear(const uint8_t *src);
uint8_t  vga_gfx_suspend_for_modal(void);
void     vga_gfx_resume_from_modal(uint8_t saved_mode);
void     vga_gfx_discard_suspended(void);

/* audio.c (Intel ICH AC'97 PCI + Sound Blaster 16 ISA) */
void        audio_init(void);
uint8_t     audio_device_type(void);
const char *audio_device_name(void);
void        audio_set_volume(uint8_t vol_0_15);
uint8_t     audio_get_volume(void);
bool        audio_play_pcm(const uint8_t *pcm8, uint32_t len, uint32_t rate_hz);
bool        audio_tone(uint32_t freq_hz, uint32_t ms);
void        audio_stop(void);
bool        audio_is_playing(void);

/* kbd.c */
uint16_t kbd_getkey(void);
bool     kbd_check_esc(void);
void     kbd_flush(void);

/* ata.c */
void ata_init(void);
void ata_rescan(void);
bool ata_identify(uint8_t drv, uint32_t *out_sectors);
bool ata_read_sectors(uint8_t drv, uint32_t lba, uint8_t count, void *buf);
bool ata_write_sectors(uint8_t drv, uint32_t lba, uint8_t count, const void *buf);
void ata_flush(uint8_t drv);

/* fdc.c */
bool fdc_probe(uint8_t drv, uint32_t *out_sectors);
bool fdc_read_sectors(uint8_t drv, uint32_t lba, uint8_t count, void *buf);
bool fdc_write_sectors(uint8_t drv, uint32_t lba, uint8_t count, const void *buf);
bool fdc_is_write_protected(uint8_t drv);

/* bf64fs.c (BFFS v1 + Read-Only Legacy BF64FS v2 + Migration + RAM Disks) */
int  fs_ramdisk_mount(char src_ltr, char dst_ltr, void (*progress_cb)(uint32_t cur, uint32_t tot),
                      uint32_t *out_kb, uint8_t *out_fs_type);
bool fs_ramdisk_unmount(char dst_ltr, uint32_t *out_kb);
uint32_t fs_ramdisk_unmount_all(void);
bool fs_ramdisk_info(uint32_t slot, char *out_dst, char *out_src, uint32_t *out_kb, uint8_t *out_fs_type);
void cmd_ramdisk(const char *arg);
bool fs_blk_read(uint8_t dev_id, uint32_t lba, uint8_t cnt, void *buf);
bool fs_letter_to_dev_id(char ltr, uint8_t *out_dev);
char fs_dev_id_to_letter(uint8_t dev_id);
bool fs_read_raw_sector(uint8_t dev_id, uint32_t lba, void *buf);
const char *fs_get_ext(const char *name);
void fs_calc_geom(uint32_t vol_secs, uint16_t *out_slots, uint16_t *out_dir_secs);
void bffs_calc_geom(uint32_t vol_secs, uint32_t *out_clusters, uint32_t *out_fat_secs, uint32_t *out_dir_secs);
bool fs_probe_drive(uint8_t dev_id, DriveInfo *out);
uint8_t fs_vol_get_ro(uint8_t dev_id);
int  fs_vol_set_ro(uint8_t dev_id, bool ro, bool temp_only);
void fs_load_os_cfg(void);
void fs_save_os_cfg(void);
bool fs_defrag_drive(uint8_t dev_id, uint32_t base_lba, uint16_t *moved_out, uint16_t *cleaned_out,
                     void (*progress_cb)(uint32_t cur, uint32_t tot));
bool fs_format_drive(uint8_t dev_id, uint32_t base_lba, uint32_t total_secs, bool full_mode,
                     uint16_t *slots_out, void (*phase_cb)(const char *msg),
                     void (*progress_cb)(uint32_t cur, uint32_t tot));
bool fs_migrate_bf64fs_to_bffs(uint8_t dev_id, bool unify_sys_hdd, uint16_t *migrated_out,
                               void (*phase_cb)(const char *msg),
                               void (*progress_cb)(uint32_t cur, uint32_t tot));
bool fs_install_hdd(bool full_mode, bool upgrade_only, bool migrate_to_bffs,
                    void (*phase_cb)(const char *msg),
                    void (*progress_cb)(uint32_t cur, uint32_t tot));
bool fs_uninstall_hdd(void (*phase_cb)(const char *msg));
int  fs_detect_existing_c(uint32_t *p1_lba, uint32_t *p1_cnt, uint32_t *p2_lba, uint8_t *out_fs_type);
bool fs_detect_installed_ver(int exist, uint32_t p1_lba, Bf64VerStamp *out_ver);
int  bf64_ver_cmp(const Bf64VerStamp *a, const Bf64VerStamp *b);
bool fs_bfc_load(const DriveInfo *di, const char *bfc_base, BfcHeader *out_hdr,
                 void *ir_buf, uint32_t max_ir_bytes);
bool fs_bfc_save(const DriveInfo *di, const char *bfc_base, const BfcHeader *hdr,
                 const void *ir_buf, uint32_t ir_bytes);
bool fs_load_sys_module(const char *dir_name, const char *base, const char *ext,
                        uint32_t expected_addr, uint32_t max_bytes, void **out_entry);
bool fs_load_sys_module_reloc(const char *dir_name, const char *base, const char *ext,
                              uint16_t owner_tid, void **out_base,
                              uint32_t *out_total_bytes, void **out_entry);
bool fs_load_sys_module_reloc_at(uint8_t dev_id, uint16_t parent_id,
                                 const char *base, const char *ext,
                                 uint16_t owner_tid, void **out_base,
                                 uint32_t *out_total_bytes, void **out_entry);
bool fs_read_sys_pak(const char *pak_name, uint8_t **out_buf, uint32_t *out_bytes);
#define SHUTDOWN_CLEAN          0U
#define SHUTDOWN_DIRTY_POWER    1U
#define SHUTDOWN_DIRTY_OS_KILL  2U
#define SHUTDOWN_DIRTY_OS_FAULT 3U
#define SHUTDOWN_DIRTY_PANIC    4U

const char *fs_path_get(void);
bool fs_path_set(const char *new_path);
void fs_path_reset(void);
uint8_t fs_get_shutdown_state(void);
void fs_set_shutdown_state(uint8_t state);
#define SETUP_STAGE_NONE        0U
#define SETUP_STAGE_INSTALL     2U
#define SETUP_STAGE_UPDATE      3U

uint8_t fs_get_setup_stage(void);
void fs_set_setup_stage(uint8_t stage);
bool fs_probe_setup_floppy(uint8_t dev_id, Bf64VerStamp *out_ver);
bool fs_load_sys_module_reloc_floppy(uint8_t dev_id, const char *base, const char *ext,
                                     uint16_t owner_tid, void **out_base,
                                     uint32_t *out_total_bytes, void **out_entry);
bool fs_stage_update_from_floppy(uint8_t dev_id, void (*phase_cb)(const char *msg),
                                 void (*progress_cb)(uint32_t cur, uint32_t tot));
bool fs_pkg_load_from_c(uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count);
bool fs_pkg_load_from_floppy(uint8_t dev_id, uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count);
bool fs_pkg_extract_entry(const uint8_t *pkg, uint32_t pkg_size, uint16_t idx,
                          bool repair_only, char out_name[32], bool *out_skipped);
bool fs_maint_update_kernel_from_floppy(uint8_t dev_id, bool repair_only, bool *out_skipped);
bool fs_delete_system_file(const char *base, const char *ext);
bool launch_setup2_maintenance(uint8_t dev_id);
bool fs_load_atls_module(const char *base, const char *ext,
                         uint32_t expected_addr, uint32_t max_bytes, void **out_entry);
void fs_inuse_init(void);
bool fs_inuse_acquire(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext);
void fs_inuse_release(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext);
bool fs_inuse_check(uint8_t dev_id, uint16_t parent_dir_id, const char *base, const char *ext);
bool fs_inuse_acquire_sys(const char *dir_name, const char *base, const char *ext);
void fs_inuse_release_sys(const char *dir_name, const char *base, const char *ext);
int  fs_check_edit_access(const char *path);
bool fs_save_prog_buf(const char *arg, const uint8_t *buf, uint16_t bytes);
bool fs_load_prog_buf(const char *arg, uint8_t *buf, uint32_t max_bytes);
int  fs_read_raw_file(const char *path, uint8_t *buf, uint32_t max_bytes, uint32_t *out_bytes);
int  fs_write_raw_file(const char *path, const uint8_t *buf, uint32_t bytes);
void cmd_dir_all(void);
void cmd_dir_drive(char ltr);
void cmd_dir_path(const char *arg);
void cmd_cd_drive(char ltr);
void cmd_cd_path(const char *arg);
void cmd_mkdir(const char *arg);
void cmd_rmdir(const char *arg);
void cmd_del_file(const char *arg);
void cmd_rename_file(const char *arg);
void cmd_run_file(const char *arg);
void cmd_bf_run_file(const char *arg);
bool fs_try_exec_direct(const char *line);
void fs_set_install_is_repair(bool is_repair);
void fs_last_repair_stats(uint32_t *checked, uint32_t *repaired, uint32_t *skipped);
bool fs_list_dir(char drv_ltr, uint16_t dir_id, FmDirEntry *out, uint32_t max_entries,
                 uint32_t *out_count, uint16_t *out_parent_id);
int  fs_copy_file(const char *src_path, const char *dst_path);
int  fs_move_file(const char *src_path, const char *dst_path);
uint32_t fs_apps_list_entries(void *out_entries, uint32_t max_entries);
bool fs_apps_find_by_ext(const char *ext, char out_app_name[20]);
uint32_t sched_snapshot(TaskSnap *out, uint32_t max_tasks, uint32_t *out_total_ticks);
bool kbd_try_getkey(uint16_t *out_key);

/* Phase 6: C:\SYSTEM\APPS.DB Application Registry & Installer */
#define APPS_DB_MAGIC       0x42445041U /* "APDB" */
#define APPS_DB_VER         1U
#define APPS_DB_MAX         32U
#define APP_OWNER_USR       0U
#define APP_OWNER_SYS       1U
#define APP_FLAG_BUILTIN    0x01U
#define APP_FLAG_REMOVABLE  0x02U

typedef struct __attribute__((packed)) {
    uint8_t  used;
    uint8_t  owner;         /* APP_OWNER_USR / APP_OWNER_SYS */
    uint8_t  flags;         /* APP_FLAG_BUILTIN / APP_FLAG_REMOVABLE */
    uint8_t  pad;
    char     app_name[20];  /* e.g. "EDIT", "BF", "CALC" */
    char     exec_path[48]; /* e.g. "\\TOOL\\EDIT.SYS", "\\APPS\\CALC\\CALC.SYS" */
    char     version[12];   /* e.g. "b3.0" */
    char     assoc_ext[12]; /* e.g. "TXT", "BF", "" */
} AppDbEntry;

typedef struct __attribute__((packed)) {
    uint32_t   magic;
    uint32_t   version;
    uint32_t   count;
    uint32_t   reserved;
    AppDbEntry entries[APPS_DB_MAX];
} AppDbFile;

bool fs_apps_register_builtins(const DriveInfo *di);
bool fs_apps_lookup_exec(const char *app_name, char out_exec_path[48]);
void cmd_app(const char *arg);
void cmd_install(const char *arg);
void cmd_uninstall(const char *arg);
bool app_launch_bf64app_buf(const uint8_t *buf, uint32_t buf_bytes);

/* Working directory globals (kernel.c) */
extern uint16_t g_cur_dir_id;
extern char     g_cur_dir_path[64];

/* BF.SYS / EDIT.SYS / generic C:\TOOL\*.SYS executable module bridge */
void exec_bf(const char *src);
void bf_exec_file_via_sys(const DriveInfo *di, const char *base,
                          const uint8_t *raw, uint32_t raw_sz);
void bf_launch_shell(void);
void edit_launch(const char *initial_path);
bool sys_try_exec_sys_module(const char *base, const char *ext, const char *args);
bool sys_exec_sys_file(uint8_t dev_id, uint16_t parent_id,
                       const char *base, const char *ext, const char *args);

/* tui.c (Kernel TUI Primitives exported via tui.pak) */
void tui_draw_base(const char *win_title, const char *status);
void tui_draw_dialog(const char *box_title);
void tui_clear_dialog(void);
void tui_draw_status(const char *status);
void tui_draw_2opt(int sel, const char *opt0, const char *opt1);
void tui_draw_bar_frame(void);
void tui_set_bar_label(const char *label);
void tui_update_bar(uint32_t cur, uint32_t tot);
bool tui_confirm_window(const char *win_title, const char *box_title,
                        const char *warn1, const char *warn2,
                        const char *ask, const char *status);

/* kheap.c (1 MB Extended RAM Dynamic Heap) */
#define KHEAP_EXT_BASE      0x00100000U
#define KHEAP_FALLBACK_BASE 0x00068000U
#define KHEAP_FALLBACK_SIZE 0x0001C000U /* 112 KB fallback for < 1.25 MB RAM */
#define TID_KERNEL          0U
#define TID_OS              1U
#define TID_BF_SYS          2U
#define TID_EDIT_SYS        3U
#define TID_USER_APP        4U

void     kheap_init(void *base_ptr, uint32_t size_bytes, bool is_extended);
void     kheap_init_from_bootinfo(void);
void    *kalloc(uint32_t size, uint16_t owner_tid);
void    *kzalloc(uint32_t size, uint16_t owner_tid);
void    *krealloc(void *ptr, uint32_t new_size, uint16_t owner_tid);
void     kfree(void *ptr);
uint32_t kfree_by_owner(uint16_t owner_tid);
void     kheap_set_owner(void *ptr, uint16_t owner_tid);
void     kheap_stats(KHeapStats *out);
uint32_t kheap_owner_bytes(uint16_t owner_tid);

/* idt.c & isr.S (32-bit IDT, 32-vector CPU Exceptions & Panic BSOD) */
typedef struct __attribute__((packed)) ExcFrame_s {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t vector;
    uint32_t err_code;
    uint32_t eip, cs, eflags;
} ExcFrame;

typedef struct ExcContext_s {
    uint16_t tid;
    uint16_t pad;
    char     name[16];
    uint32_t can_recover;   /* 1 when running isolated TID >= 2 task */
    uint32_t jmp_eip;
    uint32_t jmp_esp;
    uint32_t jmp_ebp;
    uint32_t jmp_ebx;
    uint32_t jmp_esi;
    uint32_t jmp_edi;
    uint32_t jmp_eflags;
    uint32_t faulted;
    uint32_t fault_vec;
    uint32_t fault_err;
    uint32_t fault_eip;
    uint32_t fault_cr2;
} ExcContext;

typedef void (*exc_task_fn)(void *arg);

void        idt_init(void);
void        idt_set_gate(uint8_t vec, uint32_t handler_addr, uint16_t sel, uint8_t flags);
void        exc_set_context(uint16_t tid, const char *name);
const char *exc_vector_mnemonic(uint32_t vec);
const char *exc_vector_desc(uint32_t vec);
const char *exc_last_fault(uint8_t vt);
bool        exc_run_isolated(uint16_t tid, const char *name, exc_task_fn fn, void *arg);
void        idt_exception_handler(ExcFrame *frame);

/* Low-level recovery helpers in isr.S */
int         exc_try_enter(ExcContext *ctx) __attribute__((returns_twice));
void        exc_try_abort(ExcContext *ctx) __attribute__((noreturn));

/* Virtual Consoles / Multi-Monitor (VT1..VT4, Alt+F1..Alt+F4) in vga.c & kbd.c */
#define VC_COUNT            4U
#define VC_KEY_RING_SIZE    8U

/* Background maintenance / dir-check / cache worker thread (BG_CACHE) */
void     fs_bg_cache_start(void);
void     fs_bg_prefetch_dir(uint8_t dev_id, uint16_t dir_id);
void     fs_bg_request_flush(uint8_t dev_id);
int      fs_bg_write_file(const char *path, const uint8_t *buf, uint32_t bytes);
void     fs_bg_cache_stats(uint32_t *out_done, uint32_t *out_queued);
bool     fs_bg_cache_step_once(void);

typedef struct VConsole_s {
    uint16_t buf[80 * 25];
    int      row;
    int      col;
    bool     cursor_on;
    bool     con_black;
    char     cur_drive;
    uint16_t cur_dir_id;
    char     cur_dir_path[64];
    uint16_t key_ring[VC_KEY_RING_SIZE];
    uint8_t  key_head;
    uint8_t  key_tail;
} VConsole;

void      vga_vc_init(void);
void      vga_switch_vt(uint8_t vt);
uint8_t   vga_active_vt(void);
VConsole *vga_get_vc(uint8_t vt);
VConsole *vga_cur_vc(void);
void      vga_set_boot_direct(bool direct);
void      vga_vt_puts(uint8_t vt, const char *s);
void      kbd_poll_once(void);

/* sched.c (8259A PIC + PIT 100 Hz + Preemptive Scheduler & 3-Tier Privilege) */
#define MAX_TASKS           16U
#define TASK_STACK_BYTES    32768U
#define TASK_FREE           0U
#define TASK_READY          1U
#define TASK_RUNNING        2U
#define TASK_ZOMBIE         3U
#define TASK_WAIT           4U
#define PRIV_USER           0U
#define PRIV_SYSTEM         1U
#define PRIV_KERNEL         2U

#define OS_EXIT_NONE        0U
#define OS_EXIT_NORMAL      1U
#define OS_EXIT_KILLED      2U
#define OS_EXIT_FAULT       3U

typedef void (*task_entry_fn)(void *arg);

extern volatile uint32_t g_ticks;
extern volatile uint32_t g_preempt_lock;

void     pic_init_timer_100hz(void);
void     pic_restore_bios(void);
void     sched_init(void);
void     sched_start_multitasking(void);
bool     sched_is_active(void);
void     sched_set_os_exit_reason(uint8_t reason);
uint8_t  sched_get_os_exit_reason(void);
void     sched_lock(void);
void     sched_unlock(void);
#define SCHED_HZ              250U             /* 250 Hz PIT = 4 ms per tick */
#define SCHED_STRIDE_SCALE    1200U            /* Exact integer scale for 6:4:1 Stride weights */
#define SCHED_HANG_TICKS      (5U * SCHED_HZ)  /* 5.0 s at 250 Hz PIT without heartbeat */
#define SCHED_HANG_BUSY_TICKS (SCHED_HZ / 2U)  /* Min CPU ticks burned since last heartbeat */
void     sched_yield(void);
void     sched_sleep_ticks(uint32_t ticks);
void     sched_wake_tid(uint16_t tid);
void     sched_wake_vt(uint8_t vt);
void     sched_heartbeat(void);

/* Phase 10.4: PS/2 Mouse Driver (IRQ 12 / mouse.pak) */
void     mouse_init(void);
void     mouse_irq12_handler(void);
void     mouse_feed_byte(uint8_t b);
bool     mouse_is_present(void);
void     mouse_set_bounds(int16_t w, int16_t h);
void     mouse_poll(MouseState *out);
void     mouse_draw_cursor_gfx(int x, int y);
void     rtc_read(RtcTime *out);
#ifdef BF64_HOST_TEST
void     mouse_host_configure(bool present, bool has_wheel);
#endif
uint16_t sched_find_unresponsive_vt(uint8_t vt);
bool     sched_check_unresponsive(void);
uint16_t sched_current_tid(void);
uint8_t  sched_current_vt(void);
uint8_t  sched_current_priv(void);
void     sched_set_current_priv(uint8_t priv);
ExcContext *sched_current_exc_ctx(void);
int      sched_spawn(const char *name, task_entry_fn entry, void *arg,
                     uint8_t vt, uint8_t priority, uint8_t quantum, uint8_t priv);
void     sched_set_task_mem(uint16_t tid, uint32_t static_bytes, uint16_t alias_owner);
bool     sched_run_child(const char *name, task_entry_fn entry, void *arg,
                         uint32_t static_bytes, uint16_t alias_owner);
int      sched_kill(uint16_t tid);
bool     sched_tid_alive(uint16_t tid);
void     sched_wait(uint16_t child_tid);
void     sched_register_vt_launcher(task_entry_fn entry);
void     sched_set_daemon_managed(bool managed);
bool     sched_vt_has_term(uint8_t vt);
int      sched_spawn_vt_term(uint8_t vt);
bool     sched_ensure_vt_task(uint8_t vt);
void     sched_exit_current(void) __attribute__((noreturn));
void     sched_reap_zombies(void);
uint32_t sched_irq0_tick(uint32_t cur_esp);
uint32_t sched_yield_switch(uint32_t cur_esp);
void     cmd_tasks(void);
void     cmd_kill(const char *arg);
void     cmd_bg(const char *arg);

/* BF.SYS / BF64APP background & child task bridges */
bool     fs_bg_launch_bf(const char *arg);
uint16_t fs_get_bfc_dir_id(void);
void     fs_set_bfc_dir_id(uint16_t dir_id);
void     bf_exec_file_direct(const DriveInfo *di, const char *base,
                             const uint8_t *raw, uint32_t raw_sz);
bool     app_launch_bf64app(uint8_t dev_id);

#endif
