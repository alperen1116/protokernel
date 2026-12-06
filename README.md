# protokernel 0.8.0

A small hobby operating system for x86_64 PCs: its own kernel, its own C library and Core Utils,
and the Neutron Shell (`nsh`) as the default login shell. Boots from **legacy BIOS and UEFI (x64)**
from one hybrid image.

> Status: tested in QEMU (SeaBIOS and OVMF) only, The actual hardware was also tested on the Lenovo Ideapad Z510, and the results were fantastic.

## What is inside
- **Kernel** (`src/`): long mode, GDT/TSS/IDT, PIT, SYSCALL/SYSRET, per-process page tables with
  demand paging, fork/execve/wait, ELF64 loader, signals, pipes, tty with termios, RAM filesystem
  filled from an initrd, framebuffer console with ANSI colours. Linux-style syscall numbers.
- **No commands inside the kernel.** Every command is a separate ELF file in `/bin`.
- **User space** (`userland/`): small libc (`libc.c`), readline replacement (`readline.c`),
  `/bin/init`, and Core Utils: cat chmod clear cp date df dmesg echo env false free grep halt head
  hostname kill ls mkdir mv poweroff ps pwd reboot rm rmdir sleep sync tail tee touch true uname
  uptime wc.
- **Neutron Shell 2.0** (`nsh`, `userland/third_party/nsh`): pipes, redirection, `&&`/`||`, `$(...)`, globbing, history, tab completion,
  `alias`/`unalias`/`type` built in, blue Neutron prompt. Config `~/.nshrc`, history `~/.nsh_history`.
- **Core utilities** (`userland/bin`, about 90 programs): the basics (ls cat cp mv rm mkdir grep head tail wc ...) plus text tools (sort uniq cut tr sed nl rev tac
  paste comm fold expand strings diff cmp), files (find stat du dd truncate mktemp which basename dirname), checksums (md5sum sha256sum cksum base64 hexdump),
  scripting helpers (printf expr test xargs seq yes time calc factor), system (top killall pgrep lscpu lsusb neofetch cal colors more less).
- The initrd is LZSS-compressed by `tools/mkinitrd.py` and unpacked by the kernel at boot, so the BIOS payload (limit 440 KB) has room for all of this.

## Directory layout (all of them are used)
| Path | Purpose |
|------|---------|
| `/bin`, `/usr/bin`, `/usr/local/bin` | programs (PATH) |
| `/etc` | configuration files from the initrd |
| `/dev` | `null zero tty console kmsg` (kmsg = kernel log, read by `dmesg`) |
| `/tmp` | scratch space (mode 1777) |
| `/home/user` | home directory; the shell starts here |

## Boot
BIOS: `boot.asm` (MBR) -> `stage2.asm` (font, E820, VBE up to 1920x1200, long mode) -> kernel.
UEFI: `\EFI\BOOT\BOOTX64.EFI` (`efi/boot.c`, no gnu-efi) picks a GOP mode, builds the same
low-memory layout, converts the UEFI memory map to E820 form and jumps to the kernel.
Both paths print a boot log that the kernel replays on screen.

| Address  | Contents |
|----------|----------|
| 0x1000   | page tables (4 GB identity map) |
| 0x8000   | 8x16 font (BIOS font, or Unifont-derived in UEFI) |
| 0x9000   | BOOTINFO (framebuffer, E820 count, log length) |
| 0x9600   | boot log; 0x9E00 E820 table |
| 0x10800  | kernel (then initrd, appended) |
| 0x100000 | kernel .bss |
| 0x90000  | boot stack |

## Build (Windows: use WSL)
See `BUILDING.md`. Requires `nasm gcc ld make python3 clang lld-link` (clang/lld only for the UEFI loader).

    make                 # protokernel.img (10 MB hybrid image)
    make VERSION=0.8.0
    make run             # QEMU, BIOS
    make run-uefi        # QEMU, OVMF
    python3 tools/qtest.py protokernel.img --shot out.png "ls\n"   # scripted keyboard test

Image: MBR + payload at LBA 1 (BIOS) + 8 MB FAT16 EFI System Partition at LBA 2048 (UEFI).
Write to a USB stick with `dd if=protokernel.img of=/dev/sdX bs=1M` (check the device name!).

## Limits
Payload (kernel + initrd) must stay under ~440 KB. RAM filesystem only (no disk driver yet).
UEFI boot needs the framebuffer below 4 GB. No network, no SMP.

## Licenses
protokernel: your choice (add a LICENSE). Neutron Shell: its own. The UEFI font is rendered from GNU
Unifont (OFL / GPL with font exception).

## Neutron Desktop Environment (work in progress)

`nwm` is the Neutron Window Manager (version 0.8.0). `init` starts it first at boot; if it cannot start (no framebuffer) or you leave it, the console shell runs, and `exit` in that shell brings the desktop back. It takes over the screen, keyboard and mouse.

