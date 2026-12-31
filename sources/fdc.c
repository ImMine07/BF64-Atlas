#include "bf64.h"

/* =========================================================================
 * BF64 v2.0 Bare-Metal Floppy Disk Controller Driver (Intel 82077AA)
 *   - Supports A: (drv 0) and B: (drv 1), 1.44 MB (2880 sectors, 80C/2H/18S)
 *   - Primary: Synchronous Non-DMA PIO mode (NDMA=1, EOT=sec) - zero IRQ6 /
 *     zero ISA DMA async races in VirtualBox, QEMU, Bochs, VMware & real PCs
 *   - Fallback: ISA DMA Channel 2 mode (NDMA=0, 0x00001000 bounce buffer)
 *   - Hardware Hot-Plug / Disk-Change detection via DIR (0x3F7 bit 7) +
 *     guaranteed 0 -> 1 -> 0 head step and sector-0 read verification
 * ========================================================================= */

#define FDC_DOR         0x3F2
#define FDC_MSR         0x3F4
#define FDC_FIFO        0x3F5
#define FDC_DIR         0x3F7   /* Read: bit 7 = Disk Changed */
#define FDC_CCR         0x3F7   /* Write: 0x00 = 500 kbps (1.44 MB) */

#define FDC_MSR_RQM     0x80
#define FDC_MSR_DIO     0x40
#define FDC_MSR_NDMA    0x20
#define FDC_MSR_CB      0x10

#define FDC_CMD_SPECIFY   0x03
#define FDC_CMD_SENSE_DRV 0x04
#define FDC_CMD_RECAL     0x07
#define FDC_CMD_SENSE     0x08
#define FDC_CMD_SEEK      0x0F
#define FDC_CMD_WRITE     0x45    /* MFM single-track WRITE DATA */
#define FDC_CMD_READ      0x46    /* MFM single-track READ DATA */

#define FDC_DMA_ADDR    0x00001000U
#define FDC_SECTORS_144 2880U
#define FDC_TRACK_SECS  18U
#define FDC_TRACK_BYTES (FDC_TRACK_SECS * 512U)
#define FDC_IMAGE_BYTES (FDC_SECTORS_144 * 512U)

static bool     s_fdc_inited   = false;
static bool     s_use_dma      = false; /* false = Non-DMA PIO, true = ISA DMA Ch2 */
static bool     s_dma_track_ok = true;  /* Fast 9 KB ISA DMA full-track read (auto-falls back to PIO) */
static uint8_t  s_cur_cyl[2]   = { 0xFF, 0xFF };
static uint8_t  s_motor_drv    = 0xFF;
static bool     s_hw_ro[2]     = { false, false };

/* 9 KB (18-sector) single-track read cache */
static uint8_t *s_tc_buf     = NULL;
static bool     s_tc_valid   = false;
static uint8_t  s_tc_drv     = 0xFF;
static uint8_t  s_tc_cyl     = 0xFF;
static uint8_t  s_tc_head    = 0xFF;

static void fdc_tc_invalidate(void) {
    s_tc_valid = false;
}

static inline void fdc_mb(void) { __asm__ volatile("" ::: "memory"); }

static bool floppy_drive_exists(uint8_t drv) {
    if (drv > 1) return false;
    if (inb(FDC_MSR) == 0xFF) return false;
    /* For B: (drv 1), check CMOS 0x10 lower nibble so we don't stall on absent B:.
     * For A: (drv 0), allow probing even if CMOS was 0 at boot (hot-plug friendly). */
    if (drv == 1) {
        outb(0x70, 0x10);
        io_wait();
        uint8_t v = inb(0x71);
        if ((v & 0x0F) == 0) return false;
    }
    return true;
}

static bool fdc_write_byte(uint8_t val) {
    for (uint32_t i = 0; i < 200000U; i++) {
        uint8_t msr = inb(FDC_MSR);
        if (msr == 0xFF) return false;
        if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO)) == FDC_MSR_RQM) {
            outb(FDC_FIFO, val);
            return true;
        }
    }
    return false;
}

