# BF64 Atlas Bug List

발견된 버그 및 알려진 문제를 추적하기 위한 문서입니다.

---

## BUG-001: `BASIC.SYS` PC 스피커 출력과 `k_delay_ms()`의 PIT Channel 2 충돌

- **상태**: Fixed
- **심각도**: High
- **영역**: `BASIC.SYS` / `timing.pak` (PC Speaker / PIT)
- **관련 파일**:
  - `sources/basic/bas_gfx.c` (`bas_pc_speaker`, L220-L234)
  - `sources/pak/timing.pak` (`k_delay_ms`, L7-L19)
- **원인**:
  1. `bas_pc_speaker()`가 PIT Channel 2(`0x43 = 0xB6`, `0x42 = div`)에 음정 주파수를 설정하고 포트 `0x61`의 bit 0, 1을 켜서(`spk | 0x03`) PC 스피커를 활성화함.
  2. 바로 다음 줄에서 지속 시간 대기를 위해 `s_host->k_delay_ms(ms)`를 호출함.
  3. `k_delay_ms()`(`timing.pak`) 역시 동일한 PIT Channel 2를 1 ms 원샷 모드(`0x43 = 0xB0`, `0x42 = 1193`)로 덮어쓰고, 포트 `0x61`의 bit 1(스피커 데이터 출력)을 0으로 꺼버림(`(spk & 0xFD) | 0x01`).
- **증상**:
  - 실제 하드웨어 및 QEMU PC 스피커 백엔드에서 `BEEP`, `SOUND`, `PLAY` 실행 시 스피커가 켜지자마자 즉시 꺼져 소리가 나지 않거나 극히 짧은 클릭음만 발생함.
- **권장 수정**:
  - `bas_pc_speaker()` 내부 대기를 `k_delay_ms()` 대신 PIT Channel 0 기반 커널 틱(`s_host->get_ticks()`, 250 Hz = 4 ms/tick) + `s_host->sched_yield()` 루프로 변경.

---

## BUG-002: `BASIC.SYS` `SOUND` / 긴 음표 재생 중 강제 중단 지연

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `BASIC.SYS` (Audio / Abort Polling)
- **관련 파일**:
  - `sources/basic/bas_gfx.c` (`bas_pc_speaker`, L220-L234 / `bas_play_mml`, L236-L293)
  - `sources/basic/bas_vm.c` (`CMD_SOUND`, L1199-L1203)
- **원인**:
  - `bas_pc_speaker()`가 중단 키 폴링(`bas_poll_abort`) 없이 전체 재생 시간(`ms`)을 한 번에 블로킹 대기함.
  - `PLAY`는 음표 사이에서만 `bas_poll_abort(vm)`를 확인하고, `SOUND`는 아예 확인하지 않음.
- **증상**:
  - `SOUND 440, 200` 등 긴 사운드나 `PLAY`의 긴 음표/쉼표 재생 중 `Ctrl+C` 또는 `Ctrl+Alt+Del`을 눌러도 해당 음이 끝날 때까지 중단되지 않음.
- **권장 수정**:
  - `bas_pc_speaker()`에 `BasVm *vm`을 전달해 틱 기반 대기 루프 안에서 주기적으로 `bas_poll_abort(vm)`를 확인하고, 중단 시 즉시 포트 `0x61`의 스피커 비트를 끄고 반환.

---

## BUG-003: `BASIC.SYS` QBasic `SOUND` / `PLAY` 세부 호환성 미비

- **상태**: Fixed
- **심각도**: Low
- **영역**: `BASIC.SYS` (QBasic Compatibility)
- **관련 파일**:
  - `sources/basic/bas_gfx.c` (`bas_pc_speaker`, L222 / `bas_play_mml`, L240, L249)
  - `sources/basic/bas_vm.c` (`CMD_SOUND`, L1199-L1203)
- **원인 및 증상**:
  1. `SOUND 32767, ticks`(QBasic 무음 대기 관용구)가 `freq_hz > 20000U` 조건에 걸려 대기 없이 즉시 반환됨.
  2. `PLAY`의 옥타브(`O`), 기본 길이(`L`), 템포(`T`)가 `bas_play_mml()` 지역 변수로 초기화되어 연속된 `PLAY` 문 호출 간에 상태가 유지되지 않음.
  3. 아티큘레이션(`MN` 7/8, `MS` 3/4, `ML` 1/1)이 무시되어 같은 음을 연속 연주할 때 음 사이 구분(짧은 무음 간격) 없이 이어져 들림.
