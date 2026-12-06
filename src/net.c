/* net.c - networking foundation: NIC driver layer (Intel e1000), Ethernet, ARP, IPv4, ICMP echo.
 * Polled from the 100 Hz timer interrupt, no interrupts from the NIC.  Static configuration only
 * (see ifconfig); DHCP, UDP, TCP and sockets are the next layers on top of this one.
 * Everything that happens is logged with klog(), so `dmesg | grep net` shows what was found. */
#include "kernel.h"

static char lb[200]; static int ll;
static void lc(char c) { if (ll < (int)sizeof lb - 2) lb[ll++] = c; }
static void ls(const char *s) { while (*s) lc(*s++); }
static void lx(u32 v, int d) { for (int i = d - 1; i >= 0; i--) lc("0123456789abcdef"[(v >> (i * 4)) & 15]); }
static void lend(void) { lc('\n'); lb[ll] = 0; klog(lb); ll = 0; }
static void udelay(u32 us) { for (u32 i = 0; i < us; i++) outb(0x80, 0); }
static inline void mb(void) { __asm__ volatile("mfence" ::: "memory"); }


/* ---------------- NIC abstraction ---------------- */
struct nic {
    const char *name;
    u8  mac[6];
    u16 vid, pid;
    int (*send)(const void *frame, u32 len);
    void (*poll)(void);
    int (*link)(void);
};
static struct nic nic;
static int nic_ok;
static u32 rx_frames, tx_frames;
static void rx_frame(const u8 *f, u32 len);

/* ---------------- Intel e1000 (QEMU "e1000", 8254x/82574 family) ---------------- */
#define E_CTRL   0x0000
#define E_STATUS 0x0008
#define E_IMC    0x00D8
#define E_RCTL   0x0100
#define E_TCTL   0x0400
#define E_TIPG   0x0410
#define E_RDBAL  0x2800
#define E_RDBAH  0x2804
#define E_RDLEN  0x2808
#define E_RDH    0x2810
#define E_RDT    0x2818
#define E_TDBAL  0x3800
#define E_TDBAH  0x3804
#define E_TDLEN  0x3808
#define E_TDH    0x3810
#define E_TDT    0x3818
#define E_MTA    0x5200
#define E_RAL    0x5400
#define E_RAH    0x5404
#define E_NRX 32
#define E_NTX 16
struct e_rx { u64 addr; u16 len, csum; u8 status, err; u16 special; };
struct e_tx { u64 addr; u16 len; u8 cso, cmd, status, css; u16 special; };
static volatile u8 *e_regs;
static struct e_rx *e_rxd; static struct e_tx *e_txd;
static u8 *e_rxb, *e_txb;
static int e_rxcur, e_txcur;
static inline u32 er(u32 o) { return *(volatile u32 *)(e_regs + o); }
static inline void ew(u32 o, u32 v) { *(volatile u32 *)(e_regs + o) = v; }

static int e_send(const void *frame, u32 len) {
    if (len > 1514) return -1;
    struct e_tx *d = &e_txd[e_txcur];
    if (!(d->status & 1)) return -1;                        /* ring full: previous frame still queued */
    u32 n = len < 60 ? 60 : len;                            /* pad to the Ethernet minimum */
    u8 *b = e_txb + (u64)e_txcur * 2048;
    memset(b, 0, n);
    memcpy(b, frame, len);
    d->addr = (u64)b; d->len = (u16)n; d->cso = 0; d->css = 0; d->special = 0;
    d->status = 0; d->cmd = 1 | 2 | 8;                      /* EOP | IFCS | RS */
    mb();
    e_txcur = (e_txcur + 1) % E_NTX;
    ew(E_TDT, (u32)e_txcur);
    return 0;
}
static void e_poll(void) {
    for (int n = 0; n < E_NRX; n++) {
        struct e_rx *d = &e_rxd[e_rxcur];
        if (!(d->status & 1)) break;
        if ((d->status & 2) && !d->err && d->len >= 14) rx_frame(e_rxb + (u64)e_rxcur * 2048, d->len);
        d->status = 0;
        mb();
        ew(E_RDT, (u32)e_rxcur);
        e_rxcur = (e_rxcur + 1) % E_NRX;
    }
}
static int e_link(void) { return (er(E_STATUS) & 2) != 0; }

