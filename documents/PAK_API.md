# BF64 Atlas — PAK API 개발자 레퍼런스

> **대상 시스템**: BF64 Atlas (`Build 2027.00023`)  
> **관련 헤더**: [`sources/pak/pak_abi.h`](../sources/pak/pak_abi.h), [`sources/apps/bf64_3d/swrend_abi.h`](../sources/apps/bf64_3d/swrend_abi.h)  
> **레지스트리 주소**: `0x00000600` (`BF64_PAK_REG_ADDR`, 매직 `"PAK1"` = `0x314B4150`)

BF64 Atlas의 모든 외부 32비트 앱(`BF64APP1`), 시스템 도구(`SYS1`), 동적 라이브러리(`PAK1`)는 커널에 직접 링크하지 않고 **하이브리드 `.pak` 레지스트리(`BF64PakRegistry`)**를 통해 그래픽·사운드·입력·메모리·3D 렌더러 등의 API를 동적으로 조회·호출합니다.

---

## 1. 기본 사용법 및 앱 진입점 템플릿

### 1.1 `BF64PakRegistry` 메서드

| 메서드 | 시그니처 | 설명 |
| :--- | :--- | :--- |
| `get` | `const void *(*get)(const char *name)` | 이미 등록된 정적/동적 `.pak` API 구조체 포인터 조회 |
| `reg` | `int (*reg)(const char *name, const void *api, uint32_t abi_ver, uint32_t flags)` | 새 `.pak` API 등록 |
| `load_sys_pak` | `const void *(*load_sys_pak)(const char *pak_name)` | `C:\SYSTEM\PAK\<pak_name>`에서 동적 `PAK1` 로드·재배치·초기화 |
| `load_disk` | `const void *(*load_disk)(uint8_t dev_id, uint32_t lba, uint32_t max_secs)` | 디스크의 원시 LBA에서 동적 `PAK1` 로드 (앱 디스크 동봉 `.pak`용) |
| `acquire` | `int (*acquire)(const char *name)` | 동적 `.pak` 참조 카운트 증가 (사용 중 `unload` 보호) |
| `release` | `int (*release)(const char *name)` | 동적 `.pak` 참조 카운트 감소 |
| `unload` | `int (*unload)(const char *name)` | 참조 카운트가 0인 동적 `.pak` 언로드 및 `kheap` 해제 |
| `list` | `int (*list)(uint32_t idx, char name_out[16], uint32_t *flags_out, uint32_t *ver_out)` | 등록된 `.pak` 목록 순회 |

### 1.2 외부 32비트 앱(`BF64APP1`) 기본 템플릿

```c
#include "../../pak/pak_abi.h"

__attribute__((section(".entry")))
int app_main(const BF64PakRegistry *reg, uint8_t dev_id) {
    (void)dev_id;
    if (!reg || reg->magic != BF64_PAK_REG_MAGIC) return -1;

    const VgaPakApi  *vga = (const VgaPakApi *)reg->get("vga.pak");
    const KbdPakApi  *kbd = (const KbdPakApi *)reg->get("kbd.pak");
    if (!vga || !kbd) return -2;

    vga->shell_puts("Hello from BF64 Atlas app!\nPress any key...\n");
    (void)kbd->getkey();
    return 0;
}
```

---

## 2. 커널 정적 팩 API (13종)

정적 팩은 부팅 시 커널이 `0x00000600` 레지스트리에 자동 등록하므로 `reg->get("<이름>")`으로 즉시 사용할 수 있습니다.

### 2.1 `vga.pak` — 80×25 컬러 텍스트 콘솔 (`VgaPakApi`)

가상 터미널(`TERM#1..#4`)별로 가상화된 80×25 텍스트 화면과 셸 출력을 제공합니다.

```c
const VgaPakApi *vga = (const VgaPakApi *)reg->get("vga.pak");
vga->cursor_enable(false);
vga->draw_box(5, 10, 15, 70, 0x1F, 0x17);   /* 파란 배경 흰 테두리 상자 */
vga->print_center(7, "BF64 Atlas Text UI", 0x1E);
vga->print_at(10, 14, "Press any key to exit...", 0x1F);
vga->cursor_set(24, 0);
vga->cursor_enable(true);
```

- 주요 함수: `cursor_enable(bool)`, `cursor_set(row, col)`, `fill_rect(r0, c0, r1, c1, ch, attr)`, `draw_box(r0, c0, r1, c1, border_attr, fill_attr)`, `print_at(row, col, s, attr)`, `print_center(row, s, attr)`, `shell_putchar(c)`, `shell_puts(s)`

