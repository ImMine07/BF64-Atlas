#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - Extended RAM Dynamic Heap Allocator (kheap.c)
 *   - Compact 4-byte aligned First-Fit allocator (12 B header, 16 B min block)
 *     with adjacent free-block coalescing
 *   - Per-block owner_tid tagging for automatic leak reclamation on task exit/fault
 *   - Uses 0x00100000+ Extended RAM when A20 & ext_ram >= 256 KB;
 *     falls back to 0x00068000 (112 KB) on < 1.25 MB systems
 * ========================================================================= */

#define KHEAP_MAGIC_FREE    0x4652U     /* "FR" */
#define KHEAP_MAGIC_USED    0x5553U     /* "US" */
#ifdef BF64_HOST_TEST
#define KHEAP_ALIGN         8U
#else
#define KHEAP_ALIGN         4U          /* 4-byte block granularity on i386 (16 B min block) */
#endif
#define KHEAP_MAX_EXT_KB    131072U     /* 128 MB safe upper bound when E820 is unavailable */
#define KHEAP_SAFE_LOW_KB   14336U      /* 14 MB safe fallback if 15-16 MB ISA hole exists */
#define KHEAP_MAX_32BIT_TOP 0xFFFFF000U /* Highest safe 32-bit physical top below 4 GB wrap */

typedef struct HeapBlock_s {
    uint32_t            size;       /* Payload size in bytes (KHEAP_ALIGN multiple) */
    struct HeapBlock_s *next;
    uint16_t            magic;
    uint16_t            owner_tid;
} HeapBlock;

#define KHEAP_HDR_SIZE ((uint32_t)((sizeof(HeapBlock) + (KHEAP_ALIGN - 1U)) & ~(KHEAP_ALIGN - 1U)))

static uint8_t   *s_heap_base   = NULL;
static uint8_t   *s_heap_end    = NULL;
static uint32_t   s_heap_total  = 0;
static bool       s_heap_ext    = false;
static HeapBlock *s_heap_head   = NULL;

static uint32_t align_blk(uint32_t n) {
    if (n == 0) return KHEAP_ALIGN;
    if (n > 0xFFFFFFF0U) return 0;
    return (n + (KHEAP_ALIGN - 1U)) & ~(KHEAP_ALIGN - 1U);
}

static bool probe_ram_dword(uintptr_t addr) {
#ifdef BF64_HOST_TEST
    (void)addr;
    return true;
#else
    volatile uint32_t *p = (volatile uint32_t *)addr;
    uint32_t saved = *p;
    *p = 0x5A5AA5A5U;
    uint32_t r1 = *p;
    *p = 0xA5A55A5AU;
    uint32_t r2 = *p;
    *p = saved;
    return (r1 == 0x5A5AA5A5U && r2 == 0xA5A55A5AU);
#endif
}

static void kheap_coalesce(void) {
    HeapBlock *cur = s_heap_head;
    while (cur && cur->next) {
        if (cur->magic == KHEAP_MAGIC_FREE && cur->next->magic == KHEAP_MAGIC_FREE) {
            uint8_t *expected_next = (uint8_t *)cur + KHEAP_HDR_SIZE + cur->size;
            if ((uint8_t *)cur->next == expected_next) {
                cur->size += KHEAP_HDR_SIZE + cur->next->size;
                cur->next  = cur->next->next;
                continue; /* Re-check newly exposed next neighbor */
            }
        }
        cur = cur->next;
    }
}

void kheap_init(void *base_ptr, uint32_t size_bytes, bool is_extended) {
    if (!base_ptr || size_bytes < KHEAP_HDR_SIZE + KHEAP_ALIGN) {
        s_heap_base  = NULL;
        s_heap_end   = NULL;
        s_heap_total = 0;
        s_heap_ext   = false;
        s_heap_head  = NULL;
        return;
    }

    uintptr_t raw_base = (uintptr_t)base_ptr;
    uintptr_t aligned  = (raw_base + (KHEAP_ALIGN - 1U)) & ~(uintptr_t)(KHEAP_ALIGN - 1U);
    uint32_t  trim     = (uint32_t)(aligned - raw_base);
    if (size_bytes <= trim + KHEAP_HDR_SIZE + KHEAP_ALIGN) {
        s_heap_head = NULL;
        return;
    }
    uint32_t usable = (size_bytes - trim) & ~(KHEAP_ALIGN - 1U);

    s_heap_base  = (uint8_t *)aligned;
    s_heap_end   = s_heap_base + usable;
    s_heap_total = usable;
    s_heap_ext   = is_extended;

    HeapBlock *first = (HeapBlock *)(void *)s_heap_base;
    first->size      = usable - KHEAP_HDR_SIZE;
    first->next      = NULL;
    first->magic     = KHEAP_MAGIC_FREE;
    first->owner_tid = 0;
    s_heap_head      = first;
}

#ifndef BF64_HOST_TEST
extern uint8_t __bss_end[];
#endif