static int e1000_attach(int b, int dv, int f, u16 vid, u16 pid) {
    pci_wr(b, dv, f, 0x04, (pci_rd(b, dv, f, 0x04) & 0xFFFF) | 6);         /* memory space + bus master */
    u32 bar = pci_rd(b, dv, f, 0x10);
    if (bar & 1) return 0;
    u64 phys = bar & ~0xFUL;
    if (((bar >> 1) & 3) == 2) phys |= (u64)pci_rd(b, dv, f, 0x14) << 32;
    e_regs = map_mmio(phys);
    if (!e_regs) return 0;
    ew(E_IMC, 0xFFFFFFFF);
    ew(E_RCTL, 0); ew(E_TCTL, 0);
    ew(E_CTRL, er(E_CTRL) | (1u << 26));                                  /* RST */
    udelay(20000);
    ew(E_IMC, 0xFFFFFFFF);
    ew(E_CTRL, (er(E_CTRL) | (1u << 6)) & ~((1u << 31) | (1u << 3)));     /* SLU, clear PHY_RST / LRST */
    u32 ral = er(E_RAL), rah = er(E_RAH);
    nic.mac[0] = (u8)ral; nic.mac[1] = (u8)(ral >> 8); nic.mac[2] = (u8)(ral >> 16); nic.mac[3] = (u8)(ral >> 24);
    nic.mac[4] = (u8)rah; nic.mac[5] = (u8)(rah >> 8);
    ew(E_RAH, rah | (1u << 31));                                          /* address valid */
    for (int i = 0; i < 128; i++) ew(E_MTA + (u32)i * 4, 0);
    u64 rp = pmm_alloc(), tp = pmm_alloc();
    u64 rb = pmm_alloc_contig(E_NRX * 2048 / 4096), tb = pmm_alloc_contig(E_NTX * 2048 / 4096);
    if (!rp || !tp || !rb || !tb) return 0;
    e_rxd = (struct e_rx *)rp; e_txd = (struct e_tx *)tp; e_rxb = (u8 *)rb; e_txb = (u8 *)tb;
    for (int i = 0; i < E_NRX; i++) e_rxd[i].addr = rb + (u64)i * 2048;
    for (int i = 0; i < E_NTX; i++) e_txd[i].status = 1;                  /* DD: free */
    ew(E_RDBAL, (u32)rp); ew(E_RDBAH, (u32)(rp >> 32)); ew(E_RDLEN, E_NRX * 16); ew(E_RDH, 0); ew(E_RDT, E_NRX - 1);
    ew(E_TDBAL, (u32)tp); ew(E_TDBAH, (u32)(tp >> 32)); ew(E_TDLEN, E_NTX * 16); ew(E_TDH, 0); ew(E_TDT, 0);
    ew(E_TIPG, 0x0060200A);
    ew(E_TCTL, (1u << 1) | (1u << 3) | (0x0Fu << 4) | (0x40u << 12));      /* EN | PSP | CT | COLD */
    ew(E_RCTL, (1u << 1) | (1u << 15) | (1u << 26));                      /* EN | BAM | SECRC, 2048-byte buffers */
    e_rxcur = e_txcur = 0;
    nic.name = "e1000"; nic.vid = vid; nic.pid = pid;
    nic.send = e_send; nic.poll = e_poll; nic.link = e_link;
    return 1;
}


