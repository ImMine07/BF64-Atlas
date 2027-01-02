#ifndef BF64_BAS_INTERNAL_H
#define BF64_BAS_INTERNAL_H

/* =========================================================================
 * BF64 Atlas b3.0 - BASIC.SYS v2: QBasic 1.1 Bytecode VM + C64/QB64 Compat
 *   Modular architecture under sources/basic/:
 *     - bas_internal.h : Bytecode ISA, .BSC v4 cache format, VM & IDE types
 *     - bas_lex.c      : Math helpers, dynamic file reader, QBasic 1.1 lexer
 *     - bas_comp.c     : Single-pass bytecode compiler + .BSC v4 serializer
 *     - bas_io.c       : Dynamic 64KB+ vmem, DOS VRAM (&HA000/&HB800),
 *                        C64 MMIO compat, File I/O, PRINT USING
 *     - bas_gfx.c      : Kernel vga256.pak graphics + PC speaker/MML PLAY
 *     - bas_vm.c       : Stack-based bytecode VM (kheap-allocated, 0-leak)
 *     - bas_ide.c      : Full-screen TUI IDE + CLI entry point (sys_init)
 * ========================================================================= */

#define BAS_BSC_MAGIC       0x36435342U /* "BSC6" (compiled bytecode cache) */
#define BAS_BSC_VERSION     6U
#define BAS_VMEM_SIZE       65536U      /* 64 KB default virtual RAM (auto-grows on kheap) */
#define BAS_MAX_NEST        48U
#define BAS_MAX_PARAMS      16U
#define BAS_MAX_STR_LEN     256U
#define BAS_MAX_FILES       16U
#define BAS_STACK_MAX       128U
#define BAS_EDIT_COLS       78
#define BAS_EDIT_MAX_LINE   512
#define BAS_VIEW_TOP        2
#define BAS_VIEW_ROWS       20

/* Host & PAK APIs (initialized in sys_init) */
static const OsHostApi    *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const Vga256PakApi *s_gfx;
static const Vga12PakApi  *s_v12;
static const AudioPakApi  *s_audio;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;
static uint16_t            s_owner_tid;

/* =========================================================================
 * Bytecode ISA (Stack-Based VM)
 * ========================================================================= */

