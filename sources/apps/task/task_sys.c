#include "../../bf64.h"

/* =========================================================================
 * BF64 Atlas - Real-Time TUI & CLI Task Manager (C:\TOOL\TASK.SYS)
 *   - Relocatable SYS1 module (load_addr = 0, R_386_32)
 *   - CLI: `TASK LIST` / `TASK LS` prints snapshot table and exits
 *   - TUI: `TASK` shows live CPU% & RAM/Heap gauges, per-task CPU%/MEM,
 *          and allows terminating tasks via Del / K
 * ========================================================================= */

const SysBinHeader g_sys_hdr __attribute__((section(".sys_hdr"), used)) = {
    SYS1_MAGIC,
    SYS1_ABI_VER,
    "TASK.SYS",
    0, /* R_386_32 relocatable */
    0,
    0,
    0,
    0,
    0
};

#define TM_VIEW_TOP  7
#define TM_VIEW_ROWS 14
#define TM_REFRESH_TICKS (SCHED_HZ / 2U) /* ~500 ms @ 250 Hz PIT */

static const OsHostApi    *s_host;
static const TuiPakApi    *s_tui;
static const VgaPakApi    *s_vga;
static const KbdPakApi    *s_kbd;
static const MousePakApi  *s_mouse;
static const MemStrPakApi *s_ms;
static const KHeapPakApi  *s_heap;

static const char *tm_state_str(uint8_t st) {
    if (st == TASK_RUNNING) return "RUN  ";
    if (st == TASK_READY)   return "READY";
    if (st == TASK_WAIT)    return "WAIT ";
    if (st == TASK_ZOMBIE)  return "ZOMB ";
    return "FREE ";
}

static const char *tm_priv_str(uint8_t priv) {
    if (priv >= PRIV_KERNEL) return "KERN";
    if (priv >= PRIV_SYSTEM) return "SYS ";
    return "USR ";
}

static void tm_pad_append(char *dst, int *pos, int max, const char *s, int width) {
    int n = 0;
    while (s[n] && n < width) { s_ms->sb_char(dst, pos, max, s[n]); n++; }
    while (n < width) { s_ms->sb_char(dst, pos, max, ' '); n++; }
}

static void tm_u32_pad_append(char *dst, int *pos, int max, uint32_t v, int width) {
    char tmp[16];
    s_ms->u32_to_str(v, tmp);
    tm_pad_append(dst, pos, max, tmp, width);
}

static void tm_pad_to_80(char line[81], int pos) {
    while (pos < 80) line[pos++] = ' ';
    line[80] = 0;
}

static void tm_draw_chrome(void) {
    s_tui->draw_base("BF64 Atlas - Task Manager",
                     "UP/DOWN=Select   DEL/K=End Task   R=Refresh   ESC/Q=Exit");
    s_vga->fill_rect(2, 0, 3, 79, ' ', 0x1F);
    s_vga->fill_rect(4, 0, 4, 79, (char)0xC4, SM_TEXT);
    s_vga->fill_rect(5, 0, 5, 79, ' ', 0x17);
    s_vga->print_at(5, 1, "TID   VT    PRIV   STATE   CPU%   MEM(KB)   NAME", 0x17);
    s_vga->fill_rect(6, 0, 6, 79, (char)0xC4, SM_TEXT);
    s_vga->fill_rect(22, 0, 22, 79, (char)0xC4, SM_TEXT);
    s_vga->cursor_enable(false);
}

static void tm_draw_gauge(int row, const char *label, uint32_t pct, const char *right_text) {
    if (pct > 100U) pct = 100U;
    char lbuf[13];
    int lp = 0; lbuf[0] = 0;
    s_ms->sb_append(lbuf, &lp, (int)sizeof(lbuf), "  ");
    tm_pad_append(lbuf, &lp, (int)sizeof(lbuf), label, 10);
    s_vga->print_at(row, 0, lbuf, 0x1E);

    char bar[35];
    bar[0] = '[';
    uint32_t fill = (pct * 30U + 50U) / 100U;
    if (fill > 30U) fill = 30U;
    for (uint32_t i = 0; i < 30U; i++) {
        bar[1 + i] = (i < fill) ? (char)0xDB : (char)0xB0;
    }
    bar[31] = ']';
    bar[32] = ' ';
    bar[33] = ' ';
    bar[34] = 0;
    uint8_t battr = (pct >= 85U) ? 0x1C : ((pct >= 60U) ? 0x1E : 0x1A);
    s_vga->print_at(row, 12, bar, battr);

    char rbuf[35];
    int rp = 0; rbuf[0] = 0;
    tm_pad_append(rbuf, &rp, (int)sizeof(rbuf), right_text, 34);
    s_vga->print_at(row, 46, rbuf, 0x1F);
}