/* ---------------- Realtek RTL8139 (QEMU "rtl8139") ---------------- */
static u16 r_io;                                            /* I/O port base */
static u8 *r_rxb, *r_txb;
static u32 r_rxoff, r_txcur;
static int r_send(const void *frame, u32 len) {
    if (len > 1514) return -1;
    u32 n = len < 60 ? 60 : len;
    u32 st = inl((u16)(r_io + 0x10 + r_txcur * 4));
    if (!(st & (1u << 13))) return -1;                      /* OWN clear: the chip is still sending the previous frame */
    u8 *b = r_txb + (u64)r_txcur * 2048;
    memset(b, 0, n); memcpy(b, frame, len);
    outl((u16)(r_io + 0x20 + r_txcur * 4), (u32)(u64)b);
    outl((u16)(r_io + 0x10 + r_txcur * 4), n);             /* size, OWN = 0 starts the transmit */
    r_txcur = (r_txcur + 1) & 3;
    return 0;
}
static void r_poll(void) {
    for (int k = 0; k < 32; k++) {
        if (inb((u16)(r_io + 0x37)) & 1) break;            /* CR.BUFE: receive buffer empty */
        u8 *p = r_rxb + r_rxoff;
        u16 status = (u16)(p[0] | (p[1] << 8)), len = (u16)(p[2] | (p[3] << 8));
        if (!(status & 1) || len < 18 || len > 1600) {      /* bad header: resync by resetting the receiver */
            outb((u16)(r_io + 0x37), 0x04); outb((u16)(r_io + 0x37), 0x0C); r_rxoff = 0;
            outl((u16)(r_io + 0x30), (u32)(u64)r_rxb); outw((u16)(r_io + 0x38), 0xFFF0);
            break;
        }
        rx_frame(p + 4, (u32)len - 4);
        r_rxoff = (r_rxoff + len + 4 + 3) & ~3u;
        if (r_rxoff >= 8192) r_rxoff -= 8192;
        outw((u16)(r_io + 0x38), (u16)(r_rxoff - 16));
    }
    outw((u16)(r_io + 0x3E), 0xFFFF);                      /* ack */
}
static int r_link(void) { return (inb((u16)(r_io + 0x58)) & 4) == 0; }      /* MSR.LINKB: 1 = no link */
static int rtl8139_attach(int b, int dv, int f, u16 vid, u16 pid) {
    pci_wr(b, dv, f, 0x04, (pci_rd(b, dv, f, 0x04) & 0xFFFF) | 5);         /* I/O space + bus master */
    u32 bar = pci_rd(b, dv, f, 0x10);
    if (!(bar & 1)) return 0;
    r_io = (u16)(bar & ~3u);
    outb((u16)(r_io + 0x52), 0);                           /* power on */
    outb((u16)(r_io + 0x37), 0x10);                        /* reset */
    for (int i = 0; i < 1000 && (inb((u16)(r_io + 0x37)) & 0x10); i++) udelay(100);
    for (int i = 0; i < 6; i++) nic.mac[i] = inb((u16)(r_io + (u16)i));
    u64 tb = pmm_alloc_contig(2);                                           /* 4 x 2 KB transmit buffers */
    u64 rb2 = pmm_alloc_contig(5);                                          /* 8 KB ring + 16 + room for a wrapped frame */
    if (!tb || !rb2) return 0;
    r_rxb = (u8 *)rb2; r_txb = (u8 *)tb; r_rxoff = 0; r_txcur = 0;
    outl((u16)(r_io + 0x30), (u32)rb2);
    outw((u16)(r_io + 0x3C), 0);                           /* no interrupts */
    outl((u16)(r_io + 0x44), 0x0000000F | (1u << 7));      /* accept broadcast, multicast, physical match, all lengths; WRAP */
    outb((u16)(r_io + 0x37), 0x0C);                        /* RE | TE */
    outl((u16)(r_io + 0x40), 0x03000700);                  /* TX: max DMA burst, IFG normal */
    outw((u16)(r_io + 0x38), 0xFFF0);
    for (int i = 0; i < 4; i++) outl((u16)(r_io + 0x10 + (u16)i * 4), 1u << 13);   /* mark all tx descriptors free (OWN) */
    nic.name = "rtl8139"; nic.vid = vid; nic.pid = pid;
    nic.send = r_send; nic.poll = r_poll; nic.link = r_link;
    return 1;
}

/* ---------------- Realtek RTL8168 / RTL8111 / RTL8169 (PCIe gigabit, most laptops) ----------------
 * NOT TESTED ON HARDWARE (QEMU does not emulate it).  Written from the public register description:
 * 64 descriptors per ring, 2 KB buffers, polled, no interrupts. */
