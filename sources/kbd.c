#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - PS/2 8042 Set-1 Keyboard Driver with Multi-VT Routing
 *   - Alt+F1..Alt+F4 switches Virtual Monitors (VT1..VT4) instantaneously
 *   - Small 8-slot VT key ring + repeat-coalescing prevents key backlog lag
 *   - Key-release (Break) purges any queued repeats of that key immediately
 *   - kbd_flush() drains 8042 completely and suppresses held keys until release
 * ========================================================================= */

static bool s_shift = false;
static bool s_ctrl  = false;
static bool s_alt   = false;
static bool s_caps  = false;
static bool s_e0    = false;

/* Scancode key-down state & flush-suppression mask (0..127 normal, 128..255 E0) */
static uint8_t s_key_down[256];
static uint8_t s_suppress[256];

static const char s_map_norm[128] = {
    0,   27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\r', 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0
};

static const char s_map_shift[128] = {
    0,   27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\r', 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0
};

static uint16_t decode_nav_sc(uint8_t sc) {
    if (sc == 0x47) return KEY_HOME;
    if (sc == 0x48) return KEY_UP;
    if (sc == 0x49) return KEY_PGUP;
    if (sc == 0x4B) return KEY_LEFT;
    if (sc == 0x4D) return KEY_RIGHT;
    if (sc == 0x4F) return KEY_END;
    if (sc == 0x50) return KEY_DOWN;
    if (sc == 0x51) return KEY_PGDN;
    if (sc == 0x53) return KEY_DEL;
    return KEY_NONE;
}

static uint16_t decode_make_key(uint8_t sc, bool is_e0) {
    if (is_e0) {
        if (s_ctrl && s_alt && sc == 0x53) return KEY_CTRL_ALT_DEL;
        uint16_t nav = decode_nav_sc(sc);
        if (nav != KEY_NONE) return nav;
        if (sc == 0x1C) return KEY_ENTER;
        if (sc == 0x35) return '/';
        return KEY_NONE;
    }
    if (s_ctrl && s_alt && sc == 0x53) return KEY_CTRL_ALT_DEL;
    if (sc == 0x3B) return KEY_F1;
    if (sc == 0x3C) return KEY_F2;
    if (sc == 0x3D) return KEY_F3;
    if (sc == 0x3E) return KEY_F4;
    if (sc == 0x3F) return KEY_F5;
    if (sc == 0x40) return KEY_F6;

    uint16_t nav = decode_nav_sc(sc);
    if (nav != KEY_NONE) return nav;

    if (sc < 128) {
        char ch = s_shift ? s_map_shift[sc] : s_map_norm[sc];
        if (s_ctrl) {
            char up = k_toupper(ch);
            if (up >= 'A' && up <= 'Z') return (uint16_t)(up - 'A' + 1);
        }
        if (s_caps && ch >= 'a' && ch <= 'z') ch -= 32;
        else if (s_caps && ch >= 'A' && ch <= 'Z') ch += 32;
        return (uint16_t)(uint8_t)ch;
    }
    return KEY_NONE;
}

static bool is_repeatable_nav_key(uint16_t k) {
    return (k == KEY_UP || k == KEY_DOWN || k == KEY_LEFT || k == KEY_RIGHT ||
            k == KEY_PGUP || k == KEY_PGDN || k == KEY_BS || k == KEY_DEL);
}

static void vc_purge_key(VConsole *vc, uint16_t target) {
    if (!vc || target == KEY_NONE || vc->key_head == vc->key_tail) return;
    uint16_t kept[VC_KEY_RING_SIZE];
    uint8_t cnt = 0;
    while (vc->key_head != vc->key_tail) {
        uint16_t k = vc->key_ring[vc->key_tail];
        vc->key_tail = (uint8_t)((vc->key_tail + 1U) & (VC_KEY_RING_SIZE - 1U));
        if (k != target && cnt < VC_KEY_RING_SIZE - 1U) {
            kept[cnt++] = k;
        }
    }
    vc->key_head = 0;
    vc->key_tail = 0;
    for (uint8_t i = 0; i < cnt; i++) {
        vc->key_ring[vc->key_head] = kept[i];
        vc->key_head = (uint8_t)((vc->key_head + 1U) & (VC_KEY_RING_SIZE - 1U));
    }
}