---

### 2.2 `vga12.pak` — 공식 640×480 16색 그래픽 (`Vga12PakApi`)

BIOS `INT 10h` Mode 12h (`VGA12_W=640`, `VGA12_H=480`) 4-Plane 더블 버퍼 그래픽 드라이버입니다. 종료 전 반드시 `leave()`를 호출해야 텍스트 모드로 안전하게 복귀합니다.

```c
const Vga12PakApi *v12 = (const Vga12PakApi *)reg->get("vga12.pak");
const KbdPakApi   *kbd = (const KbdPakApi *)reg->get("kbd.pak");

if (v12 && v12->enter()) {
    v12->clear(1U);                               /* 파란 배경 (색상 0..15) */
    v12->box(40, 40, 600, 440, 15U, false);       /* 흰색 외곽선 */
    v12->fill_rect(60, 60, 200, 100, 3U);         /* 청록 사각형 */
    v12->circle(320, 240, 90, 14U);               /* 노란 원 */
    v12->line(60, 420, 580, 60, 12U);             /* 빨간 대각선 */
    v12->draw_text(210, 232, "640x480 VGA Mode 12h!", 15U);
    v12->flip();                                  /* 백버퍼 -> VRAM 전송 */

    (void)kbd->getkey();
    v12->leave();
}
```

- **고속 리니어 출력 (`blit_linear`)**: 640×480 선형 `uint8_t` 배열(각 픽셀 `0..15`)을 한 번에 4-Plane 백버퍼로 변환합니다.
  ```c
  /* linear_fb: 640 * 480 바이트 (각 바이트 0..15) */
  v12->blit_linear(linear_fb);
  v12->draw_text(8, 4, "HUD Overlay", 15U); /* blit 후 8x16 텍스트 덧그리기 가능 */
  v12->flip();
  ```
- **팔레트 커스터마이징**: `v12->set_pal(idx_0_15, r8, g8, b8)` (8비트 RGB 입력, 내부에서 6비트 DAC로 자동 변환).

---

### 2.3 `vga256.pak` — 320×200 256색 그래픽 (`Vga256PakApi`)

Mode 13h (`VGA256_W=320`, `VGA256_H=200`) 선형 256색 드라이버입니다.

```c
const Vga256PakApi *g = (const Vga256PakApi *)reg->get("vga256.pak");
if (g && g->enter(true)) {                        /* double_buf = true */
    g->clear(0U);
    g->box(10, 10, 310, 190, 15U, false);
    g->circle(160, 100, 60, 14U);
    g->draw_text(90, 96, "320x200x256!", 11U);

    /* 백버퍼 직접 픽셀 기록도 가능 */
    uint8_t *fb = g->backbuf();
    if (fb) fb[100 * VGA256_W + 160] = 12U;

    g->flip();
    g->leave();
}
```

---

### 2.4 `audio.pak` — 커널 사운드 드라이버 (`AudioPakApi`)

부팅 시 **Intel ICH AC'97 (PCI)** → **Sound Blaster 16 (ISA)** 순으로 자동 감지합니다. 32 KB 정렬 DMA 버퍼, Bresenham 위상 누산기, 3 ms 안티팝 페이드, 48 kHz 선형 리샘플러를 내장합니다.

| 상수 / 함수 | 설명 |
| :--- | :--- |
| `AUDIO_DEV_NONE` (`0`), `AUDIO_DEV_SB16` (`1`), `AUDIO_DEV_AC97` (`2`) | `device_type()` 반환값 |
| `device_name()` | 감지된 장치 상세 문자열 (예: `"Intel ICH AC'97 (VRA)"`, `"Sound Blaster 16 (ISA 0x220, DSP v4.5)"`) |
| `set_volume(vol_0_15)` / `get_volume()` | 마스터 볼륨 설정·조회 (`0`=음소거 .. `15`=최대) |
| `tone(freq_hz, ms)` | 지정 주파수·길이(ms) 구형파 톤 재생 (비동기 DMA 시작) |
| `play_pcm(pcm8, len, rate_hz)` | 8비트 unsigned PCM(`0..255`, 무음=`128`) 재생 (`len <= 65536`) |
| `stop()` / `is_playing()` | 재생 즉시 중단 / 현재 DMA 재생 여부 조회 |