void kheap_init_from_bootinfo(void) {
    bool     a20_ok = (g_boot_info.pad0 != 0);
    uint32_t ext_kb = g_boot_info.ext_ram_kb;

    /* Phase 9.1: Prefer BIOS INT 15h E820 largest usable RAM region (< 4 GB, below PCI MMIO) */
    if (a20_ok && g_boot_info.e820_entries > 0U &&
        g_boot_info.e820_base >= KHEAP_EXT_BASE &&
        g_boot_info.e820_size >= 262144U) {
        uintptr_t heap_base = (uintptr_t)g_boot_info.e820_base;
        uintptr_t reg_top   = heap_base + (uintptr_t)g_boot_info.e820_size;
        if (reg_top < heap_base || reg_top > (uintptr_t)KHEAP_MAX_32BIT_TOP) {
            reg_top = (uintptr_t)KHEAP_MAX_32BIT_TOP;
        }
#ifndef BF64_HOST_TEST
        uintptr_t k_end = ((uintptr_t)__bss_end + 4095U) & ~(uintptr_t)4095U;
        if (k_end > heap_base) heap_base = k_end;
#endif
        if (reg_top > heap_base + 65536U &&
            probe_ram_dword(heap_base) &&
            probe_ram_dword(reg_top - 16U)) {
            kheap_init((void *)heap_base, (uint32_t)(reg_top - heap_base), true);
            return;
        }
    }

    if (a20_ok && ext_kb >= 256U) {
        if (ext_kb > KHEAP_MAX_EXT_KB) ext_kb = KHEAP_MAX_EXT_KB;
        uint32_t ext_bytes = ext_kb * 1024U;
        uintptr_t heap_base = (uintptr_t)KHEAP_EXT_BASE;
#ifndef BF64_HOST_TEST
        uintptr_t k_end = ((uintptr_t)__bss_end + 4095U) & ~(uintptr_t)4095U;
        if (k_end > heap_base) heap_base = k_end;
#endif
        uintptr_t ext_top = (uintptr_t)KHEAP_EXT_BASE + ext_bytes;
        if (ext_top > heap_base + 65536U && probe_ram_dword(heap_base)) {
            if (!probe_ram_dword(ext_top - 16U)) {
                /* Possible 15-16 MB ISA memory hole: clamp safely below 15 MB */
                uint32_t safe_kb = (ext_kb > KHEAP_SAFE_LOW_KB) ? KHEAP_SAFE_LOW_KB : ext_kb;
                ext_top = (uintptr_t)KHEAP_EXT_BASE + safe_kb * 1024U;
            }
            if (ext_top > heap_base + 65536U && probe_ram_dword(ext_top - 16U)) {
                kheap_init((void *)heap_base, (uint32_t)(ext_top - heap_base), true);
                return;
            }
        }
    }

    /* Fallback heap for low-memory (< 1.25 MB) systems */
    kheap_init((void *)(uintptr_t)KHEAP_FALLBACK_BASE, KHEAP_FALLBACK_SIZE, false);
}

static HeapBlock *kheap_ptr_to_blk(void *ptr) {
    if (!ptr || !s_heap_base || !s_heap_head) return NULL;
    uint8_t *p = (uint8_t *)ptr;
    if (p < s_heap_base + KHEAP_HDR_SIZE || p >= s_heap_end) return NULL;
    if (((uintptr_t)p & (KHEAP_ALIGN - 1U)) != 0) return NULL;
    HeapBlock *blk = (HeapBlock *)(void *)(p - KHEAP_HDR_SIZE);
    return (blk->magic == KHEAP_MAGIC_USED) ? blk : NULL;
}

void *kalloc(uint32_t size, uint16_t owner_tid) {
    sched_lock();
    if (!s_heap_head) { sched_unlock(); return NULL; }
    uint32_t req = align_blk(size);
    if (req == 0) { sched_unlock(); return NULL; }

    HeapBlock *cur = s_heap_head;
    while (cur) {
        if (cur->magic == KHEAP_MAGIC_FREE && cur->size >= req) {
            uint32_t rem = cur->size - req;
            if (rem >= KHEAP_HDR_SIZE + KHEAP_ALIGN) {
                HeapBlock *split = (HeapBlock *)(void *)((uint8_t *)cur + KHEAP_HDR_SIZE + req);
                split->size      = rem - KHEAP_HDR_SIZE;
                split->next      = cur->next;
                split->magic     = KHEAP_MAGIC_FREE;
                split->owner_tid = 0;
                cur->size        = req;
                cur->next        = split;
            }
            cur->magic     = KHEAP_MAGIC_USED;
            cur->owner_tid = owner_tid;
            void *res = (void *)((uint8_t *)cur + KHEAP_HDR_SIZE);
            sched_unlock();
            return res;
        }
        cur = cur->next;
    }
    sched_unlock();
    return NULL;
}

void *kzalloc(uint32_t size, uint16_t owner_tid) {
    void *p = kalloc(size, owner_tid);
    if (p) k_memset(p, 0, size);
    return p;
}

