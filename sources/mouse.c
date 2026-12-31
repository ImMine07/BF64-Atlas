#include "bf64.h"

/* =========================================================================
 * mouse.c - Phase 10.4: Standard PS/2 Mouse Driver (i8042 AUX / IRQ 12)
 *   - Supports standard 3-byte PS/2 packets + 4-byte IntelliMouse wheel
 *   - Graceful fallback (present = false) when no PS/2 mouse is attached
 *   - Wakes sleeping active-VT tasks immediately on click/wheel/motion
 *   - Renders crisp 10x14 arrow cursor for VGA Mode 12h (640x480x16)
 * ========================================================================= */

static volatile bool    s_present   = false;
static volatile bool    s_has_wheel = false;
static volatile int16_t s_bound_w   = VGA12_W;
static volatile int16_t s_bound_h   = VGA12_H;
static volatile int16_t s_x         = VGA12_W / 2;
static volatile int16_t s_y         = VGA12_H / 2;
static volatile int32_t s_acc_dx    = 0;
static volatile int32_t s_acc_dy    = 0;
static volatile int32_t s_acc_dz    = 0;
static volatile uint8_t s_buttons   = 0U;
static volatile uint8_t s_pressed   = 0U;

static uint8_t s_pkt[4];
static uint8_t s_pkt_idx = 0U;

#ifndef BF64_HOST_TEST

static bool mouse_wait_write(void) {
    for (uint32_t i = 0U; i < 100000U; i++) {
        if ((inb(0x64) & 0x02U) == 0U) return true;
        io_wait();
    }
    return false;
}

static bool mouse_wait_read(void) {
    for (uint32_t i = 0U; i < 100000U; i++) {
        if ((inb(0x64) & 0x01U) != 0U) return true;
        io_wait();
    }
    return false;
}

static void mouse_drain_output(void) {
    for (uint32_t i = 0U; i < 64U; i++) {
        if ((inb(0x64) & 0x01U) == 0U) break;
        (void)inb(0x60);
        io_wait();
    }
}

static bool mouse_write_aux(uint8_t val) {
    if (!mouse_wait_write()) return false;
    outb(0x64, 0xD4U);
    if (!mouse_wait_write()) return false;
    outb(0x60, val);
    return true;
}

static bool mouse_read_byte(uint8_t *out) {
    if (!mouse_wait_read()) return false;
    uint8_t b = inb(0x60);
    if (out) *out = b;
    return true;
}

static bool mouse_send_cmd(uint8_t cmd) {
    if (!mouse_write_aux(cmd)) return false;
    uint8_t ack = 0U;
    if (!mouse_read_byte(&ack)) return false;
    return (ack == 0xFAU);
}

static bool mouse_set_sample_rate(uint8_t rate) {
    if (!mouse_send_cmd(0xF3U)) return false;
    return mouse_send_cmd(rate);
}

void mouse_init(void) {
    s_present   = false;
    s_has_wheel = false;
    s_pkt_idx   = 0U;
    s_bound_w   = VGA12_W;
    s_bound_h   = VGA12_H;
    s_x         = VGA12_W / 2;
    s_y         = VGA12_H / 2;
    s_acc_dx    = 0;
    s_acc_dy    = 0;
    s_acc_dz    = 0;
    s_buttons   = 0U;
    s_pressed   = 0U;

    mouse_drain_output();

    /* Enable PS/2 Auxiliary (Mouse) Port */
    if (!mouse_wait_write()) return;
    outb(0x64, 0xA8U);

    /* Read i8042 Controller Command Byte */
    if (!mouse_wait_write()) return;
    outb(0x64, 0x20U);
    uint8_t status = 0U;
    if (!mouse_read_byte(&status)) return;

    /* Enable IRQ12 (bit 1) and ensure Aux clock is enabled (clear bit 5) */
    status = (uint8_t)((status | 0x02U) & (uint8_t)~0x20U);
    if (!mouse_wait_write()) return;
    outb(0x64, 0x60U);
    if (!mouse_wait_write()) return;
    outb(0x60, status);

    /* Set mouse defaults */
    if (!mouse_send_cmd(0xF6U)) {
        mouse_drain_output();
        return;
    }

    /* IntelliMouse wheel magic sequence: sample rates 200, 100, 80 -> Get ID */
    if (mouse_set_sample_rate(200U) &&
        mouse_set_sample_rate(100U) &&
        mouse_set_sample_rate(80U) &&
        mouse_send_cmd(0xF2U)) {
        uint8_t dev_id = 0U;
        if (mouse_read_byte(&dev_id) && (dev_id == 3U || dev_id == 4U)) {
            s_has_wheel = true;
        }
    }

    /* Enable data reporting */
    if (!mouse_send_cmd(0xF4U)) {
        mouse_drain_output();
        return;
    }

    mouse_drain_output();
    s_present = true;
}

#else /* BF64_HOST_TEST */

void mouse_init(void) {
    s_present   = false;
    s_has_wheel = false;
    s_pkt_idx   = 0U;
    s_bound_w   = VGA12_W;
    s_bound_h   = VGA12_H;
    s_x         = VGA12_W / 2;
    s_y         = VGA12_H / 2;
    s_acc_dx    = 0;
    s_acc_dy    = 0;
    s_acc_dz    = 0;
    s_buttons   = 0U;
    s_pressed   = 0U;
}

void mouse_host_configure(bool present, bool has_wheel) {
    mouse_init();
    s_present   = present;
    s_has_wheel = has_wheel;
}

#endif

void mouse_feed_byte(uint8_t b) {
    if (!s_present) return;

#ifndef BF64_HOST_TEST
    uint32_t eflags = 0U;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(eflags) :: "memory");
