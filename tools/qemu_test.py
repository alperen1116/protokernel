#!/usr/bin/env python3
"""Boot an image in QEMU (SeaBIOS), type keys, grab screenshot + serial log.
usage: qrun.py IMG OUT_PNG "keys" [wait_s]   (keys: text, \n = Enter)"""
import sys, os, json, socket, subprocess, time, tempfile
from PIL import Image

img, out_png = sys.argv[1], sys.argv[2]
keys = sys.argv[3].encode().decode('unicode_escape') if len(sys.argv) > 3 else ""
wait = float(sys.argv[4]) if len(sys.argv) > 4 else 3.0
d = tempfile.mkdtemp()
sock, serial, ppm = f"{d}/q.sock", f"{d}/serial.log", f"{d}/s.ppm"
p = subprocess.Popen(["qemu-system-x86_64", "-m", "256", "-drive", f"format=raw,file={img}",
    "-display", "none", "-vga", "std", "-serial", f"file:{serial}",
    "-qmp", f"unix:{sock},server,nowait", "-no-reboot"],
    stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
for _ in range(50):
    if os.path.exists(sock): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX); s.connect(sock); f = s.makefile('rw')
def cmd(c, **a):
    f.write(json.dumps({"execute": c, "arguments": a}) + "\n"); f.flush()
    while True:
        r = json.loads(f.readline())
        if "return" in r or "error" in r: return r
f.readline(); cmd("qmp_capabilities")
time.sleep(wait)
KEY = {'\n': 'ret', ' ': 'spc', '/': 'slash', '.': 'dot', '-': 'minus', '>': ['shift', 'dot'], '|': ['shift', 'backslash'],
       ';': 'semicolon', '=': 'equal', '$': ['shift', '4'], '"': ['shift', 'apostrophe'], "'": 'apostrophe', '*': ['shift', '8'], '(': ['shift','9'], ')': ['shift','0'], '_': ['shift','minus'], '~': ['shift','grave'], '&': ['shift','7'], '<': ['shift','comma'], ',': 'comma', ':': ['shift','semicolon'], '?': ['shift','slash'], '!': ['shift','1']}
for ch in keys:
    k = KEY.get(ch, ch.lower() if ch.isupper() is False else None)
    if ch.isupper(): k = ['shift', ch.lower()]
    if k is None: k = ch
    ks = k if isinstance(k, list) else [k]
    cmd("send-key", keys=[{"type": "qcode", "data": x} for x in ks], **{"hold-time": 20})
    time.sleep(0.12)
time.sleep(1.5)
cmd("screendump", filename=ppm); time.sleep(0.5)
Image.open(ppm).save(out_png)
print("screen:", Image.open(out_png).size)
print("--- serial log:"); print(open(serial, errors='replace').read()[-1800:])
p.terminate()
