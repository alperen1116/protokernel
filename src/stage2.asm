; ============================================================
; stage2.asm - Asama 2 (16-bit gercek mod), 0x1000:0000'da calisir
;
; boot.asm bunu cekirdekle birlikte yukler ve buraya atlar.
; Gorevi:
;   1) BIOS'un 8x16 fontunu 0x8000'e kopyalamak (korumali modda BIOS yok)
;   2) VBE ile en buyuk 32bpp dogrusal framebuffer modunu secmek
;      (en fazla 1920x1200); bulunamazsa 80x25 metin modunda kalir
;   3) A20, GDT, 32-bit korumali moda gecis, cekirdege atlama
;
; Acilis gunlugu: her satir hem ekrana (grafik moduna gecene kadar) hem de
; 0x9600'deki tampona yazilir; cekirdek tamponu konsola yeniden basar.
;
; Cekirdege birakilan bilgi (0x9000, BOOTINFO):
;   +0  dd  sihir 'PRK1' (0x314B5250) -> grafik modu aktif, 0 -> metin modu
;   +4  dd  framebuffer fiziksel adresi
;   +8  dw  pitch (satir basina bayt)
;   +10 dw  genislik      +12 dw yukseklik      +14 db bpp
;   +16 db  boot.asm: acilis surucusu    +17 db boot.asm: 1 = LBA, 0 = CHS
;   +18 dw  gunluk uzunlugu (tampon: 0x9600)
; ============================================================
BITS 16
ORG 0

KERNEL_ENTRY equ 0x10800        ; stage2 tam 2048 bayt, ardindan cekirdek
BOOTINFO     equ 0x9000
VBEINFO      equ 0x9200         ; 512 bayt
MODEINFO     equ 0x9400         ; 256 bayt
LOGBUF       equ 0x9600         ; acilis gunlugu tamponu
LOGMAX       equ 2000
FONT         equ 0x8000         ; 256 * 16 = 4096 bayt
MAXW         equ 1920
MAXH         equ 1200

%macro LOG 1
    mov si, %1
    call log
%endmacro

stage2:
    cli
    mov ax, cs
    mov ds, ax
    xor ax, ax
    mov es, ax
    sti
    cld

    mov byte [log_vis], 0           ; MBR satiri zaten ekranda: sadece tampona
    LOG m_boot
    mov byte [log_vis], 1
    LOG m_start
    LOG m_disk
    mov al, [es:BOOTINFO + 16]
    call logx8
    mov si, m_chs
    cmp byte [es:BOOTINFO + 17], 0
    je .disk_show
    mov si, m_lba
.disk_show:
    call log

    ; --- BIOS 8x16 fontu -> 0x8000 ---
    push ds
    mov ax, 0x1130
    mov bh, 6
    int 0x10                    ; ES:BP -> 8x16 font
    mov ax, es
    mov ds, ax
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, FONT
    mov cx, 2048
    rep movsw
    pop ds
    LOG m_font

    ; --- BOOTINFO'nun grafik alanlarini sifirla (+16.. korunur) ---
    xor ax, ax
    mov es, ax
    mov di, BOOTINFO
    mov cx, 8
    rep stosw

    ; --- VBE denetleyici bilgisi ---
    mov di, VBEINFO
    mov dword [es:di], 0x32454256   ; 'VBE2'
    mov ax, 0x4F00
    int 0x10
    cmp ax, 0x004F
    jne .novbe
    LOG m_vbe
    mov al, [es:VBEINFO + 5]        ; surum: ana
    add al, '0'
    call logc
    mov al, '.'
    call logc
    mov al, [es:VBEINFO + 4]        ; surum: alt
    and al, 0x0F
    add al, '0'
    call logc
    LOG m_crlf
    mov bx, [es:VBEINFO + 14]       ; mod listesi: ofset
    mov ax, [es:VBEINFO + 16]       ;               segment
    mov [list_seg], ax

.modeloop:
    mov fs, [list_seg]
    mov cx, [fs:bx]
    cmp cx, 0xFFFF
    je .modes_done
    add bx, 2

    pusha
    mov di, MODEINFO
    mov ax, 0x4F01
    int 0x10
    mov [vbe_status], ax
    popa

    cmp word [vbe_status], 0x004F
    jne .modeloop
    mov ax, [es:MODEINFO]           ; ozellikler
    and ax, 0x0099                  ; desteklenir | renkli | grafik | LFB
    cmp ax, 0x0099
    jne .modeloop
    cmp byte [es:MODEINFO + 25], 32 ; bpp
    jne .modeloop
    cmp byte [es:MODEINFO + 27], 6  ; dogrudan renk modeli
    jne .modeloop
    mov ax, [es:MODEINFO + 18]      ; genislik
    cmp ax, MAXW
    ja .modeloop
    mov dx, [es:MODEINFO + 20]      ; yukseklik
    cmp dx, MAXH
    ja .modeloop
    inc word [accepted]
    mul dx                          ; DX:AX = alan
    shl edx, 16
    mov dx, ax                      ; EDX = alan
    cmp edx, [best_area]
    jbe .modeloop

    mov [best_area], edx
    mov [best_mode], cx
    mov eax, [es:MODEINFO + 40]     ; framebuffer adresi
    mov [es:BOOTINFO + 4], eax
    mov ax, [es:MODEINFO + 16]
    mov [es:BOOTINFO + 8], ax
    mov ax, [es:MODEINFO + 18]
    mov [es:BOOTINFO + 10], ax
    mov ax, [es:MODEINFO + 20]
    mov [es:BOOTINFO + 12], ax
    mov byte [es:BOOTINFO + 14], 32
    jmp .modeloop