static bool fdc_read_byte(uint8_t *out) {
    for (uint32_t i = 0; i < 200000U; i++) {
        uint8_t msr = inb(FDC_MSR);
        if (msr == 0xFF) return false;
        if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO)) == (FDC_MSR_RQM | FDC_MSR_DIO)) {
            *out = inb(FDC_FIFO);
            return true;
        }
    }
    return false;
}

static bool fdc_sense_int(uint8_t *st0, uint8_t *pcn) {
    if (!fdc_write_byte(FDC_CMD_SENSE)) return false;
    uint8_t s0 = 0, cyl = 0;
    if (!fdc_read_byte(&s0)) return false;
    if (s0 == 0x80) return false; /* No pending interrupt */
    if (!fdc_read_byte(&cyl)) return false;
    if (st0) *st0 = s0;
    if (pcn) *pcn = cyl;
    return true;
}

static void fdc_motor_on(uint8_t drv) {
    uint8_t dor = (uint8_t)(0x0C | (drv & 1) | (drv == 0 ? 0x10 : 0x20));
    outb(FDC_DOR, dor);
    if (s_motor_drv != drv) {
        s_motor_drv = drv;
        k_delay_ms(2);
    }
}

static void fdc_motor_off(void) {
    outb(FDC_DOR, 0x0C);
    s_motor_drv = 0xFF;
}

static bool fdc_specify(bool use_dma) {
    /* SRT=3ms (0xD), HUT=240ms (0xF), HLT=2ms (1<<1), NDMA=(use_dma?0:1) */
    if (!fdc_write_byte(FDC_CMD_SPECIFY)) return false;
    if (!fdc_write_byte(0xDF)) return false;
    if (!fdc_write_byte(use_dma ? 0x02 : 0x03)) return false;
    return true;
}

static bool fdc_reset(bool use_dma) {
    if (inb(FDC_MSR) == 0xFF) return false;
    fdc_tc_invalidate();

    outb(FDC_CCR, 0x00);        /* 500 kbps (1.44 MB) */
    outb(FDC_DOR, 0x00);        /* Assert controller reset */
    k_delay_ms(1);
    outb(FDC_DOR, 0x0C);        /* Release reset, enable IRQ/DMA gate */
    s_motor_drv = 0xFF;
    k_delay_ms(2);

    /* Wait for RQM=1 after reset */
    for (uint32_t i = 0; i < 100000U; i++) {
        uint8_t msr = inb(FDC_MSR);
        if (msr == 0xFF) return false;
        if (msr & FDC_MSR_RQM) break;
    }

    /* Drain reset Sense Interrupts (up to 4 drives) */
    for (int i = 0; i < 4; i++) {
        uint8_t s0 = 0, pcn = 0;
        (void)fdc_sense_int(&s0, &pcn);
    }

    if (!fdc_specify(use_dma)) return false;

    s_use_dma    = use_dma;
    s_cur_cyl[0] = 0xFF;
    s_cur_cyl[1] = 0xFF;
    s_fdc_inited = true;
    return true;
}

static bool fdc_wait_seek(uint8_t *out_cyl) {
    for (int spin = 0; spin < 48; spin++) {
        uint8_t st0 = 0, pcn = 0;
        if (fdc_sense_int(&st0, &pcn)) {
            if (st0 & 0x20) { /* Seek End */
                if (out_cyl) *out_cyl = pcn;
                return (st0 & 0xC0) == 0;
            }
        }
    }
    for (int i = 0; i < 60; i++) {
        uint8_t st0 = 0, pcn = 0;
        if (fdc_sense_int(&st0, &pcn)) {
            if (st0 & 0x20) { /* Seek End */
                if (out_cyl) *out_cyl = pcn;
                return (st0 & 0xC0) == 0;
            }
        }
        k_delay_ms(1);
    }
    return false;
}

