#!/usr/bin/env python3
"""The game's memory and the machine's heat, beside a soak.

The soak's frame log (WIPEOUT_FRAME_LOG, test/soak.py) says how long each
frame took; this says what else changed while it ran. Two things:

- THE GAME'S MEMORY, sampled on a fixed interval. A leak is recognised by
  REGULARITY, not by size (CLAUDE.md: QuakeM5's was 2,064 KB every 25 seconds
  without once varying, 23 MB over five minutes, which would have passed for
  ordinary variation) - so the report prints the change per stretch, not just
  the two ends. Read the PHYSICAL FOOTPRINT (Activity Monitor's "Memory",
  proc_pid_rusage), not the resident size: under memory pressure macOS
  compresses a process's pages and its resident size FALLS - measured, 508 MB
  to 315 MB over a soak - while the footprint keeps counting them, and it
  counts the Metal buffers and textures too. Run without the Metal
  validation layer, which grows memory on its own.
- THE THERMAL STATE (NSProcessInfo: 0 nominal, 1 fair, 2 serious, 3 critical),
  system-wide. This machine is a fanless MacBook Air: a GPU held flat out for
  ten minutes heats it until it slows, and the frame log alone cannot say
  whether a later frame was slower for its content or for the heat.

    test/soak_monitor.py record out.csv [--every 5] [--for 660] [--match build-xcode/Debug/wipeout]
    test/soak_monitor.py report out.csv [--per 60]

`--match` is a `pgrep -f` pattern for the game; it is looked up every sample,
so recording can start before the game does. Standard library only (ps, and
the thermal state through the Objective-C runtime with ctypes).
"""
import sys, os, subprocess, time, argparse, csv, ctypes, ctypes.util


def thermal_reader():
	"""NSProcessInfo.processInfo.thermalState, or None if it cannot be read."""
	try:
		objc = ctypes.cdll.LoadLibrary(ctypes.util.find_library('objc'))
		ctypes.cdll.LoadLibrary('/System/Library/Frameworks/Foundation.framework/Foundation')
		objc.objc_getClass.restype = ctypes.c_void_p
		objc.objc_getClass.argtypes = [ctypes.c_char_p]
		objc.sel_registerName.restype = ctypes.c_void_p
		objc.sel_registerName.argtypes = [ctypes.c_char_p]
		# objc_msgSend must be called through a prototype of the method's own
		# shape on arm64, so one for each return type.
		send = ctypes.cast(objc.objc_msgSend, ctypes.c_void_p).value
		send_obj = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)(send)
		send_long = ctypes.CFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p)(send)
		info = send_obj(objc.objc_getClass(b'NSProcessInfo'), objc.sel_registerName(b'processInfo'))
		sel = objc.sel_registerName(b'thermalState')
		return lambda: int(send_long(info, sel))
	except Exception:
		return None


class RusageInfoV2(ctypes.Structure):
	_fields_ = [('uuid', ctypes.c_uint8 * 16)] + [(n, ctypes.c_uint64) for n in (
		'user_time', 'system_time', 'pkg_idle_wkups', 'interrupt_wkups', 'pageins',
		'wired_size', 'resident_size', 'phys_footprint', 'proc_start_abstime',
		'proc_exit_abstime', 'child_user_time', 'child_system_time',
		'child_pkg_idle_wkups', 'child_interrupt_wkups', 'child_pageins',
		'child_elapsed_abstime', 'diskio_bytesread', 'diskio_byteswritten')]


def footprint_reader():
	"""A process's physical footprint in bytes (proc_pid_rusage, RUSAGE_INFO_V2),
	or None if it cannot be read."""
	try:
		libc = ctypes.CDLL(ctypes.util.find_library('c'))
		rusage = libc.proc_pid_rusage
		rusage.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
		rusage.restype = ctypes.c_int

		def read(pid):
			ri = RusageInfoV2()
			return ri.phys_footprint if rusage(int(pid), 2, ctypes.byref(ri)) == 0 else None
		return read
	except Exception:
		return None


