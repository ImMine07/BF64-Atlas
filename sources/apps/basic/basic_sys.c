#ifndef BF64_HOST_TEST
#include "../../bf64.h"
#else
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "bf64.h"
#endif

/* =========================================================================
 * BF64 Atlas b3.0 - Phase 9.2 v2: BASIC.SYS (C:\TOOL\BASIC.SYS)
 *   - QBasic 1.1 Bytecode VM + QB64 Graphics + C64 BASIC v2 Compatibility
 *   - Modular source layout under sources/basic/:
 *       bas_internal.h, bas_lex.c, bas_comp.c, bas_gfx.c,
 *       bas_io.c, bas_vm.c, bas_ide.c
 * ========================================================================= */

#ifndef BF64_HOST_TEST
const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "BASIC.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};
#endif

#include "../../basic/bas_internal.h"
#include "../../basic/bas_lex.c"
#include "../../basic/bas_comp.c"
#include "../../basic/bas_gfx.c"
#include "../../basic/bas_io.c"
#include "../../basic/bas_vm.c"
#include "../../basic/bas_ide.c"
