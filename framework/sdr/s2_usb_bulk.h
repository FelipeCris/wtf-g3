/*
 * s2_usb_bulk.h — Shared freestanding Linux usbfs transport for Sparrow2 usb0bulk10
 *                 (VID 0x2ca3, PID 0x1020, iface 10, EP 0x0b OUT / 0x8b IN).
 *
 * SPDX-License-Identifier: MIT
 *
 * Shared across:
 *   - framework/sdr/s2_sdr_daemon.c (aarch64 -ffreestanding -nostdlib)
 *   - framework/mods/mods/analog-video/analog_video.c (aarch64 Bionic .so)
 *   - Host unit tests (via injectable s2_usb_bulk_ops_t, zero OS deps)
 *
 * Device scope: wire protocol is common to N3 (e3t_zv300) and G3 (e3t_zv902).
 * N3 paths remain wire- and behavior-identical to upstream OpenDJI.
 */

#ifndef WTFG3_S2_USB_BULK_H
#define WTFG3_S2_USB_BULK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sparrow2 USB 3.0 & BootROM/LK identifiers */
#define S2_USB_VID_DJI               0x2ca3u
#define S2_USB_PID_SPARROW2          0x1020u
#define S2_USB_PID_BOOTROM           0x0040u
#define S2_USB_VID_FASTBOOT          0x18d1u
#define S2_USB_PID_FASTBOOT          0xd00du
#define S2_USB_IFACE_BULK10          10u
#define S2_USB_EP_OUT                0x0bu
#define S2_USB_EP_IN                 0x8bu
#define S2_USB_BULK_MAX_CHUNK        65536u

/* WTFG3 Sparrow2 AP hook wire protocol */
#define S2_WTFG3_MAGIC                0x494a444fu
#define S2_CMD_PING                  1u
#define S2_CMD_R32                   2u
#define S2_CMD_W32                   3u
#define S2_CMD_READ_MEM              4u
#define S2_CMD_IQ_CAPTURE            5u
#define S2_CMD_BENCH_TX              6u
#define S2_CMD_IQ_ARM_ONLY           7u
#define S2_CMD_W32_BATCH             8u
#define S2_CMD_TUNE_5G               9u
#define S2_CMD_SET_BW                10u
#define S2_CMD_SCAN_CH               11u
#define S2_CMD_IQ_STREAM_I8          12u
#define S2_CMD_IQ_STREAM_RAW         13u
#define S2_CMD_RESTORE_DIGITAL       14u

/* Optional flags in CMD_IQ_CAPTURE a3 (sf_arg) */
#define S2_IQ_FLAG_WAIT_ACTIVE       0x80000000u
#define S2_IQ_FLAG_MRC_PAIR          0x40000000u /* G3-only dual-chain MRC hint */

/* Linux usbdevice_fs.h ioctl numbers (aarch64 LP64) */
#define S2_USBDEVFS_BULK             0xc0185502UL
#define S2_USBDEVFS_CLAIMINTERFACE   0x8004550fUL
#define S2_USBDEVFS_RELEASEINTERFACE 0x80045510UL

/* Linux open(2) flags used across ops boundary */
#define S2_USB_O_RDONLY              0
#define S2_USB_O_RDWR                2
#define S2_USB_O_DIRECTORY           040000
#define S2_USB_O_CLOEXEC             02000000

typedef struct {
    uint32_t ep;
    uint32_t len;
    uint32_t timeout;
    uint32_t pad;
    void    *data;
} s2_usbdevfs_bulktransfer_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t cmd;
    uint32_t a0;
    uint32_t a1;
    uint32_t a2;
    uint32_t a3;
} s2_wtfg3_req_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t cmd;
    uint32_t status;
    uint32_t len;
} s2_wtfg3_rsp_t;

typedef struct {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[];
} s2_linux_dirent64_t;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(s2_wtfg3_req_t) == 24u, "s2_wtfg3_req_t must be 24 bytes");
_Static_assert(sizeof(s2_wtfg3_rsp_t) == 16u, "s2_wtfg3_rsp_t must be 16 bytes");
#if defined(__aarch64__)
_Static_assert(sizeof(s2_usbdevfs_bulktransfer_t) == 24u,
               "s2_usbdevfs_bulktransfer_t must be 24 bytes on aarch64 LP64");
#endif
#endif

/* Injectable OS operations (NULL -> default Linux aarch64 direct syscalls) */
typedef struct {
    int     (*open_fd)(const char *path, int flags, void *user);
    int     (*close_fd)(int fd, void *user);
    int64_t (*read_fd)(int fd, void *buf, size_t len, void *user);
    int64_t (*getdents64_fd)(int fd, void *buf, size_t len, void *user);
    int64_t (*ioctl_fd)(int fd, unsigned long req, void *arg, void *user);
    void    *user;
} s2_usb_bulk_ops_t;

/* Default OS operations (direct aarch64 syscalls; stubs on other hosts). Additive
 * accessor for modules that need an ops table (s2_usb_stream / s2_fm_rx). */
const s2_usb_bulk_ops_t *s2_usb_default_ops(void);

/* Scan /sys/bus/usb/devices for matching vid:pid and format "/dev/bus/usb/BBB/DDD".
 * Returns 0 on match, -1 if not found or invalid args. */
int s2_usb_find_devnode_ops(const s2_usb_bulk_ops_t *ops,
                            uint32_t vid, uint32_t pid,
                            char *out_path, size_t out_cap);
int s2_usb_find_devnode(uint32_t vid, uint32_t pid,
                        char *out_path, size_t out_cap);

/* Locate Sparrow2 2ca3:1020, open /dev/bus/usb/BBB/DDD, and claim iface 10.
 * Returns >= 0 fd on success, -1 on failure. */
int s2_usb_open_bulk10_ops(const s2_usb_bulk_ops_t *ops);
int s2_usb_open_bulk10(void);

/* Release iface 10 and close fd (no-op if fd < 0). */
void s2_usb_close_bulk10_ops(const s2_usb_bulk_ops_t *ops, int fd);
void s2_usb_close_bulk10(int fd);

/* Single USBDEVFS_BULK transfer. Returns bytes transferred or negative error. */
int64_t s2_usb_bulk_xfer_ops(const s2_usb_bulk_ops_t *ops,
                             int fd, uint32_t ep, void *buf,
                             uint32_t len, uint32_t timeout_ms);
int64_t s2_usb_bulk_xfer(int fd, uint32_t ep, void *buf,
                         uint32_t len, uint32_t timeout_ms);

/* Read exactly `total` bytes from EP_IN in <= 64 KiB chunks. Returns 0 or -1. */
int s2_usb_bulk_read_exact_ops(const s2_usb_bulk_ops_t *ops,
                               int fd, uint8_t *dst,
                               uint32_t total, uint32_t timeout_ms);
int s2_usb_bulk_read_exact(int fd, uint8_t *dst,
                           uint32_t total, uint32_t timeout_ms);

/* Execute one WTFG3 request/response command over usb0bulk10. Returns 0 or -1. */
int s2_usb_cmd_ops(const s2_usb_bulk_ops_t *ops,
                   int fd, uint32_t cmd,
                   uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                   s2_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
                   uint32_t timeout_ms);
int s2_usb_cmd(int fd, uint32_t cmd,
               uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
               s2_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
               uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_USB_BULK_H */