typedef enum {
    OP_NOP = 0,
    OP_LINE,            /* u32 src_line, i32 line_num, u32 next_stmt_pc */
    OP_HALT,

    /* Constants & stack */
    OP_PUSH_NUM,        /* u16 num_pool_idx */
    OP_PUSH_INT,        /* i32 imm */
    OP_PUSH_STR,        /* u32 str_off */
    OP_POP,
    OP_DUP,

    /* Arithmetic, comparison, bitwise/logical */
    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_IDIV,
    OP_MOD,
    OP_POW,
    OP_NEG,
    OP_EQ,
    OP_NE,
    OP_LT,
    OP_LE,
    OP_GT,
    OP_GE,
    OP_NOT,
    OP_AND,
    OP_OR,
    OP_XOR,
    OP_EQV,
    OP_IMP,

    /* Variables, arrays, structs, scoping */
    OP_LOAD_VAR,        /* u32 name_off, u8 is_str */
    OP_STORE_VAR,       /* u32 name_off, u8 is_str */
    OP_LOAD_ARR,        /* u32 name_off, u8 is_str, u8 ndims */
    OP_STORE_ARR,       /* u32 name_off, u8 is_str, u8 ndims */
    OP_DIM,             /* u32 name_off, u8 flags (b0=str,b1=redim,b2=preserve,b3=has_type,b4=shared,b5..6=ndims,b7=has_bounds), [u32 type_off] */
    OP_TYPE_DEF,        /* u32 type_off, u8 fcnt, then fcnt*(u32 fname_off, u8 is_str) */
    OP_DEF_STR,         /* u8 c1, u8 c2, u8 is_str_flag */
    OP_OPTION_BASE,     /* u8 base (0 or 1) */
    OP_SHARED,          /* u32 name_off, u8 is_str */
    OP_STATIC,          /* u32 name_off, u8 is_str */
    OP_ERASE,           /* u32 name_off */
    OP_CLEAR,
    OP_MID_ASSIGN,      /* u32 name_off, u8 ndims, u8 has_len (stack: [indices...], start, [len], repl$) */

    /* Control flow */
    OP_JMP,             /* u32 target_pc */
    OP_JZ,              /* u32 target_pc */
    OP_JNZ,             /* u32 target_pc */
    OP_GOSUB,           /* u32 target_pc */
    OP_RETURN,
    OP_RETURN_TARGET,   /* u32 target_pc */
    OP_ON_BRANCH,       /* u8 is_gosub, u8 cnt, u32 targets[cnt] */

    /* FOR / NEXT */
    OP_FOR_INIT,        /* u32 var_off, u32 body_pc, u32 end_pc (stack: start, end, step) */
    OP_FOR_NEXT,        /* u32 var_off (0xFFFFFFFF = anonymous NEXT) */
    OP_EXIT_FOR,

    /* SELECT CASE */
    OP_SELECT_PUSH,
    OP_SELECT_POP,
    OP_CASE_EQ,         /* u32 match_pc (stack: val) */
    OP_CASE_RANGE,      /* u32 match_pc (stack: lo, hi) */
    OP_CASE_IS,         /* u8 cmp_op (0=EQ,1=NE,2=LT,3=LE,4=GT,5=GE), u32 match_pc (stack: val) */

    /* Procedures (SUB / FUNCTION / DEF FN) */
    OP_CALL_PROC,       /* u16 proc_idx, u8 argc, u8 flags(b0=is_func), argc*(u8 byref_kind, u32 var_off) */
    OP_PROC_RET,        /* u8 is_func */

    /* Error handling */
    OP_ON_ERROR,        /* i32 target_pc (-1 = disable) */
    OP_RESUME,          /* u8 mode (0=same,1=next,2=target), u32 target_pc */
    OP_ERROR_RAISE,     /* stack: err_code */

    /* Built-in functions & statements (O(1) switch dispatch) */
    OP_BUILTIN,         /* u8 fn_id (BasBuiltinId), u8 argc */
    OP_CMD              /* u8 cmd_id (BasCmdId), u8 sub_arg */
} BasOp;

typedef enum {
    BI_ERR = 0, BI_ERL, BI_INKEY, BI_KEYHIT, BI_WIDTH, BI_HEIGHT, BI_PI,
    BI_TIMER, BI_TI, BI_TI_STR, BI_RND,
    BI_SIN, BI_COS, BI_TAN, BI_ATN, BI_ATAN2, BI_HYPOT,
    BI_SQR, BI_LOG, BI_EXP, BI_ABS, BI_SGN, BI_INT, BI_FIX,
    BI_CINT, BI_CLNG, BI_CSNG, BI_CDBL, BI_ROUND, BI_CEIL, BI_D2R, BI_R2D,
    BI_PEEK, BI_LEN, BI_ASC, BI_VAL, BI_CHR, BI_STR, BI_SPC, BI_TAB,
    BI_LEFT, BI_RIGHT, BI_MID, BI_INSTR,
    BI_UCASE, BI_LCASE, BI_LTRIM, BI_RTRIM, BI_SPACE, BI_STRING,
    BI_HEX, BI_OCT, BI_BIN,
    BI_EOF, BI_LOF, BI_LOC, BI_SEEK, BI_FREEFILE,
    BI_POINT, BI_RGB32, BI_NEWIMAGE, BI_KEYDOWN,
    BI_LBOUND, BI_UBOUND,
    BI_CSRLIN, BI_POS, BI_SCREEN_FN, BI_DATE, BI_TIME,
    BI_INPUT_STR, BI_INP, BI_FRE,
    BI_MKI, BI_MKL, BI_MKS, BI_MKD, BI_CVI, BI_CVL, BI_CVS, BI_CVD,
    BI_COMMAND, BI_ENVIRON, BI_PMAP, BI_VARPTR,
    BI_SNDDEV, BI_SNDTYPE, BI_SNDVOL
} BasBuiltinId;

