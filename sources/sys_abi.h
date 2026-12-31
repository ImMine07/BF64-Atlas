#ifndef BF64_SYS_ABI_H
#define BF64_SYS_ABI_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "pak/pak_abi.h"

/* =========================================================================
 * BF64 b3.0 'Atlas' - SYS1 System Module & ATLS Floppy Payload ABI
 *   - Shared between Kernel (KERNEL.SYS), OS (OS.SYS/SETUP.SYS), and BF (BF.SYS)
 * ========================================================================= */

#define SYS1_MAGIC          0x31535953U /* "SYS1" */
#define SYS1_ABI_VER        2U

#define ATLS_MAGIC          0x534C5441U /* "ATLS" */
#define ATLS_DIR_LBA        129U        /* Setup floppy payload directory sector */
#define ATLS_MAX_FILES      17U

/* Fixed virtual/physical load slots for Atlas layers */
#define OS_SYS_LOAD_ADDR    0x0003C000U /* 16 KB: OS.SYS background daemon (0x3C000..0x3FFFF) */
#define OS_SYS_MAX_BYTES    0x00004000U
#define SETUP_SYS_MAX_BYTES 0x00010000U /* 64 KB: SETUP.SYS on floppy boot (0x3C000..0x4BFFF) */
#define TERM_SYS_LOAD_ADDR  0x00040000U /* 48 KB: TERMINAL.SYS per-VT shell (0x40000..0x4BFFF) */
#define TERM_SYS_MAX_BYTES  0x0000C000U
#define BF_SYS_LOAD_ADDR    0x0004C000U /* 48 KB: BF.SYS code + IR (0x4C000..0x57FFF) */
#define BF_SYS_MAX_BYTES    0x0000C000U
#define EDIT_SYS_LOAD_ADDR  0x00068000U /* 112 KB: EDIT.SYS built-in text editor (0x68000..0x83FFF) */
#define EDIT_SYS_MAX_BYTES  0x0001C000U

/* Low-RAM fallback scratch addresses when extended heap is unavailable */
#define BF_WORK_PROG_ADDR   0x00068000U /* 16 KB program RAM */
#define BF_WORK_EXEC_ADDR   0x0006C000U /* 32 KB exec + raw file buffer */
#define BF_WORK_TAPE_ADDR   0x00074000U /* 32 KB circular tape */

/* On-disk SYS1 binary header (48 bytes at offset 0 of .SYS modules) */
typedef struct __attribute__((packed)) {
    uint32_t magic;         /* SYS1_MAGIC ("SYS1") */
    uint32_t abi_version;   /* SYS1_ABI_VER */
    char     name[16];      /* e.g. "BF.SYS", "OS.SYS", "EDIT.SYS" */
    uint32_t load_addr;     /* Fixed link address, or 0 for R_386_32 relocatable */
    uint32_t image_size;    /* Binary image size in bytes (excluding reloc table) */
    uint32_t bss_size;      /* Extra zeroed .bss bytes */
    uint32_t entry_off;     /* Offset of entry function from load_addr */
    uint32_t reloc_off;     /* Byte offset of uint32_t R_386_32 offset table (0 = none) */
    uint32_t reloc_count;   /* Number of R_386_32 relocation entries (0 = fixed) */
} SysBinHeader;

#define ATLS_DIR_ROOT        0U
#define ATLS_DIR_SYSTEM      1U
#define ATLS_DIR_TOOL        2U
#define ATLS_DIR_SYSTEM_PAK  3U
#define ATLS_DIR_HTML        4U
#define ATLS_DIR_SYSTEM_HELP 5U

/* Setup floppy payload directory ("ATLS") */
typedef struct __attribute__((packed)) {
    char     base[12];      /* e.g. "BF", "OS", "SETUP", "EDIT", "GUIDE", "ATLAS" */
    char     ext[4];        /* e.g. "SYS", "PAK", "HTM", "HLP" */
    uint32_t lba;           /* Start LBA on setup floppy */
    uint32_t size_bytes;    /* Exact byte size */
    uint8_t  install_hdd;   /* 1 = copy to C: BFFS during Setup */
    uint8_t  target_dir;    /* ATLS_DIR_ROOT..ATLS_DIR_SYSTEM_HELP */
    uint8_t  pad[2];
} AtlasPayloadEnt;

