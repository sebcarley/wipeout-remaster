#!/usr/bin/env python3
"""Copy and unpack the player's own WipEout 3: Special Edition PlayStation disc.

Nothing of WipEout 3 is loaded by the game yet. This is the survey tool: it
reads the disc image in place (nothing is written to the image), copies every
archive into an asset folder beside ./wipeout, unpacks each one, names what it
finds and checks every entry against the size its table declares:

    python3 test/extract3.py "path/to/WipEout 3 - Special Edition (Europe).cue"
    python3 test/extract3.py disc.cue --out wipeout3 --only TRACKS01
    python3 test/extract3.py disc.cue --list

What is on the disc (measured 2026-11-01, SCES_028.45): the executable, four
.STR videos and WO3.STR, TRACK01-13.WAV (ISO entries pointing into the 13 CD
audio tracks), and everything else - tracks, scenes, textures, the eight teams'
ships - in 88 archives: /WIPEOUT3/TRACK{M,S}xx.PBP and /WIPEOUTC/TRACK{M,S}xx.PBP
for 22 track codes (01-08 the WipEout 3 circuits, 0A-0D the prototypes, 0E 0G
0I 0L 0M 0O 0P 0Q the classic WipEout 1 / 2097 tracks, 0X 0Y the stealth
tracks), plus /WIPEOUT3/NFE.PB. The M/S and WIPEOUT3/WIPEOUTC variants of one
track are not yet understood; all four are kept.

A .PBP is Psygnosis's own container, not Sony's EBOOT: 0x50 bytes of zero, a
u32 entry count at 0x50, a zero, then one (offset, unpacked size, packed size)
u32 LE triple per entry from 0x58, offsets 4-byte aligned. An entry whose two
sizes are equal is STORED; every other entry decodes with the game's own LZSS
(image.c, 13-bit index, 4-bit length, +2 break-even, each match one longer
than its field) to exactly its declared size. The stored entries are WipEout 1
CMP files of TIM textures - u32 count, u32 sizes, one LZSS stream - and are
copied whole, because the game's CMP reader already reads them. Models are the
WipEout 1 PRM family with a shorter header; track tables are separate entries.

Output, per archive: <out>/<folder>/<name>/NN<.ext> for each entry (NN its
index; .prm for a model bundle, .cmp for a stored texture pack, .tim, .bin
otherwise), a manifest.txt naming each entry's offset, sizes, kind and the
object names it carries, and the raw archive beside them. The CD audio becomes
music/track01.qoa on through the game's own QOA encoder (test/qoaenc.c, built
with cc); --no-music skips it. Standard library only; reuses extract2097.py's
disc reader.

--name (no disc needed) then lays each single-player archive out as a track
folder the game reads, <out>/track<code>/ with conventional names - track.trs,
track.trf, track.trv, library.ttf, library.cmp, scene.prm, scene.cmp,
things.prm, pads0-3.bin, sky.tim, sky.rgb, ambientN.vag, cockpitN/shipN
.prm/.cmp, collision/low/shield - identified from each archive's manifest,
because the entry numbers shift between archives (a track with one ambient
sample has its texture table one entry earlier). What each table holds, as
measured on 1 Nov 2026, is in src/wipeout/track.c (the WIP3OUT loaders).
"""
import argparse
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract2097 as disc_tools  # noqa: E402

LZSS_INDEX_BITS = 13
LZSS_LENGTH_BITS = 4
LZSS_WINDOW = 1 << LZSS_INDEX_BITS
LZSS_BREAK_EVEN = (1 + LZSS_INDEX_BITS + LZSS_LENGTH_BITS) // 9

TABLE_COUNT_AT = 0x50
TABLE_AT = 0x58
TIM_MAGIC = b"\x10\x00\x00\x00"
NAME_RE = re.compile(rb"[A-Za-z][A-Za-z0-9_]{3,14}\x00")


class BadEntry(Exception):
    pass


def lzss_decompress(data, out_len):
    """image.c's lzss_decompress, bit for bit; raises if the stream runs out."""
    out = bytearray()
    window = bytearray(LZSS_WINDOW)
    pos = 1
    i = 0
    rack = 0
    mask = 0x80

    def bit():
        nonlocal rack, mask, i
        if mask == 0x80:
            if i >= len(data):
                raise BadEntry("compressed stream ran out before the end marker")
            rack = data[i]
            i += 1
        v = rack & mask
        mask >>= 1
        if mask == 0:
            mask = 0x80
        return 1 if v else 0

    def bits(n):
        v = 0
        for _ in range(n):
            v = (v << 1) | bit()
        return v

    while True:
        if len(out) > out_len:
            raise BadEntry("decompressed past the %d bytes declared" % out_len)
        if bit():
            c = bits(8)
            out.append(c)
            window[pos] = c
            pos = (pos + 1) & (LZSS_WINDOW - 1)
        else:
            match = bits(LZSS_INDEX_BITS)
            if match == 0:
                break
            length = bits(LZSS_LENGTH_BITS) + LZSS_BREAK_EVEN + 1
            for k in range(length):
                c = window[(match + k) & (LZSS_WINDOW - 1)]
                out.append(c)
                window[pos] = c
                pos = (pos + 1) & (LZSS_WINDOW - 1)
    return bytes(out)