typedef enum {
    CMD_PRINT_VAL = 0,  /* sub_arg: b0=has_fslot (stack: [fslot], val) */
    CMD_PRINT_SEP,      /* sub_arg: 0=nl, 1=tab/comma, +0x80=has_fslot */
    CMD_PRINT_USING,    /* sub_arg: argc | (has_fslot?0x80:0), stack: [fslot], fmt, v1..vn, trailing_nl(num) */
    CMD_WRITE_VAL,      /* sub_arg: b0=has_fslot, b1=first_item (stack: [fslot], val) */
    CMD_CLS,
    CMD_LOCATE,         /* sub_arg: b0=has_row, b1=has_col (stack: [row], [col]) */
    CMD_COLOR,          /* sub_arg: b0=has_fg, b1=has_bg (stack: [fg], [bg]) */
    CMD_SLEEP,          /* sub_arg: 0=no_arg, 1=secs_on_stack */
    CMD_LIMIT,          /* stack: fps */
    CMD_DELAY,          /* stack: ms */
    CMD_RANDOMIZE,      /* sub_arg: 0=timer, 1=seed_on_stack */
    CMD_POKE,           /* stack: addr, val */
    CMD_DEF_SEG,        /* sub_arg: 0=reset, 1=seg_on_stack */
    CMD_BEEP,
    CMD_SOUND,          /* stack: freq, ticks */
    CMD_PLAY,           /* stack: mml$ */
    CMD_SNDVOL,         /* stack: vol (0..15) */
    CMD_SNDSTOP,        /* stop audio.pak DMA playback */
    CMD_OPEN,           /* sub_arg: mode(1..5), stack: path$, slot, rec_len */
    CMD_CLOSE,          /* sub_arg: 0=all, 1=slot_on_stack */
    CMD_SEEK,           /* stack: slot, pos */
    CMD_READ_DATA,      /* sub_arg: is_str -> pushes BasVal from DATA pool */
    CMD_RESTORE,        /* u32 target_data_idx (inline after OP_CMD) */
    CMD_INPUT_KEY,      /* sub_arg: b0=is_str, b1=is_line_input -> pushes value read from keyboard */
    CMD_INPUT_FILE,     /* sub_arg: (is_str | (line_input?2:0)), stack: slot -> pushes value */
    CMD_GET_KEY_C64,    /* pushes 1-char nonblocking key string */
    CMD_GET_FILE,       /* sub_arg: is_str | (has_pos?2:0), stack: slot, [pos], cur_val -> pushes read val */
    CMD_PUT_FILE,       /* sub_arg: has_pos, stack: slot, [pos], val */
    CMD_BSAVE,          /* stack: path$, off, len */
    CMD_BLOAD,          /* sub_arg: has_off, stack: path$, [off] */
    CMD_SCREEN,         /* sub_arg: argc (1..4) */
    CMD_PCOPY,
    CMD_DISPLAY,
    CMD_AUTODISPLAY,
    CMD_PALETTE,        /* sub_arg: 0=reset, 1=idx+rgb24 */
    CMD_PALETTE_USING,  /* inline u32 arr_name_off; stack: start_idx */
    CMD_OUT,            /* stack: port, val */
    CMD_WAIT,           /* sub_arg: has_xor; stack: port, and_mask, [xor_mask] */
    CMD_PSET,           /* sub_arg: b0=preset, b1=has_col, b2=step; stack: x, y, [col] */
    CMD_LINE,           /* sub_arg: b0=has_col, b1=box, b2=bf, b3=omit_p1, b4=step1, b5=step2; stack: [x1, y1], x2, y2, [col] */
    CMD_CIRCLE,         /* sub_arg: mask(b0=col,b1=start,b2=end,b3=aspect,b4=step), stack: x, y, r, [col], [s], [e], [a] */
    CMD_PAINT,          /* sub_arg: mask(b0=fill,b1=border,b2=step), stack: x, y, [fill], [border] */
    CMD_DRAW,           /* stack: cmd$ */
    CMD_PRINTSTRING,    /* stack: x, y, txt$ */
    CMD_GET_SPRITE,     /* inline u32 arr_name_off; sub_arg: b0=step1, b1=step2; stack: x1, y1, x2, y2 */
    CMD_PUT_SPRITE,     /* inline u32 arr_name_off; sub_arg: mode(0=XOR,1=PSET,2=OR,3=AND,4=PRESET) | (step?0x10:0); stack: x, y */
    CMD_WINDOW,         /* sub_arg: 0=off, 1=normal, 2=screen; stack: [x1,y1,x2,y2] */
    CMD_VIEW,           /* sub_arg: 0=off, 1=active; stack: [x1,y1,x2,y2] */
    CMD_KILL            /* stack: path$ */
} BasCmdId;