static uint16_t decode_scancode(uint8_t sc, uint16_t *out_released_key) {
    if (out_released_key) *out_released_key = KEY_NONE;
    if (sc == 0xE0) {
        s_e0 = true;
        return KEY_NONE;
    }
    bool is_e0 = s_e0;
    s_e0 = false;

    bool is_break = (sc & 0x80U) != 0U;
    uint8_t base  = (uint8_t)(sc & 0x7FU);
    uint8_t kid   = (uint8_t)(is_e0 ? (base + 128U) : base);

    if (is_e0) {
        if (sc == 0x1D) { s_ctrl = true;  s_key_down[kid] = 1; return KEY_NONE; }
        if (sc == 0x9D) { s_ctrl = false; s_key_down[kid] = 0; s_suppress[kid] = 0; return KEY_NONE; }
        if (sc == 0x38) { s_alt  = true;  s_key_down[kid] = 1; return KEY_NONE; }
        if (sc == 0xB8) { s_alt  = false; s_key_down[kid] = 0; s_suppress[kid] = 0; return KEY_NONE; }
    } else {
        if (sc == 0x2A || sc == 0x36) { s_shift = true;  s_key_down[kid] = 1; return KEY_NONE; }
        if (sc == 0xAA || sc == 0xB6) { s_shift = false; s_key_down[kid] = 0; s_suppress[kid] = 0; return KEY_NONE; }
        if (sc == 0x1D)               { s_ctrl  = true;  s_key_down[kid] = 1; return KEY_NONE; }
        if (sc == 0x9D)               { s_ctrl  = false; s_key_down[kid] = 0; s_suppress[kid] = 0; return KEY_NONE; }
        if (sc == 0x38)               { s_alt   = true;  s_key_down[kid] = 1; return KEY_NONE; }
        if (sc == 0xB8)               { s_alt   = false; s_key_down[kid] = 0; s_suppress[kid] = 0; return KEY_NONE; }
        if (sc == 0x3A)               { s_caps = !s_caps; return KEY_NONE; }
    }

    if (is_break) {
        s_key_down[kid] = 0;
        s_suppress[kid] = 0;
        if (out_released_key) *out_released_key = decode_make_key(base, is_e0);
        return KEY_NONE;
    }

    s_key_down[kid] = 1;
    if (s_suppress[kid]) return KEY_NONE;

    /* Alt + F1..F4 (and Alt + 1..4 alias) -> Instant Virtual Monitor (VT1..VT4) switch */
    if (!is_e0 && s_alt && sc >= 0x3B && sc <= 0x3E) {
        vga_switch_vt((uint8_t)(sc - 0x3B));
        return KEY_NONE;
    }
    if (!is_e0 && s_alt && sc >= 0x02 && sc <= 0x05) {
        vga_switch_vt((uint8_t)(sc - 0x02));
        return KEY_NONE;
    }

    return decode_make_key(base, is_e0);
}

static void vc_push_key(VConsole *vc, uint16_t k) {
    /* Cap queued copies of repeatable nav keys to 2 so lifting finger stops immediately */
    if (is_repeatable_nav_key(k)) {
        uint8_t same = 0;
        uint8_t idx = vc->key_tail;
        while (idx != vc->key_head) {
            if (vc->key_ring[idx] == k) same++;
            idx = (uint8_t)((idx + 1U) & (VC_KEY_RING_SIZE - 1U));
        }
        if (same >= 2U) return;
    }
    uint8_t next = (uint8_t)((vc->key_head + 1U) & (VC_KEY_RING_SIZE - 1U));
    if (next == vc->key_tail) return; /* Ring full */
    vc->key_ring[vc->key_head] = k;
    vc->key_head = next;
    sched_wake_vt(vga_active_vt());
}

static bool vc_pop_key(VConsole *vc, uint16_t *out) {
    if (vc->key_head == vc->key_tail) return false;
    *out = vc->key_ring[vc->key_tail];
    vc->key_tail = (uint8_t)((vc->key_tail + 1U) & (VC_KEY_RING_SIZE - 1U));
    return true;
}