static bool fdc_recalibrate(uint8_t drv) {
    fdc_motor_on(drv);
    for (int t = 0; t < 2; t++) {
        if (!fdc_write_byte(FDC_CMD_RECAL)) return false;
        if (!fdc_write_byte(drv & 1)) return false;
        uint8_t pcn = 0xFF;
        if (fdc_wait_seek(&pcn) && pcn == 0) {
            s_cur_cyl[drv] = 0;
            return true;
        }
    }
    return false;
}

static bool fdc_seek(uint8_t drv, uint8_t cyl, uint8_t head) {
    fdc_motor_on(drv);
    if (!fdc_write_byte(FDC_CMD_SEEK)) return false;
    if (!fdc_write_byte((uint8_t)(((head & 1) << 2) | (drv & 1)))) return false;
    if (!fdc_write_byte(cyl)) return false;
    uint8_t pcn = 0xFF;
    if (!fdc_wait_seek(&pcn) || pcn != cyl) return false;
    s_cur_cyl[drv] = cyl;
    return true;
}

/* Detect media presence & clear hardware Disk-Change latch (0x3F7 bit 7)
 * using guaranteed 0 -> 1 -> 0 physical head steps. */
static bool fdc_check_media_present(uint8_t drv) {
    fdc_motor_on(drv);
    if (inb(FDC_DIR) & 0x80) {
        fdc_tc_invalidate();
        s_cur_cyl[drv] = 0xFF;
        (void)fdc_recalibrate(drv);
        (void)fdc_seek(drv, 1, 0);
        (void)fdc_seek(drv, 0, 0);
        if (inb(FDC_DIR) & 0x80) {
            return false; /* Disk-Change line still asserted => no disk in drive */
        }
    }
    return true;
}

static bool fdc_result_ok(const uint8_t res[7]) {
    uint8_t ic = (uint8_t)(res[0] & 0xC0);
    /* Normal termination (IC=00) with zero error flags, OR expected End-of-Cylinder
     * (ST1=0x80, IC=01) when EOT=sec stops a single-sector Non-DMA/DMA transfer. */
    if ((res[1] & 0x7F) != 0 || res[2] != 0) return false;
    if (ic == 0x00) return true;
    if (ic == 0x40 && res[1] == 0x80) return true;
    return false;
}

static void fdc_setup_dma2(bool is_write, uint16_t bytes) {
    uint32_t addr = FDC_DMA_ADDR;
    uint16_t cnt  = (uint16_t)(bytes - 1U);

    outb(0x08, 0x00);                       /* Enable 8237A Master DMA Controller 0 */
    outb(0x0A, 0x06);                       /* Mask ISA DMA Channel 2 */
    outb(0x0C, 0xFF);                       /* Reset master flip-flop */
    outb(0x04, (uint8_t)(addr & 0xFF));
    outb(0x04, (uint8_t)((addr >> 8) & 0xFF));
    outb(0x81, (uint8_t)((addr >> 16) & 0xFF));
    outb(0x0C, 0xFF);
    outb(0x05, (uint8_t)(cnt & 0xFF));
    outb(0x05, (uint8_t)((cnt >> 8) & 0xFF));
    outb(0x0B, is_write ? 0x4A : 0x46);     /* 0x4A=RAM->FDC, 0x46=FDC->RAM */
    outb(0x0A, 0x02);                       /* Unmask ISA DMA Channel 2 */
}

/* --- Shared FDC LBA->CHS Seek & Command Issue --- */

