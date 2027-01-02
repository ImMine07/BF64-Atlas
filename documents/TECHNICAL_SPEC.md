# BF64 Atlas 운영체제 기술 명세서 (Technical Specification)

- **대상 시스템**: BF64 Atlas (`Build 2027.00023`)
- **아키텍처**: IA-32 (x86 32-bit Flat Protected Mode, Ring 0 + x87 FPU)
- **소스 경로**: `sources/`

---

## 1. 시스템 개요

**BF64 Atlas**는 32비트 플랫 보호 모드 기반의 모듈형 독립 운영체제로, 다음 핵심 서브시스템을 통합 제공합니다.

1. **고메모리 커널 로더 & 3계층 모듈 아키텍처 (`SYS1` ABI v2 / `ATLS` + `PKG1`)**: 4섹터 Unreal Mode `Stage 2` 로더로 `C:\SYSTEM\KERNEL.SYS`를 확장 RAM `0x00100000+`(최대 14 MB)에 동적 적재합니다. 커널은 `OS.SYS (TID 1)`를 기동하고, `OS.SYS`가 `TERMINAL.SYS (TERM#1..#4)`와 `C:\TOOL\*.SYS` 시스템 응용 프로그램 11종을 중계(`OsServiceApi`)합니다.
2. **E820 확장 RAM 동적 힙 (`kheap`) & `R_386_32` 재배치 로더**: `INT 15h E820` 기반 최대 ~3.5 GB 가용 RAM 동적 힙(`kalloc`/`kzalloc`/`krealloc`/`kfree_by_owner`, 15–16 MB ISA 홀 및 PCI MMIO 홀 보호)과 `SYS1`/`BF64APP1`/`PAK1` 다중 인스턴스 동시 실행을 지원합니다.
3. **250 Hz PIT + `6:4:1` Stride 공정 스케줄러 · 유휴 `HLT` 절전 · OS Watchdog · `BG_CACHE`**: `4 ms` 균일 타임슬라이스, 정수 Stride(`SCHED_STRIDE_SCALE = 1200`), 대기 태스크 `TASK_WAIT` 슬립 및 이벤트 기상, 5초 무응답 감지 대화상자, 비동기 디렉터리 선행 캐싱/쓰기/플러시 워커(`BG_CACHE`)를 제공합니다.
4. **3단계 권한(`KERN > SYS > USR`), `IN-USE` 보호, `RO`/`RW` 볼륨, `RAMDISK (AR:–ZR:)` & BFFS v1**: 계층형 디렉터리, 영구 `PATH`, `C:\SYSTEM\APPS.DB`, FNV-1a 선택적 복구, `HW-RO`/`SW-RO`(`VOL`), 비정상 종료 상태 영속 기록(`0x70`)을 지원합니다.
5. **오디오 드라이버 (`audio.pak`), 공식 640×480 VGA (`vga12.pak`), 320×200 VGA (`vga256.pak`) & PS/2 마우스 (`IRQ 12`)**: Intel ICH AC'97(PCI) + Sound Blaster 16(ISA) 커널 오디오 드라이버, Real-Mode BIOS `INT 10h` 기반 Mode 13h/12h 그래픽 드라이버(`blit_linear` 포함), IntelliMouse 4바이트 휠 PS/2 마우스 드라이버를 포함합니다.
6. **현대적 3D 소프트웨어 렌더러 (`SWREND.PAK` ABI v7) & 통합 런타임**: 16.16 고정소수점 MVP+Viewport+동적 렌더 스케일+순수 메시 이진 BVH 하이브리드 RTX 엔진(`set_rtx_refl` 반사광 감쇠 제어), `BASIC.SYS`(QBasic 1.1 + 640×480 Mode 12h + `audio.pak` 연동 + `.BSC` v6), `BF.SYS`(3-Pass IR + `.BFC`), `HTML.SYS`, `HELP.SYS` + `ATLAS.HLP`(`BHP1` 20챕터).

---

## 2. 부트 시퀀스, `BFVR` 스탬프 & `BootInfo`

