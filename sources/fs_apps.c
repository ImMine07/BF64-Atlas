#include "fs_internal.h"

/* =========================================================================
 * BF64 Atlas b3.0 - C:\SYSTEM\APPS.DB Application Registry & Installer
 *   - Built-in C:\TOOL\*.SYS registration during Setup
 *   - APP LIST / APP INFO <NAME>
 *   - INSTALL <X:> (BF64APP disk) | INSTALL <PATH\APP.SYS> [NAME]
 *   - UNINSTALL <NAME> (respects SYS ownership, IN-USE, HW-RO/SW-RO)
 * ========================================================================= */

static bool apps_is_c_writable(const DriveInfo *di) {
    if (!di || !di->formatted || di->fs_type != FS_BFFS) {
        vga_shell_puts("error: device not found\n");
        return false;
    }
    if (di->hw_ro) {
        vga_shell_puts("error: disk is write-protected (HW-RO)\n");
        return false;
    }
    if (di->sw_ro && sched_current_priv() < PRIV_SYSTEM) {
        vga_shell_puts("error: volume is read-only (SW-RO)\n");
        return false;
    }
    return true;
}

static bool apps_db_load(const DriveInfo *di, AppDbFile *db) {
    k_memset(db, 0, sizeof(*db));
    db->magic   = APPS_DB_MAGIC;
    db->version = APPS_DB_VER;

    uint8_t dent[BFFS_DIR_ENT_SIZE];
    int sidx = bffs_find_entry_in(di, 0, BFFS_DIR_SYSTEM, "", false, NULL, dent);
    if (sidx < 0 || !(dent[1] & BFFS_ATTR_DIR)) return false;
    uint16_t sys_id = (uint16_t)(sidx + 1);

    uint8_t ent[BFFS_DIR_ENT_SIZE];
    int idx = bffs_find_entry_in(di, sys_id, "APPS", "DB", false, NULL, ent);
    if (idx < 0 || (ent[1] & BFFS_ATTR_DIR)) return false;

    uint32_t fsz = pak_rd32(ent + 0x08);
    if (fsz != (uint32_t)sizeof(AppDbFile)) return false;
    if (!bffs_read_file(di, ent, (uint8_t *)db, (uint32_t)sizeof(AppDbFile))) {
        k_memset(db, 0, sizeof(*db));
        db->magic   = APPS_DB_MAGIC;
        db->version = APPS_DB_VER;
        return false;
    }
    if (db->magic != APPS_DB_MAGIC || db->version != APPS_DB_VER) {
        k_memset(db, 0, sizeof(*db));
        db->magic   = APPS_DB_MAGIC;
        db->version = APPS_DB_VER;
        return false;
    }
    return true;
}

static bool apps_db_save(const DriveInfo *di, AppDbFile *db) {
    uint16_t sys_id = 0;
    if (!bffs_ensure_dir(di, 0, BFFS_DIR_SYSTEM, BFFS_ATTR_SYS, &sys_id)) return false;

    uint32_t cnt = 0;
    for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
        if (db->entries[i].used) cnt++;
    }
    db->magic    = APPS_DB_MAGIC;
    db->version  = APPS_DB_VER;
    db->count    = cnt;
    db->reserved = 0;

    bool ok = bffs_write_file_2part_in(di, sys_id, "APPS", "DB", BFFS_ATTR_SYS,
                                       (const uint8_t *)db, (uint32_t)sizeof(AppDbFile),
                                       NULL, 0, NULL, NULL);
    if (ok) fs_blk_flush(di->ata_idx);
    return ok;
}

static void copy_str_upper(char *dst, size_t max_sz, const char *src) {
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1U < max_sz) {
            dst[i] = k_toupper(src[i]);
            i++;
        }
    }
    dst[i] = 0;
}

