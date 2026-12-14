/*
 * usbmon_cap.c -- Freestanding static aarch64 full-payload USB capturer for the
 * DJI Goggles 3 (e3t_zv902) using the kernel binary usbmon interface.
 *
 * WHY a binary reader: the usbmon *text* files (/sys/kernel/debug/usb/usbmon/<N>u)
 * truncate captured data to 32 bytes per URB (DATA_MAX in mon_text.c), so they
 * cannot reconstruct a full firmware image. The *binary* interface (/dev/usbmonN,
 * driver mon_bin) delivers the FULL payload bytes, which is what firmware
 * reassembly needs. This program reads that interface and writes a simple,
 * self-describing "UBC1" capture file that framework/sdr/usbmon_parse.py parses
 * and reassembles on the PC.
 *
 * Zero libc dependencies (raw aarch64 syscalls, same style as s2_usb3_ctl.c), so
 * it drops onto the E3T Linux rootfs with no shared-object requirements.
 *
 * READ-ONLY on the bus: usbmon is a passive kernel monitor. This program never
 * submits, injects or modifies USB traffic; it only observes. It writes exactly
 * one file (the capture) and nothing else on the device.
 *
 * Status: host-built / HW-untested (no hardware is touched from the agent session).
 * Use `--probe` first on the goggles to sanity-check the decoded mon_bin header
 * fields against the running kernel (5.4.123) before trusting a real capture.
 *
 * Usage (run as root on the goggles):
 *   usbmon_cap --probe <busN> [count]        # decode & print N events, no file
 *   usbmon_cap <busN> <outfile> [secs] [ep] [dir]
 *     busN   : usbmon device index == USB bus number (0 = all buses)
 *     outfile: UBC1 capture path (put it under a tmpfs or ignored dir)
 *     secs   : stop after this many seconds (default 20)
 *     ep     : optional endpoint number filter (e.g. 1), without direction bit
 *     dir    : optional 'o' (OUT) or 'i' (IN) filter; requires ep
 *
 * Example (capture bulk-OUT to ep 1 on bus 2 for 25 s):
 *   usbmon_cap 2 /data/local/tmp/boot.ubc 25 1 o
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long  u64;
typedef signed char    s8;
typedef signed int     s32;
typedef signed long    s64;
typedef unsigned long  size_t;

#define NULL ((void *)0)

/* Linux aarch64 syscall numbers */
#define SYS_ioctl         29
#define SYS_openat        56
#define SYS_close         57
#define SYS_read          63
#define SYS_write         64
#define SYS_ppoll         73
#define SYS_exit_group    94
#define SYS_clock_gettime 113

#define AT_FDCWD   (-100)
#define O_RDONLY   0
#define O_WRONLY   1
#define O_CREAT    0100
#define O_TRUNC    01000
#define CLOCK_MONOTONIC 1
#define POLLIN     0x0001

/* mon_bin (kernel binary usbmon) ioctls. MON_IOC_MAGIC = 0x92.
 * _IO(t,nr)       = (t<<8)|nr
 * _IOW(t,nr,size) = (1u<<30)|((size)<<16)|((t)<<8)|(nr)
 * struct mon_bin_get is { void* hdr; void* data; size_t alloc; } = 24 bytes. */
#define MON_IOCT_RING_SIZE  0x00009204UL           /* _IO(0x92, 4)  arg = bytes  */
#define MON_IOCQ_RING_SIZE  0x00009205UL           /* _IO(0x92, 5)               */
#define MON_IOCX_GETX       0x4018920aUL           /* _IOW(0x92,10,mon_bin_get)  */