def pbp_entries(archive):
    """The table: a list of (offset, unpacked, packed)."""
    if len(archive) < TABLE_AT or archive[:TABLE_COUNT_AT].strip(b"\0"):
        raise BadEntry("no PBP header")
    count = struct.unpack_from("<I", archive, TABLE_COUNT_AT)[0]
    if TABLE_AT + 12 * count > len(archive):
        raise BadEntry("table of %d entries runs off the file" % count)
    entries = [struct.unpack_from("<3I", archive, TABLE_AT + 12 * k) for k in range(count)]
    for off, _, packed in entries:
        if off + packed > len(archive):
            raise BadEntry("entry at 0x%x runs off the file" % off)
    return entries


def cmp_check(data):
    """A stored WipEout 1 CMP: (texture count, total bytes) if it verifies, else None."""
    if len(data) < 8:
        return None
    count = struct.unpack_from("<I", data, 0)[0]
    if count == 0 or 4 + 4 * count > len(data):
        return None
    sizes = struct.unpack_from("<%dI" % count, data, 4)
    total = sum(sizes)
    if total == 0 or total > 64 << 20:
        return None
    try:
        out = lzss_decompress(data[4 + 4 * count:], total)
    except BadEntry:
        return None
    if len(out) != total:
        return None
    return count, total


def classify(data, stored):
    """(extension, kind, names) for one unpacked entry."""
    if stored:
        cmp = cmp_check(data)
        if cmp:
            return "cmp", "cmp of %d textures, %d bytes unpacked" % cmp, []
        return "bin", "stored, not a cmp", []
    if data[:4] == TIM_MAGIC:
        return "tim", "tim", []
    names = [m.group().rstrip(b"\0").decode("latin-1") for m in NAME_RE.finditer(data)]
    if len(data) >= 16 and NAME_RE.match(data[:16] + b"\0"):
        return "prm", "model bundle, %d names" % len(names), names
    return "bin", "table", names[:8]


