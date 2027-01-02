#ifndef BF64_PAK_ABI_H
#define BF64_PAK_ABI_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* =========================================================================
 * BF64 v2.0 Hybrid Static/Dynamic PAK & 32-bit App ABI
 *   - Shared by the BF64 kernel, dynamic .pak DLLs, and external BF64APP apps
 *   - Fixed registry address: 0x00000600 (initialized by kernel at boot)
 * ========================================================================= */

#define BF64_PAK_REG_ADDR   0x00000600U
#define BF64_PAK_REG_MAGIC  0x314B4150U /* "PAK1" */
#define BF64_PAK_ABI_VER    1U

#define PAK_FLAG_STATIC     0x00000001U /* Built into kernel, exported dynamically */
#define PAK_FLAG_DYNAMIC    0x00000002U /* Loaded at runtime from disk */

#define PAK_DYN_BASE        0x00058000U /* 64 KB dynamic .pak pool (0x58000..0x67FFF) */
#define PAK_DYN_MAX         0x00010000U
#define APP_LOAD_ADDR       0x00068000U /* 112 KB external 32-bit app area (0x68000..0x83FFF) */
#define APP_MAX_BYTES       0x0001C000U

#define BF64_APP_SIG        "bf64app1"

/* VGA color attributes (canonical BF64 XP-style TUI palette) */
#define SM_TEXT             0x17
#define SM_HDR              0x1F
#define SM_YEL              0x1E
#define SM_GRN              0x1A
#define SM_RED              0x1C
#define SM_BAR              0x70

/* Key codes returned by kbd.pak -> getkey() */
#define KEY_NONE            0x0000
#define KEY_BS              0x0008
#define KEY_TAB             0x0009
#define KEY_ENTER           0x000D
#define KEY_ESC             0x001B
#define KEY_F1              0x013B
#define KEY_F2              0x013C
#define KEY_F3              0x013D
#define KEY_F4              0x013E
#define KEY_F5              0x013F
#define KEY_F6              0x0140
#define KEY_HOME            0x0147
#define KEY_UP              0x0148
#define KEY_PGUP            0x0149
#define KEY_LEFT            0x014B
#define KEY_RIGHT           0x014D
#define KEY_END             0x014F
#define KEY_DOWN            0x0150
#define KEY_PGDN            0x0151
#define KEY_DEL             0x0153
#define KEY_CTRL_ALT_DEL    0x0199

/* --- On-Disk Dynamic .pak Binary Header (offset 0 of standalone .pak) --- */
typedef struct __attribute__((packed)) {
    uint32_t magic;         /* BF64_PAK_REG_MAGIC ("PAK1") */
    uint32_t abi_version;   /* 1 */
    char     name[16];      /* NUL-terminated pack name, e.g. "editstat.pak" */
    uint32_t load_addr;     /* Fixed target addr, or 0 for kalloc + R_386_32 relocatable */
    uint32_t image_size;    /* Image bytes (excluding reloc table) */
    uint32_t bss_size;      /* Extra zeroed tail bytes */
    uint32_t init_off;      /* Offset of: const void *pak_init(const BF64PakRegistry *reg) */
    uint32_t reloc_off;     /* Byte offset of R_386_32 offset table (0 = none) */
    uint32_t reloc_count;   /* Number of R_386_32 relocation entries (0 = fixed) */
} PakBinHeader;