- **권장 수정**:
  - `SOUND 32767, ticks`는 스피커를 켜지 않고 해당 시간만큼 대기하도록 분기.
  - `BasVm` 구조체에 `play_octave`, `play_len`, `play_tempo`, `play_art` 상태를 보관하고 `MN`/`ML`/`MS` 적용.

---

## BUG-004: `BASIC.SYS` 파일 로드 중 힙 부족 / `realloc` 실패 시 무경고 부분 로드

- **상태**: Fixed
- **심각도**: High
- **영역**: `BASIC.SYS` (IDE / File Loader)
- **관련 파일**:
  - `sources/basic/bas_ide.c` (`bed_alloc_line`, L54-L61 / `bed_load_file`, L78-L107)
  - `sources/basic/bas_lex.c` (`bas_read_file_dyn`, L261-L286)
- **원인**:
  1. `bas_read_file_dyn()`이 64 KB 초과 파일을 읽기 위해 버퍼를 2배로 확장(`s_heap->realloc`)할 때 실패(`NULL`)하면 에러를 반환하지 않고 이미 읽은 앞부분(`cap - 1` 바이트)만 그대로 반환함.
  2. `bed_alloc_line()`이 줄 길이와 무관하게 빈 줄에도 고정 `BAS_EDIT_MAX_LINE + 1`(513바이트, 힙 오버헤드 포함 544바이트)을 할당해 메모리를 과다 소비함.
  3. `bed_load_file()`에서 `bed_ensure_cap()` 실패 시 `break`로 루프를 조기 종료하고, `bed_alloc_line()` 실패(`NULL`)도 무시한 채 `return true`(`BASIC: Loaded!`)를 반환함.
- **증상**:
  - 저메모리(폴백 힙 112 KB) 환경이나 대용량/다행 `.BAS` 파일 로드 시 뒷부분 내용이 경고 없이 누락되며, 그대로 저장하면 원본 파일 뒷부분이 영구 손실될 수 있음.
- **권장 수정**:
  - `bas_read_file_dyn()`에서 `realloc` 실패 시 버퍼를 해제하고 `NULL`을 반환하거나 별도 truncated 오류 상태를 전파.
  - `bed_load_file()`에서 할당 실패 시 부분 로드를 경고하고 읽기 전용 또는 로드 실패 처리하며, 줄 버퍼는 실제 길이 기반 동적 할당으로 개선.

---

## BUG-005: `BASIC.SYS` 에디터 한 줄 512바이트 초과 및 CR 단독(`\r`) 줄바꿈 무경고 절단

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `BASIC.SYS` (IDE / Line Parser)
- **관련 파일**:
  - `sources/basic/bas_internal.h` (`BAS_EDIT_MAX_LINE`, L26)
  - `sources/basic/bas_ide.c` (`bed_alloc_line`, L55 / `bed_load_file`, L90-L99)
- **원인**:
  1. `bed_alloc_line()`이 `len > BAS_EDIT_MAX_LINE` (512바이트)인 줄을 경고 없이 512바이트로 잘라냄.
  2. `bed_load_file()`이 `\n`만 줄 구분자로 탐색하므로 CR 단독(`\r`) 줄바꿈 파일은 전체가 1줄로 합쳐진 뒤 512바이트에서 잘림.
- **증상**:
  - 512자를 넘는 긴 줄(긴 `DATA`/`PLAY` 문 등)이나 `\r` 단독 줄바꿈 파일을 에디터로 열면 뒷부분이 사라짐.
- **권장 수정**:
  - `bed_load_file()`에서 `\r\n`, `\n`, `\r`을 모두 줄바꿈으로 인식하도록 개선.
  - 줄 길이 제한 초과 시 동적 확장하거나 최소한 상태바에 절단 경고를 표시.

---

## BUG-006: `BASIC.SYS` 에디터 NUL 바이트(`\0`) 포함 파일 줄 절단

- **상태**: Fixed
- **심각도**: Low
- **영역**: `BASIC.SYS` (IDE / Rendering & Serialization)
- **관련 파일**:
  - `sources/basic/bas_ide.c` (`bed_draw`, L219-L220 / `bed_serialize`, L111-L118)
