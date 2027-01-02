# BF64 Atlas 사용설명서 (User Manual)

**BF64 Atlas**에 오신 것을 환영합니다.  
이 설명서는 BF64 Atlas의 2단계 설치·오프라인 업데이트·선택적 복구, 가상 터미널(`Alt+F1..F4`), 권한 체계(`SYSTEM`), BFFS v1 파일 관리, 기본 응용 프로그램(`FM`, `TASK`, `EDIT`, `BF`, `BASIC`, `HTML`, `HELP`), 외부 앱 디스크(`bf64_3d.img`, `bf64_snd.img`)와 PS/2 마우스 사용 방법을 안내합니다.

---

## 1. 시스템 요구사항 및 시작하기

### 권장 사양
- **CPU**: x86 32비트 호환 프로세서 (i386+ / x87 FPU)
- **메모리**: 4 MB 이상 RAM (최대 ~3.5 GB 확장 메모리 지원)
- **디스플레이 / 입력**: VGA 호환 어댑터(80×25 텍스트, 320×200×256, 640×480×16), PS/2 키보드, PS/2 마우스(선택 사항 — 키보드만으로도 모든 기능 사용 가능)
- **오디오**: Intel ICH AC'97(PCI) 또는 Sound Blaster 16(ISA) — 미장착 시 PC 스피커로 자동 폴백
- **저장장치**: 1.44 MB 플로피(`A:`/`B:`) 및 IDE 또는 SATA(AHCI) 하드 디스크(`C:`..`Z:`)

### QEMU 실행 예시
```bash
# 1. 가상 하드 디스크 생성 및 설치 플로피로 부팅 (Stage 1)
qemu-img create -f raw hdd.img 16M
qemu-system-i386 -m 64M -fda sources/images/bf64_pm32.img -hda hdd.img -boot a

# 2. 설치 완료 후 하드 디스크로 부팅 (Stage 2 VGA GUI -> BF64 Atlas 진입, AC'97 + 3D RTX 데모)
qemu-system-i386 -m 64M -hda hdd.img -fda sources/apps/bf64_3d.img -boot c -device AC97

# 3. Sound Blaster 16 사운드 드라이버 테스터 실행 (OS 내에서 RUN A:)
qemu-system-i386 -m 64M -hda hdd.img -fda sources/apps/bf64_snd.img -boot c -device sb16
```

---

## 2. 2단계 설치, 오프라인 업데이트, 복구 및 제거 (`SETUP.SYS` / `SETUP2.SYS`)

설치 플로피(`sources/images/bf64_pm32.img`)로 부팅하면 VGA 640×480 그래픽 부팅 화면과 자가 점검(POST) 후 **1단계 텍스트 설치(`SETUP.SYS`)**가 시작됩니다(`ESC`/`Tab`으로 상세 텍스트 POST 전환 가능).

