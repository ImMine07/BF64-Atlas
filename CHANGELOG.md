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

## [BF64 Atlas] - 2026-12-31 (`Build 2026.00127`) — Initial Release

**BF64 Atlas** 최초 공식 릴리스입니다.  
32비트 플랫 보호 모드(IA-32) 커널, 3계층 모듈 아키텍처(`SYS1` ABI v2), VGA 그래픽 부팅 스크린, 2단계 설치 및 오프라인 업데이트, 250 Hz 공정 멀티태스킹, BFFS v1 파일 시스템, PS/2 마우스, 그리고 내장 생산성·개발 도구를 하나의 독립 운영체제로 통합했습니다.

### 부팅 · 설치 · 업데이트 · 유지보수
- **VGA Mode 12h 그래픽 부팅 스크린**: 부팅 시 640×480 16색 미니멀 타이포그래피 부팅 화면과 실시간 POST 진행바를 제공하며, `ESC`/`Tab` 키로 상세 텍스트 POST로 즉시 전환 가능.
- **2단계 설치 (`SETUP.SYS` → `SETUP2.SYS`)**:
  - **1단계 텍스트 설치 (`SETUP.SYS`)**: 하드웨어 점검 → MIT 라이선스 동의 → 설치 디스크 선택 및 BFFS v1 포맷 → `KERNEL.SYS`, `SETUP2.SYS`, LZSS 압축 OS 패키지(`BF64ATLAS.PKG`) 스테이징.
  - **2단계 VGA GUI 설치 (`SETUP2.SYS`)**: 첫 HDD 부팅 시 640×480 그래픽 환경에서 `BF64ATLAS.PKG`(16개 시스템 모듈, FNV-1a 검증)를 압축 해제하는 동시에 4장 인터랙티브 OS 투어를 제공하며, 터미널 색상 커스터마이저(5종 프리셋 + 배경 8색/전경 16색 + 실시간 미리보기) 및 시스템 옵션 설정 후 재부팅 없이 즉시 OS 진입.
- **2회 재부팅 오프라인 업데이트 & `RUN A:` 유지보수 창**:
  - 업데이트 시 패키지 스테이징 → 1차 재부팅 VGA 오프라인 적용 → 2차 재부팅으로 사용자 데이터와 설정을 보존하며 안전하게 반영.
  - OS 내에서 설치 디스크로 `RUN A:` / `RUN B:` 실행 시 플로피의 최신 `SETUP2.SYS`를 우선 로드해 버전 비교 기반 **`Repair` / `Update` / `Unavailable`** 및 **`Remove BF64 Atlas`**(확인창 포함)를 제공.

### 커널 · 메모리 · 멀티태스킹 · 보안
- **고메모리 커널 로더 & E820 동적 힙**: 4섹터 Unreal Mode `Stage 2` 로더로 `C:\SYSTEM\KERNEL.SYS`를 `0x00100000+`(최대 14 MB)에 적재하며, `INT 15h E820` 기반 최대 ~3.5 GB 동적 힙(`kheap`, 15–16 MB ISA 및 PCI MMIO 홀 보호)과 `R_386_32` 재배치 로더를 제공.
- **3계층 모듈 & 하이브리드 `.pak` 시스템**: 커널(`KERNEL.SYS`) → 세션 데몬(`OS.SYS`) 및 4개 가상 터미널(`TERMINAL.SYS`, `Alt+F1..F4`) → 시스템 도구(`C:\TOOL\*.SYS`) 및 외부 앱(`C:\APPS\*`, `APPS.DB`). 12종 커널 정적 `.pak` 및 참조 카운트 기반 동적 `PAK1` DLL 지원.
- **250 Hz Stride 공정 스케줄러 · 유휴 절전 · Watchdog**: `4 ms` 균일 타임슬라이스, `6:4:1` 정수 Stride 스케줄링, 대기 태스크 `TASK_WAIT` 슬립 및 `HLT` 유휴 절전, `BG_CACHE` 백그라운드 워커, 5초 무응답 감지 **OS Watchdog**(VGA 화면 복원 지원).
- **3단계 권한 및 시스템 보호**: `KERN > SYS > USR` 권한 계층(`SYSTEM <CMD>` 일회성 상승), `IN-USE` 파일 보호, `HW-RO`/`SW-RO`(`VOL`), 비정상 종료 감지 안내(`Abnormal System Shutdown Detected`), 3단계 전원 종료(ACPI S5 → 가상화 포트 → BIOS APM 1.2).