#endif

    bool wake = false;
    /* Byte 0 sync check: bit 3 (0x08) must always be set in PS/2 packets */
    if (s_pkt_idx == 0U && (b & 0x08U) == 0U) {
        goto done;
    }

    s_pkt[s_pkt_idx++] = b;
    uint8_t pkt_len = s_has_wheel ? 4U : 3U;
    if (s_pkt_idx < pkt_len) goto done;
    s_pkt_idx = 0U;

    uint8_t flags = s_pkt[0];
    /* Discard overflowed packets */
    if ((flags & 0xC0U) != 0U) goto done;

    int32_t dx = (int32_t)s_pkt[1] - (((flags & 0x10U) != 0U) ? 256 : 0);
    int32_t dy = (int32_t)s_pkt[2] - (((flags & 0x20U) != 0U) ? 256 : 0);
    /* Screen Y grows downward; PS/2 Y grows upward */
    dy = -dy;

    int32_t dz = 0;
    if (s_has_wheel) {
        uint8_t raw_z = s_pkt[3] & 0x0FU;
        if (raw_z >= 8U) dz = (int32_t)raw_z - 16;
        else             dz = (int32_t)raw_z;
        /* Positive dz = scroll up (wheel forward), negative = scroll down */
        dz = -dz;
    }

    int32_t nx = (int32_t)s_x + dx;
    int32_t ny = (int32_t)s_y + dy;
    int32_t max_x = (s_bound_w > 1) ? ((int32_t)s_bound_w - 1) : 0;
    int32_t max_y = (s_bound_h > 1) ? ((int32_t)s_bound_h - 1) : 0;
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx > max_x) nx = max_x;
    if (ny > max_y) ny = max_y;

    s_x = (int16_t)nx;
    s_y = (int16_t)ny;
    s_acc_dx += dx;
    s_acc_dy += dy;
    s_acc_dz += dz;

    uint8_t new_btn = flags & (MOUSE_BTN_LEFT | MOUSE_BTN_RIGHT | MOUSE_BTN_MID);
    uint8_t rising  = (uint8_t)(new_btn & (uint8_t)(~s_buttons));
    s_buttons = new_btn;
    s_pressed |= rising;

    if (dx != 0 || dy != 0 || dz != 0 || rising != 0U) {
        wake = true;
    }

done:
#ifndef BF64_HOST_TEST
    if (eflags & 0x200U) {
        __asm__ volatile("sti" ::: "memory");
    }
    if (wake) {
        sched_wake_vt(vga_active_vt());
    }
#else
    (void)wake;
#endif
}

void mouse_irq12_handler(void) {
#ifndef BF64_HOST_TEST
    for (int i = 0; i < 8; i++) {
        uint8_t st = inb(0x64);
        if ((st & 0x21U) != 0x21U) break;
        uint8_t b = inb(0x60);
        mouse_feed_byte(b);
    }
#endif
}

bool mouse_is_present(void) {
    return s_present;
}

void mouse_set_bounds(int16_t w, int16_t h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    s_bound_w = w;
    s_bound_h = h;
    if (s_x >= w) s_x = (int16_t)(w - 1);
    if (s_y >= h) s_y = (int16_t)(h - 1);
    if (s_x < 0)  s_x = 0;
    if (s_y < 0)  s_y = 0;
}

void mouse_poll(MouseState *out) {
    if (!out) return;
#ifndef BF64_HOST_TEST
    uint32_t eflags = 0U;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(eflags) :: "memory");
#endif
    out->x       = s_x;
    out->y       = s_y;
    int32_t dx   = s_acc_dx;
    int32_t dy   = s_acc_dy;
    int32_t dz   = s_acc_dz;
    if (dx > 32767)  dx = 32767;
    if (dx < -32768) dx = -32768;
    if (dy > 32767)  dy = 32767;
    if (dy < -32768) dy = -32768;
    if (dz > 127)    dz = 127;
    if (dz < -128)   dz = -128;
    out->dx      = (int16_t)dx;
    out->dy      = (int16_t)dy;
    out->dz      = (int8_t)dz;
    out->buttons = s_buttons;
    out->pressed = s_pressed;
    out->present = s_present ? 1U : 0U;

    s_acc_dx  = 0;
    s_acc_dy  = 0;
    s_acc_dz  = 0;
    s_pressed = 0U;
#ifndef BF64_HOST_TEST
    if (eflags & 0x200U) {
        __asm__ volatile("sti" ::: "memory");
    }
#endif
}

#ifndef BF64_HOST_TEST
/* Crisp 10x14 classic arrow cursor for VGA Mode 12h (white border, black fill) */
static const char *const s_cursor_bmp[14] = {
    "X.........",
    "XX........",
    "X#X.......",
    "X##X......",
    "X###X.....",
    "X####X....",
    "X#####X...",
    "X######X..",
    "X#######X.",
    "X####XXXXX",
    "X##X#X....",
    "X#X.X#X...",
    "XX..X#X...",
    "X....XX..."
};
#endif

void mouse_draw_cursor_gfx(int x, int y) {
#ifdef BF64_HOST_TEST
    (void)x; (void)y;
#else
    if (!s_present || !vga12_is_active()) return;
    for (int row = 0; row < 14; row++) {
        int py = y + row;
        if (py < 0 || py >= VGA12_H) continue;
        const char *line = s_cursor_bmp[row];
        for (int col = 0; col < 10; col++) {
            char ch = line[col];
            if (ch == '.') continue;
            int px = x + col;
            if (px < 0 || px >= VGA12_W) continue;
            vga12_putpx(px, py, (ch == 'X') ? 15U : 0U);
        }
    }
#endif
}
