/*
 * s2_ring.h — Lock-free single-producer / single-consumer byte ring (header-only).
 *
 * SPDX-License-Identifier: MIT
 *
 * Freestanding (no libc): only <stddef.h>/<stdint.h> and GCC/Clang __atomic
 * builtins, so it builds into the -nostdlib aarch64 daemon and into host tests.
 *
 * Contract:
 *   - Exactly one producer thread calls s2_ring_write*() and one consumer thread
 *     calls s2_ring_peek()/s2_ring_consume(). head is written only by the producer,
 *     tail only by the consumer; both are free-running u64 byte counters.
 *   - Capacity must be a power of two. The buffer is owned by the caller.
 *   - Lossless by design: s2_ring_write_all() never overwrites unread data. If the
 *     whole block does not fit it is rejected *entirely* and counted in `overflows`
 *     / `overflow_bytes` so the consumer can mark a gap (never half a block).
 */

#ifndef WTFG3_S2_RING_H
#define WTFG3_S2_RING_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t  *buf;
    uint64_t  cap;            /* power of two */
    uint64_t  mask;
    uint64_t  head;           /* producer: total bytes written (release) */
    uint64_t  tail;           /* consumer: total bytes consumed (release) */
    /* Producer-side counters (read by consumer with relaxed loads, monotonic) */
    uint64_t  overflows;      /* rejected blocks */
    uint64_t  overflow_bytes; /* rejected bytes */
    uint64_t  high_water;     /* max fill level observed by the producer */
} s2_ring_t;

static inline int s2_ring_init(s2_ring_t *r, uint8_t *buf, uint64_t cap)
{
    if (!r || !buf || cap < 2u || (cap & (cap - 1u)) != 0u) return -1;
    r->buf = buf;
    r->cap = cap;
    r->mask = cap - 1u;
    r->head = 0u;
    r->tail = 0u;
    r->overflows = 0u;
    r->overflow_bytes = 0u;
    r->high_water = 0u;
    return 0;
}

static inline uint64_t s2_ring_used(const s2_ring_t *r)
{
    uint64_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint64_t t = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    return h - t;
}

static inline uint64_t s2_ring_free(const s2_ring_t *r)
{
    return r->cap - s2_ring_used(r);
}

static inline void s2_ring_copy_(uint8_t *dst, const uint8_t *src, uint64_t n)
{
    while (n--) *dst++ = *src++;
}

/* Producer: append all `len` bytes or none. Returns 0 on success, -1 if rejected. */
static inline int s2_ring_write_all(s2_ring_t *r, const void *src, uint64_t len)
{
    uint64_t h = r->head; /* only the producer writes head */
    uint64_t t = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    uint64_t used = h - t;
    if (len > r->cap - used) {
        __atomic_store_n(&r->overflows, r->overflows + 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&r->overflow_bytes, r->overflow_bytes + len, __ATOMIC_RELAXED);
        return -1;
    }
    const uint8_t *s = (const uint8_t *)src;
    uint64_t off = h & r->mask;
    uint64_t first = r->cap - off;
    if (first > len) first = len;
    s2_ring_copy_(r->buf + off, s, first);
    if (len > first) s2_ring_copy_(r->buf, s + first, len - first);
    __atomic_store_n(&r->head, h + len, __ATOMIC_RELEASE);
    if (used + len > r->high_water) {
        __atomic_store_n(&r->high_water, used + len, __ATOMIC_RELAXED);
    }
    return 0;
}

/* Consumer: contiguous readable span starting at the tail (may be shorter than
 * s2_ring_used() when the data wraps). Returns span length, *out set to the data. */
static inline uint64_t s2_ring_peek(const s2_ring_t *r, const uint8_t **out)
{
    uint64_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint64_t t = r->tail; /* only the consumer writes tail */
    uint64_t used = h - t;
    uint64_t off = t & r->mask;
    uint64_t span = r->cap - off;
    if (span > used) span = used;
    if (out) *out = r->buf + off;
    return span;
}

/* Consumer: copy up to `max` bytes out (handles wrap). Returns bytes copied. */
static inline uint64_t s2_ring_read(s2_ring_t *r, void *dst, uint64_t max)
{
    uint64_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint64_t t = r->tail;
    uint64_t used = h - t;
    if (max > used) max = used;
    uint64_t off = t & r->mask;
    uint64_t first = r->cap - off;
    if (first > max) first = max;
    uint8_t *d = (uint8_t *)dst;
    s2_ring_copy_(d, r->buf + off, first);
    if (max > first) s2_ring_copy_(d + first, r->buf, max - first);
    __atomic_store_n(&r->tail, t + max, __ATOMIC_RELEASE);
    return max;
}

/* Consumer: drop `n` bytes (n <= s2_ring_used()). */
static inline void s2_ring_consume(s2_ring_t *r, uint64_t n)
{
    uint64_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint64_t t = r->tail;
    if (n > h - t) n = h - t;
    __atomic_store_n(&r->tail, t + n, __ATOMIC_RELEASE);
}

#endif /* WTFG3_S2_RING_H */
