#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - Audio Driver (Intel ICH AC'97 PCI + Sound Blaster 16 ISA)
 *   - Auto-detects Intel ICH AC'97 (PCI Bus 0..7, Class 0x04/0x01) first,
 *     then Sound Blaster 16 (ISA 0x220/0x240/0x260, DSP + ISA DMA Ch1)
 *   - Identity-mapped 32-bit flat PM32 DMA buffers (0 leaks, no paging):
 *       AC'97: 32,768 stereo 16-bit frames (~1.48 s @ 22050 Hz)
 *       SB16 : 32,768 8-bit mono samples (~1.48 s @ 22050 Hz, 64 KB safe)
 *   - Exact Bresenham phase accumulator for zero-detune tone synthesis
 *   - Anti-pop linear fade-in/out envelope on both AC'97 and SB16
 *   - Linear-interpolation PCM resampling when AC'97 codec runs fixed 48 kHz
 *   - Exported via kernel static pack "audio.pak" (AudioPakApi)
 * ========================================================================= */

#define AC97_RATE_HZ        22050U
#define AC97_MAX_FRAMES     32768U  /* 32768 stereo 16-bit frames = 128 KB (~1.48s @ 22050 Hz) */
#define SB16_DMA_MAX        32768U  /* 32 KB 8-bit mono DMA slice (never crosses 64 KB boundary) */

typedef struct __attribute__((packed)) {
    uint32_t addr;
    uint16_t samples; /* Number of 16-bit samples (frames * 2 for stereo) */
    uint16_t flags;   /* bit 15=IOC, bit 14=BUP */
} Ac97BdlEntry;

static uint8_t  s_audio_dev   = AUDIO_DEV_NONE;
static uint8_t  s_audio_vol   = 12U; /* 0..15 */
static uint32_t s_play_end_tk = 0U;
static char     s_dev_name[48];

/* AC'97 hardware state */
#ifndef BF64_HOST_TEST
static uint16_t s_ac97_nam    = 0U; /* Mixer I/O base (BAR0) */
static uint16_t s_ac97_nabm   = 0U; /* Bus Master I/O base (BAR1) */
static Ac97BdlEntry s_ac97_bdl[32] __attribute__((aligned(16)));
#endif
static uint16_t s_ac97_rate   = AC97_RATE_HZ;
static bool     s_ac97_vra    = false;
static int16_t      s_ac97_pcm[AC97_MAX_FRAMES * 2U] __attribute__((aligned(16)));

/* SB16 hardware state */
static uint16_t s_sb16_base   = 0U;
static uint8_t  s_sb16_ver_hi = 0U;
static uint8_t  s_sb16_ver_lo = 0U;
/* 64 KB raw buffer -> pick a 32 KB sub-slice guaranteed not to cross a 64 KB boundary */
static uint8_t  s_sb16_raw[SB16_DMA_MAX * 2U] __attribute__((aligned(16)));

static void audio_format_dev_name(void) {
    int p = 0;
    s_dev_name[0] = 0;
    if (s_audio_dev == AUDIO_DEV_AC97) {
        pak_sb_append(s_dev_name, &p, (int)sizeof(s_dev_name),
                      s_ac97_vra ? "AC97 (Intel ICH PCI, VRA)" : "AC97 (Intel ICH PCI, 48kHz)");
    } else if (s_audio_dev == AUDIO_DEV_SB16) {
        pak_sb_append(s_dev_name, &p, (int)sizeof(s_dev_name), "SB16 (ISA 0x");
        static const char k_hex[16] = "0123456789ABCDEF";
        pak_sb_char(s_dev_name, &p, (int)sizeof(s_dev_name), k_hex[(s_sb16_base >> 8) & 0x0FU]);
        pak_sb_char(s_dev_name, &p, (int)sizeof(s_dev_name), k_hex[(s_sb16_base >> 4) & 0x0FU]);
        pak_sb_char(s_dev_name, &p, (int)sizeof(s_dev_name), k_hex[s_sb16_base & 0x0FU]);
        pak_sb_append(s_dev_name, &p, (int)sizeof(s_dev_name), ", DSP v");
        pak_sb_u32(s_dev_name, &p, (int)sizeof(s_dev_name), s_sb16_ver_hi);
        pak_sb_char(s_dev_name, &p, (int)sizeof(s_dev_name), '.');
        pak_sb_u32(s_dev_name, &p, (int)sizeof(s_dev_name), s_sb16_ver_lo);
        pak_sb_char(s_dev_name, &p, (int)sizeof(s_dev_name), ')');
    } else {
        pak_sb_append(s_dev_name, &p, (int)sizeof(s_dev_name), "None (PC Speaker)");
    }
}

