#!/usr/bin/env python3
"""BF64 b3.0 Atlas build, packaging, and verification helper (OS floppy, SYS1, PAK1, BF64APP1)."""

import argparse
import os
import struct
import subprocess
import sys

FLOPPY_SIZE = 1474560
STAGE2_SECTORS = 4
STAGE2_BYTES = STAGE2_SECTORS * 512
KERNEL_MAX_SECTORS = 28672  # 14 MB x86 architectural ceiling (below 15-16 MB ISA hole)
KERNEL_MAX_BYTES = KERNEL_MAX_SECTORS * 512


def read_elf_symbols(elf_path: str) -> dict:
    out = subprocess.check_output(["nm", elf_path]).decode("utf-8")
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


def extract_r_386_32_relocs(elf_path: str, base: int) -> list:
    out = subprocess.check_output(["readelf", "-r", "-W", elf_path]).decode("utf-8")
    allowed_prefixes = (
        ".rel.sys_hdr",
        ".rel.header",
        ".rel.entry",
        ".rel.text",
        ".rel.rodata",
        ".rel.data",
    )
    in_loaded = False
    offsets = []
    for line in out.splitlines():
        s = line.strip()
        if s.startswith("Relocation section '"):
            sec = s.split("'", 2)[1]
            in_loaded = any(sec == p or sec.startswith(p + ".") for p in allowed_prefixes)
            continue
        if not in_loaded or not s or s.startswith("Offset"):
            continue
        parts = s.split()
        if len(parts) < 3:
            continue
        try:
            off = int(parts[0], 16)
        except ValueError:
            continue
        rtype = parts[2]
        if rtype == "R_386_32":
            if off < base:
                sys.exit(f"ERROR: relocation offset 0x{off:x} < base 0x{base:x} in {elf_path}")
            offsets.append(off - base)
        elif rtype == "R_386_PC32":
            continue
        else:
            sys.exit(f"ERROR: unsupported relocation type '{rtype}' at 0x{off:x} in {elf_path}")
    return sorted(set(offsets))