static void tm_print_cli(void) {
    TaskSnap snap[MAX_TASKS];
    uint32_t tot_ticks = 0U;
    uint32_t cnt = s_host->sched_snapshot ? s_host->sched_snapshot(snap, MAX_TASKS, &tot_ticks) : 0U;

    s_vga->shell_puts("TID  VT   PRIV  STATE  CPU%  MEM(KB)  NAME\n");
    for (uint32_t i = 0; i < cnt; i++) {
        char line[80];
        int p = 0; line[0] = 0;
        tm_u32_pad_append(line, &p, (int)sizeof(line), snap[i].tid, 5);
        char vt[5];
        if (snap[i].tid == TID_KERNEL || snap[i].vt >= VC_COUNT) {
            vt[0] = '-'; vt[1] = 0;
        } else {
            vt[0] = 'V'; vt[1] = 'T'; vt[2] = (char)('1' + snap[i].vt); vt[3] = 0;
        }
        tm_pad_append(line, &p, (int)sizeof(line), vt, 5);
        tm_pad_append(line, &p, (int)sizeof(line), tm_priv_str(snap[i].priv), 6);
        tm_pad_append(line, &p, (int)sizeof(line), tm_state_str(snap[i].state), 7);
        uint32_t cpu = (tot_ticks > 0U) ? ((snap[i].ticks_used * 100U) / tot_ticks) : 0U;
        if (cpu > 100U) cpu = 100U;
        tm_u32_pad_append(line, &p, (int)sizeof(line), cpu, 6);
        tm_u32_pad_append(line, &p, (int)sizeof(line), (snap[i].mem_bytes + 1023U) / 1024U, 9);
        s_ms->sb_append(line, &p, (int)sizeof(line), snap[i].name);
        s_ms->sb_char(line, &p, (int)sizeof(line), '\n');
        s_vga->shell_puts(line);
    }

    KHeapStats hs;
    s_heap->stats(&hs);
    uint32_t h_used_kb = hs.used_bytes >> 10;
    uint32_t h_tot_kb  = hs.total_bytes >> 10;
    char sum[80];
    int sp = 0; sum[0] = 0;
    s_ms->sb_append(sum, &sp, (int)sizeof(sum), "Tasks: ");
    s_ms->sb_u32(sum, &sp, (int)sizeof(sum), cnt);
    s_ms->sb_append(sum, &sp, (int)sizeof(sum), " | Heap: ");
    if (h_tot_kb >= 16384U) {
        if (h_used_kb >= 16384U) {
            s_ms->sb_u32(sum, &sp, (int)sizeof(sum), h_used_kb >> 10);
            s_ms->sb_append(sum, &sp, (int)sizeof(sum), " MB/");
        } else {
            s_ms->sb_u32(sum, &sp, (int)sizeof(sum), h_used_kb);
            s_ms->sb_append(sum, &sp, (int)sizeof(sum), " KB/");
        }
        s_ms->sb_u32(sum, &sp, (int)sizeof(sum), h_tot_kb >> 10);
        s_ms->sb_append(sum, &sp, (int)sizeof(sum), " MB | Uptime: ");
    } else {
        s_ms->sb_u32(sum, &sp, (int)sizeof(sum), h_used_kb);
        s_ms->sb_char(sum, &sp, (int)sizeof(sum), '/');
        s_ms->sb_u32(sum, &sp, (int)sizeof(sum), h_tot_kb);
        s_ms->sb_append(sum, &sp, (int)sizeof(sum), " KB | Uptime: ");
    }
    s_ms->sb_u32(sum, &sp, (int)sizeof(sum), tot_ticks / SCHED_HZ);
    s_ms->sb_append(sum, &sp, (int)sizeof(sum), "s\n");
    s_vga->shell_puts(sum);
}

