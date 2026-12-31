# BF64 Atlas 사용설명서 (User Manual)

**BF64 Atlas**에 오신 것을 환영합니다.  
이 설명서는 BF64 Atlas의 설치 및 선택적 복구, 가상 터미널(`Alt+F1..F4`), 권한 체계(`SYSTEM`), BFFS v1 파일 관리, 기본 응용 프로그램(`FM`, `TASK`, `EDIT`, `BF`, `BASIC`, `HTML`, `HELP`)과 PS/2 마우스 사용 방법을 안내합니다.

---

## 1. 시스템 요구사항 및 시작하기

### 권장 사양
- **CPU**: x86 32비트 호환 프로세서 (i386+ / x87 FPU)
- **메모리**: 4 MB 이상 RAM (최대 ~3.5 GB 확장 메모리 지원)
- **디스플레이 / 입력**: VGA 호환 어댑터(80×25 텍스트, 320×200×256, 640×480×16), PS/2 키보드, PS/2 마우스(선택 사항 — 키보드만으로도 모든 기능 사용 가능)
- **저장장치**: 1.44 MB 플로피(`A:`/`B:`) 및 IDE 또는 SATA(AHCI) 하드 디스크(`C:`..`Z:`)

### QEMU 실행 예시
```bash
# 1. 가상 하드 디스크 생성 및 설치 플로피로 부팅
qemu-img create -f raw hdd.img 16M
qemu-system-i386 -m 64M -fda sources/bf64_pm32.img -hda hdd.img -boot a

# 2. 설치 완료 후 하드 디스크로 부팅
qemu-system-i386 -m 64M -hda hdd.img -fda sources/apps/bf64_edit.img -boot c
```

---

## 2. 2단계 설치, 오프라인 업데이트, 복구 및 제거 (`SETUP.SYS` · `SETUP2.SYS`)

설치 플로피(`bf64_pm32.img`)로 부팅하면 VGA Mode 12h 부팅 스크린(`ESC`/`Tab`으로 상세 POST 전환) 후 **BF64 Atlas Setup**이 시작됩니다.

- **1단계 텍스트 설치 (`SETUP.SYS`)**: 하드웨어 점검 → MIT 라이선스 동의 → 설치 디스크 선택 및 BFFS v1 포맷 → `KERNEL.SYS`, `SETUP2.SYS`, LZSS 압축 OS 패키지(`BF64ATLAS.PKG`)를 스테이징합니다.
- **2단계 VGA GUI 설치 (`SETUP2.SYS`)**: 첫 HDD 부팅 시 640×480 그래픽 화면에서 `BF64ATLAS.PKG`(16개 시스템 모듈, FNV-1a 검증)를 압축 해제하는 동시에 4장 인터랙티브 OS 투어를 제공하며, **터미널 색상 커스터마이저(5종 프리셋 + 배경 8색/전경 16색 + 실시간 미리보기)**와 시스템 옵션 설정 후 재부팅 없이 즉시 OS로 진입합니다.
- **2회 재부팅 오프라인 업데이트**: 기존 설치 디스크에서 최신 설치 플로피로 업데이트 시 1단계 패키지 스테이징 → 1차 재부팅 후 VGA `SETUP2.SYS` 오프라인 적용 → 2차 재부팅 순으로 사용자 데이터와 설정을 보존하며 안전하게 반영합니다.
- **OS 내 유지보수 창 (`RUN A:` / `RUN B:`)**: BF64 Atlas 실행 중 설치 플로피로 `RUN A:`를 실행하면 플로피의 최신 `SETUP2.SYS`가 버전 비교에 따라 **`[1] Repair`**(동일 빌드) / **`[1] Update`**(상위 빌드) / **`[1] Unavailable`**(하위 빌드) 및 **`[2] Remove BF64 Atlas`**(확인창 포함)를 제공합니다.

> **비정상 종료 안내**: 전원 차단, 강제 리셋, 치명적 예외 등으로 정상 종료되지 않은 경우 다음 부팅 시 `Abnormal System Shutdown Detected` 화면이 원인과 함께 표시됩니다. 시스템을 종료할 때는 항상 `REBOOT` 또는 `SHUTDOWN` 명령을 사용해 주세요.

---

