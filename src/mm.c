/* mm.c - physical page allocator (bitmap) and kernel heap
 *
 * All RAM below 4 GB is identity-mapped by stage 2, so a physical address can be used
 * directly as a kernel pointer. Frames below 2 MB (BIOS area, boot structures, kernel
 * image, .bss) are never handed out.
 */
#include "kernel.h"

#define E820_COUNT  (*(volatile u16 *)(0x9000 + 20))
struct e820_entry { u64 base, len; u32 type, attr; };
#define E820_TABLE  ((const volatile struct e820_entry *)0x9E00)

#define MAX_FRAMES  (1UL << 20)             /* 4 GB / 4 KB */
#define FIRST_FRAME (0x200000UL / PAGE_SIZE)

static u8  bitmap[MAX_FRAMES / 8];          /* 1 = in use */
static u64 free_frames, total_frames, scan_hint = FIRST_FRAME;

static inline int  test_bit(u64 i) { return bitmap[i >> 3] & (1 << (i & 7)); }
static inline void set_bit(u64 i)  { bitmap[i >> 3] |= (u8)(1 << (i & 7)); }
static inline void clr_bit(u64 i)  { bitmap[i >> 3] &= (u8)~(1 << (i & 7)); }

void pmm_init(void) {
    memset(bitmap, 0xFF, sizeof bitmap);
    free_frames = total_frames = 0;
    for (int i = 0; i < E820_COUNT; i++) {
        if (E820_TABLE[i].type != 1) continue;
        u64 start = (E820_TABLE[i].base + PAGE_SIZE - 1) / PAGE_SIZE;
        u64 end   = (E820_TABLE[i].base + E820_TABLE[i].len) / PAGE_SIZE;
        if (end > MAX_FRAMES) end = MAX_FRAMES;
        if (start < FIRST_FRAME) start = FIRST_FRAME;
        for (u64 f = start; f < end; f++) { clr_bit(f); free_frames++; total_frames++; }
    }
}

u64 pmm_alloc(void) {
    for (u64 n = 0; n < MAX_FRAMES; n++) {
        u64 f = scan_hint + n;
        if (f >= MAX_FRAMES) f -= MAX_FRAMES - FIRST_FRAME;
        if (f < FIRST_FRAME) continue;
        if (!test_bit(f)) {
            set_bit(f);
            free_frames--;
            scan_hint = f + 1;
            memset((void *)(f * PAGE_SIZE), 0, PAGE_SIZE);
            return f * PAGE_SIZE;
        }
    }
    return 0;
}

u64 pmm_alloc_contig(u64 npages) {
    u64 run = 0;
    for (u64 f = FIRST_FRAME; f < MAX_FRAMES; f++) {
        if (test_bit(f)) { run = 0; continue; }
        if (++run == npages) {
            u64 first = f - npages + 1;
            for (u64 k = first; k <= f; k++) set_bit(k);
            free_frames -= npages;
            memset((void *)(first * PAGE_SIZE), 0, npages * PAGE_SIZE);
            return first * PAGE_SIZE;
        }
    }
    return 0;
}

void pmm_free(u64 phys) {
    u64 f = phys / PAGE_SIZE;
    if (f < FIRST_FRAME || f >= MAX_FRAMES || !test_bit(f)) return;
    clr_bit(f);
    free_frames++;
    if (f < scan_hint) scan_hint = f;
}

u64 pmm_free_pages(void)  { return free_frames; }
u64 pmm_total_pages(void) { return total_frames; }

/* ---------- kernel heap: first fit with block headers ---------- */
struct hblock { u64 size; u64 free; };      /* size excludes the header; 16-byte aligned */
static u8 *heap_start, *heap_end;

void heap_init(void) {
    u64 pages = 4096;                       /* 16 MB */
    u64 base = 0;
    while (pages >= 256 && !(base = pmm_alloc_contig(pages))) pages /= 2;
    if (!base) kpanic("no memory for the kernel heap");
    heap_start = (u8 *)base;
    heap_end = heap_start + pages * PAGE_SIZE;
    struct hblock *b = (struct hblock *)heap_start;
    b->size = pages * PAGE_SIZE - sizeof *b;
    b->free = 1;
}

static struct hblock *next_block(struct hblock *b) {
    u8 *n = (u8 *)b + sizeof *b + b->size;
    return n < heap_end ? (struct hblock *)n : 0;
}

void *kmalloc(u64 n) {
    if (!n) n = 1;
    n = (n + 15) & ~15UL;
    for (struct hblock *b = (struct hblock *)heap_start; b; b = next_block(b)) {
        if (!b->free) continue;
        for (;;) {                                      /* coalesce free neighbours lazily */
            struct hblock *nx = next_block(b);
            if (!nx || !nx->free) break;
            b->size += sizeof *nx + nx->size;
        }
        if (b->size < n) continue;
        if (b->size >= n + sizeof *b + 16) {            /* split */
            struct hblock *r = (struct hblock *)((u8 *)b + sizeof *b + n);
            r->size = b->size - n - sizeof *b;
            r->free = 1;
            b->size = n;
        }
        b->free = 0;
        return (u8 *)b + sizeof *b;
    }
    return 0;
}

void *kzalloc(u64 n) {
    void *p = kmalloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void kfree(void *p) {
    if (!p) return;
    struct hblock *b = (struct hblock *)((u8 *)p - sizeof *b);
    b->free = 1;
    for (;;) {                                          /* merge with following free blocks */
        struct hblock *n = next_block(b);
        if (!n || !n->free) break;
        b->size += sizeof *n + n->size;
    }
}

void *krealloc(void *p, u64 n) {
    if (!p) return kmalloc(n);
    struct hblock *b = (struct hblock *)((u8 *)p - sizeof *b);
    if (b->size >= n) return p;
    void *q = kmalloc(n);
    if (!q) return 0;
    memcpy(q, p, b->size);
    kfree(p);
    return q;
}
