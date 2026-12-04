; ============================================================
; boot.asm - stage 1 boot loader (BIOS / legacy, MBR)
;
; The BIOS loads this 512-byte sector to 0x7C00 and runs it.
; It:
;   1) reads stage 2 + the kernel from disk (starting at LBA 1) to 0x10000
;        - with INT 13h extensions (AH=42h) / LBA when available
;        - otherwise (floppy, some USB / old BIOSes) with CHS (AH=02h)
;        - reads one sector at a time and retries 3 times on errors
;   2) jumps in real mode to 0x1000:0000 (stage2.asm), which does VBE,
;      A20 and the switch to protected and long mode
;
; KSECTORS is passed in by the Makefile (size of stage 2 + kernel + initrd).
; ============================================================
BITS 16
ORG 0x7C00

%ifndef KSECTORS
%define KSECTORS 32
%endif

KERNEL_SEG  equ 0x1000          ; 0x1000:0000 = physical 0x10000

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

    ; --- are the INT 13h extensions available? (AH=41h) ---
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
    ; --- CHS geometry (AH=08h) ---
    xor ax, ax
    mov es, ax
    xor di, di
    mov dl, [boot_drive]
    mov ah, 0x08
    int 0x13
    jc .geo_done                ; failed: keep the 18x2 default (1.44 MB floppy)
    xor ax, ax
    mov al, cl
    and al, 0x3F                ; sectors per track
    jz .geo_done
    mov [spt], ax
    xor ax, ax
    mov al, dh
    inc ax                      ; number of heads
    mov [heads], ax
.geo_done:

    ; --- read the payload sector by sector ---
    mov ax, KERNEL_SEG
    mov es, ax                  ; ES:BX = destination buffer
    mov word [cur_lba], 1
    mov cx, KSECTORS
.sector:
    push cx
    mov byte [retries], 3
.try:
    cmp byte [use_lba], 0
    je .chs_read

    ; ---- LBA read (AH=42h) ----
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

    ; ---- CHS read (AH=02h) ----
.chs_read:
    mov ax, [cur_lba]
    xor dx, dx
    div word [spt]              ; AX = lba / spt, DX = lba % spt
    inc dx
    mov cl, dl                  ; sector (1-based)
    xor dx, dx
    div word [heads]            ; AX = cylinder, DX = head
    mov dh, dl                  ; head
    mov ch, al                  ; cylinder, low 8 bits
    shl ah, 6
    or cl, ah                   ; cylinder, high 2 bits
    mov dl, [boot_drive]
    xor bx, bx
    mov ax, 0x0201              ; read 1 sector
    int 0x13
    jnc .ok

.fail:
    mov [err_code], ah
    xor ax, ax                  ; reset the disk
    mov dl, [boot_drive]
    int 0x13
    dec byte [retries]
    jnz .try
    jmp disk_error

.ok:
    mov ax, es
    add ax, 0x20                ; +512 bytes (0x20 paragraphs)
    mov es, ax
    inc word [cur_lba]
    pop cx
    loop .sector

    ; --- leave the access mode for stage 2 (for the boot log) ---
    mov al, [boot_drive]
    mov [0x9010], al
    mov al, [use_lba]
    mov [0x9011], al

    ; --- jump to stage 2 (stage2.asm) in real mode ---
    jmp KERNEL_SEG:0

; ---------------- 16-bit helpers ----------------
print16:                        ; SI = zero-terminated string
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

print_hex8:                     ; prints AL as two hex digits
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

; ---------------- data ----------------
msg_boot db "[boot] MBR started, reading stage 2 + kernel", 13, 10, 0
msg_err  db "DISK READ ERROR 0x", 0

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

; ---------------- MBR partition table (for real-hardware compatibility) ----------------
times 446 - ($ - $$) db 0
    db 0x80                     ; bootable
    db 0xFE, 0xFF, 0xFF         ; CHS start (LBA is used)
    db 0xDA                     ; partition type: raw data
    db 0xFE, 0xFF, 0xFF         ; CHS end
    dd 1                        ; start LBA
    dd KSECTORS                 ; number of sectors
times 510 - ($ - $$) db 0
dw 0xAA55
