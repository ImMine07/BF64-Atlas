# Changelog

**BF64 Atlas**의 릴리스 변경 이력을 기록합니다.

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