#define G_NRX 32
#define G_NTX 16
struct g_desc { u32 opts1, opts2; u64 addr; };
static volatile u8 *g_regs;
static struct g_desc *g_rxd, *g_txd;
static u8 *g_rxb, *g_txb;
static int g_rxcur, g_txcur;
static inline u8  gr8(u32 o)  { return *(volatile u8 *)(g_regs + o); }
static inline u16 gr16(u32 o) { return *(volatile u16 *)(g_regs + o); }
static inline u32 gr32(u32 o) { return *(volatile u32 *)(g_regs + o); }
static inline void gw8(u32 o, u8 v)   { *(volatile u8 *)(g_regs + o) = v; }
static inline void gw16(u32 o, u16 v) { *(volatile u16 *)(g_regs + o) = v; }
static inline void gw32(u32 o, u32 v) { *(volatile u32 *)(g_regs + o) = v; }
static int g_send(const void *frame, u32 len) {
    if (len > 1514) return -1;
    struct g_desc *d = &g_txd[g_txcur];
    if (d->opts1 & (1u << 31)) return -1;                  /* still owned by the chip */
    u32 n = len < 60 ? 60 : len;
    u8 *b = g_txb + (u64)g_txcur * 2048;
    memset(b, 0, n); memcpy(b, frame, len);
    d->addr = (u64)b; d->opts2 = 0;
    mb();
    d->opts1 = (1u << 31) | (1u << 29) | (1u << 28) | n | (g_txcur == G_NTX - 1 ? (1u << 30) : 0);   /* OWN | FS | LS | [EOR] | length */
    mb();
    gw8(0x38, 0x40);                                       /* TPPoll: normal priority queue */
    g_txcur = (g_txcur + 1) % G_NTX;
    return 0;
}
static void g_poll(void) {
    for (int n = 0; n < G_NRX; n++) {
        struct g_desc *d = &g_rxd[g_rxcur];
        if (d->opts1 & (1u << 31)) break;                  /* owned by the chip */
        u32 len = d->opts1 & 0x3FFF;
        if (!(d->opts1 & (1u << 21)) && len > 4 && len <= 2044) rx_frame(g_rxb + (u64)g_rxcur * 2048, len - 4);
        u32 eor = (g_rxcur == G_NRX - 1) ? (1u << 30) : 0;
        d->opts2 = 0;
        mb();
        d->opts1 = (1u << 31) | eor | 2048;
        g_rxcur = (g_rxcur + 1) % G_NRX;
    }
}
static int g_link(void) { return (gr8(0x6C) & 2) != 0; }      /* PHYstatus: link ok */
static int rtl8168_attach(int b, int dv, int f, u16 vid, u16 pid) {
    pci_wr(b, dv, f, 0x04, (pci_rd(b, dv, f, 0x04) & 0xFFFF) | 6);
    int found = 0; u64 phys = 0;
    for (int off = 0x10; off <= 0x24; off += 4) {                       /* the register window is a memory BAR (BAR2 on PCIe parts) */
        u32 bar = pci_rd(b, dv, f, off);
        if (bar & 1) continue;
        if (((bar >> 1) & 3) == 2) { u64 p = (bar & ~0xFUL) | ((u64)pci_rd(b, dv, f, off + 4) << 32); if (!found) { phys = p; found = 1; } off += 4; }
        else if (!found && (bar & ~0xFUL)) { phys = bar & ~0xFUL; found = 1; }
    }
    if (!found) return 0;
    g_regs = map_mmio(phys);
    if (!g_regs) return 0;
    gw8(0x37, 0x10);                                                    /* reset */
    for (int i = 0; i < 1000 && (gr8(0x37) & 0x10); i++) udelay(100);
    for (int i = 0; i < 6; i++) nic.mac[i] = gr8((u32)i);
    u64 rp = pmm_alloc(), tp = pmm_alloc();
    u64 rb = pmm_alloc_contig(G_NRX * 2048 / 4096), tb = pmm_alloc_contig(G_NTX * 2048 / 4096);
    if (!rp || !tp || !rb || !tb) return 0;
    g_rxd = (struct g_desc *)rp; g_txd = (struct g_desc *)tp; g_rxb = (u8 *)rb; g_txb = (u8 *)tb;
    for (int i = 0; i < G_NRX; i++) {
        g_rxd[i].addr = rb + (u64)i * 2048; g_rxd[i].opts2 = 0;
        g_rxd[i].opts1 = (1u << 31) | (i == G_NRX - 1 ? (1u << 30) : 0) | 2048;
    }
    gw8(0x50, 0xC0);                                                    /* 9346CR: unlock config registers */
    gw16(0xE0, gr16(0xE0) | 0x20);                                      /* CPlusCmd: PCI multiple read/write off, no VLAN stripping side effects */
    gw16(0xDA, 2040);                                                   /* RxMaxSize */
    gw8(0xEC, 0x3B);                                                    /* MaxTxPacketSize (in 128 byte units) */
    gw32(0x44, 0x0000E70F | (1u << 7));                                 /* RxConfig: accept broadcast, multicast, physical match, no FIFO threshold */
    gw32(0x40, (3u << 24) | (7u << 8));                                 /* TxConfig: IFG normal, max DMA burst */
    gw32(0xE4, (u32)rp); gw32(0xE8, (u32)(rp >> 32));                   /* RxDescStartAddr */
    gw32(0x20, (u32)tp); gw32(0x24, (u32)(tp >> 32));                   /* TxDescStartAddrLow/High (normal priority) */
    gw8(0x37, 0x0C);                                                    /* RE | TE */
    gw16(0x3C, 0);                                                      /* no interrupts */
    gw8(0x50, 0x00);                                                    /* lock config registers */
    g_rxcur = g_txcur = 0;
    for (int i = 0; i < G_NTX; i++) g_txd[i].opts1 = 0;
    g_txd[G_NTX - 1].opts1 = (1u << 30);                                /* EOR */
    nic.name = "rtl8168"; nic.vid = vid; nic.pid = pid;
    nic.send = g_send; nic.poll = g_poll; nic.link = g_link;
    return 1;
}

