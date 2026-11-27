#!/usr/bin/env python3
"""Copy files off the player's own WipEout 2097 / Wipeout XL PlayStation disc.

The disc's data track is ISO 9660 in MODE2/2352 sectors. This reads it in
place (nothing is written to the image) and copies the folders asked for into
an asset folder beside ./wipeout, file names lower-cased as the game asks for
them:

    python3 test/extract2097.py "path/to/WipEout 2097 (Europe).cue"
    python3 test/extract2097.py disc.cue --out wipeout2097 --folder TRACK01

With no --folder, what the game reads is copied: COMMON (the ships), TEXTURES
(the HUD), SOUND (the samples) and the eight circuits' folders (TRACK01 02 06
07 08 13 17 20) - and the disc's CD audio tracks become music/track01.qoa on,
with the game's own QOA encoder (test/qoaenc.c, built with cc). --no-music
skips that. --list prints every file
on the disc instead. Standard library only.
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile

SECTOR = 2352
USER_OFFSET = 24  # MODE2 form 1: sync 12, header 4, subheader 8


def cue_tracks(cue_path):
    """Each track of the cue: (number, type, its file, the INDEX 01 offset in sectors)."""
    folder = os.path.dirname(os.path.abspath(cue_path))
    tracks, current = [], None
    with open(cue_path, encoding="latin-1") as f:
        for line in f:
            words = line.strip().split()
            if not words:
                continue
            if words[0].upper() == "FILE":
                current = os.path.join(folder, line.split('"')[1] if '"' in line else words[1])
            elif words[0].upper() == "TRACK":
                tracks.append([int(words[1]), words[2].upper(), current, 0])
            elif words[0].upper() == "INDEX" and words[1] == "01" and tracks:
                m, s, fr = (int(v) for v in words[2].split(":"))
                tracks[-1][3] = (m * 60 + s) * 75 + fr
    return tracks


def convert_music(cue_path, out):
    """The CD audio tracks, from INDEX 01 (the pregap is silence), to QOA."""
    here = os.path.dirname(os.path.abspath(__file__))
    audio = [t for t in cue_tracks(cue_path) if t[1] == "AUDIO"]
    if not audio:
        print("no audio tracks on this disc")
        return 0
    dest = os.path.join(out, "music")
    os.makedirs(dest, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        enc = os.path.join(tmp, "qoaenc")
        subprocess.run(["cc", "-O2", "-o", enc, os.path.join(here, "qoaenc.c")], check=True)
        for i, (number, _, path, offset) in enumerate(audio):
            pcm = os.path.join(tmp, "track.pcm")
            with open(path, "rb") as src, open(pcm, "wb") as dst:
                src.seek(offset * SECTOR)
                dst.write(src.read())
            qoa = os.path.join(dest, "track%02d.qoa" % (i + 1))
            subprocess.run([enc, pcm, qoa], check=True)
            print("disc track %d -> %s" % (number, qoa))
    return len(audio)


def data_track(cue_path):
    """The .bin of the cue's first data track."""
    folder = os.path.dirname(os.path.abspath(cue_path))
    current = None
    with open(cue_path, encoding="latin-1") as f:
        for line in f:
            words = line.strip().split()
            if not words:
                continue
            if words[0].upper() == "FILE":
                current = line.split('"')[1] if '"' in line else words[1]
            elif words[0].upper() == "TRACK" and len(words) > 2 and words[2].upper().startswith("MODE"):
                return os.path.join(folder, current)
    sys.exit("no data track in %s" % cue_path)


class Disc:
    def __init__(self, bin_path):
        self.f = open(bin_path, "rb")
        self.files = {}
        pvd = self.sector(16)
        if pvd[1:6] != b"CD001":
            sys.exit("%s is not an ISO 9660 data track" % bin_path)
        root = pvd[156:190]
        self.walk(struct.unpack("<I", root[2:6])[0], struct.unpack("<I", root[10:14])[0], "")

    def sector(self, n):
        self.f.seek(n * SECTOR + USER_OFFSET)
        return self.f.read(2048)

    def extent(self, lba, size):
        return b"".join(self.sector(lba + i) for i in range((size + 2047) // 2048))[:size]

    def walk(self, lba, size, path):
        data = self.extent(lba, size)
        i = 0
        while i < len(data):
            length = data[i]
            if length == 0:
                i = (i // 2048 + 1) * 2048
                continue
            rec = data[i:i + length]
            i += length
            at = struct.unpack("<I", rec[2:6])[0]
            sz = struct.unpack("<I", rec[10:14])[0]
            name = rec[33:33 + rec[32]].decode("latin-1")
            if name in ("\x00", "\x01"):
                continue
            if rec[25] & 2:
                self.walk(at, sz, path + "/" + name)
            else:
                self.files[path + "/" + name.split(";")[0]] = (at, sz)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cue")
    ap.add_argument("--out", default="wipeout2097")
    ap.add_argument("--folder", action="append", help="a folder under WIPEOUT2 (default COMMON, TEXTURES and the eight circuits)")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--no-music", action="store_true", help="do not convert the CD audio tracks")
    args = ap.parse_args()

    disc = Disc(data_track(args.cue))
    if args.list:
        for path, (_, size) in sorted(disc.files.items()):
            print("%10d %s" % (size, path))
        return

    folders = [f.upper() for f in (args.folder or ["COMMON", "TEXTURES", "SOUND"] + ["TRACK%02d" % n for n in (1, 2, 6, 7, 8, 13, 17, 20)])]
    copied = 0
    for folder in folders:
        prefix = "/WIPEOUT2/%s/" % folder
        names = [p for p in disc.files if p.startswith(prefix) and "/" not in p[len(prefix):]]
        if not names:
            sys.exit("no %s on this disc" % prefix)
        dest = os.path.join(args.out, folder.lower())
        os.makedirs(dest, exist_ok=True)
        for path in sorted(names):
            with open(os.path.join(dest, path[len(prefix):].lower()), "wb") as out:
                out.write(disc.extent(*disc.files[path]))
            copied += 1
    print("copied %d files into %s" % (copied, args.out))
    if not args.folder and not args.no_music:
        convert_music(args.cue, args.out)


if __name__ == "__main__":
    main()
