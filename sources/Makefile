# =============================================================================
# BF64 Atlas b3.0 - Build Configuration
# =============================================================================

CC      := gcc
AS      := as
LD      := ld
AR      := ar
OBJCOPY := objcopy
PYTHON  := python3

# Toolchain flags
CFLAGS        := -m32 -ffreestanding -Os -Wall -Wextra \
                 -fno-pic -fno-pie -fno-stack-protector -fno-builtin \
                 -mno-sse -mno-mmx
DEPFLAGS      := -MMD -MP
STRICT_CFLAGS := $(CFLAGS) -Wundef -Wshadow -Wstrict-prototypes \
                 -Wlogical-op -Wduplicated-cond -Wduplicated-branches \
                 -Wnull-dereference
ASFLAGS       := --32
LDFLAGS       := -m elf_i386 -z noexecstack --no-warn-rwx-segments

# Memory map & slot limits (must match linker scripts & sys_abi.h)
OS_SYS_BASE   := 0x0003C000
OS_SYS_MAX    := 0x4000
SETUP_SYS_MAX := 0x10000
TERM_SYS_BASE := 0x00040000
TERM_SYS_MAX  := 0xC000
BF_SYS_BASE   := 0x0004C000
BF_SYS_MAX    := 0xC000
PAK_DYN_BASE  := 0x00058000
APP_BASE      := 0x00068000
EDIT_SYS_MAX  := 0x1C000

# Kernel & static PAK sources
SRCS_K_C := kernel.c vga.c kbd.c mouse.c audio.c ata.c fdc.c fs_bffs.c fs_legacy.c fs_sysmod.c fs_apps.c \
            tui.c kheap.c idt.c sched.c mbr_data.c rm16_data.c