The look is Mac OS X (Aqua) inspired:

- Menu bar on top: Neutron menu (About, System, Processes, Exit to Console, Shut Down), the active application's name, File (new Terminal / Files / Notepad, Close) and Window (Minimize, Zoom, window list) menus, clock. The Windows key opens the Neutron menu; arrows and Enter work in menus.
- Dock at the bottom with Files, Terminal, Notepad, Processes and System; a dot marks running apps, clicking restores or opens.
- Desktop icons (right side): Neutron HD, Home, Terminal, Notepad, plus every file and folder in /home/user. Double-click opens them (files in Notepad, folders in Files).
- Windows with red / yellow / green buttons (close, minimize, zoom), soft shadows, drag by the title bar, Alt+Tab to switch.
- **Terminal**: a real terminal window running Neutron Shell on a pseudo terminal (colours, Ctrl+C, line editing, history). Up to 4.
- **Files**: browse directories, double-click a file to open it in Notepad.
- **Notepad**: a small text editor (Ctrl+S saves).
- **Processes**: live process list with "End Process".
- **System**: kernel, memory, uptime, screen size.
- Ctrl+Alt+Backspace, or Neutron > Exit to Console, returns to the text console.

Kernel interfaces it uses:

- `/dev/input` - 8-byte `struct input_event` records (type 1 = key, type 2 = mouse); `ioctl(INPUT_GRAB 0x4900)` redirects the keyboard here.
- `/dev/fb0` - `ioctl(FB_GETINFO 0x4600)` returns width/height/pitch/bpp; `ioctl(FB_MAP 0x4601)` maps the framebuffer at `0x8090000000` (use `syscall(16, ...)`, the address does not fit in an int). The mapping is write-combining (PAT) when the CPU supports it, so full-screen updates are fast.
- `/dev/ptmx0..3` (master) and `/dev/pts0..3` (slave): pseudo terminals. Claim a master with `ioctl(PTY_CLAIM 0x5430)`, give it a size with TIOCSWINSZ, then a program opens the matching `/dev/ptsN`. Bytes written to the master are keystrokes, bytes written to the slave come out of the master.
- Everything is released automatically when the process exits.

### Software installer and npk (0.8.0)

`npk` is a tiny package manager that installs only from local `.npk` files (no network). Commands: `npk avail`, `list`, `info`, `install [-f] FILE|NAME`, `remove NAME`, `files NAME`. It searches /usr/share/packages, /home/user and /tmp. Installed packages are tracked in /var/lib/npk. Packages are built with `tools/mknpk.py` from `userland/packages/*/` (sample packages: guess, fortune, matrix, neutron-docs; programs in `userland/pkgsrc/`).

The **Software** app (dock, Neutron menu) lists available packages and installs, removes or opens them.

Other 0.8.0 desktop changes: Files shows folders as icons with a scrollbar, Up/Home buttons; new Neutron menu (Software, Desktop Background with 4 styles, desktop icons toggle, Force Quit, Restart); right-click context menu; resizable windows (grip), double-click title to zoom; 300-line terminal scrollback (Shift+PgUp/PgDn); settings saved in /home/user/.nwmrc.

## Networking foundation (0.8.0)

`src/net.c` is the base of the network stack: a small NIC driver layer (Intel e1000 and Realtek RTL8139, both tested in QEMU, plus a Realtek RTL8168/8111 driver that is written from the datasheet and NOT tested on real hardware yet), Ethernet, ARP, IPv4 and ICMP echo, polled from the 100 Hz timer. Every Ethernet controller found on PCI is logged (`dmesg | grep net`), also those without a driver yet. Configuration is static: `ifconfig eth0 10.0.2.15 255.255.255.0 10.0.2.2`, then `ping 10.0.2.2` (QEMU: `-netdev user,id=n0 -device e1000,netdev=n0`). System calls 403 (info), 404 (configure), 405 (ping).

Not done yet: DHCP, UDP, TCP, DNS, sockets, TLS, Wi-Fi, network use in npk. There is no single "universal" NIC driver: each chip family needs its own, so new ones are added to the table in `net_init()`.

## USB (0.8.0)

Mice are now driven through their HID report descriptor (report protocol: 8/12/16-bit axes, report IDs), so wireless 2.4 GHz receivers work; keyboards still use the boot protocol.

An xHCI driver (`src/usb.c`) finds USB 1.1/2.0/3.x devices on the root ports at boot and drives **HID keyboards and mice**
(boot protocol). Run `lsusb` to list what was found and `dmesg | grep usb` for the details.

Not supported yet: USB hubs (a device behind a hub is not seen), hot-plug (plug the device in before booting),
EHCI/OHCI/UHCI-only controllers, mass storage, other HID devices. On Intel Lynx Point / Panther Point chipsets the
USB 2.0 ports are switched from EHCI to xHCI automatically. USB keyboards do not auto-repeat yet.
