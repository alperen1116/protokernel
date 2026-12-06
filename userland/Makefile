# protokernel user space: libc + Core Utils + Neutron Shell -> rootfs/
UCC     = gcc
UCFLAGS = -m64 -Os -ffreestanding -fno-pie -fno-pic -mcmodel=large -fno-stack-protector \
          -fno-builtin -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wno-unused-result \
          -D_FORTIFY_SOURCE=0 -nostdinc -isystem include -isystem $(shell $(UCC) -print-file-name=include)
ULDFLAGS = -static -no-pie -nostdlib -Wl,-z,max-page-size=16 -Wl,-z,common-page-size=16 -Wl,-N -Wl,--build-id=none -Wl,--gc-sections -T user.ld
B   = build
OUT = rootfs

PROGS = $(patsubst bin/%.c,%,$(wildcard bin/*.c))
LIB   = $(B)/crt0.o $(B)/libc.o $(B)/readline.o

all: $(addprefix $(OUT)/bin/,$(PROGS)) $(OUT)/bin/nsh rootfs-files pkgs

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

# Neutron Shell (nsh) is built from its own sources
$(OUT)/bin/nsh: $(wildcard third_party/nsh/*.c third_party/nsh/*.h) $(LIB) user.ld
	@mkdir -p $(OUT)/bin
	$(UCC) $(UCFLAGS) -Ithird_party/nsh $(ULDFLAGS) -o $@ $(LIB) third_party/nsh/main.c third_party/nsh/lexer.c third_party/nsh/exec.c
	strip -s $@

PKGPROGS = $(patsubst pkgsrc/%.c,%,$(wildcard pkgsrc/*.c))
$(B)/pkgbin/%: pkgsrc/%.c $(LIB) user.ld
	@mkdir -p $(B)/pkgbin
	$(UCC) $(UCFLAGS) $(ULDFLAGS) -o $@ $(LIB) $<
	strip -s $@

# packages/NAME/{npk.info,root/} -> rootfs/usr/share/packages/NAME.npk (program sources live in pkgsrc/)
pkgs: $(addprefix $(B)/pkgbin/,$(PKGPROGS))
	@mkdir -p $(OUT)/usr/share/packages
	@for p in $(PKGPROGS); do mkdir -p packages/$$p/root/usr/bin; cp $(B)/pkgbin/$$p packages/$$p/root/usr/bin/$$p; done
	@for d in packages/*/; do n=$$(basename $$d); python3 ../tools/mknpk.py $$d $(OUT)/usr/share/packages/$$n.npk; done

rootfs-files:
	@mkdir -p $(OUT)/etc
	@cp -r files/. $(OUT)/ 2>/dev/null || true

clean:
	rm -rf $(B) $(OUT)
	rm -rf packages/*/root/usr/bin
.PHONY: all clean rootfs-files pkgs
