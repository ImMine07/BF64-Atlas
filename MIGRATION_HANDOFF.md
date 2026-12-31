# BF64 Atlas `b3.0` Handoff (`Build 2026.00106`)

## 1. Archive Contents (Sources, Docs, Tools & Handoff Only)
- `MIGRATION_HANDOFF.md` — Current project state, build/test instructions, and roadmap.
- `README.md`, `CHANGELOG.md`, `LICENSE`, `.gitignore` — Top-level repository documentation.
- `documents/` — `ARCHITECTURE.md`, `BASIC_SYS.md`, `TECHNICAL_SPEC.md`, `USER_MANUAL.md`.
- `artifacts/bf64_b3_0_plan.md` — Full BF64 Atlas `b3.0` roadmap (Phases 1–10.4, **all complete**).
- `artifacts/bffs_img_builder.html` — Standalone BFFS disk image builder HTML tool.
- `samples/3dcube25.bas` — 3D cube VGA Mode 13h BASIC test program.
- `samples/demo.htm` — UTF-8 HTML reader showcase test document (matches built-in `@demo`).
- `sources/` — Complete clean source tree (kernel, `os/`, `bf/`, `basic/`, `apps/`, `pak/`, `tools/`, `tests/`, `Makefile`), excluding compiled build outputs (`*.o`, `*.d`, `*.bin`, `*.elf`, `*.img`, `*.out`).

## 2. How to Restore & Build in a New Chat
```bash
mkdir -p /home/antigravity/ImMine07/BF64-b3.0
tar -xzf bf64_b3_0_build00106.tar.gz -C /home/antigravity/ImMine07/BF64-b3.0/
cd /home/antigravity/ImMine07/BF64-b3.0
make -C sources rebuild && make -C sources verify && make -C sources check && make -C sources test
```
> Note: `apps/basic_sys.c` `#include`s `sources/basic/*.c`, so after editing `sources/basic/*`, always run `make -C sources rebuild` (or remove `sources/apps/basic_sys.o`) to rebuild `BASIC.SYS`.

## 3. Current Project State
- **Branch**: `b3.0` (local commits only — **do NOT push to GitHub unless explicitly requested**).
- **Build Number**: `BF64_BUILD_SEQ = 106` (`Build 2026.00106` in `sources/bf64.h`). Always increment by 1 per change/fix.
- **Completed Phases (All Phases 1–10.4 Complete)**:
  - Phases 1–8: 3-tier privilege (`KERN > SYS > USR`), BFFS, multi-VT, `SETUP.SYS` (install/repair/upgrade), `OS.SYS` abnormal shutdown TUI, `TERMINAL.SYS`, `BF.SYS`, `FM.SYS`, `TASK.SYS`, `APPS.DB`, 16-bit compat mode, FDD 18-sector track cache.
  - Phase 9.1: E820 max 32-bit RAM (`kheap` + `krealloc` up to 4 GB).
  - Phase 9.2 (`Build 2026.00082` → `2026.00095`): Kernel VGA 256-color (`vga256.pak` + real-mode BIOS `INT 10h` Mode 2 in `rm16_tramp.S`), modular **QBasic 1.1 Bytecode VM** (`sources/basic/{bas_internal.h, bas_lex.c, bas_comp.c, bas_gfx.c, bas_io.c, bas_vm.c, bas_ide.c}`) with `.BSC` v6 bytecode cache, pre-flight memory estimator + expandable `kheap` arena, OS Watchdog unresponsive-task detection (`sched_heartbeat` across VGA/input/yield), 32 KB task stacks (`TASK_STACK_BYTES`), and `idt.c` VGA-mode fault restore.
  - Phase 10.1 (`Build 2026.00087`–`2026.00101`): Kernel VGA Mode 12h (`640×480×16` planar) VSync double-buffered + 16-scanline band-interleaved dirty-blit driver (`vga.c` + `vga12.pak`), `C:\TOOL\HTML.SYS` (`about:blank` default, `HTML DEMO` / `@demo`, `C:\HTML\GUIDE.HTM`), smooth scroll + beveled scrollbar, shared `sources/apps/html_core.h`, and `APPS.DB` `.HTM`/`.HTML` association.
  - Phase 10.2 & 10.3 (`Build 2026.00097`–`2026.00099`): Unified `.HLP` Help Package format (`BHP1` v1, `C:\SYSTEM\HELP\ATLAS.HLP`, `ATLS[16]` = `53,679 B`, `ATLS_MAX_FILES = 17`) bundling a full **20-chapter** UTF-8 HTML OS Manual + structured TOC index; HTML-based `C:\TOOL\HELP.SYS` on VGA Mode 12h with **`Tab`**-toggled Table of Contents sidebar, hyperlink/history navigation, `F1` package info, safe built-in fallback, `.HLP` association in `APPS.DB`, and `F1` Help shortcuts in `FM.SYS`, `TASK.SYS`, `SETTINGS.SYS`, and `BASIC.SYS` IDE.
  - Responsiveness, Concurrency & Scheduler (`Build 2026.00102`–`2026.00106`): Compact keyboard ring (`VC_KEY_RING_SIZE = 8`) with Break-code purge & held-key suppression, `BG_CACHE` async background worker thread, **250 Hz PIT (`4 ms` uniform slice)** + exact **`6 : 4 : 1` Stride (`vruntime`) fair scheduler** (`SCHED_STRIDE_SCALE = 1200U`), and **True Idle Sleep/Wake** (`sched_sleep_ticks`, `sched_wake_tid`, `sched_wake_vt` → `KERNEL.SYS` `hlt` low CPU load).
  - Phase 10.4 (`Build 2026.00106`): Standard i8042 **PS/2 Mouse Driver** (`IRQ 12` / vector `0x2C`, `sources/mouse.c`, `irq12_stub` in `sources/isr.S`, static `"mouse.pak"` in `pakreg.pak`) with 3-byte packet + 4-byte IntelliMouse scroll wheel auto-detection, 10×14 Mode 12h arrow cursor, and dual-mode integration in `HTML.SYS`, `HELP.SYS`, `FM.SYS`, and `TASK.SYS` (with 100% keyboard fallback when absent).
- **Verification**: All 7 host test suites pass (`make -C sources test`) with 0 warnings (`make -C sources check`) and 0 memory leaks (`g_alloc_live == 0`).

## 4. Remaining Roadmap
- **All planned BF64 Atlas `b3.0` phases (Phases 1–10.4) are complete!**
