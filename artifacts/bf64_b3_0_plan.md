# BF64 `b3.0` 개발 계획서 (최종 정리본)

> [!NOTE]
> 기준 브랜치: `BF64 Atlas b3.0 (Build 2026.00039)` / 경로: `/home/antigravity/ImMine07/BF64-b3.0` (브랜치 `b3.0`, 커밋 `4d1445b`)
> 상태: **설계 검토 및 최종 확정 — 구현 착수 대기**

---

## 0. 확정된 설계 결정

| 항목 | 확정 내용 |
| :--- | :--- |
| **PAK 설치 경로** | **`C:\SYSTEM\PAK\*.PAK`** |
| **실행 검색 경로 (`PATH`)** | **기본값 `C:\TOOL;C:\SYSTEM`** *(탐색 순서: 현재 디렉토리 → `PATH`, `OSCFG` 영구 저장)* |
| **볼륨 `RO`/`RW` 명령어** | **`VOL [X:]`**, **`VOL X: RO [/T]`**, **`VOL X: RW`** |
| **터미널 종료 시 `OS.SYS` 복구** | **`Alt+F1..F4` 재진입 시 자동 재생성** *(현재 화면 VT는 안내 후 재진입 시 재생성)* |
| **사용 중(`IN-USE`) 파일 보호** | **실행 중 프로그램 · 로드된 모듈은 `SYSTEM DEL` · `EDIT` 편집/저장 포함 차단** |
| **`Repair` 손상 판별 기준** | **FNV-1a 32-bit 체크섬 불일치 포함 자동 선별 복구** *(정상 파일은 쓰기 `0 B`)* |
| **터미널 메시지 스타일** | **C64 스타일(`?ERROR`, `****`, `SEARCHING FOR`) 제거 → 일반 터미널 형식 통일** |
| **하드코딩 축소** | **`bf64_paths.h` 단일 출처, 범용 `SYS1` 로더, 매직 넘버 제거, 동적 버퍼 전환** |
| **`EDIT.SYS` 개선** | **`ED_MAX_LINES (160줄)` 제한 제거 (`kheap` 동적 확장) + `Save As...` 추가** |
| **`BF.SYS` TUI 전환** | **기존 `BF>` 라인 셸 → 전체 화면 TUI 앱** *(`BF RUN <FILE.BF>` / `BG <FILE.BF>` CLI 실행은 유지)* |
| **기본 TUI 파일 관리자 (`FM.SYS`)** | **`↑/↓` 이동 · `←/→` 상하위 폴더 · 현대 OS 단축키(`Ctrl+C/X/V`, `F2`, `Del`) · 파일 `Enter` 시 실행 프로그램 선택 창** |
| **TUI 작업 관리자 (`TASK.SYS`)** | **실시간 CPU% · 메모리 게이지 · 정렬(`CPU`/`MEM`/`TID`) · `Del` 종료** / **`TASK LIST` (`LS`)**로 기존 `TASKS` 텍스트 출력 대체 *(호환 별칭 `TASKS`/`PS` 유지)* |
| **3단계 권한 계층 (`PRIV` + 파일 소유권)** | **`KERNEL (2) > SYSTEM (1) > USER (0)`** — `KERNEL.SYS`(태스크·파일 모두) = **`KERN`**(`BFFS_ATTR_KERN 0x08`), `OS.SYS`·`TERMINAL.SYS` = **`SYS`**, 일반 도구·앱 = **`USR`** |
| **프로그램 설치 · 등록 (`APPS.DB`)** | **`C:\SYSTEM\APPS.DB` + `C:\APPS\`** — `INSTALL` / `UNINSTALL` / `APP LIST|INFO` 지원, `FM.SYS` Open with 연동 |

---

## 1. 현재 기준선 및 코드 점검 발견 사항

### 현재 기준선 (`b3.0 Build 2026.00039`)
* **`kernel.bin`**: `63,044 B / 65,024 B` (여유 **`1,980 B`** — 포화 임계)
* **`__bss_end`**: `0x00037560` (상한 `0x0003C000`, 여유 약 `19 KB`)
* **`os/os_sys.bin`**: `13,905 B` (셸 + `HELP`/`SETTINGS`/`FORMAT`/`DEFRAG`/`CONVERT` 혼재)
* **단일 앱 슬롯 제약**: `0x00068000` 고정 링크 주소로 인해 `s_app_slot_busy`가 앱/편집기 **동시 1개 실행**으로 제한됨

### 코드 대조 점검에서 발견된 필수 수정 사항

> [!WARNING]
> **메모리 충돌 위험 ([bf64fs.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf64fs.c#L1329))**:
> `fs_migrate_bf64fs_to_bffs()`가 하드코딩된 **`0x00200000U`**를 버퍼로 사용 중이나, `kheap`이 `0x00100000U`부터 최대 128 MB까지 확장되므로 **실행 중인 힙/태스크 스택을 덮어쓸 수 있습니다.** Phase 2에서 반드시 `kalloc()`으로 교체합니다.

* **임시 스테이징 버퍼 하드코딩 ([bf64fs.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf64fs.c#L1045), [bf64fs.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf64fs.c#L2571))**: `BF_WORK_PROG_ADDR (0x00068000)` 직접 참조 → `kalloc()` 전환.
* **잔여 `"BF64.SYS"` 하드코딩**: [idt.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/idt.c#L122), [sched.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/sched.c#L604), [setup_sys.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/os/setup_sys.c#L85), [bf64.h](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf64.h#L57) → `BFFS_SYS_FILENAME` 단일 매크로(`"KERNEL.SYS"`)로 통일.
* **모듈명 하드코딩 분기 ([kernel.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/kernel.c#L386))**: `sys_try_exec_sys_module()`의 `"BF"`/`"EDIT"` 고정 분기 → `PATH` + 범용 `SYS1` 로더로 통합.
* **매직 넘버 리턴 코드**: `fs_read_raw_file`/`fs_write_raw_file`(`0..4`), `sched_kill`(`-1..-4`), `pak_reg_unload`(`-1..-2`), `fs_detect_existing_c`(`0..3`) → `Bf64Status` / `DiskInstallState` enum 통일.
* **중복 주소/문자열**: `Makefile`, `.ld` 5종, `build_img.py`, `sys_abi.h`, `setup_sys.c`, `bf64_edit.c`, `bf64_panic.c`의 중복 HEX 주소 정리.
* **C64 스타일 메시지**: 80건 이상의 `\n?... ERROR`, `****`, `SEARCHING FOR`, `LOADING`, `SAVING`, `BREAK` 전면 교체.

---

## 2. 목표 아키텍처

### 2.1 4-계층 실행 구조

```mermaid
flowchart TD
    K["TID 0: KERNEL.SYS (백그라운드 상주, PRIV=KERN)\n드라이버 · kheap · IDT · 스케줄러 · BFFS 코어 · 재배치 로더"]
    O["TID 1: OS.SYS (백그라운드 상주, PRIV=SYS)\nVT 세션 매니저 · TERM 재생성 · VOL RO/RW · OSCFG/PATH · 전원/도구 런처"]
    T1["TERM#1 (VT1, TERMINAL.SYS, PRIV=SYS)\n셸 프롬프트 · 히스토리 · 내장 명령 · PATH 탐색"]
    T2["TERM#2..#4 (VT2..4, 지연 기동, PRIV=SYS)\nAlt+F2..F4 진입 시 OS.SYS가 생성/재생성"]
    APP["독립 재배치 자식 태스크 (기본 PRIV=USR, 동시 다중 실행)\nBF.SYS / EDIT.SYS / FM.SYS / TASK.SYS / FORMAT.SYS /\nDEFRAG.SYS / CONVERT.SYS / SETTINGS.SYS / HELP.SYS / BF64APP"]

    K --> O
    O --> T1
    O --> T2
    T1 --> APP
    T2 --> APP