typedef struct __attribute__((packed)) {
    uint32_t        magic;  /* ATLS_MAGIC ("ATLS") */
    uint32_t        version;/* 1 */
    uint32_t        count;  /* Number of valid entries */
    uint32_t        pad;
    AtlasPayloadEnt entries[ATLS_MAX_FILES];
} AtlasFloppyDir;

/* Phase 10.2: BF64 Help Package (.HLP, magic "BHP1") */
#define BHP1_MAGIC          0x31504842U /* "BHP1" */
#define BHP1_VERSION        1U
#define BHP1_MAX_TOPICS     64U

typedef struct __attribute__((packed)) {
    uint32_t magic;         /* BHP1_MAGIC ("BHP1") */
    uint16_t version;       /* BHP1_VERSION (1) */
    uint16_t count;         /* Number of topics in TOC / Index */
    uint32_t index_off;     /* Byte offset of HelpPkgEnt[count] */
    uint32_t total_size;    /* Total package size in bytes */
    char     pkg_title[32]; /* e.g. "BF64 Atlas b3.0 Help" */
} HelpPkgHeader;

typedef struct __attribute__((packed)) {
    char     topic[16];     /* Uppercase topic key, e.g. "INDEX", "BASIC" */
    char     title[24];     /* TOC display title, e.g. "BASIC Interpreter" */
    uint32_t data_off;      /* Byte offset of UTF-8 HTML payload */
    uint32_t data_len;      /* Byte length of UTF-8 HTML payload */
} HelpPkgEnt;

/* Forward declarations for Kernel <-> OS/Setup/BF/EDIT bridges */
struct DriveInfo_s;
typedef struct BfcHeader_s BfcHeader;
typedef struct BootInfo_s BootInfo;
typedef struct Bf64VerStamp_s Bf64VerStamp;

typedef struct {
    uint32_t abi_version;
    const BF64PakRegistry *pak_reg;
    uint8_t *vm_opt_mode;
    char    *cur_drive;
    void (*shell_put_u32)(uint32_t v);
    void (*shell_backspace)(void);
    void (*init_shell)(void);
    bool (*bfc_load)(const struct DriveInfo_s *di, const char *bfc_base,
                     BfcHeader *out_hdr, void *ir_buf, uint32_t max_ir_bytes);
    bool (*bfc_save)(const struct DriveInfo_s *di, const char *bfc_base,
                     const BfcHeader *hdr, const void *ir_buf, uint32_t ir_bytes);
    bool (*save_prog_arg)(const char *arg, const uint8_t *buf, uint16_t bytes);
    bool (*load_prog_arg)(const char *arg, uint8_t *buf, uint32_t max_bytes);
    void (*run_file_arg)(const char *arg);
    void (*save_os_cfg)(void);
    uint16_t (*cur_tid)(void);
    uint8_t  (*cur_vt)(void);
    char     (*get_cur_drive)(void);
    int (*read_file)(const char *path, uint8_t *buf, uint32_t max_bytes, uint32_t *out_bytes);
    int (*write_file)(const char *path, const uint8_t *buf, uint32_t bytes);
} BfHostApi;

typedef struct {
    uint32_t abi_version;
    void (*exec_src)(const char *src);
    void (*exec_file)(const struct DriveInfo_s *di, const char *base,
                      const uint8_t *raw, uint32_t raw_sz);
    void (*run_shell)(void);
} BfSysApi;

typedef const BfSysApi *(*bf_sys_init_fn)(const BfHostApi *host);

/* EDIT.SYS <-> Kernel/OS bridge (returns Bf64Status: 0=OK, 1=NotFound, 2=Access, 3=RO, 4=IO, 5=InUse, 6=HW-RO) */
typedef struct {
    uint32_t abi_version;
    const BF64PakRegistry *pak_reg;
    char    *cur_drive;
    int (*read_file)(const char *path, uint8_t *buf, uint32_t max_bytes, uint32_t *out_bytes);
    int (*write_file)(const char *path, const uint8_t *buf, uint32_t bytes);
    uint16_t owner_tid;
} EditHostApi;

typedef int (*edit_sys_main_fn)(const EditHostApi *host, const char *initial_path);