static void copy_str_raw(char *dst, size_t max_sz, const char *src) {
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1U < max_sz) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static bool apps_db_upsert(AppDbFile *db, const char *name, const char *exec_path,
                           const char *ver, const char *assoc_ext,
                           uint8_t owner, uint8_t flags) {
    int slot = -1;
    for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
        if (db->entries[i].used) {
            if (k_strcasecmp(db->entries[i].app_name, name) == 0) {
                slot = (int)i;
                break;
            }
        } else if (slot < 0) {
            slot = (int)i;
        }
    }
    if (slot < 0) return false;
    AppDbEntry *e = &db->entries[slot];
    k_memset(e, 0, sizeof(*e));
    e->used  = 1;
    e->owner = owner;
    e->flags = flags;
    copy_str_upper(e->app_name,  sizeof(e->app_name),  name);
    copy_str_upper(e->exec_path, sizeof(e->exec_path), exec_path);
    copy_str_raw(e->version,     sizeof(e->version),   ver);
    copy_str_upper(e->assoc_ext, sizeof(e->assoc_ext), assoc_ext);
    return true;
}

bool fs_apps_register_builtins(const DriveInfo *di) {
    if (!di || di->fs_type != FS_BFFS) return false;
    uint16_t apps_dir = 0;
    (void)bffs_ensure_dir(di, 0, BFFS_DIR_APPS, 0, &apps_dir);

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) return false;
    bool existed = apps_db_load(di, db);
    AppDbFile *orig = NULL;
    if (existed) {
        orig = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
        if (orig) k_memcpy(orig, db, sizeof(AppDbFile));
    }

    static const struct {
        const char *name;
        const char *path;
        const char *assoc;
    } builtins[] = {
        { "BF",       "\\TOOL\\BF.SYS",       "BF"  },
        { "BASIC",    "\\TOOL\\BASIC.SYS",    "BAS" },
        { "HTML",     "\\TOOL\\HTML.SYS",     "HTM" },
        { "EDIT",     "\\TOOL\\EDIT.SYS",     "TXT" },
        { "FM",       "\\TOOL\\FM.SYS",       ""    },
        { "TASK",     "\\TOOL\\TASK.SYS",     ""    },
        { "HELP",     "\\TOOL\\HELP.SYS",     "HLP" },
        { "SETTINGS", "\\TOOL\\SETTINGS.SYS", ""    },
        { "FORMAT",   "\\TOOL\\FORMAT.SYS",   ""    },
        { "DEFRAG",   "\\TOOL\\DEFRAG.SYS",   ""    },
        { "CONVERT",  "\\TOOL\\CONVERT.SYS",  ""    }
    };

    for (uint32_t i = 0; i < (uint32_t)(sizeof(builtins) / sizeof(builtins[0])); i++) {
        (void)apps_db_upsert(db, builtins[i].name, builtins[i].path,
                             BF64_VERSION, builtins[i].assoc,
                             APP_OWNER_SYS, APP_FLAG_BUILTIN);
    }

    bool changed = (!existed || !orig || k_memcmp(orig, db, sizeof(AppDbFile)) != 0);
    if (orig) kfree(orig);

    bool ok = changed ? apps_db_save(di, db) : true;
    kfree(db);
    return ok;
}

uint32_t fs_apps_list_entries(void *out_entries, uint32_t max_entries) {
    if (!out_entries || max_entries == 0U) return 0U;
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) return 0U;

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) return 0U;
    sched_lock();
    bool loaded = apps_db_load(&di, db);
    sched_unlock();

    uint32_t cnt = 0;
    if (loaded) {
        AppDbEntry *dst = (AppDbEntry *)out_entries;
        for (uint32_t i = 0; i < APPS_DB_MAX && cnt < max_entries; i++) {
            if (db->entries[i].used) dst[cnt++] = db->entries[i];
        }
    }
    kfree(db);
    return cnt;
}

bool fs_apps_find_by_ext(const char *ext, char out_app_name[20]) {
    if (!ext || !ext[0] || !out_app_name) return false;
    out_app_name[0] = 0;
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) return false;
    sched_lock();
    bool loaded = apps_db_load(&di, db);
    sched_unlock();

    bool found = false;
    if (loaded) {
        for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
            if (db->entries[i].used && db->entries[i].assoc_ext[0] &&
                (k_strcasecmp(db->entries[i].assoc_ext, ext) == 0 ||
                 (k_strcasecmp(ext, "HTML") == 0 && k_strcasecmp(db->entries[i].assoc_ext, "HTM") == 0))) {
                copy_str_raw(out_app_name, 20U, db->entries[i].app_name);
                found = true;
                break;
            }
        }
    }
    kfree(db);
    return found;
}

