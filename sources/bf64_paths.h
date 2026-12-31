#ifndef BF64_PATHS_H
#define BF64_PATHS_H

/* =========================================================================
 * BF64 Atlas b3.0 - Single Source of Truth for System Paths, Core Names,
 *                   Default Search PATH, Status & Disk Install Enums
 * ========================================================================= */

/* Standard BFFS system directories on C:\ */
#define BFFS_DIR_SYSTEM         "SYSTEM"
#define BFFS_DIR_PAK            "PAK"
#define BFFS_DIR_TOOL           "TOOL"
#define BFFS_DIR_APPS           "APPS"

/* Core system binary names */
#define BFFS_SYS_BASE           "KERNEL"
#define BFFS_SYS_EXT            "SYS"
#define BFFS_SYS_FILENAME       "KERNEL.SYS"

/* Legacy v2.x / early b3.0 kernel name (recognized & cleaned up on upgrade) */
#define BFFS_LEGACY_SYS_BASE    "BF64"
#define BFFS_LEGACY_SYS_FILENAME "BF64.SYS"

#define BF64_OS_FILENAME        "OS.SYS"
#define BF64_TERM_FILENAME      "TERMINAL.SYS"
#define BF64_SETUP_FILENAME     "SETUP.SYS"
#define BF64_APPS_DB_FILENAME   "APPS.DB"

/* Default executable search path (Phase 5 OSCFG persistent PATH) */
#define BF64_DEFAULT_PATH       "C:\\TOOL;C:\\SYSTEM"
#define BF64_PATH_MAX_LEN       128U

/* Unified file/module/operation status codes (compatible with EditHostApi 0..4) */
typedef enum {
    BF64_OK            = 0,
    BF64_ERR_NOT_FOUND = 1,
    BF64_ERR_ACCESS    = 2,
    BF64_ERR_RO        = 3,
    BF64_ERR_IO        = 4,
    BF64_ERR_IN_USE    = 5,
    BF64_ERR_HW_RO     = 6,
    BF64_ERR_NO_MEM    = 7,
    BF64_ERR_INVALID   = 8
} Bf64Status;

/* Existing C: installation states returned by fs_detect_existing_c() */
typedef enum {
    DISK_INST_NONE          = 0, /* Empty or non-BF64 disk */
    DISK_INST_LEGACY_SMALL  = 1, /* Legacy BF64FS with P1 < 64 KB (upgrade unavailable) */
    DISK_INST_LEGACY_BF64FS = 2, /* Legacy 2-partition BF64FS (upgrade + BFFS migration OK) */
    DISK_INST_UNIFIED_BFFS  = 3  /* Pure Unified BFFS (single 0xBF partition, SB @ LBA 1) */
} DiskInstallState;

#endif
