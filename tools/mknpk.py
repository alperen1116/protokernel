#!/usr/bin/env python3
"""mknpk.py PKGDIR OUT.npk - build a Neutron package.
PKGDIR/npk.info   header lines (name, version, desc, run)
PKGDIR/root/...   files, installed under /  (mode 0755 for executables, else 0644)"""
import os, struct, sys
src, out = sys.argv[1], sys.argv[2]
info = {}
for line in open(os.path.join(src, 'npk.info')):
    if ':' in line:
        k, v = line.split(':', 1); info[k.strip()] = v.strip()
for need in ('name', 'version', 'desc'):
    if need not in info: sys.exit(f"mknpk: {src}/npk.info lacks '{need}'")
head = 'NPK1\n' + ''.join(f"{k}: {info[k]}\n" for k in ('name', 'version', 'desc', 'run') if k in info) + '\n'
if len(head) > 1900: sys.exit('mknpk: header too long')
body = b''
root = os.path.join(src, 'root')
for d, dirs, files in os.walk(root):
    dirs.sort()
    rel = os.path.relpath(d, root)
    if rel != '.' and not files and not dirs:
        p = ('/' + rel).encode(); body += struct.pack('<BHHI', ord('D'), 0o755, len(p), 0) + p
    for f in sorted(files):
        fp = os.path.join(d, f); p = ('/' + os.path.relpath(fp, root)).encode(); data = open(fp, 'rb').read()
        mode = 0o755 if os.access(fp, os.X_OK) else 0o644
        body += struct.pack('<BHHI', ord('F'), mode, len(p), len(data)) + p + data
os.makedirs(os.path.dirname(out) or '.', exist_ok=True)
open(out, 'wb').write(head.encode() + body)
print(f"npk: {info['name']} {info['version']} -> {out} ({len(head) + len(body)} bytes)")