```c
const AudioPakApi  *aud  = (const AudioPakApi *)reg->get("audio.pak");
const TimingPakApi *time = (const TimingPakApi *)reg->get("timing.pak");

if (aud && aud->device_type() != AUDIO_DEV_NONE) {
    aud->set_volume(12U);

    /* 1) 비동기 톤 재생 후 음 길이만큼 대기 (연속 음표 재생 시 필수) */
    aud->tone(440U, 250U);                        /* A4, 250 ms */
    time->delay_ms(260U);
    aud->tone(554U, 250U);                        /* C#5 */
    time->delay_ms(260U);
    aud->tone(659U, 400U);                        /* E5 */
    time->delay_ms(410U);

    /* 2) 8비트 Unsigned PCM 효과음 재생 (11025 Hz, 4096 샘플) */
    static uint8_t pcm[4096];
    for (uint32_t i = 0; i < 4096U; i++) {
        pcm[i] = ((i / (8U + (i >> 8))) & 1U) ? 200U : 56U; /* 레이저 스윕 */
    }
    aud->play_pcm(pcm, 4096U, 11025U);
    while (aud->is_playing()) time->delay_ms(10U);
    aud->stop();
}
```

---

### 2.5 `kbd.pak` — 키보드 입력 (`KbdPakApi`)

블로킹 대기(`getkey`)와 게임·시뮬레이션 루프용 **비블로킹 폴링(`try_getkey`)**을 모두 제공합니다.

- 주요 키 코드 상수 (`pak_abi.h`):
  - `KEY_ESC` (`0x001B`), `KEY_ENTER` (`0x000D`), `KEY_TAB` (`0x0009`), `KEY_BS` (`0x0008`)
  - `KEY_UP` (`0x0148`), `KEY_DOWN` (`0x0150`), `KEY_LEFT` (`0x014B`), `KEY_RIGHT` (`0x014D`)
  - `KEY_HOME` (`0x0147`), `KEY_END` (`0x014F`), `KEY_PGUP` (`0x0149`), `KEY_PGDN` (`0x0151`), `KEY_DEL` (`0x0153`)
  - `KEY_F1`..`KEY_F6` (`0x013B`..`0x0140`), `KEY_CTRL_ALT_DEL` (`0x0199`)

```c
const KbdPakApi *kbd = (const KbdPakApi *)reg->get("kbd.pak");
kbd->flush();

/* 실시간 게임/시뮬레이션 비블로킹 입력 루프 */
bool running = true;
while (running) {
    uint16_t k = 0U;
    if (kbd->try_getkey) {
        while (kbd->try_getkey(&k)) {
            if (k == KEY_ESC)          running = false;
            else if (k == 'w' || k == 'W' || k == KEY_UP)   { /* 전진 */ }
            else if (k == 's' || k == 'S' || k == KEY_DOWN) { /* 후진 */ }
            else if (k == ' ')                              { /* 일시정지 토글 */ }
        }
    } else if (kbd->check_esc()) {
        running = false;
    }
    /* ... 프레임 렌더링 ... */
}
```

---

### 2.6 `mouse.pak` — PS/2 마우스 + IntelliMouse 휠 (`MousePakApi`)

```c
const MousePakApi *mouse = (const MousePakApi *)reg->get("mouse.pak");
bool has_mouse = (mouse && mouse->is_present());
if (has_mouse) {
    mouse->set_bounds(VGA12_W, VGA12_H);          /* 640x480 좌표 경계 설정 */
}

/* 매 프레임 폴링 */
if (has_mouse) {
    MouseState ms;
    mouse->poll(&ms);
    if (ms.pressed & MOUSE_BTN_LEFT)  { /* 좌클릭 엣지 트리거 (ms.x, ms.y) */ }
    if (ms.pressed & MOUSE_BTN_RIGHT) { /* 우클릭 */ }
    if (ms.buttons & MOUSE_BTN_MID)   { /* 중간버튼 드래그: ms.dx, ms.dy */ }
    if (ms.dz != 0)                   { /* 스크롤 휠: +위 / -아래 */ }

    /* Mode 12h 백버퍼에 10x14 화살표 커서 그리기 (flip() 직전에 호출) */
    mouse->draw_cursor_gfx(ms.x, ms.y);
}
```

---

### 2.7 `timing.pak` — 지연 및 250 Hz 고정밀 FPS 측정 (`TimingPakApi`)

`get_ticks()`는 250 Hz PIT IRQ0 틱 카운터(`tick_hz() == 250`)를 반환합니다.

