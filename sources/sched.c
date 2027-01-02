#include "bf64.h"

/* =========================================================================
 * BF64 Atlas - 8259A PIC, PIT 250 Hz (4 ms), Stride (vruntime) Fair Scheduler
 * (16 TCBs, 32 KB dynamic stacks), TASKS/KILL/BG & SYSTEM Privilege
 * ========================================================================= */

typedef struct Task_s {
    uint16_t   tid;
    uint8_t    state;       /* TASK_FREE / TASK_READY / TASK_RUNNING / TASK_ZOMBIE / TASK_WAIT */
    uint8_t    priv;        /* PRIV_USER / PRIV_SYSTEM */
    uint8_t    priority;    /* 0=System/VT, 1=Normal, 2=Background */
    uint8_t    vt;          /* Virtual console 0..3 */
    uint8_t    quantum;     /* Ticks per time slice */
    uint8_t    slice_left;
    uint32_t   vruntime;    /* Weighted virtual runtime for Stride fair scheduling */
    uint32_t   stride;      /* Virtual runtime increment per tick (SCALE / weight) */
    uint32_t   wake_tick;   /* Timer wakeup tick when TASK_WAIT (0 = indefinite event sleep) */
    uint16_t   wait_tid;    /* Child TID being awaited when state == TASK_WAIT */
    uint16_t   parent_tid;  /* Synchronous parent TID (sched_run_child), 0 for detached/BG */
    uint16_t   alias_owner; /* Optional secondary heap owner TID (e.g. TID_USER_APP) */
    uint32_t   static_bytes;/* Loaded static code+bss footprint for TASKS reporting */
    char       name[16];
    uint32_t   esp;
    void      *stack_base;
    uint32_t   ticks_used;
    uint32_t   last_hb_tick;
    uint32_t   last_hb_cpu;
    uint32_t   hang_snooze_until;
    uint8_t    unresponsive;
    uint8_t    wd_paused;
    ExcContext exc_ctx;
} Task;

extern void irq0_stub(void);
extern void irq12_stub(void);
extern void irq_yield_stub(void);
#ifndef BF64_HOST_TEST
extern uint8_t __bss_end[];
#endif

volatile uint32_t g_ticks        = 0;
volatile uint32_t g_preempt_lock = 0;

static Task          s_tasks[MAX_TASKS];
static int           s_cur            = 0;
static uint16_t      s_next_tid       = 1;
static bool          s_sched_active   = false;
static bool          s_daemon_managed = false;
static volatile uint8_t s_os_exit_reason = OS_EXIT_NONE;
static task_entry_fn s_vt_entry       = NULL;
static bool          s_vt_started[VC_COUNT];

/* --- Preemption Critical Section Lock --- */

void sched_lock(void) {
#ifdef BF64_HOST_TEST
    g_preempt_lock++;
#else
    __asm__ volatile("incl %0" : "+m"(g_preempt_lock) :: "memory");
#endif
}

void sched_unlock(void) {
#ifdef BF64_HOST_TEST
    if (g_preempt_lock > 0) g_preempt_lock--;
#else
    __asm__ volatile("decl %0" : "+m"(g_preempt_lock) :: "memory");
#endif
}

bool sched_is_active(void) {
    return s_sched_active;
}

void sched_set_os_exit_reason(uint8_t reason) {
    s_os_exit_reason = reason;
}

uint8_t sched_get_os_exit_reason(void) {
    return s_os_exit_reason;
}

/* --- 8259A PIC & PIT Channel 0 (250 Hz = 4 ms) + PS/2 Mouse (IRQ 12) --- */

void pic_init_timer_100hz(void) {
#ifndef BF64_HOST_TEST
    __asm__ volatile("cli");

    /* ICW1: edge-triggered, cascade, ICW4 needed */
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    /* ICW2: Master -> INT 0x20..0x27, Slave -> INT 0x28..0x2F */
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    /* ICW3: Master IRQ2 has slave, Slave cascade ID = 2 */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    /* ICW4: 8086 mode */
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();

    /* Unmask IRQ0 (PIT timer) + IRQ2 (cascade) on Master, IRQ12 (PS/2 Mouse) on Slave */
    outb(0x21, 0xFA); io_wait();
    outb(0xA1, 0xEF); io_wait();

    /* PIT Channel 0: Mode 3 (square wave), 1193182 / SCHED_HZ (250 Hz = 4773 = 0x12A5) */
    uint16_t pit_div = (uint16_t)(1193182U / SCHED_HZ);
    outb(0x43, 0x36); io_wait();
    outb(0x40, (uint8_t)(pit_div & 0xFFU)); io_wait();
    outb(0x40, (uint8_t)((pit_div >> 8) & 0xFFU)); io_wait();

    idt_set_gate(0x20, (uint32_t)(uintptr_t)irq0_stub,      0x08, 0x8E);
    idt_set_gate(0x2C, (uint32_t)(uintptr_t)irq12_stub,     0x08, 0x8E);
    idt_set_gate(0x80, (uint32_t)(uintptr_t)irq_yield_stub, 0x08, 0x8E);
#endif
}

void pic_restore_bios(void) {
#ifndef BF64_HOST_TEST
    __asm__ volatile("cli");
    s_sched_active = false;

    /* Restore PIT Channel 0 to standard BIOS 18.2 Hz (divisor 65536 = 0x0000) */
    outb(0x43, 0x36); io_wait();
    outb(0x40, 0x00); io_wait();
    outb(0x40, 0x00); io_wait();

    /* Remap 8259A PIC back to BIOS default vectors (Master 0x08, Slave 0x70) */
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x08); io_wait();
    outb(0xA1, 0x70); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();

    /* Unmask standard BIOS IRQs and clear any pending EOIs */
    outb(0x21, 0x00); io_wait();
    outb(0xA1, 0x00); io_wait();
    outb(0x20, 0x20); io_wait();
    outb(0xA0, 0x20); io_wait();