/* 64-byte mon_bin header delivered by MON_IOCX_GETX (== pcap DLT_USB_LINUX_MMAPPED). */
struct monhdr {
    u64 id;            /* 0  */
    u8  type;          /* 8  */
    u8  xfer_type;     /* 9  */
    u8  epnum;         /* 10 */
    u8  devnum;        /* 11 */
    u16 busnum;        /* 12 */
    s8  flag_setup;    /* 14 */
    s8  flag_data;     /* 15 */
    s64 ts_sec;        /* 16 */
    s32 ts_usec;       /* 24 */
    s32 status;        /* 28 */
    u32 len_urb;       /* 32 reported transfer length */
    u32 len_cap;       /* 36 delivered (captured) length */
    u8  setup[8];      /* 40 setup packet / iso descriptor */
    s32 interval;      /* 48 */
    s32 start_frame;   /* 52 */
    u32 xfer_flags;    /* 56 */
    u32 ndesc;         /* 60 */
};                     /* 64 bytes */

_Static_assert(sizeof(struct monhdr) == 64, "mon_bin header must be 64 bytes");
_Static_assert(__builtin_offsetof(struct monhdr, busnum) == 12, "busnum @12");
_Static_assert(__builtin_offsetof(struct monhdr, ts_sec) == 16, "ts_sec @16");
_Static_assert(__builtin_offsetof(struct monhdr, status) == 28, "status @28");
_Static_assert(__builtin_offsetof(struct monhdr, len_urb) == 32, "len_urb @32");
_Static_assert(__builtin_offsetof(struct monhdr, len_cap) == 36, "len_cap @36");

struct mon_bin_get {
    struct monhdr *hdr;
    void          *data;
    size_t         alloc;
};

struct timespec { s64 tv_sec; s64 tv_nsec; };
struct pollfd   { int fd; short events; short revents; };

/* ------------------------------------------------------------------ */
static inline s64 sc6(u64 nr, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5)
{
    register u64 x8 __asm__("x8") = nr;
    register u64 x0 __asm__("x0") = a0;
    register u64 x1 __asm__("x1") = a1;
    register u64 x2 __asm__("x2") = a2;
    register u64 x3 __asm__("x3") = a3;
    register u64 x4 __asm__("x4") = a4;
    register u64 x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return (s64)x0;
}
static s64 sys_open(const char *p, int fl, int md)
{ return sc6(SYS_openat, (u64)AT_FDCWD, (u64)p, (u64)fl, (u64)md, 0, 0); }
static s64 sys_close(int fd) { return sc6(SYS_close, (u64)fd, 0, 0, 0, 0, 0); }
__attribute__((unused)) static s64 sys_read(int fd, void *b, size_t n) { return sc6(SYS_read, (u64)fd, (u64)b, n, 0, 0, 0); }
static s64 sys_write(int fd, const void *b, size_t n) { return sc6(SYS_write, (u64)fd, (u64)b, n, 0, 0, 0); }
static s64 sys_ioctl(int fd, u64 req, u64 arg) { return sc6(SYS_ioctl, (u64)fd, req, arg, 0, 0, 0); }
static s64 sys_ppoll(struct pollfd *p, u64 n, struct timespec *t)
{ return sc6(SYS_ppoll, (u64)p, n, (u64)t, 0, 0, 0); }
__attribute__((unused)) static void sys_exit(int c) { sc6(SYS_exit_group, (u64)c, 0, 0, 0, 0, 0); for (;;); }

static u64 now_ms(void)
{
    struct timespec ts = {0, 0};
    sc6(SYS_clock_gettime, CLOCK_MONOTONIC, (u64)&ts, 0, 0, 0, 0);
    return (u64)ts.tv_sec * 1000ULL + (u64)ts.tv_nsec / 1000000ULL;
}

static size_t slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int streq(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return (*a == 0 && *b == 0); }
static void outs(const char *s) { sys_write(1, s, slen(s)); }
static void errs(const char *s) { sys_write(2, s, slen(s)); }