/* Linear-interpolation 8-bit unsigned mono -> 16-bit signed stereo resampler */
static uint32_t audio_resample_8u_to_16s_stereo(const uint8_t *pcm8, uint32_t in_len,
                                                uint32_t in_rate, uint32_t out_rate,
                                                int16_t *out_stereo, uint32_t max_frames) {
    if (!pcm8 || in_len == 0U || in_rate == 0U || out_rate == 0U || !out_stereo || max_frames == 0U) {
        return 0U;
    }
    if (in_len > 65536U) in_len = 65536U;
    uint32_t out_frames = (in_len * out_rate) / in_rate;
    if (out_frames == 0U) out_frames = 1U;
    if (out_frames > max_frames) out_frames = max_frames;

    if (in_rate == out_rate) {
        for (uint32_t i = 0; i < out_frames; i++) {
            uint32_t si = (i < in_len) ? i : (in_len - 1U);
            int16_t s16 = (int16_t)(((int32_t)pcm8[si] - 128) << 8);
            out_stereo[i * 2U]      = s16;
            out_stereo[i * 2U + 1U] = s16;
        }
        return out_frames;
    }

    /* Incremental Bresenham + fractional linear interpolation (zero 64-bit div) */
    uint32_t src_idx = 0U;
    uint32_t rem = 0U;
    for (uint32_t i = 0; i < out_frames; i++) {
        uint32_t i0 = (src_idx < in_len) ? src_idx : (in_len - 1U);
        uint32_t i1 = (i0 + 1U < in_len) ? (i0 + 1U) : i0;
        int32_t s0 = ((int32_t)pcm8[i0] - 128) << 8;
        int32_t s1 = ((int32_t)pcm8[i1] - 128) << 8;
        uint32_t frac = (rem << 8) / out_rate; /* 0..255 */
        int32_t val = s0 + (((s1 - s0) * (int32_t)frac) >> 8);
        if (val >  32767) val =  32767;
        if (val < -32768) val = -32768;
        out_stereo[i * 2U]      = (int16_t)val;
        out_stereo[i * 2U + 1U] = (int16_t)val;

        rem += in_rate;
        while (rem >= out_rate) {
            rem -= out_rate;
            src_idx++;
        }
    }
    return out_frames;
}

/* Exact Bresenham phase-accumulator square-wave generator with anti-pop envelope */
static void audio_synth_tone_16s_stereo(int16_t *out_stereo, uint32_t frames,
                                        uint32_t rate_hz, uint32_t freq_hz) {
    uint32_t fade = (rate_hz * 3U) / 1000U; /* 3 ms anti-pop ramp */
    if (fade > frames / 4U) fade = frames / 4U;
    uint32_t acc = 0U;
    uint32_t step = freq_hz * 2U;
    bool hi = true;
    for (uint32_t i = 0; i < frames; i++) {
        int32_t amp = 10000;
        if (fade > 0U && i < fade) {
            amp = (amp * (int32_t)i) / (int32_t)fade;
        } else if (fade > 0U && i >= frames - fade) {
            amp = (amp * (int32_t)(frames - 1U - i)) / (int32_t)fade;
        }
        int16_t s16 = hi ? (int16_t)amp : (int16_t)(-amp);
        out_stereo[i * 2U]      = s16;
        out_stereo[i * 2U + 1U] = s16;
        acc += step;
        while (acc >= rate_hz) {
            acc -= rate_hz;
            hi = !hi;
        }
    }
}

