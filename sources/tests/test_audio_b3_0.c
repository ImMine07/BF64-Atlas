#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#define BF64_HOST_TEST 1
#include "bf64.h"

/* Minimal kernel stubs required by audio.c in host test mode */
volatile uint32_t g_ticks = 100U;

void *k_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
void *k_memset(void *dst, int val, size_t n) { return memset(dst, val, n); }
void  pak_sb_char(char *dst, int *pos, int max_len, char ch) {
    if (*pos < max_len - 1) { dst[(*pos)++] = ch; dst[*pos] = 0; }
}
void  pak_sb_append(char *dst, int *pos, int max_len, const char *src) {
    while (*src && *pos < max_len - 1) dst[(*pos)++] = *src++;
    dst[*pos] = 0;
}
void  pak_sb_u32(char *dst, int *pos, int max_len, uint32_t v) {
    char t[16]; sprintf(t, "%u", v); pak_sb_append(dst, pos, max_len, t);
}

#include "audio.c"

int main(void) {
    /* 1. Default uninitialized / no-hardware state */
    audio_init();
    assert(audio_device_type() == AUDIO_DEV_NONE);
    assert(strcmp(audio_device_name(), "None (PC Speaker)") == 0);
    assert(!audio_tone(440U, 100U));
    assert(!audio_is_playing());

    /* 2. Volume clamping 0..15 */
    audio_set_volume(99U);
    assert(audio_get_volume() == 15U);
    audio_set_volume(0U);
    assert(audio_get_volume() == 0U);
    audio_set_volume(12U);
    assert(audio_get_volume() == 12U);

    /* 3. AC'97 VRA mode: exact Bresenham pitch accuracy & anti-pop envelope */
    audio_host_configure(AUDIO_DEV_AC97, 22050U, true, 0U, 0U, 0U);
    assert(audio_device_type() == AUDIO_DEV_AC97);
    assert(strstr(audio_device_name(), "AC97") != NULL);
    assert(strstr(audio_device_name(), "VRA") != NULL);

    /* 2000 Hz tone for 100 ms @ 22050 Hz -> 2205 frames, ~200 full cycles (400 half-cycles) */
    g_ticks = 100U;
    assert(audio_tone(2000U, 100U));
    assert(audio_is_playing());
    const int16_t *abuf = audio_host_ac97_buf();
    assert(abuf[0] == 0 && abuf[1] == 0); /* Anti-pop fade-in starts at 0 */
    assert(abuf[2204 * 2] == 0);          /* Anti-pop fade-out ends at 0 */
    int crossings = 0;
    for (int i = 100; i < 2100; i++) {
        if ((abuf[i * 2] > 0) != (abuf[(i - 1) * 2] > 0)) crossings++;
    }
    /* 2000 samples @ 22050 Hz = 0.090703 s -> 2000 Hz * 2 * 0.090703 = 362.8 crossings */
    assert(crossings >= 360 && crossings <= 366);

    /* Tick expiration & stop */
    g_ticks = 200U;
    assert(!audio_is_playing());
    assert(audio_tone(440U, 500U));
    assert(audio_is_playing());
    audio_stop();
    assert(!audio_is_playing());

    /* 4. AC'97 fixed-48 kHz linear-interpolation resampler (11025 Hz -> 48000 Hz) */
    audio_host_configure(AUDIO_DEV_AC97, 48000U, false, 0U, 0U, 0U);
    assert(strstr(audio_device_name(), "48kHz") != NULL);
    uint8_t ramp[128];
    for (int i = 0; i < 128; i++) ramp[i] = (uint8_t)(128 + (i / 2)); /* Smooth rising ramp */
    assert(audio_play_pcm(ramp, 128U, 11025U));
    /* First sample ~0, mid sample smoothly interpolated > 0, monotonic non-decreasing */
    assert(abuf[0] == 0);
    assert(abuf[200 * 2] > abuf[100 * 2]);
    assert(abuf[400 * 2] > abuf[200 * 2]);

    /* 5. SB16 ISA mode: device_name formatting, anti-pop fade, and pitch accuracy */
    audio_host_configure(AUDIO_DEV_SB16, 22050U, false, 0x220U, 4U, 5U);
    assert(audio_device_type() == AUDIO_DEV_SB16);
    assert(strcmp(audio_device_name(), "SB16 (ISA 0x220, DSP v4.5)") == 0);
    g_ticks = 500U;
    assert(audio_tone(1000U, 100U));
    const uint8_t *sbuf = audio_host_sb16_buf();
    assert(sbuf[0] == 128U);     /* Anti-pop starts at silence center 128 */
    assert(sbuf[2204] == 128U);  /* Anti-pop ends at silence center 128 */
    int sb_cross = 0;
    for (int i = 100; i < 2100; i++) {
        if ((sbuf[i] > 128U) != (sbuf[i - 1] > 128U)) sb_cross++;
    }
    /* 2000 samples @ 22050 Hz -> 1000 Hz * 2 * 0.090703 = 181.4 crossings */
    assert(sb_cross >= 179 && sb_cross <= 184);

    /* Reject invalid frequencies / 0 duration / > 5000 ms overflow guard */
    assert(!audio_tone(10U, 100U));
    assert(!audio_tone(440U, 0U));
    assert(audio_tone(440U, 100000U)); /* Clamped safely without overflow */

    printf("ALL AUDIO.PAK (AC'97 + SB16) UNIT TESTS PASSED!\n");
    return 0;
}
