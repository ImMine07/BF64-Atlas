# BF64 Atlas — `BASIC.SYS` 기술문서

> **대상 시스템**: BF64 Atlas (`Build 2027.00023`)  
> **모듈 경로**: `C:\TOOL\BASIC.SYS` ([`sources/apps/basic/basic_sys.c`](../sources/apps/basic/basic_sys.c) + `sources/basic/{bas_internal.h, bas_lex.c, bas_comp.c, bas_gfx.c, bas_io.c, bas_vm.c, bas_ide.c}`)  
> **바이너리 규격**: `SYS1` 재배치 가능(`R_386_32`), 동적 `kheap` 적재

---

## 1. 개요 및 전체 아키텍처

`BASIC.SYS` v2는 BF64 Atlas 32비트 보호 모드(`PM32`) 커널 위에서 동작하는 **QBasic 1.1 전용 스택 기반 바이트코드 VM + 풀스크린 TUI IDE**입니다. 코어는 순수 QBasic 1.1 바이트코드 컴파일러·VM으로 설계되었으며, **QB64 그래픽/사운드 확장**, **공식 640×480 VGA Mode 12h 네이티브 지원**, **C64 BASIC v2 호환 레이어**를 깔끔하게 통합 제공합니다.

```mermaid
flowchart TD
    User["사용자 (CLI / TUI IDE)"] --> BasicSys["BASIC.SYS v2 (SYS1 User App)"]
    BasicSys --> LexComp["렉서 + 바이트코드 컴파일러\n(bas_lex.c / bas_comp.c)"]
    LexComp --> BSC[".BSC v6 캐시\n(BG_CACHE 비동기 저장 + FNV-1a)"]
    BasicSys --> VM["스택 기반 바이트코드 VM\n(bas_vm.c, O(1) 스위치 디스패치)"]
    VM --> KHeap["kheap.pak\n(사전 메모리 예측 + 확장 가능 아레나)"]
    VM --> Vga256["vga256.pak (Mode 13h)\n320x200 256색 + DAC"]
    VM --> Vga12["vga12.pak (Mode 12h)\n공식 640x480 16색 네이티브"]
    VM --> Audio["audio.pak (AC'97 / SB16)\nBEEP / SOUND / PLAY / _SND*"]
    Vga256 --> RM16["rm16_tramp.S\nReal-Mode BIOS INT 10h"]
    Vga12 --> RM16
    VM --> VgaText["vga.pak / tui.pak\n80x25 텍스트 / TUI"]
    VM --> Kbd["kbd.pak\nINKEY$, _KEYHIT, Ctrl+Alt+Del"]
    VM --> BFFS["fs_bffs.c / BG_CACHE\nOPEN / BSAVE / BLOAD / KILL / .BSC"]
```