static void audio_synth_tone_8u_mono(uint8_t *out_mono, uint32_t frames,
                                     uint32_t rate_hz, uint32_t freq_hz) {
    uint32_t fade = (rate_hz * 3U) / 1000U; /* 3 ms anti-pop ramp */
    if (fade > frames / 4U) fade = frames / 4U;
    uint32_t acc = 0U;
    uint32_t step = freq_hz * 2U;
    bool hi = true;
    for (uint32_t i = 0; i < frames; i++) {
        int32_t amp = 56;
        if (fade > 0U && i < fade) {
            amp = (amp * (int32_t)i) / (int32_t)fade;
        } else if (fade > 0U && i >= frames - fade) {
            amp = (amp * (int32_t)(frames - 1U - i)) / (int32_t)fade;
        }
        out_mono[i] = (uint8_t)(hi ? (128 + amp) : (128 - amp));
        acc += step;
        while (acc >= rate_hz) {
            acc -= rate_hz;
            hi = !hi;
        }
    }
}

#ifndef BF64_HOST_TEST

/* --- Local 16-bit / 32-bit PCI & Audio Port I/O Helpers --- */

static inline void audio_outw(uint16_t port, uint16_t val) {
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint16_t audio_inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void audio_outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t audio_inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static uint32_t pci_cfg_rd32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg) {
    uint32_t addr = 0x80000000U
                  | ((uint32_t)bus << 16)
                  | ((uint32_t)(dev & 31U) << 11)
                  | ((uint32_t)(fn & 7U) << 8)
                  | ((uint32_t)(reg & 0xFCU));
    audio_outl(0xCF8U, addr);
    return audio_inl(0xCFCU);
}

static void pci_cfg_wr32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t val) {
    uint32_t addr = 0x80000000U
                  | ((uint32_t)bus << 16)
                  | ((uint32_t)(dev & 31U) << 11)
                  | ((uint32_t)(fn & 7U) << 8)
                  | ((uint32_t)(reg & 0xFCU));
    audio_outl(0xCF8U, addr);
    audio_outl(0xCFCU, val);
}

/* =========================================================================
 * Intel ICH AC'97 PCI Driver
 * ========================================================================= */

static void ac97_apply_volume(uint8_t vol) {
    if (s_ac97_nam == 0U) return;
    if (vol == 0U) {
        audio_outw((uint16_t)(s_ac97_nam + 0x02U), 0x8000U); /* Mute Master */
        audio_outw((uint16_t)(s_ac97_nam + 0x04U), 0x8000U); /* Mute Headphone / Aux Out */
        audio_outw((uint16_t)(s_ac97_nam + 0x06U), 0x8000U); /* Mute Mono Out */
        audio_outw((uint16_t)(s_ac97_nam + 0x18U), 0x8000U); /* Mute PCM Out */
        return;
    }
    /* Map vol 1..15 -> attenuation 28..0 (0 = max volume, 31 = quietest) */
    uint16_t att = (uint16_t)((15U - vol) * 2U);
    uint16_t reg = (uint16_t)((att << 8) | att);
    audio_outw((uint16_t)(s_ac97_nam + 0x02U), reg);
    audio_outw((uint16_t)(s_ac97_nam + 0x04U), reg);
    audio_outw((uint16_t)(s_ac97_nam + 0x06U), att);
    audio_outw((uint16_t)(s_ac97_nam + 0x18U), reg);
}