static void tm_draw_body(const TaskSnap *snap, uint32_t cnt, const uint32_t *cpu_pct,
                         uint32_t total_cpu_pct, uint32_t tot_ticks, int sel, const char *status) {
    KHeapStats hs;
    s_heap->stats(&hs);
    uint32_t h_used_kb = hs.used_bytes >> 10;
    uint32_t h_tot_kb  = hs.total_bytes >> 10;
    uint32_t ram_pct   = 0U;
    if (h_tot_kb > 0U) {
        if (h_tot_kb >= 100000U) {
            uint32_t step = h_tot_kb / 100U;
            ram_pct = step ? (h_used_kb / step) : 0U;
        } else {
            ram_pct = (h_used_kb * 100U) / h_tot_kb;
        }
        if (ram_pct > 100U) ram_pct = 100U;
    }

    char cpu_r[34];
    int cp = 0; cpu_r[0] = 0;
    s_ms->sb_u32(cpu_r, &cp, (int)sizeof(cpu_r), total_cpu_pct);
    s_ms->sb_append(cpu_r, &cp, (int)sizeof(cpu_r), "%  (Up ");
    s_ms->sb_u32(cpu_r, &cp, (int)sizeof(cpu_r), tot_ticks / SCHED_HZ);
    s_ms->sb_append(cpu_r, &cp, (int)sizeof(cpu_r), "s)");
    tm_draw_gauge(2, "CPU Load:", total_cpu_pct, cpu_r);

    char ram_r[34];
    int rp = 0; ram_r[0] = 0;
    s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), ram_pct);
    s_ms->sb_append(ram_r, &rp, (int)sizeof(ram_r), "%  ");
    if (h_tot_kb >= 16384U) {
        if (h_used_kb >= 16384U) {
            s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), h_used_kb >> 10);
            s_ms->sb_append(ram_r, &rp, (int)sizeof(ram_r), "M/");
        } else {
            s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), h_used_kb);
            s_ms->sb_append(ram_r, &rp, (int)sizeof(ram_r), "K/");
        }
        s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), h_tot_kb >> 10);
        s_ms->sb_append(ram_r, &rp, (int)sizeof(ram_r), " MB");
    } else {
        s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), h_used_kb);
        s_ms->sb_char(ram_r, &rp, (int)sizeof(ram_r), '/');
        s_ms->sb_u32(ram_r, &rp, (int)sizeof(ram_r), h_tot_kb);
        s_ms->sb_append(ram_r, &rp, (int)sizeof(ram_r), " KB");
    }
    tm_draw_gauge(3, "RAM Heap:", ram_pct, ram_r);

    char blank[81];
    tm_pad_to_80(blank, 0);

    for (int i = 0; i < TM_VIEW_ROWS; i++) {
        int row = TM_VIEW_TOP + i;
        if (i >= (int)cnt) {
            s_vga->print_at(row, 0, blank, 0x1F);
            continue;
        }
        uint8_t attr = (i == sel) ? 0x70 : ((snap[i].priv >= PRIV_KERNEL) ? 0x1B : 0x1F);
        char line[81];
        int lp = 0; line[0] = 0;
        s_ms->sb_char(line, &lp, 81, ' ');
        tm_u32_pad_append(line, &lp, 81, snap[i].tid, 6);
        char vt[5];
        if (snap[i].tid == TID_KERNEL || snap[i].vt >= VC_COUNT) {
            vt[0] = '-'; vt[1] = 0;
        } else {
            vt[0] = 'V'; vt[1] = 'T'; vt[2] = (char)('1' + snap[i].vt); vt[3] = 0;
        }
        tm_pad_append(line, &lp, 81, vt, 6);
        tm_pad_append(line, &lp, 81, tm_priv_str(snap[i].priv), 7);
        tm_pad_append(line, &lp, 81, tm_state_str(snap[i].state), 8);
        tm_u32_pad_append(line, &lp, 81, cpu_pct[i], 7);
        tm_u32_pad_append(line, &lp, 81, (snap[i].mem_bytes + 1023U) / 1024U, 10);
        s_ms->sb_append(line, &lp, 81, snap[i].name);
        tm_pad_to_80(line, lp);
        s_vga->print_at(row, 0, line, attr);
    }

    char info[81];
    int ip = 0; info[0] = 0;
    s_ms->sb_append(info, &ip, 81, " Tasks: ");
    s_ms->sb_u32(info, &ip, 81, cnt);
    s_ms->sb_append(info, &ip, 81, "/");
    s_ms->sb_u32(info, &ip, 81, MAX_TASKS);
    if (s_host->fs_bg_cache_stats) {
        uint32_t bg_done = 0U, bg_q = 0U;
        s_host->fs_bg_cache_stats(&bg_done, &bg_q);
        s_ms->sb_append(info, &ip, 81, " | BG_CACHE: ");
        s_ms->sb_u32(info, &ip, 81, bg_done);
        s_ms->sb_append(info, &ip, 81, " done, ");
        s_ms->sb_u32(info, &ip, 81, bg_q);
        s_ms->sb_append(info, &ip, 81, " q");
    }
    if (status && status[0]) {
        s_ms->sb_append(info, &ip, 81, " | ");
        s_ms->sb_append(info, &ip, 81, status);
    }
    tm_pad_to_80(info, ip);
    s_vga->print_at(23, 0, info, 0x1E);
}