```

* **권한 계층**: **`PRIV_KERNEL (2, KERN) > PRIV_SYSTEM (1, SYS) > PRIV_USER (0, USR)`** *(태스크 · 파일 소유권 공통 적용)*
  * **`KERNEL.SYS` (`TID 0`, `VT: -`, `PRIV: KERN`, `STATE: KERN`)**: 최고 권한(커널 전용). **`\SYSTEM\KERNEL.SYS` 파일 소유권도 `KERN`(`BFFS_ATTR_KERN = 0x08`, 기존 `ent[1]` 여유 비트로 온디스크 포맷 변경 없음)**으로 부여되어 `DIR`/`FM.SYS`에 `KERN`으로 표시되며, `SYSTEM` 권한으로도 읽기 외 수정/삭제/이름 변경/`EDIT`/덮어쓰기 불가 *(Setup 업그레이드·복구의 커널 경로에서만 갱신)*.
  * **`OS.SYS` (`TID 1`, `VT: -`, `PRIV: SYS`)**: 백그라운드 상주 데몬. VT 세션 관리(`TERM` 재생성), `VOL RO/RW`, `OSCFG`(`PATH` 포함), 도구 디스패치, ACPI/APM 전원 서비스 담당.
  * **`TERMINAL.SYS` (`TERM#1..#4`, `VT: VT1..VT4`, `PRIV: SYS`)**: 활성 VT별 독립 셸. 프롬프트(`C:\> `), 히스토리, 내장 명령, `PATH` 기반 실행 탐색 담당. *(단, 터미널에서 실행되는 일반 도구/사용자 앱은 기본 `USR`로 격리 실행, `SYSTEM <CMD>`로 `SYS` 상승 가능)*

### 2.2 디렉토리 레이아웃 (`C:\` BFFS)
```text
C:\
├── SYSTEM\
│   ├── KERNEL.SYS          (순수 커널 — 구 BF64.SYS, 목표 34~38 KB)
│   ├── OS.SYS              (백그라운드 OS 데몬, 목표 4~6 KB)
│   ├── TERMINAL.SYS        (VT별 대화형 셸, 목표 6~8 KB)
│   ├── APPS.DB             (설치·등록된 앱 레지스트리)
│   └── PAK\                (동적 상주 공용 PAK 모듈)
│       ├── TUI.PAK         (tui.pak + tuiutil.pak)
│       ├── BFUTIL.PAK      (bfutil.pak — BF.SYS용)
│       ├── LEGACY.PAK      (dirscan.pak + BF64FS 읽기/변환)
│       └── DISKUTIL.PAK    (driveutil.pak + 드라이브 선택 UI)
├── TOOL\                   (기본 시스템 도구 — SYS1 재배치 자식 태스크)
│   ├── BF.SYS              (Brainfuck 런타임 — TUI 앱)
│   ├── EDIT.SYS            (텍스트 편집기 — 무제한 줄, Save As...)
│   ├── FM.SYS              (TUI 파일 관리자 — FM [PATH])
│   ├── TASK.SYS            (TUI 작업 관리자 — 실시간 CPU/메모리)
│   ├── FORMAT.SYS          (디스크 포맷 — FORMAT [X:])
│   ├── DEFRAG.SYS          (BFFS 조각모음 — DEFRAG [X:])
│   ├── CONVERT.SYS         (BF64FS → BFFS 변환 — CONVERT [X:])
│   ├── SETTINGS.SYS        (설정 & System Info — SETTINGS / CONFIG)
│   └── HELP.SYS            (명령어 레퍼런스 — HELP)
└── APPS\                   (사용자 설치 프로그램 저장소 — USR 소유)
```

### 2.3 32비트 메모리 맵
| 영역 | 용도 | 비고 |
| :--- | :--- | :--- |
| `0x00010000..0x0003BFFF` | 부팅 시 `INT 13h` 바운스 버퍼 (이후 여유) | 저메모리 64 KB 커널 제약 해제 |
| `0x0003C000..0x0003FFFF` | `OS.SYS` 백그라운드 데몬 (`16 KB`) | 플로피 Setup 시 `0x3C000..0x4BFFF` (`64 KB`) 사용 |
| `0x00040000..0x0004BFFF` | `TERMINAL.SYS` 공유 코드 (`48 KB`) | VT별 상태는 힙/슬롯 분리 |
| `0x0004C000..0x00057FFF` | `BF.SYS` (`48 KB`) | 런타임 코어 |
| `0x00058000..0x00083FFF` | 레거시 `b2.x` 고정 주소 호환 영역 | `reloc_count == 0` 구 앱 전용 |
| **`0x00100000..__bss_end`** | **`KERNEL.SYS` 코드·데이터·`.bss` (고메모리)** | **x86 15 MB ISA 홀 직전 최대 `14 MB`** |
| **`align_up(__bss_end, 4KB)+`** | **`kheap` 동적 힙** (`12 B` 헤더 / `4 B` 정렬) | 4 MB VM 포함 낭비 없이 확장 RAM 전체 활용 |

---

## 3. 세부 설계

