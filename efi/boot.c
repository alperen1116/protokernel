/* efi/boot.c - protokernel UEFI x64 loader (\EFI\BOOT\BOOTX64.EFI)
 *
 * Does for UEFI what boot.asm + stage2.asm do for legacy BIOS:
 *   1. picks a 32-bit linear framebuffer mode (GOP), up to 1920x1200
 *   2. reserves the low-memory layout the kernel expects (see README)
 *   3. copies kernel + initrd to 0x10800, the 8x16 font to 0x8000
 *   4. converts the UEFI memory map to an E820-style table at 0x9E00
 *   5. exits boot services, installs page tables + GDT, jumps to the kernel
 * No gnu-efi: the few UEFI structures needed are declared here. */

typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef u64 UINTN; typedef u64 EFI_STATUS; typedef void *EFI_HANDLE; typedef u16 CHAR16;
#define EFIAPI __attribute__((ms_abi))
#define NULL ((void *)0)

typedef struct { u32 a; u16 b, c; u8 d[8]; } EFI_GUID;
typedef struct { u8 hdr[24]; } EFI_TABLE_HEADER;

typedef struct {
    u32 Type; u32 pad; u64 PhysicalStart; u64 VirtualStart; u64 NumberOfPages; u64 Attribute;
} EFI_MEMORY_DESCRIPTOR;

typedef struct {
    u32 Version, HorizontalResolution, VerticalResolution, PixelFormat;
    u32 RedMask, GreenMask, BlueMask, Reserved, PixelsPerScanLine;
} EFI_GOP_MODE_INFO;
typedef struct {
    u32 MaxMode, Mode; EFI_GOP_MODE_INFO *Info; UINTN SizeOfInfo; u64 FrameBufferBase; UINTN FrameBufferSize;
} EFI_GOP_MODE;
typedef struct EFI_GOP {
    EFI_STATUS (EFIAPI *QueryMode)(struct EFI_GOP *, u32, UINTN *, EFI_GOP_MODE_INFO **);
    EFI_STATUS (EFIAPI *SetMode)(struct EFI_GOP *, u32);
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GOP;

typedef struct EFI_TEXT_OUT {
    void *Reset;
    EFI_STATUS (EFIAPI *OutputString)(struct EFI_TEXT_OUT *, CHAR16 *);
} EFI_TEXT_OUT;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL, *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(u32 type, u32 memtype, UINTN pages, u64 *addr);
    void *FreePages;
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *size, EFI_MEMORY_DESCRIPTOR *map, UINTN *key, UINTN *dsize, u32 *dver);
    void *AllocatePool, *FreePool, *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    void *HandleProtocol, *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath, *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE, UINTN key);
    void *GetNextMonotonicCount;
    EFI_STATUS (EFIAPI *Stall)(UINTN us);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN timeout, u64 code, UINTN size, CHAR16 *data);
    void *ConnectController, *DisconnectController, *OpenProtocol, *CloseProtocol, *OpenProtocolInformation;
    void *ProtocolsPerHandle, *LocateHandleBuffer;
    EFI_STATUS (EFIAPI *LocateProtocol)(EFI_GUID *, void *reg, void **iface);
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor; u32 FirmwareRevision; u32 pad;
    EFI_HANDLE ConsoleInHandle; void *ConIn;
    EFI_HANDLE ConsoleOutHandle; EFI_TEXT_OUT *ConOut;
    EFI_HANDLE StandardErrorHandle; EFI_TEXT_OUT *StdErr;
    void *RuntimeServices; EFI_BOOT_SERVICES *BootServices;
} EFI_SYSTEM_TABLE;

