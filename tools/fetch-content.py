#!/usr/bin/env python3
"""Re-fetch the CC0 content batch from content/MANIFEST.json.

The material sets themselves are NOT in the repository - the origin remote is
the public upstream, and `.git` is already around 278 MB without adding a
hundred more. What is committed is this script and the manifest, which together
say exactly what to fetch, from where, and what it must hash to. Anyone with the
repository can reproduce the content tree; nobody has to carry it.

Verifies size and MD5 against the manifest and re-fetches only what is missing
or wrong, so it is safe to run repeatedly.

    tools/fetch-content.py            # fetch anything missing
    tools/fetch-content.py --check    # verify what is there, fetch nothing

Poly Haven's API rejects Python's default user agent with a 403, so this shells
out to curl rather than using urllib.
"""
import json, os, sys, subprocess, hashlib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'content')


def md5(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def main():
    check_only = '--check' in sys.argv
    man = json.load(open(os.path.join(ROOT, 'MANIFEST.json')))
    print(f"batch {man['batch']}: {len(man['files'])} files, "
          f"{man['total_bytes'] / 1048576:.1f} MB, {man['licence']}")

    missing = bad = ok = 0
    for f in man['files']:
        dest = os.path.join(ROOT, f['path'])
        if os.path.exists(dest) and os.path.getsize(dest) == f['size'] and md5(dest) == f['md5']:
            ok += 1
            continue
        if not os.path.exists(dest):
            missing += 1
        else:
            bad += 1
        if check_only:
            print(f"  {'missing' if not os.path.exists(dest) else 'CORRUPT'}: {f['path']}")
            continue
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        print(f"  fetching {f['path']} ({f['size'] / 1048576:.1f} MB)")
        if subprocess.run(['curl', '-sL', '--max-time', '300', '-o', dest, f['url']]).returncode != 0:
            print(f"  FAILED: {f['path']}")
            continue
        if md5(dest) != f['md5']:
            print(f"  HASH MISMATCH after fetch: {f['path']}")

    print(f"{ok} present and verified, {missing} missing, {bad} corrupt")
    return 0 if (check_only or (missing == 0 and bad == 0)) else 1


if __name__ == '__main__':
    sys.exit(main())
