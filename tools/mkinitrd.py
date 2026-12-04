#!/usr/bin/env python3
"""mkinitrd.py - pack a directory tree into a PRKINIT1 archive.
usage: mkinitrd.py ROOTDIR OUTFILE
Files under bin/ and usr/bin/ get mode 0755, others 0644 (override: .modes file)."""
import os, struct, sys
root, out = sys.argv[1], sys.argv[2]
ents = []
for d, dirs, files in os.walk(root):
    dirs.sort()
    rel = os.path.relpath(d, root)
    if rel != '.': ents.append(('D', '/' + rel, 0o755, b''))
    for f in sorted(files):
        p = os.path.join(d, f)
        r = '/' + os.path.relpath(p, root)
        mode = 0o755 if os.access(p, os.X_OK) else 0o644
        ents.append(('F', r, mode, open(p, 'rb').read()))
body = b''
for k, path, mode, data in ents:
    pb = path.encode()
    body += struct.pack('<BBHHHI', ord(k), 0, mode, len(pb), 0, len(data)) + pb + data
    body += b'\0' * (-len(body) % 4)
open(out, 'wb').write(b'PRKINIT1' + struct.pack('<II', len(ents), len(body)) + body)
print(f"initrd: {len(ents)} entries, {len(body)} bytes")