static bool fdc_prepare_and_cmd(uint8_t drv, uint32_t lba, bool is_write, bool use_dma, void *dma_wr_buf) {
    if (lba >= FDC_SECTORS_144) return false;
    if (!s_fdc_inited || s_use_dma != use_dma) {
        if (!fdc_reset(use_dma)) return false;
    }
    if (!fdc_check_media_present(drv)) return false;

    uint8_t cyl  = (uint8_t)(lba / 36U);
    uint8_t rem  = (uint8_t)(lba % 36U);
    uint8_t head = (uint8_t)(rem / 18U);
    uint8_t sec  = (uint8_t)((rem % 18U) + 1U);

    if (s_cur_cyl[drv] == 0xFF && !fdc_recalibrate(drv)) return false;
    if (s_cur_cyl[drv] != cyl && !fdc_seek(drv, cyl, head)) return false;

    if (use_dma && is_write) {
        k_memcpy((uint8_t *)FDC_DMA_ADDR, dma_wr_buf, 512);
        fdc_mb();
    }
    outb(FDC_CCR, 0x00);
    if (use_dma) fdc_setup_dma2(is_write, 512U);

    bool ok = fdc_write_byte(is_write ? FDC_CMD_WRITE : FDC_CMD_READ) &&
              fdc_write_byte((uint8_t)((head << 2) | (drv & 1))) &&
              fdc_write_byte(cyl) &&
              fdc_write_byte(head) &&
              fdc_write_byte(sec) &&
              fdc_write_byte(2) &&          /* 512 bytes/sector */
              fdc_write_byte(sec) &&        /* EOT = sec (exact 1-sector stop) */
              fdc_write_byte(0x1B) &&       /* GAP3 */
              fdc_write_byte(0xFF);         /* DTL */
    if (!ok && use_dma) outb(0x0A, 0x06);
    return ok;
}

/* --- Mode A: Synchronous Non-DMA PIO Sector Transfer (NDMA=1) --- */

static bool fdc_rw_one_pio(uint8_t drv, uint32_t lba, void *buf512, bool is_write) {
    if (!fdc_prepare_and_cmd(drv, lba, is_write, false, NULL)) return false;

    uint8_t *p = (uint8_t *)buf512;
    int xfer = 0;
    for (; xfer < 512; xfer++) {
        bool got = false;
        for (uint32_t w = 0; w < 500000U; w++) {
            uint8_t msr = inb(FDC_MSR);
            if (msr == 0xFF) return false;
            if (!(msr & FDC_MSR_RQM)) continue;
            if (!(msr & FDC_MSR_NDMA)) {
                /* FDC exited execution phase early -> error in result phase */
                goto read_result;
            }
            if (is_write) {
                if (msr & FDC_MSR_DIO) goto read_result;
                outb(FDC_FIFO, p[xfer]);
            } else {
                if (!(msr & FDC_MSR_DIO)) goto read_result;
                p[xfer] = inb(FDC_FIFO);
            }
            got = true;
            break;
        }
        if (!got) return false;
    }

read_result:
    /* Wait for Result Phase: RQM=1, DIO=1, NDMA=0 */
    {
        bool ready = false;
        for (uint32_t w = 0; w < 500000U; w++) {
            uint8_t msr = inb(FDC_MSR);
            if (msr == 0xFF) return false;
            if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO | FDC_MSR_NDMA)) ==
                (FDC_MSR_RQM | FDC_MSR_DIO)) {
                ready = true;
                break;
            }
        }
        if (!ready) return false;
    }

    uint8_t res[7];
    for (int i = 0; i < 7; i++) {
        if (!fdc_read_byte(&res[i])) return false;
    }
    return (xfer == 512) && fdc_result_ok(res);
}

/* --- Mode B: ISA DMA Channel 2 Fallback (NDMA=0) --- */