void kbd_poll_once(void) {
    sched_lock();
    for (int limit = 0; limit < 32; limit++) {
        uint8_t st = inb(0x64);
        if (!(st & 0x01)) break;
        if (st & 0x20) {
            uint8_t mb = inb(0x60);
            if (mouse_is_present()) mouse_feed_byte(mb);
            continue;
        }
        uint8_t sc = inb(0x60);
        uint16_t rel_k = KEY_NONE;
        uint16_t k = decode_scancode(sc, &rel_k);
        VConsole *vc = vga_get_vc(vga_active_vt());
        if (rel_k != KEY_NONE) {
            vc_purge_key(vc, rel_k);
        }
        if (k != KEY_NONE) {
            vc_push_key(vc, k);
        }
    }
    sched_unlock();
}

uint16_t kbd_getkey(void) {
    if (!sched_is_active()) {
        for (;;) {
            uint8_t st = inb(0x64);
            if (st & 0x01) {
                uint8_t sc = inb(0x60);
                if (st & 0x20) {
                    if (mouse_is_present()) mouse_feed_byte(sc);
                    continue;
                }
                uint16_t k = decode_scancode(sc, NULL);
                if (k != KEY_NONE) return k;
            }
        }
    }

    uint8_t my_vt = sched_current_vt();
    VConsole *vc = vga_get_vc(my_vt);
    for (;;) {
        kbd_poll_once();
        uint16_t k = KEY_NONE;
        sched_lock();
        bool got = vc_pop_key(vc, &k);
        sched_unlock();
        if (got) { sched_heartbeat(); return k; }
        sched_sleep_ticks(2U);
    }
}

bool kbd_try_getkey(uint16_t *out_key) {
    if (!out_key) return false;
    if (!sched_is_active()) {
        for (int limit = 0; limit < 16; limit++) {
            uint8_t st = inb(0x64);
            if (!(st & 0x01)) return false;
            uint8_t sc = inb(0x60);
            if (st & 0x20) {
                if (mouse_is_present()) mouse_feed_byte(sc);
                continue;
            }
            uint16_t k = decode_scancode(sc, NULL);
            if (k != KEY_NONE) {
                *out_key = k;
                return true;
            }
        }
        return false;
    }
    kbd_poll_once();
    VConsole *vc = vga_get_vc(sched_current_vt());
    uint16_t k = KEY_NONE;
    sched_lock();
    bool got = vc_pop_key(vc, &k);
    sched_unlock();
    if (!got) return false;
    sched_heartbeat();
    *out_key = k;
    return true;
}

bool kbd_check_esc(void) {
    if (!sched_is_active()) {
        for (;;) {
            uint8_t st = inb(0x64);
            if (!(st & 0x01)) return false;
            uint8_t sc = inb(0x60);
            if (st & 0x20) {
                if (mouse_is_present()) mouse_feed_byte(sc);
                continue;
            }
            uint16_t k = decode_scancode(sc, NULL);
            if (k == KEY_ESC) return true;
        }
    }

    kbd_poll_once();
    uint8_t my_vt = sched_current_vt();
    VConsole *vc = vga_get_vc(my_vt);
    bool hit = false;
    sched_lock();
    while (vc->key_head != vc->key_tail) {
        uint16_t k = vc->key_ring[vc->key_tail];
        vc->key_tail = (uint8_t)((vc->key_tail + 1U) & (VC_KEY_RING_SIZE - 1U));
        if (k == KEY_ESC) {
            hit = true;
            break;
        }
    }
    sched_unlock();
    return hit;
}

void kbd_flush(void) {
    sched_lock();
    /* Drain 8042 keyboard bytes while preserving AUX mouse packet sync */
    for (int i = 0; i < 512; i++) {
        uint8_t st = inb(0x64);
        if (!(st & 0x01)) break;
        uint8_t sc = inb(0x60);
        if (st & 0x20) {
            if (mouse_is_present()) mouse_feed_byte(sc);
        } else {
            (void)decode_scancode(sc, NULL);
        }
    }
    s_e0 = false;

    /* Suppress all currently held non-modifier keys until they are released (Break code) */
    for (uint32_t i = 0; i < 256U; i++) {
        if (s_key_down[i]) s_suppress[i] = 1;
    }

    if (sched_is_active()) {
        VConsole *vc = vga_get_vc(sched_current_vt());
        vc->key_head = 0;
        vc->key_tail = 0;
    }
    sched_unlock();
}