void *krealloc(void *ptr, uint32_t new_size, uint16_t owner_tid) {
    if (!ptr) return kalloc(new_size, owner_tid);
    if (new_size == 0U) {
        kfree(ptr);
        return NULL;
    }

    sched_lock();
    HeapBlock *blk = kheap_ptr_to_blk(ptr);
    if (!blk) { sched_unlock(); return NULL; }
    uint32_t req = align_blk(new_size);
    if (req == 0U) { sched_unlock(); return NULL; }

    uint32_t old_size   = blk->size;
    uint16_t keep_owner = blk->owner_tid;

    /* Case A: Shrink in-place (split tail if large enough) */
    if (req <= old_size) {
        uint32_t rem = old_size - req;
        if (rem >= KHEAP_HDR_SIZE + KHEAP_ALIGN) {
            HeapBlock *split = (HeapBlock *)(void *)((uint8_t *)blk + KHEAP_HDR_SIZE + req);
            split->size      = rem - KHEAP_HDR_SIZE;
            split->next      = blk->next;
            split->magic     = KHEAP_MAGIC_FREE;
            split->owner_tid = 0;
            blk->size        = req;
            blk->next        = split;
            kheap_coalesce();
        }
        sched_unlock();
        return ptr;
    }

    /* Case B: Grow in-place by absorbing an adjacent free block */
    if (blk->next && blk->next->magic == KHEAP_MAGIC_FREE) {
        uint8_t *expected_next = (uint8_t *)blk + KHEAP_HDR_SIZE + blk->size;
        if ((uint8_t *)blk->next == expected_next) {
            uint32_t combined = blk->size + KHEAP_HDR_SIZE + blk->next->size;
            if (combined >= req) {
                blk->size = combined;
                blk->next = blk->next->next;
                uint32_t rem = combined - req;
                if (rem >= KHEAP_HDR_SIZE + KHEAP_ALIGN) {
                    HeapBlock *split = (HeapBlock *)(void *)((uint8_t *)blk + KHEAP_HDR_SIZE + req);
                    split->size      = rem - KHEAP_HDR_SIZE;
                    split->next      = blk->next;
                    split->magic     = KHEAP_MAGIC_FREE;
                    split->owner_tid = 0;
                    blk->size        = req;
                    blk->next        = split;
                }
                sched_unlock();
                return ptr;
            }
        }
    }
    sched_unlock();

    /* Case C: Allocate a new block, copy old payload, and free old block */
    void *np = kalloc(new_size, keep_owner);
    if (!np) return NULL; /* Original block remains intact on OOM */
    k_memcpy(np, ptr, old_size);
    kfree(ptr);
    return np;
}

void kfree(void *ptr) {
    if (!ptr) return;
    sched_lock();
    HeapBlock *blk = kheap_ptr_to_blk(ptr);
    if (blk) {
        blk->magic     = KHEAP_MAGIC_FREE;
        blk->owner_tid = 0;
        kheap_coalesce();
    }
    sched_unlock();
}

uint32_t kfree_by_owner(uint16_t owner_tid) {
    sched_lock();
    if (!s_heap_head) { sched_unlock(); return 0; }
    uint32_t freed = 0;
    HeapBlock *cur = s_heap_head;
    while (cur) {
        if (cur->magic == KHEAP_MAGIC_USED && cur->owner_tid == owner_tid) {
            freed         += cur->size;
            cur->magic     = KHEAP_MAGIC_FREE;
            cur->owner_tid = 0;
        }
        cur = cur->next;
    }
    if (freed > 0) kheap_coalesce();
    sched_unlock();
    return freed;
}

void kheap_set_owner(void *ptr, uint16_t owner_tid) {
    if (!ptr) return;
    sched_lock();
    HeapBlock *blk = kheap_ptr_to_blk(ptr);
    if (blk) blk->owner_tid = owner_tid;
    sched_unlock();
}

uint32_t kheap_owner_bytes(uint16_t owner_tid) {
    sched_lock();
    uint32_t sum = 0;
    HeapBlock *cur = s_heap_head;
    while (cur) {
        if (cur->magic == KHEAP_MAGIC_USED && cur->owner_tid == owner_tid) {
            sum += cur->size;
        }
        cur = cur->next;
    }
    sched_unlock();
    return sum;
}

void kheap_stats(KHeapStats *out) {
    if (!out) return;
    sched_lock();
    k_memset(out, 0, sizeof(*out));
    out->base_addr   = (uint32_t)(uintptr_t)s_heap_base;
    out->total_bytes = s_heap_total;
    out->is_extended = s_heap_ext ? 1U : 0U;

    HeapBlock *cur = s_heap_head;
    while (cur) {
        if (cur->magic == KHEAP_MAGIC_USED) {
            out->used_bytes += cur->size + KHEAP_HDR_SIZE;
            out->used_blocks++;
        } else if (cur->magic == KHEAP_MAGIC_FREE) {
            out->free_bytes += cur->size;
            if (cur->size > out->largest_free) out->largest_free = cur->size;
            out->free_blocks++;
        } else {
            break; /* Guard against corrupted chain */
        }
        cur = cur->next;
    }
    sched_unlock();
}