#endif
}

/* --- Scheduler State & Accessors --- */

static void copy_name16(char dst[16], const char *src) {
    k_memset(dst, 0, 16);
    if (!src) return;
    for (int i = 0; i < 15 && src[i]; i++) dst[i] = src[i];
}

void sched_init(void) {
    k_memset(s_tasks, 0, sizeof(s_tasks));
    k_memset(s_vt_started, 0, sizeof(s_vt_started));
    g_ticks          = 0;
    g_preempt_lock   = 0;
    s_cur            = 0;
    s_next_tid       = 1;
    s_sched_active   = false;
    s_daemon_managed = false;
    s_os_exit_reason = OS_EXIT_NONE;
    s_vt_entry       = NULL;

    /* Slot 0: Main Kernel Task KERNEL.SYS (runs on boot stack 0x00090000, PRIV_KERNEL) */
    s_tasks[0].tid        = TID_KERNEL;
    s_tasks[0].state      = TASK_RUNNING;
    s_tasks[0].priv       = PRIV_KERNEL;
    s_tasks[0].priority   = 2;
    s_tasks[0].vt         = 0xFFU;
    s_tasks[0].quantum    = 1;
    s_tasks[0].slice_left = 1;
    copy_name16(s_tasks[0].name, BFFS_SYS_FILENAME);
    s_tasks[0].exc_ctx.tid = TID_KERNEL;
    copy_name16(s_tasks[0].exc_ctx.name, BFFS_SYS_FILENAME);
}

void sched_register_vt_launcher(task_entry_fn entry) {
    sched_lock();
    s_vt_entry = entry;
    k_memset(s_vt_started, 0, sizeof(s_vt_started));
    sched_unlock();
}

void sched_set_daemon_managed(bool managed) {
    sched_lock();
    s_daemon_managed = managed;
    sched_unlock();
}

bool sched_vt_has_term(uint8_t vt) {
    if (vt >= VC_COUNT) return false;
    sched_lock();
    bool alive = false;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].state != TASK_ZOMBIE &&
            s_tasks[i].priority == 0 && s_tasks[i].vt == vt) {
            alive = true;
            break;
        }
    }
    sched_unlock();
    return alive;
}

int sched_spawn_vt_term(uint8_t vt) {
    if (vt >= VC_COUNT || !s_vt_entry) return -1;
    static const char *const vt_names[VC_COUNT] = {
        "TERM#1", "TERM#2", "TERM#3", "TERM#4"
    };
    uint16_t caller_tid = s_tasks[s_cur].tid;
    int tid = sched_spawn(vt_names[vt], s_vt_entry, NULL, vt, 0U, 4U, PRIV_SYSTEM);
    if (tid >= 0) {
        sched_lock();
        s_vt_started[vt] = true;
        if (s_daemon_managed || caller_tid == TID_OS) {
            for (uint32_t i = 1; i < MAX_TASKS; i++) {
                if (s_tasks[i].state != TASK_FREE && s_tasks[i].tid == (uint16_t)tid) {
                    s_tasks[i].parent_tid = TID_OS;
                    break;
                }
            }
        }
        sched_unlock();
    }
    return tid;
}

bool sched_ensure_vt_task(uint8_t vt) {
    if (vt >= VC_COUNT || !s_vt_entry) return false;
    if (s_daemon_managed) return true;
    sched_lock();
    if (s_vt_started[vt]) {
        sched_unlock();
        return true;
    }
    s_vt_started[vt] = true;
    sched_unlock();

    if (sched_spawn_vt_term(vt) < 0) {
        sched_lock();
        s_vt_started[vt] = false;
        sched_unlock();
        return false;
    }
    return true;
}

uint16_t sched_current_tid(void) {
    return s_tasks[s_cur].tid;
}

uint8_t sched_current_vt(void) {
    return s_tasks[s_cur].vt;
}

uint8_t sched_current_priv(void) {
    return s_tasks[s_cur].priv;
}

void sched_set_current_priv(uint8_t priv) {
    if (s_tasks[s_cur].tid == TID_KERNEL) {
        /* Host tests switch TID 0 privilege explicitly; in runtime KERNEL stays KERN */
#ifdef BF64_HOST_TEST
        s_tasks[s_cur].priv = (priv >= PRIV_KERNEL) ? PRIV_KERNEL
                            : (priv == PRIV_SYSTEM) ? PRIV_SYSTEM : PRIV_USER;
#else
        (void)priv;
        s_tasks[s_cur].priv = PRIV_KERNEL;
#endif
        return;
    }
    s_tasks[s_cur].priv = (priv >= PRIV_SYSTEM) ? PRIV_SYSTEM : PRIV_USER;
}

ExcContext *sched_current_exc_ctx(void) {
    return &s_tasks[s_cur].exc_ctx;
}

void sched_heartbeat(void) {
    if (!s_sched_active) return;
    Task *t = &s_tasks[s_cur];
    t->last_hb_tick = g_ticks;
    t->last_hb_cpu  = t->ticks_used;
    t->unresponsive = 0U;
}

void sched_yield(void) {
    sched_heartbeat();
    if (!s_sched_active || g_preempt_lock > 0) return;
    if (s_cur != 0) {
        s_tasks[s_cur].vruntime += (s_tasks[s_cur].stride >> 1);
    }
#ifndef BF64_HOST_TEST
    __asm__ volatile("int $0x80");
#endif
}