/* =========================================================================
 * Compiled Program & .BSC v5 Cache Format
 * ========================================================================= */

typedef struct {
    uint32_t magic;       /* BAS_BSC_MAGIC */
    uint32_t version;     /* BAS_BSC_VERSION (5) */
    uint32_t src_len;
    uint32_t src_fnv1a;
    uint32_t code_len;
    uint32_t num_cnt;
    uint32_t str_len;
    uint32_t proc_cnt;
    uint32_t data_cnt;
    uint32_t line_cnt;
} BscV4Header;

typedef struct {
    char     name[32];
    bool     is_func;
    bool     is_str;
    bool     is_deffn;
    bool     is_static;
    uint8_t  param_cnt;
    uint32_t entry_pc;
    uint32_t param_name_off[BAS_MAX_PARAMS];
    uint8_t  param_is_str[BAS_MAX_PARAMS];
    uint8_t  param_byval[BAS_MAX_PARAMS];
} BasProcMeta;

typedef struct {
    uint8_t  is_str;
    uint8_t  pad[3];
    double   fval;
    uint32_t str_off;
    uint32_t bc_off;      /* bytecode offset of DATA stmt (for RESTORE label) */
} BasDataItem;

typedef struct {
    uint32_t bc_off;
    uint32_t src_line;
    int32_t  line_num;    /* >=0 if numbered line, -1 otherwise */
} BasLineEntry;

typedef struct {
    uint8_t      *code;
    uint32_t      code_len;
    uint32_t      code_cap;
    double       *num_pool;
    uint32_t      num_cnt;
    uint32_t      num_cap;
    char         *str_pool;
    uint32_t      str_len;
    uint32_t      str_cap;
    BasProcMeta  *procs;
    uint32_t      proc_cnt;
    uint32_t      proc_cap;
    BasDataItem  *data_items;
    uint32_t      data_cnt;
    uint32_t      data_cap;
    BasLineEntry *lines;
    uint32_t      line_cnt;
    uint32_t      line_cap;
    uint32_t      src_len;
    uint32_t      src_fnv1a;
    uint32_t      est_dim_bytes;  /* Static DIM/REDIM estimated bytes from compiler */
    uint16_t      est_dyn_dims;   /* Count of dynamic-bound DIM/REDIM statements */
    uint8_t       est_uses_gfx;   /* 1 if SCREEN graphics command is present */
    uint8_t       est_pad;
    bool          optimized;
    bool          from_cache;
} BasProg;

#define BAS_OS_RESERVE_BYTES   (256U * 1024U)
#define BAS_ARENA_MIN_CHUNK    (64U * 1024U)
#define BAS_ARENA_HEADROOM     (64U * 1024U)

typedef struct {
    uint32_t vm_base_bytes;
    uint32_t static_dim_bytes;
    uint32_t gfx_bytes;
    uint32_t headroom_bytes;
    uint32_t arena_reserve_bytes;
    uint32_t total_est_bytes;
    uint16_t dyn_dim_cnt;
    uint8_t  uses_gfx;
} BasMemEstimate;

typedef struct BasArenaBlk_s {
    uint32_t              size;   /* Usable payload bytes (8-byte aligned) */
    uint8_t               used;   /* 1 = allocated, 0 = free */
    uint8_t               pad[3];
    struct BasArenaBlk_s *next;
} BasArenaBlk;

typedef struct BasArenaChunk_s {
    struct BasArenaChunk_s *next;
    uint32_t                total_bytes;
    BasArenaBlk            *first;
} BasArenaChunk;

/* =========================================================================
 * Runtime VM Types (All heap-allocated, zero 16 KB VT stack pressure)
 * ========================================================================= */

typedef struct {
    bool     is_str;
    uint16_t slen;
    double   fval;
    char     sval[BAS_MAX_STR_LEN];
} BasVal;

typedef struct {
    char     name[32];    /* UPPERCASE (supports STRUCT.FIELD & type suffix) */
    bool     is_str;
    bool     is_shared;
    double   fval;
    char    *sval;
    uint32_t slen;
} BasVar;

