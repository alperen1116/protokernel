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
raw = b'PRKINIT1' + struct.pack('<II', len(ents), len(body)) + body

def lzss(d):
    """flag byte (LSB first): 1 = literal, 0 = match (12-bit distance, 4-bit length-3)."""
    out = bytearray(); n = len(d); i = 0
    head = {}; items = []
    def key(k): return d[k:k + 3]
    while i < n:
        best_len, best_d = 0, 0
        if i + 3 <= n:
            for cand in reversed(head.get(key(i), [])[-48:]):
                dist = i - cand
                if dist > 4095: break
                l = 3
                while l < 18 and i + l < n and d[cand + l] == d[i + l]: l += 1
                if l > best_len: best_len, best_d = l, dist
                if l == 18: break
        step = best_len if best_len >= 3 else 1
        items.append((best_d, best_len) if best_len >= 3 else d[i])
        for k in range(i, min(i + step, n - 2)): head.setdefault(key(k), []).append(k)
        i += step
    for g in range(0, len(items), 8):
        grp = items[g:g + 8]; flags = 0; blob = bytearray()
        for b, it in enumerate(grp):
            if isinstance(it, int): flags |= 1 << b; blob.append(it)
            else: dist, l = it; blob += bytes([dist & 255, (dist >> 8) | ((l - 3) << 4)])
        out.append(flags); out += blob
    return bytes(out)

comp = lzss(raw)
open(out, 'wb').write(b'PRKINIZ1' + struct.pack('<II', len(raw), len(comp)) + comp)
print(f"initrd: {len(ents)} entries, {len(raw)} bytes, compressed to {len(comp)}")