static uint32_t sched_calc_stride(uint8_t priority) {
    /* Exact integer weights: prio 0 (System/VT)=6, prio 1 (FG App)=4, prio 2 (BG)=1 */
    uint32_t weight = (priority == 0U) ? 6U : ((priority == 1U) ? 4U : 1U);
    return SCHED_STRIDE_SCALE / weight;
}

static uint32_t sched_min_vruntime_locked(void) {
    bool found = false;
    uint32_t best = 0U;
    for (uint32_t i = 1U; i < MAX_TASKS; i++) {
        if (s_tasks[i].state == TASK_READY || s_tasks[i].state == TASK_RUNNING) {
            if (!found || (int32_t)(s_tasks[i].vruntime - best) < 0) {
                best = s_tasks[i].vruntime;
                found = true;
            }
        }
    }
    return best;
}

void sched_sleep_ticks(uint32_t ticks) {
    sched_heartbeat();
    if (!s_sched_active || g_preempt_lock > 0 || s_cur == 0) return;
    sched_lock();
    Task *cur = &s_tasks[s_cur];
    cur->wait_tid = 0U;
    if (ticks > 0U) {
        uint32_t wt = g_ticks + ticks;
        if (wt == 0U) wt = 1U;
        cur->wake_tick = wt;
    } else {
        cur->wake_tick = 0U;
    }
    cur->state = TASK_WAIT;
    sched_unlock();
#ifndef BF64_HOST_TEST
    __asm__ volatile("int $0x80");
#endif
}

void sched_wake_tid(uint16_t tid) {
    if (!s_sched_active || tid == 0U) return;
    sched_lock();
    uint32_t min_vr = sched_min_vruntime_locked();
    for (uint32_t i = 1U; i < MAX_TASKS; i++) {
        if (s_tasks[i].tid == tid && s_tasks[i].state == TASK_WAIT &&
            s_tasks[i].wait_tid == 0U && !s_tasks[i].wd_paused) {
            s_tasks[i].wake_tick = 0U;
            if ((int32_t)(s_tasks[i].vruntime - min_vr) < 0) {
                s_tasks[i].vruntime = min_vr;
            }
            s_tasks[i].state = TASK_READY;
            break;
        }
    }
    sched_unlock();
}

void sched_wake_vt(uint8_t vt) {
    if (!s_sched_active || vt >= VC_COUNT) return;
    sched_lock();
    uint32_t min_vr = sched_min_vruntime_locked();
    for (uint32_t i = 1U; i < MAX_TASKS; i++) {
        if (s_tasks[i].vt == vt && s_tasks[i].state == TASK_WAIT &&
            s_tasks[i].wait_tid == 0U && !s_tasks[i].wd_paused) {
            s_tasks[i].wake_tick = 0U;
            if ((int32_t)(s_tasks[i].vruntime - min_vr) < 0) {
                s_tasks[i].vruntime = min_vr;
            }
            s_tasks[i].state = TASK_READY;
        }
    }
    sched_unlock();
}

static void sched_wake_waiters_locked(uint16_t dead_tid) {
    if (dead_tid == 0) return;
    uint32_t min_vr = sched_min_vruntime_locked();
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state == TASK_WAIT && s_tasks[i].wait_tid == dead_tid) {
            s_tasks[i].wait_tid = 0;
            if ((int32_t)(s_tasks[i].vruntime - min_vr) < 0) {
                s_tasks[i].vruntime = min_vr;
            }
            s_tasks[i].state = TASK_READY;
        }
    }
}

static void sched_kill_children_locked(uint16_t parent_tid) {
    if (parent_tid == 0) return;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].state != TASK_ZOMBIE &&
            s_tasks[i].parent_tid == parent_tid) {
            uint16_t ctid = s_tasks[i].tid;
            s_tasks[i].state = TASK_ZOMBIE;
            sched_wake_waiters_locked(ctid);
            sched_kill_children_locked(ctid);
        }
    }
}

bool sched_tid_alive(uint16_t tid) {
    if (tid == 0) return true;
    sched_lock();
    bool alive = false;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].tid == tid &&
            s_tasks[i].state != TASK_FREE &&
            s_tasks[i].state != TASK_ZOMBIE) {
            alive = true;
            break;
        }
    }
    sched_unlock();
    return alive;
}

void sched_exit_current(void) {
    sched_lock();
    if (s_cur != 0) {
        uint16_t my_tid = s_tasks[s_cur].tid;
        if (s_tasks[s_cur].priority == 0 && s_tasks[s_cur].vt < VC_COUNT) {
            s_vt_started[s_tasks[s_cur].vt] = false;
        }
        s_tasks[s_cur].state = TASK_ZOMBIE;
        sched_kill_children_locked(my_tid);
        sched_wake_waiters_locked(my_tid);
    }
    sched_unlock();
    for (;;) {
        sched_yield();
#ifndef BF64_HOST_TEST
        __asm__ volatile("hlt");
#endif
    }
}

void sched_wait(uint16_t child_tid) {
    if (!s_sched_active || child_tid == 0) return;
    for (;;) {
        sched_lock();
        bool alive = false;
        for (uint32_t i = 1; i < MAX_TASKS; i++) {
            if (s_tasks[i].tid == child_tid &&
                s_tasks[i].state != TASK_FREE &&
                s_tasks[i].state != TASK_ZOMBIE) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            sched_unlock();
            sched_reap_zombies();
            return;
        }
        s_tasks[s_cur].wait_tid = child_tid;
        s_tasks[s_cur].state    = TASK_WAIT;
        sched_unlock();
        sched_yield();
    }
}