def unpack_archive(archive, dest, log):
    entries = pbp_entries(archive)
    os.makedirs(dest, exist_ok=True)
    lines = ["# idx  offset  unpacked  packed  file  kind  names", ""]
    faults = 0
    for k, (off, unpacked, packed) in enumerate(entries):
        raw = archive[off:off + packed]
        stored = unpacked == packed
        if stored:
            data = raw
        else:
            try:
                data = lzss_decompress(raw, unpacked)
                if len(data) != unpacked:
                    raise BadEntry("decoded %d of %d bytes" % (len(data), unpacked))
            except BadEntry as e:
                faults += 1
                data = raw
                lines.append("%02d  0x%06x  %7d  %6d  %02d.bad  FAULT %s" % (k, off, unpacked, packed, k, e))
                with open(os.path.join(dest, "%02d.bad" % k), "wb") as f:
                    f.write(raw)
                continue
        ext, kind, names = classify(data, stored)
        name = "%02d.%s" % (k, ext)
        with open(os.path.join(dest, name), "wb") as f:
            f.write(data)
        shown = " ".join(names[:6]) + (" ..." if len(names) > 6 else "")
        lines.append("%02d  0x%06x  %7d  %6d  %s  %s  %s" % (k, off, unpacked, packed, name, kind, shown))
    with open(os.path.join(dest, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    log("  %d entries, %d faults -> %s" % (len(entries), faults, dest))
    return len(entries), faults


NAMES_FIXED = {0: "pads0.bin", 1: "pads1.bin", 2: "pads2.bin", 3: "pads3.bin", 4: "walls.bin",
               5: "track.trs", 6: "track.trf", 7: "track.trv", 8: "view.bin", 9: "things.prm",
               10: "scene.prm", 11: "scene.cmp", 13: "fixed.bin"}


def name_folder(src, dest, log):
    """Lay one unpacked single-player archive out under conventional names."""
    import shutil
    rows = []
    for line in open(os.path.join(src, "manifest.txt")):
        if not line[:1].isdigit():
            continue
        parts = line.split(None, 5)
        idx, size, fname, kind = int(parts[0]), int(parts[2]), parts[4], parts[5].strip() if len(parts) > 5 else ""
        rows.append((idx, size, fname, kind))
    os.makedirs(dest, exist_ok=True)
    names = {}
    ambient = 0
    cockpit = ship = cockpit_cmp = ship_cmp = 0
    shapes = []   # the model bundles after the scene, in order
    for idx, size, fname, kind in rows:
        name = None
        if idx in NAMES_FIXED:
            name = NAMES_FIXED[idx]
        elif idx == 12:
            continue
        elif kind.startswith("stored, not a cmp") and size > 1000:
            name = "ambient%d.vag" % ambient
            ambient += 1
        elif kind.startswith("table") and size == 1536:
            name = "sky.rgb"
        elif kind.startswith("tim"):
            name = "sky.tim"
        elif kind.startswith("table") and size % 42 == 0 and size < 2000:
            name = "library.ttf"
        elif kind.startswith("table") and size == 92:
            name = "misc.bin"
        elif kind.startswith("cmp of"):
            n = int(kind.split()[2])
            if n >= 100:
                name = "library.cmp"
            elif n in (2, 3) and cockpit_cmp < 8:
                name = "cockpit%d.cmp" % cockpit_cmp
                cockpit_cmp += 1
            elif 11 <= n <= 13 and ship_cmp < 8:
                name = "ship%d.cmp" % ship_cmp
                ship_cmp += 1
            elif n == 8:
                name = "low.cmp"
            elif n == 17:
                name = "shield.cmp" if "extra.cmp" in names.values() else "extra.cmp"
        elif kind.startswith("model bundle"):
            tail = kind.split("names", 1)[1].upper()
            if "COCKP" in tail and cockpit < 8:
                name = "cockpit%d.prm" % cockpit
                cockpit += 1
            elif ("BODY_" in tail or "STEALTH L_" in tail) and ship < 8:
                name = "ship%d.prm" % ship
                ship += 1
            elif ("COL" in tail and "15 names" in kind) or "STEALTH_CO" in tail:
                name = "collision.prm"
            elif "_LOW" in tail or "STEALTH_LO" in tail:
                name = "low.prm"
            elif "SHIELD" in tail or "STEALTH_SH" in tail:
                name = "shield.prm"
        if name is None:
            log("  %s: entry %d (%s, %d bytes) not named" % (src, idx, kind[:40], size))
            continue
        names[idx] = name
        shutil.copyfile(os.path.join(src, fname), os.path.join(dest, name))
    with open(os.path.join(dest, "manifest.txt"), "w") as f:
        for idx in sorted(names):
            f.write("%02d %s\n" % (idx, names[idx]))
    expect = ["track.trs", "track.trf", "track.trv", "library.ttf", "library.cmp", "scene.prm", "scene.cmp", "things.prm", "sky.tim", "sky.rgb", "ship7.prm", "ship7.cmp"]
    missing = [e for e in expect if e not in names.values()]
    log("  %s -> %s: %d files%s" % (os.path.basename(src), dest, len(names), (", MISSING " + " ".join(missing)) if missing else ""))


def name_tracks(out, log=print):
    base = os.path.join(out, "wipeout3")
    for stem in sorted(os.listdir(base)):
        if stem.startswith("tracks"):
            name_folder(os.path.join(base, stem), os.path.join(out, "track" + stem[6:]), log)
    nfe = os.path.join(base, "nfe")
    if os.path.isdir(nfe):
        import shutil
        dest = os.path.join(out, "common")
        os.makedirs(dest, exist_ok=True)
        for f in os.listdir(nfe):
            if f[:2].isdigit():
                shutil.copyfile(os.path.join(nfe, f), os.path.join(dest, "nfe" + f))
        log("  nfe -> %s" % dest)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cue", nargs="?")
    ap.add_argument("--name", action="store_true", help="lay the unpacked archives out under conventional names (no disc needed)")
    ap.add_argument("--out", default="wipeout3")
    ap.add_argument("--only", action="append", help="an archive name, e.g. TRACKS01 (default: all of them)")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--no-music", action="store_true", help="do not convert the CD audio tracks")
    args = ap.parse_args()

    if args.name:
        name_tracks(args.out)
        return
    if not args.cue:
        sys.exit("a .cue is needed unless --name")
    disc = disc_tools.Disc(disc_tools.data_track(args.cue))
    if args.list:
        for path, (_, size) in sorted(disc.files.items()):
            print("%10d %s" % (size, path))
        return

    wanted = [w.upper() for w in (args.only or [])]
    archives = sorted(p for p in disc.files if p.startswith(("/WIPEOUT3/", "/WIPEOUTC/")))
    if not archives:
        sys.exit("no /WIPEOUT3/ on this disc - is this WipEout 3?")
    if wanted:
        archives = [p for p in archives if os.path.splitext(os.path.basename(p))[0] in wanted]
        if not archives:
            sys.exit("none of %s on this disc" % ", ".join(wanted))

    total_entries = total_faults = 0
    for path in archives:
        folder, name = path.strip("/").lower().split("/")
        stem = os.path.splitext(name)[0]
        dest = os.path.join(args.out, folder, stem)
        os.makedirs(dest, exist_ok=True)
        archive = disc.extent(*disc.files[path])
        with open(os.path.join(dest, name), "wb") as f:
            f.write(archive)
        print("%s (%d bytes)" % (path, len(archive)))
        try:
            n, faults = unpack_archive(archive, dest, print)
        except BadEntry as e:
            print("  not unpacked: %s" % e)
            continue
        total_entries += n
        total_faults += faults
    print("%d archives, %d entries, %d faults into %s" % (len(archives), total_entries, total_faults, args.out))
    if not wanted and not args.no_music:
        disc_tools.convert_music(args.cue, args.out)
    name_tracks(args.out)


if __name__ == "__main__":
    main()
