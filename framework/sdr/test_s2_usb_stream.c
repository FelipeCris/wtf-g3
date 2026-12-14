/*
 * test_s2_usb_stream.c — Host tests for s2_ring.h (SPSC ring) and s2_usb_stream.c
 * (async URB reader) against a fake usbfs.
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror -pthread s2_usb_stream.c test_s2_usb_stream.c
 */

#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "s2_usb_stream.h"

static int g_checks, g_fail;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* ------------------------------------------------------------------ fake usbfs */
#define FQ 128
typedef struct {
    s2_usbdevfs_urb_t *q[FQ];
    unsigned qh, qt;             /* FIFO of submitted URBs */
    int discarded[FQ];           /* per-slot flag aligned with q[] */
    uint8_t next_byte;           /* stream pattern generator */
    uint64_t gen_bytes;          /* bytes "sent" by the device */
    int64_t completions_left;    /* <0 = unlimited */
    uint32_t short_every;        /* every Nth completion is short (0 = never) */
    uint32_t short_len;
    int32_t  inject_status;      /* status for the next completion (0 = none) */
    int      gone;               /* device unplugged -> ENODEV */
    uint32_t ncompl;
    uint32_t submits, discards;
} fake_usb_t;

static int64_t fake_ioctl(int fd, unsigned long req, void *arg, void *user)
{
    (void)fd;
    fake_usb_t *f = (fake_usb_t *)user;
    if (f->gone) return S2_USTREAM_ENODEV;
    if (req == S2_USBDEVFS_SUBMITURB) {
        s2_usbdevfs_urb_t *u = (s2_usbdevfs_urb_t *)arg;
        if (u->type != S2_USBDEVFS_URB_TYPE_BULK || u->buffer_length <= 0) return -22;
        if (f->qt - f->qh >= FQ) return -12;
        f->discarded[f->qt % FQ] = 0;
        f->q[f->qt++ % FQ] = u;
        f->submits++;
        return 0;
    }
    if (req == S2_USBDEVFS_DISCARDURB) {
        for (unsigned i = f->qh; i != f->qt; i++) {
            if (f->q[i % FQ] == arg) { f->discarded[i % FQ] = 1; f->discards++; return 0; }
        }
        return -22;
    }
    if (req == S2_USBDEVFS_REAPURB || req == S2_USBDEVFS_REAPURBNDELAY) {
        if (f->qh == f->qt) return S2_USTREAM_EAGAIN;
        unsigned slot = f->qh % FQ;
        s2_usbdevfs_urb_t *u = f->q[slot];
        if (f->discarded[slot]) {
            f->qh++;
            u->status = S2_USTREAM_ENOENT;
            u->actual_length = 0;
            *(void **)arg = u;
            return 0;
        }
        if (f->completions_left == 0) return S2_USTREAM_EAGAIN;
        if (f->completions_left > 0) f->completions_left--;
        f->qh++;
        f->ncompl++;
        uint32_t len = (uint32_t)u->buffer_length;
        if (f->short_every && (f->ncompl % f->short_every) == 0u) len = f->short_len;
        if (f->inject_status) {
            u->status = f->inject_status;
            u->actual_length = 0;
            f->inject_status = 0;
        } else {
            uint8_t *b = (uint8_t *)u->buffer;
            for (uint32_t k = 0; k < len; k++) b[k] = f->next_byte++;
            f->gen_bytes += len;
            u->status = 0;
            u->actual_length = (int32_t)len;
        }
        *(void **)arg = u;
        return 0;
    }
    return -25;
}

static s2_usb_bulk_ops_t make_ops(fake_usb_t *f)
{
    s2_usb_bulk_ops_t o;
    memset(&o, 0, sizeof(o));
    o.ioctl_fd = fake_ioctl;
    o.user = f;
    return o;
}

/* drain ring and check the byte pattern continues from *expect */
static int ring_drain_check(s2_ring_t *r, uint8_t *expect, uint64_t *count)
{
    uint8_t tmp[4096];
    int bad = 0;
    for (;;) {
        uint64_t n = s2_ring_read(r, tmp, sizeof(tmp));
        if (n == 0) break;
        for (uint64_t k = 0; k < n; k++) {
            if (tmp[k] != *expect) bad++;
            (*expect)++;
        }
        *count += n;
    }
    return bad;
}

