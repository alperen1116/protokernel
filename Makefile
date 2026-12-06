# protokernel - build
# Usage:
#   make                 -> protokernel.img (10 MB)
#   make IMG_MB=512      -> 512 MB (sparse) image
#   make VERSION=0.7.0     -> set the version string
#   make run             -> run in QEMU
CC      ?= gcc
NASM    ?= nasm
LD      ?= ld
IMG_MB  ?= 10
VERSION ?= 0.8.0
IMG     = protokernel.img

CFLAGS  = -m64 -O2 -Wall -Wextra -std=gnu11 -ffreestanding -fno-pie -fno-pic \
          -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables \
          -fno-tree-loop-distribute-patterns -mgeneral-regs-only -mno-red-zone \
          -nostdlib -DKVERSION=\"$(VERSION)\"

BUILD = build
$(shell mkdir -p $(BUILD))

all: $(IMG)

CSRC = kernel mm fs tty proc syscall arch input usb net
OBJS = $(BUILD)/entry.o $(BUILD)/archasm.o $(addprefix $(BUILD)/,$(addsuffix .o,$(CSRC)))

$(BUILD)/entry.o: src/entry.asm
	@mkdir -p $(BUILD)
	$(NASM) -f elf64 $< -o $@

$(BUILD)/archasm.o: src/arch.asm
	$(NASM) -f elf64 $< -o $@

$(BUILD)/%.o: src/%.c src/kernel.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel.bin: $(OBJS) linker.ld
	$(LD) -m elf_x86_64 -nostdlib -T linker.ld -Map=$(BUILD)/kernel.map -o $@ $(OBJS)

# stage 2 is exactly 2048 bytes; the kernel is linked at 0x10800
$(BUILD)/stage2.bin: src/stage2.asm
	$(NASM) -f bin $< -o $@

userland:
	$(MAKE) -C userland

$(BUILD)/initrd.bin: userland tools/mkinitrd.py
	python3 tools/mkinitrd.py userland/rootfs $@

# kernel.bin is padded to 16 bytes so the initrd starts exactly at __image_end
$(BUILD)/payload.bin: $(BUILD)/stage2.bin $(BUILD)/kernel.bin $(BUILD)/initrd.bin
	cp $(BUILD)/kernel.bin $(BUILD)/kernel.pad
	E=$$(awk '/__image_end = \./ {print $$1}' $(BUILD)/kernel.map); \
	SZ=$$(( E - 0x10800 )); echo "image end: $$E ($$SZ bytes)"; \
	truncate -s $$SZ $(BUILD)/kernel.pad
	cat $(BUILD)/stage2.bin $(BUILD)/kernel.pad $(BUILD)/initrd.bin > $@

$(BUILD)/boot.bin: src/boot.asm $(BUILD)/payload.bin
	KS=$$(( ($$(stat -c %s $(BUILD)/payload.bin) + 511) / 512 )); \
	echo "payload: $$KS sectors"; \
	if [ $$KS -gt 960 ]; then echo "payload too large (>480 KB)"; exit 1; fi; \
	$(NASM) -f bin -DKSECTORS=$$KS $< -o $@

# UEFI loader: kernel + initrd and the font are linked into BOOTX64.EFI
$(BUILD)/kernelimg.bin: $(BUILD)/payload.bin
	tail -c +2049 $(BUILD)/payload.bin > $@

$(BUILD)/BOOTX64.EFI: efi/boot.c efi/font8x16.bin $(BUILD)/kernelimg.bin
	clang -target x86_64-pc-win32-coff -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone \
	      -fshort-wchar -O2 -Wall -DKIMG_PATH=\"$(CURDIR)/$(BUILD)/kernelimg.bin\" \
	      -DFONT_PATH=\"$(CURDIR)/efi/font8x16.bin\" -c efi/boot.c -o $(BUILD)/efiboot.o
	lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /base:0x400000 /out:$@ $(BUILD)/efiboot.o

HAVE_UEFI := $(shell command -v clang >/dev/null 2>&1 && command -v lld-link >/dev/null 2>&1 && echo yes)
ifeq ($(HAVE_UEFI),yes)
EFI_FILE = $(BUILD)/BOOTX64.EFI
else
EFI_FILE = none
$(warning clang/lld-link not found: building a BIOS-only image (install clang and lld for UEFI))
endif

$(IMG): $(BUILD)/boot.bin $(BUILD)/payload.bin $(if $(filter yes,$(HAVE_UEFI)),$(BUILD)/BOOTX64.EFI) tools/mkimage.py
	python3 tools/mkimage.py $(BUILD)/boot.bin $(BUILD)/payload.bin $(EFI_FILE) $@ $(IMG_MB)

run: $(IMG)
	qemu-system-x86_64 -m 256 -drive format=raw,file=$(IMG) -serial stdio

run-uefi: $(IMG)
	qemu-system-x86_64 -m 256 -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive format=raw,file=$(IMG) -serial stdio

clean:
	rm -rf $(BUILD)/* $(IMG)

.PHONY: all run run-uefi clean userland