static void ac97_set_rate(uint32_t rate_hz) {
    if (s_ac97_nam == 0U) return;
    if (rate_hz < 8000U)  rate_hz = 8000U;
    if (rate_hz > 48000U) rate_hz = 48000U;
    uint16_t ext = audio_inw((uint16_t)(s_ac97_nam + 0x28U));
    if (ext & 0x0001U) {
        /* Variable Rate Audio (VRA) supported */
        uint16_t st = audio_inw((uint16_t)(s_ac97_nam + 0x2AU));
        audio_outw((uint16_t)(s_ac97_nam + 0x2AU), (uint16_t)(st | 0x0001U));
        audio_outw((uint16_t)(s_ac97_nam + 0x2CU), (uint16_t)rate_hz);
        uint16_t actual = audio_inw((uint16_t)(s_ac97_nam + 0x2CU));
        if (actual >= 8000U && actual <= 48000U) {
            s_ac97_rate = actual;
            s_ac97_vra  = (actual != 48000U || rate_hz == 48000U);
        } else {
            s_ac97_rate = 48000U;
            s_ac97_vra  = false;
        }
    } else {
        s_ac97_rate = 48000U;
        s_ac97_vra  = false;
    }
}

static bool ac97_probe_init(void) {
    for (uint8_t bus = 0; bus < 8U; bus++) {
        for (uint8_t dev = 0; dev < 32U; dev++) {
            for (uint8_t fn = 0; fn < 8U; fn++) {
                uint32_t id = pci_cfg_rd32(bus, dev, fn, 0x00U);
                if (id == 0xFFFFFFFFU || (id & 0xFFFFU) == 0xFFFFU) {
                    if (fn == 0U) break;
                    continue;
                }
                uint32_t cls = pci_cfg_rd32(bus, dev, fn, 0x08U);
                uint8_t base_cls = (uint8_t)(cls >> 24);
                uint8_t sub_cls  = (uint8_t)(cls >> 16);
                if (base_cls == 0x04U && sub_cls == 0x01U) {
                    uint32_t bar0 = pci_cfg_rd32(bus, dev, fn, 0x10U);
                    uint32_t bar1 = pci_cfg_rd32(bus, dev, fn, 0x14U);
                    if ((bar0 & 1U) == 0U || (bar1 & 1U) == 0U) continue;
                    uint16_t nam  = (uint16_t)(bar0 & 0xFFFCU);
                    uint16_t nabm = (uint16_t)(bar1 & 0xFFFCU);
                    if (nam == 0U || nabm == 0U) continue;

                    /* Enable I/O Space + Bus Master DMA */
                    uint32_t cmd = pci_cfg_rd32(bus, dev, fn, 0x04U);
                    pci_cfg_wr32(bus, dev, fn, 0x04U, cmd | 0x0005U);

                    /* Global cold reset & wait for Primary Codec Ready (bit 8 of GLOB_STA) */
                    uint32_t gcnt = audio_inl((uint16_t)(nabm + 0x2CU));
                    audio_outl((uint16_t)(nabm + 0x2CU), (gcnt | 0x00000002U) & ~0x00000004U);
                    bool ready = false;
                    for (uint32_t w = 0; w < 25U; w++) {
                        if ((audio_inl((uint16_t)(nabm + 0x30U)) & 0x00000100U) != 0U) {
                            ready = true;
                            break;
                        }
                        k_delay_ms(2U);
                    }
                    if (!ready) {
                        /* Warm reset fallback for codecs waking from power-down */
                        audio_outl((uint16_t)(nabm + 0x2CU), gcnt | 0x00000006U);
                        k_delay_ms(5U);
                    }

                    /* Reset mixer & power up DAC/Mixer (Powerdown Ctrl/Stat 0x26 = 0) */
                    audio_outw((uint16_t)(nam + 0x00U), 0x0000U);
                    audio_outw((uint16_t)(nam + 0x26U), 0x0000U);
                    k_delay_ms(2U);

                    s_ac97_nam  = nam;
                    s_ac97_nabm = nabm;
                    ac97_apply_volume(s_audio_vol);
                    ac97_set_rate(AC97_RATE_HZ);

                    /* Reset PCM Out channel */
                    outb((uint16_t)(nabm + 0x1BU), 0x02U);
                    for (uint32_t g = 0; g < 10000U; g++) {
                        if ((inb((uint16_t)(nabm + 0x1BU)) & 0x02U) == 0U) break;
                    }
                    return true;
                }
                if (fn == 0U) {
                    uint32_t hdr = pci_cfg_rd32(bus, dev, 0U, 0x0CU);
                    if (((hdr >> 16) & 0x80U) == 0U) break;
                }
            }
        }
    }
    return false;
}