```c
const TimingPakApi *tm = (const TimingPakApi *)reg->get("timing.pak");
uint32_t hz      = tm->tick_hz();                 /* 250 */
uint32_t fps_t0  = tm->get_ticks();
uint32_t frames  = 0U, fps_x10 = 0U, frame_ms = 0U;

for (;;) {
    /* ... 1프레임 렌더링 ... */
    frames++;
    uint32_t now = tm->get_ticks();
    uint32_t dt  = now - fps_t0;
    if (dt >= hz / 2U) {                          /* 0.5초마다 FPS 갱신 */
        fps_x10  = (frames * hz * 10U) / dt;      /* 소수 1자리 (예: 305 = 30.5 FPS) */
        frame_ms = (dt * 1000U) / (frames * hz);
        fps_t0   = now;
        frames   = 0U;
    }
}
```

---

### 2.8 `kheap.pak` — E820 동적 힙 할당자 (`KHeapPakApi`)

최대 ~3.5 GB 확장 RAM에서 태스크 소유자 ID(`owner_tid`)별로 추적되는 동적 메모리를 할당합니다.

```c
#define MY_OWNER_TID 4U
const KHeapPakApi *heap = (const KHeapPakApi *)reg->get("kheap.pak");

uint8_t *buf = (uint8_t *)heap->zalloc(65536U, MY_OWNER_TID);
if (!buf) return -1;

/* 필요 시 크기 확장 */
uint8_t *bigger = (uint8_t *)heap->realloc(buf, 131072U, MY_OWNER_TID);
if (bigger) buf = bigger;

/* 힙 상태 조회 */
KHeapStats hs;
heap->stats(&hs);                                 /* hs.free_bytes, hs.used_bytes 등 */

/* 해제 (개별 free 또는 소유자 일괄 회수) */
heap->free(buf);
```

---

### 2.9 `memstr.pak` · `tui.pak` · `fs.pak` · `endian.pak` · `bfutil.pak`

```c
/* memstr.pak: 안전한 문자열 빌더 (버퍼 오버플로우 방지) */
const MemStrPakApi *ms = (const MemStrPakApi *)reg->get("memstr.pak");
char line[64];
int pos = 0; line[0] = '\0';
ms->sb_append(line, &pos, sizeof(line), "Score: ");
ms->sb_u32(line, &pos, sizeof(line), 12345U);
ms->sb_char(line, &pos, sizeof(line), '!');

/* tui.pak: 표준 파란 TUI 확인창 & 100단계 진행률 바 */
const TuiPakApi *tui = (const TuiPakApi *)reg->get("tui.pak");
if (tui->confirm_window("My App", "Confirm Action",
                        "This will start processing.", "",
                        "Proceed? (Y/N)", "Y=Yes  N=Cancel")) {
    tui->draw_dialog("Working...");
    tui->draw_bar_frame();
    for (uint32_t i = 0; i <= 100U; i++) tui->update_bar(i, 100U);
}

/* fs.pak + endian.pak: 드라이브 원시 섹터 읽기 및 리틀 엔디안 파싱 */
const FsPakApi     *fs = (const FsPakApi *)reg->get("fs.pak");
const EndianPakApi *en = (const EndianPakApi *)reg->get("endian.pak");
uint8_t dev_id = 0U, sec[512];
if (fs->letter_to_dev_id('A', &dev_id) && fs->read_raw_sector(dev_id, 0U, sec)) {
    uint16_t sig = en->rd16(sec + 510);           /* 0xAA55 */
    (void)sig;
}
```

---

## 3. 동적 팩 API — `swrend.pak` (ABI v7) 3D 소프트웨어 렌더러 & 순수 메시 RTX

[`sources/apps/bf64_3d/swrend_abi.h`](../sources/apps/bf64_3d/swrend_abi.h)를 include하여 사용합니다.  
100% 16.16 정수 고정소수점(`fx16_t`, `FX_ONE = 65536`)으로 동작하며 x87 FPU나 libgcc 64비트 나눗셈을 사용하지 않습니다. `vga12.pak`(640×480) 또는 `vga256.pak`(320×200) 중 활성화된 모드를 자동 감지합니다.

### 3.1 동적 로드 · ABI v7 검증 · 참조 카운트