OBJS_K   := entry.o isr.o $(SRCS_K_C:.c=.o)
PAKS     := $(sort $(wildcard pak/*.pak))
OBJS_P   := $(PAKS:.pak=.o)
PAK_LIB  := pak/bf64_paks.a

# Packaging helper
TOOL_IMG := $(PYTHON) tools/build_img.py

# Output disk images
IMAGES   := images/bf64_pm32.img apps/bf64_edit.img apps/bf64_panic.img apps/bf64_3d.img apps/bf64_snd.img

# Host test sources
HOST_FS_SRCS := fs_bffs.c fs_legacy.c fs_sysmod.c fs_apps.c kheap.c idt.c sched.c mouse.c \
                -x c pak/endian.pak pak/dirscan.pak pak/driveutil.pak
HOST_CFLAGS  := -O2 -Wall -Wextra -I. -DBF64_HOST_TEST=1

# Auto-generated header dependency files
DEPS := $(SRCS_K_C:.c=.d) $(OBJS_P:.o=.d) \
        os/os_sys.d os/terminal_sys.d os/setup_sys.d bf/bf_sys.d \
        apps/edit/edit_sys.d apps/basic/basic_sys.d apps/html/html_sys.d apps/fm/fm_sys.d \
        apps/task/task_sys.d apps/help/help_sys.d apps/settings/settings_sys.d apps/setup2/setup2_sys.d \
        apps/format/format_sys.d apps/defrag/defrag_sys.d apps/convert/convert_sys.d \
        apps/bf64_edit/editstat.d apps/bf64_3d/swrend.d \
        apps/bf64_edit/bf64_edit.d apps/bf64_panic/bf64_panic.d apps/bf64_3d/bf64_3d.d apps/bf64_snd/bf64_snd.d

.SECONDARY:
.PHONY: all bump-build check verify test rebuild clean

all: bump-build
	$(MAKE) $(IMAGES)

bump-build:
ifndef NO_BUMP
	$(TOOL_IMG) bump-build bf64.h
endif

# -----------------------------------------------------------------------------
# Generic assembly & C rules
# -----------------------------------------------------------------------------
%.o: %.S
	$(AS) $(ASFLAGS) -o $@ $<

%.o: %.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

pak/%.o: pak/%.pak
	$(CC) $(CFLAGS) $(DEPFLAGS) -x c -c -o $@ $<

# -----------------------------------------------------------------------------
# Bootloader, Stage2, MBR template & 16-bit Real-Mode trampoline
# -----------------------------------------------------------------------------
boot.bin: boot.o
	$(LD) -m elf_i386 -Ttext=0x7C00 --oformat=binary -o $@ $<

stage2.bin: stage2.o
	$(LD) -m elf_i386 -Ttext=0x7E00 --oformat=binary -o $@ $<

mbr.bin: mbr.o
	$(LD) -m elf_i386 -Ttext=0x7C00 --oformat=binary -o $@ $<

mbr_data.c: mbr.bin tools/build_img.py
	$(TOOL_IMG) c-array $< g_mbr_template $@ --exact-size 512

rm16_tramp.bin: rm16_tramp.o
	$(LD) -m elf_i386 -Ttext=0x6000 --oformat=binary -o $@ $<

rm16_data.c: rm16_tramp.bin tools/build_img.py
	$(TOOL_IMG) c-array $< g_rm16_tramp $@ --size-sym g_rm16_tramp_size --max-size 1024

# -----------------------------------------------------------------------------
# Layer 1: Kernel (KERNEL.SYS @ 0x00100000+, up to 14 MB high-RAM)
# -----------------------------------------------------------------------------
$(PAK_LIB): $(OBJS_P)
	$(AR) rcs $@ $^

kernel.elf: $(OBJS_K) $(PAK_LIB) linker.ld
	$(LD) $(LDFLAGS) -T linker.ld -o $@ --start-group $(OBJS_K) $(PAK_LIB) --end-group

kernel.bin: kernel.elf
	$(OBJCOPY) -O binary $< $@

# -----------------------------------------------------------------------------
# Layer 2: OS Daemon (OS.SYS @ 0x0003C000), Shell (TERMINAL.SYS @ 0x00040000) & Setup
# -----------------------------------------------------------------------------
os/%.o: os/%.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

os/os_sys.elf: os/os_sys.o os/os_sys.ld
	$(LD) $(LDFLAGS) -T os/os_sys.ld -o $@ $<

os/os_sys.bin: os/os_sys.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-sys $< $@ $(OS_SYS_BASE) --max-size $(OS_SYS_MAX)

os/setup_sys.elf: os/setup_sys.o os/os_sys.ld
	$(LD) $(LDFLAGS) -T os/os_sys.ld -o $@ $<

os/setup_sys.bin: os/setup_sys.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-sys $< $@ $(OS_SYS_BASE) --max-size $(SETUP_SYS_MAX)

os/terminal_sys.elf: os/terminal_sys.o os/terminal_sys.ld
	$(LD) $(LDFLAGS) -T os/terminal_sys.ld -o $@ $<

os/terminal_sys.bin: os/terminal_sys.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-sys $< $@ $(TERM_SYS_BASE) --max-size $(TERM_SYS_MAX)

# -----------------------------------------------------------------------------
# Layer 3: Brainfuck Runtime (BF.SYS @ 0x0004C000, -O2 for interpreter speed)
# -----------------------------------------------------------------------------
bf/bf_sys.o: bf/bf_sys.c
	$(CC) $(CFLAGS) -O2 $(DEPFLAGS) -c -o $@ $<

bf/bf_sys.elf: bf/bf_sys.o bf/bf_sys.ld
	$(LD) $(LDFLAGS) -T bf/bf_sys.ld -o $@ $<

bf/bf_sys.bin: bf/bf_sys.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-sys $< $@ $(BF_SYS_BASE) --max-size $(BF_SYS_MAX)

# -----------------------------------------------------------------------------
# Layer 3: Relocatable System Tools (EDIT, FM, TASK, HELP, SETTINGS, FORMAT, DEFRAG, CONVERT)
# -----------------------------------------------------------------------------
TOOL_SYS_BINS := apps/edit/edit_sys.bin apps/basic/basic_sys.bin apps/html/html_sys.bin apps/fm/fm_sys.bin apps/task/task_sys.bin \
                 apps/help/help_sys.bin apps/settings/settings_sys.bin apps/setup2/setup2_sys.bin \
                 apps/format/format_sys.bin apps/defrag/defrag_sys.bin apps/convert/convert_sys.bin
TOOL_SYS_SRCS := $(TOOL_SYS_BINS:.bin=.c)

apps/%_sys.o: apps/%_sys.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

apps/%_sys.elf: apps/%_sys.o apps/edit_sys.ld
	$(LD) $(LDFLAGS) --emit-relocs -T apps/edit_sys.ld -o $@ $<

apps/%_sys.bin: apps/%_sys.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-sys $< $@ 0x00000000 --max-size $(EDIT_SYS_MAX) --reloc

# -----------------------------------------------------------------------------
# Phase 10.2: Unified Help Package (C:\SYSTEM\HELP\ATLAS.HLP, BHP1 format)
# -----------------------------------------------------------------------------
HELP_HTM_SRCS := help/index.htm help/getstart.htm help/arch.htm help/security.htm \
                 help/filesys.htm help/shell.htm help/apps.htm help/multitask.htm \
                 help/setup.htm help/bf.htm help/basic.htm help/html.htm \
                 help/edit.htm help/fm.htm help/task.htm help/settings.htm \
                 help/format.htm help/defrag.htm help/convert.htm help/trouble.htm

help/atlas.hlp: $(HELP_HTM_SRCS) tools/build_img.py
	$(TOOL_IMG) help-pkg $@ --title "BF64 Atlas Manual" \
		--topic "INDEX:Welcome & Contents:help/index.htm" \
		--topic "GETSTART:Ch 1: Getting Started:help/getstart.htm" \
		--topic "ARCH:Ch 2: OS Architecture:help/arch.htm" \
		--topic "SECURITY:Ch 3: Privileges:help/security.htm" \
		--topic "FILESYS:Ch 4: BFFS Filesystem:help/filesys.htm" \
		--topic "SHELL:Ch 5: Atlas Shell:help/shell.htm" \
		--topic "APPS:Ch 6: Apps & Packages:help/apps.htm" \
		--topic "MULTITASK:Ch 7: Multitasking:help/multitask.htm" \
		--topic "SETUP:Ch 8: Setup & Repair:help/setup.htm" \
		--topic "BF:Ch 9: Brainfuck:help/bf.htm" \
		--topic "BASIC:Ch 10: BASIC:help/basic.htm" \
		--topic "HTML:Ch 11: HTML Viewer:help/html.htm" \
		--topic "EDIT:Ch 12: Text Editor:help/edit.htm" \
		--topic "FM:Ch 13: File Manager:help/fm.htm" \
		--topic "TASK:Ch 14: Task Manager:help/task.htm" \
		--topic "SETTINGS:Ch 15: Settings:help/settings.htm" \
		--topic "FORMAT:Ch 16: Disk Format:help/format.htm" \
		--topic "DEFRAG:Ch 17: Defragmenter:help/defrag.htm" \
		--topic "CONVERT:Ch 18: BFFS Convert:help/convert.htm" \
		--topic "TROUBLE:Ch 19: Troubleshoot:help/trouble.htm"

# -----------------------------------------------------------------------------
# Compressed OS Package (BF64ATLAS.PKG - PKG1 LZSS + FNV-1a)
# -----------------------------------------------------------------------------
bf64atlas.pkg: os/os_sys.bin os/terminal_sys.bin bf/bf_sys.bin \
               $(TOOL_SYS_BINS) apps/bf64_edit/editstat.pak.bin apps/bf64_3d/swrend.pak.bin \
               html/guide.htm help/atlas.hlp tools/build_img.py
	$(TOOL_IMG) os-pkg $@ \
		--file OS.SYS:os/os_sys.bin:SYSTEM \
		--file TERMINAL.SYS:os/terminal_sys.bin:SYSTEM \
		--file BF.SYS:bf/bf_sys.bin:TOOL \
		--file BASIC.SYS:apps/basic/basic_sys.bin:TOOL \
		--file HTML.SYS:apps/html/html_sys.bin:TOOL \
		--file EDIT.SYS:apps/edit/edit_sys.bin:TOOL \
		--file FM.SYS:apps/fm/fm_sys.bin:TOOL \
		--file TASK.SYS:apps/task/task_sys.bin:TOOL \
		--file HELP.SYS:apps/help/help_sys.bin:TOOL \
		--file SETTINGS.SYS:apps/settings/settings_sys.bin:TOOL \
		--file FORMAT.SYS:apps/format/format_sys.bin:TOOL \
		--file DEFRAG.SYS:apps/defrag/defrag_sys.bin:TOOL \
		--file CONVERT.SYS:apps/convert/convert_sys.bin:TOOL \
		--file EDITSTAT.PAK:apps/bf64_edit/editstat.pak.bin:SYSTEM_PAK \
		--file SWREND.PAK:apps/bf64_3d/swrend.pak.bin:SYSTEM_PAK \
		--file GUIDE.HTM:html/guide.htm:HTML \
		--file ATLAS.HLP:help/atlas.hlp:SYSTEM_HELP

# -----------------------------------------------------------------------------
# Bootable OS & Setup Floppy Image (1.44 MB: Stage 1 + Stage 2 + BF64ATLAS.PKG)
# -----------------------------------------------------------------------------
images/bf64_pm32.img: boot.bin stage2.bin kernel.bin \
                      os/setup_sys.bin apps/setup2/setup2_sys.bin bf64atlas.pkg tools/build_img.py
	@mkdir -p images
	$(TOOL_IMG) os-img boot.bin stage2.bin kernel.bin $@ \
		--sys SETUP.SYS:os/setup_sys.bin:0:ROOT \
		--sys SETUP2.SYS:apps/setup2/setup2_sys.bin:1:SYSTEM \
		--sys BF64ATLAS.PKG:bf64atlas.pkg:1:SYSTEM

# -----------------------------------------------------------------------------
# External Dynamic .pak DLL & 32-bit Apps (kalloc + R_386_32 relocatable)
# -----------------------------------------------------------------------------
apps/bf64_edit/editstat.o: apps/bf64_edit/editstat.pak
	$(CC) $(CFLAGS) $(DEPFLAGS) -x c -c -o $@ $<

apps/bf64_edit/editstat.elf: apps/bf64_edit/editstat.o apps/dynpak.ld
	$(LD) $(LDFLAGS) --emit-relocs -T apps/dynpak.ld -o $@ $<

apps/bf64_edit/editstat.pak.bin: apps/bf64_edit/editstat.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-pak $< $@ 0x00000000 --reloc

apps/bf64_3d/swrend.o: apps/bf64_3d/swrend.pak
	$(CC) $(CFLAGS) -O2 $(DEPFLAGS) -x c -c -o $@ $<

apps/bf64_3d/swrend.elf: apps/bf64_3d/swrend.o apps/dynpak.ld
	$(LD) $(LDFLAGS) --emit-relocs -T apps/dynpak.ld -o $@ $<

apps/bf64_3d/swrend.pak.bin: apps/bf64_3d/swrend.elf tools/build_img.py
	$(OBJCOPY) -O binary $< $@
	$(TOOL_IMG) patch-pak $< $@ 0x00000000 --reloc

apps/%.o: apps/%.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

apps/%.elf: apps/%.o apps/app.ld
	$(LD) $(LDFLAGS) --emit-relocs -T apps/app.ld -o $@ $<

apps/%.bin: apps/%.elf
	$(OBJCOPY) -O binary $< $@

apps/bf64_edit.img: apps/bf64_edit/bf64_edit.elf apps/bf64_edit/bf64_edit.bin apps/bf64_edit/editstat.pak.bin tools/build_img.py
	$(TOOL_IMG) app-img apps/bf64_edit/bf64_edit.elf apps/bf64_edit/bf64_edit.bin "BF64 Editor" $@ \
		--load-addr 0x00000000 --reloc --pak apps/bf64_edit/editstat.pak.bin --pak-lba 64

apps/bf64_panic.img: apps/bf64_panic/bf64_panic.elf apps/bf64_panic/bf64_panic.bin tools/build_img.py
	$(TOOL_IMG) app-img apps/bf64_panic/bf64_panic.elf apps/bf64_panic/bf64_panic.bin "BF64 Panic" $@ \
		--load-addr 0x00000000 --reloc

apps/bf64_3d.img: apps/bf64_3d/bf64_3d.elf apps/bf64_3d/bf64_3d.bin apps/bf64_3d/swrend.pak.bin tools/build_img.py
	$(TOOL_IMG) app-img apps/bf64_3d/bf64_3d.elf apps/bf64_3d/bf64_3d.bin "BF64 3D Demo" $@ \
		--load-addr 0x00000000 --reloc --pak apps/bf64_3d/swrend.pak.bin --pak-lba 64

apps/bf64_snd.img: apps/bf64_snd/bf64_snd.elf apps/bf64_snd/bf64_snd.bin tools/build_img.py
	$(TOOL_IMG) app-img apps/bf64_snd/bf64_snd.elf apps/bf64_snd/bf64_snd.bin "BF64 Sound Test" $@ \
		--load-addr 0x00000000 --reloc

# -----------------------------------------------------------------------------
# Quality checks, image verification, host tests & cleanup
# -----------------------------------------------------------------------------
check: mbr_data.c rm16_data.c
	$(CC) $(STRICT_CFLAGS) -fsyntax-only \
		$(SRCS_K_C) os/os_sys.c os/terminal_sys.c os/setup_sys.c bf/bf_sys.c \
		$(TOOL_SYS_SRCS) apps/bf64_edit/bf64_edit.c apps/bf64_panic/bf64_panic.c apps/bf64_3d/bf64_3d.c apps/bf64_snd/bf64_snd.c
	$(CC) $(STRICT_CFLAGS) -x c -fsyntax-only $(PAKS) apps/bf64_edit/editstat.pak apps/bf64_3d/swrend.pak

verify: $(IMAGES) tools/build_img.py
	$(TOOL_IMG) verify --os images/bf64_pm32.img --app apps/bf64_edit.img --app apps/bf64_panic.img --app apps/bf64_3d.img --app apps/bf64_snd.img

test: images/bf64_pm32.img
	$(CC) $(HOST_CFLAGS) tests/test_atlas_step5_6.c $(HOST_FS_SRCS) -o tests/test_atlas_step5_6.out
	$(CC) $(HOST_CFLAGS) tests/test_debug_b3_0.c $(HOST_FS_SRCS) -o tests/test_debug_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_bf_sys_b3_0.c -o tests/test_bf_sys_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_basic_sys_b3_0.c -o tests/test_basic_sys_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_html_sys_b3_0.c -o tests/test_html_sys_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_help_sys_b3_0.c -o tests/test_help_sys_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_swrend_b3_0.c -o tests/test_swrend_b3_0.out
	$(CC) $(HOST_CFLAGS) tests/test_audio_b3_0.c -o tests/test_audio_b3_0.out
	$(CC) -O2 -Wall -Wextra -I. tests/test_setup_sys_b3_0.c -o tests/test_setup_sys_b3_0.out
	./tests/test_atlas_step5_6.out
	./tests/test_debug_b3_0.out
	./tests/test_bf_sys_b3_0.out
	./tests/test_basic_sys_b3_0.out
	./tests/test_html_sys_b3_0.out
	./tests/test_help_sys_b3_0.out
	./tests/test_swrend_b3_0.out
	./tests/test_audio_b3_0.out
	./tests/test_setup_sys_b3_0.out

rebuild:
	$(MAKE) clean
	$(MAKE) all

clean:
	rm -f *.o *.d *.bin *.elf \
	      pak/*.o pak/*.d $(PAK_LIB) \
	      os/*.o os/*.d os/*.elf os/*.bin \
	      bf/*.o bf/*.d bf/*.elf bf/*.bin \
	      apps/*.o apps/*.d apps/*.elf apps/*.bin apps/*.img \
	      apps/*/*.o apps/*/*.d apps/*/*.elf apps/*/*.bin \
	      help/atlas.hlp \
	      tests/*.out \
	      mbr_data.c rm16_data.c bf64atlas.pkg bf64_pm32.img images/bf64_pm32.img

-include $(DEPS)