/* SETUP.SYS <-> Kernel bridge (loaded from floppy ATLS @ 0x0003C000) */
typedef struct {
    uint32_t abi_version;
    const BF64PakRegistry *pak_reg;
    const BootInfo        *boot_info;
    const Bf64VerStamp    *ver_stamp;
    void (*ata_rescan)(void);
    bool (*ata_identify)(uint8_t dev, uint32_t *out_secs);
    int  (*fs_detect_existing_c)(uint32_t *p1_lba, uint32_t *p1_cnt, uint32_t *p2_lba, uint8_t *out_fs_type);
    bool (*fs_detect_installed_ver)(int exist, uint32_t p1_lba, Bf64VerStamp *out_ver);
    int  (*bf64_ver_cmp)(const Bf64VerStamp *a, const Bf64VerStamp *b);
    bool (*fs_install_hdd)(bool full_mode, bool upgrade_only, bool migrate_to_bffs,
                           void (*phase_cb)(const char *msg),
                           void (*progress_cb)(uint32_t cur, uint32_t tot));
    bool (*fs_uninstall_hdd)(void (*phase_cb)(const char *msg));
    void (*sys_reboot)(void);
    void (*tui_draw_menu_row)(int row, bool selected, const char *label);
    void (*tui_set_bar_label)(const char *label);
    void (*fs_last_repair_stats)(uint32_t *checked, uint32_t *repaired, uint32_t *skipped);
    void (*fs_set_install_is_repair)(bool is_repair);
    bool (*fs_stage_update_from_floppy)(uint8_t dev_id, void (*phase_cb)(const char *msg),
                                        void (*progress_cb)(uint32_t cur, uint32_t tot));
} SetupHostApi;

typedef void (*setup_sys_main_fn)(const SetupHostApi *host);

/* Phase 8: FM.SYS directory entry & TASK.SYS task snapshot */
typedef struct {
    char     base[25];
    char     ext[9];
    uint32_t size;
    uint16_t dir_id;
    uint8_t  attr;
    uint8_t  is_dir;
} FmDirEntry;

typedef struct {
    uint16_t tid;
    uint8_t  state;
    uint8_t  priv;
    uint8_t  vt;
    uint8_t  priority;
    uint16_t pad;
    uint32_t mem_bytes;
    uint32_t ticks_used;
    char     name[16];
} TaskSnap;

/* OS.SYS service table injected into TERMINAL.SYS (Phase 3.1 OS-mediated tools, PAKs & power) */
typedef struct {
    void (*launch_help)(void);
    void (*launch_settings)(void);
    void (*launch_format)(char preselect_ltr);
    void (*launch_defrag)(char preselect_ltr);
    void (*launch_convert)(char preselect_ltr);
    void (*launch_exec)(char preselect_ltr);
    void (*exec_bf_shell)(void);
    void (*exec_bf_run)(const char *arg);
    void (*exec_edit)(const char *initial_path);
    void (*exec_run_file)(const char *arg);
    bool (*exec_direct)(const char *line);
    void (*exec_bg)(const char *arg);
    void (*cmd_paks)(const char *arg);
    const void *(*get_pak)(const char *name);
    uint8_t (*vol_get_ro)(uint8_t dev_id);
    int  (*vol_set_ro)(uint8_t dev_id, bool ro, bool temp_only);
    const char *(*path_get)(void);
    bool (*path_set)(const char *new_path);
    void (*path_reset)(void);
    void (*cmd_app)(const char *arg);
    void (*cmd_install)(const char *arg);
    void (*cmd_uninstall)(const char *arg);
    void (*reboot)(void);
    void (*shutdown)(void);
} OsServiceApi;