### 파일 시스템 · 스토리지 · 입력 · 그래픽
- **BFFS v1 계층형 파일 시스템**: 디렉터리 트리, 영구 `PATH`, `APPS.DB`, FNV-1a 무결성 검증, 레거시 BF64FS 무손실 변환(`CONVERT.SYS`).
- **ISA DMA FDD & 범용 `RAMDISK (AR:–ZR:)`**: ISA DMA Ch2 9 KB 풀트랙 FDD 읽기 및 `RAMDISK A A` → `AR:` / `RAMDISK Z Z` → `ZR:` 독립 RAM 디스크 미러링(진행바·`UNMOUNT` 지원).
- **PS/2 키보드 & 마우스 (`IRQ 12`)**: 8-슬롯 키 링, Break 코드 잔여 키 제거 및 홀드 키 억제, 표준 3버튼 + IntelliMouse 스크롤 휠 지원(`SETUP2`, `HTML`, `HELP`, `FM`, `TASK` 듀얼 모드 연동).
- **VGA 드라이버**: 4-VT 80×25 텍스트(터미널 색상 영구 저장), Mode 13h(`320×200×256` 더블 버퍼), Mode 12h(`640×480×16` 더블 버퍼, 기본 Full Frame Copy 및 `SETTINGS`에서 Dirty Blit 전환 지원).

### 기본 응용 프로그램 및 유틸리티 (`C:\TOOL\*.SYS`)
- **`BASIC.SYS`**: QBasic 1.1 + C64 BASIC v2 바이트코드 VM, `.BSC` 비동기 캐시, VGA 그래픽, 사전 메모리 예측 및 확장 가능 힙 아레나, 풀스크린 IDE.
- **`HTML.SYS` & `HELP.SYS`**: UTF-8 HTML 뷰어(`C:\HTML\GUIDE.HTM` 내장, `sources/html/guide.htm`), `BHP1` 단일 패키지 기반 20챕터 공식 OS 매뉴얼(`C:\SYSTEM\HELP\ATLAS.HLP`, `Tab` 목차 사이드바, 전 앱 `F1` 연동).
- **`FM.SYS` / `TASK.SYS`**: 풀스크린 TUI 파일 관리자(복사/이동/이름변경/`Open With`/백그라운드 실행) 및 실시간 작업 관리자(CPU%/Heap/`BG_CACHE`/태스크 종료).
- **`EDIT.SYS` / `BF.SYS`**: 무제한 동적 줄 텍스트 편집기(`Save As...`) 및 Brainfuck 풀스크린 IDE(`Classic` / `Optimize + .BFC`).
- **`SETTINGS.SYS` / `FORMAT.SYS` / `DEFRAG.SYS` / `CONVERT.SYS`**: 터미널 색상·디스플레이·엔진 설정, 디스크 포맷, 조각모음, 파일 시스템 변환.
- **터미널 편의 기능**: 명령 히스토리(`UP`/`DOWN`), CMOS RTC `DATE`/`TIME`, `VER`, `SYSINFO`, `PAKS`, `INSTALL`/`UNINSTALL`/`APP`.
- **호스트 도구 및 배포 이미지**: `sources/bf64_pm32.img`(설치·부팅 플로피), `sources/apps/bf64_edit.img`, `sources/apps/bf64_panic.img`, `tools/bffs_imager.html`, 7개 호스트 자동화 회귀 테스트 스위트(`make -C sources test`).