typedef struct {
    char     name[32];
    bool     is_str;
    int32_t  owner_frame; /* -1 = global/shared, >=0 = call_stk[owner_frame] local */
    int32_t  lb1;         /* Lower bound dim 1 (default 0 or OPTION BASE) */
    int32_t  lb2;         /* Lower bound dim 2 */
    int32_t  lb3;         /* Lower bound dim 3 */
    uint32_t dim1;        /* Count of elements in dim 1 */
    uint32_t dim2;        /* 0 for 1D */
    uint32_t dim3;        /* 0 for 1D/2D */
    double  *fdata;
    char   **sdata;
} BasArr;

typedef struct {
    char     name[20];
    bool     is_str;
} BasTypeField;

typedef struct {
    char         name[20];
    BasTypeField fields[16];
    uint32_t     field_cnt;
} BasTypeDef;

typedef struct {
    int32_t  var_frame;   /* -1 = module global, >=0 = call_stk[var_frame].locals, -2 = static_vars */
    uint32_t var_idx;
    double   end_val;
    double   step_val;
    uint32_t body_pc;
    uint32_t end_pc;
} BasForFrame;

typedef struct {
    uint32_t var_idx;     /* local index (or global index for DEF FN) */
    bool     is_str;
    bool     is_byref;
    int32_t  ref_frame;   /* -1 = global, -2 = static_vars, >=0 = caller frame index */
    uint32_t ref_var_idx; /* target caller var if BYREF */
    double   old_fval;    /* used only for DEF FN */
    char    *old_sval;    /* used only for DEF FN */
    uint32_t old_slen;    /* used only for DEF FN */
} BasSavedParam;

typedef struct {
    uint32_t      ret_pc;
    uint32_t      saved_for_sp;
    uint32_t      saved_sel_sp;
    bool          is_func;
    bool          is_deffn;
    bool          all_static;
    char          proc_name[32];
    uint32_t      func_var_idx;
    BasVar       *locals;
    uint32_t      local_cnt;
    uint32_t      local_cap;
    char          shared_names[16][32];
    uint32_t      shared_cnt;
    char          static_names[16][32];
    uint32_t      static_cnt;
    char          arr_alias_param[8][32];
    char          arr_alias_target[8][32];
    uint32_t      arr_alias_cnt;
    uint32_t      saved_cnt;
    BasSavedParam saved[BAS_MAX_PARAMS + 1U]; /* 1 func return var + up to 16 params */
} BasCallFrame;

typedef struct {
    uint8_t  mode;        /* 0=closed, 1=INPUT, 2=OUTPUT, 3=APPEND, 4=BINARY, 5=RANDOM */
    bool     dirty;
    uint16_t rec_len;
    char     path[96];
    char    *buf;
    uint32_t len;
    uint32_t cap;
    uint32_t pos;
} BasFile;

