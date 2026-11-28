# protokernel - derleme
# Kullanim:
#   make                 -> protokernel.img (2 MB)
#   make IMG_MB=512      -> 512 MB'lik (seyrek) imaj
#   make run             -> QEMU ile calistir
CC      ?= gcc
NASM    ?= nasm
LD      ?= ld
IMG_MB  ?= 2
IMG     = protokernel.img

CFLAGS  = -m32 -O2 -Wall -Wextra -std=gnu11 -ffreestanding -fno-pie -fno-pic \
          -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables \
          -fno-tree-loop-distribute-patterns -mgeneral-regs-only -nostdlib

BUILD = build

all: $(IMG)

$(BUILD)/entry.o: src/entry.asm
	$(NASM) -f elf32 $< -o $@

$(BUILD)/kernel.o: src/kernel.c
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel.bin: $(BUILD)/entry.o $(BUILD)/kernel.o linker.ld
	$(LD) -m elf_i386 -nostdlib -T linker.ld -o $@ $(BUILD)/entry.o $(BUILD)/kernel.o

# asama 2 tam 2048 bayt; cekirdek 0x10800'e baglanir
$(BUILD)/stage2.bin: src/stage2.asm
	$(NASM) -f bin $< -o $@

$(BUILD)/payload.bin: $(BUILD)/stage2.bin $(BUILD)/kernel.bin
	cat $(BUILD)/stage2.bin $(BUILD)/kernel.bin > $@

$(BUILD)/boot.bin: src/boot.asm $(BUILD)/payload.bin
	KS=$$(( ($$(stat -c %s $(BUILD)/payload.bin) + 511) / 512 )); \
	echo "yuk: $$KS sektor"; \
	if [ $$KS -gt 880 ]; then echo "cekirdek cok buyuk (>440 KB)"; exit 1; fi; \
	$(NASM) -f bin -DKSECTORS=$$KS $< -o $@

$(IMG): $(BUILD)/boot.bin $(BUILD)/payload.bin
	truncate -s $(IMG_MB)M $@
	dd if=$(BUILD)/boot.bin    of=$@ conv=notrunc status=none
	dd if=$(BUILD)/payload.bin of=$@ bs=512 seek=1 conv=notrunc status=none
	@echo "uretildi: $@ ($(IMG_MB) MB)"

run: $(IMG)
	qemu-system-i386 -drive format=raw,file=$(IMG) -serial stdio

clean:
	rm -rf $(BUILD)/* $(IMG)

.PHONY: all run clean