/* ---------------- network layers ---------------- */
static u32 my_ip, my_mask, my_gw;
struct arpent { u32 ip; u8 mac[6]; int valid; };
static struct arpent arpt[8];
static int arp_next;

static const u8 bcast[6] = { 255, 255, 255, 255, 255, 255 };
static volatile int ping_wait_id = -1, ping_got;
static volatile u64 ping_t0;
static u16 ip_id = 1;

static u16 csum(const void *p, u32 n) {
    const u8 *b = p; u32 s = 0;
    for (; n > 1; n -= 2, b += 2) s += (u32)((b[0] << 8) | b[1]);
    if (n) s += (u32)(b[0] << 8);
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (u16)~s;
}
static void arp_learn(u32 ip, const u8 *mac) {
    for (int i = 0; i < 8; i++) if (arpt[i].valid && arpt[i].ip == ip) { memcpy(arpt[i].mac, mac, 6); return; }
    struct arpent *e = &arpt[arp_next++ & 7];
    e->ip = ip; memcpy(e->mac, mac, 6); e->valid = 1;
}
static const u8 *arp_find(u32 ip) {
    for (int i = 0; i < 8; i++) if (arpt[i].valid && arpt[i].ip == ip) return arpt[i].mac;
    return 0;
}
static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u32 get32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

static void send_arp(int op, const u8 *dmac, u32 tip, const u8 *thw) {
    u8 f[60]; memset(f, 0, sizeof f);
    memcpy(f, dmac, 6); memcpy(f + 6, nic.mac, 6); f[12] = 0x08; f[13] = 0x06;
    f[14] = 0; f[15] = 1; f[16] = 0x08; f[17] = 0; f[18] = 6; f[19] = 4; f[20] = 0; f[21] = (u8)op;
    memcpy(f + 22, nic.mac, 6); put32(f + 28, my_ip);
    memcpy(f + 32, thw, 6); put32(f + 38, tip);
    if (nic.send(f, 42) == 0) tx_frames++;
}