- **1단계 (`SETUP.SYS`)**: 하드웨어 점검 → MIT 라이선스 동의 → 대상 디스크 선택 및 단일 활성 `0xBF` 통합 **BFFS v1** 포맷 → `KERNEL.SYS`, `SETUP2.SYS`, `BF64ATLAS.PKG`(17개 시스템 모듈 LZSS 압축 패키지) 스테이징.
- **2단계 (`SETUP2.SYS`, 첫 HDD 부팅)**: 640×480 VGA GUI 환경에서 `BF64ATLAS.PKG`(FNV-1a 검증, `SWREND.PAK` 포함)를 압축 해제하는 동시에 4장 인터랙티브 OS 투어를 제공합니다. 이어서 **터미널 색상 커스터마이저(5종 프리셋 + 배경 8색/전경 16색 + 실시간 미리보기)**와 시스템 옵션 설정을 마치면 재부팅 없이 즉시 OS로 진입합니다.
- **유지보수 및 2회 재부팅 오프라인 업데이트 (`RUN A:`)**: OS 내에서 설치 플로피로 `RUN A:`를 실행하면 플로피의 최신 `SETUP2.SYS`를 우선 로드해 버전 비교 기반 **`[1] Repair / Update / Unavailable`** 및 **`[2] Remove BF64 Atlas`**를 제공합니다.
  - **Repair (선택적 복구)**: FNV-1a 무결성 검사로 손상·누락된 시스템 파일만 선별 복구하며 `C:\APPS\*` 및 사용자 데이터는 그대로 보존됩니다.
  - **Update**: 패키지 스테이징 → 1차 재부팅 VGA 오프라인 적용 → 2차 재부팅으로 안전하게 최신 빌드로 갱신됩니다.
  - **Uninstall**: 2단계 확인을 거쳐 운영체제를 안전하게 제거합니다.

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
| **디렉터리/파일** | `X:`, `CD [경로]`, `DIR [경로]`, `MKDIR`, `RMDIR`, `DEL`, `RENAME`, `COPY`, `MOVE` | BFFS v1 계층형 파일 관리 (`NAME \| EXT \| OWNER \| SIZE`) |
| **실행/경로** | `PATH [DIR1;DIR2\|RESET]`, `RUN <X:\|FILE.SYS>`, `<도구명>` | 영구 `PATH`(기본 `C:\TOOL;C:\SYSTEM`) 기반 실행, 외부 디스크(`RUN A:`) 실행 |
| **멀티태스킹** | `TASK`, `TASK LIST`/`LS`, `KILL <TID>`, `BG <FILE.BF>` | 실시간 작업 관리자, 태스크 종료, 백그라운드 실행 |
| **앱/팩/볼륨** | `APP [LIST\|INFO]`, `INSTALL <X:\|PATH>`, `UNINSTALL <NAME>`, `PAKS [LOAD\|UNLOAD\|CLEAR]`, `VOL [X:] [RO [/T]\|RW]`, `RAMDISK` | 응용 프로그램 설치/제거, `.pak` 모듈 관리, 볼륨 읽기 전용 제어, RAM 디스크(`AR:`–`ZR:`) |
| **시스템/전원** | `VER`, `SYSINFO`(`MEM`), `DATE`, `TIME`, `CLS`, `SETTINGS`, `HELP [토픽]`, `REBOOT`, `SHUTDOWN` | 시스템 정보(오디오 드라이버 포함), RTC 시계, 환경 설정, 매뉴얼, 재부팅 및 전원 종료 |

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
- QBasic 1.1 및 C64 BASIC v2 호환 바이트코드 VM, **VGA Mode 13h(`320×200×256`) 및 공식 VGA Mode 12h(`640×480×16`, `SCREEN 12`/`11`/`_NEWIMAGE(640,480,12)`)**, **AC'97/SB16 사운드 드라이버 직접 연동**(`BEEP`/`SOUND`/`PLAY`/`_SNDVOL`/`_SNDSTOP`/`_SNDDEV$`/`_SNDTYPE`), `.BSC` v6 비동기 캐시, 무제한 줄 길이 IDE를 제공합니다.
- 명령: `BASIC [FILE.BAS]`, `BASIC RUN <FILE.BAS>`, `BASIC CHECK <FILE.BAS>`, `BASIC MODE [CLASSIC|OPT]`.
- 자세한 언어 명세와 단축키는 [BASIC_SYS.md](BASIC_SYS.md)를 참고하세요.

### 4.6 텍스트 편집기 (`EDIT`) · Brainfuck IDE (`BF`) · 디스크 도구
- **`EDIT [파일]`**: 무제한 동적 줄 편집기, `F5`/`Ctrl+A` 다른 이름으로 저장(`Save As`), `IN-USE`/`RO` 보호 준수.
- **`BF [파일]` / `BF RUN <FILE.BF>`**: 풀스크린 Brainfuck IDE (`Classic` / `Optimize + .BFC`).
- **`FORMAT` / `DEFRAG` / `CONVERT` / `SETTINGS`**: 디스크 포맷, 조각모음, 레거시 BF64FS 무손실 변환, 터미널 색상·디스플레이·엔진 설정.

