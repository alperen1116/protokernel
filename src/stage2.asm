; ============================================================
; stage2.asm - stage 2 (16-bit real mode), runs at 0x1000:0000
;
; boot.asm loads this together with the kernel and jumps here.
; It:
;   1) copies the BIOS 8x16 font to 0x8000 (no BIOS in protected mode)
;   2) reads the BIOS memory map (INT 15h, E820)
;   3) picks the largest 32bpp linear-framebuffer VBE mode (max 1920x1200);
;      if there is none it stays in 80x25 text mode
;   4) enables A20, goes real -> protected -> long mode (x86_64) and
;      jumps to the 64-bit kernel
;
; Boot log: every line goes to the screen (until graphics mode starts)
; and into a buffer at 0x9600; the kernel replays the buffer on its console.
;
; Hand-over to the kernel (BOOTINFO at 0x9000):
;   +0  dd  magic 'PRK1' (0x314B5250) -> graphics mode active, 0 -> text mode
;   +4  dd  framebuffer physical address
;   +8  dw  pitch (bytes per scanline)
;   +10 dw  width       +12 dw height       +14 db bpp
;   +16 db  from boot.asm: boot drive    +17 db from boot.asm: 1 = LBA, 0 = CHS
;   +18 dw  boot log length (buffer at 0x9600)
;   +20 dw  number of E820 entries (array of 24-byte entries at 0x9E00)
; ============================================================
BITS 16
ORG 0

KERNEL_ENTRY equ 0x10800        ; stage 2 is exactly 2048 bytes, kernel follows
BOOTINFO     equ 0x9000
VBEINFO      equ 0x9200         ; 512 bytes
MODEINFO     equ 0x9400         ; 256 bytes
LOGBUF       equ 0x9600         ; boot log buffer
LOGMAX       equ 2000
E820BUF      equ 0x9E00         ; up to 32 entries * 24 bytes
E820MAX      equ 32
FONT         equ 0x8000         ; 256 * 16 = 4096 bytes
MAXW         equ 1920
MAXH         equ 1200
PT_BASE      equ 0x1000         ; page tables: PML4, PDPT, 4 x PD (6 pages)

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

    mov byte [log_vis], 0           ; the MBR line is already on screen: buffer only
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

    ; --- BIOS 8x16 font -> 0x8000 ---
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

    ; --- clear the graphics fields of BOOTINFO (+16.. is kept) ---
    xor ax, ax
    mov es, ax
    mov di, BOOTINFO
    mov cx, 8
    rep stosw

    ; --- BIOS memory map (INT 15h, EAX=E820) ---
    xor ebx, ebx
    mov di, E820BUF
.e820:
    mov eax, 0xE820
    mov edx, 0x534D4150             ; 'SMAP'
    mov ecx, 24
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    add di, 24
    inc word [e820_count]
    test ebx, ebx
    jz .e820_done
    cmp word [e820_count], E820MAX
    jb .e820
.e820_done:
    mov ax, [e820_count]
    mov [es:BOOTINFO + 20], ax
    LOG m_e820
    mov ax, [e820_count]
    call logdec
    LOG m_e820b

    ; --- VBE controller info ---
    mov di, VBEINFO
    mov dword [es:di], 0x32454256   ; 'VBE2'
    mov ax, 0x4F00
    int 0x10
    cmp ax, 0x004F
    jne .novbe
    LOG m_vbe
    mov al, [es:VBEINFO + 5]        ; version: major
    add al, '0'
    call logc
    mov al, '.'
    call logc
    mov al, [es:VBEINFO + 4]        ; version: minor
    and al, 0x0F
    add al, '0'
    call logc
    LOG m_crlf
    mov bx, [es:VBEINFO + 14]       ; mode list: offset
    mov ax, [es:VBEINFO + 16]       ;            segment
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
    mov ax, [es:MODEINFO]           ; attributes
    and ax, 0x0099                  ; supported | colour | graphics | LFB
    cmp ax, 0x0099
    jne .modeloop
    cmp byte [es:MODEINFO + 25], 32 ; bpp
    jne .modeloop
    cmp byte [es:MODEINFO + 27], 6  ; direct colour memory model
    jne .modeloop
    mov ax, [es:MODEINFO + 18]      ; width
    cmp ax, MAXW
    ja .modeloop
    mov dx, [es:MODEINFO + 20]      ; height
    cmp dx, MAXH
    ja .modeloop
    inc word [accepted]
    mul dx                          ; DX:AX = area
    shl edx, 16
    mov dx, ax                      ; EDX = area
    cmp edx, [best_area]
    jbe .modeloop

    mov [best_area], edx
    mov [best_mode], cx
    mov eax, [es:MODEINFO + 40]     ; framebuffer address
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

    mov byte [log_vis], 0           ; no BIOS text output in graphics mode
    mov bx, [best_mode]
    or bx, 0x4000                   ; linear framebuffer
    mov ax, 0x4F02
    int 0x10
    cmp ax, 0x004F
    jne .setfail
    mov dword [es:BOOTINFO], 0x314B5250
    LOG m_gfxok
    jmp .go
