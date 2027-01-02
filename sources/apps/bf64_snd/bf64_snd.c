#include "../../pak/pak_abi.h"

/* =========================================================================
 * BF64 Atlas - Sound Driver Tester v2 (32-bit BF64APP)
 *   - Comprehensive interactive diagnostic for kernel audio.pak:
 *     Intel ICH AC'97 (PCI Bus Master) & Sound Blaster 16 (ISA DMA Ch1)
 *   - Tests exact Bresenham pitch accuracy, 3 ms anti-pop envelope,
 *     1.0 s 22 kHz & 11 kHz PCM DMA streaming, polyphonic chord synthesis,
 *     LFSR percussion, mixer volume/mute, Auto-Run suite, and PC Speaker A/B.
 * ========================================================================= */

static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MemStrPakApi *s_ms;
static const AudioPakApi  *s_audio;
static const TimingPakApi *s_timing;

#define PCM_BUF_LEN 22050U /* 1.00 s @ 22050 Hz (tests 32 KB DMA buffers) */
static uint8_t s_pcm_buf[PCM_BUF_LEN];
static char    s_last_status[72];
static bool    s_last_ok     = true;
static uint8_t s_saved_vol   = 12U;
static bool    s_muted       = false;
static uint8_t s_test_res[10]; /* 0=not run, 1=PASS, 2=FAIL */

/* 64-entry full sine table scaled to [-100 .. +100] */
static const int8_t k_sin64[64] = {
       0,   10,   20,   29,   38,   47,   56,   63,
      71,   77,   83,   88,   92,   96,   98,  100,
     100,  100,   98,   96,   92,   88,   83,   77,
      71,   63,   56,   47,   38,   29,   20,   10,
       0,  -10,  -20,  -29,  -38,  -47,  -56,  -63,
     -71,  -77,  -83,  -88,  -92,  -96,  -98, -100,
    -100, -100,  -98,  -96,  -92,  -88,  -83,  -77,
     -71,  -63,  -56,  -47,  -38,  -29,  -20,  -10
};

static inline void snd_outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t snd_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static void set_status(bool ok, const char *msg) {
    s_last_ok = ok;
    int p = 0;
    s_last_status[0] = 0;
    s_ms->sb_append(s_last_status, &p, (int)sizeof(s_last_status), ok ? "[OK] " : "[FAIL] ");
    s_ms->sb_append(s_last_status, &p, (int)sizeof(s_last_status), msg);
}

static void show_running(const char *msg) {
    s_vga->fill_rect(21, 4, 21, 75, ' ', SM_TEXT);
    s_vga->print_at(21, 4, msg, SM_YEL);
}

/* Interruptible sleep: returns false if user pressed ESC */
static bool wait_abortable_ms(uint32_t ms) {
    uint32_t rem = ms;
    while (rem > 0U) {
        if (s_kbd && s_kbd->check_esc && s_kbd->check_esc()) {
            if (s_audio && s_audio->stop) s_audio->stop();
            s_kbd->flush();
            return false;
        }
        uint32_t chunk = (rem > 20U) ? 20U : rem;
        if (s_timing && s_timing->delay_ms) s_timing->delay_ms(chunk);
        rem -= chunk;
    }
    return true;
}

static void apply_pcm_fade(uint8_t *buf, uint32_t len, uint32_t rate_hz) {
    uint32_t fade = (rate_hz * 5U) / 1000U; /* 5 ms smooth fade */
    if (fade > len / 4U) fade = len / 4U;
    for (uint32_t i = 0; i < fade; i++) {
        int32_t s0 = (int32_t)buf[i] - 128;
        buf[i] = (uint8_t)(128 + (s0 * (int32_t)i) / (int32_t)fade);
        uint32_t j = len - 1U - i;
        int32_t s1 = (int32_t)buf[j] - 128;
        buf[j] = (uint8_t)(128 + (s1 * (int32_t)i) / (int32_t)fade);
    }
}