## 3. 터미널(`TERMINAL.SYS`), 가상 모니터 및 권한 체계

### 가상 터미널 및 전역 단축키
| 키 | 동작 |
| :--- | :--- |
| `Alt+F1` .. `Alt+F4` (또는 `Alt+1`..`4`) | 4개 독립 가상 터미널(`VT1`..`VT4`) 전환 (터미널별 작업 경로 및 명령 기록 독립) |
| `UP` / `DOWN` | 최근 명령어 기록 탐색 |
| `ESC` | 입력 줄 지우기 / 실행 중단 |
| `Ctrl+Alt+Del` | 포그라운드 응용 프로그램 강제 중단 |

### 3단계 권한 (`KERN > SYS > USR`) 및 `IN-USE` 보호
- 일반 명령은 `USER` 권한으로 실행되며, 시스템 설정이나 보호 파일 관리가 필요할 때 `SYSTEM <명령>`으로 해당 명령에 한해 `SYSTEM` 권한을 사용할 수 있습니다.
- `C:\SYSTEM\KERNEL.SYS`와 커널 태스크(`TID 0`)는 `KERN` 등급으로 보호되어 `SYSTEM` 권한에서도 삭제·수정·종료할 수 없습니다.
- 현재 실행 중이거나 로드된 파일·모듈(`IN-USE`)은 실수로 삭제·변경되지 않도록 자동으로 보호됩니다.

### 주요 셸 명령어
| 분류 | 명령어 | 설명 |
| :--- | :--- | :--- |
| **디렉터리/파일** | `X:`, `CD [경로]`, `DIR [경로]`, `MKDIR`, `RMDIR`, `DEL`, `RENAME` | BFFS v1 계층형 파일 관리 (`NAME \| EXT \| OWNER \| SIZE`) |
| **실행/경로** | `PATH [DIR1;DIR2\|RESET]`, `RUN <X:\|FILE.SYS>`, `<도구명>` | 영구 `PATH`(기본 `C:\TOOL;C:\SYSTEM`) 기반 실행, 외부 디스크 실행 |
| **멀티태스킹** | `TASK`, `TASK LIST`/`LS`, `KILL <TID>`, `BG <FILE.BF>` | 실시간 작업 관리자, 태스크 종료, 백그라운드 실행 |
| **디스크/앱/팩** | `RAMDISK <SRC> <DST>`, `UNMOUNT <XR:>`, `APP`, `INSTALL`, `UNINSTALL`, `PAKS`, `VOL` | RAM 디스크(`AR:–ZR:`) 마운트/해제, 앱·`.pak` 관리, 볼륨 읽기 전용 제어 |
| **시스템/전원** | `VER`, `SYSINFO`(`MEM`), `DATE`, `TIME`, `CLS`, `SETTINGS`, `HELP [토픽]`, `REBOOT`, `SHUTDOWN` | 시스템 정보, CMOS RTC 날짜/시각, 환경 설정, 매뉴얼, 재부팅 및 전원 종료 |

---

## 4. 기본 내장 응용 프로그램

### 4.1 파일 관리자 (`FM` — `C:\TOOL\FM.SYS`)
- **키보드**: `↑/↓` 이동, `Enter`/`→` 열기·폴더 진입, `←`/`Backspace` 상위 폴더(루트에서 드라이브 목록), `Ctrl+C`/`X`/`V` 복사·잘라내기·붙여넣기, `F2` 이름 변경, `F3` 연결 프로그램 선택(`Open With`), `F4` 새 폴더, `F5` 드라이브 새로고침, `B` `.BF` 백그라운드 실행, `Del` 삭제, `F1` 도움말, `ESC` 종료.
- **마우스**: 휠 스크롤, 좌클릭 선택(선택된 항목 재클릭 시 열기), 우클릭 상위 폴더 이동.

### 4.2 작업 관리자 (`TASK` — `C:\TOOL\TASK.SYS`)
- 실시간 **CPU Load%**, **RAM Heap** 사용률, `BG_CACHE` 백그라운드 처리 현황 및 태스크별 `TID`/`VT`/`NAME`/`PRIV`/`STATE`/`CPU%`/`MEM(KB)` 정보를 표시합니다.
- **조작**: `↑/↓` 또는 마우스 클릭/휠로 선택, `Del`/`K` 종료, `R` 즉시 새로고침, `F1` 도움말, `ESC`/`Q` 종료.