bool fs_apps_lookup_exec(const char *app_name, char out_exec_path[48]) {
    if (!app_name || !app_name[0] || !out_exec_path) return false;
    out_exec_path[0] = 0;
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) return false;

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) return false;

    sched_lock();
    bool loaded = apps_db_load(&di, db);
    sched_unlock();

    bool found = false;
    if (loaded) {
        for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
            if (db->entries[i].used && k_strcasecmp(db->entries[i].app_name, app_name) == 0) {
                copy_str_raw(out_exec_path, 48U, db->entries[i].exec_path);
                found = (out_exec_path[0] != 0);
                break;
            }
        }
    }
    kfree(db);
    return found;
}

static bool apps_parse_tok(const char **pp, char *out, int max_len) {
    const char *p = pak_skip_spaces(*pp);
    if (!*p) return false;
    int n = 0;
    while (*p && *p != ' ' && *p != '\t') {
        if (n < max_len) out[n++] = *p;
        p++;
    }
    out[n] = 0;
    *pp = p;
    return n > 0;
}

static void apps_put_pad(const char *s, int width) {
    int len = (int)k_strlen(s);
    vga_shell_puts(s);
    while (len++ < width) vga_shell_putchar(' ');
}

static bool apps_resolve_c_path_parent(const DriveInfo *di, const char *exec_path,
                                       uint16_t *out_parent, char out_base[25], char out_ext[9]) {
    uint16_t cur = 0;
    const char *p = exec_path;
    if (p[0] && p[1] == ':') p += 2;
    while (*p == '\\' || *p == '/') p++;

    while (*p) {
        char seg[34];
        int n = 0;
        while (*p && *p != '\\' && *p != '/') {
            if (n < 33) seg[n++] = *p;
            p++;
        }
        seg[n] = 0;
        while (*p == '\\' || *p == '/') p++;
        if (n == 0) continue;

        if (*p == 0) {
            if (!fs_split_name_ext(seg, out_base, out_ext)) return false;
            *out_parent = cur;
            return true;
        }
        uint8_t dent[BFFS_DIR_ENT_SIZE];
        int didx = bffs_find_entry_in(di, cur, seg, "", false, NULL, dent);
        if (didx < 0 || !(dent[1] & BFFS_ATTR_DIR)) return false;
        cur = (uint16_t)(didx + 1);
    }
    return false;
}