.modes_done:
    LOG m_found
    mov ax, [accepted]
    call logdec
    LOG m_found2
    cmp dword [best_area], 0
    je .nomode

    LOG m_pick
    mov ax, [es:BOOTINFO + 10]
    call logdec
    mov al, 'x'
    call logc
    mov ax, [es:BOOTINFO + 12]
    call logdec
    LOG m_pick2
    mov ax, [best_mode]
    call logx16
    LOG m_pick3
    mov eax, [es:BOOTINFO + 4]
    call logx32
    LOG m_crlf

    mov byte [log_vis], 0           ; grafik modunda BIOS yazisi yok
    mov bx, [best_mode]
    or bx, 0x4000                   ; dogrusal framebuffer
    mov ax, 0x4F02
    int 0x10
    cmp ax, 0x004F
    jne .setfail
    mov dword [es:BOOTINFO], 0x314B5250
    LOG m_gfxok
    jmp .go
.setfail:
    mov ax, 0x0003                  ; metin moduna don
    int 0x10
    mov byte [log_vis], 1
    LOG m_setfail
    jmp .go

.novbe:
    LOG m_novbe
    jmp .go
.nomode:
    LOG m_nomode

.go:
    ; --- A20 (fast A20, port 0x92) ---
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al
    LOG m_a20

    LOG m_pm
    mov ax, [log_len]
    mov [es:BOOTINFO + 18], ax      ; gunluk uzunlugu cekirdege

    ; --- korumali moda gec ---
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:(0x10000 + pm_entry)

BITS 32
pm_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    mov eax, KERNEL_ENTRY
    jmp eax

BITS 16
; ---------------- gunluk yardimcilari ----------------
logc:                           ; AL = karakter (hicbir yazmaci bozmaz)
    pusha
    mov dl, al
    cmp byte [log_vis], 0
    je .store
    mov ah, 0x0E
    xor bx, bx
    int 0x10
.store:
    mov bx, [log_len]
    cmp bx, LOGMAX
    jae .out
    mov [es:bx + LOGBUF], dl
    inc word [log_len]
.out:
    popa
    ret

log:                            ; SI = sifir sonlu string
    push ax
    push si
.n: lodsb
    test al, al
    jz .d
    call logc
    jmp .n
.d: pop si
    pop ax
    ret

logx8:                          ; AL -> 2 hex hane
    push ax
    shr al, 4
    call .nib
    pop ax
.nib:
    and al, 0x0F
    add al, '0'
    cmp al, '9'
    jbe .p
    add al, 7
.p: call logc
    ret

logx16:                         ; AX -> 4 hex hane
    push ax
    mov al, ah
    call logx8
    pop ax
    call logx8
    ret

logx32:                         ; EAX -> 8 hex hane
    push eax
    shr eax, 16
    call logx16
    pop eax
    call logx16
    ret

logdec:                         ; AX -> ondalik
    pusha
    xor cx, cx
    mov bx, 10
.d: xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .d
.p: pop ax
    add al, '0'
    call logc
    loop .p
    popa
    ret

; ---------------- veri ----------------
list_seg   dw 0
best_mode  dw 0
vbe_status dw 0
accepted   dw 0
log_len    dw 0
log_vis    db 1
best_area  dd 0

m_boot   db "[boot] MBR basladi, asama 2 + cekirdek okunuyor", 13, 10, 0
m_start  db "[stage2] asama 2 basladi (gercek mod, 0x1000:0000)", 13, 10, 0
m_disk   db "[stage2] disk: surucu=0x", 0
m_lba    db ", erisim=LBA (INT 13h uzantilari)", 13, 10, 0
m_chs    db ", erisim=CHS (uzanti yok)", 13, 10, 0
m_font   db "[stage2] BIOS 8x16 fontu 0x8000 adresine kopyalandi", 13, 10, 0
m_vbe    db "[stage2] VBE bulundu, surum ", 0
m_found  db "[stage2] VBE: ", 0
m_found2 db " uygun 32bpp dogrusal mod bulundu", 13, 10, 0
m_pick   db "[stage2] secilen mod: ", 0
m_pick2  db "x32 (VBE 0x", 0
m_pick3  db "), fb=0x", 0
m_gfxok  db "[stage2] grafik modu etkinlestirildi", 13, 10, 0
m_setfail db "[stage2] VBE modu ayarlanamadi, metin modunda devam", 13, 10, 0
m_novbe  db "[stage2] VBE yok, 80x25 metin modunda devam", 13, 10, 0
m_nomode db "[stage2] uygun mod yok, 80x25 metin modunda devam", 13, 10, 0
m_a20    db "[stage2] A20 hatti acildi", 13, 10, 0
m_pm     db "[stage2] GDT yuklendi, korumali moda geciliyor", 13, 10, 0
m_crlf   db 13, 10, 0

align 8
gdt:
    dq 0x0000000000000000       ; null
    dq 0x00CF9A000000FFFF       ; 0x08: kod, taban 0, limit 4GB, 32-bit
    dq 0x00CF92000000FFFF       ; 0x10: veri, taban 0, limit 4GB, 32-bit
gdt_end:
gdt_desc:
    dw gdt_end - gdt - 1
    dd 0x10000 + gdt

times 2048 - ($ - $$) db 0      ; tam 2048 bayt (tasarsa derleme hata verir)