/* ------------------------------------------------------------------ ring tests */
static void test_ring_basic(void)
{
    static uint8_t buf[64];
    s2_ring_t r;
    CHECK(s2_ring_init(&r, buf, 48) == -1, "non power of two rejected");
    CHECK(s2_ring_init(&r, buf, 64) == 0, "init 64");
    uint8_t src[100], dst[100];
    for (int i = 0; i < 100; i++) src[i] = (uint8_t)i;
    CHECK(s2_ring_write_all(&r, src, 40) == 0, "write 40");
    CHECK(s2_ring_used(&r) == 40 && s2_ring_free(&r) == 24, "used/free");
    CHECK(s2_ring_write_all(&r, src, 30) == -1, "30 > free 24 rejected whole");
    CHECK(r.overflows == 1 && r.overflow_bytes == 30 && s2_ring_used(&r) == 40, "no partial write");
    CHECK(s2_ring_read(&r, dst, 30) == 30 && memcmp(dst, src, 30) == 0, "read 30");
    CHECK(s2_ring_write_all(&r, src + 40, 50) == 0, "write across the wrap");
    const uint8_t *pk = NULL;
    uint64_t span = s2_ring_peek(&r, &pk);
    CHECK(span == 34 && pk[0] == 30, "peek contiguous span up to the end (34), got %llu", (unsigned long long)span);
    CHECK(s2_ring_read(&r, dst, 100) == 60, "read rest 60");
    CHECK(memcmp(dst, src + 30, 60) == 0, "wrapped data intact");
    CHECK(s2_ring_used(&r) == 0 && r.high_water == 60, "empty, high_water=60 (%llu)", (unsigned long long)r.high_water);
    CHECK(s2_ring_write_all(&r, src, 64) == 0 && s2_ring_free(&r) == 0, "exactly full");
    s2_ring_consume(&r, 1000);
    CHECK(s2_ring_used(&r) == 0, "consume clamps");
}

typedef struct { s2_ring_t *r; uint64_t total; uint64_t rejected; } prod_arg_t;

static void *producer_thr(void *p)
{
    prod_arg_t *a = (prod_arg_t *)p;
    uint8_t blk[70000];
    uint8_t v = 0;
    uint64_t sent = 0;
    uint32_t rng = 12345u;
    while (sent < a->total) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        uint32_t n = 1u + (rng % 65536u);
        if (sent + n > a->total) n = (uint32_t)(a->total - sent);
        uint8_t v0 = v;
        for (uint32_t k = 0; k < n; k++) blk[k] = v0++;
        while (s2_ring_write_all(a->r, blk, n) != 0) { a->rejected++; }
        v = v0;
        sent += n;
    }
    return NULL;
}

static void test_ring_threads(void)
{
    const uint64_t cap = 1u << 20;
    uint8_t *buf = (uint8_t *)malloc(cap);
    s2_ring_t r;
    s2_ring_init(&r, buf, cap);
    prod_arg_t a = { &r, 512ull << 20, 0 };
    pthread_t th;
    double t0 = now_s();
    pthread_create(&th, NULL, producer_thr, &a);
    uint8_t expect = 0;
    uint64_t got = 0;
    int bad = 0;
    while (got < a.total) {
        const uint8_t *p;
        uint64_t n = s2_ring_peek(&r, &p);
        if (n == 0) continue;
        for (uint64_t k = 0; k < n; k++) { if (p[k] != expect) bad++; expect++; }
        s2_ring_consume(&r, n);
        got += n;
    }
    pthread_join(th, NULL);
    double dt = now_s() - t0;
    CHECK(bad == 0 && got == a.total, "2-thread SPSC: 512 MiB in order (bad=%d)", bad);
    printf("  ring 2-thread SPSC: 512 MiB in %.3f s = %.0f MB/s, %llu full-ring retries, high_water=%llu B\n",
           dt, (double)a.total / dt / 1e6, (unsigned long long)a.rejected, (unsigned long long)r.high_water);
    free(buf);
}

/* ------------------------------------------------------------------ reader tests */
#define NURB 32
#define UB   65536

static uint8_t g_bufs[NURB * UB];