def cmd_c_array(args: argparse.Namespace) -> None:
    data = open(args.input, "rb").read()
    if args.exact_size is not None and len(data) != args.exact_size:
        sys.exit(f"ERROR: {args.input} size {len(data)} != {args.exact_size}")
    if args.max_size is not None and len(data) > args.max_size:
        sys.exit(f"ERROR: {args.input} size {len(data)} > {args.max_size}")

    lines = ["#include <stdint.h>"]
    if args.size_sym:
        lines.append(f"const uint32_t {args.size_sym} = {len(data)};")
        decl = f"const uint8_t {args.symbol}[]"
    else:
        decl = f"uint8_t {args.symbol}[{len(data)}]"
    body = ",".join(str(b) for b in data)
    lines.append(f"{decl} = {{{body}}};")
    with open(args.output, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def cmd_os_img(args: argparse.Namespace) -> None:
    b1 = bytearray(open(args.boot, "rb").read())
    b2 = open(args.stage2, "rb").read()
    bk = open(args.kernel, "rb").read()

    if len(b1) != 512 or b1[3:11] != b"bf64exec" or b1[510:512] != b"\x55\xaa":
        sys.exit("ERROR: invalid boot.bin (expected 512B with bf64exec + 0xAA55)")
    if len(b2) != STAGE2_BYTES:
        sys.exit(f"ERROR: stage2.bin size {len(b2)} != {STAGE2_BYTES}")
    if len(bk) == 0 or len(bk) > KERNEL_MAX_BYTES:
        sys.exit(f"ERROR: kernel.bin invalid size: {len(bk)} (max {KERNEL_MAX_BYTES})")

    ksecs = (len(bk) + 511) // 512
    atls_lba = 1 + STAGE2_SECTORS + ksecs
    if (atls_lba + 1) * 512 > FLOPPY_SIZE:
        sys.exit(f"ERROR: kernel.bin ({ksecs} secs) exceeds 1.44 MB floppy capacity")

    # Patch s1_ksecs (+11) and s1_atls (+13) in boot.bin
    struct.pack_into("<HH", b1, 11, ksecs, atls_lba)

    floppy_free = FLOPPY_SIZE - (atls_lba + 1) * 512
    print(
        f"kernel.bin: {len(bk)} B ({ksecs} secs @ 0x00100000, arch max {KERNEL_MAX_BYTES // 1024} KB; "
        f"ATLS @ LBA {atls_lba}, floppy free before payloads={floppy_free} B)"
    )
    img = bytearray((bytes(b1) + b2 + bk.ljust(ksecs * 512, b"\x00")).ljust(FLOPPY_SIZE, b"\x00"))

    if args.sys:
        dir_sec = bytearray(512)
        struct.pack_into("<IIII", dir_sec, 0, 0x534C5441, 1, len(args.sys), 0)
        cur_lba = atls_lba + 1
        for idx, spec in enumerate(args.sys):
            if idx >= 17:
                sys.exit("ERROR: max 17 --sys payloads supported")
            # format: BASE.EXT:path[:install_flag[:target_dir]]
            parts = spec.split(":")
            if len(parts) < 2:
                sys.exit(f"ERROR: invalid --sys spec: {spec}")
            fname, fpath = parts[0], parts[1]
            inst_hdd = int(parts[2]) if len(parts) >= 3 else 1
            dir_map = {
                "0": 0, "ROOT": 0,
                "1": 1, "SYSTEM": 1,
                "2": 2, "TOOL": 2,
                "3": 3, "SYSTEM_PAK": 3,
                "4": 4, "HTML": 4,
                "5": 5, "SYSTEM_HELP": 5,
            }
            tdir_raw = parts[3].upper() if len(parts) >= 4 else "0"
            if tdir_raw not in dir_map:
                sys.exit(f"ERROR: invalid target_dir '{tdir_raw}' in --sys spec: {spec}")
            tdir = dir_map[tdir_raw]
            if "." in fname:
                base, ext = fname.rsplit(".", 1)
            else:
                base, ext = fname, ""
            pdata = open(fpath, "rb").read()
            psecs = (len(pdata) + 511) // 512
            if (cur_lba + psecs) * 512 > FLOPPY_SIZE:
                sys.exit(f"ERROR: floppy overflow packing {fname}")
            img[cur_lba * 512 : cur_lba * 512 + len(pdata)] = pdata
            base_b = base.upper().encode("ascii")[:11].ljust(12, b"\x00")
            ext_b  = ext.upper().encode("ascii")[:3].ljust(4, b"\x00")
            struct.pack_into("<12s4sIIBB2x", dir_sec, 16 + idx * 28,
                             base_b, ext_b, cur_lba, len(pdata), inst_hdd, tdir)
            dname = {0: "/", 1: "/SYSTEM/", 2: "/TOOL/", 3: "/SYSTEM/PAK/", 4: "/HTML/", 5: "/SYSTEM/HELP/"}[tdir]
            print(f"  ATLS[{idx}]: {dname}{base.upper()}.{ext.upper()} = {len(pdata)} B ({psecs} secs @ LBA {cur_lba}, hdd={inst_hdd})")
            cur_lba += psecs
        img[atls_lba * 512 : (atls_lba + 1) * 512] = dir_sec

    with open(args.output, "wb") as f:
        f.write(img)
    print(f"Built {args.output}: {len(img)} bytes (1.44 MB floppy, bf64exec OK)")


def cmd_patch_sys(args: argparse.Namespace) -> None:
    syms = read_elf_symbols(args.elf)
    data = bytearray(open(args.bin, "rb").read())
    base = int(args.load_addr, 0)
    max_sz = int(args.max_size, 0) if args.max_size else 0
    if data[0:4] != b"SYS1":
        sys.exit(f"ERROR: {args.bin} missing SYS1 magic header at offset 0")

    entry_off = syms["sys_init"] - base
    bss_start_off = syms["__bss_start"] - base
    bss_sz = syms["__bss_end"] - syms["__bss_start"]
    if len(data) < bss_start_off:
        data.extend(b"\x00" * (bss_start_off - len(data)))
    img_sz = len(data)

    reloc_off = 0
    reloc_cnt = 0
    if args.reloc:
        relocs = extract_r_386_32_relocs(args.elf, base)
        for off in relocs:
            if off + 4 > img_sz:
                sys.exit(f"ERROR: {args.bin} R_386_32 offset 0x{off:x} out of image (0x{img_sz:x})")
        while len(data) & 3:
            data.append(0)
        reloc_off = len(data)
        reloc_cnt = len(relocs)
        for off in relocs:
            data.extend(struct.pack("<I", off))

    if max_sz and (img_sz + bss_sz) > max_sz:
        sys.exit(f"ERROR: {args.bin} ({img_sz} + {bss_sz} bss) > max {max_sz}")
    struct.pack_into("<IIIII", data, 28, img_sz, bss_sz, entry_off, reloc_off, reloc_cnt)
    with open(args.bin, "wb") as f:
        f.write(data)
    rel_info = f", relocs={reloc_cnt}@0x{reloc_off:x}" if args.reloc else ""
    print(f"Built {args.bin}: {img_sz} B (+{bss_sz} B bss, base=0x{base:08x}, entry=0x{entry_off:x}{rel_info})")


def cmd_patch_pak(args: argparse.Namespace) -> None:
    syms = read_elf_symbols(args.elf)
    data = bytearray(open(args.bin, "rb").read())
    base = int(args.load_addr, 0)
    if data[0:4] != b"PAK1":
        sys.exit(f"ERROR: {args.bin} missing PAK1 magic header at offset 0")

    init_off = syms["pak_init"] - base
    bss_start_off = syms["__bss_start"] - base
    bss_sz = syms["__bss_end"] - syms["__bss_start"]
    if len(data) < bss_start_off:
        data.extend(b"\x00" * (bss_start_off - len(data)))
    img_sz = len(data)

    reloc_off = 0
    reloc_cnt = 0
    if args.reloc:
        relocs = extract_r_386_32_relocs(args.elf, base)
        for off in relocs:
            if off + 4 > img_sz:
                sys.exit(f"ERROR: {args.bin} R_386_32 offset 0x{off:x} out of image (0x{img_sz:x})")
        while len(data) & 3:
            data.append(0)
        reloc_off = len(data)
        reloc_cnt = len(relocs)
        for off in relocs:
            data.extend(struct.pack("<I", off))

    struct.pack_into("<IIIII", data, 28, img_sz, bss_sz, init_off, reloc_off, reloc_cnt)
    with open(args.bin, "wb") as f:
        f.write(data)
    rel_info = f", relocs={reloc_cnt}@0x{reloc_off:x}" if args.reloc else ""
    print(f"Built {args.bin}: {img_sz} B (+{bss_sz} B bss, base=0x{base:08x}, init_off=0x{init_off:x}{rel_info})")


def cmd_app_img(args: argparse.Namespace) -> None:
    syms = read_elf_symbols(args.elf)
    app = bytearray(open(args.bin, "rb").read())
    base = int(args.load_addr, 0)
    entry_off = syms["app_main"] - base
    bss_start_off = syms["__bss_start"] - base
    bss_sz = syms["__bss_end"] - syms["__bss_start"]

    if len(app) < bss_start_off:
        app.extend(b"\x00" * (bss_start_off - len(app)))
    img_sz = len(app)

    reloc_off = 0
    reloc_cnt = 0
    if args.reloc:
        relocs = extract_r_386_32_relocs(args.elf, base)
        for off in relocs:
            if off + 4 > img_sz:
                sys.exit(f"ERROR: {args.bin} R_386_32 offset 0x{off:x} out of image (0x{img_sz:x})")
        while len(app) & 3:
            app.append(0)
        reloc_off = len(app)
        reloc_cnt = len(relocs)
        for off in relocs:
            app.extend(struct.pack("<I", off))

    code_secs = (len(app) + 511) // 512

    pak_data = b""
    pak_lba = 0
    pak_secs = 0
    if args.pak:
        pak_data = open(args.pak, "rb").read()
        pak_lba = args.pak_lba
        pak_secs = (len(pak_data) + 511) // 512
        if code_secs + 1 > pak_lba:
            sys.exit(f"ERROR: app sectors ({code_secs}) overlap bundled pak LBA ({pak_lba})")

    title_bytes = args.title.encode("ascii")[:31].ljust(32, b"\x00")
    hdr = bytearray(512)
    struct.pack_into(
        "<3s8sIIIII32sIIIII",
        hdr,
        0,
        b"\xeb\xfe\x90",
        b"bf64app1",
        1,
        base,
        entry_off,
        code_secs,
        bss_sz,
        title_bytes,
        pak_lba,
        pak_secs,
        img_sz,
        reloc_off,
        reloc_cnt,
    )

    img = bytearray(FLOPPY_SIZE)
    img[0:512] = hdr
    img[512 : 512 + len(app)] = app
    if pak_data:
        img[pak_lba * 512 : pak_lba * 512 + len(pak_data)] = pak_data

    with open(args.output, "wb") as f:
        f.write(img)

    extra = f", pak={os.path.basename(args.pak)} ({len(pak_data)} B @ LBA {pak_lba})" if pak_data else ""
    rel_info = f", relocs={reloc_cnt}@0x{reloc_off:x}" if args.reloc else ""
    print(
        f"Built {args.output}: app={img_sz} B ({code_secs} secs, +{bss_sz} B bss, "
        f"entry=0x{entry_off:x}{rel_info}){extra}"
    )


def fnv1a_32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def lzss_compress(src: bytes) -> bytes:
    """Fast 4096-window LZSS: 1 flag byte (8 tokens, LSB first):
       bit=0 -> 1 literal byte
       bit=1 -> 2 bytes (lo, hi): dist = ((lo | ((hi & 0x0F) << 8)) + 1) [1..4096],
                                   len  = ((hi >> 4) + 3) [3..18]."""
    n = len(src)
    out = bytearray()
    i = 0
    heads: dict[bytes, list[int]] = {}

    while i < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if i >= n:
                break
            best_len = 0
            best_dist = 0
            if i + 3 <= n:
                key = src[i : i + 3]
                cand = heads.get(key)
                if cand:
                    max_l = min(18, n - i)
                    # Inspect most recent candidates in window (cap 24 for speed)
                    for pos in reversed(cand[-24:]):
                        dist = i - pos
                        if dist > 4096:
                            break
                        l = 3
                        while l < max_l and src[pos + l] == src[i + l]:
                            l += 1
                        if l > best_len:
                            best_len = l
                            best_dist = dist
                            if best_len == max_l:
                                break
            if best_len >= 3:
                flags |= (1 << bit)
                d = best_dist - 1
                out.append(d & 0xFF)
                out.append(((best_len - 3) << 4) | ((d >> 8) & 0x0F))
                # Record positions into hash table
                end_i = min(i + best_len, n - 2)
                for p in range(i, end_i):
                    k = src[p : p + 3]
                    lst = heads.get(k)
                    if lst is None:
                        heads[k] = [p]
                    else:
                        if len(lst) >= 32:
                            del lst[:16]
                        lst.append(p)
                i += best_len
            else:
                out.append(src[i])
                if i + 3 <= n:
                    k = src[i : i + 3]
                    lst = heads.get(k)
                    if lst is None:
                        heads[k] = [i]
                    else:
                        if len(lst) >= 32:
                            del lst[:16]
                        lst.append(i)
                i += 1
        out[flag_pos] = flags
    return bytes(out)


def lzss_decompress(comp: bytes, raw_size: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(comp)
    while len(out) < raw_size and i < n:
        flags = comp[i]
        i += 1
        for bit in range(8):
            if len(out) >= raw_size or i >= n:
                break
            if (flags & (1 << bit)) == 0:
                out.append(comp[i])
                i += 1
            else:
                if i + 1 >= n:
                    raise ValueError("truncated LZSS match")
                lo = comp[i]
                hi = comp[i + 1]
                i += 2
                dist = (lo | ((hi & 0x0F) << 8)) + 1
                length = (hi >> 4) + 3
                if dist > len(out):
                    raise ValueError(f"invalid LZSS dist {dist} > {len(out)}")
                for _ in range(length):
                    if len(out) >= raw_size:
                        break
                    out.append(out[-dist])
    if len(out) != raw_size:
        raise ValueError(f"LZSS size mismatch: got {len(out)}, expected {raw_size}")
    return bytes(out)


def cmd_os_pkg(args: argparse.Namespace) -> None:
    """Build PKG1 (BF64ATLAS.PKG) containing LZSS-compressed OS payloads."""
    if not args.file:
        sys.exit("ERROR: os-pkg requires at least one --file BASE.EXT:path:target_dir")
    dir_map = {
        "0": 0, "ROOT": 0,
        "1": 1, "SYSTEM": 1,
        "2": 2, "TOOL": 2,
        "3": 3, "SYSTEM_PAK": 3,
        "4": 4, "HTML": 4,
        "5": 5, "SYSTEM_HELP": 5,
    }
    items = []
    tot_raw = 0
    for spec in args.file:
        parts = spec.split(":")
        if len(parts) < 3:
            sys.exit(f"ERROR: invalid --file spec: {spec}")
        fname, fpath, tdir_raw = parts[0], parts[1], parts[2].upper()
        if tdir_raw not in dir_map:
            sys.exit(f"ERROR: invalid target_dir '{tdir_raw}' in --file spec: {spec}")
        tdir = dir_map[tdir_raw]
        if "." in fname:
            base, ext = fname.rsplit(".", 1)
        else:
            base, ext = fname, ""
        raw = open(fpath, "rb").read()
        chk = fnv1a_32(raw)
        comp = lzss_compress(raw)
        if len(comp) < len(raw):
            # Self-verify round-trip
            if lzss_decompress(comp, len(raw)) != raw:
                sys.exit(f"ERROR: LZSS round-trip verification failed for {fname}")
            ctype = 1
            payload = comp
        else:
            ctype = 0
            payload = raw
        tot_raw += len(raw)
        items.append((base.upper(), ext.upper(), tdir, ctype, payload, len(raw), chk))

    hdr_sz = 16
    ent_sz = 48
    cur_off = hdr_sz + len(items) * ent_sz
    out = bytearray(cur_off)
    struct.pack_into("<4sHHII", out, 0, b"PKG1", 1, len(items), tot_raw, 1)
    for idx, (base, ext, tdir, ctype, payload, raw_sz, chk) in enumerate(items):
        base_b = base.encode("ascii")[:15].ljust(16, b"\x00")
        ext_b  = ext.encode("ascii")[:7].ljust(8, b"\x00")
        struct.pack_into("<16s8sBBHIIIII", out, hdr_sz + idx * ent_sz,
                         base_b, ext_b, tdir, ctype, 0,
                         cur_off, len(payload), raw_sz, chk, 0)
        out.extend(payload)
        cur_off += len(payload)

    with open(args.output, "wb") as f:
        f.write(out)
    pct = (len(out) * 100) // max(1, tot_raw)
    print(f"Built {args.output}: PKG1 {len(items)} files, {tot_raw} B -> {len(out)} B ({pct}% of raw, LZSS OK)")


def cmd_verify(args: argparse.Namespace) -> None:
    if args.os:
        img = open(args.os, "rb").read()
        if len(img) != FLOPPY_SIZE:
            sys.exit(f"ERROR: {args.os} size {len(img)} != {FLOPPY_SIZE}")
        if img[3:11] != b"bf64exec" or img[510:512] != b"\x55\xaa":
            sys.exit(f"ERROR: {args.os} invalid boot signature")
        ksecs, atls_lba = struct.unpack_from("<HH", img, 11)
        if ksecs == 0 or atls_lba != 1 + STAGE2_SECTORS + ksecs or (atls_lba + 1) * 512 > FLOPPY_SIZE:
            sys.exit(f"ERROR: {args.os} invalid boot header ksecs={ksecs} atls_lba={atls_lba}")
        kern_off = (1 + STAGE2_SECTORS) * 512
        kern = img[kern_off : kern_off + ksecs * 512]
        idx = kern.find(b"BFVR")
        if idx < 0 or idx + 16 > len(kern):
            sys.exit(f"ERROR: {args.os} missing BFVR version stamp")
        _, maj, minor, year, seq, _ = struct.unpack_from("<IHHHIH", kern, idx)
        print(
            f"[OK] {args.os}: 1.44 MB, bf64exec+0xAA55, BFVR v{maj}.{minor} Build {year}.{seq:05d} "
            f"(kernel={ksecs} secs @ 0x00100000, ATLS @ LBA {atls_lba})"
        )

        dir_sec = img[atls_lba * 512 : (atls_lba + 1) * 512]
        magic, ver, count, _ = struct.unpack_from("<IIII", dir_sec, 0)
        if magic != 0x534C5441 or ver != 1 or count == 0 or count > 17:
            sys.exit(f"ERROR: {args.os} invalid ATLS directory at LBA {atls_lba}")
        for i in range(count):
            base_b, ext_b, lba, size, inst, tdir = struct.unpack_from("<12s4sIIBB2x", dir_sec, 16 + i * 28)
            name = base_b.split(b"\x00", 1)[0].decode("ascii")
            ext = ext_b.split(b"\x00", 1)[0].decode("ascii")
            if lba < atls_lba + 1 or lba * 512 + size > FLOPPY_SIZE:
                sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} out of range")
            pdata = img[lba * 512 : lba * 512 + size]
            dname = {0: "/", 1: "/SYSTEM/", 2: "/TOOL/", 3: "/SYSTEM/PAK/", 4: "/HTML/", 5: "/SYSTEM/HELP/"}.get(tdir, "?")
            if tdir == 4:
                if size == 0:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} empty HTML payload")
                try:
                    pdata.decode("utf-8")
                except UnicodeDecodeError as e:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} invalid UTF-8: {e}")
                print(f"  [OK] ATLS[{i}]: {dname}{name}.{ext} ({size} B UTF-8 data, hdd={inst})")
                continue
            if tdir == 5:
                if size < 48 or pdata[0:4] != b"BHP1":
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} missing BHP1 magic")
                _, h_ver, h_cnt, idx_off, tot_sz, title_b = struct.unpack_from("<IHHII32s", pdata, 0)
                if h_ver != 1 or h_cnt == 0 or h_cnt > 64 or tot_sz != size or idx_off + h_cnt * 48 > size:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} invalid BHP1 header")
                for ti in range(h_cnt):
                    t_b, ttl_b, d_off, d_len = struct.unpack_from("<16s24sII", pdata, idx_off + ti * 48)
                    if d_off + d_len > size or d_len == 0:
                        sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} topic[{ti}] out of bounds")
                    try:
                        pdata[d_off : d_off + d_len].decode("utf-8")
                    except UnicodeDecodeError as e:
                        sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} topic[{ti}] invalid UTF-8: {e}")
                pttl = title_b.split(b"\x00", 1)[0].decode("ascii", errors="replace")
                print(f"  [OK] ATLS[{i}]: {dname}{name}.{ext} (BHP1 '{pttl}', {h_cnt} topics, {size} B, hdd={inst})")
                continue
            if pdata[0:4] == b"PKG1":
                if size < 16:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} truncated PKG1 header")
                _, p_ver, p_cnt, tot_raw, _ = struct.unpack_from("<4sHHII", pdata, 0)
                if p_ver != 1 or p_cnt == 0 or 16 + p_cnt * 48 > size:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} invalid PKG1 header")
                for pi in range(p_cnt):
                    eb, ee, ed, ctype, _, doff, csz, rsz, chk, _ = struct.unpack_from("<16s8sBBHIIIII", pdata, 16 + pi * 48)
                    if doff + csz > size or rsz == 0:
                        sys.exit(f"ERROR: {args.os} PKG1[{pi}] out of bounds")
                    raw = lzss_decompress(pdata[doff : doff + csz], rsz) if ctype == 1 else pdata[doff : doff + csz]
                    if len(raw) != rsz or fnv1a_32(raw) != chk:
                        en = eb.split(b"\x00", 1)[0].decode("ascii", errors="replace")
                        sys.exit(f"ERROR: {args.os} PKG1[{pi}] {en} checksum mismatch")
                print(f"  [OK] ATLS[{i}]: {dname}{name}.{ext} (PKG1 {p_cnt} files, {size} B -> {tot_raw} B raw, LZSS+FNV1a OK, hdd={inst})")
                continue
            if pdata[0:4] not in (b"SYS1", b"PAK1"):
                sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} missing SYS1/PAK1 magic")
            img_sz, bss_sz, entry_off, reloc_off, reloc_cnt = struct.unpack_from("<IIIII", pdata, 28)
            if reloc_cnt > 0:
                if reloc_off < img_sz or reloc_off + reloc_cnt * 4 != size or entry_off >= img_sz:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} invalid relocatable header")
            else:
                if img_sz != size or entry_off >= size:
                    sys.exit(f"ERROR: {args.os} ATLS[{i}] {name}.{ext} invalid fixed header")
            rel_s = f", relocs={reloc_cnt}" if reloc_cnt else ""
            print(f"  [OK] ATLS[{i}]: {dname}{name}.{ext} ({img_sz} B + {bss_sz} B bss, entry=0x{entry_off:x}{rel_s}, hdd={inst})")

    for app_path in args.app:
        img = open(app_path, "rb").read()
        if len(img) != FLOPPY_SIZE:
            sys.exit(f"ERROR: {app_path} size {len(img)} != {FLOPPY_SIZE}")
        _, magic, ver, load_addr, entry_off, code_secs, bss_sz, title_b, pak_lba, pak_secs, img_sz, reloc_off, reloc_cnt = struct.unpack_from(
            "<3s8sIIIII32sIIIII", img, 0
        )
        if magic != b"bf64app1" or ver != 1 or code_secs == 0:
            sys.exit(f"ERROR: {app_path} invalid bf64app1 header")
        if entry_off >= code_secs * 512:
            sys.exit(f"ERROR: {app_path} entry_off 0x{entry_off:x} out of range")
        if reloc_cnt > 0 and (reloc_off < img_sz or reloc_off + reloc_cnt * 4 > code_secs * 512):
            sys.exit(f"ERROR: {app_path} invalid reloc table")
        title = title_b.split(b"\x00", 1)[0].decode("ascii", errors="replace")
        extra = ""
        if pak_lba != 0:
            if pak_secs == 0 or (pak_lba + pak_secs) * 512 > FLOPPY_SIZE:
                sys.exit(f"ERROR: {app_path} invalid bundled PAK1 range")
            if img[pak_lba * 512 : pak_lba * 512 + 4] != b"PAK1":
                sys.exit(f"ERROR: {app_path} missing PAK1 magic at LBA {pak_lba}")
            p_sz, p_bss, p_init, _, p_rcnt = struct.unpack_from("<IIIII", img, pak_lba * 512 + 28)
            extra = f", PAK1({p_sz} B +{p_bss} B bss, init=0x{p_init:x}, relocs={p_rcnt} @ LBA {pak_lba})"
        rel_s = f", relocs={reloc_cnt}" if reloc_cnt else ""
        print(
            f"[OK] {app_path}: '{title}' @ 0x{load_addr:08x} "
            f"({code_secs} secs +{bss_sz} B bss, entry=0x{entry_off:x}{rel_s}){extra}"
        )


