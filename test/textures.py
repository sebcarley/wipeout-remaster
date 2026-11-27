#!/usr/bin/env python3
"""The 1995 textures as the game hashes them - for filling a content pack.

A pack keys its materials and lamps on image_texture_hash() (image.c: FNV-1a
over the RGBA texels, then the width and the height). This decodes the same
files the same way - LZSS (.cmp), TIM, and the track's 128x128 tiles composed
from library.cmp through library.ttf as track_load() does - so a hash can be
traced to the picture it names without running the game.

It found the stale-hash bug of 2026-09-30: the Arridos "lamp" keys were the
hashes of an options-menu model texture, a pilot's and a track-select picture,
because track tiles were never hashed and inherited whatever the menus had
left at their index.

cmp <file.cmp> [--find hash ...] [--png dir]
	List every image: index, size, hash. --png writes the found ones (or all).
tiles <track dir> [--find hash ...] [--png dir]
	The same for the composed track tiles (library.cmp + library.ttf).

Standard library only.
"""
import sys, os, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sheet import write_png


def lzss(data, out_len):
	"""image.c's lzss_decompress: 13-bit index, 4-bit length, break-even 2."""
	out = bytearray()
	window = bytearray(8192)
	state = {'pos': 0, 'rack': 0, 'mask': 0x80}

	def bit():
		if state['mask'] == 0x80:
			state['rack'] = data[state['pos']]
			state['pos'] += 1
		v = state['rack'] & state['mask']
		state['mask'] >>= 1
		if state['mask'] == 0:
			state['mask'] = 0x80
		return 1 if v else 0

	def bits(n):
		v = 0
		for _ in range(n):
			v = (v << 1) | bit()
		return v

	cur = 1
	while True:
		if bit():
			c = bits(8)
			out.append(c)
			window[cur] = c
			cur = (cur + 1) & 8191
		else:
			mp = bits(13)
			if mp == 0:
				break
			length = bits(4) + 2          # + LZSS_BREAK_EVEN, and the copy runs i <= length
			for i in range(length + 1):
				c = window[(mp + i) & 8191]
				out.append(c)
				window[cur] = c
				cur = (cur + 1) & 8191
	return bytes(out[:out_len])


def rgba16(c, transparent=False):
	a = 0 if c == 0 else (0 if transparent and (c & 0x7fff) == 0 else 255)
	return ((c & 0x1f) << 3, ((c >> 5) & 0x1f) << 3, ((c >> 10) & 0x1f) << 3, a)


def tim(b):
	"""image_load_from_bytes, opaque (the compressed lists load that way)."""
	p = [0]

	def i32():
		v = struct.unpack_from('<i', b, p[0])[0]; p[0] += 4; return v

	def u16():
		v = struct.unpack_from('<H', b, p[0])[0]; p[0] += 2; return v
	i32()
	typ = i32() & 0x7fffffff   # WipEout 3's on-demand textures set the top bit (image.c)
	pal = []
	if typ in (8, 9):
		i32(); u16(); u16(); ncol = u16(); u16()
		pal = [rgba16(u16()) for _ in range(ncol)]
	i32(); u16(); u16()
	per_row, rows = u16(), u16()
	ppe = 2 if typ == 9 else (4 if typ == 8 else 1)
	px = []
	for _ in range(per_row * rows):
		v = u16()
		if typ == 2:
			px.append(rgba16(v))
		elif typ == 9:
			px.append(pal[v & 0xff] if (v & 0xff) < len(pal) else (0, 0, 0, 0)); px.append(pal[(v >> 8) & 0xff] if ((v >> 8) & 0xff) < len(pal) else (0, 0, 0, 0))
		else:
			for s in (0, 4, 8, 12):
				# A WipEout 3 scene texture indexes past its own CLUT; image.c
				# reads a zeroed palette entry there (transparent black).
				px.append(pal[(v >> s) & 0xf] if ((v >> s) & 0xf) < len(pal) else (0, 0, 0, 0))
	return per_row * ppe, rows, px


def fnv(w, h, px):
	"""image_note_texture_hash."""
	hs = 2166136261
	for texel in px:
		for v in texel:
			hs = ((hs ^ v) * 16777619) & 0xffffffff
	hs = ((hs ^ w) * 16777619) & 0xffffffff
	return ((hs ^ h) * 16777619) & 0xffffffff


def load_cmp(path):
	d = open(path, 'rb').read()
	n = struct.unpack_from('<i', d, 0)[0]
	sizes = list(struct.unpack_from('<%di' % n, d, 4))
	raw = lzss(d[4 + 4 * n:], sum(sizes))
	images, off = [], 0
	for s in sizes:
		images.append(tim(raw[off:off + s]))
		off += s
	return images


def load_tiles(track_dir):
	subs = load_cmp(os.path.join(track_dir, 'library.cmp'))
	ttf = open(os.path.join(track_dir, 'library.ttf'), 'rb').read()
	tiles = []
	for t in range(len(ttf) // 42):
		near = struct.unpack_from('>16h', ttf, t * 42)
		px = [None] * (128 * 128)
		for tx in range(4):
			for ty in range(4):
				w, h, sp = subs[near[ty * 4 + tx]]
				for y in range(32):
					for x in range(32):
						px[(ty * 32 + y) * 128 + tx * 32 + x] = sp[y * w + x]
		tiles.append((128, 128, px))
	return tiles


def report(name, images, find, png):
	for i, (w, h, px) in enumerate(images):
		hs = fnv(w, h, px)
		hit = not find or hs in find
		mark = ''
		if png and hit:
			k = 4
			rgb = bytearray()
			for y in range(h * k):
				for x in range(w * k):
					rgb += bytes(px[(y // k) * w + x // k][:3])
			path = os.path.join(png, '%s-%03d-%08x.png' % (name, i, hs))
			write_png(path, w * k, h * k, rgb)
			mark = '  -> ' + path
		if hit:
			print('%s %3d %3dx%-3d 0x%08x%s' % (name, i, w, h, hs, mark))


if __name__ == '__main__':
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	sub = ap.add_subparsers(dest='cmd', required=True)
	for cmd in ('cmp', 'tiles'):
		p = sub.add_parser(cmd)
		p.add_argument('path')
		p.add_argument('--find', nargs='*', default=[])
		p.add_argument('--png')
	a = ap.parse_args()
	find = set(int(h, 16) for h in a.find)
	if a.png:
		os.makedirs(a.png, exist_ok=True)
	if a.cmd == 'cmp':
		report(os.path.basename(a.path), load_cmp(a.path), find, a.png)
	else:
		report('tile', load_tiles(a.path), find, a.png)