int sys_init(const OsHostApi *host, const char *args) {
    if (!host || host->abi_version != SYS1_ABI_VER || !host->pak_reg) return -1;
    s_host = host;
    s_tui  = (const TuiPakApi *)host->pak_reg->get("tui.pak");
    s_vga  = (const VgaPakApi *)host->pak_reg->get("vga.pak");
    s_kbd   = (const KbdPakApi *)host->pak_reg->get("kbd.pak");
    s_mouse = (const MousePakApi *)host->pak_reg->get("mouse.pak");
    s_ms    = (const MemStrPakApi *)host->pak_reg->get("memstr.pak");
    s_heap  = (const KHeapPakApi *)host->pak_reg->get("kheap.pak");
    if (!s_tui || !s_vga || !s_kbd || !s_ms || !s_heap) return -2;

    if (args) {
        const char *p = s_ms->skip_spaces(args);
        if (s_ms->strcasecmp(p, "LIST") == 0 || s_ms->strcasecmp(p, "LS") == 0) {
            tm_print_cli();
            return 0;
        }
    }

    TaskSnap cur[MAX_TASKS];
    TaskSnap prev[MAX_TASKS];
    uint32_t cpu_pct[MAX_TASKS];
    uint32_t prev_cnt = 0U, prev_tot = 0U;
    uint32_t cur_cnt = 0U, cur_tot = 0U;
    uint32_t total_cpu = 0U;
    int sel = 0;
    char status[48];
    status[0] = 0;

    if (s_host->sched_snapshot) {
        prev_cnt = s_host->sched_snapshot(prev, MAX_TASKS, &prev_tot);
        cur_cnt = prev_cnt;
        cur_tot = prev_tot;
        s_ms->memcpy(cur, prev, sizeof(cur));
    }
    for (uint32_t i = 0; i < MAX_TASKS; i++) cpu_pct[i] = 0U;

    bool mouse_on = (s_mouse && s_mouse->is_present && s_mouse->is_present());
    MouseState ms;
    s_ms->memset(&ms, 0, sizeof(ms));
    if (mouse_on) {
        s_mouse->set_bounds(640, 400);
        s_mouse->poll(&ms);
    }

    tm_draw_chrome();
    tm_draw_body(cur, cur_cnt, cpu_pct, total_cpu, cur_tot, sel, "Live (500ms)");
    uint32_t last_refresh = s_host->get_ticks ? s_host->get_ticks() : 0U;

    for (;;) {
        uint16_t k = KEY_NONE;
        bool got_key = false;
        if (s_host->kbd_try_getkey) {
            got_key = s_host->kbd_try_getkey(&k);
        } else {
            k = s_kbd->getkey();
            got_key = true;
        }

        bool need_chrome = false;
        bool need_redraw = false;
        if (mouse_on) {
            s_mouse->poll(&ms);
            if (ms.dx != 0 || ms.dy != 0) {
                s_vga->cursor_enable(true);
                s_vga->cursor_set(ms.y / 16, ms.x / 8);
            }
            if (ms.dz != 0 && cur_cnt > 0U) {
                sel -= (int)ms.dz;
                if (sel < 0) sel = 0;
                if (sel >= (int)cur_cnt) sel = (int)cur_cnt - 1;
                need_redraw = true;
            }
            if (ms.pressed & MOUSE_BTN_LEFT) {
                int mrow = ms.y / 16;
                if (mrow >= TM_VIEW_TOP && mrow < TM_VIEW_TOP + TM_VIEW_ROWS) {
                    int idx = mrow - TM_VIEW_TOP;
                    if (idx >= 0 && idx < (int)cur_cnt) {
                        sel = idx;
                        need_redraw = true;
                    }
                }
            }
        }
        if (got_key) {
            status[0] = 0;
            if (k == KEY_ESC || k == 'q' || k == 'Q' || k == 0x11) {
                break;
            } else if (k == KEY_F1) {
                const OsServiceApi *svc = s_host->os_svc_slot ? *s_host->os_svc_slot : NULL;
                if (svc && svc->exec_direct) {
                    (void)svc->exec_direct("HELP TASK");
                    s_kbd->flush();
                    need_chrome = true;
                    last_refresh = 0U;
                    need_redraw = true;
                }
            } else if (k == KEY_UP) {
                if (sel > 0) { sel--; need_redraw = true; }
            } else if (k == KEY_DOWN) {
                if (sel + 1 < (int)cur_cnt) { sel++; need_redraw = true; }
            } else if (k == 'r' || k == 'R') {
                last_refresh = 0U; /* Force immediate refresh */
            } else if ((k == KEY_DEL || k == 'k' || k == 'K') && cur_cnt > 0U && sel < (int)cur_cnt) {
                uint16_t target_tid = cur[sel].tid;
                if (target_tid == TID_KERNEL) {
                    s_tui->draw_dialog("Cannot Terminate");
                    s_tui->notice("KERNEL.SYS (TID 0) cannot be terminated.", SM_RED,
                                  "Press any key to continue.", SM_YEL);
                } else {
                    char msg[48];
                    int mp = 0; msg[0] = 0;
                    s_ms->sb_append(msg, &mp, (int)sizeof(msg), "Task: ");
                    s_ms->sb_append(msg, &mp, (int)sizeof(msg), cur[sel].name);
                    s_ms->sb_append(msg, &mp, (int)sizeof(msg), " (TID ");
                    s_ms->sb_u32(msg, &mp, (int)sizeof(msg), target_tid);
                    s_ms->sb_char(msg, &mp, (int)sizeof(msg), ')');
                    if (s_tui->confirm_window("BF64 Atlas - Task Manager", "End Task",
                                              msg,
                                              "Terminating a system task requires SYSTEM privilege.",
                                              "Terminate selected task? [Y/N]",
                                              "Y=End Task   N/ESC=Cancel")) {
                        int rc = s_host->sched_kill_tid ? s_host->sched_kill_tid(target_tid) : -1;
                        if (rc == 0) {
                            int sp = 0; status[0] = 0;
                            s_ms->sb_append(status, &sp, (int)sizeof(status), "Terminated TID ");
                            s_ms->sb_u32(status, &sp, (int)sizeof(status), target_tid);
                        } else if (rc == -2) {
                            s_tui->draw_dialog("Access Denied");
                            s_tui->notice("Permission denied (requires SYSTEM privilege).", SM_RED,
                                          "Use `SYSTEM TASK` to manage system tasks.", SM_YEL);
                        } else {
                            s_tui->draw_dialog("End Task Failed");
                            s_tui->notice("Task cannot be terminated or already exited.", SM_RED,
                                          "Press any key to continue.", SM_YEL);
                        }
                    }
                }
                need_chrome = true;
                last_refresh = 0U;
                need_redraw = true;
            }
        }

        uint32_t now = s_host->get_ticks ? s_host->get_ticks() : (last_refresh + TM_REFRESH_TICKS);
        if (last_refresh == 0U || (now - last_refresh) >= TM_REFRESH_TICKS) {
            last_refresh = now;
            if (s_host->sched_snapshot) {
                cur_cnt = s_host->sched_snapshot(cur, MAX_TASKS, &cur_tot);
                uint32_t dt = (cur_tot > prev_tot) ? (cur_tot - prev_tot) : 0U;
                uint32_t busy_ticks = 0U;
                for (uint32_t i = 0; i < cur_cnt; i++) {
                    uint32_t pt = 0U;
                    for (uint32_t j = 0; j < prev_cnt; j++) {
                        if (prev[j].tid == cur[i].tid) { pt = prev[j].ticks_used; break; }
                    }
                    uint32_t dtask = (cur[i].ticks_used > pt) ? (cur[i].ticks_used - pt) : 0U;
                    uint32_t pct = (dt > 0U) ? ((dtask * 100U) / dt) : 0U;
                    if (pct > 100U) pct = 100U;
                    cpu_pct[i] = pct;
                    if (cur[i].tid != TID_KERNEL) busy_ticks += dtask;
                }
                total_cpu = (dt > 0U) ? ((busy_ticks * 100U) / dt) : 0U;
                if (total_cpu > 100U) total_cpu = 100U;
                s_ms->memcpy(prev, cur, sizeof(prev));
                prev_cnt = cur_cnt;
                prev_tot = cur_tot;
                if (sel >= (int)cur_cnt) sel = (cur_cnt > 0U) ? (int)cur_cnt - 1 : 0;
                need_redraw = true;
            }
        }

        if (need_chrome) {
            if (mouse_on) {
                s_mouse->set_bounds(640, 400);
                s_mouse->poll(&ms);
            }
            tm_draw_chrome();
        }
        if (need_redraw) {
            tm_draw_body(cur, cur_cnt, cpu_pct, total_cpu, cur_tot, sel, status[0] ? status : "Live (500ms)");
        } else if (s_host->sched_sleep_ticks) {
            s_host->sched_sleep_ticks(4U);
        } else if (s_host->sched_yield) {
            s_host->sched_yield();
        }
    }

    s_vga->cursor_enable(true);
    s_host->vga_init_shell();
    return 0;
}
