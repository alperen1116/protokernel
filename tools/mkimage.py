#!/usr/bin/env python3
"""mkimage.py BOOT.BIN PAYLOAD.BIN BOOTX64.EFI OUT.IMG SIZE_MB

Builds the hybrid protokernel.img:
  LBA 0        MBR boot code (legacy BIOS) + partition table (entry 1 = EFI System Partition)
  LBA 1..      payload for BIOS boot (stage 2 + kernel + initrd)
  LBA 2048..   FAT16 EFI System Partition holding \\EFI\\BOOT\\BOOTX64.EFI (UEFI x64 boot)
"""
import struct, sys

boot, payload, efi, out, size_mb = sys.argv[1:6]
SECTOR = 512
ESP_START = 2048
ESP_SECTORS = 16384                         # 8 MB, FAT16 with 1 sector per cluster
total = max(int(size_mb) * 1024 * 1024 // SECTOR, ESP_START + ESP_SECTORS)

if efi == 'none': total = max(int(size_mb) * 1024 * 1024 // SECTOR, 4096)
img = bytearray(total * SECTOR)
mbr = bytearray(open(boot, 'rb').read())
assert len(mbr) == 512
pl = open(payload, 'rb').read()
assert (len(pl) + 511) // 512 < ESP_START - 1, "payload overlaps the ESP"
img[1 * SECTOR:1 * SECTOR + len(pl)] = pl

have_efi = efi != 'none'
# partition table: entry 1 (raw payload, from boot.asm) stays; entry 2 = the EFI System Partition
assert not any(mbr[462:510]), "partition table entry 2 is not free"
if have_efi:
    mbr[462:478] = struct.pack('<B3sB3sII', 0x00, b'\xfe\xff\xff', 0xEF, b'\xfe\xff\xff', ESP_START, ESP_SECTORS)
img[0:512] = mbr

if not have_efi:
    open(out, 'wb').write(img)
    print(f"built: {out} (BIOS only, {total * SECTOR // 1024} KB)")
    sys.exit(0)

# ---- FAT16 -------------------------------------------------------------
RESERVED, NFATS, ROOT_ENTRIES = 1, 2, 512
FAT_SECTORS = (ESP_SECTORS * 2 + 511) // 512 + 1
ROOT_SECTORS = ROOT_ENTRIES * 32 // SECTOR
DATA_START = RESERVED + NFATS * FAT_SECTORS + ROOT_SECTORS
vol = bytearray(ESP_SECTORS * SECTOR)

bs = bytearray(512)
bs[0:3] = b'\xeb\x3c\x90'
bs[3:11] = b'PROTOKRN'
struct.pack_into('<HBHBHHBHHHII', bs, 11, SECTOR, 1, RESERVED, NFATS, ROOT_ENTRIES, 0, 0xF8,
                 FAT_SECTORS, 63, 255, ESP_START, ESP_SECTORS)
struct.pack_into('<BBBI11s8s', bs, 36, 0x80, 0, 0x29, 0x50524B31, b'PROTOKERNEL', b'FAT16   ')
bs[510:512] = b'\x55\xaa'
vol[0:512] = bs

fat = bytearray(FAT_SECTORS * SECTOR)
struct.pack_into('<HH', fat, 0, 0xFFF8, 0xFFFF)
next_cluster = 2

def alloc(data_len):
    """allocate a cluster chain for data_len bytes; returns (first cluster, [clusters])"""
    global next_cluster
    n = max(1, (data_len + SECTOR - 1) // SECTOR)
    cl = list(range(next_cluster, next_cluster + n))
    next_cluster += n
    for i, c in enumerate(cl):
        struct.pack_into('<H', fat, c * 2, cl[i + 1] if i + 1 < n else 0xFFFF)
    return cl[0], cl

def write_chain(cl, data):
    for i, c in enumerate(cl):
        off = (DATA_START + c - 2) * SECTOR
        vol[off:off + SECTOR] = data[i * SECTOR:(i + 1) * SECTOR].ljust(SECTOR, b'\0')

def dirent(name, attr, cluster, size):
    return struct.pack('<11sBBBHHHHHHHI', name.ljust(11).encode(), attr, 0, 0, 0, 0x21, 0x21, 0, 0, 0x21, 0x21, cluster, size)[:32] if False else \
        name.ljust(11).encode() + struct.pack('<BBBHHHHHHHI', attr, 0, 0, 0, 0x5C21, 0x5C21, 0, 0, 0x5C21, cluster, size)

efi_data = open(efi, 'rb').read()
f_cl, f_chain = alloc(len(efi_data)); write_chain(f_chain, efi_data)
boot_cl, boot_chain = alloc(1)
efi_cl, efi_chain = alloc(1)
write_chain(boot_chain, dirent('.', 0x10, boot_cl, 0) + dirent('..', 0x10, efi_cl, 0) + dirent('BOOTX64 EFI', 0x20, f_cl, len(efi_data)))
write_chain(efi_chain, dirent('.', 0x10, efi_cl, 0) + dirent('..', 0x10, 0, 0) + dirent('BOOT', 0x10, boot_cl, 0))
root = dirent('EFI', 0x10, efi_cl, 0)
off = (RESERVED + NFATS * FAT_SECTORS) * SECTOR
vol[off:off + len(root)] = root
assert next_cluster < ESP_SECTORS, "EFI file does not fit"
for k in range(NFATS):
    o = (RESERVED + k * FAT_SECTORS) * SECTOR
    vol[o:o + len(fat)] = fat

img[ESP_START * SECTOR:(ESP_START + ESP_SECTORS) * SECTOR] = vol
open(out, 'wb').write(img)
print(f"built: {out} ({total * SECTOR // 1024 // 1024} MB), ESP {ESP_SECTORS * SECTOR // 1024 // 1024} MB at LBA {ESP_START}, EFI app {len(efi_data)} bytes")
