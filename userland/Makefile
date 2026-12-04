# protokernel user space: libc + Core Utils + 2Shell -> rootfs/
UCC     = gcc
UCFLAGS = -m64 -Os -ffreestanding -fno-pie -fno-pic -mcmodel=large -fno-stack-protector \
          -fno-builtin -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wno-unused-result \
          -D_FORTIFY_SOURCE=0 -nostdinc -isystem include -isystem $(shell $(UCC) -print-file-name=include)
ULDFLAGS = -static -no-pie -nostdlib -Wl,-z,max-page-size=16 -Wl,-z,common-page-size=16 -Wl,-N -Wl,--build-id=none -Wl,--gc-sections -T user.ld
B   = build
OUT = rootfs

PROGS = $(patsubst bin/%.c,%,$(wildcard bin/*.c))
LIB   = $(B)/crt0.o $(B)/libc.o $(B)/readline.o

all: $(addprefix $(OUT)/bin/,$(PROGS)) $(OUT)/bin/2shell rootfs-files

$(B)/crt0.o: crt0.S
	@mkdir -p $(B)
	$(UCC) -c $< -o $@
$(B)/%.o: %.c
	@mkdir -p $(B)
	$(UCC) $(UCFLAGS) -c $< -o $@

$(OUT)/bin/%: bin/%.c $(LIB) user.ld
	@mkdir -p $(OUT)/bin
	$(UCC) $(UCFLAGS) $(ULDFLAGS) -o $@ $(LIB) $<
	strip -s $@

# 2Shell is built from its own, unmodified sources
$(OUT)/bin/2shell: $(wildcard third_party/2shell/*.c third_party/2shell/*.h) $(LIB) user.ld
	@mkdir -p $(OUT)/bin
	$(UCC) $(UCFLAGS) -Ithird_party/2shell $(ULDFLAGS) -o $@ $(LIB) third_party/2shell/main.c third_party/2shell/lexer.c third_party/2shell/exec.c
	strip -s $@

rootfs-files:
	@mkdir -p $(OUT)/etc
	@cp -r files/. $(OUT)/ 2>/dev/null || true

clean:
	rm -rf $(B) $(OUT)
.PHONY: all clean rootfs-files