def cmd_help_pkg(args: argparse.Namespace) -> None:
    if not args.topic or len(args.topic) > 64:
        sys.exit("ERROR: help-pkg requires 1..64 --topic specs")
    entries = []
    for spec in args.topic:
        if spec.count(":") < 2:
            sys.exit(f"ERROR: invalid --topic spec (expected TOPIC:Title:path): {spec}")
        topic_raw, rest = spec.split(":", 1)
        title_raw, fpath_raw = rest.rsplit(":", 1)
        topic, title, fpath = topic_raw.strip().upper(), title_raw.strip(), fpath_raw.strip()
        raw = open(fpath, "rb").read()
        raw.decode("utf-8")  # validate UTF-8
        entries.append((topic, title, raw))

    hdr_sz = 48
    ent_sz = 48
    index_off = hdr_sz
    data_off = index_off + len(entries) * ent_sz

    blobs = bytearray()
    index_buf = bytearray()
    for topic, title, raw in entries:
        cur_off = data_off + len(blobs)
        topic_b = topic.encode("ascii")[:15].ljust(16, b"\x00")
        title_b = title.encode("ascii")[:23].ljust(24, b"\x00")
        index_buf.extend(struct.pack("<16s24sII", topic_b, title_b, cur_off, len(raw)))
        blobs.extend(raw)
        blobs.append(0)  # NUL terminator for safe C string slicing

    total_size = data_off + len(blobs)
    pkg_title_b = args.title.encode("ascii")[:31].ljust(32, b"\x00")
    hdr = struct.pack("<4sHHII32s", b"BHP1", 1, len(entries), index_off, total_size, pkg_title_b)

    with open(args.output, "wb") as f:
        f.write(hdr)
        f.write(index_buf)
        f.write(blobs)
    print(f"Built {args.output}: BHP1 '{args.title}', {len(entries)} topics, {total_size} B")