/* compiler helpers (no libc) */
void *memset(void *d, int c, UINTN n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memcpy(void *d, const void *s, UINTN n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }
int _fltused;

/* kernel image + initrd and the font are linked into this file */
extern const u8 kimg[], kimg_end[], font8x16[];
__asm__(".section .rodata\n.balign 16\n.globl kimg\nkimg:\n.incbin \"" KIMG_PATH "\"\n.globl kimg_end\nkimg_end:\n"
        ".balign 16\n.globl font8x16\nfont8x16:\n.incbin \"" FONT_PATH "\"\n.text\n");

static EFI_SYSTEM_TABLE *ST;
static void say(const CHAR16 *s) { ST->ConOut->OutputString(ST->ConOut, (CHAR16 *)s); }

/* boot log shown by the kernel (same buffer the BIOS stage 2 uses) */
static u8 *stg;                                   /* staging copy of low memory 0x1000..0x90000 */
#define LOW_START 0x1000ULL
#define LOW_END   0x90000ULL
#define LOW(a)    (stg + ((a) - LOW_START))
#define BOOTLOG   ((char *)LOW(0x9600))
static u16 loglen;
static void logs(const char *s) {
    while (*s && loglen < 1990) BOOTLOG[loglen++] = *s++;
}
static void logdec(u64 v) {
    char t[24]; int n = 0;
    if (!v) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) { if (loglen < 1990) BOOTLOG[loglen++] = t[--n]; }
}

struct e820 { u64 base, len; u32 type, attr; };
static u8 mmap_buf[65536] __attribute__((aligned(16)));


/* is [lo,hi) entirely memory that is free once boot services are gone? */
static int range_free(u64 lo, u64 hi, UINTN msize, UINTN dsize) {
    u64 covered = 0;
    for (UINTN off = 0; off + dsize <= msize; off += dsize) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(mmap_buf + off);
        u32 t = d->Type;
        if (!(t == 1 || t == 2 || t == 3 || t == 4 || t == 7)) continue;
        u64 a = d->PhysicalStart, b = a + d->NumberOfPages * 4096;
        if (b <= lo || a >= hi) continue;
        covered += (b < hi ? b : hi) - (a > lo ? a : lo);
    }
    return covered == hi - lo;
}

__attribute__((noreturn)) static void fail(const CHAR16 *msg) {
    say(L"protokernel: "); say(msg); say(L"\r\n");
    ST->BootServices->Stall(10000000);
    for (;;) __asm__ volatile("hlt");
}