static void out_u64(u64 v)
{
    char b[24]; int i = 0;
    if (v == 0) { sys_write(1, "0", 1); return; }
    while (v) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i--) sys_write(1, &b[i], 1);
}
static void out_hex2(u8 v)
{
    static const char H[] = "0123456789abcdef";
    char b[2]; b[0] = H[(v >> 4) & 0xf]; b[1] = H[v & 0xf];
    sys_write(1, b, 2);
}
static u32 parse_dec(const char *s)
{ u32 v = 0; while (*s >= '0' && *s <= '9') v = v * 10u + (u32)(*s++ - '0'); return v; }

/* ---- UBC1 output framing (must match usbmon_parse.py) ---------------
 * header: 'UBC1' | u16 version=1 | u16 flags=0
 * record: u64 id | u64 ts_us | u8 event | u8 xfer | u8 epnum(raw) |
 *         u8 devnum | u16 busnum | s32 status | u32 length | u32 len_cap | data */
static void put_u16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put_u32(u8 *p, u32 v)
{ p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void put_u64(u8 *p, u64 v) { put_u32(p, (u32)v); put_u32(p + 4, (u32)(v >> 32)); }

#define DATA_CAP (256u * 1024u)       /* max payload we keep per URB */
static struct monhdr g_hdr;
static u8 g_data[DATA_CAP];
static u8 g_rec[34];

static int write_all(int fd, const void *buf, size_t n)
{
    const u8 *p = (const u8 *)buf; size_t off = 0;
    while (off < n) {
        s64 w = sys_write(fd, p + off, n - off);
        if (w <= 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

static void usage(void)
{
    errs("usage:\n");
    errs("  usbmon_cap --probe <busN> [count]\n");
    errs("  usbmon_cap <busN> <outfile> [secs] [ep] [dir(o|i)]\n");
}

static int open_usbmon(u32 busn)
{
    /* /dev/usbmon0 captures all buses; /dev/usbmonN captures bus N. */
    char path[32];
    const char *base = "/dev/usbmon";
    int i = 0; while (base[i]) { path[i] = base[i]; i++; }
    /* append decimal busn */
    char tmp[12]; int t = 0; u32 v = busn;
    if (v == 0) tmp[t++] = '0';
    else { while (v) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; } }
    while (t--) path[i++] = tmp[t];
    path[i] = 0;
    s64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) { errs("open "); errs(path); errs(" failed (usbmon loaded? root?)\n"); }
    return (int)fd;
}

/* Fetch one event via MON_IOCX_GETX into g_hdr/g_data. Returns len_cap, or <0. */
static s64 fetch_event(int fd)
{
    struct mon_bin_get get;
    get.hdr = &g_hdr;
    get.data = g_data;
    get.alloc = DATA_CAP;
    s64 r = sys_ioctl(fd, MON_IOCX_GETX, (u64)&get);
    if (r < 0) return r;
    return (s64)g_hdr.len_cap;
}

int c_main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 2; }

    int probe = 0, ai = 1;
    if (streq(argv[1], "--probe")) { probe = 1; ai = 2; }
    if (argc < ai + 1) { usage(); return 2; }

    u32 busn = parse_dec(argv[ai]);
    const char *outfile = NULL;
    u32 secs = 20, count = 8;
    int ep_filter = -1, dir_in = -1; /* dir_in: 1=IN,0=OUT,-1=any */

    if (probe) {
        if (argc >= ai + 2) count = parse_dec(argv[ai + 1]);
    } else {
        if (argc < ai + 2) { usage(); return 2; }
        outfile = argv[ai + 1];
        if (argc >= ai + 3) secs = parse_dec(argv[ai + 2]);
        if (argc >= ai + 4) ep_filter = (int)parse_dec(argv[ai + 3]);
        if (argc >= ai + 5) {
            if (argv[ai + 4][0] == 'o') dir_in = 0;
            else if (argv[ai + 4][0] == 'i') dir_in = 1;
        }
    }

    int fd = open_usbmon(busn);
    if (fd < 0) return 1;

    /* Grow the ring so large bulk URBs are captured whole (best effort). */
    sys_ioctl(fd, MON_IOCT_RING_SIZE, 8u * 1024u * 1024u);

    int ofd = -1;
    if (!probe) {
        ofd = (int)sys_open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (ofd < 0) { errs("cannot open outfile\n"); sys_close(fd); return 1; }
        u8 fh[8]; fh[0] = 'U'; fh[1] = 'B'; fh[2] = 'C'; fh[3] = '1';
        put_u16(fh + 4, 1); put_u16(fh + 6, 0);
        if (write_all(ofd, fh, 8) < 0) { errs("write header failed\n"); return 1; }
    }

    u64 deadline = now_ms() + (u64)secs * 1000ULL;
    u64 n_written = 0, n_bytes = 0, n_probe = 0;

    for (;;) {
        if (!probe && now_ms() >= deadline) break;
        if (probe && n_probe >= count) break;

        struct pollfd pfd; pfd.fd = fd; pfd.events = POLLIN; pfd.revents = 0;
        struct timespec to = {0, 200 * 1000 * 1000}; /* 200 ms slice */
        s64 pr = sys_ppoll(&pfd, 1, &to);
        if (pr <= 0) continue;              /* timeout or interrupted: re-check clock */
        if (!(pfd.revents & POLLIN)) continue;

        s64 cap = fetch_event(fd);
        if (cap < 0) continue;
        u32 len_cap = g_hdr.len_cap;
        if (len_cap > DATA_CAP) len_cap = DATA_CAP;

        u8 epraw = g_hdr.epnum;
        int is_in = (epraw & 0x80) ? 1 : 0;
        int epn = epraw & 0x7f;

        if (ep_filter >= 0 && epn != ep_filter) continue;
        if (dir_in >= 0 && is_in != dir_in) continue;

        u64 ts_us = (u64)g_hdr.ts_sec * 1000000ULL + (u64)(u32)g_hdr.ts_usec;

        if (probe) {
            outs("ev "); sys_write(1, &g_hdr.type, 1);
            outs(" xfer="); out_u64(g_hdr.xfer_type);
            outs(" bus="); out_u64(g_hdr.busnum);
            outs(" dev="); out_u64(g_hdr.devnum);
            outs(" ep=0x"); out_hex2(epraw);
            outs(is_in ? " IN" : " OUT");
            outs(" status="); out_u64((u64)(u32)g_hdr.status);
            outs(" len_urb="); out_u64(g_hdr.len_urb);
            outs(" len_cap="); out_u64(g_hdr.len_cap);
            outs("\n");
            n_probe++;
            continue;
        }

        put_u64(g_rec + 0, g_hdr.id);
        put_u64(g_rec + 8, ts_us);
        g_rec[16] = g_hdr.type;
        g_rec[17] = g_hdr.xfer_type;
        g_rec[18] = epraw;
        g_rec[19] = g_hdr.devnum;
        put_u16(g_rec + 20, g_hdr.busnum);
        put_u32(g_rec + 22, (u32)g_hdr.status);
        put_u32(g_rec + 26, g_hdr.len_urb);
        put_u32(g_rec + 30, len_cap);
        if (write_all(ofd, g_rec, 34) < 0) { errs("write rec failed\n"); break; }
        if (len_cap && write_all(ofd, g_data, len_cap) < 0) { errs("write data failed\n"); break; }
        n_written++; n_bytes += len_cap;
    }

    if (!probe) {
        sys_close(ofd);
        outs("usbmon_cap: wrote "); out_u64(n_written);
        outs(" records, "); out_u64(n_bytes); outs(" payload bytes -> ");
        outs(outfile); outs("\n");
    } else {
        outs("usbmon_cap: probe done ("); out_u64(n_probe); outs(" events)\n");
    }
    sys_close(fd);
    return 0;
}

__attribute__((naked)) void _start(void)
{
    __asm__ volatile(
        "ldr x0, [sp]\n"
        "add x1, sp, #8\n"
        "bl c_main\n"
        "mov x8, #94\n"
        "svc #0\n"
    );
}