static bool fdc_rw_one_dma(uint8_t drv, uint32_t lba, void *buf512, bool is_write) {
    if (!fdc_prepare_and_cmd(drv, lba, is_write, true, buf512)) return false;

    bool ready = false;
    for (uint32_t i = 0; i < 1000000U; i++) {
        uint8_t msr = inb(FDC_MSR);
        if (msr == 0xFF) break;
        if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO | FDC_MSR_NDMA)) ==
            (FDC_MSR_RQM | FDC_MSR_DIO)) {
            ready = true;
            break;
        }
    }
    outb(0x0A, 0x06);
    if (!ready) return false;

    uint8_t res[7];
    for (int i = 0; i < 7; i++) {
        if (!fdc_read_byte(&res[i])) return false;
    }
    if (!fdc_result_ok(res)) return false;

    if (!is_write) {
        fdc_mb();
        k_memcpy(buf512, (const void *)FDC_DMA_ADDR, 512);
    }
    return true;
}

/* --- Fast Multi-Sector Track PIO Read (18 sectors = 9 KB in 1 FDC command) --- */

static bool fdc_read_track_pio(uint8_t drv, uint8_t cyl, uint8_t head, uint8_t *out_9k) {
    if (!s_fdc_inited || s_use_dma) {
        if (!fdc_reset(false)) return false;
    }
    if (!fdc_check_media_present(drv)) return false;
    if (s_cur_cyl[drv] == 0xFF && !fdc_recalibrate(drv)) return false;
    if (s_cur_cyl[drv] != cyl && !fdc_seek(drv, cyl, head)) return false;

    outb(FDC_CCR, 0x00);
    bool ok = fdc_write_byte(FDC_CMD_READ) &&
              fdc_write_byte((uint8_t)((head << 2) | (drv & 1))) &&
              fdc_write_byte(cyl) &&
              fdc_write_byte(head) &&
              fdc_write_byte(1) &&                  /* Start at sector 1 */
              fdc_write_byte(2) &&                  /* 512 bytes/sector */
              fdc_write_byte(FDC_TRACK_SECS) &&     /* EOT = 18 (full track) */
              fdc_write_byte(0x1B) &&               /* GAP3 */
              fdc_write_byte(0xFF);                 /* DTL */
    if (!ok) return false;

    uint32_t xfer = 0;
    for (; xfer < FDC_TRACK_BYTES; xfer++) {
        bool got = false;
        for (uint32_t w = 0; w < 500000U; w++) {
            uint8_t msr = inb(FDC_MSR);
            if (msr == 0xFF) return false;
            if (!(msr & FDC_MSR_RQM)) continue;
            if (!(msr & FDC_MSR_NDMA)) goto trk_res;
            if (!(msr & FDC_MSR_DIO)) goto trk_res;
            out_9k[xfer] = inb(FDC_FIFO);
            got = true;
            break;
        }
        if (!got) return false;
    }

trk_res:
    {
        bool ready = false;
        for (uint32_t w = 0; w < 500000U; w++) {
            uint8_t msr = inb(FDC_MSR);
            if (msr == 0xFF) return false;
            if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO | FDC_MSR_NDMA)) ==
                (FDC_MSR_RQM | FDC_MSR_DIO)) {
                ready = true;
                break;
            }
        }
        if (!ready) return false;
    }

    uint8_t res[7];
    for (int i = 0; i < 7; i++) {
        if (!fdc_read_byte(&res[i])) return false;
    }
    return (xfer == FDC_TRACK_BYTES) && fdc_result_ok(res);
}

/* --- Fast Multi-Sector Track ISA DMA Read (18 sectors = 9 KB in 1 DMA burst) --- */