- **원인**:
  - 줄 데이터를 길이 필드 없이 NUL 종료 C 문자열(`strlen`)로만 관리함.
- **증상**:
  - 파일 줄 내부에 `0x00` 바이트가 포함된 경우 그 이후 문자가 에디터에 표시되지 않으며, 저장 시 해당 줄의 뒷부분이 소실됨.
- **권장 수정**:
  - 파일 로드 시 제어 문자/NUL 바이트를 안전하게 치환하거나 줄별 길이 메타데이터를 유지.

---

## BUG-007: `bf64_3d` 토러스(Torus) 폴리곤 와인딩 반전

- **상태**: Fixed
- **심각도**: High
- **영역**: `BF64 3D Demo` (`sources/apps/bf64_3d/bf64_3d.c`)
- **원인 및 수정**: `build_torus()`의 삼각형 인덱스가 CW(`(a,d,c)`, `(a,c,b)`)로 감겨 백페이스 컬링 시 안쪽 뒷면이 그려지던 문제를 외향 CCW(`(a,b,c)`, `(a,c,d)`)로 수정.

---

## BUG-008: `swrend.pak` 스케일 적용 메시의 정점 법선 미정규화

- **상태**: Fixed
- **심각도**: High
- **영역**: `SWREND.PAK` (`sources/apps/bf64_3d/swrend.pak`)
- **원인 및 수정**: `sw_draw_mesh()`에서 `ModelView` 상위 3×3으로 변환한 정점 법선을 재정규화하지 않아 축소(`mat4_scale`)된 오브젝트가 어둡게 그려지던 문제를 `sw_vec3_norm()` 호출로 수정.

---

## BUG-009: `swrend.pak` 근평면 투영 좌표(`sx`/`sy`) 및 Z-버퍼 깊이(`sz`) 32비트 부호 오버플로우

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `SWREND.PAK` (`sources/apps/bf64_3d/swrend.pak`)
- **원인 및 수정**: `sw_project_vert()`에서 `sx`/`sy`를 `[-4096, 4096]`으로 클램프하고, `zu`를 `0..32766`(`vz >> 9`) 범위로 제한해 부호 있는 32비트 고정소수점 오버플로우를 원천 차단.

---

## BUG-010: `bf64_3d` 일시정지 제어 메뉴 텍스트 박스 넘침

- **상태**: Fixed
- **심각도**: Low
- **영역**: `BF64 3D Demo` (`sources/apps/bf64_3d/bf64_3d.c`)
- **원인 및 수정**: 메뉴 박스 폭(`x=16..304`, 288 px)에 맞춰 모든 항목 문자열을 33자 이하로 정리.

---

## BUG-011: `exec_bffs_app_file()`의 잘못된 BFFS 디렉터리 엔트리 크기 오프셋

- **상태**: Fixed
- **심각도**: High
- **영역**: `KERNEL` / `BFFS` (`sources/fs_bffs.c`)
- **원인 및 수정**: 파일 크기 필드를 예약 영역(`ent + 48`)에서 읽어 모든 설치 `.APP` 실행이 실패하던 문제를 정상 오프셋(`ent + 0x08`)으로 수정.

---

## BUG-012: `vga_cur_vc()`의 `s_vcs[0xFF]` 배열 범위 초과 접근

- **상태**: Fixed
- **심각도**: High
- **영역**: `KERNEL` / `VGA` (`sources/vga.c`)
- **원인 및 수정**: `vt == 0xFFU`인 `KERNEL`/`OS.SYS`/`BG_CACHE` 태스크에서 `vga_cur_vc()` 호출 시 `s_vcs[255]`를 참조하던 문제를 `vt >= VC_COUNT` 시 `NULL` 반환으로 수정.

---

## BUG-013: `UNINSTALL` 시 사용자 설치 바이너리 및 `\APPS\<NAME>` 폴더 미삭제

- **상태**: Fixed
- **심각도**: High
- **영역**: `KERNEL` / `APPS` (`sources/fs_apps.c`, `sources/fs_bffs.c`, `sources/fs_internal.h`)
- **원인 및 수정**: `BFFS_ATTR_SYS`가 없는 사용자 설치 바이너리 및 빈 `\APPS\<NAME>` 디렉터리를 삭제하지 못하던 문제를 `bffs_remove_entry_in()` 헬퍼 추가 및 폴더 일치 검증으로 수정.

