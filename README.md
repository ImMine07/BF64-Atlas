# BF64 Atlas

**BF64 Atlas**는 32비트 플랫 보호 모드(IA-32 Flat Protected Mode) 기반의 모듈형 독립 운영체제입니다.  
확장 메모리(`0x00100000+`, 최대 14 MB) 커널 로더와 E820 동적 힙(최대 ~3.5 GB) 위에 **VGA 640×480 그래픽 부팅 스크린**, **2단계 설치(텍스트 Stage 1 + VGA GUI Stage 2 · `BF64ATLAS.PKG`) 및 2회 재부팅 오프라인 업데이트**, **250 Hz Stride 공정 멀티태스킹 · 유휴 절전(`HLT`) & 4개 가상 터미널**, **PS/2 마우스(`IRQ 12`)**, **DMA 플로피 및 `RAMDISK (AR:–ZR:)`**, **QBasic 1.1 `BASIC.SYS`**, **UTF-8 `HTML.SYS` & 20챕터 OS 매뉴얼 `HELP.SYS`**, **BFFS v1 계층형 파일 시스템**을 제공합니다.

---

## 주요 특징

- **그래픽 부팅 스크린 & 2단계 설치 / 오프라인 업데이트 / 유지보수**
  - **VGA Mode 12h 부팅 스크린**: 부팅 시 640×480 16색 그래픽 부팅 화면과 실시간 POST 진행바를 표시하며, `ESC`/`Tab` 키로 상세 텍스트 POST로 즉시 전환할 수 있습니다.
  - **1단계 텍스트 설치 (`SETUP.SYS`)**: 하드웨어 점검 → MIT 라이선스 동의 → 디스크 선택 및 BFFS 포맷 → `KERNEL.SYS`, `SETUP2.SYS`, LZSS 압축 OS 패키지(`BF64ATLAS.PKG`) 스테이징.
  - **2단계 VGA GUI 설치 (`SETUP2.SYS`)**: 첫 HDD 부팅 시 640×480 그래픽 환경에서 `BF64ATLAS.PKG`(16개 시스템 모듈, FNV-1a 검증)를 압축 해제하는 동시에 4장 인터랙티브 OS 투어를 제공하며, **터미널 색상 커스터마이저(5종 프리셋 + 배경 8색/전경 16색 + 실시간 미리보기)**와 시스템 옵션 설정 후 재부팅 없이 즉시 OS로 진입합니다.
  - **2회 재부팅 오프라인 업데이트 & `RUN A:` 유지보수 창**: OS 내에서 설치 디스크로 `RUN A:` 실행 시 플로피의 최신 `SETUP2.SYS`를 우선 로드해 버전 비교 기반 `[1] Repair / Update / Unavailable` 및 `[2] Remove BF64 Atlas`를 제공합니다. 업데이트는 패키지 스테이징 → 1차 재부팅 VGA 오프라인 적용 → 2차 재부팅으로 안전하게 반영됩니다.
- **3계층 모듈 아키텍처 (`SYS1` ABI v2)**
  - **커널 (`C:\SYSTEM\KERNEL.SYS`)**: Unreal Mode 2단계 로더로 확장 메모리 `0x00100000+`에 적재되며 `BFVR` 빌드 스탬프를 포함합니다.
  - **OS 세션 데몬 (`C:\SYSTEM\OS.SYS`) 및 터미널 (`C:\SYSTEM\TERMINAL.SYS`)**: 4개 가상 터미널(`TERM#1..#4`, `Alt+F1..F4`), 명령 히스토리, `DATE`/`TIME`(CMOS RTC), `RAMDISK` 및 `OsServiceApi`를 관리합니다.
  - **시스템 유틸리티 및 앱 (`C:\TOOL\*.SYS`)**: `FM.SYS`, `TASK.SYS`, `BASIC.SYS`, `HTML.SYS`, `HELP.SYS`, `EDIT.SYS`, `BF.SYS`, `SETTINGS.SYS`, `FORMAT.SYS`, `DEFRAG.SYS`, `CONVERT.SYS`.
- **250 Hz Stride 공정 스케줄러, 유휴 절전 & 응답성 보호**
  - **PIT 250 Hz (`4 ms` 타임슬라이스)** 정수 Stride(`6:4:1`) 스케줄러, 유휴 시 `TASK_WAIT` + `HLT` 절전, `BG_CACHE` 백그라운드 워커, 5초 무응답 감지 **OS Watchdog**(화면 상태 복원 지원).
- **스토리지 · DMA FDD · `RAMDISK (AR:–ZR:)`**
  - **BFFS v1 계층형 파일 시스템**, **ISA DMA Ch2 9 KB 풀트랙 FDD 읽기**, **`RAMDISK A A` → `AR:` / `RAMDISK Z Z` → `ZR:`** 독립 RAM 디스크 미러링(진행바·`UNMOUNT` 지원).
- **PS/2 마우스 (`IRQ 12`) & 내장 응용 프로그램**
  - 표준 3버튼 + **IntelliMouse 스크롤 휠** 지원(`SETUP2.SYS`, `HTML.SYS`, `HELP.SYS`, `FM.SYS`, `TASK.SYS`).
  - **`BASIC.SYS`**: QBasic 1.1 바이트코드 VM(`.BSC` 캐시), VGA Mode 13h/12h 그래픽, 풀스크린 IDE.
  - **`HTML.SYS` & `HELP.SYS`**: VGA Mode 12h 더블 버퍼(기본 Full Frame Copy, `SETTINGS`에서 Dirty Blit 전환 가능), UTF-8 HTML 뷰어, 20챕터 공식 매뉴얼(`C:\SYSTEM\HELP\ATLAS.HLP`, `Tab` 목차).
  - **`FM.SYS` / `TASK.SYS` / `EDIT.SYS` / `BF.SYS` / `SETTINGS.SYS`**: 파일 관리자, 실시간 작업 관리자, 무제한 줄 편집기, Brainfuck IDE, 터미널 색상·디스플레이·엔진 설정.