/* --- On-Disk 32-bit External App Sector-0 Header ("bf64app1") --- */
typedef struct __attribute__((packed)) {
    uint8_t  jmp[3];        /* 0xEB, 0xFE, 0x90 (not a 16-bit boot sector) */
    char     sig[8];        /* "bf64app1" */
    uint32_t abi_version;   /* 1 */
    uint32_t load_addr;     /* Fixed APP_LOAD_ADDR, or 0 for kalloc + R_386_32 relocatable */
    uint32_t entry_off;     /* Offset of: int app_main(const BF64PakRegistry *reg, uint8_t dev_id) */
    uint32_t code_sectors;  /* 512B sectors of app binary + reloc table starting at LBA 1 */
    uint32_t bss_size;      /* Extra zeroed .bss bytes after binary */
    char     title[32];     /* Display title (NUL-terminated) */
    uint32_t extra_pak_lba; /* Optional bundled dynamic .pak start LBA (0 = none) */
    uint32_t extra_pak_secs;/* Sector count of bundled dynamic .pak */
    uint32_t image_size;    /* Exact image bytes before reloc table (0 = legacy code_sectors*512) */
    uint32_t reloc_off;     /* Byte offset of R_386_32 offset table from LBA 1 (0 = none) */
    uint32_t reloc_count;   /* Number of R_386_32 entries (0 = legacy fixed) */
} Bf64AppHeader;

/* --- Core Registry Table placed at fixed physical address 0x00000600 --- */
typedef struct BF64PakRegistry_s {
    uint32_t magic;         /* BF64_PAK_REG_MAGIC */
    uint32_t abi_version;   /* BF64_PAK_ABI_VER */
    uint32_t os_version;    /* 0x030000 (b3.0 Atlas) */
    uint32_t pak_count;
    const void *(*get)(const char *name);
    int         (*reg)(const char *name, const void *api, uint32_t abi_ver, uint32_t flags);
    const void *(*load_disk)(uint8_t dev_id, uint32_t lba, uint32_t max_secs);
    int         (*list)(uint32_t index, char name_out[16], uint32_t *flags_out, uint32_t *ver_out);
    int         (*unload)(const char *name);
    const void *(*load_sys_pak)(const char *pak_name);
    int         (*acquire)(const char *name);
    int         (*release)(const char *name);
} BF64PakRegistry;

/* --- Exported API Structs for Kernel Built-in Static Packs --- */

/* "tui.pak" */
typedef struct {
    uint32_t abi_version;
    void (*draw_base)(const char *win_title, const char *status);
    void (*draw_dialog)(const char *box_title);
    void (*clear_dialog)(void);
    void (*draw_status)(const char *status);
    void (*draw_2opt)(int sel, const char *opt0, const char *opt1);
    void (*draw_menu_row)(int row, bool selected, const char *text);
    void (*draw_bar_frame)(void);
    void (*update_bar)(uint32_t cur, uint32_t tot);
    bool (*confirm_window)(const char *win_title, const char *box_title,
                           const char *warn1, const char *warn2,
                           const char *ask, const char *status);
    void (*notice)(const char *msg, uint8_t msg_attr, const char *sub_msg, uint8_t sub_attr);
    bool (*wait_yn)(void);
} TuiPakApi;

/* "vga.pak" */
typedef struct {
    uint32_t abi_version;
    void (*cursor_enable)(bool on);
    void (*cursor_set)(int row, int col);
    void (*fill_rect)(int r0, int c0, int r1, int c1, char ch, uint8_t attr);
    void (*draw_box)(int r0, int c0, int r1, int c1, uint8_t border_attr, uint8_t fill_attr);
    void (*print_at)(int row, int col, const char *s, uint8_t attr);
    void (*print_center)(int row, const char *s, uint8_t attr);
    void (*shell_putchar)(char c);
    void (*shell_puts)(const char *s);
} VgaPakApi;

/* "vga256.pak" - Kernel-managed VGA Mode 13h (320x200x256) Graphics Pack */
#define VGA256_W     320
#define VGA256_H     200
#define VGA256_BYTES (VGA256_W * VGA256_H)

typedef struct {
    uint32_t abi_version;   /* 1 */
    bool     (*enter)(bool double_buf);
    void     (*leave)(void);
    bool     (*is_active)(void);
    void     (*set_double_buf)(bool on);
    void     (*clear)(uint8_t col);
    void     (*flip)(void);
    void     (*putpx)(int x, int y, uint8_t col);
    uint8_t  (*getpx)(int x, int y);
    void     (*line)(int x0, int y0, int x1, int y1, uint8_t col);
    void     (*box)(int x0, int y0, int x1, int y1, uint8_t col, bool filled);
    void     (*circle)(int cx, int cy, int r, uint8_t col);
    void     (*paint)(int sx, int sy, uint8_t fill_col, uint8_t border_col);
    void     (*draw_text)(int x, int y, const char *txt, uint8_t col);
    void     (*set_pal)(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8);
    void     (*reset_pal)(void);
    uint8_t  (*rgb_to_idx)(int r, int g, int b);
    uint8_t *(*backbuf)(void);
} Vga256PakApi;