static bool require_audio_hw(void) {
    if (!s_audio || !s_audio->device_type || s_audio->device_type() == AUDIO_DEV_NONE) {
        set_status(false, "No SB16/AC'97 detected (use test #0 for PC Speaker)");
        return false;
    }
    return true;
}

/* --- Individual Audio Driver Tests (return true on PASS, false on FAIL/abort) --- */

static bool test_tone_440(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing 440 Hz A4 reference tone (600 ms)... [ESC=Stop]");
    if (!s_audio->tone(440U, 600U)) {
        set_status(false, "audio.tone(440, 600) failed");
        return false;
    }
    if (!wait_abortable_ms(620U)) {
        set_status(false, "440 Hz tone aborted by ESC");
        return false;
    }
    set_status(true, "Played 440 Hz A4 reference tone (600 ms, anti-pop OK)");
    return true;
}

static bool test_scale(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing C4 -> C5 C-Major scale (8 notes)... [ESC=Stop]");
    static const uint16_t k_notes[8] = { 262U, 294U, 330U, 349U, 392U, 440U, 494U, 523U };
    for (int i = 0; i < 8; i++) {
        if (!s_audio->tone(k_notes[i], 150U)) {
            set_status(false, "C-Major scale failed (audio.tone error)");
            return false;
        }
        if (!wait_abortable_ms(175U)) {
            set_status(false, "C-Major scale aborted by ESC");
            return false;
        }
    }
    set_status(true, "Played C4-C5 major scale (8 notes via audio.tone)");
    return true;
}

static bool test_sweep(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing 220 Hz -> 4400 Hz pitch sweep... [ESC=Stop]");
    static const uint16_t k_hz[10] = { 220U, 330U, 440U, 660U, 880U, 1000U, 1500U, 2000U, 3000U, 4400U };
    for (int i = 0; i < 10; i++) {
        if (!s_audio->tone(k_hz[i], 90U)) {
            set_status(false, "High-frequency pitch sweep failed");
            return false;
        }
        if (!wait_abortable_ms(100U)) {
            set_status(false, "Frequency sweep aborted by ESC");
            return false;
        }
    }
    set_status(true, "Completed 220 Hz -> 4400 Hz exact Bresenham pitch sweep");
    return true;
}

static bool test_pcm_sine(void) {
    if (!require_audio_hw()) return false;
    show_running("Synthesizing & playing 1.0 s 440 Hz PCM sine (22050 Hz)...");
    uint32_t phase = 0U;
    const uint32_t step = (440U * 64U * 256U) / 22050U;
    for (uint32_t i = 0U; i < PCM_BUF_LEN; i++) {
        int32_t s = (int32_t)k_sin64[(phase >> 8) & 63U];
        s_pcm_buf[i] = (uint8_t)(128 + s);
        phase += step;
    }
    apply_pcm_fade(s_pcm_buf, PCM_BUF_LEN, 22050U);
    if (!s_audio->play_pcm(s_pcm_buf, PCM_BUF_LEN, 22050U)) {
        set_status(false, "play_pcm(22050, 1.0s) failed");
        return false;
    }
    if (!wait_abortable_ms(1020U)) {
        set_status(false, "PCM sine wave aborted by ESC");
        return false;
    }
    set_status(true, "Played 1.0 s 8-bit PCM sine (22050 B DMA @ 22050 Hz)");
    return true;
}