static void ac97_stop_hw(void) {
    if (s_ac97_nabm == 0U) return;
    outb((uint16_t)(s_ac97_nabm + 0x1BU), 0x00U); /* Stop Run */
    outb((uint16_t)(s_ac97_nabm + 0x1BU), 0x02U); /* Reset PCM Out */
    for (uint32_t g = 0; g < 10000U; g++) {
        if ((inb((uint16_t)(s_ac97_nabm + 0x1BU)) & 0x02U) == 0U) break;
    }
    audio_outw((uint16_t)(s_ac97_nabm + 0x16U), 0x001CU); /* Clear status bits */
}

static bool ac97_start_pcm16(uint32_t frames) {
    if (s_ac97_nabm == 0U || frames == 0U) return false;
    if (frames > AC97_MAX_FRAMES) frames = AC97_MAX_FRAMES;

    ac97_stop_hw();

    uint32_t total_samples = frames * 2U; /* 16-bit stereo samples */
    k_memset(s_ac97_bdl, 0, sizeof(s_ac97_bdl));
    uint32_t idx = 0U;
    uint32_t off = 0U;
    while (off < total_samples && idx < 32U) {
        uint32_t chunk = total_samples - off;
        if (chunk > 0xFFFEU) chunk = 0xFFFEU;
        s_ac97_bdl[idx].addr    = (uint32_t)(uintptr_t)(s_ac97_pcm + off);
        s_ac97_bdl[idx].samples = (uint16_t)chunk;
        s_ac97_bdl[idx].flags   = 0x0000U;
        off += chunk;
        idx++;
    }
    if (idx == 0U) return false;
    s_ac97_bdl[idx - 1U].flags = 0x4000U; /* BUP: output silence on completion */

    audio_outl((uint16_t)(s_ac97_nabm + 0x10U), (uint32_t)(uintptr_t)s_ac97_bdl);
    outb((uint16_t)(s_ac97_nabm + 0x15U), (uint8_t)(idx - 1U)); /* PO_LVI */
    outb((uint16_t)(s_ac97_nabm + 0x1BU), 0x01U);               /* PO_CR: Run */
    return true;
}

/* =========================================================================
 * Sound Blaster 16 (SB16) ISA Driver (8-bit DMA Ch1)
 * ========================================================================= */

static bool sb16_dsp_write(uint16_t base, uint8_t val) {
    for (uint32_t g = 0; g < 65536U; g++) {
        if ((inb((uint16_t)(base + 0x0CU)) & 0x80U) == 0U) {
            outb((uint16_t)(base + 0x0CU), val);
            return true;
        }
    }
    return false;
}

static bool sb16_dsp_read(uint16_t base, uint8_t *out) {
    for (uint32_t g = 0; g < 65536U; g++) {
        if ((inb((uint16_t)(base + 0x0EU)) & 0x80U) != 0U) {
            if (out) *out = inb((uint16_t)(base + 0x0AU));
            return true;
        }
    }
    return false;
}

static bool sb16_reset(uint16_t base) {
    outb((uint16_t)(base + 0x06U), 1U);
    io_wait(); io_wait(); io_wait();
    outb((uint16_t)(base + 0x06U), 0U);
    uint8_t r = 0U;
    return sb16_dsp_read(base, &r) && (r == 0xAAU);
}

static void sb16_mixer_wr(uint8_t reg, uint8_t val) {
    outb((uint16_t)(s_sb16_base + 0x04U), reg);
    outb((uint16_t)(s_sb16_base + 0x05U), val);
}

