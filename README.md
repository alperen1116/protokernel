# protokernel 0.2

BIOS/Legacy (MBR) ile açılan, 32-bit korumalı modda çalışan minimal çekirdek prototipi.

## Dosyalar
- `src/boot.asm`   – 512 baytlık MBR; aşama 2 + çekirdeği LBA (yoksa CHS) ile okur, aşama 2'ye atlar
- `src/stage2.asm` – 2048 baytlık gerçek mod aşaması: BIOS fontunu kopyalar, VBE ile en büyük 32 bpp
                     modu seçer (en fazla 1920x1200), A20, GDT, korumalı moda geçiş
- `src/entry.asm`  – çekirdek girişi, .bss temizler
- `src/kernel.c`   – framebuffer konsolu (VBE yoksa VGA metin modu), COM1, PS/2 klavye,
                     RAM dosya sistemi (dizinler + küçük dosyalar) ve kabuk
- `linker.ld`      – çekirdek 0x10800 adresine düz binary

## Bellek haritası
| Adres    | İçerik                              |
|----------|-------------------------------------|
| 0x7C00   | MBR                                 |
| 0x8000   | BIOS 8x16 fontu (4096 bayt)         |
| 0x9000   | BOOTINFO (mod, fb adresi, pitch...) |
| 0x9600   | açılış günlüğü tamponu (stage2)     |
| 0x10000  | aşama 2 (2048 bayt)                 |
| 0x10800  | çekirdek                            |
| 0x90000  | yığın (aşağı doğru)                 |

## Açılış günlüğü (verbose boot)
MBR, aşama 2 ve çekirdek her adımı satır satır yazar. Aşama 2 satırları grafik moduna geçmeden
önce BIOS ekranında görünür ve 0x9600'daki tampona kaydedilir; çekirdek tamponu konsola yeniden
basar, böylece tüm satırlar açılış sonrası ekranda ve COM1'de kalır.

## Kabuk komutları
`help clear echo info pwd ls cd mkdir touch write cat rm tree reboot halt`

Yollar mutlak (`/home/user`) ya da göreli (`../tmp`) olabilir.

## Derleme
Gerekenler: `nasm`, `gcc` (multilib / -m32), `ld`, `make`

    make                # protokernel.img (2 MB)
    make IMG_MB=512     # 512 MB'lık seyrek imaj
    make run            # QEMU ile aç

Gerçek donanım: `dd if=protokernel.img of=/dev/sdX bs=1M` (diski doğru seç!)