```text
[Floppy Boot: boot.S @ 0x7C00]              [HDD Dual-Mode MBR: mbr.S @ 0x7C00]
  - bf64exec + 0xAA55                         - 활성 파티션 1 검사 ("BFFS" -> FAT 체인)
  - Stage 2 (4 sectors) -> 0x7E00             - Stage 2 (4 sectors) -> 0x7E00
               \                                    /
                +------> [Stage 2: stage2.S @ 0x7E00 (2 KB)]
                           1. [Real Mode Check] (CPU/BIOS/A20/E820 RAM)
                           2. Unreal Mode로 KERNEL.SYS -> 0x00100000+ 동적 적재
                           3. BootInfo 기록 @ 0x00000500 (20 B)
                           4. Flat 4 GB GDT 로드, CR0.PE=1, far jmp -> 0x00100000
                                         |
                                         v
                         [Kernel Entry: entry.S @ 0x00100000]
                           - .rodata.bf64_ver: "BFVR" v3.0 Build 2027.00023
                           - .bss 0 초기화 (__bss_start..__bss_end)
                           - kernel_main(BootInfo *) 호출
                                         |
                                         v
                         [Kernel Main: kernel.c]
                           1. x87 FPU 활성화, idt_init(), kheap_init_from_bootinfo()
                           2. sched_init(), kbd_flush(), mouse_init(), audio_init(), ata_init()
                           3. fs_inuse_init(), pak_registry_init() (정적 .pak 13종)
                           4. VGA 640x480 부팅 스크린 + POST -> Floppy: SETUP.SYS / HDD: SETUP2.SYS or OS.SYS
```

### `Bf64VerStamp` (`.rodata.bf64_ver`, 16 B)
| 오프셋 | 크기 | 필드 | 설명 |
| :---: | :---: | :--- | :--- |
| `+0x00` | 4 B | `magic` | `"BFVR"` (`0x52564642`) |
| `+0x04` | 2 B | `major` / `minor` | 주 버전 / 부 버전 (`3` / `0`) |
| `+0x08` | 2 B | `build_year` | 빌드 연도 (`2027`) |
| `+0x0A` | 4 B | `build_seq` | 5자리 빌드 시퀀스 (`2027.00023`, `all`/`rebuild` 시 자동 증가) |

### `BootInfo` (`0x00000500`, 20 B)
| 오프셋 | 크기 | 필드 | 설명 |
| :---: | :---: | :--- | :--- |
| `+0x00` | 1 B | `boot_drive` | BIOS 부트 드라이브 (`0x00`/`0x01`=FDD, `0x80`=HDD0) |
| `+0x04` | 4 B | `conv_ram_kb` | `INT 12h` 기본 메모리 (KB) |
| `+0x08` | 4 B | `ext_ram_kb` | `INT 15h E801h/88h` 확장 메모리 (KB) |
| `+0x0C` | 4 B | `e820_base` | `INT 15h E820` 최대 가용 영역 시작 주소 |
| `+0x10` | 4 B | `e820_size` | `INT 15h E820` 최대 가용 영역 크기 (최대 32비트) |

---

## 3. 32비트 플랫 메모리 맵 & `ATLS` / `PKG1` 페이로드

- **고메모리 커널**: `0x00100000 .. __bss_end` (`kernel.bin` 251 섹터, 상한 `14 MB`, 32 KB 정렬 오디오 DMA 버퍼 포함).
- **동적 힙 (`kheap`)**: `align4K(__bss_end)`부터 E820 가용 RAM 끝까지 (15–16 MB ISA 홀 및 PCI MMIO 영역 자동 회피).
- **고정 저메모리 슬롯**: `OS.SYS` (`0x0003C000`, 16 KB), `TERMINAL.SYS` (`0x00040000`, 48 KB), `BF.SYS` (`0x0004C000`, 48 KB), 레거시 동적 `PAK` (`0x00058000`, 64 KB), 레거시 `BF64APP` (`0x00068000`, 112 KB).
- **`ATLS` 페이로드 (`sources/images/bf64_pm32.img`, LBA 256)**:
  - `ATLS[0]`: `/SETUP.SYS` (1단계 텍스트 설치)
  - `ATLS[1]`: `/SYSTEM/SETUP2.SYS` (2단계 VGA GUI 설치·오프라인 업데이트·유지보수)
  - `ATLS[2]`: `/SYSTEM/BF64ATLAS.PKG` (`PKG1` LZSS 압축 + FNV-1a 검증, **17개 파일**):
    - `/SYSTEM/OS.SYS`, `/SYSTEM/TERMINAL.SYS`, `/TOOL/BF.SYS`, `/TOOL/BASIC.SYS`, `/TOOL/HTML.SYS`, `/TOOL/EDIT.SYS`, `/TOOL/FM.SYS`, `/TOOL/TASK.SYS`, `/TOOL/HELP.SYS`, `/TOOL/SETTINGS.SYS`, `/TOOL/FORMAT.SYS`, `/TOOL/DEFRAG.SYS`, `/TOOL/CONVERT.SYS`, `/SYSTEM/PAK/EDITSTAT.PAK`, `/SYSTEM/PAK/SWREND.PAK`, `/HTML/GUIDE.HTM`, `/SYSTEM/HELP/ATLAS.HLP` (`BHP1` 20챕터).

