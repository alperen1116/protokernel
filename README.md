# protokernel 0.7.0

A small hobby operating system for x86_64 PCs: its own kernel, its own C library and Core Utils,
and the 2Shell shell as the default login shell. Boots from **legacy BIOS and UEFI (x64)**
from one hybrid image.

> Status: tested in QEMU (SeaBIOS and OVMF) only, not yet on real hardware.

## What is inside
- **Kernel** (`src/`): long mode, GDT/TSS/IDT, PIT, SYSCALL/SYSRET, per-process page tables with
  demand paging, fork/execve/wait, ELF64 loader, signals, pipes, tty with termios, RAM filesystem
  filled from an initrd, framebuffer console with ANSI colours. Linux-style syscall numbers.
- **No commands inside the kernel.** Every command is a separate ELF file in `/bin`.
- **User space** (`userland/`): small libc (`libc.c`), readline replacement (`readline.c`),
  `/bin/init`, and Core Utils: cat chmod clear cp date df dmesg echo env false free grep halt head
  hostname kill ls mkdir mv poweroff ps pwd reboot rm rmdir sleep sync tail tee touch true uname
  uptime wc.
- **2Shell 1.1** (`userland/third_party/2shell`): built unmodified into `/bin/2shell`.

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
    make VERSION=0.7.0
    make run             # QEMU, BIOS
    make run-uefi        # QEMU, OVMF
    python3 tools/qtest.py protokernel.img --shot out.png "ls\n"   # scripted keyboard test

Image: MBR + payload at LBA 1 (BIOS) + 8 MB FAT16 EFI System Partition at LBA 2048 (UEFI).
Write to a USB stick with `dd if=protokernel.img of=/dev/sdX bs=1M` (check the device name!).

## Limits
Payload (kernel + initrd) must stay under ~440 KB. RAM filesystem only (no disk driver yet).
UEFI boot needs the framebuffer below 4 GB. No network, no SMP.

## Licenses
protokernel: your choice (add a LICENSE). 2Shell: its own. The UEFI font is rendered from GNU
Unifont (OFL / GPL with font exception).

## Neutron Desktop Environment (work in progress)

`nwm` is the Neutron Window Manager (version 0.7.0). Run `nwm` from 2Shell. It takes over the screen, keyboard and mouse.

- Win95-style taskbar with a Start menu ("Neutron"), one button per window, clock.
- Overlapping windows: drag by the title bar, minimize, close, Alt+Tab to switch.
- **Terminal**: a real terminal window running 2Shell on a pseudo terminal (colours, Ctrl+C, line editing, history). Up to 4.
- **Files**: browse directories, double-click a file to open it in Notepad.
- **Notepad**: a small text editor (Ctrl+S saves).
- **Processes**: live process list with "End Process".
- **System**: kernel, memory, uptime, screen size.
- Ctrl+Alt+Backspace, or Start > Exit to Console, returns to the text console. Start > Shut Down powers off.

Kernel interfaces it uses:

- `/dev/input` - 8-byte `struct input_event` records (type 1 = key, type 2 = mouse); `ioctl(INPUT_GRAB 0x4900)` redirects the keyboard here.
- `/dev/fb0` - `ioctl(FB_GETINFO 0x4600)` returns width/height/pitch/bpp; `ioctl(FB_MAP 0x4601)` maps the framebuffer at `0x8090000000` (use `syscall(16, ...)`, the address does not fit in an int). The mapping is write-combining (PAT) when the CPU supports it, so full-screen updates are fast.
- `/dev/ptmx0..3` (master) and `/dev/pts0..3` (slave): pseudo terminals. Claim a master with `ioctl(PTY_CLAIM 0x5430)`, give it a size with TIOCSWINSZ, then a program opens the matching `/dev/ptsN`. Bytes written to the master are keystrokes, bytes written to the slave come out of the master.
- Everything is released automatically when the process exits.