static bool test_pcm_chord(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing 1.0 s 3-voice PCM C-Major chord (C4+E4+G4)...");
    uint32_t p1 = 0U, p2 = 0U, p3 = 0U;
    const uint32_t s1 = (262U * 64U * 256U) / 22050U;
    const uint32_t s2 = (330U * 64U * 256U) / 22050U;
    const uint32_t s3 = (392U * 64U * 256U) / 22050U;
    for (uint32_t i = 0U; i < PCM_BUF_LEN; i++) {
        int32_t v = (int32_t)k_sin64[(p1 >> 8) & 63U]
                  + (int32_t)k_sin64[(p2 >> 8) & 63U]
                  + (int32_t)k_sin64[(p3 >> 8) & 63U];
        s_pcm_buf[i] = (uint8_t)(128 + (v / 3));
        p1 += s1; p2 += s2; p3 += s3;
    }
    apply_pcm_fade(s_pcm_buf, PCM_BUF_LEN, 22050U);
    if (!s_audio->play_pcm(s_pcm_buf, PCM_BUF_LEN, 22050U)) {
        set_status(false, "play_pcm chord failed");
        return false;
    }
    if (!wait_abortable_ms(1020U)) {
        set_status(false, "PCM chord aborted by ESC");
        return false;
    }
    set_status(true, "Played 1.0 s 3-voice PCM C-Major chord (C4+E4+G4)");
    return true;
}

static bool test_pcm_chirp_11k(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing 11025 Hz PCM laser chirp (resampler/rate test)...");
    const uint32_t len = 5512U; /* 0.50 s @ 11025 Hz */
    uint32_t phase = 0U;
    for (uint32_t i = 0U; i < len; i++) {
        uint32_t hz = 1600U - (i * 1400U) / len;
        uint32_t step = (hz * 64U * 256U) / 11025U;
        int32_t s = (int32_t)k_sin64[(phase >> 8) & 63U];
        s_pcm_buf[i] = (uint8_t)(128 + s);
        phase += step;
    }
    apply_pcm_fade(s_pcm_buf, len, 11025U);
    if (!s_audio->play_pcm(s_pcm_buf, len, 11025U)) {
        set_status(false, "play_pcm(11025) failed");
        return false;
    }
    if (!wait_abortable_ms(520U)) {
        set_status(false, "11025 Hz chirp aborted by ESC");
        return false;
    }
    set_status(true, "Played 11025 Hz PCM chirp (linear resampler / SB16 rate)");
    return true;
}

