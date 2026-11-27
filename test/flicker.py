#!/usr/bin/env python3
"""Flicker and sparkle against a same-tick, history-free reference.

PHOTOREAL.md's gate for every milestone that adds light: "flicker and sparkle
at or below the CLASSIC baseline on a moving path against a same-tick
no-history reference". This is that instrument.

WHY A REFERENCE AT ALL. A moving camera changes most of the picture every
frame, and that change is the scene, not a fault. Flicker is change that the
TRUTH does not have: a sub-pixel feature winking between two pixels, a
specular glint that is there on one frame and not the next. So each test frame
is paired with a reference of the SAME TICK - the same run supersampled 2x2
(WIPEOUT_RES=4) and box-filtered back down, one frame at a time, so nothing
is carried between frames that could smooth a flicker away - and only the
frame-to-frame change the test has OVER the reference is counted.

For consecutive frames t-1, t and each pixel, on Rec. 709 luma of the
displayed 8-bit value:

    dT = |T(t) - T(t-1)|        the test's change
    dR = |R(t) - R(t-1)|        the reference's change, same pixel, same tick

    F           sum(dT) / sum(dR) - above 1, the test moves more than the
                truth does
    flicker     pixel-frames where dT - dR > 16 levels, in parts per million
    sparkle     the same over 64 levels - the pops a player sees as glints

Frames are paired by name, and only NEIGHBOURS are differenced: a gap of more
than two in the name's hundredths of a second starts a new segment, so one
run can carry several stretches of track.

    WIPEOUT_SHOTS=<40 times 1/60 s apart> WIPEOUT_TAG=t ...          (test)
    WIPEOUT_SHOTS=<the same> WIPEOUT_TAG=r WIPEOUT_RES=4 ...          (reference)
    test/flicker.py shots/t shots/r --band 130,610

--band keeps rows y0..y1 (the HUD's lap clock changes every frame, and at a
different sharpness in the two captures). --map out writes WHERE, one
out-<segment>.png per stretch of track: that stretch's first frame, darkened,
with every pixel that sparkled at least once painted red and brighter the
more often it did - a number says how much, the map says what it is. One map
per segment, because pooled over three places the dots land on the wrong
picture. Standard library only.
"""
import sys, os, glob, re, argparse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load


def frames(prefix):
	out = []
	for p in glob.glob(prefix + '-*.png'):
		m = re.match(re.escape(prefix) + r'-(\d{4})\.png$', p)
		if m:
			out.append((int(m.group(1)), p))
	return sorted(out)


def to_luma(path, size, band):
	"""Luma of rows y0..y1, box-filtered 2x2 first when the capture is twice
	the size of the test (the SSAA reference)."""
	w, h, c, px = load(path)
	W, H = size
	y0, y1 = band
	out = bytearray(W * (y1 - y0))
	if w == W and h == H:
		o = 0
		for y in range(y0, y1):
			base = y * w * c
			for x in range(W):
				i = base + x * c
				out[o] = (54 * px[i] + 183 * px[i + 1] + 19 * px[i + 2]) >> 8
				o += 1
	elif w == 2 * W and h == 2 * H:
		o = 0
		row = w * c
		for y in range(y0, y1):
			base = 2 * y * row
			for x in range(W):
				i = base + 2 * x * c
				j = i + row
				r = px[i] + px[i + c] + px[j] + px[j + c]
				g = px[i + 1] + px[i + c + 1] + px[j + 1] + px[j + c + 1]
				b = px[i + 2] + px[i + c + 2] + px[j + 2] + px[j + c + 2]
				out[o] = (54 * r + 183 * g + 19 * b) >> 10
				o += 1
	else:
		sys.exit(f'{path}: {w}x{h} is neither the test size {W}x{H} nor twice it')
	return out


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	ap.add_argument('test', help='prefix of the test frames, e.g. shots/t')
	ap.add_argument('ref', help='prefix of the reference frames (2x2 supersampled)')
	ap.add_argument('--band', default=None, help='rows y0,y1 to keep')
	ap.add_argument('--map', default=None, help='write a sparkle heat map to this PNG')
	args = ap.parse_args()

	tf = frames(args.test)
	rf = dict(frames(args.ref))
	if not tf:
		sys.exit(f'no frames match {args.test}-NNNN.png')
	w, h, _, _ = load(tf[0][1])
	band = tuple(int(v) for v in args.band.split(',')) if args.band else (0, h)

	sum_t = sum_r = 0
	n = over16 = over64 = 0
	segments = 0
	prev = None
	heat = None
	maps = []
	for t, path in tf:
		if t not in rf:
			sys.exit(f'no reference frame for {path}')
		lt = to_luma(path, (w, h), band)
		lr = to_luma(rf[t], (w, h), band)
		if prev is not None and t - prev[0] <= 2:
			pt, pr = prev[1], prev[2]
			for i in range(len(lt)):
				dt = lt[i] - pt[i]
				if dt < 0:
					dt = -dt
				dr = lr[i] - pr[i]
				if dr < 0:
					dr = -dr
				sum_t += dt
				sum_r += dr
				e = dt - dr
				if e > 16:
					over16 += 1
					if e > 64:
						over64 += 1
						if args.map:
							heat[i] += 1
			n += len(lt)
		else:
			segments += 1
			if args.map:
				if heat is not None:
					maps.append((seg_first, heat))
				heat = [0] * len(lt)
				seg_first = path
		prev = (t, lt, lr)

	if not n:
		sys.exit('no consecutive pairs - the shots must be one tick apart')
	F = sum_t / sum_r if sum_r else float('inf')
	print(f'{args.test}: {len(tf)} frames in {segments} segments, {n} pixel-frames, rows {band[0]}-{band[1]}')
	print(f'  F {F:.3f}   flicker {1e6 * over16 / n:.0f} ppm   sparkle {1e6 * over64 / n:.0f} ppm'
	      f'   (mean change: test {sum_t / n:.3f}, reference {sum_r / n:.3f} levels)')
	if args.map:
		maps.append((seg_first, heat))
		for k, (first, hm) in enumerate(maps):
			write_map(f'{args.map}-{k + 1}.png', first, w, band, hm)


def write_map(out, first, w, band, heat):
	import zlib, struct
	_, _, c, px = load(first)
	y0, y1 = band
	rows = []
	for y in range(y0, y1):
		row = bytearray(b'\x00')
		for x in range(w):
			i = (y * w + x) * c
			k = heat[(y - y0) * w + x] if heat else 0
			if k:
				row += bytes((min(255, 120 + 45 * k), 0, 0))
			else:
				row += bytes((px[i] // 3, px[i + 1] // 3, px[i + 2] // 3))
		rows.append(bytes(row))
	def chunk(t, d):
		return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
	with open(out, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, y1 - y0, 8, 2, 0, 0, 0))
		        + chunk(b'IDAT', zlib.compress(b''.join(rows), 6)) + chunk(b'IEND', b''))
	print(f'  map: {out}')


if __name__ == '__main__':
	main()