void sched_reap_zombies(void) {
    sched_lock();
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if ((int)i == s_cur) continue;
        if (s_tasks[i].state == TASK_ZOMBIE) {
            uint16_t tid   = s_tasks[i].tid;
            uint16_t alias = s_tasks[i].alias_owner;
            void *stk = s_tasks[i].stack_base;
            s_tasks[i].stack_base = NULL;
            k_memset(&s_tasks[i], 0, sizeof(Task));
            s_tasks[i].state = TASK_FREE;
            (void)kfree_by_owner(tid);
            /* Reclaim exclusive app-slot owner blocks (EDIT.SYS / BF64APP), never shared BF.SYS prog_ram */
            if ((alias == TID_EDIT_SYS || alias == TID_USER_APP) && alias != tid) {
                (void)kfree_by_owner(alias);
            }
            if (stk) kfree(stk);
        }
    }
    sched_unlock();
}

static bool tid_in_use_locked(uint16_t tid) {
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].tid == tid) return true;
    }
    return false;
}

int sched_spawn(const char *name, task_entry_fn entry, void *arg,
                uint8_t vt, uint8_t priority, uint8_t quantum, uint8_t priv) {
    if (!entry) return -1;
    sched_reap_zombies();
    sched_lock();

    int slot = -1;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state == TASK_FREE) {
            slot = (int)i;
            break;
        }
    }
    if (slot < 0) {
        sched_unlock();
        return -1;
    }

    uint16_t tid = 0;
    for (uint32_t tries = 0; tries < 65536U; tries++) {
        tid = s_next_tid++;
        if (s_next_tid < 5U) s_next_tid = 5U;
        if (!tid_in_use_locked(tid)) break;
    }

    /* Allocate 16 KB stack owned by kernel (reaped safely when zombie) */
    uint8_t *stk = (uint8_t *)kalloc(TASK_STACK_BYTES, TID_KERNEL);
    if (!stk) {
        sched_unlock();
        return -1;
    }

    Task *t = &s_tasks[slot];
    k_memset(t, 0, sizeof(Task));
    t->tid        = tid;
    t->state      = TASK_READY;
    t->priv       = (priv >= PRIV_SYSTEM) ? PRIV_SYSTEM : PRIV_USER;
    t->priority   = priority;
    t->vt         = (vt < VC_COUNT) ? vt : 0xFFU;
    (void)quantum;
    t->quantum    = 1U; /* Uniform 4 ms slice @ 250 Hz; Stride governs exact 6:4:1 share */
    t->slice_left = t->quantum;
    t->stride     = sched_calc_stride(priority);
    t->vruntime   = sched_min_vruntime_locked();
    t->last_hb_tick      = g_ticks;
    t->last_hb_cpu       = 0U;
    t->hang_snooze_until = 0U;
    t->unresponsive      = 0U;
    t->wd_paused         = 0U;
    t->stack_base = stk;
    copy_name16(t->name, name ? name : "TASK");
    t->exc_ctx.tid = tid;
    copy_name16(t->exc_ctx.name, t->name);

    /* Build initial iretd + popad + segment register frame at top of 16 KB stack */
    uint32_t *sp = (uint32_t *)(void *)(stk + TASK_STACK_BYTES);
    *(--sp) = (uint32_t)(uintptr_t)arg;                     /* arg0 for entry(arg) */
    *(--sp) = (uint32_t)(uintptr_t)sched_exit_current;      /* return address */
    *(--sp) = 0x00000202U;                                  /* EFLAGS (IF=1) */
    *(--sp) = 0x00000008U;                                  /* CS */
    *(--sp) = (uint32_t)(uintptr_t)entry;                   /* EIP */
    /* pushad: EAX, ECX, EDX, EBX, ESP_dummy, EBP, ESI, EDI */
    for (int r = 0; r < 8; r++) *(--sp) = 0;
    /* ds, es, fs, gs */
    *(--sp) = 0x10U;
    *(--sp) = 0x10U;
    *(--sp) = 0x10U;
    *(--sp) = 0x10U;

    t->esp = (uint32_t)(uintptr_t)sp;
    sched_unlock();
    return (int)tid;
}

void sched_set_task_mem(uint16_t tid, uint32_t static_bytes, uint16_t alias_owner) {
    sched_lock();
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].tid == tid) {
            s_tasks[i].static_bytes = static_bytes;
            s_tasks[i].alias_owner  = alias_owner;
            break;
        }
    }
    sched_unlock();
}

bool sched_run_child(const char *name, task_entry_fn entry, void *arg,
                     uint32_t static_bytes, uint16_t alias_owner) {
    if (!entry) return false;
    if (s_sched_active) {
        sched_lock();
        uint16_t parent = s_tasks[s_cur].tid;
        int tid = sched_spawn(name, entry, arg,
                              sched_current_vt(), 1U, 3U, sched_current_priv());
        if (tid < 0) {
            sched_unlock();
            vga_shell_puts("error: task table full or out of memory\n");
            return false;
        }
        for (uint32_t i = 1; i < MAX_TASKS; i++) {
            if (s_tasks[i].state != TASK_FREE && s_tasks[i].tid == (uint16_t)tid) {
                s_tasks[i].parent_tid   = parent;
                s_tasks[i].static_bytes = static_bytes;
                s_tasks[i].alias_owner  = alias_owner;
                break;
            }
        }
        sched_unlock();
        kbd_flush();
        sched_wait((uint16_t)tid);
        kbd_flush();
        return true;
    }
    kbd_flush();
    entry(arg);
    kbd_flush();
    return true;
}