void cmd_app(const char *arg) {
    DriveInfo di;
    if (!fs_probe_drive(0, &di) || !di.formatted || di.fs_type != FS_BFFS) {
        vga_shell_puts("error: device not found\n");
        return;
    }

    const char *p = arg ? pak_skip_spaces(arg) : "";
    char sub[24], name[24];
    sub[0] = 0; name[0] = 0;
    bool has_sub = apps_parse_tok(&p, sub, (int)sizeof(sub) - 1);

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) {
        vga_shell_puts("error: out of memory\n");
        return;
    }

    sched_lock();
    bool loaded = apps_db_load(&di, db);
    sched_unlock();
    if (!loaded) {
        kfree(db);
        vga_shell_puts("error: APPS.DB not found (run Setup Repair)\n");
        return;
    }

    if (!has_sub || k_strcasecmp(sub, "LIST") == 0) {
        vga_shell_puts("NAME            OWNER VER     EXT   PATH\n");
        for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
            const AppDbEntry *e = &db->entries[i];
            if (!e->used) continue;
            apps_put_pad(e->app_name, 16);
            apps_put_pad((e->owner == APP_OWNER_SYS) ? "SYS" : "USR", 6);
            apps_put_pad(e->version[0] ? e->version : "-", 8);
            apps_put_pad(e->assoc_ext[0] ? e->assoc_ext : "-", 6);
            vga_shell_puts(e->exec_path);
            vga_shell_putchar('\n');
        }
        kfree(db);
        return;
    }

    if (k_strcasecmp(sub, "INFO") == 0) {
        if (!apps_parse_tok(&p, name, (int)sizeof(name) - 1)) {
            kfree(db);
            vga_shell_puts("usage: APP INFO <NAME>\n");
            return;
        }
        const AppDbEntry *found = NULL;
        for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
            if (db->entries[i].used && k_strcasecmp(db->entries[i].app_name, name) == 0) {
                found = &db->entries[i];
                break;
            }
        }
        if (!found) {
            kfree(db);
            vga_shell_puts("error: app not found\n");
            return;
        }
        uint16_t par = 0;
        char b[25], ex[9];
        bool inuse = false;
        sched_lock();
        if (apps_resolve_c_path_parent(&di, found->exec_path, &par, b, ex)) {
            inuse = fs_inuse_check(0, par, b, ex);
        }
        sched_unlock();

        vga_shell_puts("Name    : "); vga_shell_puts(found->app_name);  vga_shell_putchar('\n');
        vga_shell_puts("Path    : C:"); vga_shell_puts(found->exec_path); vga_shell_putchar('\n');
        vga_shell_puts("Version : "); vga_shell_puts(found->version[0] ? found->version : "-"); vga_shell_putchar('\n');
        vga_shell_puts("Owner   : "); vga_shell_puts((found->owner == APP_OWNER_SYS) ? "SYS" : "USR"); vga_shell_putchar('\n');
        vga_shell_puts("Assoc   : "); vga_shell_puts(found->assoc_ext[0] ? found->assoc_ext : "(none)"); vga_shell_putchar('\n');
        vga_shell_puts("Flags   : "); vga_shell_puts((found->flags & APP_FLAG_BUILTIN) ? "BUILTIN" : "REMOVABLE"); vga_shell_putchar('\n');
        vga_shell_puts("Status  : "); vga_shell_puts(inuse ? "IN-USE" : "READY"); vga_shell_putchar('\n');
        kfree(db);
        return;
    }

    kfree(db);
    vga_shell_puts("usage: APP [LIST | INFO <NAME>]\n");
}