---

## BUG-014: `fs_move_file()` 동일 파일 이동 시 원본 삭제 및 128 KB 초과 절단

- **상태**: Fixed
- **심각도**: High
- **영역**: `KERNEL` / `BFFS` (`sources/fs_bffs.c`)
- **원인 및 수정**: 복사 전 동일 파일 여부(`BF64_OK` no-op)와 원본 RO/권한/IN-USE를 선검증하도록 변경하고, `fs_copy_file()`을 동적 버퍼 확장(`krealloc`, 최대 4 MB)으로 수정.

---

## BUG-015: 재배치(`R_386_32`) 및 `PKG1` 경계 검사 32비트 정수 오버플로우

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `KERNEL` / `Loader` (`sources/kernel.c`, `sources/fs_sysmod.c`, `sources/pak/pakreg.pak`)
- **원인 및 수정**: `roff + 4U > img_sz`, `data_off + comp_sz > pkg_size`, `reloc_off + reloc_count * 4U` 덧셈 래핑을 뺄셈 기반 경계 검사로 교체.

---

## BUG-016: HDD 부팅 `CONVERT C:` 시 `file_buf`와 `sys_img` 버퍼 중첩

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `KERNEL` / `Legacy Migration` (`sources/fs_legacy.c`)
- **원인 및 수정**: `stage_cap` 검증 및 `file_buf` 오프셋 계산 이전에 `boot_drive`에 따른 `sys_secs`(`P1_SECTORS`)를 먼저 확정하도록 수정.

---

## BUG-017: 비데몬 모드 지연 VT 생성 시 `TERM#N`의 `parent_tid` 오배정

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `KERNEL` / `Scheduler` (`sources/sched.c`)
- **원인 및 수정**: IRQ0 중 인터럽트된 사용자 앱이 `TERM#N`의 부모가 되어 종료 시 터미널까지 같이 종료되던 문제를 `s_daemon_managed || caller_tid == TID_OS`일 때만 `TID_OS`로 설정하도록 수정.

---

## BUG-018: `BG_CACHE` 활성 시 0바이트 `fs_bg_write_file()` 조용한 드롭

- **상태**: Fixed
- **심각도**: Low
- **영역**: `KERNEL` / `BFFS` (`sources/fs_bffs.c`)
- **원인 및 수정**: `fs_write_raw_file()`에서 `bytes == 0U`일 때 `buf == NULL`을 허용(`!buf && bytes > 0U`)하도록 수정.

---

## BUG-019: `swrend.pak` `sw_init()` 재초기화 시 `s_light_view` 및 `s_rtx_refl_cfg` 잔류 상태 미초기화

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `SWREND.PAK` (`sources/apps/bf64_3d/swrend.pak`)
- **원인 및 수정**: `sw_init()`이 `s_light_dir`만 초기화하고 `s_light_view`와 `s_rtx_refl_cfg`, `s_rtx_ncount`, `s_cur_refl_code`, `s_rtx_last_sh_tri`를 초기화하지 않아 이전 앱의 반사 감쇠 설정이나 광원 상태가 다음 세션에 남을 수 있던 문제를 수정(`sw_init()`/`sw_shutdown()`/`sw_begin_frame()` 전수 초기화).

---

## BUG-020: `bf64_3d` 자유 카메라로 `cam_z > 0` 위치 이동 후 `ESC` 메뉴 복귀 시 카메라 Z 텔레포트

- **상태**: Fixed
- **심각도**: Medium
- **영역**: `bf64_3d` (`sources/apps/bf64_3d/bf64_3d.c`)
- **원인 및 수정**: `ESC` 일시정지 메뉴 진입 시 `cam_dist = -cam_z`를 최소 `2`로 클램핑한 뒤 복귀 시 무조건 `cam_z = -cam_dist`를 덮어써, 오브젝트 뒤쪽(`cam_z > 0`)에서 메뉴를 열었다 닫기만 해도 카메라가 `z = -2`로 순간이동하던 문제를 `cam_dist != orig_dist`일 때만 반영하도록 수정.