---

## 4. 멀티태스킹, Stride 스케줄러, 유휴 절전 & Watchdog

- **PIT 250 Hz (`SCHED_HZ = 250U`, 4 ms/tick)**, **최대 16 TCB**, **32 KB 태스크 스택** (`TASK_STACK_BYTES = 32768`).
- **Stride (`vruntime`) 공정 스케줄러 (`SCHED_STRIDE_SCALE = 1200U`)**:
  - 모든 태스크에 균일 `1 tick (4 ms)` 퀀텀을 부여하고, 우선순위별 정수 Stride로 정확히 **`6 : 4 : 1`** CPU 지분을 보장합니다.
    - `priority 0` (시스템/터미널): `stride = 200` (가중치 `6`)
    - `priority 1` (포그라운드 앱): `stride = 300` (가중치 `4`)
    - `priority 2` (`BG_CACHE` / 백그라운드 `.BF`): `stride = 1200` (가중치 `1`)
  - `sched_yield()` 호출 시 `stride >> 1` 반-스트라이드를 과금하여 자발적 양보 시에도 공정성을 유지합니다.
- **유휴 슬립/웨이크 (`TASK_WAIT` → `KERNEL.SYS` `HLT`)**:
  - `sched_sleep_ticks(ticks)`로 대기 태스크를 `TASK_WAIT`로 전환하고, `sched_irq0_tick()`(타이머 만료) 또는 `sched_wake_tid()`/`sched_wake_vt()`(키보드·마우스·`BG_CACHE` 이벤트)로 즉시 기상시킵니다.
  - 실행 가능한 태스크가 없으면 `TID 0 (KERNEL.SYS)`이 `HLT` 명령을 실행해 CPU 유휴 부하를 최소화합니다.
- **OS Watchdog**: `PRIV_USER` 태스크가 `SCHED_HANG_TICKS`(5초 = 1,250틱) 이상 `sched_heartbeat()` 없이 CPU를 점유하면 `OS.SYS`가 `Not Responding` 대화상자(종료+메모리 회수 또는 +5초 대기)를 표시합니다.
- **3단계 권한**: `PRIV_KERNEL (2) > PRIV_SYSTEM (1) > PRIV_USER (0)`.

---

## 5. 오디오 · 입력 · 그래픽 · 스토리지 드라이버

- **오디오 드라이버 (`audio.c`, `audio.pak`)**:
  - **Intel ICH AC'97 (PCI 우선 감지)**: PCI Bus `0..7` 스캔(Class `0x04`/`0x01`), Bus Master DMA + BDL(32 KB 정렬 버퍼), Primary Codec Ready 대기 및 Warm Reset 폴백, Powerdown 해제, Master/HP/Mono/PCM 언뮤트, VRA 미지원 고정 48 kHz 코덱용 선형 보간 리샘플러, 완료 시 `BUP` 무음 출력.
  - **Sound Blaster 16 (ISA 자동 폴백)**: 베이스 포트 `0x220`/`0x240`/`0x260` 프로브, DSP v4.xx 네이티브 5비트 믹서(`0x30..0x33`) 및 ISA DMA Ch1(64 KB 경계 안전).
  - **합성 품질**: 정밀 Bresenham 위상 누산기(고음 피치 오차 0%), AC'97/SB16 양측 3 ms 안티팝 페이드 인/아웃 엔벨로프.
- **PS/2 키보드 (`kbd.c`)**: 8-슬롯 VT 키 링(`VC_KEY_RING_SIZE = 8`), 키 해제 시 동일 키 큐 제거(`vc_purge_key`), 리피트 상한(`<= 2`), `kbd_flush()` 중 홀드 키 억제(`s_suppress[256]`), `Alt+F1..F4` VT 전환, `Ctrl+Alt+Del`(`0x0199`) 강제 중단.
- **PS/2 마우스 (`mouse.c`, `isr.S::irq12_stub`, `mouse.pak`)**:
  - i8042 AUX(`0xA8`) 활성화, IRQ 12(IDT `0x2C`, PIC 마스크 `0xFA`/`0xEF`), 표준 3바이트 + IntelliMouse 4바이트 스크롤 휠 자동 감지, 동기화 비트(`0x08`) 검증, 입력 시 `sched_wake_vt()` 즉시 기상.