```c
#include "../../pak/pak_abi.h"
#include "../bf64_3d/swrend_abi.h"

const SwRendPakApi *r3d = (const SwRendPakApi *)reg->get("swrend.pak");
if (r3d && r3d->abi_version != SWREND_ABI_VER) {
    if (reg->unload) (void)reg->unload("swrend.pak");
    r3d = NULL;
}
if (!r3d && reg->load_sys_pak) {
    r3d = (const SwRendPakApi *)reg->load_sys_pak("swrend.pak"); /* C:\SYSTEM\PAK\SWREND.PAK */
}
if (!r3d || r3d->abi_version != SWREND_ABI_VER) return -3;
if (reg->acquire) (void)reg->acquire("swrend.pak");

/* ... 사용 완료 후 종료 시 반드시 해제 ... */
r3d->shutdown();
if (reg->release) (void)reg->release("swrend.pak");
```

### 3.2 주요 상수 · 플래그 · 구조체

- **셰이딩 모드 (`set_mode`)**: `SWREND_MODE_WIRE` (`0`), `SWREND_MODE_FLAT` (`1`), `SWREND_MODE_GOURAUD` (`2`), `SWREND_MODE_TEX` (`3`)
- **렌더 플래그 (`set_flags`)**:
  - `SWREND_FLAG_ZTEST` (`0x01`), `SWREND_FLAG_CULL` (`0x02`), `SWREND_FLAG_FOG` (`0x04`)
  - `SWREND_FLAG_PERSP` (`0x08`, 16픽셀 분할 원근 보정 텍스처)
  - `SWREND_FLAG_SPECULAR` (`0x10`, Blinn-Phong 스페큘러)
  - `SWREND_FLAG_ZWRITE` (`0x20`, 독립 깊이 쓰기 마스크)
  - `SWREND_FLAG_DITHER` (`0x40`, 4×4 Bayer 디더링)
  - `SWREND_FLAG_RTX` (`0x80`, 순수 메시 이진 BVH 그림자 + 반사 메시 1-바운스 거울 반사)
- **컬러 램프 (0..7)**: `SWREND_RAMP_GRAY`, `RED`, `GREEN`, `BLUE`, `CYAN`, `YELLOW`, `MAGENTA`, `ORANGE`
- **머티리얼 (`SwMaterial`)**: `{ ambient(0..31), diffuse(0..31), specular(0..16), shininess(1..32) }`
  - `specular >= 12`로 설정된 메시는 `SWREND_FLAG_RTX` 활성 시 1-바운스 거울 반사 표면으로 취급됩니다.
- **반사광 감쇠 파라미터 (`SwRtxReflParams`, `set_rtx_refl`)**:
  ```c
  typedef struct {
      uint8_t strength;    /* 기본 반사 강도 0..16 (0=반사 끔, 11=광택, 16=완전 거울) */
      uint8_t falloff;     /* 거리 감쇠율 0..16 (0=감쇠 없음, 3=자연스러움, 7=급감쇠) */
      uint8_t fresnel;     /* 비스듬한 시야각 프레넬 가중 0..8 */
      uint8_t min_weight;  /* 최소 반사 하한 0..16 (0이면 max_dist에서 완전 소멸) */
      fx16_t  max_dist;    /* 최대 반사 광선 거리 (16.16 월드 단위) */
  } SwRtxReflParams;
  ```

### 3.3 전체 3D + 순수 메시 RTX 렌더링 예제 (640×480 Mode 12h)