static void sanitize_app_name(const char *raw, char out[20]) {
    int j = 0;
    for (int i = 0; raw[i] && j < 16; i++) {
        char c = k_toupper(raw[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out[j++] = c;
        }
    }
    if (j == 0) { out[0] = 'A'; out[1] = 'P'; out[2] = 'P'; j = 3; }
    out[j] = 0;
}

void cmd_install(const char *arg) {
    DriveInfo cdi;
    if (!fs_probe_drive(0, &cdi) || !apps_is_c_writable(&cdi)) return;

    const char *p = arg ? pak_skip_spaces(arg) : "";
    char src_tok[64], custom_name[24];
    src_tok[0] = 0; custom_name[0] = 0;
    if (!apps_parse_tok(&p, src_tok, (int)sizeof(src_tok) - 1)) {
        vga_shell_puts("usage: INSTALL <X: | PATH\\APP.SYS> [NAME]\n");
        return;
    }
    (void)apps_parse_tok(&p, custom_name, (int)sizeof(custom_name) - 1);

    /* Case 1: INSTALL <X:> from external BF64APP floppy/disk */
    if (src_tok[0] && src_tok[1] == ':' && src_tok[2] == 0) {
        uint8_t sdev = 0;
        DriveInfo sdi;
        if (!fs_letter_to_dev_id(src_tok[0], &sdev) || !fs_probe_drive(sdev, &sdi) || !sdi.is_bf64app) {
            vga_shell_puts("error: not a BF64APP media\n");
            return;
        }
        uint8_t sec0[512];
        if (!fs_read_raw_sector(sdev, 0, sec0)) {
            vga_shell_puts("error: device not found\n");
            return;
        }
        Bf64AppHeader hdr;
        k_memcpy(&hdr, sec0, sizeof(hdr));
        hdr.title[31] = 0;
        if (k_memcmp(hdr.sig, BF64_APP_SIG, 8) != 0 || hdr.code_sectors == 0 || hdr.code_sectors > 256U) {
            vga_shell_puts("error: invalid BF64APP header\n");
            return;
        }

        char app_name[20];
        sanitize_app_name(custom_name[0] ? custom_name : hdr.title, app_name);
        uint32_t total_bytes = (1U + hdr.code_sectors) * 512U;
        uint8_t *buf = (uint8_t *)kalloc(total_bytes, TID_KERNEL);
        if (!buf) { vga_shell_puts("error: out of memory\n"); return; }

        k_memcpy(buf, sec0, 512);
        uint32_t done = 0;
        bool rok = true;
        while (done < hdr.code_sectors) {
            uint8_t ch = (hdr.code_sectors - done > 8U) ? 8 : (uint8_t)(hdr.code_sectors - done);
            if (!fs_blk_read(sdev, 1U + done, ch, buf + 512U + done * 512U)) { rok = false; break; }
            done += ch;
        }
        if (!rok) {
            kfree(buf);
            vga_shell_puts("error: device not found\n");
            return;
        }

        sched_lock();
        uint16_t apps_dir = 0, sub_dir = 0;
        bool wok = bffs_ensure_dir(&cdi, 0, BFFS_DIR_APPS, 0, &apps_dir) &&
                   bffs_ensure_dir(&cdi, apps_dir, app_name, 0, &sub_dir) &&
                   bffs_write_file_2part_in(&cdi, sub_dir, app_name, "APP", BFFS_ATTR_BF,
                                            buf, total_bytes, NULL, 0, NULL, NULL);
        if (wok) fs_blk_flush(0);
        sched_unlock();
        kfree(buf);

        if (!wok) {
            vga_shell_puts("error: disk full or write failed\n");
            return;
        }

        /* Install optional bundled PAK into C:\SYSTEM\PAK\ */
        if (hdr.extra_pak_lba > 0 && hdr.extra_pak_secs > 0 && hdr.extra_pak_secs <= 64U) {
            uint32_t pbytes = hdr.extra_pak_secs * 512U;
            uint8_t *pbuf = (uint8_t *)kalloc(pbytes, TID_KERNEL);
            if (pbuf) {
                uint32_t pd = 0;
                bool pok = true;
                while (pd < hdr.extra_pak_secs) {
                    uint8_t ch = (hdr.extra_pak_secs - pd > 8U) ? 8 : (uint8_t)(hdr.extra_pak_secs - pd);
                    if (!fs_blk_read(sdev, hdr.extra_pak_lba + pd, ch, pbuf + pd * 512U)) { pok = false; break; }
                    pd += ch;
                }
                if (pok) {
                    PakBinHeader ph;
                    k_memcpy(&ph, pbuf, sizeof(ph));
                    if (ph.magic == BF64_PAK_REG_MAGIC && ph.name[0]) {
                        char pb[25], pe[9];
                        if (fs_split_name_ext(ph.name, pb, pe)) {
                            uint32_t exact = ph.image_size;
                            if (ph.reloc_count > 0) exact = ph.reloc_off + ph.reloc_count * 4U;
                            if (exact <= pbytes) {
                                sched_lock();
                                uint16_t sys_id = 0, pak_id = 0;
                                if (bffs_ensure_dir(&cdi, 0, BFFS_DIR_SYSTEM, BFFS_ATTR_SYS, &sys_id) &&
                                    bffs_ensure_dir(&cdi, sys_id, BFFS_DIR_PAK, BFFS_ATTR_SYS, &pak_id)) {
                                    (void)bffs_write_file_2part_in(&cdi, pak_id, pb, pe, BFFS_ATTR_SYS,
                                                                   pbuf, exact, NULL, 0, NULL, NULL);
                                    fs_blk_flush(0);
                                }
                                sched_unlock();
                            }
                        }
                    }
                }
                kfree(pbuf);
            }
        }

        char epath[48];
        int ep = 0; epath[0] = 0;
        pak_sb_append(epath, &ep, (int)sizeof(epath), "\\APPS\\");
        pak_sb_append(epath, &ep, (int)sizeof(epath), app_name);
        pak_sb_char(epath, &ep, (int)sizeof(epath), '\\');
        pak_sb_append(epath, &ep, (int)sizeof(epath), app_name);
        pak_sb_append(epath, &ep, (int)sizeof(epath), ".APP");

        AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
        if (!db) { vga_shell_puts("error: out of memory\n"); return; }
        sched_lock();
        (void)apps_db_load(&cdi, db);
        bool reg_ok = apps_db_upsert(db, app_name, epath, "1.0", "", APP_OWNER_USR, APP_FLAG_REMOVABLE) &&
                      apps_db_save(&cdi, db);
        sched_unlock();
        kfree(db);

        if (!reg_ok) { vga_shell_puts("error: failed to update APPS.DB\n"); return; }
        vga_shell_puts("installed ");
        vga_shell_puts(app_name);
        vga_shell_puts(" -> C:");
        vga_shell_puts(epath);
        vga_shell_putchar('\n');
        return;
    }

    /* Case 2: INSTALL <PATH\APP.SYS> [NAME] */
    uint32_t max_sz = 131072U;
    uint8_t *buf = (uint8_t *)kalloc(max_sz, TID_KERNEL);
    if (!buf) { vga_shell_puts("error: out of memory\n"); return; }

    uint32_t fbytes = 0;
    int rrc = fs_read_raw_file(src_tok, buf, max_sz, &fbytes);
    if (rrc != BF64_OK) {
        kfree(buf);
        if (rrc == BF64_ERR_ACCESS) vga_shell_puts("error: permission denied\n");
        else if (rrc == BF64_ERR_IN_USE) vga_shell_puts("error: file is in use\n");
        else vga_shell_puts("error: file not found\n");
        return;
    }
    if (fbytes < (uint32_t)sizeof(SysBinHeader)) {
        kfree(buf);
        vga_shell_puts("error: invalid SYS1 binary\n");
        return;
    }
    SysBinHeader shdr;
    k_memcpy(&shdr, buf, sizeof(shdr));
    if (shdr.magic != SYS1_MAGIC || shdr.abi_version != SYS1_ABI_VER) {
        kfree(buf);
        vga_shell_puts("error: invalid SYS1 binary\n");
        return;
    }

    /* Derive default name from filename if [NAME] not specified */
    const char *fname = src_tok;
    for (const char *q = src_tok; *q; q++) {
        if (*q == '\\' || *q == '/' || *q == ':') fname = q + 1;
    }
    char fbase[25], fext[9];
    if (!fs_split_name_ext(fname, fbase, fext)) {
        kfree(buf);
        vga_shell_puts("error: invalid syntax\n");
        return;
    }
    char app_name[20];
    sanitize_app_name(custom_name[0] ? custom_name : fbase, app_name);

    sched_lock();
    uint16_t apps_dir = 0, sub_dir = 0;
    bool wok = bffs_ensure_dir(&cdi, 0, BFFS_DIR_APPS, 0, &apps_dir) &&
               bffs_ensure_dir(&cdi, apps_dir, app_name, 0, &sub_dir) &&
               bffs_write_file_2part_in(&cdi, sub_dir, app_name, "SYS", BFFS_ATTR_BF,
                                        buf, fbytes, NULL, 0, NULL, NULL);
    if (wok) fs_blk_flush(0);
    sched_unlock();
    kfree(buf);

    if (!wok) {
        vga_shell_puts("error: disk full or write failed\n");
        return;
    }

    char epath[48];
    int ep = 0; epath[0] = 0;
    pak_sb_append(epath, &ep, (int)sizeof(epath), "\\APPS\\");
    pak_sb_append(epath, &ep, (int)sizeof(epath), app_name);
    pak_sb_char(epath, &ep, (int)sizeof(epath), '\\');
    pak_sb_append(epath, &ep, (int)sizeof(epath), app_name);
    pak_sb_append(epath, &ep, (int)sizeof(epath), ".SYS");

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) { vga_shell_puts("error: out of memory\n"); return; }
    sched_lock();
    (void)apps_db_load(&cdi, db);
    bool reg_ok = apps_db_upsert(db, app_name, epath, "1.0", "", APP_OWNER_USR, APP_FLAG_REMOVABLE) &&
                  apps_db_save(&cdi, db);
    sched_unlock();
    kfree(db);

    if (!reg_ok) { vga_shell_puts("error: failed to update APPS.DB\n"); return; }
    vga_shell_puts("installed ");
    vga_shell_puts(app_name);
    vga_shell_puts(" -> C:");
    vga_shell_puts(epath);
    vga_shell_putchar('\n');
}