### 커널 의존 PAK 목록
| PAK 이름 | 역할 |
| :--- | :--- |
| `kheap.pak` | `alloc`, `zalloc`, `realloc`, `free` — VM 본체, 사전 예약/확장 아레나, 변수/배열, 가상 RAM, 파일 버퍼, 에디터 줄별 동적 저장 |
| `vga256.pak` | 커널 소유 VGA Mode 13h (`320×200×256`) 드라이버 (256색 DAC, 더블버퍼 `flip`, 픽셀/선/사각형/원/채우기/폰트) |
| `vga12.pak` | 커널 소유 VGA Mode 12h (`640×480×16`) 공식 드라이버 (`SCREEN 12`/`11`/`_NEWIMAGE(640,480,12)`, 80×30 텍스트, 풀 그래픽 프리미티브) |
| `audio.pak` | 커널 소유 사운드 드라이버 (Intel ICH AC'97 / Sound Blaster 16 — `BEEP`/`SOUND`/`PLAY` 자동 연동 및 `_SNDVOL`/`_SNDSTOP`/`_SNDDEV$`/`_SNDTYPE`) |
| `vga.pak` / `tui.pak` | 텍스트 모드 출력(`PRINT`, `LOCATE`, `COLOR`) 및 TUI IDE 화면 |
| `kbd.pak` | 비차단 키 입력(`INKEY$`, `_KEYHIT`, `_KEYDOWN`) 및 `KEY_CTRL_ALT_DEL`(`0x0199`) 강제 중단 |
| `memstr.pak` | 문자열/메모리 유틸리티 (`strcasecmp`, `sb_append`, `u32_to_str` 등) |

---

## 2. 메모리 모델, 사전 예측 아레나 & Watchdog 연동

### 2.1 32 KB 태스크 스택 안전 설계
BF64의 각 태스크는 **32 KB 커널 스택 (`TASK_STACK_BYTES = 32768`)** 을 사용합니다. 스택 오버플로우(`#UD`/`#GP`)를 방지하기 위해:
- `BasVm` 구조체와 오퍼랜드 스택(`vm->stk`, `BAS_STACK_MAX = 128`) 전체가 **`kheap`에 동적 할당**됩니다.
- `SUB`/`FUNCTION`/`DEF FN` 호출 인자 배열(`BasVal args[16]`)도 힙에서 할당·해제하여 재귀 호출 시 스택 프레임을 최소화합니다.

### 2.2 사전 메모리 사용량 예측 & 확장 가능 `kheap` 아레나
- 실행 전 컴파일된 바이트코드·`DIM` 정적 배열·가상 RAM·문자열 여유분을 합산해 전체 가용 `kheap`과 대조하고, 실행 중 추가 배열/문자열 할당 시 아레나를 동적으로 확장합니다.
- 프로그램 종료·`Ctrl+Alt+Del`·Watchdog 종료·예외 발생 시 `s_owner_tid` 기준으로 할당 메모리가 누수 없이 100% 회수됩니다.

### 2.3 OS Watchdog 하트비트 & 비동기 `.BSC` 캐시
- 화면 출력(`PRINT`/VGA 그리기), 입력 대기(`INKEY$`/`INPUT`/`SLEEP`), 루프 양보 시 `sched_heartbeat()`를 자동 갱신하여 정상 실행 중 오탐을 방지하고, 실제 무한 루프·행 상태만 OS Watchdog이 감지합니다.
- `Optimize + .BSC` 모드에서 `.BSC` v6 캐시 쓰기는 `BG_CACHE` 백그라운드 워커(`fs_bg_write_file`)를 통해 비동기로 기록되어 실행 지연을 줄입니다.

### 2.4 무제한 소스 줄 수·줄 길이 & 동적 파일 로딩
- `BasLineEntry.src_line`은 `uint32_t`로, 65,535줄 제한 없이 무제한 줄 번호를 추적합니다.
- `bas_read_file_dyn()`은 **64 KB** 버퍼로 시작하여 파일이 더 크면 EOF까지 `s_heap->realloc`으로 2배씩 확장합니다(최대 16 MB 가드).
- IDE 에디터(`bas_ide.c`)는 **줄별 동적 메모리 할당(`BasEdLine`)**으로 동작해 512바이트 줄 절단 없이 긴 줄도 손실 없이 읽고 편집하며, CR 단독(`\r`) 줄바꿈과 임베디드 `\0` 치환, OOM 시 경고 없는 부분 로드 방지를 지원합니다.
- 바이트코드/풀(`BasProg`), 변수 테이블(`vm->vars`), 정적 변수(`vm->static_vars`), 배열(`vm->arrs`), 사용자 정의 `TYPE` 테이블 모두 2배 확장(`realloc`) 방식입니다.

### 2.5 64 KB 기본 가상 RAM (`vmem`) + 자동 확장
- VM 초기화(`bas_vm_init`) 시 `vm->vmem`은 기본 **64 KB (`BAS_VMEM_SIZE = 65536U`)** 로 할당됩니다.
- `PEEK`, `POKE`, `BSAVE`, `BLOAD`가 현재 `vm->vmem_size` 이상의 주소에 접근하면 `bas_vmem_ensure()`가 **64 KB 단위**로 `kheap`에서 자동 증설하고 신규 구간을 0으로 초기화합니다(최대 16 MB 상한).

---

## 3. 실행 모드 및 `.BSC` 캐시 포맷

`BASIC.SYS`는 `OSCFG`에 영속 저장되는 두 가지 실행 모드를 제공합니다(IDE `F6` 또는 `BASIC MODE [CLASSIC|OPT]`).

| 모드 | 동작 방식 |
| :--- | :--- |
| **Classic** | 소스를 RAM 바이트코드로 즉시 컴파일·실행하며 디스크에 `.BSC` 파일을 기록하지 않음 |
| **Optimize + `.BSC`** | 컴파일된 바이트코드·상수/문자열 풀·프로시저/DATA/라인 테이블을 `<FILE>.BSC` v6 캐시로 저장·재사용 |

> [!NOTE]
> 플로피 드라이브(`A:`/`B:`)에서 직접 실행할 때는 FDD 쓰기 지연을 피하기 위해 `.BSC` 저장을 자동으로 생략합니다. 읽기 전용(HW-RO/SW-RO) 볼륨에서도 캐시 쓰기 오류를 무시하고 RAM에서 정상 실행됩니다.

### `.BSC` 바이너리 레이아웃 (`BAS_BSC_VERSION = 6`)
```text
[ BscV4Header (40 bytes) ]
  magic      : 0x36435342 ("BSC6")
  version    : 6
  src_len    : 원본 .BAS 바이트 길이
  src_fnv1a  : 원본 .BAS FNV-1a 32-bit 해시
  code_len   : 바이트코드 스트림 바이트 수
  num_cnt    : double 상수 풀 엔트리 수
  str_len    : NUL 종료 문자열 풀 바이트 수
  proc_cnt   : BasProcMeta 엔트리 수
  data_cnt   : BasDataItem 엔트리 수
  line_cnt   : BasLineEntry 엔트리 수
[ uint8_t      code[code_len]       ]
[ double       num_pool[num_cnt]    ]
[ char         str_pool[str_len]    ]
[ BasProcMeta  procs[proc_cnt]      ]
[ BasDataItem  data_items[data_cnt] ]
[ BasLineEntry lines[line_cnt]      ]
```
로드 시(`bas_bsc_try_load`) `magic`/`version`/`src_len`/`src_fnv1a`, 섹션 크기 정수 오버플로우 방어, `str_pool` NUL 종료 및 모든 `procs`/`data_items`/`lines` 오프셋 경계를 전수 검증하며, 불일치·손상 시 자동으로 재컴파일합니다.

---

## 4. 지원 언어 명세

### 4.1 데이터 타입, 변수, 구조체, 배열
- **수치 표현**: 내부적으로 x87 FPU 기반 IEEE 754 `double` 연산 사용 (커널 부팅 시 x87 FPU 활성화).
- **리터럴**: 10진 정수/실수(과학적 표기 `E`/`D` 포함), `&H`(16진), `&O`(8진), `&B`(2진), 문자열(`"..."`).
- **바이너리 안전 문자열**: `BasVal`/`BasVar`가 명시적 길이(`slen`)를 유지해 `MKI$`/`MKL$`/`MKS$`/`MKD$` 및 `CHR$(0)`의 NUL 바이트 포함 문자열도 잘림 없이 처리합니다.
- **타입 접미사 및 기본 타입**: `$`(문자열), `%`/`&`/`!`/`#`(수치), `DEFINT`/`DEFLNG`/`DEFSNG`/`DEFDBL`/`DEFSTR A-Z` 범위 지정.
- **상수**: `CONST name = expr [, ...]`
- **사용자 정의 구조체 (`TYPE`)**:
  ```basic
  TYPE Hero
    hp AS INTEGER
    tag AS STRING
  END TYPE
  DIM h AS Hero
  h.hp = 95 : h.tag = "ATLAS"
  ```
- **배열**: 1D / 2D / **3D** 배열(`DIM A(lo TO hi, ...)`), `OPTION BASE 0|1`, 프로시저 로컬 `DIM` 배열(복귀 시 자동 해제), `REDIM [PRESERVE] [SHARED]`, `ERASE`, `LBOUND(arr)` / `UBOUND(arr [, dim])`, 최대 4,000,000 원소.
- **인라인 함수**: `DEF FNname(p1, ...) = expr` (최대 16개 매개변수, 기존 동일 이름 전역 변수 자동 저장/복원).

### 4.2 제어 흐름, 프로시저, 예외 처리
- **분기/반복**: `IF ... THEN ... [ELSE ...]` (단일행/블록 `ELSEIF`/`ELSE`/`END IF`/`ENDIF`), `SELECT CASE` (`CASE a TO b`, `CASE IS >= n`, `CASE ELSE`), `FOR ... TO ... [STEP ...] / NEXT` (변수명 일치 컴파일 검증), `WHILE ... WEND`, `DO [WHILE|UNTIL] ... LOOP [WHILE|UNTIL]`, `EXIT FOR|DO|WHILE|SUB|FUNCTION` (`EXIT SUB`/`FUNCTION` 시 `FOR`/`SELECT` 스택 자동 정리).
- **점프/서브루틴**: 행 번호 및 레이블(`Label:`), `GOTO`, `GOSUB`/`RETURN [label]`, `ON expr GOTO|GOSUB`, `SUB`/`FUNCTION` (로컬 스코프, `SHARED`, `STATIC`, `SUB/FUNCTION ... STATIC`, `BYVAL`/`BYREF`, 배열 별칭 전달 `CALL Sub(arr())`, 최대 16개 매개변수), `CALL`, `SWAP` (스칼라/배열 원소 지원), `DATA`/`READ`/`RESTORE`, `DECLARE`/`COMMON`/`CLEAR`.
- **예외 처리**:
  - `ON ERROR GOTO label|0`, `ERROR code%`
  - `RESUME [NEXT | label]`
  - `ERR` (11=0 나눗셈, 9=인덱스 범위 초과, 53=파일 없음, 7=메모리 부족, 4=DATA 부족, 5=일반 오류), `ERL` (오류 발생 줄 번호).
- **엄격한 컴파일 타임 차단 (`BASIC CHECK` / 실행 전 검증)**: `CALL ABSOLUTE`/`INTERRUPT`, `ON TIMER/KEY/PLAY/COM/PEN/STRIG/UEVENT`, `CHAIN`/`RUN`, `FIELD`/`LSET`/`RSET`, `SHELL`/`CHDIR`/`MKDIR`/`RMDIR`/`FILES`/`NAME`/`ENVIRON`, `DECLARE ... ALIAS/CDECL/LIBRARY`, 중첩/배열 `TYPE` 필드, 전체 구조체 대입/`GET #`, 다중행 `DEF FN`, 4차원 이상 배열, 미닫힘/불일치 제어 블록 및 `NEXT` 변수 불일치.

### 4.3 연산자 및 내장 함수
- **연산자 (QBasic 1.1 13단계 우선순위)**: `^`, 단항 `+/-`, `*`/`/`, `\`, `MOD`, `+`/`-`, `=`/`<>`/`<`/`<=`/`>`/`>=`, `NOT`, `AND`, `OR`, `XOR`, `EQV`, `IMP`.
- **수학**: `SIN`, `COS`, `TAN`, `ATN`, `_ATAN2`, `_HYPOT`, `SQR`, `LOG`, `EXP`, `ABS`, `SGN`, `INT`, `FIX`, `CINT`, `CLNG`, `CSNG`, `CDBL`, `_ROUND`, `_CEIL`, `_PI`, `_D2R`, `_R2D`, `RND`, `RANDOMIZE`.
- **문자열/변환**: `LEN`, `ASC`, `VAL`, `CHR$`, `STR$`, `LEFT$`, `RIGHT$`, `MID$` (함수 및 문장 대입), `INSTR`, `UCASE$`, `LCASE$`, `LTRIM$`, `RTRIM$`, `SPACE$`, `STRING$`, `SPC`, `TAB`, `HEX$`, `OCT$`, `BIN$`, `MKI$`/`MKL$`/`MKS$`/`MKD$`, `CVI`/`CVL`/`CVS`/`CVD`.
- **서식 출력**: `PRINT [#n,] [USING fmt$;] ...` (`#`, `.`, `,`, `+`, `$$`, `!`, `&`, `\  \`, `_`, 콘솔 14컬럼 쉼표 구역), `WRITE [#n,]`.
- **시스템/입력/오디오 조회**: `INKEY$`, `_KEYHIT`, `_KEYDOWN`, `GET var$`, `INPUT`, `LINE INPUT`, `INPUT$`, `CSRLIN`, `POS`, `SCREEN(r,c)`, `DATE$`, `TIME$`, `TIMER`, `TI`, `TI$`, `SLEEP`, `_LIMIT`, `DELAY`, `PEEK`, `POKE`, `INP(&H3DA)`, `WAIT`, `FRE`, `ERR`, `ERL`, `_SNDDEV$`, `_SNDTYPE`.

### 4.4 파일 입출력 (최대 16개 동시 오픈)
- **순차/바이너리/랜덤 모드**: `OPEN path$ FOR INPUT|OUTPUT|APPEND|BINARY|RANDOM AS #n [LEN = m]`, `CLOSE [#n]`, `FREEFILE`, `KILL path$`.
- **읽기/쓰기/탐색**: `PRINT #n`, `WRITE #n`, `INPUT #n`, `LINE INPUT #n`, `GET #n, [pos], var` (스칼라/배열 원소 및 `RANDOM` 레코드 오프셋 지원), `PUT #n, [pos], expr`, `SEEK #n, pos`, `EOF(n)`, `LOF(n)`, `LOC(n)`, `SEEK(n)`.
- **메모리 덤프**: `DEF SEG [= expr]`, `BSAVE file$, offset, length`, `BLOAD file$ [, offset]`.

---

## 5. 그래픽 & 사운드 서브시스템

### 5.1 커널 VGA (`vga256.pak` & 공식 640×480 `vga12.pak`) 연동
그래픽 모드는 `BASIC.SYS`가 하드웨어를 직접 만지지 않고 **커널의 `vga256.pak` (320×200×256)** 및 **`vga12.pak` (공식 640×480×16)** ([`sources/vga.c`](../sources/vga.c))에 위임합니다.
- **네이티브 640×480 Mode 12h**: `SCREEN 12`, `SCREEN 11`, `SCREEN _NEWIMAGE(640, 480, 12)` 실행 시 커널 `vga12.pak`으로 직접 진입하며 `_WIDTH = 640`, `_HEIGHT = 480`, 80×30(8×16 폰트) 텍스트, `GET`/`PUT` 스프라이트, `VIEW`/`WINDOW`/`PMAP`, `PALETTE`를 네이티브 해상도로 처리합니다.
- **모드 전환 & 안정성 가드**: `rm16_tramp.S` Mode 2를 통해 실제 Real-Mode BIOS `INT 10h`로 전환하며, `SCREEN 0` 복귀 시 텍스트 커서 상태(`LOCATE`)를 깔끔하게 초기화합니다. 프로그램 종료·`Ctrl+Alt+Del`·커널 패닉·`KILL` 시 자동으로 80×25 텍스트 모드로 복구됩니다.

### 5.2 지원 그래픽 명령어
- **화면/팔레트**: `SCREEN 0|7|9|11|12|13|_NEWIMAGE(w, h, bpp)`, `PCOPY`, `_DISPLAY`, `_AUTODISPLAY`, `PALETTE` / `PALETTE USING` / `_PALETTECOLOR`, `OUT &H3C8`/`&H3C9` (6-bit VGA DAC 직접 제어), `_RGB` / `_RGB32` / `_RGBA`, `_WIDTH`, `_HEIGHT`.
- **좌표계**: `WINDOW [SCREEN] (x1, y1)-(x2, y2)` (실수 좌표 정밀 매핑), `VIEW [SCREEN] (x1, y1)-(x2, y2)`, `PMAP`.
- **그리기/스프라이트**: `PSET`, `PRESET`, `POINT(x, y)` / `POINT(0..3)`, `LINE [STEP](x1,y1)-[STEP](x2,y2) [, col] [, B|BF]`, `CIRCLE [STEP](x, y), r [, col [, start [, end [, aspect]]]]`, `PAINT [STEP](x, y), fill [, border]`, `DRAW cmd$` (거북이 그래픽 `U/D/L/R/E/F/G/H/M/B/N/C`), `GET (x1,y1)-(x2,y2), arr()`, `PUT (x,y), arr() [, PSET|XOR|AND|OR|PRESET]`, `_PRINTSTRING (x, y), text$`.

### 5.3 사운드 드라이버 (`audio.pak`) 연동 & PC 스피커 폴백
- **커널 사운드 드라이버 우선 출력**: `BEEP`, `SOUND freq_hz, ticks`, `PLAY mml$` 실행 시 AC'97 또는 SB16이 감지되어 있으면 자동으로 `audio.pak->tone()`을 호출해 동기 대기하며(`Ctrl+C`/`Ctrl+Alt+Del` 즉시 중단 및 `audio.stop()` 지원), 사운드 카드가 없으면 PIT Ch.2 PC 스피커로 자동 폴백합니다.
- **확장 사운드 명령/함수**:
  - `_SNDVOL vol` — 커널 오디오 마스터 볼륨 설정 (`0..15`)
  - `_SNDSTOP` — 재생 중인 오디오 즉시 정지
  - `_SNDDEV$` — 감지된 오디오 장치명 문자열 반환 (예: `"Intel ICH AC'97 (VRA)"`, `"Sound Blaster 16 (ISA 0x220, DSP v4.5)"`, `"PC Speaker"`)
  - `_SNDTYPE` — 오디오 장치 타입 코드 반환 (`0` = 없음/PC 스피커, `1` = SB16, `2` = AC'97)
- **QBasic MML 및 무음 지원**: `SOUND 32767, ticks` 무음 대기, `PLAY mml$` 호출 간 옥타브/템포/길이 상태 유지 및 `MN`(Normal)/`ML`(Legato)/`MS`(Staccato) 아티큘레이션 지원.

---

## 6. `PEEK` / `POKE` 메모리 매핑

| 세그먼트 / 주소 범위 | 동작 |
| :--- | :--- |
| `DEF SEG = &HA000` | **VGA VRAM 직결** — Mode 13h(`0..63999` → `vga256.pak`) 및 Mode 12h(640×480 → `vga12.pak`) 프레임버퍼 직접 읽기/쓰기 (`BSAVE`/`BLOAD` 포함) |
| `DEF SEG = &HB800` (`0..3999`) | **DOS 80×25 텍스트 VRAM 직결** → 문자/속성 바이트 쌍을 `vga.pak` 텍스트 화면에 즉시 출력 |
| `DEF SEG = 0`, `0x00A2` (`PEEK`) | 커널 틱 카운터 하위 8비트 (C64 `TI`) |
| `DEF SEG = 0`, `0x00C6`/`0x00CB` (`PEEK`) | 키 버퍼 상태 / 마지막 ASCII 키 (C64 키보드) |
| `DEF SEG = 0`, `0x0400~0x07E7` / `0xD800~0xDBE7` / `0xD020~0xD021` | C64 40×25 스크린/컬러/배경 MMIO 호환 레이어 |
| 그 외 주소 (64 KB 초과 포함) | `vm->vmem[def_seg * 16 + addr]` 읽기/쓰기 (필요 시 64 KB 단위로 `kheap` 자동 확장) |

---

## 7. CLI 및 TUI IDE 사용법

### CLI 명령어
- `BASIC [FILE.BAS]` : TUI IDE 실행 (파일 지정 시 바로 불러오기)
- `BASIC RUN <FILE.BAS>` : 터미널에서 즉시 실행
- `BASIC CHECK <FILE.BAS>` : 문법 및 호환성 사전 검사
- `BASIC MODE [CLASSIC|OPT]` : 실행/캐시 모드 조회 및 변경

### TUI IDE 단축키 및 실행 중단
| 키 | 기능 |
| :--- | :--- |
| `F1` | `HELP BASIC` (HTML 도움말 뷰어 열기) |
| `F5` | 현재 버퍼 즉시 실행 |
| `F4` | 현재 버퍼 문법/호환성 검사 (`BASIC CHECK`) |
| `F6` | 실행 모드 전환 (`Classic` ↔ `Optimize + .BSC v6`) |
| `Ctrl+O` / `Ctrl+S` / `F2` / `Ctrl+N` | 파일 열기 / 저장 / 다른 이름으로 저장 / 새 문서 (미저장 변경 시 확인) |
| `Ctrl+Alt+Del` 또는 `Ctrl+C` | 무한 루프·`SLEEP`·`PLAY`·`SOUND` 실행 중 강제 중단 (`[Break: Ctrl+Alt+Del]`) |
| `ESC` / `Ctrl+Q` | IDE 종료 (미저장 변경 시 확인 대화상자, 줄별 동적 버퍼로 긴 줄 무손실 편집) |

---

## 8. 검증 현황 (`Build 2027.00023`)

- **호스트 단위 테스트** ([`sources/tests/test_basic_sys_b3_0.c`](../sources/tests/test_basic_sys_b3_0.c)):
  - C64 `PEEK`/`POKE` + `PRINT`, Classic/Optimize `.BSC v6` 캐시 및 RO 볼륨 방어
  - `3dcube25.bas` 3D 큐브 3프레임 렌더링 검증 (`15,632` 픽셀)
  - 공식 640×480 Mode 12h(`SCREEN 12`, `vga12.pak`) 및 사운드 드라이버(`audio.pak`, `_SNDVOL`/`_SNDSTOP`/`_SNDDEV$`/`_SNDTYPE`, `PLAY` `MN`/`ML`/`MS`) 연동 검증
  - QB64 확장(`SELECT CASE`, 재귀 `FUNCTION`, `SUB`, 파일 I/O), VGA 256색 DAC/스프라이트/`DRAW`/`_PRINTSTRING`
  - `Ctrl+Alt+Del` 무한루프 강제 중단, QBasic 1.1 전체 문법 및 회귀 테스트, 동적 줄 에디터(`CR`/`\0`/긴 줄) 검증
- **결과**: 전체 9종 호스트 테스트 스위트 통과, `make -C sources check` 경고 0건, 힙 메모리 누수 **0 bytes**.