/* "vga12.pak" (Kernel-owned VGA Mode 12h 640x480 16-color planar driver) */
#define VGA12_W      640
#define VGA12_H      480
#define VGA12_STRIDE 80
#define VGA12_PLANE  (VGA12_STRIDE * VGA12_H)

typedef struct {
    uint32_t abi_version;   /* 1 */
    bool     (*enter)(void);
    void     (*leave)(void);
    bool     (*is_active)(void);
    void     (*clear)(uint8_t col);
    void     (*flip)(void);
    void     (*putpx)(int x, int y, uint8_t col);
    void     (*hline)(int x, int y, int w, uint8_t col);
    void     (*fill_rect)(int x, int y, int w, int h, uint8_t col);
    const uint8_t *(*font_8x16)(void);
    uint8_t  (*getpx)(int x, int y);
    void     (*line)(int x0, int y0, int x1, int y1, uint8_t col);
    void     (*box)(int x0, int y0, int x1, int y1, uint8_t col, bool filled);
    void     (*circle)(int cx, int cy, int r, uint8_t col);
    void     (*paint)(int sx, int sy, uint8_t fill_col, uint8_t border_col);
    void     (*draw_text)(int x, int y, const char *txt, uint8_t col);
    void     (*set_pal)(uint8_t idx, uint8_t r8, uint8_t g8, uint8_t b8);
    void     (*blit_linear)(const uint8_t *src_640x480);
} Vga12PakApi;

/* "audio.pak" (Kernel Audio Driver: Intel ICH AC'97 PCI + Sound Blaster 16 ISA) */
#define AUDIO_DEV_NONE   0U
#define AUDIO_DEV_SB16   1U
#define AUDIO_DEV_AC97   2U

typedef struct {
    uint32_t    abi_version; /* 1 */
    uint8_t     (*device_type)(void);
    const char *(*device_name)(void);
    void        (*set_volume)(uint8_t vol_0_15);
    uint8_t     (*get_volume)(void);
    bool        (*play_pcm)(const uint8_t *pcm8, uint32_t len, uint32_t rate_hz);
    bool        (*tone)(uint32_t freq_hz, uint32_t ms);
    void        (*stop)(void);
    bool        (*is_playing)(void);
} AudioPakApi;

/* "kbd.pak" */
typedef struct {
    uint32_t abi_version;
    uint16_t (*getkey)(void);
    bool     (*check_esc)(void);
    void     (*flush)(void);
    bool     (*try_getkey)(uint16_t *out_key);
} KbdPakApi;

/* "mouse.pak" (Phase 10.4: PS/2 Mouse + IntelliMouse Wheel Driver, IRQ 12) */
#define MOUSE_BTN_LEFT   0x01U
#define MOUSE_BTN_RIGHT  0x02U
#define MOUSE_BTN_MID    0x04U

typedef struct {
    int16_t  x;        /* Current clamped X coordinate [0 .. bound_w - 1] */
    int16_t  y;        /* Current clamped Y coordinate [0 .. bound_h - 1] */
    int16_t  dx;       /* Accumulated delta X since last poll */
    int16_t  dy;       /* Accumulated delta Y since last poll */
    int8_t   dz;       /* Accumulated scroll wheel delta (+up / -down) */
    uint8_t  buttons;  /* Live button bitmask (MOUSE_BTN_*) */
    uint8_t  pressed;  /* Edge-triggered press bits since last poll */
    uint8_t  present;  /* 1 if PS/2 mouse detected, 0 otherwise */
} MouseState;

