/*
 * s2_usb_stream.h — Continuous usbfs bulk-IN reader with a deep queue of
 *                   asynchronous URBs feeding a lossless SPSC byte ring.
 *
 * SPDX-License-Identifier: MIT
 *
 * Phase 2 of the G3 analog receiver (docs/temas/ANALOG_FASE2_FM_STREAMING.md).
 * Design principle (deep async URB queue + dedicated reader) observed in the
 * third-party framework running on this same unit (internal knowledge source,
 * docs/temas/THIRDPARTY_ANALOG_OBSERVE.md); this is an independent implementation.
 *
 * Freestanding: builds into the -nostdlib aarch64 daemon. All kernel access goes
 * through s2_usb_bulk_ops_t.ioctl_fd, so host tests inject a fake usbfs.
 *
 * Threading: the reader side (start/pump) belongs to ONE thread. Another thread
 * may call s2_ustream_request_stop() (sets a flag + DISCARDURB, both safe to call
 * concurrently with a blocking REAPURB in the reader thread).
 */

#ifndef WTFG3_S2_USB_STREAM_H
#define WTFG3_S2_USB_STREAM_H

#include <stddef.h>
#include <stdint.h>
#include "s2_usb_bulk.h"
#include "s2_ring.h"

#ifdef __cplusplus
extern "C" {
#endif

/* struct usbdevfs_urb (include/uapi/linux/usbdevice_fs.h), LP64 layout */
typedef struct {
    uint8_t   type;
    uint8_t   endpoint;
    int32_t   status;
    uint32_t  flags;
    void     *buffer;
    int32_t   buffer_length;
    int32_t   actual_length;
    int32_t   start_frame;
    int32_t   number_of_packets; /* union with stream_id */
    int32_t   error_count;
    uint32_t  signr;
    void     *usercontext;
} s2_usbdevfs_urb_t;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && defined(__LP64__)
_Static_assert(sizeof(s2_usbdevfs_urb_t) == 56u, "usbdevfs_urb must be 56 bytes on LP64");
_Static_assert(offsetof(s2_usbdevfs_urb_t, buffer) == 16u, "usbdevfs_urb.buffer offset");
_Static_assert(offsetof(s2_usbdevfs_urb_t, usercontext) == 48u, "usbdevfs_urb.usercontext offset");
#endif

/* ioctl numbers: _IOR('U',10,struct usbdevfs_urb) etc. (LP64: urb=56 B, ptr=8 B) */
#define S2_USBDEVFS_SUBMITURB       0x8038550aUL
#define S2_USBDEVFS_DISCARDURB      0x0000550bUL
#define S2_USBDEVFS_REAPURB         0x4008550cUL
#define S2_USBDEVFS_REAPURBNDELAY   0x4008550dUL
#define S2_USBDEVFS_URB_TYPE_BULK   3u

#define S2_USTREAM_MAX_URBS         64u
#define S2_USTREAM_EAGAIN           (-11)
#define S2_USTREAM_ENODEV           (-19)
#define S2_USTREAM_ESHUTDOWN        (-108)
#define S2_USTREAM_ENOENT           (-2)
#define S2_USTREAM_ECONNRESET       (-104)
#define S2_USTREAM_EREMOTEIO        (-121)
#define S2_USTREAM_MAX_CONSEC_ERR   64u

typedef struct {
    /* configuration */
    const s2_usb_bulk_ops_t *ops;
    int        fd;
    uint8_t    ep;
    uint32_t   nurbs;
    uint32_t   urb_bytes;
    uint8_t   *bufs;                 /* nurbs * urb_bytes, caller owned */
    s2_ring_t *ring;
    s2_usbdevfs_urb_t urbs[S2_USTREAM_MAX_URBS];

    /* reader-thread state */
    uint32_t   in_flight;            /* URBs currently submitted */
    uint32_t   consec_errors;
    int        fatal;                /* device gone / too many errors */
    int        stop_req;             /* set by any thread, read by reader */

    /* counters (written by the reader, read relaxed by others) */
    uint64_t   bytes;                /* payload bytes pushed into the ring */
    uint64_t   urbs_done;            /* completed URBs reaped */
    uint64_t   short_urbs;           /* completions with actual < urb_bytes */
    uint64_t   zero_len;             /* completions with 0 bytes */
    uint64_t   errors;               /* completions with an error status */
    uint64_t   submit_fail;          /* SUBMITURB failures */
    uint64_t   dropped_bytes;        /* bytes lost because the ring was full */
    int32_t    last_status;
} s2_ustream_t;

/* Configure (no I/O). bufs must hold nurbs*urb_bytes. Returns 0 or -1. */
int s2_ustream_init(s2_ustream_t *st, const s2_usb_bulk_ops_t *ops, int fd, uint8_t ep,
                    uint8_t *bufs, uint32_t nurbs, uint32_t urb_bytes, s2_ring_t *ring);

/* Submit every URB. Returns number submitted (== nurbs on success) or -1. */
int s2_ustream_start(s2_ustream_t *st);

/* Reap up to max_reaps completions (block=1: first reap waits). Each completion is
 * pushed into the ring (whole URB or dropped) and resubmitted unless stop was
 * requested. Returns completions handled (>= 0) or -1 when fatal. */
int s2_ustream_pump(s2_ustream_t *st, int block, uint32_t max_reaps);

/* Request stop from any thread: flag + DISCARDURB for every URB. */
void s2_ustream_request_stop(s2_ustream_t *st);

/* Single-thread helper: request stop and reap until nothing is in flight
 * (bounded by max_reaps). Returns 0 when drained, -1 otherwise. */
int s2_ustream_stop_drain(s2_ustream_t *st, uint32_t max_reaps);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_USB_STREAM_H */