static void test_reader_flow(void)
{
    fake_usb_t f;
    memset(&f, 0, sizeof(f));
    f.completions_left = -1;
    f.short_every = 5;
    f.short_len = 8224;
    s2_usb_bulk_ops_t ops = make_ops(&f);
    static uint8_t rbuf[8u << 20];
    s2_ring_t ring;
    s2_ring_init(&ring, rbuf, sizeof(rbuf));
    s2_ustream_t st;
    CHECK(s2_ustream_init(&st, &ops, -1, 0x8b, g_bufs, NURB, UB, &ring) == -1, "fd<0 rejected");
    CHECK(s2_ustream_init(&st, &ops, 3, 0x8b, g_bufs, 65, UB, &ring) == -1, "too many urbs rejected");
    CHECK(s2_ustream_init(&st, &ops, 3, 0x8b, g_bufs, NURB, UB, &ring) == 0, "init");
    CHECK(s2_ustream_start(&st) == NURB && st.in_flight == NURB && f.submits == NURB, "32 URBs in flight");
    uint8_t expect = 0;
    uint64_t seen = 0;
    int bad = 0;
    for (int it = 0; it < 200; it++) {
        int n = s2_ustream_pump(&st, 0, 8);
        CHECK(n == 8, "pump handles 8 per call (%d)", n);
        bad += ring_drain_check(&ring, &expect, &seen);
    }
    CHECK(st.in_flight == NURB, "queue kept full by resubmission (%u)", st.in_flight);
    CHECK(st.urbs_done == 1600 && st.short_urbs == 320, "1600 done, 320 short (%llu/%llu)",
          (unsigned long long)st.urbs_done, (unsigned long long)st.short_urbs);
    CHECK(bad == 0 && seen == f.gen_bytes && st.bytes == f.gen_bytes, "lossless, in order (bad=%d)", bad);
    CHECK(s2_ustream_stop_drain(&st, 1000) == 0 && st.in_flight == 0, "stop drains every URB");
    CHECK(f.discards == NURB, "32 discards");
    int n = s2_ustream_pump(&st, 0, 8);
    CHECK(n == 0 && f.qh == f.qt, "nothing resubmitted after stop");
}

static void test_reader_overflow_and_errors(void)
{
    fake_usb_t f;
    memset(&f, 0, sizeof(f));
    f.completions_left = -1;
    s2_usb_bulk_ops_t ops = make_ops(&f);
    static uint8_t rbuf[256u << 10]; /* only 4 URBs fit */
    s2_ring_t ring;
    s2_ring_init(&ring, rbuf, sizeof(rbuf));
    s2_ustream_t st;
    s2_ustream_init(&st, &ops, 3, 0x8b, g_bufs, 8, UB, &ring);
    s2_ustream_start(&st);
    int n = s2_ustream_pump(&st, 0, 6);
    CHECK(n == 6, "6 handled");
    CHECK(st.bytes == 4u * UB && st.dropped_bytes == 2u * UB && ring.overflows == 2,
          "ring full: 4 URBs kept, 2 dropped whole (bytes=%llu dropped=%llu)",
          (unsigned long long)st.bytes, (unsigned long long)st.dropped_bytes);
    CHECK(s2_ring_used(&ring) == 4u * UB, "no partial URB in ring");
    s2_ring_consume(&ring, s2_ring_used(&ring));

    f.inject_status = -32; /* EPIPE stall on one completion */
    n = s2_ustream_pump(&st, 0, 2);
    CHECK(n == 2 && st.errors == 1 && st.in_flight == 8, "error counted, URB resubmitted");
    CHECK(!st.fatal, "single error not fatal");

    f.completions_left = 0; /* device idle */
    n = s2_ustream_pump(&st, 0, 4);
    CHECK(n == 0, "idle device -> EAGAIN, 0 handled");

    f.gone = 1;
    f.completions_left = -1;
    n = s2_ustream_pump(&st, 1, 4);
    CHECK(n == -1 && st.fatal, "ENODEV is fatal");
    CHECK(s2_ustream_stop_drain(&st, 100) == 0, "drain on dead device returns");
}

/* Host cost of the reader path (fake kernel copy + ring copy + consumer drain). */
static void test_reader_throughput(void)
{
    fake_usb_t f;
    memset(&f, 0, sizeof(f));
    f.completions_left = -1;
    s2_usb_bulk_ops_t ops = make_ops(&f);
    static uint8_t rbuf[8u << 20];
    s2_ring_t ring;
    s2_ring_init(&ring, rbuf, sizeof(rbuf));
    s2_ustream_t st;
    s2_ustream_init(&st, &ops, 3, 0x8b, g_bufs, NURB, UB, &ring);
    s2_ustream_start(&st);
    const uint64_t target = 1ull << 30;
    double t0 = now_s();
    while (st.bytes < target) {
        s2_ustream_pump(&st, 0, NURB);
        s2_ring_consume(&ring, s2_ring_used(&ring));
    }
    double dt = now_s() - t0;
    s2_ustream_stop_drain(&st, 1000);
    double mbs = (double)st.bytes / dt / 1e6;
    printf("  reader host path: %.0f MB/s (1 GiB, 32x64 KiB URBs, includes fake-kernel fill) = %.1fx FM-S8 rate 15.42 MB/s\n",
           mbs, mbs / 15.42);
    CHECK(mbs > 15.42 * 4.0, "host reader path >= 4x FM-S8 rate");
}

int main(void)
{
    printf("test_s2_usb_stream:\n");
    test_ring_basic();
    test_ring_threads();
    test_reader_flow();
    test_reader_overflow_and_errors();
    test_reader_throughput();
    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
