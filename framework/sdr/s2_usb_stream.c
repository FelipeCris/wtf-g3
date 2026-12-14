/*
 * s2_usb_stream.c — Continuous usbfs bulk-IN reader (see s2_usb_stream.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "s2_usb_stream.h"

static int64_t ustream_ioctl(const s2_ustream_t *st, unsigned long req, void *arg)
{
    if (!st->ops || !st->ops->ioctl_fd) return -1;
    return st->ops->ioctl_fd(st->fd, req, arg, st->ops->user);
}

static int ustream_submit(s2_ustream_t *st, uint32_t i)
{
    s2_usbdevfs_urb_t *u = &st->urbs[i];
    u->type = (uint8_t)S2_USBDEVFS_URB_TYPE_BULK;
    u->endpoint = st->ep;
    u->status = 0;
    u->flags = 0u;
    u->buffer = st->bufs + (size_t)i * st->urb_bytes;
    u->buffer_length = (int32_t)st->urb_bytes;
    u->actual_length = 0;
    u->start_frame = 0;
    u->number_of_packets = 0;
    u->error_count = 0;
    u->signr = 0u;
    u->usercontext = (void *)(uintptr_t)(i + 1u);
    int64_t rc = ustream_ioctl(st, S2_USBDEVFS_SUBMITURB, u);
    if (rc < 0) {
        st->submit_fail++;
        st->last_status = (int32_t)rc;
        if (rc == S2_USTREAM_ENODEV || rc == S2_USTREAM_ESHUTDOWN) st->fatal = 1;
        return -1;
    }
    st->in_flight++;
    return 0;
}

int s2_ustream_init(s2_ustream_t *st, const s2_usb_bulk_ops_t *ops, int fd, uint8_t ep,
                    uint8_t *bufs, uint32_t nurbs, uint32_t urb_bytes, s2_ring_t *ring)
{
    if (!st || !ops || !bufs || !ring || fd < 0) return -1;
    if (nurbs == 0u || nurbs > S2_USTREAM_MAX_URBS) return -1;
    if (urb_bytes == 0u || urb_bytes > (1u << 20)) return -1;
    uint8_t *p = (uint8_t *)st;
    for (size_t k = 0; k < sizeof(*st); k++) p[k] = 0u;
    st->ops = ops;
    st->fd = fd;
    st->ep = ep;
    st->bufs = bufs;
    st->nurbs = nurbs;
    st->urb_bytes = urb_bytes;
    st->ring = ring;
    return 0;
}

int s2_ustream_start(s2_ustream_t *st)
{
    if (!st || st->in_flight != 0u) return -1;
    st->stop_req = 0;
    st->fatal = 0;
    st->consec_errors = 0u;
    int n = 0;
    for (uint32_t i = 0; i < st->nurbs; i++) {
        if (ustream_submit(st, i) == 0) n++;
        else if (st->fatal) break;
    }
    return (n == (int)st->nurbs) ? n : (n > 0 ? n : -1);
}

static void ustream_complete(s2_ustream_t *st, s2_usbdevfs_urb_t *u)
{
    int32_t status = u->status;
    int32_t got = u->actual_length;
    if (got < 0) got = 0;
    if ((uint32_t)got > st->urb_bytes) got = (int32_t)st->urb_bytes;
    st->urbs_done++;
    st->last_status = status;

    int data_ok = (status == 0 || status == S2_USTREAM_EREMOTEIO ||
                   status == S2_USTREAM_ENOENT || status == S2_USTREAM_ECONNRESET);
    if (!data_ok) {
        st->errors++;
        st->consec_errors++;
        if (status == S2_USTREAM_ENODEV || status == S2_USTREAM_ESHUTDOWN ||
            st->consec_errors >= S2_USTREAM_MAX_CONSEC_ERR) {
            st->fatal = 1;
        }
        return;
    }
    if (status == 0) st->consec_errors = 0u;
    if (got == 0) { st->zero_len++; return; }
    if ((uint32_t)got < st->urb_bytes) st->short_urbs++;
    if (s2_ring_write_all(st->ring, u->buffer, (uint64_t)got) == 0) {
        __atomic_store_n(&st->bytes, st->bytes + (uint64_t)got, __ATOMIC_RELAXED);
    } else {
        st->dropped_bytes += (uint64_t)got;
    }
}

int s2_ustream_pump(s2_ustream_t *st, int block, uint32_t max_reaps)
{
    if (!st) return -1;
    int handled = 0;
    for (uint32_t k = 0; k < max_reaps && st->in_flight > 0u; k++) {
        void *urbp = NULL;
        unsigned long req = (block && k == 0u) ? S2_USBDEVFS_REAPURB : S2_USBDEVFS_REAPURBNDELAY;
        int64_t rc = ustream_ioctl(st, req, &urbp);
        if (rc < 0) {
            if (rc == S2_USTREAM_EAGAIN) break;
            st->last_status = (int32_t)rc;
            if (rc == S2_USTREAM_ENODEV || rc == S2_USTREAM_ESHUTDOWN) { st->fatal = 1; return -1; }
            st->errors++;
            if (++st->consec_errors >= S2_USTREAM_MAX_CONSEC_ERR) { st->fatal = 1; return -1; }
            break;
        }
        s2_usbdevfs_urb_t *u = (s2_usbdevfs_urb_t *)urbp;
        uintptr_t idx = u ? (uintptr_t)u->usercontext : 0u;
        if (!u || idx == 0u || idx > st->nurbs || u != &st->urbs[idx - 1u]) {
            st->errors++;
            continue;
        }
        st->in_flight--;
        ustream_complete(st, u);
        handled++;
        if (!__atomic_load_n(&st->stop_req, __ATOMIC_ACQUIRE) && !st->fatal) {
            (void)ustream_submit(st, (uint32_t)(idx - 1u));
        }
    }
    return st->fatal ? -1 : handled;
}

void s2_ustream_request_stop(s2_ustream_t *st)
{
    if (!st) return;
    __atomic_store_n(&st->stop_req, 1, __ATOMIC_RELEASE);
    for (uint32_t i = 0; i < st->nurbs; i++) {
        (void)ustream_ioctl(st, S2_USBDEVFS_DISCARDURB, &st->urbs[i]);
    }
}

int s2_ustream_stop_drain(s2_ustream_t *st, uint32_t max_reaps)
{
    if (!st) return -1;
    s2_ustream_request_stop(st);
    uint32_t loops = 0u;
    while (st->in_flight > 0u && loops++ < max_reaps) {
        if (s2_ustream_pump(st, 1, 1u) < 0 && st->in_flight > 0u && st->fatal) {
            /* device gone: the kernel reaps nothing more; forget in-flight URBs */
            st->in_flight = 0u;
            break;
        }
    }
    return st->in_flight == 0u ? 0 : -1;
}