### 3.1 커널 경량화 · PAK 외부화 · `.bss` 동적화
* **멀티 슬롯 `PAK1` 로더**: `kalloc` + 재배치 기반 동시 상주, `refcnt`로 사용 중 언로드 차단.
* **외부화 (`C:\SYSTEM\PAK\`)**: `TUI.PAK`, `BFUTIL.PAK`, `DISKUTIL.PAK`, `LEGACY.PAK`.
* **커널 유지**: `vga.pak`, `kbd.pak`, `fs.pak`, `kheap.pak` (얇은 함수 포인터 래퍼), `endian.pak` (헤더 인라인).
* **`cmd_*` 분리**: `sched.c` (`cmd_tasks`/`kill`/`bg`), `pakreg.pak` (`cmd_paks`), `bf64fs.c` (`cmd_dir`/`cd`/`mkdir`/`rmdir`/`del`/`rename`/`run`) 출력부를 `TERMINAL.SYS`로 이관.
* **대형 `.bss` 5종 동적화**: `s_vcs[1..3]` (VT 지연 할당), `s_zero_chunk`, `s_slot_buf`, `s_pak_dir_buf`, `s_ahci_dma` → `.bss` 약 `60 KB` 절감.
* **`ATLS` 확장**: `ATLS_MAX_FILES` `8` → `16`, `ATLS_DIR_SYSTEM_PAK` 및 파일별 **FNV-1a 체크섬** 필드 추가.

### 3.2 하드코딩 축소 및 단일 출처화
* **`sources/bf64_paths.h`**: 시스템 폴더(`SYSTEM`, `PAK`, `TOOL`), 코어 파일명(`KERNEL.SYS`, `OS.SYS`, `TERMINAL.SYS`, `SETUP.SYS`), 기본 `PATH`, 제한값 통합 정의.
* **메모리맵 일원화**: `linker.ld` · `Makefile` · `build_img.py` 공통 참조, UI 문구에서 고정 HEX 주소 제거.
* **매직 넘버 제거**: `Bf64Status`, `DiskInstallState` enum 통일 및 `0x00200000U`/`BF_WORK_PROG_ADDR` 동적 버퍼 전환.

### 3.3 일반 터미널 메시지 표준화
* 선행 `\n?`, `ALL CAPS ... ERROR`, `****`, `SEARCHING FOR`/`LOADING`/`SAVING`/`BREAK` 제거 → 소문자 접두사 + trailing `\n`의 간결한 터미널 형식(`TERMINAL.SYS`의 `term_print_error()`로 일원화).

| 기존 (C64 스타일) | 변경 (`b3.0` 일반 터미널 스타일) |
| :--- | :--- |
| `**** BF64 Atlas (VT1) ****` | `BF64 Atlas b3.0` |
| `\n?SYNTAX ERROR` | `error: invalid syntax\n` |
| `\n?FILE NOT FOUND ERROR` | `error: file not found\n` |
| `\n?DIRECTORY NOT FOUND` | `error: directory not found\n` |
| `\n?DIRECTORY NOT EMPTY` / `IN USE` | `error: directory not empty\n` / `error: directory is in use\n` |
| `\n?ACCESS DENIED (SYSTEM FILE)` | `error: permission denied (system file)\n` |
| `\n?FILE EXISTS ERROR` | `error: file already exists\n` |
| `\n?DEVICE NOT PRESENT ERROR` | `error: device not found\n` |
| `\n?DISK FULL OR WRITE ERROR` | `error: disk full or write failed\n` |
| `\n?OUT OF MEMORY ERROR` | `error: out of memory\n` |
| `\n?TASK NOT FOUND` | `kill: task not found\n` |
| `\n?CANNOT KILL KERNEL (BF64.SYS)` | `kill: cannot terminate KERNEL.SYS\n` |
| `\n?TASK FAULT: #DE` | `fault: task terminated (#DE)\n` *(BG 로그; FG는 중립 모달)* |
| *(신규 `IN-USE`)* | `error: file is in use (close or kill task first)\n` |
| *(신규 `HW-RO` / `SW-RO`)* | `error: disk is write-protected (HW-RO)\n` / `error: volume is read-only (SW-RO)\n` |
| `SEARCHING FOR HELLO.BF` / `LOADING` | `loading HELLO.BF...\n` |
| `SAVING HELLO.BF` / `BREAK` | `saved HELLO.BF\n` / `^C (interrupted)\n` |

### 3.4 동시 다중 앱 재배치 로더 (`s_app_slot_busy` 제거)
* `C:\TOOL\*.SYS`, `C:\SYSTEM\PAK\*.PAK`, 외부 `BF64APP`를 `ld --emit-relocs` (기준 `0x00000000`)로 링크하고 `build_img.py`가 `R_386_32` 오프셋 테이블을 첨부.
* 로드 시 `base = kalloc(image_size + bss_size, child_tid)`로 인스턴스별 메모리 할당 및 재배치 적용 → **여러 VT에서 `EDIT.SYS` 2개 + `BF64 Panic` + `SETTINGS.SYS` 동시 실행 가능**.
* 종료/Fault/`KILL` 시 `kfree_by_owner(child_tid)`로 코드·BSS·동적 힙 일괄 회수.
* `reloc_count == 0`인 구버전 고정 주소 `BF64APP`는 하위 호환 경로 유지.

### 3.5 빨간 줄 없는 중립 Fault 오류 창
* **대상**: 포그라운드 앱/도구 예외 종료 시 해당 VT 버퍼에만 표시 *(백그라운드 `BG` 태스크는 1줄 로그만 출력)*.
* **스타일**: 밝은 회색 모달(`0x70`: 검정 글자 on 밝은 회색), 단선 ASCII 테두리, **빨간색/빨간 줄 없음**.
* **내용**: 프로그램명·`TID`, 예외 약어/설명, `EIP`/`ERR`, 회수 메모리(`Reclaimed N KB`), `[ Press ENTER or ESC to close ]`.
* **안정성**: `TUI.PAK` 의존 없이 커널 `idt.c` 내부 경량 루틴(~150 B)으로 직접 렌더링.

### 3.6 `PATH` 실행 검색 경로 & 도구 분리 (`C:\TOOL\*.SYS`)
* **`PATH` 설계 (경량 · `OSCFG` 영구 저장)**:
  * 기본값: **`C:\TOOL;C:\SYSTEM`** (최대 `128 B`, `;` 구분, 최대 8개 항목).
  * 명령어:
    * `PATH` — 현재 검색 경로 출력
    * `PATH <DIR1;DIR2;...>` — 검색 경로 변경 및 `OSCFG` 저장
    * `PATH RESET` — 기본값(`C:\TOOL;C:\SYSTEM`) 복원
  * **탐색 순서** (`FORMAT`, `MYTOOL.SYS`, `RUN MYTOOL.SYS` 등 경로 미지정 입력 시):
    1. 명시적 드라이브/경로(`\`, `X:`, `.\`, `..\`)가 있으면 해당 위치만 탐색
    2. 없으면 **현재 작업 디렉토리** 우선 탐색
    3. 그래도 없으면 **`PATH` 순서대로** 탐색 (`<NAME>.SYS` 우선, `.SYS` 생략 시 자동 보완)
  * **효과**: 새 도구를 `C:\TOOL\`에 복사하거나 사용자 폴더를 `PATH`에 추가하는 것만으로 커널/셸 재컴파일 없이 어디서나 실행 가능 (`kernel.c`의 `"BF"`/`"EDIT"` 하드코딩 분기 완전 제거).
* **`TERMINAL.SYS` 내장 명령**: `CD`, `X:`, `DIR`, `MKDIR`/`MD`, `RMDIR`/`RD`, `DEL`/`SCRATCH`, `RENAME`, `VER`, `SYSINFO`/`MEM`, `CLS`, `TASK LIST`/`LS` *(별칭 `TASKS`/`PS`)*, `KILL`, `BG`, `PAKS`, `VOL`, `PATH`, **`APP` (`LIST`/`INFO`)**, **`INSTALL`**, **`UNINSTALL`**, `SYSTEM`, `RUN`, `REBOOT`, `SHUTDOWN`.
* **독립 도구 (`C:\TOOL\*.SYS`)**: `BF.SYS`, `EDIT.SYS`, `FM.SYS`, **`TASK.SYS`**, `FORMAT.SYS`, `DEFRAG.SYS`, `CONVERT.SYS`, `SETTINGS.SYS`, `HELP.SYS`.

### 3.7 디스켓 & 볼륨 `RO` / `RW` 체계 (`VOL` 명령)
* **`HW-RO`**: 82077AA FDC `0x04` (`ST3 bit 6 WP`, 디스크 교체 시 재조회) + 쓰기 시 `ST1 bit 1 (NW)` 즉시 `BF64_ERR_HW_RO`. `SYSTEM`으로도 우회 불가.
* **`SW-RO`**: BFFS 슈퍼블록 `BFFS_FLAG_RO (0x02)`(영구) + 런타임 `s_vol_ro[]`(`/T` 임시). `VOL X: RW` 해제, `SYSTEM` 우회 가능.
* **명령어**: `VOL [X:]` / `VOL X: RO [/T]` / `VOL X: RW`. `DIR`·드라이브 선택 창에 `[RW]`/`[SW-RO]`/`[HW-RO]` 배지 표시.
* `.BFC` 캐시는 `RO` 볼륨에서 저장만 생략하고 정상 실행.

### 3.8 사용 중(`IN-USE`) 파일 · 프로그램 보호 (`SYSTEM DEL` · `EDIT` 포함 차단)
* 커널 테이블 `s_inuse[MAX_INUSE]` (`dev_id`, `parent_dir_id`, `base[25]`, `ext[9]`, `refcnt`).
* 로드·실행 시 `fs_inuse_acquire()`, 종료/Fault/`KILL`/언로드 시 `fs_inuse_release()`.
* 대상: 상주 코어(`KERNEL.SYS`, `OS.SYS`, `TERMINAL.SYS`), 실행 중 도구/외부 `BF64APP`, 로드된 `.PAK`, 실행 중인 `.BF`.

| 대상 상태 | `DEL` / `SYSTEM DEL` | `RENAME` / `SYSTEM RENAME` | `SAVE`(덮어쓰기) | `EDIT` 등 편집/저장 | `RMDIR`(하위 포함) | `SYSTEM KILL` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`refcnt > 0` (`IN-USE`)** | **차단** | **차단** | **차단** | **차단** *(읽기 전용)* | **차단** | 허용 *(종료 후 `refcnt` 감소)* |
| **`refcnt == 0` (미사용)** | 권한 규칙 따름 | 권한 규칙 따름 | 권한 규칙 따름 | 권한 규칙 따름 | 권한 규칙 따름 | - |

* **`EDIT.SYS`**: 열기 시 `fs_inuse_check()`로 사용 중이면 읽기 전용(수정/저장 불가), 저장 시 `fs_write_raw_file()` 이중 차단 (`BF64_ERR_IN_USE`).
* **`SYSTEM RMDIR`**: 하위 `IN-USE` 사전 검사 후 하나라도 있으면 전체 중단.

### 3.9 선택적 무결성 검사 기반 복구 (`Repair`)
* **검사 대상**: MBR 부트 코드(`0x000..0x1BD`, 파티션 테이블 보존), `\SYSTEM`·`\SYSTEM\PAK`·`\TOOL` 폴더 속성, `\SYSTEM\KERNEL.SYS`(속성/64 KB/FAT 체인/FNV-1a), `ATLS` 전체 모듈(속성/크기/`SYS1`·`PAK1` 헤더/FNV-1a).
* **동작**: 전원 `OK` → 쓰기 `0 B` 종료; `MISSING`/`CORRUPT`(체크섬 불일치 포함) 존재 → 요약·용량 확인·`[Y/N]` 승인 후 **해당 파일만 선별 재기록**. 사용자 파일·`OSCFG` 100% 보존.
* **Setup 설치 · 복구 진행 표시 개선**:
  * 기존 고정 문구(`"Installing system modules (\SYSTEM, \TOOL)..."`)를 제거하고 **현재 설치·복구 중인 실제 파일/앱 이름**을 표시합니다 *(예: `"Installing KERNEL.SYS..."`, `"Installing OS.SYS..."`, `"Installing FM.SYS..."`, `"Installing TUI.PAK..."` + 파일 단위 진행률 갱신)*.
* **`Upgrade` 모드**: 기존 버전 < 설치 버전 시 대상 버전 파일 전체 교체 유지.

### 3.10 기본 앱 개선 (`EDIT.SYS` 무제한 줄 · `Save As...` & `BF.SYS` TUI 전환)
* **`EDIT.SYS` ([edit_sys.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/apps/edit_sys.c#L26))**:
  * **160줄 제한 제거**: 고정 `ED_MAX_LINES (160)` 배열(`s_lines`, `s_len`)을 **`kheap` 기반 동적 확장 줄 버퍼**(예: `realloc`/배열 증설)로 교체해 가용 RAM 한도 내에서 대용량 문서 편집 지원 (`bf64_edit.c` 예제도 동일 기준 정리).
  * **`Save As...` 추가**: 새 드라이브/폴더/파일명을 입력받는 저장 다이얼로그 추가. `IN-USE`, `HW-RO`/`SW-RO`, `SYSTEM` 권한 검사를 동일하게 통과하며, 저장 성공 시 현재 문서의 활성 경로·수정 플래그를 갱신.
* **`BF.SYS` TUI 앱 전환 ([bf_sys.c](file:///home/antigravity/ImMine07/BF64-b3.0/sources/bf/bf_sys.c))**:
  * 기존 줄 번호/명령어 기반 `BF>` 셸을 **`TUI.PAK` 기반 전체 화면 TUI 앱**으로 전환.
  * **화면 구성**:
    * 상단 바: 현재 파일명 + 엔진 모드(`[Classic]` / `[Optimize + .BFC]`)
    * 중앙 영역: 코드 편집 영역(가변 줄 수) ↔ 실행/출력 콘솔 영역 전환 또는 분할 뷰
    * 하단 단축키 바: `Run`, `Open`, `Save`, `Save As`, `New`, `Settings`(Classic/Optimize 전환), `Exit`
  * **호환성**: `BF RUN <FILE.BF>` 직접 실행 및 `BG <FILE.BF>` 백그라운드 실행 CLI 경로는 그대로 유지.
* **기본 TUI 파일 관리자 (`C:\TOOL\FM.SYS`)**:
  * **실행**: `FM [PATH]` (기본: 현재 작업 디렉토리, `TUI.PAK` 기반 독립 재배치 자식 태스크).
  * **화면 구성**: 상단 경로 + 볼륨 상태 배지(`[RW]` / `[SW-RO]` / `[HW-RO]`), 중앙 목록(`NAME | EXT | SIZE | ATTR | IN-USE`), 하단 단축키 안내 + 여유 공간.
  * **탐색 (방향키 기반)**:
    * `↑` / `↓` (및 `PgUp`/`PgDn`/`Home`/`End`): 동일 디렉토리 내 항목 이동
    * `←` (및 `Backspace`): 상위 디렉토리(`..`)로 이동
    * `→`: 선택한 하위 디렉토리로 진입 *(디렉토리가 아닐 때만 무시)*
  * **파일 `Enter` → "Open with..." 실행 프로그램 선택 창**:
    * 디렉토리: 해당 폴더로 진입
    * **파일(비-디렉토리)**: 즉시 실행하지 않고 **어떤 프로그램으로 열지 묻는 모달 표시**
      * `Run as SYS1 App` (`.SYS` 모듈일 때 강조)
      * `Run with BF.SYS` (Brainfuck 인터프리터)
      * `Open in EDIT.SYS` (`IN-USE`면 읽기 전용 안내)
      * `Custom Command...` (`PATH` 검색 포함) / `Cancel`
  * **현대 OS 스타일 단축키**:
    * `Ctrl+C` 복사 · `Ctrl+X` 잘라내기 · `Ctrl+V` 붙여넣기 *(공용 FS 복사 API 연동)*
    * `F2` 이름 변경 · `Del` 삭제 *(확인 후 실행, `IN-USE`/`RO`/`SYS` 규칙 동일 적용)*
    * `Ctrl+N` 새 폴더 (`MKDIR`) · `Ctrl+L` 경로 직접 이동 / 드라이브 전환 (`A:`..`Z:`)
    * `Ctrl+R` / `F5` 새로고침 · `Esc` / `Ctrl+Q` 종료
* **TUI 작업 관리자 (`C:\TOOL\TASK.SYS`)**:
  * **실행**:
    * `TASK` (인자 없음) → TUI 작업 관리자 실행 (`TUI.PAK` 기반 독립 재배치 자식 태스크)
    * **`TASK LIST` (별칭 `TASK LS`)** → 기존 `TASKS`와 동일하게 실행 중 태스크 목록을 CLI 텍스트로 즉시 출력 *(기존 `TASKS`/`PS`도 호환 별칭으로 유지)*
  * **실시간 갱신**: `g_ticks` (PIT 100 Hz) 기준 `0.5s` 또는 `1s` 주기로 자동 갱신.
  * **상단 시스템 리소스 요약 바**:
    * **CPU 사용률**: 직전 샘플 대비 전체 틱(`Δtotal`)과 유휴(`KERNEL.SYS` hlt)/실행 틱(`Δused`)으로 전체 `CPU%` 및 ASCII 게이지 바(`[###-------] 30%`) 표시
    * **메모리 사용량**: `kheap_stats()` 기반 `Used / Total KB (Free KB)` 및 ASCII 게이지 바 표시
    * 실행 중 태스크 수, `Uptime`, 현재 정렬 기준 및 `PAUSED` 상태 표시
  * **태스크 목록 컬럼**: `TID | VT | NAME | PRIV | STATE | CPU% | MEM(KB) | TICKS`
    * 태스크별 **`CPU%`**: 직전 샘플 대비 `Δtask_ticks / Δtotal_ticks × 100` (소수 1자리 `xx.x%`)
    * 태스크별 **`MEM(KB)`**: `Stack(16 KB) + Static + Heap` 실시간 합산
  * **현대 OS 스타일 단축키**:
    * `↑` / `↓` 태스크 선택 · `Tab` 정렬 전환 (`CPU%` ↔ `MEM` ↔ `TID`)
    * `Del` / `Ctrl+K` 선택 태스크 종료 (`USER` → `USER` 태스크, `SYSTEM` → `SYSTEM`/`USER` 태스크 종료 가능, `KERNEL`은 `SYSTEM`에서도 보호)
    * `Space` 실시간 갱신 일시정지/재개 · `F5` / `Ctrl+R` 즉시 새로고침 · `Esc` / `Ctrl+Q` 종료

### 3.11 프로그램 설치 · 등록 (`C:\SYSTEM\APPS.DB` · `C:\APPS\`)
* **목적**: 추후 서드파티 32비트 앱(`BF64APP`, `SYS1`)과 기본 도구를 일관된 방식으로 설치·조회·연결·제거할 수 있는 경량 앱 레지스트리 기반을 미리 마련합니다.
* **레지스트리 포맷 (`C:\SYSTEM\APPS.DB`)**:
  * 경량 고정 크기 엔트리 배열(매직 `"APDB"`, 버전 `1`).
  * 항목 필드: `app_name` (표시/실행 이름), `exec_path` (예: `\TOOL\EDIT.SYS`, `\APPS\CALC\CALC.SYS`), `version`, `owner` (`SYS` / `USR`), `assoc_ext` (연결 확장자, 예: `.BF` → `BF.SYS`, `.TXT` → `EDIT.SYS`), `flags` (`BUILTIN` / `REMOVABLE`).
* **기본 내장 등록 (`C:\TOOL\` TUI · 시스템 앱 전체)**:
  * Setup 설치/업그레이드 시 **`BF.SYS`**, **`EDIT.SYS`**, **`FM.SYS`**, **`TASK.SYS`**, **`FORMAT.SYS`**, **`DEFRAG.SYS`**, **`CONVERT.SYS`**, **`SETTINGS.SYS`**, **`HELP.SYS`** 모두를 `APPS.DB`에 `BUILTIN` / `SYS` 소유로 자동 등록합니다 *(기본 연결: `.BF` → `BF.SYS`, `.TXT` → `EDIT.SYS`)*.
* **명령어**:
  * `INSTALL <X:>` — 외부 `BF64APP` 디스크의 앱(및 동반 `.PAK`)을 `C:\APPS\<NAME>\`에 복사하고 `APPS.DB`에 `USR` 소유로 등록
  * `INSTALL <PATH\APP.SYS> [NAME]` — 로컬 `.SYS` 모듈을 `C:\APPS\`로 복사하거나 현 위치 기준으로 등록
  * `APP LIST` *(별칭 `APPS`)* — 설치·등록된 프로그램 목록, 버전, 경로, 소유권(`SYS`/`USR`) 출력
  * `APP INFO <NAME>` — 상세 정보(경로, 크기, 연결 확장자, `IN-USE` 여부) 출력
  * `UNINSTALL <NAME>` — `IN-USE` 및 권한 확인 후 등록 해제 및 `C:\APPS\<NAME>\` 정리 *(기본 `BUILTIN`/`SYS` 도구는 `USER` 권한에서 제거 차단)*
* **기존 시스템 연동**:
  * **`FM.SYS` 연동**: 파일에서 `Enter` 시 표시되는 "Open with..." 창이 **`APPS.DB`의 등록 프로그램 목록**을 동적으로 읽어 표시 (새 앱을 설치하면 자동으로 후보에 등장).
  * **`PATH` 연동**: 등록된 `app_name`은 `PATH`에 없어도 셸에서 바로 실행 가능.
  * **안전성**: `IN-USE` 중인 앱은 `UNINSTALL` 차단 (`error: file is in use`); `HW-RO`/`SW-RO` 볼륨은 설치/제거 차단; `Repair`는 기본 시스템(`ATLS`) 항목만 검사·복구하고 사용자 설치 앱(`C:\APPS\*`, `USR` 엔트리)은 100% 보존.

### 3.12 코드 분할 & 문서 동기화
* `bf64fs.c` (2,900줄) → `fs_bffs.c`, `fs_legacy.c`, `fs_sysmod.c` 분할 + `sources/tests/` & `make test` / `make dist`.
* `SYS_ABI_VER = 2` 확정, 빌드 번호(`2026.xxxxx`)는 `SETTINGS → System Info` 및 Panic BSOD에만 표시; `README.md`, `CHANGELOG.md`, `SETUP.SYS`, `HELP.SYS` 동기화.

### 3.13 `E820` 최대 RAM 확장 (Phase 9.1) & `BASIC.SYS` 통합 런타임 (Phase 9.2)
* **Phase 9.1 — `INT 15h E820` 32비트 최대 RAM(~3.5 GB) `kheap` 확장 + `krealloc`**:
  * `stage2.S`에서 BIOS `INT 15h, EAX=0xE820` 메모리 맵을 수집해 커널에 전달하고, `kheap.c`의 기존 128 MB 상한을 해제해 32비트 주소 공간 내 PCI MMIO 홀 아래 실가용 연속 RAM 전체(최대 ~3.5 GB, 4 GB VM 기준)를 동적 힙으로 관리.
  * `krealloc()`을 커널 및 `KHeapPakApi`에 추가해 대용량 배열·문서·바이트코드 버퍼의 유연한 동적 확장을 지원하고, `SYSINFO` / `TASK.SYS`의 대용량 RAM(MB 단위) 표시 정비.
* **Phase 9.2 — `C:\TOOL\BASIC.SYS` (QBasic 1.1 + C64 BASIC v2 통합 런타임)**:
  * **이중 표준 통합 문법**:
    * **QBasic 1.1**: 줄 번호 선택, 라벨(`Main:`), `IF...THEN...ELSE...END IF`, `WHILE...WEND`, `DO...LOOP`, `SUB`/`FUNCTION`, `LOCATE`, `COLOR`, `CLS`, `INKEY$`, `TIMER`, `SLEEP`, `RND`, `RANDOMIZE`, `DIM`/`REDIM`(32비트 `kheap` 동적 할당).
    * **C64 BASIC v2**: 줄 번호(`10`, `20`...), `?`(`PRINT` 축약), `GET A$`, `PRINT CHR$(147)`, `TI`/`TI$`, `DATA`/`READ`/`RESTORE`, `SPC()`/`TAB()`, `ON ... GOTO/GOSUB`, `PEEK`/`POKE`.
  * **가상 64 KB `PEEK` / `POKE` 샌드박스**:
    * 실행 인스턴스마다 `kheap`에 독립 64 KB 가상 RAM(`$0000~$FFFF`)을 부여해 실제 커널 메모리를 절대 침범하지 않음 (종료·`KILL`·Fault 시 자동 해제, 다중 VT 격리).
    * C64 가상 MMIO 매핑: `$0400~$07E7`(40×25 화면 RAM), `$D800~$DBE7`(색상 RAM), `$D020/$D021`(테두리/배경색), `$00C6`/`$00A2`(키보드/지피 타이머), 그 외 주소는 일반 가상 RAM.
  * **실시간 실행 / 캐싱·최적화 모드 설정 (`BF.SYS` 동일 UX)**:
    * **`[Classic]`**: 소스에서 실시간 인터프리터 직실행 (`.BSC` 캐시 미생성).
    * **`[Optimize + .BSC]`**: 토큰화·점프/라벨 테이블 사전 계산 및 동일 폴더 `<NAME>.BSC` 캐시 저장 (`"BSC1"` 매직 + 원본 길이 + FNV-1a 32비트 해시 일치 시 파싱 생략, 수정 시 자동 재컴파일, `HW-RO`/`SW-RO` 볼륨에서는 저장 생략 후 RAM 실행).
    * `BASIC.SYS` TUI IDE(`F6`/Settings) 및 `SETTINGS.SYS`에서 모드 전환·`OSCFG` 영구 저장.
  * **TUI IDE & CLI 연동**: 풀스크린 편집기(`F5` 실행, `F6` 모드 전환, 열기/저장/Save As) + `BASIC RUN <FILE.BAS>` / `BG <FILE.BAS>` + `APPS.DB` `.BAS` 확장자 자동 연결.

### 3.14 `HTML.SYS` & HTML 기반 도움말 체계 (Phase 10.1 ~ 10.3)
* **Phase 10.1 — `C:\TOOL\HTML.SYS` UTF-8 전용 HTML 리더**:
  * **모듈 & 연동**: 독립 재배치 `C:\TOOL\HTML.SYS` (`APPS.DB` `.HTM`/`.HTML` 확장자 자동 연결, `HTML <FILE.HTM>` 또는 `FM.SYS` 연동 실행, `kheap` 동적 버퍼로 대용량 문서 지원).
  * **UTF-8 전용 디코더 (영문·기호·특수문자 우선, 한글 추후 지원)**: UTF-8(1~4바이트) 디코딩, UTF-8 BOM(`EF BB BF`) 자동 제거, 영문(ASCII)·기호·특수문자(화살표 `→`/`←`, 불릿 `•`, 대시 `—`/`–`, 따옴표 `“”`/`‘’`, 저작권 `©`/`®`, 수학 `±`/`×`/`÷`, 박스 문자 등) 글리프 매핑 및 HTML 엔티티(`&lt;`, `&gt;`, `&amp;`, `&quot;`, `&nbsp;`, `&#NN;`, `&#xHH;`) 디코딩. *(한글 등 CJK는 추후 단계에서 확장하며 미지원 문자는 대체 문자로 표시)*
  * **태그별 폰트 크기 조절 & 그래픽 렌더링 (표준 VGA `640×480×16`, Mode 12h)**:
    * 내장 `8×16` / `8×8` 영문·기호 비트맵 폰트를 기반으로 HTML 태그에 맞춰 **실제 글자 크기를 가변 스케일링**해 렌더링:
      * `<h1>`: 대형(3× / 24×48 px, 굵게), `<h2>`: 중대형(2× / 16×32 px), `<h3>`: 중형(1.5× / 12×24 px), `<h4>`·본문(`<p>`): 기본(1× / 8×16 px), `<h5>`·`<h6>`·`<small>`: 소형(8×8 px).
    * 스타일 태그: `<b>`/`<strong>`(굵게), `<i>`/`<em>`(기울임), `<u>`(밑줄), `<hr>`(수평선), `<pre>`/`<code>`(고정폭 배경 박스), `<ul>`/`<ol>`/`<li>`(불릿/번호 들여쓰기), `<blockquote>`(좌측 인용선), `<a href="...">`(색상+밑줄, 로컬 `.HTM` 이동·`#anchor` 점프·히스토리 뒤로가기), 단순 `<table>` 지원; `<script>`/`<style>`/주석 무시.
  * **조작**: `↑/↓`/`PgUp`/`PgDn`/`Home`/`End` 스크롤, `Tab`/`Enter` 링크 이동, `Backspace` 뒤로가기, `F3` 열기, `F1` 문서 정보, `ESC` 종료(종료 시 `80×25` 텍스트 모드 자동 복원).
* **Phase 10.2 — HTML 리더 기반 도움말 표시 도구 (`C:\TOOL\HELP.SYS` 개편)**:
  * 기존 3페이지 고정 텍스트 `HELP.SYS`를 `HTML.SYS` 기반 **HTML 도움말 뷰어**로 전환.
  * 도움말 저장 경로 **`C:\SYSTEM\HELP\`** 정의: `HELP` 실행 시 `C:\SYSTEM\HELP\INDEX.HTM` 목차 표시, `HELP <APP|TOPIC>`(예: `HELP EDIT`, `HELP BASIC`, `HELP FM`) 입력 시 해당 `<TOPIC>.HTM`을 직접 오픈.
  * 목차 복귀(`Home`/`H`), 하이퍼링크 탐색(`Tab`/`Enter`), 뒤로가기(`Backspace`), 문서 누락 시 안전한 기본 안내 폴백 제공.
* **Phase 10.3 — 프로그램별 HTML 도움말 문서 제작 & 연동**:
  * OS 셸·명령어 및 전체 기본 앱용 영문 HTML 도움말 문서(`INDEX.HTM`, `SHELL.HTM`, `BF.HTM`, `BASIC.HTM`, `EDIT.HTM`, `FM.HTM`, `TASK.HTM`, `SETTINGS.HTM`, `FORMAT.HTM`, `DEFRAG.HTM`, `CONVERT.HTM`, `HTML.HTM`) 작성 및 `C:\SYSTEM\HELP\` 배포(`ATLS`·Setup 설치/Repair 포함).
  * 각 TUI 앱에서 `F1` 단축키로 해당 앱의 HTML 도움말을 즉시 열 수 있도록 연동.
* **Phase 10.4 — PS/2 마우스 드라이버 (`IRQ 12` · `mouse.pak`)**:
  * 표준 i8042 PS/2 마우스(`IRQ 12` / 벡터 `0x2C`, 3바이트 이동·버튼 + IntelliMouse 4바이트 휠 자동 감지) 드라이버 구현 및 `"mouse.pak"` 공용 API 등록.
  * 듀얼 모드 커서: VGA `640×480` 그래픽 모드(`HTML.SYS`/`HELP.SYS`) 화살표 픽셀 커서(링크 클릭·우클릭 뒤로가기·휠 스크롤) + `80×25` 텍스트 모드(TUI 앱 공통) 반전 블록 커서(클릭 선택·더블클릭 실행·휠 스크롤). 마우스 미연결 시 키보드 100% 폴백.

---

## 4. 단계별 구현 로드맵 (10단계)

```mermaid
flowchart LR
    P1["Phase 1: 기반 정리\n(KERNEL.SYS 개명, bf64_paths.h,\nBf64Status, bf64fs 분할)"] --> P2["Phase 2: 메모리 · RO/RW · Fault\n(0x00200000 수정, BSS 동적화,\nVOL, 중립 Fault 창)"]
    P2 --> P3["Phase 3: 권한 · 계층 · 메시지\n(KERN>SYS>USR, OS+TERM,\n3.1 OS 종속/중계 · DIR 정비)"]
    P3 --> P4["Phase 4: 재배치 · PAK · IN-USE\n(R_386_32 로더, C:\\SYSTEM\\PAK\\,\nSYSTEM DEL·EDIT 차단)"]
    P4 --> P5["Phase 5: PATH · 도구 분리\n(범용 SYS1, FORMAT/DEFRAG/\nCONVERT/SETTINGS/HELP)"]
    P5 --> P6["Phase 6: APPS.DB · 기본 앱 개편\n(INSTALL/UNINSTALL, EDIT 무제한,\nBF.SYS TUI 전환)"]
    P6 --> P7["Phase 7: 선택적 Repair · 복구 고도화\n(Setup 파일명 표시,\nFNV-1a 체크섬 복구, C:\\APPS\\ 보존)"]
    P7 --> P8["Phase 8: 신규 기본 TUI 앱 · 마감\n(FM.SYS 파일 관리자, TASK.SYS,\nABI v2 · 문서 동기화)"]
    P8 --> P91["Phase 9.1: E820 최대 RAM 확장\n(E820 ~3.5GB 힙 + krealloc,\n대용량 RAM 표시 정비)"]
    P91 --> P92["Phase 9.2: BASIC.SYS\n(QBasic + C64 v2, 가상 POKE,\nClassic / Optimize+.BSC 설정)"]
    P92 --> P101["Phase 10.1: HTML.SYS\n(UTF-8 영문·기호 HTML 리더,\nVGA 640x480 태그별 크기 조절)"]
    P101 --> P102["Phase 10.2: HTML 도움말 뷰어\n(HELP.SYS 개편, C:\\SYSTEM\\HELP\\,\nHELP <TOPIC> · 링크/뒤로가기)"]
    P102 --> P103["Phase 10.3: 프로그램별 HTML 도움말\n(셸·전체 기본 앱 .HTM 문서,\nSetup 배포 · 앱 내 F1 연동)"]
    P103 --> P104["Phase 10.4: PS/2 마우스 드라이버\n(IRQ 12 · mouse.pak · 휠,\n640x480 픽셀 + TUI 텍스트 커서)"]
```

| 단계 | 주요 작업 | 예상 크기 | 완료 검증 기준 |
| :--- | :--- | :--- | :--- |
| **Phase 1** | `BF64.SYS` → `KERNEL.SYS` 개명(구버전 업그레이드 호환), `bf64_paths.h`, `Bf64Status`/`DiskInstallState`, `bf64fs.c` 3파일 분할, `make test` | `kernel` ~64.9 KB | 기존 기능 100% 유지 + `v2.x → b3.0` 감지 *(완료: `87b36f7`)* |
| **Phase 2.1** | **Setup 실시간 설치 프로그램명 표시** (`fs_sysmod.c`: `"/SYSTEM, /TOOL"` 고정 문구 제거 → `Installing KERNEL.SYS/OS.SYS/BF.SYS/EDIT.SYS...` + 파일 단위 진행률) | `kernel` +~30 B | FD 부팅 → Setup 설치 중 실제 앱명 순차 표시 *(완료: `06d1474`)* |
| **Phase 2.2** | **대형 `.bss` 동적화/절감 (`-44 KB`)** (`fs_zero_chunk` 제거, `s_pak_dir_buf` → `kalloc` + NULL 가드, `AHCI_DMA_MAX_SECS 32→8`) | `.bss` -44 KB | FD/HDD 부팅, `FORMAT`/`DIR`/`CONVERT` 정상, 힙 누수 `0` *(완료: `b4dfea1`)* |
| ~~**Phase 2.3**~~ | ~~**커널 링크 크기 여유 확보** (`-ffunction-sections -fdata-sections` + `--gc-sections` 단독 적용, `app.ld`/`dynpak.ld` `KEEP` 보강 — `-fomit-frame-pointer` 제외)~~ | ~~`kernel` 여유 확보~~ | ~~VirtualBox FD 부팅 → `SETUP.SYS` 진입 무패닉 단독 확인~~ *(취소 — Phase 2.2로 롤백)* |
| **Phase 2.3 (대체)** | **확장 RAM 고메모리 커널 로더 (`0x00100000+`, x86 최대 14 MB)** (`boot.S`/`mbr.S`/`stage2.S` 4섹터 Unreal Mode 로더, `linker.ld` `0x00100000`, `kheap` `__bss_end` 동적 시작, 동적 `ATLS`/커널 크기) | 상한 **14 MB** | FD 부팅 → Setup 설치 → HDD 부팅 + 호스트 테스트 통과 *(완료: `1e346bf`, Build `2026.00053`)* |
| **Phase 2.4** | **빨간 줄 없는 전체 화면 Fault 오류 화면** (`idt.c`: 포그라운드 예외 시 `0x1F` 블루 + `0x70` 라이트그레이 전체 화면, BG 태스크는 1줄 로그 유지) | `kernel` +~800 B | `BF64 Panic` 실행 시 전체 화면 Fault 출력 및 `ENTER`/`ESC` 셸 복귀 *(완료: `fef066c`, Build `2026.00055`)* |
| **Phase 2.5** | **디스켓 `HW-RO` / 볼륨 `SW-RO` & `VOL` 명령** (`fdc.c` `0x04` WP 감지, `BFFS_FLAG_RO`/`/T`, `VOL [X:] [RO [/T]\|RW]`, `.BFC` RO 생략) | `kernel` +~550 B | `VOL C: RO /T` 쓰기 차단·`RW` 해제, 플로피 `HW-RO` 감지 *(완료: `74cbe73`, Build `2026.00056`)* |
| **Phase 3** | **3단계 권한(`KERN > SYS > USR` + `BFFS_ATTR_KERN`)** + 백그라운드 `OS.SYS`(`TID 1`, `SYS`) + VT별 `TERMINAL.SYS`(`TERM#1..#4`, `SYS`, 재진입 재생성) + **일반 터미널 메시지 전환** | `OS` 9.8 KB, `TERM` 6.1 KB | `KERN`/`SYS`/`USR` 구분 + `KERNEL.SYS` 쓰기/종료 차단 + C64 `?ERROR` 제거 *(완료: `4c342f1`, Build `2026.00058`)* |
| **Phase 3.1** | **`TERMINAL.SYS`의 `OS.SYS` 종속화 · 도구/PAK 중계 & `DIR` 정비** (`KERNEL.SYS`는 `OS.SYS`만 로드 → `OS.SYS`가 `TERMINAL.SYS` 로드·`TERM#1..#4` 부모-자식 관리; 터미널의 도구 실행(`BF`/`EDIT`/`RUN`/내장 도구) 및 `PAK` 호출은 모두 `OS.SYS` `OsServiceApi` 경유; `DIR` 출력 **`NAME \| EXT \| OWNER \| SIZE`** 순 통일) | `OS` 11.0 KB, `TERM` 5.9 KB | `OS.SYS` 단독 부팅→`TERMINAL.SYS` 로드, 도구·PAK `OS.SYS` 중계, `OS.SYS` 종료 시 종속 `TERM` 정리, `DIR` `이름·확장자·소유자·크기` 출력 *(완료: `f743b0c`, Build `2026.00059`)* |
| **Phase 4** | `kalloc` + `R_386_32` 재배치 로더(`s_app_slot_busy` 제거) + 멀티슬롯 `PAK1`(`refcnt`) + `C:\SYSTEM\PAK\*.PAK` 분리 + **`IN-USE` 보호(`SYSTEM DEL`·`EDIT`·`SYSTEM RMDIR`) & 권한 차단 시 즉시 취소** | `EDIT` 7.0 KB, `EDITSTAT` 288 B | `EDIT.SYS`×2 + `BF64 Panic` 동시 실행, `IN-USE` 전면 차단, `EDIT SYSTEM/OS.SYS` 즉시 취소 *(완료: `40f7248`, Build `2026.00060`)* |
| **Phase 5** | **`PATH` (`C:\TOOL;C:\SYSTEM`, `OSCFG`)** + 범용 `SYS1` 로더 + `FORMAT`/`DEFRAG`/`CONVERT`/`SETTINGS`/`HELP` → `C:\TOOL\*.SYS` 분리 + **`OS.SYS` 종료 시 자동 재부팅 & 재부팅 후 전체 비정상 종료(전원 차단/패닉/OS 종료) TUI 안내** | `OS` 2.9 KB, `TERM` 5.6 KB, 도구 5종 각 2~3 KB | 새 도구 `PATH` 자동 실행, 삭제 시 `unknown command` 후 셸 유지, 모든 비정상 종료 후 다음 부팅 시 TUI 안내 *(완료: `261b67c` / Build `2026.00062`)* |
| **Phase 6** ✅ (`Build 2026.00063~00065`) | **`APPS.DB`/`C:\APPS\`/`INSTALL`/`UNINSTALL`/`APP LIST\|INFO`**(기본 `C:\TOOL\` 앱 자동 등록) + **`EDIT.SYS` 무제한 줄·`Save As...`** + **`BF.SYS` TUI IDE 전환** | `EDIT` 9.7 KB, `BF` 16.1 KB | 200+줄 편집·`Save As`, `BF.SYS` TUI IDE/`BF RUN` 일치, 16비트 모드 정상 종료 처리, 앱 설치·제거 완료 |
| **Phase 7** ✅ (`Build 2026.00066`) | **Setup 설치/복구 파일·앱명 표시** + **FNV-1a 체크섬 기반 선택적 `Repair`(`C:\APPS\*`·사용자 앱 보존)** | `kernel` +1.2 KB, `SETUP` 11.9 KB | 일부 파일 삭제·변조 시 선별 복구, 정상 시 쓰기 `0 B`, `C:\APPS\*` 보존 완료 |
| **Phase 8** ✅ (`Build 2026.00067~00070`) | **`FM.SYS` TUI 파일 관리자**(`↑/↓`/`←/→`, Computer 드라이브 뷰/로딩 표시, 프로그램 종료 즉시 복귀, `APPS.DB` 연동 Open with) + **`TASK.SYS` TUI 작업 관리자**(무깜빡임 실시간 CPU%·메모리 게이지 + `TASK LIST`/`LS`, `TASKS` 정리) + **Repair/Upgrade 문구 분리** + **`SYS_ABI_VER=2` 확정 & 문서 동기화** | `FM` 8.8 KB, `TASK` 5.0 KB | `FM` 드라이브 뷰·즉시 복귀·Open with, `TASK` 무깜빡임 실시간 갱신, ABI v2, 전체 회귀 테스트 통과 완료 |
| **Phase 9.1** ✅ (`Build 2026.00071`) | **`INT 15h E820` 32비트 최대 RAM(~3.5 GB) `kheap` 확장 + `krealloc`** (`stage2.S` E820 Usable RAM 탐지, `kheap.c` 128 MB 캡 해제·PCI MMIO 홀 보호, `KHeapPakApi::realloc` 노출, `SYSINFO`/`TASK.SYS`/`SETTINGS`/POST 대용량 RAM 표시 정비) | `stage2` 2 KB 내, `kernel` +576 B | 2~4 GB VM 실가용 RAM 전체 힙 인식, `krealloc` 확장/축소/재배치/OOM 검증 및 누수 `0` 완료 |
| **Phase 9.2** ✅ (`Build 2026.00072`) | **`C:\TOOL\BASIC.SYS` 통합 BASIC 런타임 (QBasic 1.1 + C64 BASIC v2)** (동적 힙 소스/`DIM` 배열/문자열, **가상 64 KB `PEEK`/`POKE` + C64 MMIO**, **`[Classic]` 실시간 실행 ↔ `[Optimize + .BSC]` 캐시·최적화 설정(`OSCFG` 저장)**, 게임용 `INKEY$`/`GET`/`LOCATE`/`COLOR`/`TIMER`/`SLEEP`/`RND`, TUI IDE/CLI/`.BAS` 연결) | `BASIC` 25.5 KB (`+24 B bss`) | QBasic 구조화 코드·C64 `POKE` 실행, `[Classic]`/`[Optimize+.BSC]` 전환 및 해시 히트·`RO` 안전 처리, 단위 테스트 0-누수 통과 완료 |
| **Phase 10.1** ✅ (`Build 2026.00087`) | **`C:\TOOL\HTML.SYS` UTF-8 전용 HTML 리더** (`vga12.pak` VGA `640×480×16` 플라나 드라이버, 영문·기호·특수문자 UTF-8 BOM/엔티티 디코딩, **태그별 폰트 크기 조절(`h1`~`h6`/`small`/`p`/`b`/`i`/`u`/`code`/`pre`/`blockquote`/`ul`/`ol`/`hr`/`table`/`a`)**, `#anchor`·로컬 `.HTM` 링크·히스토리 뒤로가기, 내장 테스트 문서 `@demo`/`@page2` + `samples/demo.htm`, `APPS.DB` `.HTM`/`.HTML` 연결) | `HTML` 16.4 KB (`+28 B bss`, ATLS 18.2 KB) | `h1`~`h6`/본문/`small` 크기별 그래픽 렌더링, UTF-8 영문·기호·특문 출력, 링크 이동·`s_owner_tid` 0-누수·종료 시 텍스트 모드 복원 완료 |
| **Phase 10.2** ✅ (`Build 2026.00097`) | **HTML 리더 기반 도움말 표시 도구 (`C:\TOOL\HELP.SYS` 개편)** (`html_core.h` 공유, 단일 **`BHP1` `.HLP` 패키지**(`C:\SYSTEM\HELP\ATLAS.HLP`) 로더, **`Tab` 목차 사이드바 토글**, `HELP` / `HELP <TOPIC>` / `HELP <PATH.HLP> [TOPIC]`, 하이퍼링크·히스토리 뒤로가기·`H` 홈·`F1` 패키지 정보·누락 폴백, `APPS.DB` `.HLP` 연결) | `HELP` 16.3 KB (`+31 B bss`, ATLS 17.7 KB) | `BHP1` 패키지 파싱, `Tab` 목차 열기/이동/선택/닫기, 링크·뒤로가기·폴백·`s_owner_tid` 0-누수 검증 완료 (`test_help_sys_b3_0.c`) |
| **Phase 10.3** ✅ (`Build 2026.00097`) | **프로그램별 HTML 도움말 문서 제작 & 연동** (`INDEX`/`SHELL`/`BF`/`BASIC`/`HTML`/`EDIT`/`FM`/`TASK`/`SETTINGS`/`FORMAT`/`DEFRAG`/`CONVERT` 12개 UTF-8 `.htm` 문서 및 목차 색인을 `C:\SYSTEM\HELP\ATLAS.HLP`에 단일 패키징, `ATLS[16]`·Setup 설치/FNV-1a Repair 포함, `FM`/`TASK`/`SETTINGS`/`BASIC` IDE `F1` 도움말 연동) | `ATLAS.HLP` 16.0 KB (12 토픽 + 색인) | 전 프로그램 `HELP <APP>` 및 TUI 앱 `F1`에서 전용 HTML 도움말 표시, `verify`/`check`/`test` 7종 전원 통과 |
| **Phase 10.4** ✅ (`Build 2026.00106`) | **PS/2 마우스 드라이버 (`IRQ 12` · `mouse.pak`) + 유휴 CPU 슬립(`TASK_WAIT`/`hlt`)** (i8042 PS/2 3바이트 + IntelliMouse 휠 4바이트 자동 감지, `irq12_stub` + `mouse.pak`, `640×480` 10×14 화살표 픽셀 커서 + `80×25` TUI 포인터 커서, `HTML`/`HELP`/`FM`/`TASK` 클릭·휠·우클릭 연동, `sched_sleep_ticks`/`sched_wake_tid`/`sched_wake_vt` 유휴 `hlt` CPU 로드 절감) | `kernel` +1.5 KB (206 secs) | VirtualBox/QEMU 마우스 이동·클릭·휠 스크롤 및 키보드 100% 폴백, 유휴 `TASK_WAIT`/`hlt` 단위 테스트(`[14]`/`[15]`) 통과 완료 |
