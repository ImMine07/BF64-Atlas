# BF64 Atlas — 3-Layer Module & Hybrid `.pak` Architecture

> **Release**: `BF64 Atlas (Build 2027.00023)` · **Architecture**: IA-32 32-Bit Flat Protected Mode

## 1. 3-Layer Modular Architecture (`SYS1` ABI v2)

```text
Layer 1: C:\SYSTEM\KERNEL.SYS (@ 0x00100000+, up to 14 MB high-RAM via Unreal Mode Stage 2)
  - E820 Dynamic Heap (kheap up to ~3.5 GB) + 32-bit IDT (Tier 1 Fault / Tier 2 Panic)
  - 250 Hz Stride Scheduler + TASK_WAIT/HLT Idle Power Saving + OS Watchdog + BG_CACHE
  - Drivers: 4-VT VGA Text, Mode 13h (vga256), Mode 12h (vga12 + blit_linear),
             Intel ICH AC'97 / SB16 Audio (audio.pak), PS/2 Kbd & Mouse (IRQ 12),
             IDE/AHCI/DMA FDC, BFFS v1 + RAMDISK (AR:-ZR:)
  - Hybrid PAK Registry (@ 0x00000600, 13 static packs + relocatable dynamic PAK1)
        │
        ▼
Layer 2: C:\SYSTEM\OS.SYS (TID 1, PRIV_SYSTEM, @ 0x0003C000)
  - Owns VT1..VT4 interactive shells: C:\SYSTEM\TERMINAL.SYS (TERM#1..#4, @ 0x00040000)
  - Brokers tools, PAKs, VOL, RAMDISK, APPS.DB, Watchdog & power control via OsServiceApi
  - Automatically reboots on unexpected exit and reports abnormal shutdowns on next boot
        │
        ▼
Layer 3: C:\TOOL\*.SYS & C:\APPS\* (Relocatable R_386_32 SYS1 / BF64APP1 in kheap)
  - FM.SYS, TASK.SYS, BASIC.SYS, HTML.SYS, HELP.SYS (+ ATLAS.HLP), EDIT.SYS, BF.SYS,
    SETTINGS.SYS, FORMAT.SYS, DEFRAG.SYS, CONVERT.SYS
  - Dynamic PAK1 DLLs in C:\SYSTEM\PAK\: EDITSTAT.PAK, SWREND.PAK (ABI v7 3D + Pure-Mesh RTX)
```

---

## 2. 32-Bit Flat Memory Map

| Address Range | Size | Purpose |
| :--- | ---: | :--- |
| `0x00000500` | 20 B | `BootInfo` (boot drive, conv/ext RAM, E820 usable RAM base/size) |
| `0x00000600` | 52 B | **`BF64PakRegistry`** (fixed dynamic lookup, loader & `refcnt` table) |
| `0x00001000` | 9 KB | FDC ISA DMA Ch2 full-track bounce buffer |
| `0x00006000` | <= 1 KB | 32→16-bit Real Mode trampoline (`rm16_tramp.S`: `bf64exec`, BIOS APM, BIOS `INT 10h` VGA mode switch) |
| `0x00007C00` | 512 B | Boot sector / Dual-mode MBR / `bf64exec` chainload target |
| `0x00007E00` | 2 KB (4 secs) | Stage 2 (`stage2.S`: `[Real Mode Check]`, E820 probe, Unreal Mode kernel loader, GDT + PM32 switch) |
| `0x0003C000..0x0003FFFF` | 16 KB | `OS.SYS` fixed slot |
| `0x00040000..0x0004BFFF` | 48 KB | `TERMINAL.SYS` fixed slot |
| `0x0004C000..0x00057FFF` | 48 KB | `BF.SYS` fixed slot |
| `0x00058000..0x00067FFF` | 64 KB | Legacy non-relocatable dynamic `.pak` pool (`PAK_DYN_BASE`) |
| `0x00068000..0x00083FFF` | 112 KB | Legacy non-relocatable `BF64APP` slot (`APP_LOAD_ADDR`) |
| `0x000A0000..0x000AFFFF` | 64 KB | VGA Graphics Window (Mode 13h linear / Mode 12h 4-plane) |
| `0x000B8000..0x000B8FFF` | 4 KB | VGA 80×25 Color Text Framebuffer |
| `0x00100000..__bss_end` | up to 14 MB | **`KERNEL.SYS`** (high-RAM flat kernel + `BFVR` stamp + static `pak/bf64_paks.a` + 32 KB aligned audio DMA buffer) |
| `align4K(__bss_end)..E820 top` | up to ~3.5 GB | **`kheap`** dynamic allocator (32 KB task stacks, relocatable `SYS1`/`BF64APP1`/`PAK1`, VGA backbuffers, `SWREND` Z-buffer/BVH, application buffers; 15–16 MB ISA & PCI MMIO holes protected) |

---

## 3. Hybrid `.pak` Module System

> Full API signatures and copy-paste C code examples for every static and dynamic `.pak` are documented in [PAK_API.md](PAK_API.md).