static bool fdc_read_track_dma(uint8_t drv, uint8_t cyl, uint8_t head, uint8_t *out_9k) {
    if (!s_fdc_inited || !s_use_dma) {
        if (!fdc_reset(true)) return false;
    }
    if (!fdc_check_media_present(drv)) return false;
    if (s_cur_cyl[drv] == 0xFF && !fdc_recalibrate(drv)) return false;
    if (s_cur_cyl[drv] != cyl && !fdc_seek(drv, cyl, head)) return false;

    outb(FDC_CCR, 0x00);
    fdc_setup_dma2(false, FDC_TRACK_BYTES);

    bool ok = fdc_write_byte(FDC_CMD_READ) &&
              fdc_write_byte((uint8_t)((head << 2) | (drv & 1))) &&
              fdc_write_byte(cyl) &&
              fdc_write_byte(head) &&
              fdc_write_byte(1) &&                  /* Start at sector 1 */
              fdc_write_byte(2) &&                  /* 512 bytes/sector */
              fdc_write_byte(FDC_TRACK_SECS) &&     /* EOT = 18 (full track) */
              fdc_write_byte(0x1B) &&               /* GAP3 */
              fdc_write_byte(0xFF);                 /* DTL */
    if (!ok) { outb(0x0A, 0x06); return false; }

    bool ready = false;
    for (uint32_t i = 0; i < 2000000U; i++) {
        uint8_t msr = inb(FDC_MSR);
        if (msr == 0xFF) break;
        if ((msr & (FDC_MSR_RQM | FDC_MSR_DIO | FDC_MSR_NDMA)) ==
            (FDC_MSR_RQM | FDC_MSR_DIO)) {
            ready = true;
            break;
        }
    }
    outb(0x0A, 0x06);
    if (!ready) return false;

    uint8_t res[7];
    for (int i = 0; i < 7; i++) {
        if (!fdc_read_byte(&res[i])) return false;
    }
    if (!fdc_result_ok(res)) return false;

    fdc_mb();
    k_memcpy(out_9k, (const void *)FDC_DMA_ADDR, FDC_TRACK_BYTES);
    return true;
}

static bool fdc_read_track_fast(uint8_t drv, uint8_t cyl, uint8_t head, uint8_t *out_9k) {
    if (s_dma_track_ok) {
        if (fdc_read_track_dma(drv, cyl, head, out_9k)) return true;
        /* Fallback cleanly to Non-DMA PIO if host/controller rejects 9 KB DMA */
        s_dma_track_ok = false;
        (void)fdc_reset(false);
    }
    return fdc_read_track_pio(drv, cyl, head, out_9k);
}

static bool fdc_rw_sectors_hw(uint8_t drv, uint32_t lba, uint8_t count, void *buf, bool is_write) {
    if (drv > 1 || count == 0 || lba >= FDC_SECTORS_144 || (uint32_t)count > FDC_SECTORS_144 - lba) return false;
    if (!floppy_drive_exists(drv)) return false;

    uint8_t *p = (uint8_t *)buf;

    if (is_write) {
        fdc_tc_invalidate();
    } else {
        /* Fast path: 18-sector (9 KB) full-track read cache via ISA DMA (PIO fallback) */
        if (!s_tc_buf) s_tc_buf = (uint8_t *)kalloc(FDC_TRACK_BYTES, TID_KERNEL);
        if (s_tc_buf) {
            uint8_t done = 0;
            bool fast_ok = true;
            while (done < count) {
                uint32_t cur_lba = lba + done;
                uint8_t cyl  = (uint8_t)(cur_lba / 36U);
                uint8_t rem  = (uint8_t)(cur_lba % 36U);
                uint8_t head = (uint8_t)(rem / FDC_TRACK_SECS);
                uint8_t sec0 = (uint8_t)(rem % FDC_TRACK_SECS); /* 0..17 */

                /* Always verify hardware disk-change latch before trusting track cache */
                fdc_motor_on(drv);
                if (inb(FDC_DIR) & 0x80) {
                    if (!fdc_check_media_present(drv)) {
                        fdc_motor_off();
                        return false;
                    }
                }

                if (!s_tc_valid || s_tc_drv != drv || s_tc_cyl != cyl || s_tc_head != head) {
                    if (fdc_read_track_fast(drv, cyl, head, s_tc_buf)) {
                        s_tc_valid = true;
                        s_tc_drv   = drv;
                        s_tc_cyl   = cyl;
                        s_tc_head  = head;
                    } else {
                        fdc_tc_invalidate();
                        fast_ok = false;
                        break;
                    }
                }

                uint8_t take = (uint8_t)(FDC_TRACK_SECS - sec0);
                if (take > (uint8_t)(count - done)) take = (uint8_t)(count - done);
                k_memcpy(p + (uint32_t)done * 512U, s_tc_buf + (uint32_t)sec0 * 512U, (uint32_t)take * 512U);
                done = (uint8_t)(done + take);
            }
            if (fast_ok) {
                return true;
            }
        }
    }

    for (uint8_t s = 0; s < count; s++) {
        bool ok = false;
        /* Attempt 1 & 2: Non-DMA PIO; Attempt 3: ISA DMA Ch2 fallback */
        for (int attempt = 0; attempt < 3; attempt++) {
            bool try_dma = (attempt == 2);
            if (try_dma ? fdc_rw_one_dma(drv, lba + s, p + (uint32_t)s * 512U, is_write)
                        : fdc_rw_one_pio(drv, lba + s, p + (uint32_t)s * 512U, is_write)) {
                ok = true;
                break;
            }
            if (!fdc_reset(attempt == 1)) break;
            if (!fdc_check_media_present(drv)) break;
        }
        if (!ok) {
            fdc_motor_off();
            return false;
        }
    }
    if (is_write) fdc_motor_off();
    return true;
}