def record(path, every, duration, match):
	thermal = thermal_reader()
	footprint = footprint_reader()
	start = time.time()
	with open(path, 'w', newline='') as f:
		w = csv.writer(f)
		w.writerow(['t', 'pid', 'rss_kb', 'footprint_kb', 'thermal'])
		while time.time() - start < duration:
			# Not this process: with --match on its own command line, pgrep -f
			# finds the monitor too, and it would record itself.
			pids = [p for p in subprocess.run(['pgrep', '-f', match], capture_output=True, text=True).stdout.split()
			        if int(p) != os.getpid()]
			pid = pids[0] if pids else ''
			rss, fp = '', ''
			if pid:
				rss = subprocess.run(['ps', '-o', 'rss=', '-p', pid], capture_output=True, text=True).stdout.strip()
				b = footprint(pid) if footprint else None
				fp = str(b // 1024) if b is not None else ''
			w.writerow([f'{time.time() - start:.1f}', pid, rss, fp, thermal() if thermal else ''])
			f.flush()
			time.sleep(every)


def report(path, per):
	rows = []
	with open(path) as f:
		reader = csv.DictReader(f)
		# The footprint where the log has it (the resident size is printed as
		# well, but it is not a leak measure - see the top of this file).
		key = 'footprint_kb' if 'footprint_kb' in (reader.fieldnames or []) else 'rss_kb'
		for r in reader:
			th = int(r['thermal']) if r['thermal'] != '' else None
			rows.append((float(r['t']), int(r[key]) if r[key] else None, th,
			             int(r['rss_kb']) if r['rss_kb'] else None))
	if not rows:
		sys.exit('no samples')
	names = {0: 'nominal', 1: 'fair', 2: 'serious', 3: 'critical'}
	what = 'physical footprint' if key == 'footprint_kb' else 'resident memory'
	mem = [(t, kb) for t, kb, _, _ in rows if kb is not None]
	if mem:
		print(f'{what}: {mem[0][1] / 1024:.1f} MB at {mem[0][0]:.0f} s -> {mem[-1][1] / 1024:.1f} MB at {mem[-1][0]:.0f} s'
		      f', peak {max(kb for _, kb in mem) / 1024:.1f} MB')
	if key == 'footprint_kb':
		res = [(t, kb) for t, _, _, kb in rows if kb is not None]
		if res:
			print(f'resident size, for comparison: {res[0][1] / 1024:.1f} -> {res[-1][1] / 1024:.1f} MB')
	rows = [r[:3] for r in rows]
	th = [(t, s) for t, _, s in rows if s is not None]
	if th:
		changes = [th[0]] + [th[i] for i in range(1, len(th)) if th[i][1] != th[i - 1][1]]
		print('thermal state: ' + ', '.join(f'{names.get(s, s)} from {t:.0f} s' for t, s in changes))
	print(f'by stretch of {per:g} s (start, memory MB at its end, change MB, worst thermal state):')
	t0, k, prev = rows[0][0], 0, None
	while t0 + k * per <= rows[-1][0]:
		a, b = t0 + k * per, t0 + (k + 1) * per
		part = [r for r in rows if a <= r[0] < b]
		k += 1
		if not part:
			continue
		kbs = [kb for _, kb, _ in part if kb is not None]
		ths = [s for _, _, s in part if s is not None]
		end = kbs[-1] / 1024 if kbs else None
		change = f'{end - prev:+7.2f}' if end is not None and prev is not None else '      -'
		print(f'  {a:7.0f}  {end if end is not None else float("nan"):8.1f}  {change}  {names.get(max(ths), max(ths)) if ths else "-"}')
		if end is not None:
			prev = end


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	sub = ap.add_subparsers(dest='cmd', required=True)
	r = sub.add_parser('record')
	r.add_argument('out')
	r.add_argument('--every', type=float, default=5.0)
	r.add_argument('--for', dest='duration', type=float, default=660.0)
	r.add_argument('--match', default='build-xcode/Debug/wipeout')
	p = sub.add_parser('report')
	p.add_argument('log')
	p.add_argument('--per', type=float, default=60.0)
	a = ap.parse_args()
	if a.cmd == 'record':
		record(a.out, a.every, a.duration, a.match)
	else:
		report(a.log, a.per)


if __name__ == '__main__':
	main()
