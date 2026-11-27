#!/usr/bin/env python3
"""The vector audit's score: the share of each capture that is magenta.

Under WIPEOUT_VECTOR_AUDIT=1 a vector frame paints every picture - a textured
sprite, a bitmap glyph, an icon - flat magenta (VECTOR_COMPLETE.md step 0).
This counts them: python3 test/vecaudit.py shots/*.png. Target: 0.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load

def share(path):
	w, h, ch, px = load(path)
	n = 0
	for i in range(0, w * h * ch, ch):
		r, g, b = px[i], px[i + 1], px[i + 2]
		if r > 110 and b > 110 and g < 0.1 * min(r, b):
			n += 1
	return n, w * h

if __name__ == '__main__':
	worst = 0.0
	for p in sys.argv[1:]:
		n, t = share(p)
		worst = max(worst, 100.0 * n / t)
		print('%-40s %7d px  %6.3f%%' % (os.path.basename(p), n, 100.0 * n / t))
	print('worst %.3f%%' % worst)