static int send_ip(u32 dst, u8 proto, const void *data, u32 len) {
    u8 f[1514];
    if (len > 1480) return -1;
    u32 hop = ((dst & my_mask) == (my_ip & my_mask)) ? dst : my_gw;
    const u8 *mac = dst == 0xFFFFFFFF ? bcast : arp_find(hop);
    if (!mac) { static const u8 z[6]; send_arp(1, bcast, hop, z); return -2; }
    memcpy(f, mac, 6); memcpy(f + 6, nic.mac, 6); f[12] = 0x08; f[13] = 0x00;
    u8 *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0; ip[2] = (u8)((20 + len) >> 8); ip[3] = (u8)(20 + len);
    ip[4] = (u8)(ip_id >> 8); ip[5] = (u8)ip_id; ip_id++; ip[6] = 0; ip[7] = 0; ip[8] = 64; ip[9] = proto;
    ip[10] = ip[11] = 0; put32(ip + 12, my_ip); put32(ip + 16, dst);
    u16 c = csum(ip, 20); ip[10] = (u8)(c >> 8); ip[11] = (u8)c;
    memcpy(ip + 20, data, len);
    if (nic.send(f, 34 + len) < 0) return -1;
    tx_frames++;
    return 0;
}

static void rx_frame(const u8 *f, u32 len) {
    rx_frames++;
    u16 type = (u16)((f[12] << 8) | f[13]);
    if (type == 0x0806 && len >= 42) {
        if (f[14] != 0 || f[15] != 1 || f[16] != 8 || f[17] != 0 || f[18] != 6 || f[19] != 4) return;
        int op = f[21];
        u32 sip = get32(f + 28), tip = get32(f + 38);
        if (sip) arp_learn(sip, f + 22);
        if (op == 1 && my_ip && tip == my_ip) send_arp(2, f + 22, sip, f + 22);
    } else if (type == 0x0800 && len >= 34) {
        const u8 *ip = f + 14;
        u32 ihl = (u32)(ip[0] & 15) * 4, tl = (u32)((ip[2] << 8) | ip[3]);
        if ((ip[0] >> 4) != 4 || ihl < 20 || tl < ihl || tl + 14 > len || csum(ip, ihl) != 0) return;
        u32 dst = get32(ip + 16), src = get32(ip + 12);
        if (!my_ip || (dst != my_ip && dst != 0xFFFFFFFF)) return;
        if (ip[9] == 1 && tl >= ihl + 8) {                  /* ICMP */
            const u8 *ic = ip + ihl; u32 n = tl - ihl;
            if (ic[0] == 8) {                               /* echo request -> reply */
                u8 r[1480]; if (n > sizeof r) return;
                memcpy(r, ic, n); r[0] = 0; r[2] = r[3] = 0;
                u16 c = csum(r, n); r[2] = (u8)(c >> 8); r[3] = (u8)c;
                arp_learn(src, f + 6);
                send_ip(src, 1, r, n);
            } else if (ic[0] == 0 && ping_wait_id >= 0 && (int)((ic[4] << 8) | ic[5]) == ping_wait_id) {
                ping_got = 1;
            }
        }
    }
}

/* ---------------- init / poll / syscalls ---------------- */
static int polling;
void net_poll(void) {
    if (!nic_ok || polling) return;
    polling = 1;
    nic.poll();
    polling = 0;
}