typedef struct {
    uint32_t abi_version;   /* 1 */
    bool     (*is_present)(void);
    void     (*set_bounds)(int16_t w, int16_t h);
    void     (*poll)(MouseState *out);
    void     (*draw_cursor_gfx)(int x, int y);
} MousePakApi;

/* "memstr.pak" */
typedef struct {
    uint32_t abi_version;
    void  *(*memset)(void *dst, int val, size_t n);
    void  *(*memcpy)(void *dst, const void *src, size_t n);
    int    (*memcmp)(const void *a, const void *b, size_t n);
    size_t (*strlen)(const char *s);
    char   (*toupper)(char c);
    int    (*strcasecmp)(const char *a, const char *b);
    void   (*u32_to_str)(uint32_t v, char *buf);
    const char *(*skip_spaces)(const char *s);
    void   (*sb_char)(char *dst, int *pos, int max_len, char ch);
    void   (*sb_append)(char *dst, int *pos, int max_len, const char *src);
    void   (*sb_u32)(char *dst, int *pos, int max_len, uint32_t v);
} MemStrPakApi;

/* "fs.pak" */
typedef struct {
    uint32_t abi_version;
    bool (*letter_to_dev_id)(char ltr, uint8_t *out_dev);
    char (*dev_id_to_letter)(uint8_t dev_id);
    bool (*blk_read)(uint8_t dev_id, uint32_t lba, uint8_t cnt, void *buf);
    bool (*read_raw_sector)(uint8_t dev_id, uint32_t lba, void *buf);
} FsPakApi;

/* "timing.pak" */
typedef struct {
    uint32_t abi_version;
    void     (*delay_ms)(uint32_t ms);
    uint32_t (*get_ticks)(void);
    uint32_t (*tick_hz)(void);
} TimingPakApi;

/* "endian.pak" */
typedef struct {
    uint32_t abi_version;
    uint16_t (*rd16)(const uint8_t *p);
    uint32_t (*rd32)(const uint8_t *p);
    void     (*wr16)(uint8_t *p, uint16_t v);
    void     (*wr32)(uint8_t *p, uint32_t v);
} EndianPakApi;

/* "bfutil.pak" */
typedef struct {
    uint32_t abi_version;
    bool (*is_bf_op)(char c);
    bool (*has_bf_op)(const char *s);
    bool (*read_input_char)(uint8_t *out_ch);
    void (*exec_bf)(const char *src);
} BfUtilPakApi;

/* "kheap.pak" (1 MB+ Extended RAM Dynamic Allocator) */
typedef struct {
    uint32_t base_addr;
    uint32_t total_bytes;
    uint32_t used_bytes;
    uint32_t free_bytes;
    uint32_t largest_free;
    uint32_t used_blocks;
    uint32_t free_blocks;
    uint8_t  is_extended;   /* 1 if heap lives at >= 0x00100000, 0 if low-RAM fallback */
    uint8_t  pad[3];
} KHeapStats;

typedef struct {
    uint32_t abi_version;
    void    *(*alloc)(uint32_t size, uint16_t owner_tid);
    void    *(*zalloc)(uint32_t size, uint16_t owner_tid);
    void     (*free)(void *ptr);
    uint32_t (*free_by_owner)(uint16_t owner_tid);
    void     (*stats)(KHeapStats *out);
    uint32_t (*owner_bytes)(uint16_t owner_tid);
    void    *(*realloc)(void *ptr, uint32_t new_size, uint16_t owner_tid);
} KHeapPakApi;

/* Convenience lookup helpers for external 32-bit apps */
static inline const BF64PakRegistry *bf64_pak_registry(void) {
    volatile uintptr_t addr = BF64_PAK_REG_ADDR;
    const BF64PakRegistry *r = (const BF64PakRegistry *)addr;
    return (r->magic == BF64_PAK_REG_MAGIC) ? r : (const BF64PakRegistry *)0;
}

static inline const void *bf64_pak_get(const char *name) {
    const BF64PakRegistry *r = bf64_pak_registry();
    return r ? r->get(name) : (const void *)0;
}

#endif