### A. Kernel Static Packs (13 Packs Exported at `0x00000600`)
Compiled into `pak/bf64_paks.a` and kernel objects with zero internal call overhead, while dynamically exported to all `SYS1` / `BF64APP1` modules via `BF64PakRegistry`:

- `tui.pak` — TUI dialogs, menus, 100-step half-block progress bars with live activity indicator & heartbeat
- `vga.pak` — 4-VT virtualized 80×25 text console output & cursor control
- `vga256.pak` — Kernel-owned VGA Mode 13h (`320×200×256`) double-buffered graphics + DAC
- `vga12.pak` — Kernel-owned VGA Mode 12h (`640×480×16`) planar driver (`getpx`, `line`, `box`, `circle`, `paint`, `draw_text`, `set_pal`, fast linear→planar `blit_linear`, `sched_lock`-guarded flip)
- `audio.pak` — Kernel-owned audio driver (Intel ICH AC'97 PCI Bus Master DMA + Sound Blaster 16 ISA DMA Ch1, 32 KB aligned DMA buffer, Bresenham tone synth, 3 ms anti-pop fade, 48 kHz linear resampler)
- `kbd.pak` — 8-slot keyboard ring, non-blocking `try_getkey`, Break-code queue purge, held-key suppression & `Ctrl+Alt+Del`
- `mouse.pak` — PS/2 Mouse (`IRQ 12`, 3-byte + 4-byte IntelliMouse wheel, 10×14 Mode 12h arrow cursor)
- `memstr.pak` — Memory/string utilities & safe string builder (`pak_sb_*`)
- `fs.pak` — Drive letter mapping & raw block/sector read
- `timing.pak` — PIT Ch2 calibrated millisecond delay (`delay_ms`) + 250 Hz kernel tick counter (`get_ticks`, `tick_hz`)
- `endian.pak` — Little-endian 16/32-bit read/write
- `bfutil.pak` — Brainfuck operator predicates & `,` input helper
- `kheap.pak` — `alloc`, `zalloc`, `realloc`, `free`, `free_by_owner`, `stats`, `owner_bytes`

### B. Relocatable Dynamic Packs (`PAK1` DLLs) & `C:\SYSTEM\PAK\`
Standalone binaries built with `apps/dynpak.ld` (`--emit-relocs`, `load_addr = 0`) and patched with `tools/build_img.py patch-pak`.
Loaded into `kheap` via `reg->load_sys_pak(name)` or `reg->load_disk(...)` with `acquire`/`release` reference counting (`IN-USE` protected):
- `editstat.pak` — Line/word/byte statistics DLL for `bf64_edit`
- `swrend.pak` (**ABI v7**) — 100% 16.16 fixed-point modern 2D/3D software renderer & pure-mesh Binary BVH Hybrid RTX engine (MVP + Viewport, 16-px perspective-correct texturing, Blinn-Phong specular + `SwMaterial`, dynamic render resolution scaling `1|2|4`, world-anchored lighting, exact 255-slot normal palette, program-configurable reflection attenuation `set_rtx_refl`, auto-targeting VGA12 640×480 & VGA256 320×200)
- `PAKS` / `PAKS LOAD <name>` / `PAKS UNLOAD <name>` / `PAKS CLEAR` — Runtime inspection and lifecycle control

### C. Relocatable External 32-bit Applications (`bf64app1`) & `APPS.DB`
Standalone 32-bit Protected Mode binaries built with `apps/app.ld` (`--emit-relocs`, `load_addr = 0`) and packaged onto a 1.44 MB floppy via `tools/build_img.py app-img`.
- Multiple instances run concurrently across virtual terminals (`Alt+F1..F4`) in isolated `kheap` allocations.
- Installable into `C:\APPS\<NAME>\` and registered in `C:\SYSTEM\APPS.DB` via `INSTALL <X:|PATH>`.
- Bundled disk utilities:
  - `sources/apps/bf64_3d.img` (+ `swrend.pak.bin` @ LBA 64)
  - `sources/apps/bf64_snd.img`
  - `sources/apps/bf64_edit.img` (+ `editstat.pak.bin` @ LBA 64)
  - `sources/apps/bf64_panic.img`

---

## 4. Build & Verification Commands

```bash
make -C sources rebuild && make -C sources verify && make -C sources check && make -C sources test
```

Outputs:
- `sources/images/bf64_pm32.img` — 1.44 MB BF64 Atlas Setup & Boot Floppy (`ATLS[0..2]`: `SETUP.SYS`, `SETUP2.SYS`, `BF64ATLAS.PKG` 17 files)
- `sources/apps/bf64_3d.img` — 1.44 MB 640×480 3D & Pure-Mesh RTX demo disk (`swrend.pak` ABI v7 bundled at LBA 64)
- `sources/apps/bf64_snd.img` — 1.44 MB AC'97 / SB16 / PC Speaker audio driver tester v2 disk
- `sources/apps/bf64_edit.img` — 1.44 MB relocatable 32-bit Text Editor disk (`editstat.pak` bundled at LBA 64)
- `sources/apps/bf64_panic.img` — 1.44 MB relocatable 32-bit Exception & Memory Diagnostic disk