void net_init(void) {
    int found = 0;
    for (int b = 0; b < 8; b++) for (int d = 0; d < 32; d++) for (int f = 0; f < 8; f++) {
        u32 id = pci_rd(b, d, f, 0);
        if ((id & 0xFFFF) == 0xFFFF) { if (f == 0) break; continue; }
        u32 cls = pci_rd(b, d, f, 8) >> 16;
        if (cls == 0x0200) {                                /* Ethernet controller */
            u16 vid = (u16)id, pid = (u16)(id >> 16);
            ls("net: ethernet controller "); lx(vid, 4); lc(':'); lx(pid, 4); ls(" at "); lx((u32)b, 2); lc(':'); lx((u32)d, 2); lc('.'); lx((u32)f, 1);
            found++;
            int ok = 0;
            if (!nic_ok) {
                if (vid == 0x8086 && (pid == 0x100E || pid == 0x100F || pid == 0x10D3 || pid == 0x153A || pid == 0x1502 || pid == 0x1503 || pid == 0x1004 || pid == 0x100C))
                    ok = e1000_attach(b, d, f, vid, pid);
                else if (vid == 0x10EC && pid == 0x8139)
                    ok = rtl8139_attach(b, d, f, vid, pid);
                else if ((vid == 0x10EC && (pid == 0x8168 || pid == 0x8169 || pid == 0x8167 || pid == 0x8136 || pid == 0x8161 || pid == 0x8162)) || (vid == 0x1186 && pid == 0x4300))
                    ok = rtl8168_attach(b, d, f, vid, pid);
            }
            if (ok) {
                nic_ok = 1;
                ls(" - driver "); ls(nic.name); ls(", MAC ");
                for (int i = 0; i < 6; i++) { lx(nic.mac[i], 2); if (i < 5) lc(':'); }
            } else ls(" - no driver yet");
            lend();
        }
        if (f == 0 && !(pci_rd(b, d, 0, 0x0C) & 0x800000)) break;
    }
    if (!found) { ls("net: no ethernet controller found"); lend(); }
}

struct netinfo { u8 present, link; u8 mac[6]; u32 ip, mask, gw, rx, tx; u16 vid, pid; char name[16]; };
s64 net_info(u64 uout) {
    struct netinfo i; memset(&i, 0, sizeof i);
    if (nic_ok) {
        i.present = 1; i.link = (u8)nic.link(); memcpy(i.mac, nic.mac, 6);
        i.ip = my_ip; i.mask = my_mask; i.gw = my_gw; i.rx = rx_frames; i.tx = tx_frames; i.vid = nic.vid; i.pid = nic.pid;
        for (int k = 0; nic.name[k] && k < 15; k++) i.name[k] = nic.name[k];
    }
    return copy_to_user(uout, &i, sizeof i) < 0 ? -EFAULT : 0;
}
s64 net_config(u64 ip, u64 mask, u64 gw) {
    if (!nic_ok) return -ENODEV;
    my_ip = (u32)ip; my_mask = (u32)mask; my_gw = (u32)gw;
    for (int i = 0; i < 8; i++) arpt[i].valid = 0;
    return 0;
}
/* send one ICMP echo request and wait for the reply; returns the round trip in ms (10 ms resolution) or -ETIMEDOUT */
s64 net_ping(u64 ip, u64 timeout_ms) {
    static int seq;
    if (!nic_ok) return -ENODEV;
    if (!my_ip) return -ENETUNREACH;
    u64 tmo = timeout_ms / 10 + 1, start = ticks, sent = 0, last_try = ~0UL;
    int id = 0x4E50 + (++seq & 0xFF);
    u8 m[16]; memset(m, 0, sizeof m);
    m[0] = 8; m[4] = (u8)(id >> 8); m[5] = (u8)id; m[6] = (u8)(seq >> 8); m[7] = (u8)seq;
    for (int i = 8; i < 16; i++) m[i] = (u8)('a' + i);
    u16 c = csum(m, 16); m[2] = (u8)(c >> 8); m[3] = (u8)c;
    ping_got = 0; ping_wait_id = id;
    while (ticks - start < tmo) {
        if (!sent && ticks != last_try) {                   /* unresolved next hop: send_ip() asks ARP, retry next tick */
            last_try = ticks;
            if (send_ip((u32)ip, 1, m, 16) == 0) { sent = 1; ping_t0 = ticks; }
        }
        net_poll();
        if (ping_got) { ping_wait_id = -1; return (s64)((ticks - ping_t0) * 10); }
        yield();
    }
    ping_wait_id = -1;
    return -ETIMEDOUT;
}
