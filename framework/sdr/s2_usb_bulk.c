/*
 * s2_usb_bulk.c — Shared freestanding Linux usbfs transport for Sparrow2 usb0bulk10.
 *
 * SPDX-License-Identifier: MIT
 *
 * Zero libc dependencies: on aarch64 Linux (both -nostdlib freestanding daemons
 * and Bionic .so plugins), uses direct svc #0 syscalls matching dji_vop_display.c.
 * On host tests, callers pass s2_usb_bulk_ops_t mocks.
 */

#include "s2_usb_bulk.h"

/* ============================================================================
 * Minimal freestanding string/integer helpers (zero libc)
 * ============================================================================ */

static int s2ub_has_char(const char *s, char c)
{
    while (*s) {
        if (*s++ == c) return 1;
    }
    return 0;
}

static size_t s2ub_append(char *dst, size_t pos, size_t cap, const char *src)
{
    if (!dst || cap == 0u || !src) return pos;
    while (*src && pos + 1u < cap) {
        dst[pos++] = *src++;
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t s2ub_parse_hex(const char *s)
{
    uint32_t v = 0u;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s) {
        char c = *s++;
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
    }
    return v;
}

static uint32_t s2ub_parse_dec(const char *s)
{
    uint32_t v = 0u;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static void s2ub_fmt_3dec(char dst[4], uint32_t v)
{
    dst[0] = (char)('0' + (v / 100u) % 10u);
    dst[1] = (char)('0' + (v / 10u) % 10u);
    dst[2] = (char)('0' + (v % 10u));
    dst[3] = '\0';
}

/* ============================================================================
 * Default Linux aarch64 direct syscall backend (freestanding, zero libc)
 * ============================================================================ */

#if defined(__aarch64__) && defined(__linux__) && !defined(S2_USB_BULK_HOST_TEST)

#define S2UB_SYS_ioctl       29u
#define S2UB_SYS_openat      56u
#define S2UB_SYS_close       57u
#define S2UB_SYS_getdents64  61u
#define S2UB_SYS_read        63u
#define S2UB_AT_FDCWD        (-100)

static inline int64_t s2ub_sc6(uint64_t nr, uint64_t a0, uint64_t a1,
                               uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    register uint64_t x8 __asm__("x8") = nr;
    register uint64_t x0 __asm__("x0") = a0;
    register uint64_t x1 __asm__("x1") = a1;
    register uint64_t x2 __asm__("x2") = a2;
    register uint64_t x3 __asm__("x3") = a3;
    register uint64_t x4 __asm__("x4") = a4;
    register uint64_t x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return (int64_t)x0;
}

static int s2ub_sys_open(const char *path, int flags, void *user)
{
    (void)user;
    return (int)s2ub_sc6(S2UB_SYS_openat, (uint64_t)(int64_t)S2UB_AT_FDCWD,
                         (uint64_t)(uintptr_t)path, (uint64_t)(uint32_t)flags,
                         0u, 0u, 0u);
}

static int s2ub_sys_close(int fd, void *user)
{
    (void)user;
    return (int)s2ub_sc6(S2UB_SYS_close, (uint64_t)(uint32_t)fd, 0u, 0u, 0u, 0u, 0u);
}

static int64_t s2ub_sys_read(int fd, void *buf, size_t len, void *user)
{
    (void)user;
    return s2ub_sc6(S2UB_SYS_read, (uint64_t)(uint32_t)fd,
                    (uint64_t)(uintptr_t)buf, (uint64_t)len, 0u, 0u, 0u);
}

static int64_t s2ub_sys_getdents64(int fd, void *buf, size_t len, void *user)
{
    (void)user;
    return s2ub_sc6(S2UB_SYS_getdents64, (uint64_t)(uint32_t)fd,
                    (uint64_t)(uintptr_t)buf, (uint64_t)len, 0u, 0u, 0u);
}

static int64_t s2ub_sys_ioctl(int fd, unsigned long req, void *arg, void *user)
{
    (void)user;
    return s2ub_sc6(S2UB_SYS_ioctl, (uint64_t)(uint32_t)fd, (uint64_t)req,
                    (uint64_t)(uintptr_t)arg, 0u, 0u, 0u);
}

static const s2_usb_bulk_ops_t g_s2ub_default_ops = {
    s2ub_sys_open,
    s2ub_sys_close,
    s2ub_sys_read,
    s2ub_sys_getdents64,
    s2ub_sys_ioctl,
    NULL
};

#else

static int s2ub_stub_open(const char *path, int flags, void *user)
{
    (void)path; (void)flags; (void)user;
    return -1;
}

static int s2ub_stub_close(int fd, void *user)
{
    (void)fd; (void)user;
    return -1;
}

static int64_t s2ub_stub_read(int fd, void *buf, size_t len, void *user)
{
    (void)fd; (void)buf; (void)len; (void)user;
    return -1;
}

static int64_t s2ub_stub_getdents64(int fd, void *buf, size_t len, void *user)
{
    (void)fd; (void)buf; (void)len; (void)user;
    return -1;
}

static int64_t s2ub_stub_ioctl(int fd, unsigned long req, void *arg, void *user)
{
    (void)fd; (void)req; (void)arg; (void)user;
    return -1;
}

static const s2_usb_bulk_ops_t g_s2ub_default_ops = {
    s2ub_stub_open,
    s2ub_stub_close,
    s2ub_stub_read,
    s2ub_stub_getdents64,
    s2ub_stub_ioctl,
    NULL
};

#endif

static const s2_usb_bulk_ops_t *s2ub_resolve_ops(const s2_usb_bulk_ops_t *ops)
{
    return ops ? ops : &g_s2ub_default_ops;
}

const s2_usb_bulk_ops_t *s2_usb_default_ops(void)
{
    return &g_s2ub_default_ops;
}

static int s2ub_read_sys_str(const s2_usb_bulk_ops_t *ops, const char *path,
                             char *buf, size_t max)
{
    if (!ops || !ops->open_fd || !ops->read_fd || !ops->close_fd || !buf || max < 2u) {
        return -1;
    }
    int fd = ops->open_fd(path, S2_USB_O_RDONLY | S2_USB_O_CLOEXEC, ops->user);
    if (fd < 0) return -1;
    int64_t n = ops->read_fd(fd, buf, max - 1u, ops->user);
    (void)ops->close_fd(fd, ops->user);
    if (n <= 0) return -1;
    buf[n] = '\0';
    return 0;
}

/* ============================================================================
 * Public API
 * ============================================================================ */

int s2_usb_find_devnode_ops(const s2_usb_bulk_ops_t *ops,
                            uint32_t vid, uint32_t pid,
                            char *out_path, size_t out_cap)
{
    const s2_usb_bulk_ops_t *io = s2ub_resolve_ops(ops);
    if (!io->open_fd || !io->close_fd || !io->read_fd || !io->getdents64_fd ||
        !out_path || out_cap < 24u) {
        return -1;
    }
    out_path[0] = '\0';

    int dfd = io->open_fd("/sys/bus/usb/devices",
                          S2_USB_O_RDONLY | S2_USB_O_DIRECTORY | S2_USB_O_CLOEXEC,
                          io->user);
    if (dfd < 0) return -1;

    uint8_t dbuf[4096];
    int found = 0;

    for (;;) {
        int64_t n = io->getdents64_fd(dfd, dbuf, sizeof(dbuf), io->user);
        if (n <= 0) break;

        int64_t pos = 0;
        while (pos < n) {
            const s2_linux_dirent64_t *de = (const s2_linux_dirent64_t *)(const void *)(dbuf + pos);
            if (de->d_reclen == 0u || pos + (int64_t)de->d_reclen > n) break;
            pos += (int64_t)de->d_reclen;

            const char *name = de->d_name;
            if (name[0] == '.' || name[0] == '\0' || s2ub_has_char(name, ':')) continue;

            char p[192];
            char tmp[32];
            size_t base_len = 0u;
            base_len = s2ub_append(p, base_len, sizeof(p), "/sys/bus/usb/devices/");
            base_len = s2ub_append(p, base_len, sizeof(p), name);
            if (base_len + 16u >= sizeof(p)) continue;

            (void)s2ub_append(p, base_len, sizeof(p), "/idVendor");
            if (s2ub_read_sys_str(io, p, tmp, sizeof(tmp)) != 0 ||
                s2ub_parse_hex(tmp) != vid) {
                continue;
            }

            (void)s2ub_append(p, base_len, sizeof(p), "/idProduct");
            if (s2ub_read_sys_str(io, p, tmp, sizeof(tmp)) != 0 ||
                s2ub_parse_hex(tmp) != pid) {
                continue;
            }

            (void)s2ub_append(p, base_len, sizeof(p), "/busnum");
            if (s2ub_read_sys_str(io, p, tmp, sizeof(tmp)) != 0) continue;
            uint32_t bus = s2ub_parse_dec(tmp);

            (void)s2ub_append(p, base_len, sizeof(p), "/devnum");
            if (s2ub_read_sys_str(io, p, tmp, sizeof(tmp)) != 0) continue;
            uint32_t dev = s2ub_parse_dec(tmp);

            char b3[4], d3[4];
            s2ub_fmt_3dec(b3, bus);
            s2ub_fmt_3dec(d3, dev);

            size_t opos = 0u;
            opos = s2ub_append(out_path, opos, out_cap, "/dev/bus/usb/");
            opos = s2ub_append(out_path, opos, out_cap, b3);
            opos = s2ub_append(out_path, opos, out_cap, "/");
            (void)s2ub_append(out_path, opos, out_cap, d3);
            found = 1;
            break;
        }
        if (found) break;
    }

    (void)io->close_fd(dfd, io->user);
    return found ? 0 : -1;
}

int s2_usb_find_devnode(uint32_t vid, uint32_t pid, char *out_path, size_t out_cap)
{
    return s2_usb_find_devnode_ops(NULL, vid, pid, out_path, out_cap);
}

int s2_usb_open_bulk10_ops(const s2_usb_bulk_ops_t *ops)
{
    const s2_usb_bulk_ops_t *io = s2ub_resolve_ops(ops);
    if (!io->open_fd || !io->close_fd || !io->ioctl_fd) return -1;

    char devpath[64];
    if (s2_usb_find_devnode_ops(io, S2_USB_VID_DJI, S2_USB_PID_SPARROW2,
                                devpath, sizeof(devpath)) != 0) {
        return -1;
    }

    int fd = io->open_fd(devpath, S2_USB_O_RDWR | S2_USB_O_CLOEXEC, io->user);
    if (fd < 0) return -1;

    uint32_t iface = S2_USB_IFACE_BULK10;
    if (io->ioctl_fd(fd, S2_USBDEVFS_CLAIMINTERFACE, &iface, io->user) < 0) {
        (void)io->close_fd(fd, io->user);
        return -1;
    }
    return fd;
}

int s2_usb_open_bulk10(void)
{
    return s2_usb_open_bulk10_ops(NULL);
}

void s2_usb_close_bulk10_ops(const s2_usb_bulk_ops_t *ops, int fd)
{
    if (fd < 0) return;
    const s2_usb_bulk_ops_t *io = s2ub_resolve_ops(ops);
    uint32_t iface = S2_USB_IFACE_BULK10;
    if (io->ioctl_fd) {
        (void)io->ioctl_fd(fd, S2_USBDEVFS_RELEASEINTERFACE, &iface, io->user);
    }
    if (io->close_fd) {
        (void)io->close_fd(fd, io->user);
    }
}

void s2_usb_close_bulk10(int fd)
{
    s2_usb_close_bulk10_ops(NULL, fd);
}

int64_t s2_usb_bulk_xfer_ops(const s2_usb_bulk_ops_t *ops,
                             int fd, uint32_t ep, void *buf,
                             uint32_t len, uint32_t timeout_ms)
{
    const s2_usb_bulk_ops_t *io = s2ub_resolve_ops(ops);
    if (fd < 0 || !io->ioctl_fd) return -1;
    s2_usbdevfs_bulktransfer_t bt;
    bt.ep      = ep;
    bt.len     = len;
    bt.timeout = timeout_ms;
    bt.pad     = 0u;
    bt.data    = buf;
    return io->ioctl_fd(fd, S2_USBDEVFS_BULK, &bt, io->user);
}

int64_t s2_usb_bulk_xfer(int fd, uint32_t ep, void *buf,
                         uint32_t len, uint32_t timeout_ms)
{
    return s2_usb_bulk_xfer_ops(NULL, fd, ep, buf, len, timeout_ms);
}

int s2_usb_bulk_read_exact_ops(const s2_usb_bulk_ops_t *ops,
                               int fd, uint8_t *dst,
                               uint32_t total, uint32_t timeout_ms)
{
    if (fd < 0 || (!dst && total > 0u)) return -1;
    uint32_t got = 0u;
    while (got < total) {
        uint32_t rem = total - got;
        uint32_t chunk = (rem > S2_USB_BULK_MAX_CHUNK) ? S2_USB_BULK_MAX_CHUNK : rem;
        int64_t n = s2_usb_bulk_xfer_ops(ops, fd, S2_USB_EP_IN, dst + got, chunk, timeout_ms);
        if (n < 0) return -1;
        if (n == 0) continue;
        got += (uint32_t)n;
    }
    return 0;
}

int s2_usb_bulk_read_exact(int fd, uint8_t *dst, uint32_t total, uint32_t timeout_ms)
{
    return s2_usb_bulk_read_exact_ops(NULL, fd, dst, total, timeout_ms);
}

int s2_usb_cmd_ops(const s2_usb_bulk_ops_t *ops,
                   int fd, uint32_t cmd,
                   uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                   s2_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
                   uint32_t timeout_ms)
{
    if (fd < 0 || !rsp) return -1;
    s2_wtfg3_req_t req;
    req.magic = S2_WTFG3_MAGIC;
    req.cmd   = cmd;
    req.a0    = a0;
    req.a1    = a1;
    req.a2    = a2;
    req.a3    = a3;

    if (s2_usb_bulk_xfer_ops(ops, fd, S2_USB_EP_OUT, &req, (uint32_t)sizeof(req), 2000u) !=
        (int64_t)sizeof(req)) {
        return -1;
    }
    if (s2_usb_bulk_read_exact_ops(ops, fd, (uint8_t *)rsp, (uint32_t)sizeof(*rsp),
                                   timeout_ms) != 0) {
        return -1;
    }
    if (rsp->magic != S2_WTFG3_MAGIC || rsp->cmd != cmd) {
        return -1;
    }
    if (rsp->len > 0u) {
        if (!payload || rsp->len > max_len) return -1;
        if (s2_usb_bulk_read_exact_ops(ops, fd, (uint8_t *)payload, rsp->len,
                                       timeout_ms) != 0) {
            return -1;
        }
    }
    return 0;
}

int s2_usb_cmd(int fd, uint32_t cmd,
               uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
               s2_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
               uint32_t timeout_ms)
{
    return s2_usb_cmd_ops(NULL, fd, cmd, a0, a1, a2, a3, rsp, payload, max_len, timeout_ms);
}