- **VGA 드라이버 (`vga.c`)**:
  - 4-VT 80×25 텍스트 모드(`vga.pak`), `rm16_tramp.S` Mode 2 BIOS `INT 10h` 전환.
  - Mode 13h (`320×200×256`, `vga256.pak`): 더블 버퍼, 256색 DAC, 그래픽 프리미티브.
  - Mode 12h (`640×480×16`, `vga12.pak`): 4-플레인 백버퍼, `getpx`/`line`/`box`/`circle`/`paint`/`draw_text`/`set_pal`, 고속 리니어→플래너 `blit_linear()`, `sched_lock()` 기반 플립(PIT IRQ0 틱 유실 방지).
- **스토리지 (`ata.c`, `fdc.c`, `fs_bffs.c`)**:
  - `A:`/`B:` 82077AA FDC(ISA DMA Ch2 9 KB 풀트랙 캐시, `ST3 bit 6` `HW-RO` 감지, 미디어 교체 핫플러그), `C:`..`Z:` IDE PIO / SATA AHCI DMA, `AR:`–`ZR:` RAMDISK 미러링.
  - `BG_CACHE` 백그라운드 워커(`fs_bg_prefetch_dir`, `fs_bg_request_flush`, `fs_bg_write_file`, `fs_bg_cache_stats`).

---

## 6. BFFS v1, `APPS.DB` & `BHP1` `.HLP` 패키지 포맷

- **BFFS v1 슈퍼블록 확장**:
  - `+0x05` `vm_opt_mode`, `+0x06` `shell_mode`, `+0x07` `flags`(`0x01` Unified, `0x02` `SW-RO`), `+0x08` `basic_opt_mode`.
  - `+0x70` `shutdown_state`(`CLEAN`/`DIRTY_POWER`/`DIRTY_OS_KILL`/`DIRTY_OS_FAULT`/`DIRTY_PANIC`).
  - `+0x80` 영구 `PATH` 문자열(기본 `C:\TOOL;C:\SYSTEM`).
- **디렉터리 속성 & 보호**: `BFFS_ATTR_USER (0x01)`, `BFFS_ATTR_SYS (0x02)`, `BFFS_ATTR_DIR (0x04)`, `BFFS_ATTR_KERN (0x08)`. `s_inuse[32]`로 실행·로드 중인 파일/폴더의 수정 및 삭제를 차단합니다.
- **`C:\SYSTEM\APPS.DB`**: 매직 `"APDB"` v1, 기본 시스템 응용 프로그램 11종 자동 등록 및 확장자 연결(`.BF`, `.BAS`, `.HTM`, `.HTML`, `.HLP`, `.TXT`).
- **`BHP1` `.HLP` 도움말 패키지 (`C:\SYSTEM\HELP\ATLAS.HLP`)**:
  - `HlpPkgHeader` (`"BHP1"`, v1, `topic_count`, `title[48]`) + `HlpTopicEntry[topic_count]` (`topic[16]`, `title[24]`, `offset`, `length`) + UTF-8 HTML 본문.

---

## 7. 하이브리드 `.pak` 레지스트리 (`0x00000600`) & `SWREND.PAK` ABI v7

> 각 `.pak`의 전체 구조체 정의와 바로 사용 가능한 C 예제 코드는 [PAK_API.md](PAK_API.md)를 참고하세요.

