# Building protokernel 0.7.6 (WSL / Debian / Ubuntu)

    sudo apt update
    sudo apt install build-essential nasm python3 clang lld

    # IMPORTANT in WSL: work inside the Linux filesystem (~/), not /mnt/c/...
    unzip protokernel-0.7.6-src.zip -d ~/ && cd ~/protokernel
    make
    # -> protokernel.img (BIOS + UEFI), build/BOOTX64.EFI (stand-alone UEFI loader)

Without `clang`/`lld` you get a BIOS-only image. Copy the result to Windows with
`cp protokernel.img /mnt/c/Users/<you>/Desktop/` and write it with Rufus (DD Image mode).

Optional: `sudo apt install qemu-system-x86 ovmf` then `make run` / `make run-uefi`.
If `make` reports strange errors, the files probably have Windows (CRLF) line endings:
`sudo apt install dos2unix && find . -type f \( -name '*.c' -o -name '*.h' -o -name '*.asm' -o -name '*.S' -o -name '*.ld' -o -name '*.py' -o -name Makefile \) -exec dos2unix {} +`