int sched_kill(uint16_t tid) {
    uint8_t cpriv = sched_current_priv();
    bool is_sys   = (cpriv >= PRIV_SYSTEM);
    /* KERNEL.SYS (TID 0, PRIV_KERNEL) is strictly protected even from SYSTEM */
    if (tid == TID_KERNEL) {
        return -2;
    }
    if (tid == sched_current_tid()) {
        if (!is_sys) return -3;
#ifndef BF64_HOST_TEST
        vga_shell_puts("terminating current task TID=");
        vga_shell_put_u32(tid);
        vga_shell_putchar('\n');
        sched_exit_current();
#endif
        return 0;
    }

    sched_lock();
    int found = -1;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].state != TASK_ZOMBIE &&
            s_tasks[i].tid == tid) {
            found = (int)i;
            break;
        }
    }
    if (found < 0) {
        sched_unlock();
        return -1; /* Not found */
    }
    if (s_tasks[found].priv >= PRIV_KERNEL) {
        sched_unlock();
        return -2;
    }
    if ((s_tasks[found].priv >= PRIV_SYSTEM || s_tasks[found].priority == 0) && !is_sys) {
        sched_unlock();
        return -4; /* Access denied */
    }
    if (s_tasks[found].tid == TID_OS) {
        s_os_exit_reason = OS_EXIT_KILLED;
    }
    if (s_tasks[found].priority == 0 && s_tasks[found].vt < VC_COUNT) {
        s_vt_started[s_tasks[found].vt] = false;
    }
    s_tasks[found].state = TASK_ZOMBIE;
    sched_kill_children_locked(tid);
    sched_wake_waiters_locked(tid);
    sched_unlock();
#ifndef BF64_HOST_TEST
    if (vga_gfx_is_active() && vga_gfx_owner_tid() == tid) vga_gfx_leave();
#endif
    sched_reap_zombies();
    return 0;
}

static int pick_next_slot(bool allow_idle) {
    int best_idx = -1;
    uint32_t best_vr = 0U;
    for (uint32_t off = 1; off <= MAX_TASKS; off++) {
        int idx = (int)((s_cur + off) % MAX_TASKS);
        if (idx == 0) continue;
        if (s_tasks[idx].state == TASK_READY) {
            if (best_idx < 0 || (int32_t)(s_tasks[idx].vruntime - best_vr) < 0) {
                best_idx = idx;
                best_vr  = s_tasks[idx].vruntime;
            }
        }
    }
    if (best_idx >= 0) return best_idx;
    if (s_cur != 0 && s_tasks[s_cur].state == TASK_RUNNING) return s_cur;
    return allow_idle ? 0 : s_cur;
}

static uint32_t do_switch(uint32_t cur_esp, bool allow_idle) {
    s_tasks[s_cur].esp = cur_esp;
    if (s_tasks[s_cur].state == TASK_RUNNING) {
        s_tasks[s_cur].state = TASK_READY;
    }

    int nxt = pick_next_slot(allow_idle);
    s_cur = nxt;
    s_tasks[s_cur].state      = TASK_RUNNING;
    s_tasks[s_cur].slice_left = s_tasks[s_cur].quantum;
    return s_tasks[s_cur].esp;
}

uint32_t sched_irq0_tick(uint32_t cur_esp) {
    g_ticks++;

    /* Wake timer-sleeping tasks whose wake_tick has arrived */
    uint32_t min_vr = sched_min_vruntime_locked();
    for (uint32_t i = 1U; i < MAX_TASKS; i++) {
        Task *wt = &s_tasks[i];
        if (wt->state == TASK_WAIT && wt->wait_tid == 0U &&
            wt->wake_tick != 0U && !wt->wd_paused &&
            (int32_t)(g_ticks - wt->wake_tick) >= 0) {
            wt->wake_tick = 0U;
            if ((int32_t)(wt->vruntime - min_vr) < 0) {
                wt->vruntime = min_vr;
            }
            wt->state = TASK_READY;
        }
    }

    Task *cur = &s_tasks[s_cur];
    cur->ticks_used++;
    if (s_cur != 0) {
        cur->vruntime += (cur->stride ? cur->stride : SCHED_STRIDE_SCALE);
    }

    /* OS Watchdog: flag user task burning CPU >= 5s without heartbeat */
    if (s_sched_active && cur->tid > TID_OS && cur->priv == PRIV_USER &&
        cur->state == TASK_RUNNING && !cur->wd_paused && !cur->unresponsive) {
        if ((g_ticks - cur->last_hb_tick) >= SCHED_HANG_TICKS &&
            (cur->ticks_used - cur->last_hb_cpu) >= SCHED_HANG_BUSY_TICKS &&
            g_ticks >= cur->hang_snooze_until) {
            cur->unresponsive = 1U;
        }
    }

    /* Poll keyboard on timer tick when unlocked so Alt+F1..F4 stays instant */
    if (s_sched_active && g_preempt_lock == 0) {
        kbd_poll_once();
    }

    if (!s_sched_active || g_preempt_lock > 0) {
        return cur_esp;
    }

    if (s_tasks[s_cur].state == TASK_RUNNING && s_tasks[s_cur].slice_left > 1) {
        s_tasks[s_cur].slice_left--;
        return cur_esp;
    }
    return do_switch(cur_esp, true);
}

uint16_t sched_find_unresponsive_vt(uint8_t vt) {
    for (uint32_t i = 1U; i < MAX_TASKS; i++) {
        const Task *t = &s_tasks[i];
        if (t->state == TASK_FREE || t->state == TASK_ZOMBIE) continue;
        if (t->tid <= TID_OS || t->priv != PRIV_USER) continue;
        if (t->unresponsive && !t->wd_paused && t->vt == vt) return t->tid;
    }
    return 0U;
}