static void sb16_apply_volume(uint8_t vol) {
    if (s_sb16_base == 0U) return;
    uint8_t v4 = (uint8_t)(((vol & 0x0FU) << 4) | (vol & 0x0FU));
    sb16_mixer_wr(0x22U, v4); /* Legacy Master Volume */
    sb16_mixer_wr(0x04U, v4); /* Legacy Voice / PCM Volume */
    if (s_sb16_ver_hi >= 4U) {
        /* Native SB16 5-bit per-channel mixer registers (bits 7..3) */
        uint8_t v5 = (vol == 0U) ? 0x00U : (uint8_t)(((vol * 2U + 1U) & 0x1FU) << 3);
        sb16_mixer_wr(0x30U, v5); /* Master Left */
        sb16_mixer_wr(0x31U, v5); /* Master Right */
        sb16_mixer_wr(0x32U, v5); /* Voice Left */
        sb16_mixer_wr(0x33U, v5); /* Voice Right */
    }
}

static uint8_t *sb16_dma_slice(void) {
    uintptr_t p = (uintptr_t)s_sb16_raw;
    if (((p ^ (p + SB16_DMA_MAX - 1U)) & ~0xFFFFU) != 0U) {
        p = (p + 0xFFFFU) & ~0xFFFFU;
    }
    return (uint8_t *)p;
}

static bool sb16_probe_init(void) {
    static const uint16_t k_ports[3] = { 0x220U, 0x240U, 0x260U };
    for (int i = 0; i < 3; i++) {
        uint16_t base = k_ports[i];
        if (!sb16_reset(base)) continue;
        uint8_t hi = 0U, lo = 0U;
        if (!sb16_dsp_write(base, 0xE1U) || !sb16_dsp_read(base, &hi) || !sb16_dsp_read(base, &lo)) {
            continue;
        }
        s_sb16_base   = base;
        s_sb16_ver_hi = hi;
        s_sb16_ver_lo = lo;
        (void)sb16_dsp_write(base, 0xD1U); /* Turn speaker on */
        sb16_apply_volume(s_audio_vol);
        return true;
    }
    return false;
}

static void sb16_stop_hw(void) {
    if (s_sb16_base == 0U) return;
    (void)sb16_dsp_write(s_sb16_base, 0xD0U); /* Halt 8-bit DMA */
    outb(0x0AU, 0x05U);                       /* Mask ISA DMA Ch1 */
    (void)inb((uint16_t)(s_sb16_base + 0x0EU)); /* Ack 8-bit IRQ if pending */
}

static bool sb16_start_dma8(const uint8_t *buf, uint32_t len, uint32_t rate_hz) {
    if (s_sb16_base == 0U || !buf || len == 0U) return false;
    if (len > SB16_DMA_MAX) len = SB16_DMA_MAX;
    if (rate_hz < 4000U)  rate_hz = 4000U;
    if (rate_hz > 44100U) rate_hz = 44100U;

    uint8_t *dma_buf = sb16_dma_slice();
    uint32_t phys = (uint32_t)(uintptr_t)dma_buf;
    if (phys >= 0x01000000U) return false; /* ISA DMA limited to < 16 MB */

    if (buf != dma_buf) k_memcpy(dma_buf, buf, len);

    sb16_stop_hw();

    uint32_t cnt = len - 1U;
    outb(0x0AU, 0x05U);                             /* Mask DMA Ch1 */
    outb(0x0CU, 0x00U);                             /* Clear flip-flop */
    outb(0x0BU, 0x49U);                             /* Single mode, inc, read (mem->dev), Ch1 */
    outb(0x02U, (uint8_t)(phys & 0xFFU));           /* Base addr low */
    outb(0x02U, (uint8_t)((phys >> 8) & 0xFFU));    /* Base addr high */
    outb(0x83U, (uint8_t)((phys >> 16) & 0xFFU));   /* Page register for Ch1 */
    outb(0x03U, (uint8_t)(cnt & 0xFFU));            /* Count low */
    outb(0x03U, (uint8_t)((cnt >> 8) & 0xFFU));     /* Count high */
    outb(0x0AU, 0x01U);                             /* Unmask DMA Ch1 */

    if (s_sb16_ver_hi >= 4U) {
        /* SB16 DSP 4.xx: Set output sample rate + 8-bit single-cycle unsigned mono */
        (void)sb16_dsp_write(s_sb16_base, 0x41U);
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)((rate_hz >> 8) & 0xFFU));
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)(rate_hz & 0xFFU));
        (void)sb16_dsp_write(s_sb16_base, 0xC0U);
        (void)sb16_dsp_write(s_sb16_base, 0x00U);
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)(cnt & 0xFFU));
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)((cnt >> 8) & 0xFFU));
    } else {
        /* SB Pro / 2.0 fallback: time constant + 0x14 */
        uint8_t tc = (uint8_t)(256U - (1000000U / rate_hz));
        (void)sb16_dsp_write(s_sb16_base, 0x40U);
        (void)sb16_dsp_write(s_sb16_base, tc);
        (void)sb16_dsp_write(s_sb16_base, 0x14U);
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)(cnt & 0xFFU));
        (void)sb16_dsp_write(s_sb16_base, (uint8_t)((cnt >> 8) & 0xFFU));
    }
    return true;
}