.setfail:
    mov ax, 0x0003                  ; back to text mode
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
    mov [es:BOOTINFO + 18], ax      ; log length for the kernel

    ; --- enter protected mode ---
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:(0x10000 + pm_entry)

; ---------------- 32-bit: build page tables, enable long mode ----------------
BITS 32
pm_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000

    ; zero the 6 page-table pages (PML4, PDPT, PD0..PD3)
    mov edi, PT_BASE
    xor eax, eax
    mov ecx, (6 * 4096) / 4
    rep stosd

    ; PML4[0] -> PDPT, PDPT[0..3] -> PD0..PD3
    mov dword [PT_BASE], PT_BASE + 0x1000 + 3
    mov dword [PT_BASE + 0x1000 + 0x00], PT_BASE + 0x2000 + 3
    mov dword [PT_BASE + 0x1000 + 0x08], PT_BASE + 0x3000 + 3
    mov dword [PT_BASE + 0x1000 + 0x10], PT_BASE + 0x4000 + 3
    mov dword [PT_BASE + 0x1000 + 0x18], PT_BASE + 0x5000 + 3

    ; identity-map the first 4 GB with 2 MB pages. Everything from 3 GB up
    ; (PCI/MMIO window, the framebuffer) is uncached (PCD|PWT).
    mov edi, PT_BASE + 0x2000
    mov eax, 0x83                   ; present | writable | 2 MB page
    mov ecx, 2048
.pd:
    mov edx, eax
    cmp eax, 0xC0000000
    jb .cached
    or edx, 0x18
.cached:
    mov [edi], edx
    add edi, 8
    add eax, 0x200000
    dec ecx
    jnz .pd

    mov eax, PT_BASE
    mov cr3, eax
    mov eax, cr4
    or eax, 0x20                    ; PAE
    mov cr4, eax
    mov ecx, 0xC0000080             ; EFER
    rdmsr
    or eax, 0x100                   ; LME
    wrmsr
    mov eax, cr0
    or eax, 0x80000000              ; paging -> long mode (compatibility)
    mov cr0, eax
    jmp 0x18:(0x10000 + long_entry) ; 64-bit code segment

; ---------------- 64-bit ----------------
BITS 64
long_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, 0x90000
    mov rax, KERNEL_ENTRY
    jmp rax

BITS 16
; ---------------- log helpers ----------------
logc:                           ; AL = character (preserves all registers)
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

log:                            ; SI = zero-terminated string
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

logx8:                          ; AL -> 2 hex digits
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

logx16:                         ; AX -> 4 hex digits
    push ax
    mov al, ah
    call logx8
    pop ax
    call logx8
    ret

logx32:                         ; EAX -> 8 hex digits
    push eax
    shr eax, 16
    call logx16
    pop eax
    call logx16
    ret

logdec:                         ; AX -> decimal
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

; ---------------- data ----------------
list_seg   dw 0
best_mode  dw 0
vbe_status dw 0
accepted   dw 0
log_len    dw 0
e820_count dw 0
log_vis    db 1
best_area  dd 0

m_boot   db "[boot] MBR started, reading stage 2 + kernel", 13, 10, 0
m_start  db "[stage2] stage 2 started (real mode, 0x1000:0000)", 13, 10, 0
m_disk   db "[stage2] disk: drive=0x", 0
m_lba    db ", access=LBA (INT 13h extensions)", 13, 10, 0
m_chs    db ", access=CHS (no extensions)", 13, 10, 0
m_font   db "[stage2] BIOS 8x16 font copied to 0x8000", 13, 10, 0
m_e820   db "[stage2] BIOS memory map (E820): ", 0
m_e820b  db " entries", 13, 10, 0
m_vbe    db "[stage2] VBE found, version ", 0
m_found  db "[stage2] VBE: ", 0
m_found2 db " usable 32bpp linear modes found", 13, 10, 0
m_pick   db "[stage2] selected mode: ", 0
m_pick2  db "x32 (VBE 0x", 0
m_pick3  db "), fb=0x", 0
m_gfxok  db "[stage2] graphics mode enabled", 13, 10, 0
m_setfail db "[stage2] could not set VBE mode, continuing in text mode", 13, 10, 0
m_novbe  db "[stage2] no VBE, continuing in 80x25 text mode", 13, 10, 0
m_nomode db "[stage2] no usable mode, continuing in 80x25 text mode", 13, 10, 0
m_a20    db "[stage2] A20 line enabled", 13, 10, 0
m_pm     db "[stage2] GDT loaded, entering protected mode, then long mode", 13, 10, 0
m_crlf   db 13, 10, 0

align 8
gdt:
    dq 0x0000000000000000       ; 0x00: null
    dq 0x00CF9A000000FFFF       ; 0x08: 32-bit code, base 0, limit 4 GB
    dq 0x00CF92000000FFFF       ; 0x10: data, base 0, limit 4 GB
    dq 0x00209A0000000000       ; 0x18: 64-bit code (L=1)
gdt_end:
gdt_desc:
    dw gdt_end - gdt - 1
    dd 0x10000 + gdt

times 2048 - ($ - $$) db 0      ; exactly 2048 bytes (the build fails if it grows)