void cmd_uninstall(const char *arg) {
    DriveInfo cdi;
    if (!fs_probe_drive(0, &cdi) || !apps_is_c_writable(&cdi)) return;

    const char *p = arg ? pak_skip_spaces(arg) : "";
    char name[24];
    if (!apps_parse_tok(&p, name, (int)sizeof(name) - 1)) {
        vga_shell_puts("usage: UNINSTALL <NAME>\n");
        return;
    }

    AppDbFile *db = (AppDbFile *)kalloc((uint32_t)sizeof(AppDbFile), TID_KERNEL);
    if (!db) { vga_shell_puts("error: out of memory\n"); return; }

    sched_lock();
    bool loaded = apps_db_load(&cdi, db);
    sched_unlock();
    if (!loaded) {
        kfree(db);
        vga_shell_puts("error: APPS.DB not found\n");
        return;
    }

    int idx = -1;
    for (uint32_t i = 0; i < APPS_DB_MAX; i++) {
        if (db->entries[i].used && k_strcasecmp(db->entries[i].app_name, name) == 0) {
            idx = (int)i;
            break;
        }
    }
    if (idx < 0) {
        kfree(db);
        vga_shell_puts("error: app not found\n");
        return;
    }

    AppDbEntry *e = &db->entries[idx];
    if ((e->owner == APP_OWNER_SYS || (e->flags & APP_FLAG_BUILTIN)) &&
        sched_current_priv() < PRIV_SYSTEM) {
        kfree(db);
        vga_shell_puts("error: permission denied (system app)\n");
        return;
    }

    uint16_t par = 0;
    char b[25], ex[9];
    sched_lock();
    bool has_file = apps_resolve_c_path_parent(&cdi, e->exec_path, &par, b, ex);
    if (has_file && fs_inuse_check(0, par, b, ex)) {
        sched_unlock();
        kfree(db);
        vga_shell_puts("error: file is in use\n");
        return;
    }
    if (has_file) {
        (void)bffs_remove_entry_in(&cdi, par, b, ex, false);
        /* If installed under \APPS\<NAME>, also remove the empty app folder */
        uint8_t adent[BFFS_DIR_ENT_SIZE];
        int aidx = bffs_find_entry_in(&cdi, 0, BFFS_DIR_APPS, "", false, NULL, adent);
        if (aidx >= 0 && (adent[1] & BFFS_ATTR_DIR)) {
            uint16_t apps_id = (uint16_t)(aidx + 1);
            uint8_t subent[BFFS_DIR_ENT_SIZE];
            int sidx = bffs_find_entry_in(&cdi, apps_id, e->app_name, "", false, NULL, subent);
            if (sidx >= 0 && (subent[1] & BFFS_ATTR_DIR) && par == (uint16_t)(sidx + 1)) {
                (void)bffs_remove_entry_in(&cdi, apps_id, e->app_name, "", true);
            }
        }
    }
    char removed_name[20];
    copy_str_raw(removed_name, sizeof(removed_name), e->app_name);
    k_memset(e, 0, sizeof(*e));
    bool ok = apps_db_save(&cdi, db);
    sched_unlock();
    kfree(db);

    if (!ok) {
        vga_shell_puts("error: failed to update APPS.DB\n");
        return;
    }
    vga_shell_puts("uninstalled ");
    vga_shell_puts(removed_name);
    vga_shell_putchar('\n');
}