### 7.1 커널 정적 팩 (13종)
| 등록 이름 | 플래그 | 주요 제공 API (`pak/pak_abi.h`) |
| :--- | :--- | :--- |
| `tui.pak` | `STATIC` | `draw_base`, `draw_dialog`, `draw_menu_row`, `draw_2opt`, `confirm_window`, `notice`, `wait_yn`, 100단계 진행률 바 |
| `vga.pak` | `STATIC` | `cursor_enable`, `cursor_set`, `fill_rect`, `draw_box`, `print_at`, `print_center`, `shell_putchar/puts` |
| `vga256.pak` | `STATIC` | Mode 13h `enter`/`leave`/`clear`/`flip`/`putpx`/`line`/`box`/`circle`/`paint`/`draw_text`/`set_pal`/`backbuf` |
| `vga12.pak` | `STATIC` | Mode 12h `enter`/`leave`/`clear`/`flip`/`putpx`/`getpx`/`hline`/`fill_rect`/`line`/`box`/`circle`/`paint`/`draw_text`/`set_pal`/`blit_linear`/`font_8x16` |
| `audio.pak` | `STATIC` | `device_type`, `device_name`, `set_volume`, `get_volume`, `play_pcm`, `tone`, `stop`, `is_playing` |
| `kbd.pak` | `STATIC` | `getkey`, `check_esc`, `flush`, `try_getkey` (비블로킹 키 폴링) |
| `mouse.pak` | `STATIC` | `is_present`, `set_bounds`, `poll`, `draw_cursor_gfx` |
| `memstr.pak` | `STATIC` | `memset`, `memcpy`, `memcmp`, `strlen`, `toupper`, `strcasecmp`, `u32_to_str`, `sb_*` |
| `fs.pak` | `STATIC` | `letter_to_dev_id`, `dev_id_to_letter`, `blk_read`, `read_raw_sector` |
| `timing.pak` | `STATIC` | `delay_ms`, `get_ticks`, `tick_hz` |
| `endian.pak` | `STATIC` | `rd16`, `rd32`, `wr16`, `wr32` |
| `bfutil.pak` | `STATIC` | `is_bf_op`, `has_bf_op`, `read_input_char`, `exec_bf` |
| `kheap.pak` | `STATIC` | `alloc`, `zalloc`, `realloc`, `free`, `free_by_owner`, `stats`, `owner_bytes` |

### 7.2 동적 3D 렌더러 (`C:\SYSTEM\PAK\SWREND.PAK`, ABI v7)
- **순수 정수 16.16 고정소수점**: x87 FPU 및 libgcc 64비트 나눗셈(`__divdi3`) 미사용, `vga12.pak`(640×480 + 4×4 Bayer 디더링) 및 `vga256.pak`(320×200) 자동 타겟 감지.
- **표준 MVP + Viewport 파이프라인**: `mat4_perspective()`, `mat4_lookat()`, `set_proj()`, `set_viewport()`, `get_info()`, `clear_depth()`, `draw_line3d()`.
- **셰이딩 & 머티리얼 & 동적 해상도**: 16픽셀 분할 원근 보정 텍스처(`SWREND_FLAG_PERSP`), Blinn-Phong 스페큘러 + `SwMaterial`(`SWREND_FLAG_SPECULAR`), 독립 깊이 쓰기 마스크(`SWREND_FLAG_ZWRITE`), 디더링 토글(`SWREND_FLAG_DITHER`), 동적 3D 렌더 해상도 스케일링(`set_render_scale(1|2|4)`).
- **순수 메시 기반 이진 BVH 하이브리드 RTX (`SWREND_FLAG_RTX`, `set_rtx_params()`, `set_rtx_refl()`)**: 합성 배경·바닥 없이 `draw_mesh()` 삼각형(최대 2,560개)만으로 이진 BVH(최대 160노드)와 `1/z` 원근 정확 Z-버퍼·255슬롯 무양자화 법선 팔레트를 구축해 월드 고정 그림자 및 프로그램 제어 반사광 감쇠(`SwRtxReflParams`) 1-바운스 거울 반사를 수행.

---

## 8. 빌드 및 검증 기준

- **명령**: `make -C sources rebuild && make -C sources verify && make -C sources check && make -C sources test`
- **디스크 이미지 검증 (`verify`)**: 5종 이미지(`images/bf64_pm32.img`, `apps/bf64_edit.img`, `apps/bf64_panic.img`, `apps/bf64_3d.img`, `apps/bf64_snd.img`) 전수 무결성 검증.
- **정적 분석 (`check`)**: `-Wall -Wextra -Wundef -Wshadow -Wstrict-prototypes -Wlogical-op -Wduplicated-cond -Wduplicated-branches -Wnull-dereference` 무경고 통과.
- **회귀 검증 (`test`)**: 9개 호스트 단위 테스트 스위트(커널/스케줄러/마우스/RAMDISK, 디버그 회귀, `BF`, `BASIC`, `HTML`, `HELP`, `SWREND` ABI v7, `AUDIO`, `SETUP`) 전원 통과 및 메모리 누수 0 B 보장.
