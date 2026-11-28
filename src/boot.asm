; ============================================================
; boot.asm - Asama 1 onyukleyici (BIOS / Legacy, MBR)
;
; BIOS bu 512 baytlik sektoru 0x7C00'a yukler ve calistirir.
; Gorevi:
;   1) Cekirdegi diskten (LBA 1'den itibaren) 0x10000'a okumak
;        - INT 13h uzantilari (AH=42h) varsa LBA ile
;        - yoksa (disket, bazi USB/eski BIOS) CHS ile (AH=02h)
;        - sektor sektor okur, hata olursa 3 kez dener
;   2) Gercek modda 0x1000:0000'a (stage2.asm) atlamak. VBE, A20 ve
;      korumali mod gecisi orada yapilir.
;
; KSECTORS Makefile tarafindan cekirdek boyutuna gore verilir.
; ============================================================
BITS 16
ORG 0x7C00

%ifndef KSECTORS
%define KSECTORS 32
%endif

KERNEL_SEG  equ 0x1000          ; 0x1000:0000 = fiziksel 0x10000
KERNEL_ADDR equ 0x10000

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl

    mov si, msg_boot
    call print16

    ; --- INT 13h uzantilari var mi? (AH=41h) ---
    mov ah, 0x41
    mov bx, 0x55AA
    mov dl, [boot_drive]
    int 0x13
    jc .no_lba
    cmp bx, 0xAA55
    jne .no_lba
    test cl, 1
    jz .no_lba
    mov byte [use_lba], 1
    jmp .geo_done

.no_lba:
    ; --- CHS geometrisi (AH=08h) ---
    xor ax, ax
    mov es, ax
    xor di, di
    mov dl, [boot_drive]
    mov ah, 0x08
    int 0x13
    jc .geo_done                ; basarisiz: varsayilan 18x2 (1.44 MB disket)
    xor ax, ax
    mov al, cl
    and al, 0x3F                ; sektor/iz
    jz .geo_done
    mov [spt], ax
    xor ax, ax
    mov al, dh
    inc ax                      ; kafa sayisi
    mov [heads], ax
.geo_done:

    ; --- cekirdegi sektor sektor oku ---
    mov ax, KERNEL_SEG
    mov es, ax                  ; ES:BX = hedef tampon
    mov word [cur_lba], 1
    mov cx, KSECTORS
.sector:
    push cx
    mov byte [retries], 3
.try:
    cmp byte [use_lba], 0
    je .chs_read

    ; ---- LBA okuma (AH=42h) ----
    mov ax, [cur_lba]
    mov [dap_lba], ax
    mov [dap_seg], es
    mov word [dap_count], 1
    mov si, dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jnc .ok
    jmp .fail

    ; ---- CHS okuma (AH=02h) ----
.chs_read:
    mov ax, [cur_lba]
    xor dx, dx
    div word [spt]              ; AX = lba / spt, DX = lba % spt
    inc dx
    mov cl, dl                  ; sektor (1-tabanli)
    xor dx, dx
    div word [heads]            ; AX = silindir, DX = kafa
    mov dh, dl                  ; kafa
    mov ch, al                  ; silindir alt 8 bit
    shl ah, 6
    or cl, ah                   ; silindir ust 2 bit
    mov dl, [boot_drive]
    xor bx, bx
    mov ax, 0x0201              ; 1 sektor oku
    int 0x13
    jnc .ok

.fail:
    mov [err_code], ah
    xor ax, ax                  ; diski sifirla
    mov dl, [boot_drive]
    int 0x13
    dec byte [retries]
    jnz .try
    jmp disk_error

.ok:
    mov ax, es
    add ax, 0x20                ; +512 bayt (0x20 paragraf)
    mov es, ax
    inc word [cur_lba]
    pop cx
    loop .sector

    ; --- erisim bilgisini asama 2'ye birak (gunluk icin) ---
    mov al, [boot_drive]
    mov [0x9010], al
    mov al, [use_lba]
    mov [0x9011], al

    ; --- asama 2'ye (stage2.asm) gercek modda atla ---
    jmp KERNEL_SEG:0

; ---------------- 16-bit yardimcilar ----------------
print16:                        ; SI = sifir sonlu string
    mov ah, 0x0E
    xor bx, bx
.next:
    lodsb
    test al, al
    jz .done
    int 0x10
    jmp .next
.done:
    ret

print_hex8:                     ; AL'yi iki hex hane olarak yazar
    push ax
    shr al, 4
    call hexdig
    pop ax
hexdig:
    and al, 0x0F
    add al, '0'
    cmp al, '9'
    jbe .p
    add al, 7
.p: mov ah, 0x0E
    xor bx, bx
    int 0x10
    ret

disk_error:
    mov si, msg_err
    call print16
    mov al, [err_code]
    call print_hex8
.hang:
    hlt
    jmp .hang

; ---------------- veri ----------------
msg_boot db "[boot] MBR basladi, asama 2 + cekirdek okunuyor", 13, 10, 0
msg_err  db "DISK OKUMA HATASI 0x", 0

boot_drive db 0
use_lba    db 0
retries    db 0
err_code   db 0
spt        dw 18
heads      dw 2
cur_lba    dw 1

align 4
dap:                            ; Disk Address Packet
    db 0x10, 0
dap_count: dw 0
dap_off:   dw 0
dap_seg:   dw 0
dap_lba:   dq 0

; ---------------- MBR bolum tablosu (gercek donanim uyumlulugu icin) ----------------
times 446 - ($ - $$) db 0
    db 0x80                     ; onyuklenebilir
    db 0xFE, 0xFF, 0xFF         ; CHS baslangic (LBA kullaniliyor)
    db 0xDA                     ; bolum tipi: ham veri
    db 0xFE, 0xFF, 0xFF         ; CHS bitis
    dd 1                        ; baslangic LBA
    dd KSECTORS                 ; sektor sayisi
times 510 - ($ - $$) db 0
dw 0xAA55