typedef struct {
    const BasProg *prog;
    BasVal        *stk;           /* Heap-allocated operand stack (BAS_STACK_MAX) */
    uint32_t       sp;
    BasVar        *vars;
    uint32_t       var_cnt;
    uint32_t       var_cap;
    BasVar        *static_vars;   /* Persistent STATIC locals (name = "PROC:VAR") */
    uint32_t       static_cnt;
    uint32_t       static_cap;
    BasArr        *arrs;
    uint32_t       arr_cnt;
    uint32_t       arr_cap;
    BasTypeDef    *types;
    uint32_t       type_cnt;
    uint32_t       type_cap;
    uint8_t        def_str[26];
    int32_t        option_base;   /* 0 or 1 */
    uint8_t       *vmem;          /* Dynamic virtual RAM: 64 KB default, auto-grows on kheap */
    uint32_t       vmem_size;
    uint32_t       def_seg;       /* 0=flat+C64 MMIO, 0xA000=Mode13h VRAM, 0xB800=Text VRAM */
    uint8_t        dac_w_idx;
    uint8_t        dac_w_comp;
    uint8_t        dac_rgb[3];
    uint8_t        vga_vsync_bit;
    bool           gfx_active;
    bool           gfx_double_buf;
    bool           gfx_is_vga12;
    int            gfx_virt_w;
    int            gfx_virt_h;
    int            newimg_w;
    int            newimg_h;
    int            newimg_mode;
    bool           win_active;
    bool           win_screen;
    double         win_x1, win_y1, win_x2, win_y2;
    bool           view_active;
    int            view_x1, view_y1, view_x2, view_y2;
    double         draw_x, draw_y;
    uint8_t        draw_col;
    uint32_t       gfx_flips;
    int            play_octave;   /* Persistent PLAY state: O0..O6 (default 4) */
    int            play_len;      /* Persistent PLAY state: L1..L64 (default 4) */
    int            play_tempo;    /* Persistent PLAY state: T32..T255 (default 120) */
    uint8_t        play_art;      /* 0=MN (7/8), 1=ML (8/8), 2=MS (3/4) */
    uint32_t       gosub_stk[BAS_MAX_NEST];
    uint32_t       gosub_sp;
    BasCallFrame   call_stk[BAS_MAX_NEST];
    uint32_t       call_sp;
    BasVal         sel_stk[BAS_MAX_NEST];
    uint32_t       sel_sp;
    BasForFrame    for_stk[BAS_MAX_NEST];
    uint32_t       for_sp;
    BasFile        files[BAS_MAX_FILES];
    uint32_t       data_idx;
    uint32_t       rng_state;
    double         last_rnd;
    uint32_t       cur_src_line;
    int32_t        cur_line_num;
    uint32_t       cur_stmt_pc;
    uint32_t       next_stmt_pc;
    int32_t        err_handler;   /* -1 = disabled */
    uint32_t       err_stmt_pc;
    uint32_t       err_next_pc;
    int32_t        last_err;
    uint32_t       last_erl;
    bool           in_err_handler;
    bool           err_jumped;
    uint8_t        fg_color;
    uint8_t        bg_color;
    int            cur_row;
    int            cur_col;
    bool           use_cursor_pos;
    bool           halted;
    bool           had_error;
    bool           aborted;
    uint32_t       pc;
    uint32_t       step_ctr;
    uint8_t        last_key_ascii;
    int32_t        last_keyhit;
    uint16_t       pending_key;
    BasArenaChunk *arena_head;
    uint32_t       arena_reserved;
    uint32_t       arena_chunks;
    uint32_t       arena_used;
    char           err_msg[80];
} BasVm;

/* Forward declarations across modules */
static void    bas_vm_error(BasVm *vm, const char *msg);
static void    bas_vm_error_code(BasVm *vm, int32_t code, const char *msg);
static bool    bas_poll_abort(BasVm *vm);
static bool    bas_next_key_nonblock(BasVm *vm, uint16_t *out);
static void    bas_sleep_ms(BasVm *vm, uint32_t ms, bool break_on_any_key);
static void    bas_show_progress(const char *label, uint32_t cur, uint32_t tot);
static void    bas_estimate_mem(const BasProg *prog, BasMemEstimate *out);
static void   *bas_arena_alloc(BasVm *vm, uint32_t sz);
static void   *bas_arena_zalloc(BasVm *vm, uint32_t sz);
static void   *bas_arena_realloc(BasVm *vm, void *ptr, uint32_t new_sz);
static void    bas_arena_free(BasVm *vm, void *ptr);
static void    bas_arena_destroy(BasVm *vm);
static char   *bas_strdup_n(const char *s, uint32_t n);
static char   *bas_strdup(const char *s);
static BasVar *bas_var_resolve(BasVm *vm, const char *name, bool is_str, int32_t *out_frame, uint32_t *out_idx);
static int32_t bas_arr_find(BasVm *vm, const char *name);
static uint32_t bas_arr_total(const BasArr *a);
static bool    bas_arr_dim_bounds(BasVm *vm, const char *name, bool is_str,
                                  uint8_t ndims, int32_t lb1, int32_t ub1,
                                  int32_t lb2, int32_t ub2, int32_t lb3, int32_t ub3,
                                  bool is_redim, bool preserve, int32_t owner_frame);
static void    bas_gfx_leave(BasVm *vm);
static bool    bas_check_source_ex(const char *src, uint32_t src_len,
                                   BasMemEstimate *est_out, char err_out[80]);
static bool    bas_check_source(const char *src, uint32_t src_len, char err_out[80]);
static bool    bas_run_source(const char *src, uint32_t src_len, const char *file_path,
                              bool opt_mode, char err_out[80]);

#endif /* BF64_BAS_INTERNAL_H */