#endif /* !BF64_HOST_TEST */

/* =========================================================================
 * Public Audio Driver API (exported via audio.pak)
 * ========================================================================= */

void audio_init(void) {
    s_audio_dev   = AUDIO_DEV_NONE;
    s_play_end_tk = 0U;
    s_ac97_vra    = false;
#ifndef BF64_HOST_TEST
    if (ac97_probe_init()) {
        s_audio_dev = AUDIO_DEV_AC97;
    } else if (sb16_probe_init()) {
        s_audio_dev = AUDIO_DEV_SB16;
    }
#endif
    audio_format_dev_name();
}

uint8_t audio_device_type(void) {
    return s_audio_dev;
}

const char *audio_device_name(void) {
    if (s_dev_name[0] == 0) audio_format_dev_name();
    return s_dev_name;
}

void audio_set_volume(uint8_t vol_0_15) {
    if (vol_0_15 > 15U) vol_0_15 = 15U;
    s_audio_vol = vol_0_15;
#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97)      ac97_apply_volume(vol_0_15);
    else if (s_audio_dev == AUDIO_DEV_SB16) sb16_apply_volume(vol_0_15);
#endif
}

uint8_t audio_get_volume(void) {
    return s_audio_vol;
}

void audio_stop(void) {
    s_play_end_tk = 0U;
#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97)      ac97_stop_hw();
    else if (s_audio_dev == AUDIO_DEV_SB16) sb16_stop_hw();
#endif
}

bool audio_is_playing(void) {
    if (s_audio_dev == AUDIO_DEV_NONE || s_play_end_tk == 0U) return false;
#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97 && s_ac97_nabm != 0U) {
        if ((audio_inw((uint16_t)(s_ac97_nabm + 0x16U)) & 0x0001U) != 0U) {
            s_play_end_tk = 0U;
            return false;
        }
    }
#endif
    if ((int32_t)(g_ticks - s_play_end_tk) >= 0) {
        s_play_end_tk = 0U;
        return false;
    }
    return true;
}

bool audio_play_pcm(const uint8_t *pcm8, uint32_t len, uint32_t rate_hz) {
    if (s_audio_dev == AUDIO_DEV_NONE || !pcm8 || len == 0U) return false;
    if (len > 65536U) len = 65536U; /* Prevent 32-bit overflow in (len * 48000) */
    if (rate_hz < 4000U)  rate_hz = 4000U;
    if (rate_hz > 48000U) rate_hz = 48000U;

    uint32_t ms = (len * 1000U) / rate_hz;
    uint32_t ticks = (ms + 3U) / 4U;
    if (ticks == 0U) ticks = 1U;

#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97) {
        ac97_set_rate(rate_hz);
        uint32_t out_frames = audio_resample_8u_to_16s_stereo(
            pcm8, len, rate_hz, (uint32_t)s_ac97_rate, s_ac97_pcm, AC97_MAX_FRAMES);
        if (out_frames == 0U || !ac97_start_pcm16(out_frames)) return false;
        s_play_end_tk = g_ticks + ticks;
        return true;
    }
    if (s_audio_dev == AUDIO_DEV_SB16) {
        if (len > SB16_DMA_MAX) len = SB16_DMA_MAX;
        if (!sb16_start_dma8(pcm8, len, rate_hz)) return false;
        s_play_end_tk = g_ticks + ticks;
        return true;
    }