### 4.3 공식 OS 매뉴얼 뷰어 (`HELP` — `C:\TOOL\HELP.SYS`)
- `C:\SYSTEM\HELP\ATLAS.HLP` 패키지에 수록된 **20챕터 공식 매뉴얼**을 VGA Mode 12h(`640×480×16`) 화면으로 표시합니다.
- **실행**: `HELP`, `HELP <토픽>`(예: `HELP BASIC`, `HELP FM`), 또는 `FM`/`TASK`/`SETTINGS`/`BASIC` IDE 안에서 **`F1`**.
- **조작**: **`Tab`** 목차(Contents) 사이드바 열기/닫기, `↑/↓`/`PgUp`/`PgDn` 스무스 스크롤, `←/→` + `Enter` 링크 이동, `Backspace` 뒤로가기, `H` 목차 홈, `F1` 패키지 정보, `ESC` 종료.
- **마우스**: 그래픽 화살표 커서, 휠 스무스 스크롤, 좌클릭 링크/목차 열기, 우클릭 뒤로가기 또는 목차 닫기.

### 4.4 HTML 뷰어 (`HTML` — `C:\TOOL\HTML.SYS`)
- `HTML` 입력 시 빈 페이지(`about:blank`)로 시작하며, `HTML C:\HTML\GUIDE.HTM` 또는 `F3` 열기로 로컬 UTF-8 `.HTM` 문서를 열 수 있습니다.
- `h1`–`h6`/`small` 가변 크기 폰트, UTF-8 기호·엔티티·표·코드 블록·하이퍼링크·`#anchor`·히스토리 뒤로가기, 마우스 커서/클릭/휠 스크롤을 지원합니다.

### 4.5 BASIC 런타임 및 IDE (`BASIC` — `C:\TOOL\BASIC.SYS`)
- QBasic 1.1 및 C64 BASIC v2 호환 바이트코드 VM, VGA Mode 13h(`320×200×256`), `.BSC` v6 비동기 캐시, 사전 메모리 예측 및 확장 가능 힙 아레나를 제공합니다.
- 명령: `BASIC [FILE.BAS]`, `BASIC RUN <FILE.BAS>`, `BASIC CHECK <FILE.BAS>`, `BASIC MODE [CLASSIC|OPT]`.
- 자세한 언어 명세와 단축키는 [BASIC_SYS.md](BASIC_SYS.md)를 참고하세요.

### 4.6 텍스트 편집기 (`EDIT`) · Brainfuck IDE (`BF`) · 디스크 도구
- **`EDIT [파일]`**: 무제한 동적 줄 편집기, `F5`/`Ctrl+A` 다른 이름으로 저장(`Save As`), `IN-USE`/`RO` 보호 준수.
- **`BF [파일]` / `BF RUN <FILE.BF>`**: 풀스크린 Brainfuck IDE (`Classic` / `Optimize + .BFC`).
- **`FORMAT` / `DEFRAG` / `CONVERT` / `SETTINGS`**: 디스크 포맷, 조각모음, 레거시 BF64FS 무손실 변환, 시스템 환경 설정.

---

## 5. 문제 해결 (Troubleshooting)

- **응용 프로그램이 응답하지 않을 때**: 포그라운드 프로그램이 5초 이상 멈추면 OS Watchdog이 `Not Responding` 대화상자를 표시합니다. `Enter`/`T`로 안전하게 종료하고 메모리를 회수하거나, `ESC`/`W`로 5초 더 대기할 수 있습니다.
- **`access denied` / `file is in use`**: 시스템 보호 파일이거나 현재 사용 중인 파일입니다. `TASK`에서 실행 중인 작업을 먼저 종료하거나 필요 시 `SYSTEM <명령>`을 사용하세요(`KERNEL.SYS`는 `SYSTEM`에서도 보호됩니다).
- **마우스 미연결 환경**: PS/2 마우스가 연결되지 않은 시스템에서도 자동으로 키보드 전용 모드로 전환되어 모든 앱을 정상적으로 사용할 수 있습니다.