def cmd_bump_build(args: argparse.Namespace) -> None:
    import re
    with open(args.header, "r", encoding="utf-8") as f:
        text = f.read()
    m_yr = re.search(r"(#define\s+BF64_BUILD_YEAR\s+)(\d+)", text)
    m_sq = re.search(r"(#define\s+BF64_BUILD_SEQ\s+)(\d+)", text)
    if not m_yr or not m_sq:
        sys.exit(f"ERROR: {args.header} missing BF64_BUILD_YEAR / BF64_BUILD_SEQ")
    year = int(m_yr.group(2))
    old_seq = int(m_sq.group(2))
    new_seq = old_seq + 1
    new_str = f"{year}.{new_seq:05d}"

    text = re.sub(r"(#define\s+BF64_BUILD_SEQ\s+)\d+", rf"\g<1>{new_seq}", text, count=1)
    text = re.sub(r'(#define\s+BF64_BUILD_STR\s+)"[^"]+"', rf'\g<1>"{new_str}"', text, count=1)
    text = re.sub(r'(#define\s+BF64_VER_FULL\s+)"[^"]+"', rf'\g<1>"BF64 Atlas (Build {new_str})"', text, count=1)

    with open(args.header, "w", encoding="utf-8") as f:
        f.write(text)
    print(f"Bumped build number: {year}.{old_seq:05d} -> {new_str}")