/* OS.SYS / TERMINAL.SYS <-> Kernel bridge */
struct RtcTime_s;
typedef struct {
    uint32_t abi_version;
    const BF64PakRegistry *pak_reg;
    const BootInfo        *boot_info;
    uint8_t *vm_opt_mode;
    uint8_t *shell_mode;
    char    *cur_drive;
    char    *cur_dir_path;
    void (*vga_init_shell)(void);
    void (*vga_print_shell_banner)(void);
    void (*vga_shell_reset_attr)(void);
    void (*vga_shell_put_u32)(uint32_t v);
    void (*vga_shell_backspace)(void);
    void (*ata_rescan)(void);
    bool (*fs_letter_to_dev_id)(char ltr, uint8_t *out_dev);
    bool (*fs_probe_drive)(uint8_t dev_id, struct DriveInfo_s *out);
    void (*fs_save_os_cfg)(void);
    bool (*fs_format_drive)(uint8_t dev_id, uint32_t base_lba, uint32_t total_secs, bool full_mode,
                            uint16_t *slots_out,
                            void (*phase_cb)(const char *msg),
                            void (*progress_cb)(uint32_t cur, uint32_t tot));
    bool (*fs_defrag_drive)(uint8_t dev_id, uint32_t base_lba, uint16_t *moved_out, uint16_t *cleaned_out,
                            void (*progress_cb)(uint32_t cur, uint32_t tot));
    bool (*fs_migrate_bf64fs_to_bffs)(uint8_t dev_id, bool unify_sys_hdd, uint16_t *migrated_out,
                                      void (*phase_cb)(const char *msg),
                                      void (*progress_cb)(uint32_t cur, uint32_t tot));
    bool (*fs_read_raw_sector)(uint8_t dev_id, uint32_t lba, void *buf);
    bool (*fs_blk_read)(uint8_t dev_id, uint32_t lba, uint8_t cnt, void *buf);
    void (*cmd_dir_all)(void);
    void (*cmd_dir_path)(const char *arg);
    void (*cmd_cd_path)(const char *arg);
    void (*cmd_mkdir)(const char *arg);
    void (*cmd_rmdir)(const char *arg);
    void (*cmd_del_file)(const char *arg);
    void (*cmd_rename_file)(const char *arg);
    void (*cmd_run_file)(const char *arg);
    void (*cmd_bf_run_file)(const char *arg);
    bool (*fs_try_exec_direct)(const char *line);
    void (*cmd_paks)(const char *arg);
    void (*bf_launch_shell)(void);
    void (*edit_launch)(const char *initial_path);
    bool (*app_launch_bf64app)(uint8_t dev_id);
    void (*sys_reboot)(void);
    void (*sys_shutdown)(void);
    void (*sys_chainload_rm16)(uint8_t bios_dl);
    void (*k_delay_ms)(uint32_t ms);
    uint8_t (*pak_drive_slot_to_dev_id)(int slot);
    void (*pak_format_drive_summary)(const struct DriveInfo_s *di, char *out, int max_len);
    void (*tui_set_bar_label)(const char *label);
    void (*kheap_stats)(KHeapStats *out);
    /* Multitasking, Privilege & Multi-Monitor VT hooks */
    uint8_t  (*cur_vt)(void);
    char     (*get_cur_drive)(void);
    const char *(*get_cur_dir_path)(void);
    uint8_t  (*cur_priv)(void);
    void     (*set_priv)(uint8_t priv);
    uint32_t (*get_ticks)(void);
    void     (*cmd_tasks)(void);
    void     (*cmd_kill)(const char *arg);
    void     (*cmd_bg)(const char *arg);
    bool     (*run_child_task)(const char *name, void (*fn)(void *), void *arg);
    uint8_t  (*fs_vol_get_ro)(uint8_t dev_id);
    int      (*fs_vol_set_ro)(uint8_t dev_id, bool ro, bool temp_only);
    /* Phase 3 / 3.1 OS.SYS daemon <-> TERMINAL.SYS ownership & session hooks */
    uint8_t  (*active_vt)(void);
    void     (*vga_vt_puts)(uint8_t vt, const char *s);
    bool     (*vt_has_term)(uint8_t vt);
    int      (*spawn_vt_term)(uint8_t vt);
    void     (*sched_yield)(void);
    bool     (*fs_load_sys_module)(const char *dir_name, const char *base, const char *ext,
                                   uint32_t expected_addr, uint32_t max_bytes, void **out_entry);
    void     (*register_vt_launcher)(void (*entry)(void *));
    bool     (*tid_alive)(uint16_t tid);
    const OsServiceApi **os_svc_slot;
    /* Phase 5: PATH & OS.SYS lifecycle hooks */
    const char *(*fs_path_get)(void);
    bool     (*fs_path_set)(const char *new_path);
    void     (*fs_path_reset)(void);
    void     (*set_os_exit_reason)(uint8_t reason);
    void     (*fs_set_shutdown_state)(uint8_t state);
    /* Phase 6: APPS.DB / INSTALL / UNINSTALL / APP hooks */
    void     (*cmd_app)(const char *arg);
    void     (*cmd_install)(const char *arg);
    void     (*cmd_uninstall)(const char *arg);
    /* Phase 8: FM.SYS & TASK.SYS hooks */
    bool     (*fs_list_dir)(char drv_ltr, uint16_t dir_id, FmDirEntry *out, uint32_t max_entries,
                            uint32_t *out_count, uint16_t *out_parent_id);
    int      (*fs_copy_file)(const char *src_path, const char *dst_path);
    int      (*fs_move_file)(const char *src_path, const char *dst_path);
    uint32_t (*fs_apps_list_entries)(void *out_entries, uint32_t max_entries);
    bool     (*fs_apps_find_by_ext)(const char *ext, char out_app_name[20]);
    uint32_t (*sched_snapshot)(TaskSnap *out, uint32_t max_tasks, uint32_t *out_total_ticks);
    int      (*sched_kill_tid)(uint16_t tid);
    bool     (*kbd_try_getkey)(uint16_t *out_key);
    /* Phase 9.2: BASIC.SYS mode flag (0=Classic, 1=Optimize+.BSC), raw file I/O & BIOS VGA mode */
    uint8_t *basic_opt_mode;
    int      (*fs_read_raw_file)(const char *path, uint8_t *buf, uint32_t max_bytes, uint32_t *out_bytes);
    int      (*fs_write_raw_file)(const char *path, const uint8_t *buf, uint32_t bytes);
    void     (*vga_set_bios_mode)(uint8_t mode);
    uint16_t (*sched_current_tid)(void);
    bool     (*sched_check_unresponsive)(void);
    /* Background child-thread (BG_CACHE) async dir prefetch, flush & cache write APIs */
    void     (*fs_bg_prefetch_dir)(uint8_t dev_id, uint16_t dir_id);
    void     (*fs_bg_request_flush)(uint8_t dev_id);
    int      (*fs_bg_write_file)(const char *path, const uint8_t *buf, uint32_t bytes);
    void     (*fs_bg_cache_stats)(uint32_t *out_done, uint32_t *out_queued);
    void     (*sched_sleep_ticks)(uint32_t ticks);
    uint8_t *vga12_full_copy;
    void     (*rtc_read)(struct RtcTime_s *out);
    void     (*cmd_ramdisk)(const char *arg);
    uint8_t *shell_attr;
    void     (*fs_set_setup_stage)(uint8_t stage);
    bool     (*fs_probe_setup_floppy)(uint8_t dev_id, Bf64VerStamp *out_ver);
    bool     (*fs_detect_installed_ver)(int exist_type, uint32_t p1_lba, Bf64VerStamp *out_ver);
    bool     (*fs_pkg_load_from_c)(uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count);
    bool     (*fs_pkg_load_from_floppy)(uint8_t dev_id, uint8_t **out_buf, uint32_t *out_size, uint16_t *out_count);
    bool     (*fs_pkg_extract_entry)(const uint8_t *pkg, uint32_t pkg_size, uint16_t idx,
                                     bool repair_only, char out_name[32], bool *out_skipped);
    bool     (*fs_maint_update_kernel_from_floppy)(uint8_t dev_id, bool repair_only, bool *out_skipped);
    bool     (*fs_delete_system_file)(const char *base, const char *ext);
    bool     (*launch_setup2_maint)(uint8_t dev_id);
    bool     (*fs_stage_update_from_floppy)(uint8_t dev_id, void (*phase_cb)(const char *msg),
                                            void (*progress_cb)(uint32_t cur, uint32_t tot));
    bool     (*fs_uninstall_hdd)(void (*phase_cb)(const char *msg));
} OsHostApi;

typedef struct RtcTime_s {
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  min;
    uint8_t  sec;
    uint8_t  pad;
} RtcTime;

typedef void (*os_sys_main_fn)(const OsHostApi *host);
typedef int  (*tool_sys_main_fn)(const OsHostApi *host, const char *args);

#endif
