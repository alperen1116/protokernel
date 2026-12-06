#!/usr/bin/env python3
"""qtest.py IMG [--uefi] [--shot out.png] [--wait S] TEXT...
Boots IMG in QEMU, waits, types each TEXT (use \\n for Enter, ^C for Ctrl+C), takes a screenshot,
prints the serial log. Keyboard goes through QMP send-key (real PS/2 path)."""
import json, socket, subprocess, sys, time, os, tempfile
args = sys.argv[1:]
img = args.pop(0); uefi = False; shot = None; wait = 8.0; extra = []; mdev = None
while args and args[0].startswith('--'):
    o = args.pop(0)
    if o == '--uefi': uefi = True
    elif o == '--shot': shot = args.pop(0)
    elif o == '--wait': wait = float(args.pop(0))
    elif o == '--qemu': extra = args.pop(0).split()
    elif o == '--mdev': mdev = args.pop(0)
d = tempfile.mkdtemp(); sock = d + '/qmp'; ser = d + '/ser'
cmd = ['qemu-system-x86_64', '-m', '256', '-drive', 'format=raw,file=' + img, '-serial', 'file:' + ser,
       '-display', 'none'] + extra + ['-qmp', 'unix:' + sock + ',server,nowait', '-no-reboot']
if uefi:
    import shutil
    shutil.copy('/usr/share/OVMF/OVMF_VARS_4M.fd', d + '/vars.fd')
    cmd += ['-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
            '-drive', 'if=pflash,format=raw,file=' + d + '/vars.fd']
p = subprocess.Popen(cmd)
for _ in range(50):
    if os.path.exists(sock): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX); s.connect(sock); f = s.makefile('rw')
def rpc(c, **a):
    f.write(json.dumps({'execute': c, 'arguments': a}) + '\n'); f.flush()
    while True:
        r = json.loads(f.readline())
        if 'return' in r or 'error' in r: return r
f.readline(); rpc('qmp_capabilities')
SH = {'!':'1','@':'2','#':'3','$':'4','%':'5','^':'6','&':'7','*':'8','(':'9',')':'0','_':'minus','+':'equal',
      '{':'bracket_left','}':'bracket_right','|':'backslash',':':'semicolon','"':'apostrophe','<':'comma','>':'dot','?':'slash','~':'grave_accent'}
PL = {' ':'spc','-':'minus','=':'equal','[':'bracket_left',']':'bracket_right','\\':'backslash',';':'semicolon',"'":'apostrophe',
      ',':'comma','.':'dot','/':'slash','`':'grave_accent','\n':'ret','\t':'tab'}
def key(*qs): rpc('send-key', keys=[{'type':'qcode','data':q} for q in qs], **{'hold-time': 40})
def typ(t):
    i = 0
    while i < len(t):
        c = t[i]
        if c == '^' and i + 1 < len(t): key('ctrl', t[i+1].lower()); i += 2; continue
        if c == '\\' and t[i+1:i+2] == 'n': key('ret'); i += 2; continue
        if c.isupper(): key('shift', c.lower())
        elif c in SH: key('shift', SH[c])
        elif c == '\x1b': key('esc')
        elif c in PL: key(PL[c])
        else: key(c)
        time.sleep(0.05); i += 1
time.sleep(wait)
def mouse(t):                      # "@m DX DY" relative move, "@d" left down, "@u" left up
    w = t.split()
    if w[0] == '@m':
        kw = {'device': mdev} if mdev else {}
        rpc('input-send-event', events=[{'type':'rel','data':{'axis':'x','value':int(w[1])}},
                                        {'type':'rel','data':{'axis':'y','value':int(w[2])}}], **kw)
    else:
        kw = {'device': mdev} if mdev else {}
        rpc('input-send-event', events=[{'type':'btn','data':{'down': w[0] == '@d', 'button':'left'}}], **kw)
for t in args:
    if t.startswith('@'): mouse(t); time.sleep(0.3)
    else: typ(t); time.sleep(1.5)
time.sleep(1)
if shot: rpc('screendump', filename=os.path.abspath(shot), format='png')
time.sleep(0.5); p.terminate()
print(open(ser, errors='replace').read()[-3000:])