```c
/* 1. VGA Mode 12h 진입 및 swrend.pak 초기화 */
if (!v12->enter()) return -4;
if (!r3d->init(4U)) { v12->leave(); return -5; }
r3d->init_palette();

/* 2. 뷰포트 & 원근 투영 행렬 설정 (상하단 HUD 여백 제외) */
r3d->set_viewport(0, 24, VGA12_W, VGA12_H - 48);
SwMat4 proj;
fx16_t aspect = r3d->fx_div(FX_FROM_INT(VGA12_W), FX_FROM_INT(VGA12_H - 48));
r3d->mat4_perspective(&proj, 54, aspect, FX_HALF, FX_FROM_INT(80));
r3d->set_proj(&proj);

/* 3. 렌더 해상도, RTX 품질 및 반사광 감쇠 파라미터 설정 */
r3d->set_render_scale(1U);                        /* 1=640x480, 2=320x240, 4=160x120 */
r3d->set_flags(SWREND_FLAGS_DEFAULT | SWREND_FLAG_RTX);
r3d->set_rtx_params(2U, 0);                       /* 2x2 고속 RTX (1=HD, 2=2X, 4=4X) */
SwRtxReflParams refl = { 11U, 3U, 2U, 0U, FX_FROM_INT(16) };
r3d->set_rtx_refl(&refl);
r3d->set_light(26000, 38000, -46000, 5U);         /* 월드 공간 고정 광원 */

/* 4. 카메라 뷰 행렬 (LookAt) */
SwVec3 eye = { 0, FX_HALF, -FX_FROM_INT(6) };
SwVec3 tgt = { 0, 0, 0 };
SwVec3 up  = { 0, FX_ONE, 0 };
SwMat4 view;
r3d->mat4_lookat(&view, &eye, &tgt, &up);
r3d->set_view(&view);

/* 5. 프레임 시작 (배경색 0=검정; 순수 메시 RTX는 배경을 임의로 덮어쓰지 않음) */
r3d->begin_frame(0U);

/* 5-a. 앱 자체 반사 바닥 메시 제출 (specular >= 12 -> RTX 1-바운스 반사 활성) */
SwMat4 id;
r3d->mat4_identity(&id);
r3d->set_model(&id);
SwMaterial floor_mat = { 6U, 18U, 14U, 16U };
r3d->set_material(&floor_mat);
r3d->set_mode(SWREND_MODE_FLAT);
r3d->draw_mesh(floor_verts, floor_vcount, floor_tris, floor_tcount);

/* 5-b. 일반 3D 오브젝트 제출 (바닥에 실제 BVH 그림자 및 역상 반사 생성) */
SwMat4 mdl;
r3d->mat4_rot_xyz(&mdl, 0, angle_y, 0);
r3d->set_model(&mdl);
SwMaterial obj_mat = { 5U, 22U, 10U, 16U };
r3d->set_material(&obj_mat);
r3d->set_mode(SWREND_MODE_GOURAUD);
r3d->draw_mesh(obj_verts, obj_vcount, obj_tris, obj_tcount);

/* 6. RTX 리졸브 + 디더링 블릿 -> 선명한 640x480 HUD 덧그리기 -> 화면 플립 */
r3d->flush();
v12->draw_text(8, 4, "My 3D Game (640x480 RTX)", 15U);
v12->flip();

/* 7. 종료 시 정리 */
r3d->shutdown();
v12->leave();
```

---

## 4. 나만의 동적 `.pak` DLL 만들기 (`PAK1`)

동적 `.pak`는 독립 32비트 재배치 바이너리(`load_addr = 0`, `R_386_32`)로 빌드하며, `pak_init()` 진입점과 `.header` 섹션의 `PakBinHeader`를 선언해야 합니다. (실제 예제: [`sources/apps/bf64_edit/editstat.pak`](../sources/apps/bf64_edit/editstat.pak))

```c
#include "../../pak/pak_abi.h"

typedef struct {
    uint32_t abi_version;
    uint32_t (*add_u32)(uint32_t a, uint32_t b);
} MyMathPakApi;

static uint32_t my_add(uint32_t a, uint32_t b) { return a + b; }
static const MyMathPakApi s_api = { 1U, my_add };

const void *pak_init(const BF64PakRegistry *reg) {
    if (!reg || reg->magic != BF64_PAK_REG_MAGIC) return (const void *)0;
    return &s_api;
}

__attribute__((section(".header"), used))
const PakBinHeader g_pak_header = {
    BF64_PAK_REG_MAGIC, BF64_PAK_ABI_VER, "mymath.pak",
    0, 0, 0, 0, 0, 0   /* build_img.py patch-pak이 크기·오프셋·재배치 테이블 자동 기록 */
};
```

### 빌드 및 패키징 명령
```bash
gcc -m32 -ffreestanding -Os -Wall -Wextra -fno-pic -fno-pie -fno-stack-protector \
    -fno-builtin -mno-sse -mno-mmx -x c -c mymath.pak -o mymath.o
ld -m elf_i386 -z noexecstack --emit-relocs -T sources/apps/dynpak.ld -o mymath.elf mymath.o
objcopy -O binary mymath.elf mymath.pak.bin
python3 sources/tools/build_img.py patch-pak mymath.elf mymath.pak.bin
```
생성된 `mymath.pak.bin`을 `C:\SYSTEM\PAK\MYMATH.PAK`에 복사하면 어떤 앱에서든 `reg->load_sys_pak("mymath.pak")`으로 즉시 로드해 사용할 수 있습니다.