bool fdc_read_sectors(uint8_t drv, uint32_t lba, uint8_t count, void *buf) {
    if (drv > 1 || count == 0 || lba >= FDC_SECTORS_144 || (uint32_t)count > FDC_SECTORS_144 - lba) return false;
    sched_lock();
    bool ok = fdc_rw_sectors_hw(drv, lba, count, buf, false);
    sched_unlock();
    return ok;
}

bool fdc_write_sectors(uint8_t drv, uint32_t lba, uint8_t count, const void *buf) {
    if (drv > 1 || count == 0 || lba >= FDC_SECTORS_144 || (uint32_t)count > FDC_SECTORS_144 - lba) return false;
    sched_lock();
    bool ok = fdc_rw_sectors_hw(drv, lba, count, (void *)buf, true);
    sched_unlock();
    return ok;
}

static bool fdc_sense_wp(uint8_t drv) {
    if (drv > 1) return false;
    fdc_motor_on(drv);
    if (!fdc_write_byte(FDC_CMD_SENSE_DRV) || !fdc_write_byte(drv & 1)) return s_hw_ro[drv];
    uint8_t st3 = 0;
    if (!fdc_read_byte(&st3)) return s_hw_ro[drv];
    s_hw_ro[drv] = (st3 & 0x40U) != 0;
    return s_hw_ro[drv];
}

bool fdc_is_write_protected(uint8_t drv) {
    if (drv > 1) return false;
    sched_lock();
    bool wp = s_hw_ro[drv];
    if (floppy_drive_exists(drv) && s_fdc_inited) {
        wp = fdc_sense_wp(drv);
        fdc_motor_off();
    }
    sched_unlock();
    return wp;
}

bool fdc_probe(uint8_t drv, uint32_t *out_sectors) {
    sched_lock();
    if (!floppy_drive_exists(drv)) { sched_unlock(); return false; }
    /* Always reset FDC cleanly on probe to pick up hot-plugged media reliably */
    if (!fdc_reset(false)) { sched_unlock(); return false; }

    if (!fdc_check_media_present(drv)) {
        fdc_motor_off();
        sched_unlock();
        return false;
    }

    (void)fdc_sense_wp(drv);
    uint8_t tmp[512];
    bool ok = fdc_rw_sectors_hw(drv, 0, 1, tmp, false);
    sched_unlock();
    if (!ok) return false;

    if (out_sectors) *out_sectors = FDC_SECTORS_144;
    return true;
}