/* trampoline: runs at 0x7000 with our own GDT and page tables, then enters the kernel */
static const u8 tramp_code[] = {
    0xFA,                                           /* cli */
    0x48, 0xB8, 0,0,0,0,0,0,0,0,                    /* mov rax, imm64 (gdt pointer, patched) */
    0x0F, 0x01, 0x10,                               /* lgdt [rax] */
    0xB8, 0x00, 0x10, 0x00, 0x00,                   /* mov eax, 0x1000 (PML4) */
    0x0F, 0x22, 0xD8,                               /* mov cr3, rax */
    0x6A, 0x08,                                     /* push 0x08 */
    0x48, 0xB8, 0,0,0,0,0,0,0,0,                    /* mov rax, imm64 (address of 'next', patched) */
    0x50,                                           /* push rax */
    0x48, 0xCB,                                     /* retfq */
    /* next: */
    0x66, 0xB8, 0x10, 0x00,                         /* mov ax, 0x10 */
    0x8E, 0xD8, 0x8E, 0xC0, 0x8E, 0xE0, 0x8E, 0xE8, 0x8E, 0xD0, /* mov ds,es,fs,gs,ss */
    0x48, 0xC7, 0xC4, 0x00, 0x00, 0x09, 0x00,       /* mov rsp, 0x90000 */
    0x48, 0xB8, 0x00, 0x08, 0x01, 0,0,0,0,0,        /* mov rax, 0x10800 */
    0xFF, 0xE0                                      /* jmp rax */
};

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
    ST = st;
    EFI_BOOT_SERVICES *bs = st->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, NULL);
    say(L"protokernel UEFI loader\r\n");

    /* --- 1. framebuffer ------------------------------------------------ */
    EFI_GUID gop_guid = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
    EFI_GOP *gop = NULL;
    if (bs->LocateProtocol(&gop_guid, NULL, (void **)&gop) || !gop) fail(L"no graphics output (GOP) found");
    u32 best = 0xFFFFFFFF; u64 best_px = 0;
    for (u32 m = 0; m < gop->Mode->MaxMode; m++) {
        UINTN sz; EFI_GOP_MODE_INFO *mi;
        if (gop->QueryMode(gop, m, &sz, &mi)) continue;
        if (mi->PixelFormat != 1) continue;                      /* want 32-bit BGRX */
        if (mi->HorizontalResolution > 1920 || mi->VerticalResolution > 1200) continue;
        if (mi->HorizontalResolution < 640 || mi->VerticalResolution < 400) continue;
        u64 px = (u64)mi->HorizontalResolution * mi->VerticalResolution;
        if (px > best_px) { best_px = px; best = m; }
    }
    if (best == 0xFFFFFFFF) fail(L"no suitable 32-bit graphics mode");
    if (gop->Mode->Mode != best && gop->SetMode(gop, best)) fail(L"cannot set graphics mode");
    u64 fb = gop->Mode->FrameBufferBase;
    UINTN fbsize = gop->Mode->FrameBufferSize;
    u32 w = gop->Mode->Info->HorizontalResolution, h = gop->Mode->Info->VerticalResolution;
    u32 pitch = gop->Mode->Info->PixelsPerScanLine * 4;
    if (fb + fbsize > 0x100000000ULL) fail(L"framebuffer is above 4 GB (not supported yet)");

    /* --- 2. find a clean moment: validate the memory map, then leave the firmware ----
     * Real firmware keeps parts of low memory for itself, so we do not allocate it up front.
     * We check that every page we are going to overwrite is free memory (conventional, loader
     * or boot-services memory), that the loader itself does not live there, exit boot services
     * and only then write to low memory. */
    const u64 LO1 = 0x1000, HI1 = 0x90000;          /* tables, trampoline, font, bootinfo, kernel, stack */
    const u64 LO2 = 0x100000, HI2 = 0x160000;       /* kernel .bss */
    UINTN ksize = (UINTN)(kimg_end - kimg);
    if (0x10800 + ksize > 0x80000) fail(L"kernel + initrd too large (limit ~440 KB)");

    u64 me[4] = { (u64)kimg, (u64)kimg_end, (u64)mmap_buf, (u64)mmap_buf + sizeof mmap_buf };
    for (int i = 0; i < 4; i += 2)
        if ((me[i + 1] > LO1 && me[i] < HI1) || (me[i + 1] > LO2 && me[i] < HI2))
            fail(L"the loader itself lives in the memory the kernel needs");
    { u64 sp = (u64)&best;
      if ((sp >= LO1 && sp < HI1) || (sp >= LO2 && sp < HI2)) fail(L"firmware stack is in the kernel's memory"); }

    UINTN msize, key, dsize; u32 dver;
    for (int attempt = 0; attempt < 5; attempt++) {
        msize = sizeof mmap_buf;
        if (bs->GetMemoryMap(&msize, (EFI_MEMORY_DESCRIPTOR *)mmap_buf, &key, &dsize, &dver)) fail(L"GetMemoryMap failed");
        const u64 rng[4] = { LO1, HI1, LO2, HI2 };
        for (int r = 0; r < 4; r += 2)
            for (u64 pg = rng[r]; pg < rng[r + 1]; pg += 4096) {
                int ok = 0;
                for (UINTN off = 0; off + dsize <= msize; off += dsize) {
                    EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(mmap_buf + off);
                    if (pg >= d->PhysicalStart && pg < d->PhysicalStart + d->NumberOfPages * 4096) {
                        ok = (d->Type == 1 || d->Type == 2 || d->Type == 3 || d->Type == 4 || d->Type == 7);
                        break;
                    }
                }
                if (!ok) {
                    static CHAR16 msg[] = L"memory page 0x00000000 is not free";
                    for (int k = 0; k < 8; k++) msg[14 + k] = L"0123456789ABCDEF"[(pg >> (28 - 4 * k)) & 15];
                    fail(msg);
                }
            }
        if (!bs->ExitBootServices(image, key)) goto exited;
    }
    fail(L"ExitBootServices failed");