#else
    if (s_audio_dev == AUDIO_DEV_AC97) {
        (void)audio_resample_8u_to_16s_stereo(
            pcm8, len, rate_hz, (uint32_t)s_ac97_rate, s_ac97_pcm, AC97_MAX_FRAMES);
    } else if (s_audio_dev == AUDIO_DEV_SB16) {
        uint32_t n = (len > SB16_DMA_MAX) ? SB16_DMA_MAX : len;
        k_memcpy(s_sb16_raw, pcm8, n);
    }
    s_play_end_tk = g_ticks + ticks;
    return true;
#endif
    return false;
}

bool audio_tone(uint32_t freq_hz, uint32_t ms) {
    if (s_audio_dev == AUDIO_DEV_NONE || freq_hz < 37U || freq_hz > 20000U || ms == 0U) {
        return false;
    }
    if (ms > 5000U) ms = 5000U; /* Prevent 32-bit overflow in (rate * ms) */

#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97) ac97_set_rate(AC97_RATE_HZ);
#endif
    uint32_t rate = (s_audio_dev == AUDIO_DEV_AC97) ? (uint32_t)s_ac97_rate : 22050U;
    if (rate < 8000U) rate = 22050U;
    uint32_t frames = (rate * ms) / 1000U;
    if (frames == 0U) frames = 1U;

#ifndef BF64_HOST_TEST
    if (s_audio_dev == AUDIO_DEV_AC97) {
        if (frames > AC97_MAX_FRAMES) frames = AC97_MAX_FRAMES;
        audio_synth_tone_16s_stereo(s_ac97_pcm, frames, rate, freq_hz);
        if (!ac97_start_pcm16(frames)) return false;
    } else if (s_audio_dev == AUDIO_DEV_SB16) {
        if (frames > SB16_DMA_MAX) frames = SB16_DMA_MAX;
        uint8_t *dst = sb16_dma_slice();
        audio_synth_tone_8u_mono(dst, frames, rate, freq_hz);
        if (!sb16_start_dma8(dst, frames, rate)) return false;
    }
#else
    if (s_audio_dev == AUDIO_DEV_AC97) {
        if (frames > AC97_MAX_FRAMES) frames = AC97_MAX_FRAMES;
        audio_synth_tone_16s_stereo(s_ac97_pcm, frames, rate, freq_hz);
    } else if (s_audio_dev == AUDIO_DEV_SB16) {
        if (frames > SB16_DMA_MAX) frames = SB16_DMA_MAX;
        audio_synth_tone_8u_mono(s_sb16_raw, frames, rate, freq_hz);
    }
#endif
    uint32_t ticks = (ms + 3U) / 4U;
    if (ticks == 0U) ticks = 1U;
    s_play_end_tk = g_ticks + ticks;
    return true;
}

#ifdef BF64_HOST_TEST
void audio_host_configure(uint8_t dev_type, uint16_t ac97_rate, bool ac97_vra,
                          uint16_t sb16_base, uint8_t sb_hi, uint8_t sb_lo) {
    s_audio_dev   = dev_type;
    s_ac97_rate   = ac97_rate ? ac97_rate : AC97_RATE_HZ;
    s_ac97_vra    = ac97_vra;
    s_sb16_base   = sb16_base;
    s_sb16_ver_hi = sb_hi;
    s_sb16_ver_lo = sb_lo;
    s_play_end_tk = 0U;
    audio_format_dev_name();
}
const int16_t *audio_host_ac97_buf(void) { return s_ac97_pcm; }
const uint8_t *audio_host_sb16_buf(void) { return s_sb16_raw; }
#endif
