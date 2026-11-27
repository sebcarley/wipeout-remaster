#!/usr/bin/env python3
"""WipEout 3's announcer: its VAG samples live inside the program file.

    python3 test/wo3voices.py "path/to/WipEout 3 - Special Edition (Europe).cue"

Writes wipeout3/sound/<name>.vag for each named sample, which sfx.c loads at
boot, and for the ones whose header has had its magic and name wiped
(unnamed1, unnamed2...) a .vag and a .wav to listen to. Nothing is copied into
the repository: wipeout3/ is git-ignored. Standard library only.
"""
import glob, os, re, struct, sys, wave
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract2097 as dt

TAB = [(0, 0), (60, 0), (115, -52), (98, -55), (122, -60)]


def decode(data):
	h0 = h1 = 0
	out = []
	for b in range(0, len(data) - 15, 16):
		shift = data[b] & 15
		pred = min(data[b] >> 4, 4)
		for byte in data[b + 2:b + 16]:
			for nib in (byte & 15, byte >> 4):
				s = nib << 12
				if s & 0x8000:
					s -= 0x10000
				s >>= shift
				s += (h0 * TAB[pred][0] + h1 * TAB[pred][1]) >> 6
				h1, h0 = h0, s
				out.append(max(-32768, min(32767, s)))
		if data[b + 1] & 1:
			break
	return out


def main():
	cue = sys.argv[1] if len(sys.argv) > 1 else glob.glob(os.path.expanduser('~/Downloads/Games/WipEout 3*/WipEout 3*/*.cue'))[0]
	disc = dt.Disc(dt.data_track(cue))
	lba, size = disc.files['/SCES_028.45']
	exe = disc.extent(lba, size)
	# An optional second argument: the wipeout3 folder to write into.
	out = os.path.join(sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'wipeout3'), 'sound')
	os.makedirs(out, exist_ok=True)
	first = exe.find(b'activted') - 32
	unnamed = 0
	p = first
	# The voice block: header after header, the magic and name wiped on some.
	while p + 48 < len(exe):
		n = struct.unpack('>I', exe[p + 12:p + 16])[0]
		rate = struct.unpack('>I', exe[p + 16:p + 20])[0]
		if not (rate in (11025, 15000, 22050) and 16 <= n < 200000):
			break
		name = exe[p + 32:p + 48].split(b'\0')[0].decode('ascii', 'replace')
		body = exe[p + 48:p + 48 + n]
		if not name:
			unnamed += 1
			name = 'unnamed%d' % unnamed
			pcm = decode(body)
			with wave.open(os.path.join(out, name + '.wav'), 'wb') as w:
				w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
				w.writeframes(struct.pack('<%dh' % len(pcm), *pcm))
		with open(os.path.join(out, name + '.vag'), 'wb') as f:
			f.write(b'VAGp' + exe[p + 4:p + 48] + body)
		print('%-10s %6d bytes %5d Hz %.2f s' % (name, n, rate, n / 16 * 28 / rate))
		p += 48 + n


if __name__ == '__main__':
	main()