def main() -> None:
    ap = argparse.ArgumentParser(description="BF64 b3.0 Atlas packaging & verification helper")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("c-array")
    p.add_argument("input")
    p.add_argument("symbol")
    p.add_argument("output")
    p.add_argument("--size-sym", default=None)
    p.add_argument("--exact-size", type=int, default=None)
    p.add_argument("--max-size", type=int, default=None)
    p.set_defaults(func=cmd_c_array)

    p = sub.add_parser("os-img")
    p.add_argument("boot")
    p.add_argument("stage2")
    p.add_argument("kernel")
    p.add_argument("output")
    p.add_argument("--sys", action="append", default=[])
    p.set_defaults(func=cmd_os_img)

    p = sub.add_parser("patch-sys")
    p.add_argument("elf")
    p.add_argument("bin")
    p.add_argument("load_addr")
    p.add_argument("--max-size", default=None)
    p.add_argument("--reloc", action="store_true")
    p.set_defaults(func=cmd_patch_sys)

    p = sub.add_parser("patch-pak")
    p.add_argument("elf")
    p.add_argument("bin")
    p.add_argument("load_addr")
    p.add_argument("--reloc", action="store_true")
    p.set_defaults(func=cmd_patch_pak)

    p = sub.add_parser("app-img")
    p.add_argument("elf")
    p.add_argument("bin")
    p.add_argument("title")
    p.add_argument("output")
    p.add_argument("--load-addr", default="0x00068000")
    p.add_argument("--reloc", action="store_true")
    p.add_argument("--pak", default=None)
    p.add_argument("--pak-lba", type=int, default=64)
    p.set_defaults(func=cmd_app_img)

    p = sub.add_parser("help-pkg")
    p.add_argument("output")
    p.add_argument("--title", default="BF64 Atlas Help")
    p.add_argument("--topic", action="append", default=[])
    p.set_defaults(func=cmd_help_pkg)

    p = sub.add_parser("os-pkg")
    p.add_argument("output")
    p.add_argument("--file", action="append", default=[])
    p.set_defaults(func=cmd_os_pkg)

    p = sub.add_parser("verify")
    p.add_argument("--os", default=None)
    p.add_argument("--app", action="append", default=[])
    p.set_defaults(func=cmd_verify)

    p = sub.add_parser("bump-build")
    p.add_argument("header", nargs="?", default="bf64.h")
    p.set_defaults(func=cmd_bump_build)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