### 4.7 외부 응용 프로그램 디스크 (`RUN A:` 또는 `INSTALL A:`)
- **`bf64_3d.img` (640×480 3D 데모 & 순수 메시 RTX · 자유 카메라 쇼케이스)**:
  - 6종 3D 객체 씬(중세 성, 대검+보물상자, 2,080삼각형 황금 성배, 토러스, UV 구, 멀티 궤도)과 데모 자체 8×8 반사 3D 바닥 메시, 실시간 컬러 FPS/ms HUD를 제공합니다.
  - **하단 HUD 버튼 (마우스 좌클릭)**: **`ANIM:ON/OFF`**(회전 일시정지), **`RTX:ON/OFF`**(실시간 레이트레이싱), **`RES:640x480`**(3D 출력 해상도 `640×480`→`320×240`→`160×120` 전환).
  - **실시간 키보드 조작**: `W`/`A`/`S`/`D` 자유 이동, `Q`/`E` 상하 이동, 화살표/`IJKL` 시점 회전, `Space`/`P` 애니메이션 일시정지, `G` 반사광 감쇠 프리셋(`Natural`/`Steep`/`Mirror`/`Off`), `C`/`Home` 카메라 리셋, `X` RTX 토글, `V` 3D 해상도 전환, `1`–`6` 씬 즉시 전환.
  - **마우스**: 좌클릭 셰이딩 전환(Wire/Flat/Gouraud/Texture) 또는 하단 HUD 버튼 클릭, 우클릭 씬 전환, 휠 전후 이동, 중간버튼 드래그 시점 회전.
  - **`ESC` 메뉴**: `[1]`–`[6]` 씬 선택, `[X]` RTX, `[R]` RTX 품질(`4X`/`2X`/`HD`), `[G]` 반사광 감쇠, `[V]` 3D 렌더 해상도, `[P]` 원근 텍스처, `[B]` Blinn-Phong 스페큘러, `[D]` Bayer 디더링, `[F]` 안개, `[C]` 컬링, `[Z]` Z-버퍼, `[+/-]` 줌.
- **`bf64_snd.img` (사운드 드라이버 테스터 v2)**:
  - 감지된 오디오 장치(AC'97/SB16/PC 스피커)·32 KB DMA 상태·볼륨 게이지·음소거(`M`)·항목별 `[PASS]`/`[FAIL]` 배지를 표시하며, `[1]`–`[0]` 10종 사운드 테스트 및 `[A]` 전체 자동 실행, `ESC` 재생 즉시 중단을 지원합니다.
- **`bf64_edit.img` / `bf64_panic.img`**: 외부 32비트 텍스트 에디터(`editstat.pak` 동적 로드) 및 예외·메모리 진단 도구.

---

## 5. 문제 해결 (Troubleshooting)

- **응용 프로그램이 응답하지 않을 때**: 포그라운드 프로그램이 5초 이상 멈추면 OS Watchdog이 `Not Responding` 대화상자를 표시합니다. `Enter`/`T`로 안전하게 종료하고 메모리를 회수하거나, `ESC`/`W`로 5초 더 대기할 수 있습니다.
- **`access denied` / `file is in use`**: 시스템 보호 파일이거나 현재 사용 중인 파일입니다. `TASK`에서 실행 중인 작업을 먼저 종료하거나 필요 시 `SYSTEM <명령>`을 사용하세요(`KERNEL.SYS`는 `SYSTEM`에서도 보호됩니다).
- **사운드가 나지 않을 때**: `SYSINFO` 또는 `bf64_snd.img`에서 감지된 오디오 드라이버를 확인하세요. QEMU에서는 `-device AC97` 또는 `-device sb16` 옵션을 추가하면 커널 사운드 드라이버가 자동으로 활성화됩니다.
- **마우스 미연결 환경**: PS/2 마우스가 연결되지 않은 시스템에서도 자동으로 키보드 전용 모드로 전환되어 모든 앱을 정상적으로 사용할 수 있습니다.