#ifndef BF64_HOST_TEST
static bool sched_show_not_responding_tui(const Task *t, uint32_t mem_kb, uint32_t hang_sec) {
    vga_cursor_enable(false);
    vga_fill_rect(0, 0, 24, 79, ' ', 0x1F);
    vga_fill_rect(0, 0, 0, 79, ' ', 0x70);
    vga_print_center(0, "BF64 ATLAS - APPLICATION NOT RESPONDING", 0x70);

    char line[80];
    int p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Program   : ");
    pak_sb_append(line, &p, (int)sizeof(line), t->name[0] ? t->name : "Task");
    pak_sb_append(line, &p, (int)sizeof(line), " (TID ");
    pak_sb_u32(line, &p, (int)sizeof(line), t->tid);
    pak_sb_append(line, &p, (int)sizeof(line), ", VT");
    pak_sb_u32(line, &p, (int)sizeof(line), (uint32_t)t->vt + 1U);
    pak_sb_append(line, &p, (int)sizeof(line), ")   |   ");
    pak_sb_append(line, &p, (int)sizeof(line), BF64_VER_FULL);
    vga_print_at(2, 2, line, 0x1E);

    vga_fill_rect(4, 2, 4, 77, (char)0xC4, 0x1B);
    vga_print_at(5, 2, "WATCHDOG DETAILS:", 0x1B);

    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Status    : No response for ");
    pak_sb_u32(line, &p, (int)sizeof(line), hang_sec);
    pak_sb_append(line, &p, (int)sizeof(line), "s (CPU ticks: ");
    pak_sb_u32(line, &p, (int)sizeof(line), t->ticks_used);
    pak_sb_char(line, &p, (int)sizeof(line), ')');
    vga_print_at(7, 4, line, 0x1F);

    p = 0; line[0] = 0;
    pak_sb_append(line, &p, (int)sizeof(line), "Memory    : ");
    pak_sb_u32(line, &p, (int)sizeof(line), mem_kb);
    pak_sb_append(line, &p, (int)sizeof(line), " KB (will be reclaimed automatically if terminated)");
    vga_print_at(9, 4, line, 0x1F);

    vga_fill_rect(11, 2, 11, 77, (char)0xC4, 0x1B);
    vga_print_at(13, 2, "This program stopped responding to the operating system watchdog.", 0x1E);
    vga_print_at(14, 2, "You can terminate it safely or give it another 5 seconds to respond.", 0x1F);

    vga_print_at(17, 6, "[ ENTER / T ]  Terminate Program (reclaim memory & return to shell)", 0x70);
    vga_print_at(19, 6, "[  ESC  / W ]  Wait (+5 seconds and resume program)                ", 0x1F);

    vga_fill_rect(24, 0, 24, 79, ' ', 0x70);
    vga_print_center(24, "Press T/ENTER to Terminate  |  Press W/ESC to Wait (+5s)", 0x70);

    kbd_flush();
    for (;;) {
        uint16_t k = kbd_getkey();
        if (k == KEY_ENTER || k == 'T' || k == 't') return true;
        if (k == KEY_ESC   || k == 'W' || k == 'w') return false;
    }
}
#endif

bool sched_check_unresponsive(void) {
    if (!s_sched_active) return false;
    uint8_t avt = vga_active_vt();
    if (avt >= VC_COUNT) avt = 0U;

    sched_lock();
    uint16_t tid = sched_find_unresponsive_vt(avt);
    int slot = -1;
    if (tid != 0U) {
        for (uint32_t i = 1U; i < MAX_TASKS; i++) {
            if (s_tasks[i].tid == tid && s_tasks[i].state != TASK_FREE && s_tasks[i].state != TASK_ZOMBIE) {
                slot = (int)i;
                break;
            }
        }
    }
    if (slot < 0) {
        sched_unlock();
        return false;
    }

    /* Pause hung task while OS displays the Not Responding TUI */
    Task *t = &s_tasks[slot];
    t->wd_paused = 1U;
    uint8_t prev_state = t->state;
    if (t->state == TASK_RUNNING || t->state == TASK_READY) {
        t->state = TASK_WAIT;
    }
    uint32_t hang_sec = (g_ticks >= t->last_hb_tick) ? ((g_ticks - t->last_hb_tick) / SCHED_HZ) : 5U;
    if (hang_sec == 0U) hang_sec = 1U;
    uint32_t mem_bytes = kheap_owner_bytes(tid) + t->static_bytes + TASK_STACK_BYTES;
    if (t->alias_owner != 0U && t->alias_owner != tid) {
        mem_bytes += kheap_owner_bytes(t->alias_owner);
    }
    uint32_t mem_kb = (mem_bytes + 1023U) / 1024U;
    char tname[16];
    k_memcpy(tname, t->name, sizeof(tname));
    sched_unlock();

#ifdef BF64_HOST_TEST
    (void)prev_state; (void)hang_sec; (void)mem_kb; (void)tname;
    /* In host tests, terminate immediately so watchdog flow can be asserted */
    t->wd_paused = 0U;
    t->unresponsive = 0U;
    (void)sched_kill(tid);
    return true;
#else
    /* Temporarily target the active VT for modal display and keyboard input */
    uint8_t saved_vt = s_tasks[s_cur].vt;
    s_tasks[s_cur].vt = avt;

    uint8_t saved_gfx_mode = vga_gfx_suspend_for_modal();
    uint16_t *saved_scr = NULL;
    VConsole *vc = vga_get_vc(avt);
    int saved_r = 0, saved_c = 0;
    bool saved_cursor_on = false;
    bool saved_con_black = false;
    if (vc) {
        saved_r = vc->row;
        saved_c = vc->col;
        saved_cursor_on = vc->cursor_on;
        saved_con_black = vc->con_black;
        saved_scr = (uint16_t *)kalloc((uint32_t)sizeof(vc->buf), TID_KERNEL);
        if (saved_scr) k_memcpy(saved_scr, vc->buf, sizeof(vc->buf));
    }

    bool do_kill = sched_show_not_responding_tui(t, mem_kb, hang_sec);

    if (do_kill) {
        if (saved_scr) { kfree(saved_scr); saved_scr = NULL; }
        if (saved_gfx_mode != 0U) vga_gfx_discard_suspended();
        sched_lock();
        t->wd_paused = 0U;
        t->unresponsive = 0U;
        sched_unlock();
        (void)sched_kill(tid);
        vga_init_shell();
        vga_shell_puts("watchdog: terminated unresponsive program ");
        vga_shell_puts(tname);
        vga_shell_puts("\n");
    } else {
        if (saved_scr && vc) {
            sched_lock();
            k_memcpy(vc->buf, saved_scr, sizeof(vc->buf));
            vc->row = saved_r;
            vc->col = saved_c;
            vc->cursor_on = saved_cursor_on;
            vc->con_black = saved_con_black;
            sched_unlock();
            kfree(saved_scr);
            saved_scr = NULL;
        }
        if (saved_gfx_mode != 0U) {
            vga_gfx_resume_from_modal(saved_gfx_mode);
        } else {
            vga_switch_vt(avt);
        }
        sched_lock();
        if (t->tid == tid && t->state != TASK_FREE && t->state != TASK_ZOMBIE) {
            t->wd_paused = 0U;
            t->unresponsive = 0U;
            t->last_hb_tick = g_ticks;
            t->last_hb_cpu  = t->ticks_used;
            t->hang_snooze_until = g_ticks + SCHED_HANG_TICKS;
            t->state = (prev_state == TASK_WAIT) ? TASK_WAIT : TASK_READY;
        }
        sched_unlock();
    }

    s_tasks[s_cur].vt = saved_vt;
    return true;
#endif
}