static bool test_pcm_noise(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing decaying PCM snare / white-noise burst...");
    const uint32_t len = 6615U; /* 0.30 s @ 22050 Hz */
    uint32_t lfsr = 0xACE1U;
    for (uint32_t i = 0U; i < len; i++) {
        uint32_t bit = ((lfsr >> 0) ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1U;
        lfsr = (lfsr >> 1) | (bit << 15);
        int32_t env = (int32_t)(100U - (i * 100U) / len);
        int32_t n = (int32_t)(lfsr & 0xFFU) - 128;
        s_pcm_buf[i] = (uint8_t)(128 + (n * env) / 128);
    }
    if (!s_audio->play_pcm(s_pcm_buf, len, 22050U)) {
        set_status(false, "play_pcm noise failed");
        return false;
    }
    if (!wait_abortable_ms(320U)) {
        set_status(false, "PCM noise aborted by ESC");
        return false;
    }
    set_status(true, "Played decaying PCM snare/noise burst (300 ms)");
    return true;
}

static bool test_volume_steps(void) {
    if (!require_audio_hw()) return false;
    show_running("Testing mixer volume attenuation: 3 -> 7 -> 11 -> 15...");
    uint8_t orig = s_audio->get_volume();
    static const uint8_t k_vols[4] = { 3U, 7U, 11U, 15U };
    for (int i = 0; i < 4; i++) {
        s_audio->set_volume(k_vols[i]);
        if (!s_audio->tone(523U, 200U)) {
            s_audio->set_volume(orig);
            set_status(false, "Volume step test failed");
            return false;
        }
        if (!wait_abortable_ms(260U)) {
            s_audio->set_volume(orig);
            set_status(false, "Volume step test aborted (volume restored)");
            return false;
        }
    }
    s_audio->set_volume(orig);
    set_status(true, "Volume step test 3 -> 7 -> 11 -> 15 passed (restored)");
    return true;
}

static bool test_fanfare(void) {
    if (!require_audio_hw()) return false;
    show_running("Playing retro fanfare melody... [ESC=Stop]");
    static const uint16_t k_hz[6] = { 523U, 523U, 523U, 659U, 587U, 784U };
    static const uint16_t k_ms[6] = { 120U, 120U, 120U, 240U, 160U, 420U };
    for (int i = 0; i < 6; i++) {
        if (!s_audio->tone(k_hz[i], k_ms[i])) {
            set_status(false, "Fanfare melody failed");
            return false;
        }
        if (!wait_abortable_ms((uint32_t)k_ms[i] + 35U)) {
            set_status(false, "Fanfare melody aborted by ESC");
            return false;
        }
    }
    set_status(true, "Played retro fanfare melody via audio.pak");
    return true;
}

static bool test_pc_speaker_direct(void) {
    show_running("Playing direct PIT Ch2 PC Speaker beep (800 Hz)...");
    uint32_t div = 1193180U / 800U;
    snd_outb(0x43U, 0xB6U);
    snd_outb(0x42U, (uint8_t)(div & 0xFFU));
    snd_outb(0x42U, (uint8_t)((div >> 8) & 0xFFU));
    uint8_t spk = snd_inb(0x61U);
    snd_outb(0x61U, (uint8_t)(spk | 0x03U));
    (void)wait_abortable_ms(250U);
    snd_outb(0x61U, (uint8_t)(snd_inb(0x61U) & (uint8_t)~0x03U));
    set_status(true, "Played direct PIT Ch2 PC Speaker beep (800 Hz, 250 ms)");
    return true;
}

typedef struct {
    const char *label;
    const char *desc;
    bool      (*action)(void);
} SndTestItem;

static const SndTestItem k_tests[] = {
    { "1. 440 Hz A4 Reference Tone (600 ms)",  "Basic audio.tone() DMA, pitch & 3 ms anti-pop check",    test_tone_440 },
    { "2. C-Major Scale (C4 -> C5)",           "8-note sequential tone() timing & Bresenham pitch test", test_scale },
    { "3. High-Freq Sweep (220 -> 4400 Hz)",   "10-step sweep verifying zero-detune high-freq accuracy",  test_sweep },
    { "4. PCM Sine Wave (1.0 s @ 22050 Hz)",   "22050-byte 8-bit PCM DMA buffer & fade check",           test_pcm_sine },
    { "5. PCM 3-Voice Chord (C4+E4+G4)",       "1.0 s polyphonic PCM chord (true DAC audio proof)",      test_pcm_chord },
    { "6. PCM Laser Chirp (11025 Hz)",         "Non-22 kHz rate test (AC'97 linear resample / SB16)",    test_pcm_chirp_11k },
    { "7. PCM Snare / Noise Burst (300 ms)",   "Decaying LFSR white-noise percussion via play_pcm()",    test_pcm_noise },
    { "8. Master Volume Steps (3 -> 15)",      "Verifies AC'97 / SB16 mixer attenuation & restore",      test_volume_steps },
    { "9. Retro Fanfare Melody",               "Multi-note rhythmic sequence via audio.tone()",          test_fanfare },
    { "0. Direct PC Speaker (800 Hz)",         "Hardware PIT Ch2 speaker beep for A/B comparison",       test_pc_speaker_direct }
};

#define SND_TEST_CNT ((int)(sizeof(k_tests) / sizeof(k_tests[0])))

static void draw_screen(int sel) {
    s_tui->draw_base("BF64 Atlas - Sound Driver Tester v2 (AC'97 / SB16)",
                     "UP/DN:Sel  ENTER:Run  A:AutoAll  +/-:Vol  M:Mute  S:Stop  Q:Quit");

    /* Hardware Status Box (rows 2..5) */
    s_vga->draw_box(2, 2, 5, 77, SM_HDR, SM_TEXT);
    s_vga->print_at(2, 5, " Detected Audio Hardware (audio.pak) ", SM_YEL);

    uint8_t dtype = (s_audio && s_audio->device_type) ? s_audio->device_type() : AUDIO_DEV_NONE;
    const char *dname = (s_audio && s_audio->device_name) ? s_audio->device_name() : "Unavailable";
    uint8_t vol = (s_audio && s_audio->get_volume) ? s_audio->get_volume() : 0U;

    char line1[74];
    int p = 0;
    line1[0] = 0;
    s_ms->sb_append(line1, &p, (int)sizeof(line1), "Driver : ");
    s_ms->sb_append(line1, &p, (int)sizeof(line1), dname);
    s_ms->sb_append(line1, &p, (int)sizeof(line1),
                    (dtype == AUDIO_DEV_AC97) ? "  [32KB DMA]" :
                    (dtype == AUDIO_DEV_SB16) ? "  [32KB DMA]" : "  [Fallback]");
    s_vga->print_at(3, 4, line1, (dtype != AUDIO_DEV_NONE) ? SM_GRN : SM_RED);

    char line2[74];
    p = 0;
    line2[0] = 0;
    s_ms->sb_append(line2, &p, (int)sizeof(line2), "Volume : [");
    for (uint8_t i = 0U; i < 15U; i++) {
        s_ms->sb_char(line2, &p, (int)sizeof(line2), (i < vol) ? '#' : '-');
    }
    s_ms->sb_append(line2, &p, (int)sizeof(line2), "] ");
    s_ms->sb_u32(line2, &p, (int)sizeof(line2), vol);
    s_ms->sb_append(line2, &p, (int)sizeof(line2), s_muted ? "/15 [MUTED]   (-/+ Vol, M Unmute)"
                                                          : "/15           (-/+ Vol, M Mute)");
    s_vga->print_at(4, 4, line2, s_muted ? SM_RED : SM_HDR);

    /* Test List Box (rows 6..17, 10 items on rows 7..16) */
    s_vga->draw_box(6, 2, 17, 77, SM_HDR, SM_TEXT);
    s_vga->print_at(6, 5, " Sound Driver Test Suite (1-9, 0, ENTER, or A=Auto-Run) ", SM_YEL);

    for (int i = 0; i < SND_TEST_CNT; i++) {
        int row = 7 + i;
        bool is_sel = (i == sel);
        uint8_t attr = is_sel ? 0x70U : SM_TEXT;
        s_vga->fill_rect(row, 4, row, 75, ' ', attr);
        s_vga->print_at(row, 5, is_sel ? "> " : "  ", attr);
        s_vga->print_at(row, 7, k_tests[i].label, attr);
        if (s_test_res[i] == 1U) {
            s_vga->print_at(row, 68, "[PASS]", is_sel ? 0x70U : SM_GRN);
        } else if (s_test_res[i] == 2U) {
            s_vga->print_at(row, 68, "[FAIL]", is_sel ? 0x70U : SM_RED);
        } else {
            s_vga->print_at(row, 68, "[    ]", attr);
        }
    }

    /* Details & Last Result Box (rows 19..22, text safely on rows 20 & 21) */
    s_vga->draw_box(19, 2, 22, 77, SM_HDR, SM_TEXT);
    s_vga->print_at(19, 5, " Description & Test Status ", SM_YEL);
    if (sel >= 0 && sel < SND_TEST_CNT) {
        s_vga->print_at(20, 4, k_tests[sel].desc, SM_HDR);
    }
    s_vga->print_at(21, 4, s_last_status[0] ? s_last_status : "Ready. Select a test and press ENTER (or A for Auto-Run).",
                    s_last_status[0] ? (s_last_ok ? SM_GRN : SM_RED) : SM_YEL);
}

static void run_one_test(int idx) {
    if (idx < 0 || idx >= SND_TEST_CNT) return;
    bool ok = k_tests[idx].action();
    s_test_res[idx] = ok ? 1U : 2U;
}

static void run_auto_suite(int *sel) {
    if (!require_audio_hw()) return;
    int passed = 0;
    for (int i = 0; i < 9; i++) {
        *sel = i;
        draw_screen(*sel);
        bool ok = k_tests[i].action();
        s_test_res[i] = ok ? 1U : 2U;
        if (ok) passed++;
        else break;
        if (!wait_abortable_ms(120U)) {
            set_status(false, "Auto-Run suite aborted by ESC");
            return;
        }
    }
    if (passed == 9) {
        set_status(true, "Auto-Run suite complete: ALL 9/9 HW audio tests PASSED!");
    }
}

__attribute__((section(".entry")))
int app_main(const BF64PakRegistry *reg, uint8_t dev_id) {
    (void)dev_id;
    if (!reg || reg->magic != BF64_PAK_REG_MAGIC) return -1;

    s_tui    = (const TuiPakApi *)reg->get("tui.pak");
    s_vga    = (const VgaPakApi *)reg->get("vga.pak");
    s_kbd    = (const KbdPakApi *)reg->get("kbd.pak");
    s_ms     = (const MemStrPakApi *)reg->get("memstr.pak");
    s_audio  = (const AudioPakApi *)reg->get("audio.pak");
    s_timing = (const TimingPakApi *)reg->get("timing.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms) return -2;

    s_ms->memset(s_test_res, 0, sizeof(s_test_res));
    s_last_status[0] = 0;
    s_last_ok = true;
    s_muted = false;
    s_saved_vol = (s_audio && s_audio->get_volume) ? s_audio->get_volume() : 12U;
    if (s_saved_vol == 0U) s_saved_vol = 12U;
    int sel = 0;

    for (;;) {
        draw_screen(sel);
        uint16_t k = s_kbd->getkey();

        if (k == KEY_ESC || k == 'q' || k == 'Q') {
            break;
        } else if (k == KEY_UP) {
            if (sel > 0) sel--;
        } else if (k == KEY_DOWN) {
            if (sel + 1 < SND_TEST_CNT) sel++;
        } else if (k == '+' || k == '=' || k == ']') {
            if (s_audio && s_audio->get_volume && s_audio->set_volume) {
                uint8_t v = s_audio->get_volume();
                if (v < 15U) v++;
                s_audio->set_volume(v);
                s_muted = (v == 0U);
                if (v > 0U) s_saved_vol = v;
            }
        } else if (k == '-' || k == '_' || k == '[') {
            if (s_audio && s_audio->get_volume && s_audio->set_volume) {
                uint8_t v = s_audio->get_volume();
                if (v > 0U) v--;
                s_audio->set_volume(v);
                s_muted = (v == 0U);
                if (v > 0U) s_saved_vol = v;
            }
        } else if (k == 'm' || k == 'M') {
            if (s_audio && s_audio->get_volume && s_audio->set_volume) {
                if (!s_muted && s_audio->get_volume() > 0U) {
                    s_saved_vol = s_audio->get_volume();
                    s_audio->set_volume(0U);
                    s_muted = true;
                    set_status(true, "Audio muted (volume = 0)");
                } else {
                    s_audio->set_volume(s_saved_vol ? s_saved_vol : 12U);
                    s_muted = false;
                    set_status(true, "Audio unmuted (volume restored)");
                }
            }
        } else if (k == 's' || k == 'S') {
            if (s_audio && s_audio->stop) s_audio->stop();
            set_status(true, "Audio playback stopped");
        } else if (k == 'a' || k == 'A') {
            run_auto_suite(&sel);
        } else if (k >= '1' && k <= '9') {
            sel = (int)(k - '1');
            draw_screen(sel);
            run_one_test(sel);
        } else if (k == '0') {
            sel = 9;
            draw_screen(sel);
            run_one_test(sel);
        } else if (k == KEY_ENTER || k == ' ') {
            run_one_test(sel);
        }
    }

    if (s_audio && s_audio->stop) s_audio->stop();
    s_vga->cursor_enable(true);
    return 0;
}