exited:;
    /* From here on the firmware is gone: write the low-memory layout the kernel expects. */
    memset((void *)LO1, 0, HI1 - LO1);

    memcpy((void *)0x10800, kimg, ksize);
    memcpy((void *)0x8000, font8x16, 4096);

    /* page tables: PML4 0x1000, PDPT 0x2000, PD0..PD3 0x3000-0x6000; 4 GB identity, 2 MB pages */
    u64 *pml4 = (u64 *)0x1000, *pdpt = (u64 *)0x2000;
    pml4[0] = 0x2000 | 3;
    for (int i = 0; i < 4; i++) pdpt[i] = (0x3000 + 0x1000 * (u64)i) | 3;
    u64 *pd = (u64 *)0x3000;
    for (u64 i = 0; i < 2048; i++) {
        u64 e = (i << 21) | 0x83;
        u64 base = i << 21;
        if (base >= 0xC0000000ULL || (base + 0x200000 > fb && base < fb + fbsize)) e |= 0x18;   /* uncached: MMIO + framebuffer */
        pd[i] = e;
    }

    /* trampoline + GDT at 0x7000 */
    u8 *tr = (u8 *)0x7000;
    memcpy(tr, tramp_code, sizeof tramp_code);
    u64 *gdt = (u64 *)(tr + 0x100);
    gdt[0] = 0; gdt[1] = 0x00AF9A000000FFFFULL; gdt[2] = 0x00CF92000000FFFFULL;
    u8 *gdtp = tr + 0x120;
    *(u16 *)gdtp = 3 * 8 - 1; *(u64 *)(gdtp + 2) = (u64)gdt;
    *(u64 *)(tr + 3) = (u64)gdtp;
    *(u64 *)(tr + 26) = (u64)(tr + 37);            /* address of 'next' inside the trampoline */

    /* boot info and log */
    u8 *bi = (u8 *)0x9000;
    *(u32 *)(bi + 0) = 0x314B5250;
    *(u32 *)(bi + 4) = (u32)fb;
    *(u16 *)(bi + 8) = (u16)pitch; *(u16 *)(bi + 10) = (u16)w; *(u16 *)(bi + 12) = (u16)h;
    bi[14] = 32;
    bi[16] = 0x80; bi[17] = 0;
    logs("[uefi] UEFI x64 loader started\n");
    logs("[uefi] GOP mode "); logdec(w); logs("x"); logdec(h); logs("x32, pitch ");
    logdec(pitch); logs("\n");
    logs("[uefi] memory map checked, boot services exited\n");
    logs("[uefi] kernel + initrd copied to 0x10800 ("); logdec(ksize); logs(" bytes), font at 0x8000\n");
    logs("[uefi] page tables, GDT and trampoline ready\n");

    /* UEFI memory map -> E820-style table */
    struct e820 *tab = (struct e820 *)0x9E00;
    u32 n = 0;
    for (UINTN off = 0; off + dsize <= msize && n < 1000; off += dsize) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(mmap_buf + off);
        u32 t;
        switch (d->Type) {
        case 1: case 2: case 3: case 4: case 7: t = 1; break;   /* loader/boot services/conventional -> usable */
        case 9: t = 3; break;                                    /* ACPI reclaimable */
        case 10: t = 4; break;                                   /* ACPI NVS */
        default: t = 2; break;                                   /* reserved, runtime, MMIO ... */
        }
        u64 base = d->PhysicalStart, len = d->NumberOfPages * 4096;
        if (n && tab[n - 1].type == t && tab[n - 1].base + tab[n - 1].len == base) tab[n - 1].len += len;
        else { tab[n].base = base; tab[n].len = len; tab[n].type = t; tab[n].attr = 1; n++; }
    }
    *(u16 *)(bi + 20) = (u16)n;
    *(u16 *)(bi + 18) = loglen;

    ((void (*)(void))(tr))();
    for (;;) __asm__ volatile("hlt");
}