uint32_t sched_yield_switch(uint32_t cur_esp) {
    if (!s_sched_active || g_preempt_lock > 0) {
        return cur_esp;
    }
    return do_switch(cur_esp, true);
}

void sched_start_multitasking(void) {
    s_sched_active = true;
    pic_init_timer_100hz();
#ifndef BF64_HOST_TEST
    __asm__ volatile("sti");
    for (;;) {
        sched_reap_zombies();
        if (s_daemon_managed && !sched_tid_alive(TID_OS)) {
            s_sched_active = false;
            sched_reap_zombies();
            return;
        }
        kbd_poll_once();
        __asm__ volatile("hlt");
    }
#endif
}

/* --- Shell Commands: TASKS (PS), KILL <tid>, BG <FILE.BF | DEMO> --- */

static void put_pad_str(const char *s, int w) {
    int len = (int)k_strlen(s);
    vga_shell_puts(s);
    while (len++ < w) vga_shell_putchar(' ');
}

uint32_t sched_snapshot(TaskSnap *out, uint32_t max_tasks, uint32_t *out_total_ticks) {
    if (!out || max_tasks == 0U) return 0U;
    sched_reap_zombies();
    uint32_t cnt = 0U;
    sched_lock();
    uint32_t child_stacks = 0;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].stack_base) {
            child_stacks += TASK_STACK_BYTES;
        }
    }
#ifdef BF64_HOST_TEST
    uint32_t kern_static = 64U * 1024U;
#else
    uint32_t kern_static = ((uint32_t)(uintptr_t)__bss_end > KERNEL_PHYS_ADDR)
                         ? ((uint32_t)(uintptr_t)__bss_end - KERNEL_PHYS_ADDR)
                         : (64U * 1024U);
#endif
    for (uint32_t i = 0; i < MAX_TASKS && cnt < max_tasks; i++) {
        if (s_tasks[i].state == TASK_FREE) continue;
        out[cnt].tid        = s_tasks[i].tid;
        out[cnt].state      = s_tasks[i].state;
        out[cnt].priv       = s_tasks[i].priv;
        out[cnt].vt         = s_tasks[i].vt;
        out[cnt].priority   = s_tasks[i].priority;
        out[cnt].pad        = 0;
        out[cnt].ticks_used = s_tasks[i].ticks_used;
        uint32_t b          = kheap_owner_bytes(s_tasks[i].tid);
        if (s_tasks[i].tid == TID_KERNEL) {
            b = (b > child_stacks) ? (b - child_stacks) : 0U;
            b += kern_static;
        } else {
            if (s_tasks[i].alias_owner != 0 && s_tasks[i].alias_owner != s_tasks[i].tid) {
                b += kheap_owner_bytes(s_tasks[i].alias_owner);
            }
            b += s_tasks[i].static_bytes;
            if (s_tasks[i].stack_base) b += TASK_STACK_BYTES;
        }
        out[cnt].mem_bytes = b;
        k_memcpy(out[cnt].name, s_tasks[i].name, 16);
        cnt++;
    }
    if (out_total_ticks) *out_total_ticks = g_ticks;
    sched_unlock();
    return cnt;
}

