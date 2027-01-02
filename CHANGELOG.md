# Changelog

**BF64 Atlas**의 주요 변경 이력을 기록합니다.

---

## [BF64 Atlas Update] - 2027-01-02 (Build 2027.00023)

### Added
- **커널 통합 오디오 드라이버 (`audio.pak` — Intel ICH AC'97 PCI & Sound Blaster 16 ISA)**:
  - 부팅 시(`audio_init()`) **Intel ICH AC'97**(PCI Bus `0..7`, Bus Master DMA + BDL, VRA/48 kHz 자동 보간) → **Sound Blaster 16**(ISA `0x220`/`0x240`/`0x260`, DSP v4.xx 5비트 믹서 + ISA DMA Ch1) → PC Speaker 순으로 자동 감지해 정적 팩 `"audio.pak"`(`AudioPakApi`)으로 노출 (`sources/audio.c`, `sources/tests/test_audio_b3_0.c`).
  - 32 KB 정적 정렬 DMA 버퍼(단발 ~1.48초 @ 22050 Hz, 힙 누수 0), 정밀 Bresenham 위상 누산기, 3 ms 안티팝 페이드 인/아웃 엔벨로프 및 마스터 볼륨 제어 지원.
- **사운드 드라이버 테스트 앱 (`sources/apps/bf64_snd/bf64_snd.c` → `sources/apps/bf64_snd.img`)**:
  - 감지된 오디오 장치·DMA 상태·볼륨/음소거 제어, 항목별 `[PASS]`/`[FAIL]` 판정, 전체 자동 실행(`A`) 및 10종 사운드/PCM/PC 스피커 비교 테스트 제공.
- **OS 및 `BASIC.SYS` 공식 640×480 (VGA Mode 12h) & 오디오 드라이버 통합**:
  - `vga12.pak`(`Vga12PakApi`)에 `getpx`, `line`, `box`, `circle`, `paint`, `draw_text`, `set_pal`, `blit_linear` 프리미티브 추가.
  - `BASIC.SYS`에서 `SCREEN 12`, `SCREEN 11`, `SCREEN _NEWIMAGE(640, 480, 12)` 실행 시 네이티브 640×480 16색(`vga12.pak`) 렌더링 지원 (`80×30` 8×16 텍스트, `GET`/`PUT`, `VIEW`/`WINDOW`/`PMAP`, `DEF SEG = &HA000`).
  - `BASIC.SYS` `BEEP`/`SOUND`/`PLAY`를 `audio.pak`에 연동하고 `_SNDVOL`, `_SNDSTOP`, `_SNDDEV$`, `_SNDTYPE` 명령·함수 추가.
- **현대적 3D 소프트웨어 렌더러 & 하이브리드 RTX (`SWREND.PAK` ABI v7)**:
  - 100% 16.16 정수 고정소수점 연산 기반 OpenGL/Direct3D 스타일 MVP + Viewport 파이프라인(`mat4_perspective()`, `mat4_lookat()`, `set_proj()`, `set_viewport()`, `get_info()`, `clear_depth()`, `draw_line3d()`), 원근 보정 텍스처(`SWREND_FLAG_PERSP`), Blinn-Phong 스페큘러(`SWREND_FLAG_SPECULAR`, `SwMaterial`), 독립 Z-Write 마스크, 4×4 Bayer 디더링 지원 (`sources/apps/bf64_3d/{swrend_abi.h,swrend.pak}`, `sources/tests/test_swrend_b3_0.c`).
  - **동적 3D 렌더 해상도 스케일링(`set_render_scale(1|2|4)`)**: 내부 해상도를 `640×480` / `320×240` / `160×120`으로 실시간 전환하며 풀해상도 HUD 선명도를 유지.
  - **순수 메시 기반 이진 BVH 하이브리드 RTX(`SWREND_FLAG_RTX`, `set_rtx_params()`, `set_rtx_refl()`)**: 월드 공간 고정 광원, `1/z` 원근 정확 스캔라인 깊이, 255슬롯 무양자화 표면 법선 팔레트, 깊이 인식 블록 스플랫, 프로그램 제어 반사광 감쇠(`SwRtxReflParams`)로 실제 메시 간 그림자·거울 반사 구현 (`BF64ATLAS.PKG`에 `C:\SYSTEM\PAK\SWREND.PAK`로 기본 배포).
  - 640×480 Mode 12h(`vga12->blit_linear()`) 및 320×200 Mode 13h 자동 감지 지원.
- **640×480 인터랙티브 3D 데모 앱 (`sources/apps/bf64_3d/bf64_3d.c` → `sources/apps/bf64_3d.img`) & 비블로킹 키보드 API**:
  - `kbd.pak`에 비블로킹 `try_getkey()` 추가.
  - 6종 3D 씬(텍스처 중세 성, 대검+보물상자, 2,080삼각형 하이폴리 황금 성배, 토러스, UV 구, 멀티 오브젝트 궤도) + 데모 자체 8×8 반사 바닥 메시, 키보드 자유 카메라(`WASD`/`Q`/`E`/화살표/`IJKL`/`C`), 애니메이션 일시정지(`Space`/`P`), 마우스 클릭 가능 HUD 버튼(`ANIM`, `RTX`, `RES`), 반사광 감쇠 프리셋(`G`), 실시간 FPS/ms 표시기 제공.
- **공식 PAK API 레퍼런스, 버그 트래커 및 빌드 자동화**:
  - 정적 팩 13종·동적 팩(`swrend.pak`, `editstat.pak`) 전체 시그니처와 C 예제를 수록한 `documents/PAK_API.md` 및 `BUG_LIST.md` 신설.
  - `build_img.py bump-build` 및 `Makefile` 자동 빌드 번호 증가(`NO_BUMP=1`로 생략 가능) 추가.

### Changed
- **`sources/apps/` 앱별 디렉터리 구조화 & 부팅 이미지 경로 분리**:
  - 모든 시스템 도구·외부 앱·동적 `.pak` 소스를 `sources/apps/<app>/` 하위 폴더로 분류하고, OS 부팅 플로피 이미지 출력 경로를 `sources/images/bf64_pm32.img`로 분리.
- **HTML 뷰어(`HTML.SYS`), 내장 도움말(`ATLAS.HLP`) 및 공식 문서 현행화**:
  - `HTML.SYS`와 예제 문서(`sources/html/guide.htm`), 내장 20챕터 도움말(`sources/help/*.htm`), `README.md` 및 `documents/*.md`를 640×480 VGA 해상도와 `audio.pak`/`swrend.pak`/`BASIC.SYS` 확장 사양에 맞게 일괄 갱신.

### Fixed
- **VGA Mode 12h 플립 시 PIT 타이머 틱 누락 수정 (`sources/vga.c`)**:
  - `vga12_flip()`의 153.6 KB 플래너 VRAM 전송 구간에서 인터럽트를 차단하던 `vga_irq_save()`(`cli`)를 `sched_lock()`/`sched_unlock()`으로 교체해 250 Hz PIT IRQ0(`g_ticks`) 누락 및 타이밍·FPS 왜곡 해소.
- **`BASIC.SYS` 사운드 및 에디터 버그 수정 (`BUG-001` ~ `BUG-006`)**:
  - `bas_pc_speaker()`와 `k_delay_ms()`의 PIT Ch2/포트 `0x61` 충돌 해결(PIT Ch0 커널 틱 대기로 전환), `SOUND 32767` 무음 대기, `PLAY` 상태 유지 및 `MN`/`ML`/`MS` 아티큘레이션 지원, `SCREEN 12` → `SCREEN 0` 복귀 시 커서 상태 초기화.
  - 에디터 줄별 동적 메모리 할당 전환(512바이트 줄 절단 제거), CR 단독(`\r`) 줄바꿈 지원, 임베디드 `\0` 치환, OOM 시 무경고 부분 로드 방지.
- **OS 코어 및 파일시스템 감사 버그 수정 (`BUG-011` ~ `BUG-018`)**:
  - `exec_bffs_app_file()` BFFS 파일 크기 오프셋 수정(`ent + 48` → `ent + 0x08`), `vga_cur_vc()`의 `vt == 0xFFU` OOB 접근 수정, `UNINSTALL` 시 설치 바이너리 및 빈 `\APPS\<NAME>` 폴더 정리.
  - `fs_move_file()` 동일 파일 이동 시 원본 삭제 방지 및 권한 선검사, `fs_copy_file()` 동적 버퍼 확장(최대 4 MB), `R_386_32`/`PKG1` 32비트 오버플로우 차단, `CONVERT C:` 버퍼 중첩·지연 VT `parent_tid`·`BG_CACHE` 0바이트 쓰기 드롭 수정.

---

## [BF64 Atlas Release] - 2026-12-31 (Build 2026.00107 ~ 2026.00127)

### Added & Changed
- **브랜딩 통일 (`BF64 Atlas`, Build 2026.00124 ~ 2026.00127)**: OS 전역(부트 스크린, 셸 배너, `VER`, `SYSINFO`, `SETTINGS`, `SETUP`, `SETUP2`, 20챕터 `ATLAS.HLP` 매뉴얼, 예제 HTML)에서 베타/버전 접미사(`b3.0` / `3.0`)를 제거하고 **`BF64 Atlas`** 및 5자리 빌드 번호(`Build 2026.00127`)로 통일.
- **VGA Mode 12h 그래픽 부팅 스크린 (Build 2026.00125 ~ 2026.00127, `sources/kernel.c`)**: 부팅 시 640×480 16색 미니멀 타이포그래피 부팅 화면(3배 확대 `BF64 ATLAS` 워드마크, 실시간 POST 진행바)을 표시하며 `ESC`/`Tab` 키로 상세 텍스트 POST로 즉시 전환 가능.
- **2단계 설치 · `BF64ATLAS.PKG` LZSS 압축 패키지 · 2회 재부팅 오프라인 업데이트 · `RUN A:` 유지보수 (Build 2026.00117 ~ 2026.00123, `sources/apps/setup2_sys.c`, `sources/os/setup_sys.c`, `sources/fs_sysmod.c`, `sources/fs_bffs.c`, `sources/kernel.c`, `sources/tools/build_img.py`, `sources/Makefile`)**:
  - 16개 OS 모듈·도구·매뉴얼을 `PKG1` LZSS 압축 패키지(`BF64ATLAS.PKG`, 60% 압축률, FNV-1a 검증)로 통합.
  - 1단계 텍스트 설치에 MIT 라이선스 동의 화면 추가, 2단계 VGA GUI(`SETUP2.SYS`)에서 패키지 해제와 4장 인터랙티브 OS 투어 동시 진행 + 터미널 색상 개인화(5종 프리셋 + BG 8색 / FG 16색 + 실시간 미리보기) + 시스템 옵션 설정 후 재부팅 없이 즉시 OS 진입.
  - 업데이트 시 1단계 패키지 스테이징(`setup_stage = 3`) → 1차 재부팅 VGA 오프라인 적용 → 2차 재부팅으로 안전하게 반영.
  - `RUN A:` / `RUN B:` 실행 시 플로피의 최신 `SETUP2.SYS`를 우선 로드하고 버전 비교에 따라 `[1] Repair / Update / Unavailable` 및 `[2] Remove BF64 Atlas`(확인창 포함)를 제공.
  - `Makefile` `DEPS`에 모든 `apps/*_sys.d`를 포함해 헤더/빌드 번호 변경 시 전 도구 바이너리가 누락 없이 재빌드되도록 수정.
- **터미널 색상 커스터마이저 & 기본 그래픽 모드 Full Frame Copy (Build 2026.00116 ~ 2026.00117, `sources/vga.c`, `sources/fs_bffs.c`, `sources/apps/settings_sys.c`)**: `g_shell_attr` BFFS 슈퍼블록(`0x102`) 영구 저장 및 `SETTINGS.SYS` 색상 설정 UI, VGA Mode 12h 기본 블릿 모드 `Full Frame Copy` 적용.
- **ISA DMA Ch2 9 KB 풀트랙 FDD 읽기 & 범용 `RAMDISK (AR:–ZR:)` (Build 2026.00112 ~ 2026.00115, `sources/fdc.c`, `sources/fs_bffs.c`, `sources/kernel.c`)**: `RAMDISK A A` → `AR:`, `RAMDISK Z Z` → `ZR:` 독립 RAM 디스크 마운트(진행바·`UNMOUNT`) 지원.
- **터미널 편의 기능 · `DATE`/`TIME` (CMOS RTC) · 워치독 화면 복귀 · 전반 어문 다듬기 (Build 2026.00107 ~ 2026.00111)**: 명령 히스토리, `DATE`/`TIME`, VGA 모드 워치독 복귀 시 원래 프레임버퍼 복원.

---

## [Development Milestone] - 2026-12-30 ("Atlas", Build 2026.00025 ~ 2026.00106)

> 초기 개발 버전(`b2.3`, Build 2026.00025 ~ 2026.00038)의 변경사항이 통합되었으며, **Phase 1 ~ 10.4 전체 로드맵이 완료**되었습니다.

### Added (신규 기능)
- **Phase 10.4 — PS/2 마우스 드라이버 (`IRQ 12` · `mouse.pak`) & 유휴 CPU 슬립 (`TASK_WAIT`/`hlt`) (Build 2026.00106, `sources/mouse.c`, `sources/isr.S`, `sources/sched.c`, `sources/kbd.c`, `sources/fs_bffs.c`, `sources/kernel.c`, `sources/pak/pak_abi.h`, `sources/pak/pakreg.pak`, `sources/apps/{html_core.h,html_sys.c,help_sys.c,fm_sys.c,task_sys.c}`, `sources/tests/test_atlas_step5_6.c`)**
  - **유휴 CPU 로드 절감**: `sched_sleep_ticks()`, `sched_wake_tid()`, `sched_wake_vt()` 및 `sched_irq0_tick()` 타이머 기상 스윕 구현. `OS.SYS`, `kbd_getkey()`, `BG_CACHE`, `TASK.SYS`, `FM.SYS`, `HTML.SYS`, `HELP.SYS`가 대기 중 `TASK_WAIT`로 진입해 유휴 시 `KERNEL.SYS (TID 0)`가 `hlt`를 실행.
  - **PS/2 마우스 드라이버 (`IRQ 12`, 벡터 `0x2C`)**: i8042 AUX 초기화, 3바이트 패킷 + IntelliMouse 4바이트 휠 자동 감지, `irq12_stub`(Slave+Master PIC EOI), `"mouse.pak"` 정적 팩 등록 및 이동/클릭/휠 시 활성 VT 즉시 기상.
  - **듀얼 모드 앱 연동**: `HTML.SYS`/`HELP.SYS`에 10×14 그래픽 화살표 커서·링크/TOC 클릭·우클릭 뒤로가기·휠 스무스 스크롤 적용, `FM.SYS`/`TASK.SYS`에 80×25 포인터·클릭 선택/열기·휠 스크롤 적용 (마우스 미연결 시 키보드 100% 폴백).
  - 호스트 단위 테스트 `[14]`(유휴 슬립/웨이크) 및 `[15]`(3바이트/4바이트 IntelliMouse 패킷 디코딩) 추가.
- **250 Hz PIT + Stride (`vruntime`) `6:4:1` 공정 스케줄러 (Build 2026.00104 ~ 2026.00105, `sources/sched.c`, `sources/bf64.h`, `sources/fs_bffs.c`, `sources/apps/task_sys.c`, `sources/tests/test_atlas_step5_6.c`)**
  - PIT 타이머 주파수를 `100 Hz → 250 Hz` (`4 ms` 균일 퀀텀)로 상향하고 `SCHED_HZ = 250U` 기준으로 업타임·Watchdog·`TASK.SYS` 갱신 주기 통일.
  - `SCHED_STRIDE_SCALE = 1200U` 기반 정수 Stride(`200 / 300 / 1200` = 정확히 `6 : 4 : 1`) 공정 스케줄러 구현, `BG_CACHE` 우선순위 `2` 조정 및 `sched_yield()` 반-스트라이드 과금 적용 (`[13]` 단위 테스트 검증).
- **응답성 · 키보드 큐 정비 & `BG_CACHE` 백그라운드 워커 확산 (Build 2026.00102 ~ 2026.00103, `sources/kbd.c`, `sources/tui.c`, `sources/fs_bffs.c`, `sources/kernel.c`, `sources/sys_abi.h`, `sources/basic/bas_comp.c`, `sources/apps/{fm_sys.c,task_sys.c,html_sys.c,help_sys.c}`)**
  - `VC_KEY_RING_SIZE` `32 → 8` 축소, Break-code 큐 정리(`vc_purge_key`), 리피트 캡(`<= 2`), `kbd_flush()` 홀드 키 억제(`s_suppress[256]`)로 로드 직후 유령 키 입력 제거.
  - `tui_update_bar` 100단계 반블록 + 라이브 스피너 + 하트비트/양보 개선, `BG_CACHE` 백그라운드 워커(`fs_bg_prefetch_dir`, `fs_bg_request_flush`, `fs_bg_write_file`, `fs_bg_cache_stats`)를 `BASIC.SYS`(`.BSC` 비동기 저장), `FM.SYS`(디렉터리 선행 캐싱 + `B` 백그라운드 `.BF` 실행), `HTML.SYS`/`HELP.SYS`, `TASK.SYS`(실시간 통계 표시)에 연동.
- **Phase 10.2 & 10.3 — `BHP1` `.HLP` 패키지 · 20챕터 OS 매뉴얼 `ATLAS.HLP` · `HELP.SYS` 개편 & 스크롤/블릿 고도화 (Build 2026.00097 ~ 2026.00101, `sources/apps/help_sys.c`, `sources/apps/html_core.h`, `sources/vga.c`, `sources/help/*.htm`, `sources/fs_bffs.c`, `sources/tools/build_img.py`, `sources/tests/test_help_sys_b3_0.c`)**
  - 단일 `BHP1` `.HLP` 패키지(`C:\SYSTEM\HELP\ATLAS.HLP`, `ATLS[16]`, 20챕터 UTF-8 HTML OS 매뉴얼 + 목차 색인, `53,679 B`) 및 VGA Mode 12h 기반 `HELP.SYS` (`Tab` 목차 사이드바, `PgUp`/`PgDn`/챕터 카운터, 하이퍼링크·히스토리·`F1` 정보·폴백, `APPS.DB` `.HLP` 연결, `FM`/`TASK`/`SETTINGS`/`BASIC` `F1` 연동).
  - `vga12_flip()` 16-스캔라인 밴드 인터리브 더티 블릿 + 라인 정렬 스무스 스크롤(`html_smooth_step`) + 베벨 스크롤바로 Mode 12h 스크롤 잔상 제거.
- **Phase 10.1 — `C:\TOOL\HTML.SYS` UTF-8 HTML 리더 & VGA Mode 12h `vga12.pak` (Build 2026.00087 ~ 2026.00096, `sources/vga.c`, `sources/apps/html_core.h`, `sources/apps/html_sys.c`, `sources/tests/test_html_sys_b3_0.c`)**
  - 커널 VGA Mode 12h (`640×480×16` 플라나 더블 버퍼) `vga12.pak` 구현 및 `HTML.SYS` (`about:blank` 기본 화면, `@demo`/`@page2`, `C:\HTML\GUIDE.HTM`, `h1`–`h6`/`small` 가변 스케일 폰트, UTF-8 기호·엔티티·표·링크·`#anchor`·히스토리, `APPS.DB` `.HTM`/`.HTML` 연결).
- **Phase 9.2 — `C:\TOOL\BASIC.SYS` QBasic 1.1 + C64 v2 바이트코드 VM · VGA Mode 13h `vga256.pak` & OS Watchdog (Build 2026.00072 ~ 2026.00095, `sources/basic/*`, `sources/apps/basic_sys.c`, `sources/vga.c`, `sources/rm16_tramp.S`, `sources/sched.c`, `sources/idt.c`, `sources/tests/test_basic_sys_b3_0.c`)**
  - 모듈형 QBasic 1.1 스택 기반 바이트코드 컴파일러·VM·TUI IDE(`.BSC` v6 캐시, 실행 전 메모리 예측 + 확장 가능 `kheap` 아레나, 64 KB+ 자동 확장 `PEEK`/`POKE` 가상 RAM) 및 커널 VGA Mode 13h (`320×200×256`, `vga256.pak` + `rm16_tramp.S` BIOS `INT 10h` Mode 2).
  - 32 KB 태스크 스택(`TASK_STACK_BYTES`), `idt.c` VGA 모드 예외 복구, 5초 무응답 태스크 감지 **OS Watchdog**(`sched_heartbeat` + `Not Responding` TUI).
- **Phase 9.1 — E820 최대 32비트 RAM(~3.5 GB) `kheap` 확장 & `krealloc` (Build 2026.00071, `sources/stage2.S`, `sources/kheap.c`, `sources/pak/pak_abi.h`, `sources/apps/task_sys.c`)**
  - `INT 15h E820` Usable RAM 탐지, `kheap.c` 128 MB 캡 해제·PCI MMIO 홀 보호, `KHeapPakApi::realloc` 노출 및 대용량 RAM(MB/GB) 표시 정비.
- **Phase 8 — `FM.SYS` TUI 파일 관리자 · `TASK.SYS` 실시간 TUI/CLI 작업 관리자 · `SYS1_ABI_VER = 2` · Repair/Upgrade 문구 분리 & 문서 동기화 (Build 2026.00067, `sources/apps/fm_sys.c`, `sources/apps/task_sys.c`, `sources/apps/help_sys.c`, `sources/fs_bffs.c`, `sources/fs_apps.c`, `sources/fs_sysmod.c`, `sources/sched.c`, `sources/kbd.c`, `sources/os/setup_sys.c`, `sources/kernel.c`, `sources/sys_abi.h`, `sources/Makefile`)**
  - **Repair vs Upgrade 진행·완료 문구 분리**: Setup `Repair` 시 `Repairing <FILE>...` / `Repair done: X repaired, Y OK (C:\APPS kept).`, `Upgrade` 시 `Updating <FILE>...` / `Upgrade done: X updated, Y current.`로 구분 표시 (`fs_set_install_is_repair`).
  - **`C:\TOOL\FM.SYS` (TUI 파일 관리자)**: `↑/↓`/`←/→`/`Enter`/`BS` 탐색, `Ctrl+C`/`Ctrl+X`/`Ctrl+V` 복사·잘라내기·붙여넣기(`fs_copy_file`/`fs_move_file`), `F2` 이름 변경, `F3` **`Open With (APPS.DB)`** 연동, `F4` 새 폴더, `F5` 드라이브 전환, `Del` 삭제(`KERN`/`SYS`/`IN-USE`/`RO` 보호 준수).
  - **`C:\TOOL\TASK.SYS` (실시간 TUI/CLI 작업 관리자)**: `TASK` 실행 시 250ms 주기 실시간 **CPU Load% / RAM Heap 게이지** 및 태스크별 CPU%/메모리 표시(`Del`/`K` 종료, `KERNEL.SYS` 보호); `TASK LIST` / `TASK LS` CLI 스냅샷 지원 (`sched_snapshot`, `kbd_try_getkey`).
  - **`SYS1_ABI_VER = 2` 확정 및 문서 동기화**: 모든 `SYS1` 시스템 모듈을 ABI v2로 확정하고 `APPS.DB`에 `FM`/`TASK` 자동 등록(기본 9종), `HELP.SYS`·`README.md`·`CHANGELOG.md` 동기화.
- **Phase 7 — FNV-1a 체크섬 기반 선택적 `Repair` & `C:\APPS\*` 보존 (Build 2026.00066, `sources/fs_sysmod.c`, `sources/fs_apps.c`, `sources/os/setup_sys.c`, `sources/kernel.c`, `sources/sys_abi.h`)**
  - **FNV-1a 32-bit 선택적 검사·복구**: Setup `Repair`/`Upgrade`(Unified BFFS) 시 MBR·`KERNEL.SYS`·`ATLS` 시스템 모듈 전체를 FNV-1a 체크섬으로 비교해 **삭제·변조된 파일만 선별 복구**(`Checking <FILE>...` → `Repairing <FILE>...`). 모든 파일이 정상이면 디스크 쓰기 **`0 B`**로 즉시 완료.
  - **`C:\APPS\*` 및 `APPS.DB` 사용자 앱 보존**: `fs_apps_register_builtins()`가 기존 `APPS.DB`의 사용자(`USR`) 엔트리를 유지하며 변경 사항이 없으면 재기록을 생략.
  - **복구 요약 표시**: `SETUP.SYS` 완료 화면에 실제 복구/정상 검증 파일 수(`fs_last_repair_stats`)를 표시.
- **Phase 6 — `APPS.DB` 앱 레지스트리 · `INSTALL`/`UNINSTALL`/`APP` · `EDIT.SYS` 무제한 동적 줄/`Save As...` · `BF.SYS` 풀스크린 TUI IDE (Build 2026.00063 ~ 2026.00065, `sources/fs_apps.c`, `sources/fs_bffs.c`, `sources/fs_sysmod.c`, `sources/apps/edit_sys.c`, `sources/bf/bf_sys.c`, `sources/os/os_sys.c`, `sources/os/terminal_sys.c`, `sources/kernel.c`, `sources/kbd.c`, `sources/pak/pak_abi.h`, `sources/sys_abi.h`)**
  - **`C:\SYSTEM\APPS.DB` & 앱 관리 명령**: Setup 시 기본 `C:\TOOL\*.SYS` 7종(`BF`, `EDIT`, `HELP`, `SETTINGS`, `FORMAT`, `DEFRAG`, `CONVERT`)을 `APPS.DB`에 자동 등록. `APP LIST`(`APPS`), `APP INFO <NAME>`, `INSTALL <X:>`(외부 `BF64APP` 디스크 + 동봉 `.PAK` 설치) / `INSTALL <PATH\APP.SYS> [NAME]`(`C:\APPS\<NAME>\` 설치), `UNINSTALL <NAME>`(`SYS`/`BUILTIN` 보호, `IN-USE`/`HW-RO`/`SW-RO` 차단) 및 `APPS.DB` 폴백 직접 실행(`.SYS`/`.APP`) 지원.
  - **`EDIT.SYS` 무제한 동적 줄 & `Save As...`**: 고정 `160`줄 제한 제거(`kheap` 동적 확장 + 4자리 줄 번호 거터), `F5` / `Ctrl+A` `Save As...` 다이얼로그 및 64바이트 경로 지원 추가 (`KEY_F5`/`KEY_F6` 스캔코드 지원 포함).
  - **`BF.SYS` 풀스크린 TUI Brainfuck IDE & 호환성 수정 (Build 2026.00064 ~ 2026.00065)**: `BF` 대화형 모드를 `TUI.PAK` 기반 풀스크린 IDE로 전환(`F5`/`Ctrl+R` 실행 시 `BF RUN`과 동일한 `bf_exec_file` 파이프라인 및 키보드 플러시 적용, 74자 초과 레거시 `.BF` 자동 줄바꿈); 16비트 호환 모드 진입(`sys_chainload_rm16`) 전 `SHUTDOWN_CLEAN` 기록.
- **Phase 5 — 영구 `PATH`, 범용 `SYS1` 로더, 5대 유틸리티 `C:\TOOL\*.SYS` 분리 & 재부팅 후 전체 비정상 시스템 종료 TUI 안내 (Build 2026.00061 ~ 2026.00062, `sources/kernel.c`, `sources/sched.c`, `sources/idt.c`, `sources/fs_bffs.c`, `sources/fs_sysmod.c`, `sources/os/os_sys.c`, `sources/os/terminal_sys.c`, `sources/apps/*_sys.c`, `sources/Makefile`, `sources/tools/build_img.py`)**
  - **재부팅 후 모든 비정상 시스템 종료 TUI 안내 (Build 2026.00062)**: BFFS 슈퍼블록(`0x70`)에 종료 상태(`CLEAN` / `DIRTY_POWER` / `DIRTY_OS_KILL` / `DIRTY_OS_FAULT` / `DIRTY_PANIC`)를 영구 기록. `OS.SYS` 종료 시 즉시 자동 재부팅하며, 전원 차단·강제 리셋·커널 패닉·`OS.SYS` 강제 종료/예외 등 **모든 비정상 종료 후 다음 부팅 시** `Abnormal System Shutdown Detected` TUI 안내 화면과 원인을 표시. (`REBOOT`/`SHUTDOWN` 정상 종료 시 `CLEAN` 기록)
  - **영구 `PATH` (`C:\TOOL;C:\SYSTEM`, BFFS 슈퍼블록 `0x80` `OSCFG` 저장)**: `PATH`, `PATH <DIR1;DIR2;...>`, `PATH RESET` 명령 추가. 현재 디렉터리 우선 → `PATH` 순서로 `.SYS` 자동 보완 탐색.
  - **범용 재배치 `SYS1` 로더 & 5대 도구 분리**: `HELP.SYS`, `SETTINGS.SYS`, `FORMAT.SYS`, `DEFRAG.SYS`, `CONVERT.SYS`를 `OS.SYS`에서 분리해 `C:\TOOL\*.SYS` 독립 재배치 모듈로 탑재(`OS.SYS` `11.0 KB → 2.9 KB` 경량화, `ATLS_MAX_FILES` `8 → 16` 확장).
- **Phase 4 — `kalloc` + `R_386_32` 재배치 로더, 멀티슬롯 `PAK1`(`refcnt`) & `C:\SYSTEM\PAK\`, `IN-USE` 보호 & 권한 차단 시 즉시 취소 (Build 2026.00060, `sources/kernel.c`, `sources/fs_bffs.c`, `sources/fs_sysmod.c`, `sources/pak/pakreg.pak`, `sources/apps/edit_sys.c`, `sources/tools/build_img.py`, `sources/Makefile`)**
  - **권한/사용 중 차단 시 작업 즉시 취소**: `EDIT SYSTEM/OS.SYS` 등 보호 파일·`IN-USE` 파일 열기 시 `edit_launch()` 사전 검사(`fs_check_edit_access()`) 및 `EDIT.SYS` 내부 `ed_do_open()`/`sys_init()`에서 에러 출력 후 편집기를 열지 않고 즉시 취소.
  - **`IN-USE` 파일·프로그램 보호**: 커널 테이블(`s_inuse[32]`) 도입으로 상주 코어(`KERNEL.SYS`/`OS.SYS`/`TERMINAL.SYS`/`BF.SYS`), 실행 중 `EDIT.SYS`, 실행·백그라운드 `.BF`, 로드된 `C:\SYSTEM\PAK\*.PAK`에 대해 `SYSTEM` 권한에서도 `DEL`/`RENAME`/`RMDIR`/`SAVE`/`EDIT` 전면 차단 (`BF64_ERR_IN_USE`).
  - **`kalloc` + `R_386_32` 재배치 로더 (`SYS1` / `BF64APP1`)**: `s_app_slot_busy` 단일 슬롯 락을 제거하고 `EDIT.SYS`·`BF64 Editor`·`BF64 Panic`을 `0x00000000` 기준 `--emit-relocs`로 링크해 태스크별 독립 힙 버퍼에 동시 실행 가능 (기존 고정 주소 바이너리 호환 유지).
  - **멀티슬롯 동적 `PAK1`(`refcnt`) & `C:\SYSTEM\PAK\`**: `PAK1` 모듈(`EDITSTAT.PAK`)을 재배치 로더로 `kheap`에 다중 로드하고 `C:\SYSTEM\PAK\` 자동 설치·`PAKS LOAD <name>`·`acquire()`/`release()` 참조 카운트 기반 `PAKS UNLOAD` 차단 지원.
- **Phase 3.1 — `TERMINAL.SYS`의 `OS.SYS` 완전 종속화 · 도구/PAK 중계 & `DIR` 컬럼 정비 (Build 2026.00059, `sources/kernel.c`, `sources/os/os_sys.c`, `sources/os/terminal_sys.c`, `sources/sched.c`, `sources/fs_bffs.c`, `sources/sys_abi.h`)**
  - `KERNEL.SYS`는 `OS.SYS`(`TID 1`)만 로드하고, `OS.SYS`가 직접 `C:\SYSTEM\TERMINAL.SYS`를 로드해 `TERM#1..#4`의 `parent_tid`를 `TID 1`에 연결 (`OS.SYS` 종료 시 종속 터미널 일괄 정리).
  - `OsServiceApi` 도입: 터미널의 모든 도구 실행(`BF`/`EDIT`/`HELP`/`SETTINGS`/`FORMAT`/`DEFRAG`/`CONVERT`/`RUN`/`BG`/`.SYS`), `PAK` 조회·관리(`PAKS`/`get_pak`), `VOL`, 전원 제어가 `OS.SYS`를 거쳐 실행.
  - `DIR` 출력을 **`NAME | EXT | OWNER | SIZE`** 정렬 테이블로 통일해 모든 파일·폴더의 이름, 확장자(`<DIR>`), 소유자(`KERN`/`SYS`/`USR`), 크기를 일관되게 표시.
- **Phase 3 — 3단계 권한(`KERN > SYS > USR`), `OS.SYS` 데몬 + `TERMINAL.SYS` 분리, 일반 터미널 메시지 전환 (Build 2026.00058, `sources/sched.c`, `sources/fs_bffs.c`, `sources/os/os_sys.c`, `sources/os/terminal_sys.c`, `sources/kernel.c`, `sources/vga.c`, `sources/bf/bf_sys.c`)**
  - **`PRIV_KERNEL (2) > PRIV_SYSTEM (1) > PRIV_USER (0)`** 3단계 권한 및 **`BFFS_ATTR_KERN (0x08)`** 도입: `KERNEL.SYS` 태스크(`TID 0`)와 `\SYSTEM\KERNEL.SYS` 파일은 `SYSTEM` 권한으로도 종료·삭제·수정·이름 변경·`RMDIR` 불가 (`DIR`/`TASKS`에 `KERN` 표기).
  - **`OS.SYS` (`TID 1`, `0x0003C000`, `16 KB`, `PRIV_SYSTEM`)** 백그라운드 VT 세션 데몬과 **`TERMINAL.SYS` (`TERM#1..#4`, `0x00040000`, `48 KB`)** VT별 대화형 셸 분리; `EXIT` 또는 `SYSTEM KILL`로 터미널 종료 시 `Alt+F1..F4` 재진입으로 자동 재생성.
  - 레거시 C64 스타일 메시지(`\n?... ERROR`, `****`, `SEARCHING FOR`/`LOADING`/`SAVING`/`BREAK`)를 현대적 일반 터미널 형식(`error: ...`, `kill: ...`, `fault: ...`, `^C (interrupted)`)으로 전면 통일.
- **Phase 2.5 — 디스켓 `HW-RO` / 볼륨 `SW-RO` 및 `VOL` 명령 (Build 2026.00056 ~ 2026.00057, `sources/fdc.c`, `sources/fs_bffs.c`, `sources/os/os_sys.c`)**
  - 82077AA FDC `SENSE DRIVE STATUS (0x04)` `ST3 bit 6 (WP)` 감지 및 하드웨어 쓰기 금지(`HW-RO`) 차단.
  - BFFS 슈퍼블록 `BFFS_FLAG_RO (0x02)` 영구 읽기 전용 + 런타임 `/T` 임시 읽기 전용(`SW-RO`), `.BFC` 캐시 RO 생략, `VOL [X:] [RO [/T]|RW]` 셸 명령 추가 (`BF64EXEC`/`BF64APP`/레거시 `BF64FS` 볼륨은 기본 `[SW-RO]`로 표시).
- **Phase 2.4 — 빨간색 없는 전체 화면 Program Fault 화면 (Build 2026.00054 ~ 2026.00055, `sources/idt.c`)**
  - 포그라운드 앱/도구 예외 종료 시 커널 패닉과 동일한 전체 화면 레이아웃(파란 배경 `0x1F` + 빨간색 없는 밝은 회색 `0x70` 상/하단 바)으로 예외·컨텍스트·`EIP`/`ERR`/`CR2`·회수 메모리·힙 상태를 표시하고 `ENTER`/`ESC`로 셸 복귀 (백그라운드 태스크는 1줄 로그 유지).
- **확장 RAM 고메모리 커널 로더 (`0x00100000+`, 최대 14 MB) (Build 2026.00053, `sources/boot.S`, `sources/mbr.S`, `sources/stage2.S`, `sources/linker.ld`, `sources/kheap.c`, `sources/fs_sysmod.c`, `sources/tools/build_img.py`)**
  - 기존 저메모리 `64 KB`(`0x00010000`) 커널 상한을 해제하고, 4섹터 `Stage 2` Unreal Mode 로더로 `KERNEL.SYS`를 확장 RAM `0x00100000+`에 동적 로드(x86 15 MB ISA 홀 직전 **최대 14 MB**).
  - `kheap` 시작 주소를 `__bss_end` 4 KB 정렬 직후로 동적 배치해 4 MB VM에서도 메모리 낭비 없이 힙 확보, 플로피 `ATLS` 디렉터리 LBA 및 `KERNEL.SYS` 크기도 완전 동적화.
- **Phase 2.2 — 커널 대형 `.bss` `-44 KB` 절감 및 `kalloc` 전환 (Build 2026.00049 / 2026.00052, `sources/fs_bffs.c`, `sources/pak/dirscan.pak`, `sources/ata.c`)**
  - `fs_zero_chunk[16384]` 제거(`fs_slot_buf` 재사용), `dirscan.pak` 16 KB 버퍼 `kalloc(TID_KERNEL)` 지연 할당 + `fs_bffs.c` NULL 가드 보강, `AHCI_DMA_MAX_SECS` `32 → 8` (`s_ahci_dma` `-12 KB`).
- **Phase 2.1 — Setup 실시간 설치 프로그램명 표시 (Build 2026.00048, `sources/fs_sysmod.c`, `sources/fs_legacy.c`)**
  - 기존 고정 문구(`Installing system modules (\SYSTEM, \TOOL)...`)를 제거하고 설치 중인 실제 모듈명(`Installing KERNEL.SYS...`, `Installing OS.SYS...`, `Installing BF.SYS...`, `Installing EDIT.SYS...`)과 파일 단위 진행률을 실시간 표시.
- **3계층 모듈화 아키텍처 (`SYS1` / `ATLS`) (`sources/sys_abi.h`, `sources/os/`, `sources/bf/`, `sources/apps/edit_sys.c`)**
  - 기존 단일 커널을 **Layer 1 커널(`C:\SYSTEM\BF64.SYS`)**, **Layer 2 OS 셸/설치(`C:\SYSTEM\OS.SYS`, Setup 플로피 `SETUP.SYS`)**, **Layer 3 시스템 앱(`C:\TOOL\BF.SYS`, `C:\TOOL\EDIT.SYS`)**으로 분리.
  - Setup 플로피 `ATLS` 페이로드 디렉터리(LBA 129)로 모듈을 자동 설치/업그레이드.
- **BFFS v1 디렉터리 지원 (`sources/bf64fs.c`)**
  - `BFFS_ATTR_DIR` 속성 및 `parent_id` 기반 계층형 폴더 도입 (`C:\SYSTEM`, `C:\TOOL` 자동 생성 및 보호).
  - `CD`, `MKDIR`/`MD`, `RMDIR`/`RD`, 경로 기반 `DIR`/`SAVE`/`LOAD`/`DEL`/`RENAME` 지원.
- **기본 내장 텍스트 편집기 `EDIT.SYS` (`sources/apps/edit_sys.c`)**
  - v2.0 예제를 다듬어 BFFS 파일 열기/저장(`EDIT [FILE]`)을 지원하는 기본 앱으로 `\TOOL\EDIT.SYS`에 탑재.
- **1 MB+ 확장 RAM 동적 힙 (`sources/kheap.c`, `sources/pak/pakreg.pak`)**
  - `0x00100000+` 확장 RAM(최대 128 MB, 15–16 MB ISA 홀 보호) 기반 First-Fit 동적 할당자 및 소유 태스크(`owner_tid`)별 자동 회수(`kfree_by_owner`) 도입 (`kheap.pak`으로 앱에 공개).
  - **Build 2026.00038**: i386 블록 헤더 `16 B → 12 B`, 정렬 `16 B → 4 B`, 최소 분할 블록 `32 B → 16 B`로 소형 할당 오버헤드 절감.
- **32비트 IDT 및 2단계 예외 처리 (`sources/idt.c`, `sources/isr.S`)**
  - x86 예외 32벡터(`INT 0x00..0x1F`) 등록: 사용자/도구 태스크(Tier 1)는 메모리 자동 회수 후 셸 복귀, 커널/OS 치명 오류 및 `#DF`(Tier 2)는 파란 Kernel Panic BSOD 출력 후 정지.
- **선점형 멀티태스킹 & 4개 가상 모니터 (`sources/sched.c`, `sources/vga.c`, `sources/kbd.c`)**
  - 8259A PIC + PIT **100 Hz** 선점형 라운드로빈 스케줄러 도입(최대 16 TCB, 16 KB 동적 스택).
  - **`Alt+F1..F4`** (별칭 `Alt+1..4`) 4개 독립 가상 모니터(`VT1..VT4`) — **`VT2..VT4`는 최초 진입 시 지연 기동**, VT별 독립 작업 드라이브/디렉터리 및 명령 히스토리 유지.
  - **`TASKS`/`PS`**, **`KILL <TID>`**, **`BG <FILE.BF | DEMO>`** 명령어 및 **`BF64.SYS`(`TID 0`, `KERN`)**, `OS.SYS#1..#4`, `BF.SYS`, `BF:<name>`, `EDIT.SYS`, 외부 32비트 `BF64APP`(`BF64 Editor`, `BF64 Panic`) 태스크 가시화.
- **`SYSTEM <CMD>` 일회성 권한 상승 (`sources/os/os_sys.c`, `sources/sched.c`, `sources/bf64fs.c`)**
  - 한 명령 동안 `PRIV_SYSTEM` 권한으로 실행 후 자동으로 `PRIV_USER`로 복귀.
  - **Build 2026.00036**: `SYSTEM` 실행 시 파일/폴더(`DEL`/`RENAME`/`SAVE`, 비어 있지 않거나 사용 중인 폴더 재귀 `RMDIR`), 태스크 종료(`KILL 0` 패닉, `KILL <self>`), 보호 미디어 `FORMAT`, 중첩 `SYSTEM SYSTEM` 등 모든 차단을 해제.
- **독립 32비트 TUI 예외/패닉 테스터 `bf64_panic.img` (`sources/apps/bf64_panic.c`)**
  - 3개 탭 구성: Tier-1 격리 예외(`#DE` 등), Tier-2 커널 패닉 BSOD/트리플 폴트/하드 행, 힙·OOM·CPU 선점 스트레스 테스트.

### Changed (개선 및 변경)
- **OS 브랜딩 및 버전 승격 (`Build 2026.00039`)**
  - OS 공식 표기를 **`BF64 Atlas b3.0`**(`b2.3` 초기 개발 버전 통합)으로 통일하고, 기존 셸의 **`READY.`** 출력 제거.
  - 프롬프트 왼쪽의 `[VT]` 접두사를 제거해 깔끔한 `C:\> ` 프롬프트 유지 (`BF.SYS` 헤더의 `[VT1]` 표기도 정리).
- **`RUN` 및 `BF` 실행 규칙 정리**
  - `RUN` 단독 입력 시 `?SYNTAX ERROR`, `RUN <X:>`는 외부 `bf64exec`/`bf64app` 디스크 실행, `RUN <FILE.SYS>`는 `SYS1` 헤더 검증 통과 모듈만 실행(`RUN BF.SYS` → `BF.SYS` 연결).
  - `.BF` 실행은 **`BF RUN <FILE.BF>`**로 일원화하고, Brainfuck 엔진 설정(`Classic`/`Optimize` + `.BFC` 캐시)을 OS `SETTINGS`에서 **`BF.SYS` 내부 `SETTINGS`/`ENGINE`**으로 이동.
- **통일된 자식 태스크 실행 모델 (`sched_run_child`)**
  - `BF.SYS`, `BF:<name>`, `EDIT.SYS`, 외부 32비트 `BF64APP`뿐 아니라 `HELP`, `SETTINGS`, `FORMAT`, `DEFRAG`, `CONVERT` 등 기존 인라인 실행을 **모두 독립 자식 태스크**로 통일 (`sched_set_task_mem`으로 스택 + 정적 코드/BSS + 소유 힙을 합산해 `TASKS`에 정확히 표시).
  - `0x00068000` 슬롯을 공유하는 `EDIT.SYS`와 외부 `BF64APP`의 상호 배제 가드를 `s_app_slot_busy`로 통합하고, `OS.SYS`에 중복되었던 `BF64APP` 로더 코드를 커널(`app_launch_bf64app`)로 일원화.
- **빌드 설정 전면 재구성 (`Build 2026.00042`, `sources/Makefile`, `sources/tools/build_img.py`, 링커 스크립트)**
  - `Makefile`을 `-MMD -MP` 자동 헤더 의존성 추적, 메모리 맵 상수화, `check`(엄격 경고 검사)·`verify`(이미지/스탬프/헤더 검증)·`rebuild` 타깃 및 완전한 `clean` 규칙으로 재작성하고 링커 스크립트 포맷을 통일.
- **`SETUP.SYS` 전면 재작성 (`Build 2026.00043`, `sources/os/setup_sys.c`)**
  - 하드웨어/기존 OS 탐지 → 환영 및 디스크 요약(선택적 5페이지 시스템 투어) → 작업 선택 → 포맷/마이그레이션 옵션 → 확인 → 실행으로 이어지는 상태 머신 마법사로 재설계하고, 단계별 뒤로가기(`ESC`) 및 입력 버퍼 비우기(`kbd->flush`)를 적용.
- **`b3.0` Phase 1 기반 정리 (`Build 2026.00046`, `sources/bf64_paths.h`, `sources/fs_*.c`, `sources/tests/`)**
  - 커널 시스템 파일명을 `BF64.SYS` → **`KERNEL.SYS`**로 개명하고, 업그레이드 시 구버전 `\BF64.SYS` 및 `\SYSTEM\BF64.SYS`를 자동 감지·정리하도록 하위 호환 유지.
  - [bf64_paths.h](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf64_paths.h)에 시스템 경로·코어 파일명·기본 `PATH`·`Bf64Status`/`DiskInstallState` 열거형을 단일 출처로 통합.
  - `bf64fs.c`를 `fs_bffs.c` / `fs_legacy.c` / `fs_sysmod.c`(+ `fs_internal.h`) 3개 모듈로 분할하고, `sources/tests/` 및 `make -C sources test` 타깃을 신설.

### Removed (제거)
- **내장 `FAULT` 명령어 제거 (`Build 2026.00036`)**: `cmd_fault`, `exc_trigger_demo_task_fault`, `exc_trigger_demo_panic` 및 `HELP` 항목 제거 (외부 32비트 TUI 앱 `apps/bf64_panic.img`로 대체).

### Fixed (버그 수정)
- **16비트 `bf64exec` 호환 모드 `Error loading OS` 수정 (`Build 2026.00032`)**: `RUN A:` 체인로드 시 디스크 섹터 0을 `0x7C00`에 먼저 로드한 뒤 16비트 리얼 모드로 진입하도록 수정.
- **Setup 상단 헤더 배경색 수정 (`Build 2026.00031`)**: Setup 상단 텍스트가 회색 배경으로 그려지던 표시 오류 수정.
- **멀티태스킹 안전성 보완**: `bf64fs.c`의 `s_bfc_dir_id` 인덱싱을 `tid % MAX_TASKS`로 수정하고 `fs_read_raw_file`의 16 KB 스택 임시 배열을 `sched_lock()` 보호 정적 버퍼(`s_slot_buf`)로 교체해 태스크 스택 오버플로 방지.
- **전체 코드베이스 감사 및 안정화 수정 (`Build 2026.00040 ~ 2026.00041`)**:
  - `fs_migrate_bf64fs_to_bffs`/`fs_install_atlas_sys_files`의 고정 물리 주소(`0x00200000`/`0x68000`) 스테이징을 `kalloc()` 동적 할당/해제로 교체해 힙 손상 차단.
  - `kheap_set_owner()` 추가 및 `fs_bg_launch_bf` 소유권 이전으로 `BG <FILE.BF>` `KILL` 시 16.5 KB 누수 제거.
  - 소프트웨어 `INT $0x08`/`$0x0C` 예외 프레임 시프트 정규화, TUI 앱 크래시 후 `?TASK FAULT` 메시지 보존(`exc_last_fault`), `sched.c` 동기 자식 연쇄 종료·독점 앱 슬롯 회수·`KILL` 오버플로우 가드 및 `BF64APP`/`PAK1` 헤더 정수 오버플로우 차단.
  - `fs_format_drive`/`fs_defrag_drive`/`fs_migrate_bf64fs_to_bffs` 동시성 락 및 VT 경로 초기화, `cmd_rename_file` 디렉터리 순환 이동 차단 및 경로 갱신, 레거시 BF64FS `fs_load_prog_buf` 버퍼 오버플로우 방지.
  - `BF.SYS` `.BFC` IR 크기·점프 타깃 검증, `LOAD` 실패/`LOAD "$"` 시 RAM 보존 및 일반 텍스트 `.BF` 자동 줄번호 변환, `kbd_flush` 수식키 고착 방지, `vga.c`/`ata.c`/`fdc.c`/`edit_sys.c`/`dynpak.ld` 경계 및 오류 복구 보완.
- **디스크 구성 커널 디버그 수정 (`Build 2026.00044`, `sources/bf64fs.c`, `sources/ata.c`)**:
  - `fs_install_hdd`/`fs_migrate_bf64fs_to_bffs`가 실행 중 변이된 RAM `.data`(`s_fat_dev`/`s_fat_lba`, `s_bar_label`, FDC 상태 등)가 섞인 `KERNEL_PHYS_ADDR` 대신 Setup 플로피 LBA `1..128`의 원본 64 KB(`stage2`+`kernel`)를 직접 읽어 `BF64.SYS`로 설치하도록 수정(디스크 변경 전 선행 검증).
  - `fs_probe_drive` BFFS 슈퍼블록 지오메트리 경계 검증 추가, `bffs_write_file_2part_in` 부분 쓰기 실패 시 클러스터/FAT 롤백, `fs_install_hdd` 최소 디스크 용량 256섹터(128 KB) 상향 및 `sched_lock`/FAT 캐시 무효화 보완, `ata.c` LBA+count 32비트 오버플로 차단.
- **Setup 플로피 부팅 안정화 (`Build 2026.00045`, `sources/bf64fs.c`, `sources/fdc.c`)**:
  - `setup_floppy_dev()`를 도입해 `A:`(`0x00`)뿐 아니라 `B:`(`0x01`) 플로피 부팅 시에도 `ATLS`/`SETUP.SYS`/원본 `BF64.SYS`를 부팅 드라이브에서 정상 로드하도록 수정.
  - `fdc_rw_one_pio`/`fdc_rw_one_dma`에서 컨트롤러 리셋 직후(`s_cur_cyl == 0xFF`) `fdc_seek` 전에 `fdc_recalibrate`를 먼저 수행해 첫 LBA 129(`ATLS`)/130(`SETUP.SYS`) 탐색 안정성을 보강.