- **보안 & 복구**
  - **3단계 권한 (`KERN > SYS > USR`)**, `IN-USE` 파일 보호, `HW-RO`/`SW-RO`(`VOL`), 영구 `PATH`, `APPS.DB`, 비정상 종료 감지 안내 및 3단계 전원 종료(ACPI S5 → 가상화 포트 → BIOS APM 1.2).

---

## 빌드 및 실행

### 요구 환경
- `gcc` (32비트 멀티립 지원), GNU Binutils (`as`, `ld`, `ar`, `objcopy`, `readelf`, `nm`), `python3`, `qemu-system-i386`

### 빌드 및 검증
```bash
make -C sources rebuild && make -C sources verify && make -C sources check && make -C sources test
```
- `sources/bf64_pm32.img` — 1.44 MB BF64 Atlas 설치 및 부팅 플로피 이미지 (`SETUP.SYS`, `SETUP2.SYS`, `BF64ATLAS.PKG`)
- `sources/apps/bf64_edit.img` — 1.44 MB 외부 32비트 텍스트 에디터 디스크 (`editstat.pak` 포함)
- `sources/apps/bf64_panic.img` — 1.44 MB 시스템 예외·메모리 진단 도구 디스크

### QEMU 실행 예시
```bash
# 1. 가상 하드 디스크 생성 및 설치 플로피로 부팅 (Stage 1)
qemu-img create -f raw hdd.img 16M
qemu-system-i386 -m 64M -fda sources/bf64_pm32.img -hda hdd.img -boot a

# 2. 1단계 완료 후 하드 디스크로 부팅 (Stage 2 VGA 설치 -> BF64 Atlas 진입)
qemu-system-i386 -m 64M -hda hdd.img -fda sources/apps/bf64_edit.img -boot c
```

---

## 디렉터리 구성

```text
BF64-Atlas/
├── documents/                                           # 공식 사용자 매뉴얼, 기술 명세서, 아키텍처, BASIC.SYS 문서
├── tools/                                               # 호스트 보조 유틸리티 (bffs_imager.html)
├── sources/
│   ├── boot.S, mbr.S, stage2.S, entry.S, isr.S          # 부트로더, 32비트 진입점 및 인터럽트/예외 스텁
│   ├── rm16_tramp.S, linker.ld                          # 16비트 리얼 모드 트램펄린 및 커널 링커 스크립트
│   ├── kernel.c, idt.c, sched.c, kheap.c                # 커널 코어, VGA 부팅 스크린, 예외 처리, 250 Hz Stride, 동적 힙
│   ├── vga.c, kbd.c, mouse.c, tui.c, ata.c, fdc.c       # VGA(Text/13h/12h), 키보드, PS/2 마우스, TUI, ATA/DMA FDD
│   ├── fs_bffs.c, fs_legacy.c, fs_sysmod.c, fs_apps.c   # BFFS v1, RAMDISK, PKG1 LZSS, BG_CACHE, 선택적 복구, APPS.DB
│   ├── bf64.h, bf64_paths.h, sys_abi.h, fs_internal.h   # 시스템 공통 헤더 및 SYS1 ABI v2 정의
│   ├── os/                                              # OS.SYS 세션 데몬, TERMINAL.SYS 셸, SETUP.SYS 1단계 설치
│   ├── bf/                                              # BF.SYS Brainfuck IDE 및 런타임
│   ├── basic/                                           # BASIC.SYS QBasic 1.1 바이트코드 컴파일러·VM·IDE
│   ├── help/                                            # 20챕터 UTF-8 HTML 공식 매뉴얼 (-> ATLAS.HLP)
│   ├── html/                                            # 내장 HTML 문서 (guide.htm -> C:\HTML\GUIDE.HTM)
│   ├── apps/                                            # SETUP2.SYS(VGA 설치/업데이트/유지보수) 및 시스템 앱
│   ├── pak/                                             # 정적 시스템 팩 12종 및 하이브리드 레지스트리
│   ├── tests/                                           # 자동화 회귀 검증 스위트 (7개 스위트)
│   ├── tools/build_img.py                               # 이미지 조립, LZSS PKG1 / BHP1 패키징 및 검증 도구
│   └── Makefile                                         # 빌드 및 검증 규칙
├── LICENSE
├── CHANGELOG.md
└── README.md
```

---

## 공식 문서

- [documents/USER_MANUAL.md](documents/USER_MANUAL.md) — 설치, 셸 명령어, 기본 응용 프로그램 및 마우스 사용 안내
- [documents/TECHNICAL_SPEC.md](documents/TECHNICAL_SPEC.md) — 메모리 맵, 스케줄러, 드라이버, BFFS v1, `.HLP` 및 `.pak` ABI 명세
- [documents/ARCHITECTURE.md](documents/ARCHITECTURE.md) — 3계층 모듈 및 하이브리드 `.pak` 아키텍처 개요
- [documents/BASIC_SYS.md](documents/BASIC_SYS.md) — `BASIC.SYS` QBasic 1.1 바이트코드 VM 및 VGA 그래픽 기술문서
- [CHANGELOG.md](CHANGELOG.md) — 빌드별 변경 이력