void cmd_tasks(void) {
    sched_reap_zombies();

    typedef struct {
        uint16_t tid;
        uint8_t  vt;
        uint8_t  priv;
        uint8_t  state;
        uint8_t  quantum;
        uint32_t ticks;
        uint32_t mem_kb;
        char     name[16];
    } TaskRowSnap;

    TaskRowSnap snap[MAX_TASKS];
    int cnt = 0;

    sched_lock();
    uint32_t child_stacks = 0;
    for (uint32_t i = 1; i < MAX_TASKS; i++) {
        if (s_tasks[i].state != TASK_FREE && s_tasks[i].stack_base) {
            child_stacks += TASK_STACK_BYTES;
        }
    }
#ifdef BF64_HOST_TEST
    uint32_t kern_static = 64U * 1024U;
#else
    uint32_t kern_static = ((uint32_t)(uintptr_t)__bss_end > KERNEL_PHYS_ADDR)
                         ? ((uint32_t)(uintptr_t)__bss_end - KERNEL_PHYS_ADDR)
                         : (64U * 1024U);
#endif
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        if (s_tasks[i].state == TASK_FREE) continue;
        snap[cnt].tid     = s_tasks[i].tid;
        snap[cnt].vt      = s_tasks[i].vt;
        snap[cnt].priv    = s_tasks[i].priv;
        snap[cnt].state   = s_tasks[i].state;
        snap[cnt].quantum = s_tasks[i].quantum;
        snap[cnt].ticks   = s_tasks[i].ticks_used;
        uint32_t b        = kheap_owner_bytes(s_tasks[i].tid);
        if (s_tasks[i].tid == TID_KERNEL) {
            b = (b > child_stacks) ? (b - child_stacks) : 0U;
            b += kern_static;
        } else {
            if (s_tasks[i].alias_owner != 0 && s_tasks[i].alias_owner != s_tasks[i].tid) {
                b += kheap_owner_bytes(s_tasks[i].alias_owner);
            }
            b += s_tasks[i].static_bytes;
            if (s_tasks[i].stack_base) b += TASK_STACK_BYTES;
        }
        snap[cnt].mem_kb  = (b + 1023U) / 1024U;
        k_memcpy(snap[cnt].name, s_tasks[i].name, 16);
        cnt++;
    }
    uint32_t ticks = g_ticks;
    uint8_t  avt   = vga_active_vt();
    sched_unlock();

    vga_shell_puts("TID  VT   NAME            PRIV  STATE   QTM  TICKS    MEM(KB)\n");
    for (int i = 0; i < cnt; i++) {
        vga_shell_put_u32_pad(snap[i].tid, 5);
        char vts[4] = { 'V', 'T', (char)('1' + (snap[i].vt < VC_COUNT ? snap[i].vt : 0)), 0 };
        put_pad_str((snap[i].tid == TID_KERNEL || snap[i].vt >= VC_COUNT) ? "-   " : vts, 5);
        put_pad_str(snap[i].name, 16);
        const char *pv = (snap[i].priv >= PRIV_KERNEL) ? "KERN"
                       : (snap[i].priv >= PRIV_SYSTEM) ? "SYS" : "USR";
        put_pad_str(pv, 6);
        const char *st = (snap[i].tid == TID_KERNEL)     ? "KERN"
                       : (snap[i].state == TASK_RUNNING) ? "RUN"
                       : (snap[i].state == TASK_READY)   ? "READY"
                       : (snap[i].state == TASK_WAIT)    ? "WAIT"
                       : "ZOMBIE";
        put_pad_str(st, 8);
        vga_shell_put_u32_pad(snap[i].quantum, 5);
        vga_shell_put_u32_pad(snap[i].ticks, 9);
        vga_shell_put_u32(snap[i].mem_kb);
        vga_shell_putchar('\n');
    }
    vga_shell_puts("Uptime: ");
    vga_shell_put_u32(ticks / SCHED_HZ);
    vga_shell_puts("s (");
    vga_shell_put_u32(ticks);
    vga_shell_puts(" ticks @ 250 Hz) | Active: VT");
    vga_shell_put_u32((uint32_t)avt + 1U);
    vga_shell_putchar('\n');
}

void cmd_kill(const char *arg) {
    arg = arg ? pak_skip_spaces(arg) : "";
    if (*arg < '0' || *arg > '9') {
        vga_shell_puts("usage: KILL <TID>\n");
        return;
    }
    uint32_t tid = 0;
    while (*arg >= '0' && *arg <= '9') {
        tid = tid * 10U + (uint32_t)(*arg - '0');
        if (tid > 65535U) break;
        arg++;
    }
    arg = pak_skip_spaces(arg);
    if (*arg != 0 || tid > 65535U) {
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    int rc = sched_kill((uint16_t)tid);
    if (rc == 0) {
        vga_shell_puts("killed TID=");
        vga_shell_put_u32(tid);
        vga_shell_putchar('\n');
    } else if (rc == -2) {
        vga_shell_puts("kill: cannot terminate " BFFS_SYS_FILENAME "\n");
    } else if (rc == -3) {
        vga_shell_puts("kill: cannot terminate active shell task\n");
    } else if (rc == -4) {
        vga_shell_puts("kill: permission denied (system task)\n");
    } else {
        vga_shell_puts("kill: task not found\n");
    }
}

static void bg_demo_task(void *arg) {
    (void)arg;
    /* Allocate a small 4 KB block to visibly track memory & CPU ticks in TASKS */
    uint8_t *buf = (uint8_t *)kalloc(4096U, sched_current_tid());
    uint32_t counter = 0;
    for (;;) {
        if (buf) buf[counter & 4095U] = (uint8_t)counter;
        counter++;
        /* Burn a tiny loop then yield so CPU ticks visibly accumulate without starving */
        for (volatile uint32_t i = 0; i < 80000U; i++) {}
        sched_yield();
    }
}

void cmd_bg(const char *arg) {
    arg = arg ? pak_skip_spaces(arg) : "";
    if (*arg == 0) {
        vga_shell_puts("usage: BG <FILE.BF | DEMO>\n");
        return;
    }
    if (k_strcasecmp(arg, "DEMO") == 0) {
        int tid = sched_spawn("BG_DEMO", bg_demo_task, NULL,
                              sched_current_vt(), 2, 2, sched_current_priv());
        if (tid < 0) {
            vga_shell_puts("error: out of task slots or memory\n");
            return;
        }
        vga_shell_puts("started background task TID=");
        vga_shell_put_u32((uint32_t)tid);
        vga_shell_puts(" (BG_DEMO)\n");
        return;
    }
    (void)fs_bg_launch_bf(arg);
}
