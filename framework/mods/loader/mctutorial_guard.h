/*
 * McTutorial fresh-singleton guard — original MIT code for visualRea (G3 only).
 *
 * Problem (stock DJI defect, libapp_util.so build 38460):
 *   McTutorial::Manager::getInstance() allocates the singleton with
 *   operator new(232) and its inlined constructor only zeroes part of the
 *   object.  Member +0x38 (mStateMachine) is left with whatever the heap block
 *   held before.  The 1 s OSAL timer "McTutorialStateMachineTimer" calls
 *   Manager::runStateMachine(), which dereferences a non-null +0x38 without a
 *   lock: a stale heap value (observed 0x74) kills dji_glasses.
 *
 * Mitigation (no code/GOT patching):
 *   The stock constructor writes only zeros, so an all-zero 232-byte block is a
 *   correctly constructed Manager whose mStateMachine is nullptr (a state
 *   runStateMachine() already handles).  Before init_core() runs, under the
 *   stock mLock, if mInstance is still NULL we store a zero-filled block there.
 *   getInstance()/init() then use it unchanged.  If the manager already exists
 *   its live state is left untouched.
 *
 * Fail-safe gate (any mismatch => do nothing):
 *   libapp_util.so mapped (offset-0 mapping in /proc/self/maps), valid ELF64
 *   AArch64 header, GNU Build ID in the in-memory PT_NOTE equal to a known
 *   profile, FNV-1a fingerprints of the constructor / getInstance / the
 *   runStateMachine prologue, GOT slots relocated to mInstance/mLock, readable
 *   code and read-write .bss mappings.
 *
 * Header-only and I/O-abstracted so loader.c (aarch64 bionic) and the host
 * test share the exact same logic.  No stdio, no heap except ops->alloc_zero.
 */
#ifndef WTFG3_MCTUTORIAL_GUARD_H
#define WTFG3_MCTUTORIAL_GUARD_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>

#define WTFG3_MCT_LIB_NAME        "libapp_util.so"
#define WTFG3_MCT_OPT_OUT_FLAG    "mctutorial-guard-off"
#define WTFG3_MCT_MAX_CODE        3
#define WTFG3_MCT_LINE_MAX        512
#define WTFG3_MCT_PAGE            4096ULL

enum wtfg3_mct_status {
    WTFG3_MCT_NOT_RUN = 0,
    WTFG3_MCT_ARMED,            /* fresh zeroed singleton installed            */
    WTFG3_MCT_EXISTS,           /* manager already allocated: left untouched   */
    WTFG3_MCT_OPTED_OUT,        /* <state>/mctutorial-guard-off present        */
    WTFG3_MCT_MAPS_UNAVAILABLE, /* /proc/self/maps could not be read           */
    WTFG3_MCT_NO_LIB,           /* libapp_util.so offset-0 mapping not found   */
    WTFG3_MCT_BAD_ELF,          /* header/program headers not as expected      */
    WTFG3_MCT_NO_BUILD_ID,      /* no GNU build-id note in memory              */
    WTFG3_MCT_UNKNOWN_BUILD,    /* build-id matches no known profile           */
    WTFG3_MCT_MAPPING_PERMS,    /* code not readable or .bss not read-write    */
    WTFG3_MCT_CODE_MISMATCH,    /* fingerprint of stock code differs           */
    WTFG3_MCT_GOT_MISMATCH,     /* GOT slots do not point at mInstance/mLock   */
    WTFG3_MCT_LOCK_FAILED,      /* stock mLock could not be taken              */
    WTFG3_MCT_ALLOC_FAILED      /* zeroed allocation failed                    */
};

struct wtfg3_mct_code {
    uint64_t vaddr;
    uint32_t len;
    uint64_t fnv1a64;
};

struct wtfg3_mct_profile {
    const char *name;
    uint8_t build_id[20];
    uint32_t build_id_len;
    struct wtfg3_mct_code code[WTFG3_MCT_MAX_CODE];
    uint64_t instance_vaddr;      /* McTutorial::Manager::mInstance (.bss)   */
    uint64_t lock_vaddr;          /* McTutorial::Manager::mLock (.bss)       */
    uint64_t got_instance_vaddr;  /* GLOB_DAT slot for mInstance             */
    uint64_t got_lock_vaddr;      /* GLOB_DAT slot for mLock                 */
    uint32_t object_size;         /* operator new size in getInstance        */
    uint32_t state_machine_off;   /* mStateMachine member (documentation)    */
};

/* G3 e3t_zv902 fw 01.00.1600 build 38460, libapp_util.so
 * Build ID 5b81dfd351ae6198136843356b7ce36b.  Offsets from the local static
 * analysis in docs/temas/MCTUTORIAL_MITIGATION.md.  fw 01.00.1400 (32055) has
 * no verified profile: the guard stays inactive there. */
static const struct wtfg3_mct_profile wtfg3_mct_profiles[] = {
    {
        "e3t_zv902 38460",
        {0x5b, 0x81, 0xdf, 0xd3, 0x51, 0xae, 0x61, 0x98,
         0x13, 0x68, 0x43, 0x35, 0x6b, 0x7c, 0xe3, 0x6b},
        16,
        {
            {0x1b8310, 0x4c, 0x3c37ade01dcdcda2ULL}, /* Manager::Manager()             */
            {0x1b8534, 0xa4, 0xb61ab7b1f63cca64ULL}, /* Manager::getInstance()         */
            {0x1b9d64, 0x34, 0x0d41407b3cca5fc5ULL}, /* runStateMachine() up to +0x34  */
        },
        0x385f98, 0x385f70, 0x376e98, 0x376ea0,
        232, 0x38,
    },
};
#define WTFG3_MCT_PROFILE_COUNT (sizeof wtfg3_mct_profiles / sizeof wtfg3_mct_profiles[0])

struct wtfg3_mct_ops {
    void *ctx;
    /* Stream /proc/self/maps: open returns 0 on success. */
    int (*maps_open)(void *ctx);
    ssize_t (*maps_read)(void *ctx, char *buf, size_t cap);
    void (*maps_close)(void *ctx);
    int (*lock)(void *ctx, void *mutex);
    int (*unlock)(void *ctx, void *mutex);
    void *(*alloc_zero)(void *ctx, size_t size);
};

struct wtfg3_mct_result {
    enum wtfg3_mct_status status;
    const struct wtfg3_mct_profile *profile;
    uintptr_t bias;
    void *instance;               /* value of mInstance after the guard    */
};

/* ── pure helpers ─────────────────────────────────────────────────────── */

static inline uint64_t wtfg3_mct_fnv1a64(const uint8_t *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

static inline const char *wtfg3_mct_status_name(enum wtfg3_mct_status s)
{
    switch (s) {
    case WTFG3_MCT_NOT_RUN:          return "not-run";
    case WTFG3_MCT_ARMED:            return "fresh-allocation armed";
    case WTFG3_MCT_EXISTS:           return "manager already exists; live state untouched";
    case WTFG3_MCT_OPTED_OUT:        return "opted out by flag";
    case WTFG3_MCT_MAPS_UNAVAILABLE: return "skipped: maps unavailable";
    case WTFG3_MCT_NO_LIB:           return "skipped: libapp_util.so not mapped";
    case WTFG3_MCT_BAD_ELF:          return "skipped: unexpected ELF layout";
    case WTFG3_MCT_NO_BUILD_ID:      return "skipped: no build-id";
    case WTFG3_MCT_UNKNOWN_BUILD:    return "skipped: unknown libapp_util build";
    case WTFG3_MCT_MAPPING_PERMS:    return "skipped: mapping permissions";
    case WTFG3_MCT_CODE_MISMATCH:    return "skipped: stock code fingerprint mismatch";
    case WTFG3_MCT_GOT_MISMATCH:     return "skipped: GOT slots mismatch";
    case WTFG3_MCT_LOCK_FAILED:      return "skipped: lock failed";
    case WTFG3_MCT_ALLOC_FAILED:     return "skipped: allocation failed";
    }
    return "unknown";
}

static inline int wtfg3_mct_hex(const char **pp, const char *end, uint64_t *out)
{
    const char *p = *pp;
    uint64_t v = 0;
    int digits = 0;
    while (p < end) {
        char c = *p;
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        if (digits >= 16) return 0;
        v = (v << 4) | (uint64_t)d;
        digits++;
        p++;
    }
    if (!digits) return 0;
    *pp = p;
    *out = v;
    return 1;
}

struct wtfg3_mct_map {
    uint64_t start, end, offset;
    char perms[5];
    const char *path;      /* points into the line; may be empty */
    size_t path_len;
};

/* Parse one /proc/<pid>/maps line (no trailing newline). */
static inline int wtfg3_mct_parse_line(const char *s, size_t n, struct wtfg3_mct_map *m)
{
    const char *p = s, *end = s + n;
    uint64_t dev;
    if (!wtfg3_mct_hex(&p, end, &m->start) || p >= end || *p++ != '-') return 0;
    if (!wtfg3_mct_hex(&p, end, &m->end) || m->end <= m->start) return 0;
    if (p >= end || *p++ != ' ') return 0;
    if (end - p < 5 || p[4] != ' ') return 0;
    memcpy(m->perms, p, 4);
    m->perms[4] = '\0';
    p += 5;
    if (!wtfg3_mct_hex(&p, end, &m->offset) || p >= end || *p++ != ' ') return 0;
    /* dev major:minor */
    if (!wtfg3_mct_hex(&p, end, &dev) || p >= end || *p++ != ':') return 0;
    if (!wtfg3_mct_hex(&p, end, &dev) || p >= end || *p++ != ' ') return 0;
    /* inode (decimal digits are valid hex digits) */
    if (!wtfg3_mct_hex(&p, end, &dev)) return 0;
    while (p < end && *p == ' ') p++;
    m->path = p;
    m->path_len = (size_t)(end - p);
    return 1;
}

static inline int wtfg3_mct_path_is_lib(const char *path, size_t n, const char *lib)
{
    size_t l = strlen(lib);
    if (n < l + 1) return 0;
    return path[n - l - 1] == '/' && memcmp(path + n - l, lib, l) == 0;
}

struct wtfg3_mct_query {
    uint64_t start, end;    /* [start,end) absolute addresses              */
    int need_write;
    int ok;                 /* out: fully inside one mapping with perms    */
};

struct wtfg3_mct_scan {
    const char *lib;               /* in: basename to locate (or NULL)    */
    uint64_t lib_start, lib_end;   /* out: offset-0 mapping of lib         */
    int lib_found;
    struct wtfg3_mct_query *q;      /* in/out: optional permission queries */
    size_t nq;
};

static inline void wtfg3_mct_scan_line(struct wtfg3_mct_scan *sc, const char *s, size_t n)
{
    struct wtfg3_mct_map m;
    if (!wtfg3_mct_parse_line(s, n, &m)) return;
    if (sc->lib && !sc->lib_found && m.offset == 0 && m.perms[0] == 'r' &&
        wtfg3_mct_path_is_lib(m.path, m.path_len, sc->lib)) {
        sc->lib_start = m.start;
        sc->lib_end = m.end;
        sc->lib_found = 1;
    }
    for (size_t i = 0; i < sc->nq; i++) {
        struct wtfg3_mct_query *q = &sc->q[i];
        if (q->start >= m.start && q->end <= m.end && m.perms[0] == 'r' &&
            (!q->need_write || m.perms[1] == 'w'))
            q->ok = 1;
    }
}

/* Stream maps through a fixed line buffer.  Over-long lines are skipped. */
static inline int wtfg3_mct_scan_maps(const struct wtfg3_mct_ops *ops, struct wtfg3_mct_scan *sc)
{
    char chunk[1024];
    char line[WTFG3_MCT_LINE_MAX];
    size_t len = 0;
    int overflow = 0;
    if (!ops->maps_open || !ops->maps_read || ops->maps_open(ops->ctx) != 0) return 0;
    for (;;) {
        ssize_t r = ops->maps_read(ops->ctx, chunk, sizeof chunk);
        if (r < 0) {
            if (ops->maps_close) ops->maps_close(ops->ctx);
            return 0;
        }
        if (r == 0) break;
        for (ssize_t i = 0; i < r; i++) {
            char c = chunk[i];
            if (c == '\n') {
                if (!overflow) wtfg3_mct_scan_line(sc, line, len);
                len = 0;
                overflow = 0;
            } else if (len < sizeof line) {
                line[len++] = c;
            } else {
                overflow = 1;
            }
        }
    }
    if (len && !overflow) wtfg3_mct_scan_line(sc, line, len);
    if (ops->maps_close) ops->maps_close(ops->ctx);
    return 1;
}

/* ELF64 little-endian structures (subset; avoids <elf.h> portability gaps). */
struct wtfg3_mct_ehdr {
    uint8_t  ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct wtfg3_mct_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};
#define WTFG3_MCT_PT_LOAD 1
#define WTFG3_MCT_PT_NOTE 4
#define WTFG3_MCT_EM_AARCH64 183

static inline int wtfg3_mct_in(uint64_t a, uint64_t n, uint64_t lo, uint64_t hi)
{
    return a >= lo && n <= hi - lo && a - lo <= (hi - lo) - n;
}

/* Locate bias and GNU build-id using only bytes inside [lo,hi). */
static inline enum wtfg3_mct_status wtfg3_mct_read_elf(uint64_t lo, uint64_t hi, uintptr_t *bias_out,
                                                     const uint8_t **id_out, uint32_t *id_len_out)
{
    struct wtfg3_mct_ehdr eh;
    if (!wtfg3_mct_in(lo, sizeof eh, lo, hi)) return WTFG3_MCT_BAD_ELF;
    memcpy(&eh, (const void *)(uintptr_t)lo, sizeof eh);
    if (memcmp(eh.ident, "\177ELF", 4) != 0 || eh.ident[4] != 2 || eh.ident[5] != 1 ||
        eh.machine != WTFG3_MCT_EM_AARCH64 || eh.phentsize != sizeof(struct wtfg3_mct_phdr) ||
        eh.phnum == 0 || eh.phnum > 64)
        return WTFG3_MCT_BAD_ELF;
    uint64_t ph_bytes = (uint64_t)eh.phnum * sizeof(struct wtfg3_mct_phdr);
    if (eh.phoff > hi - lo || !wtfg3_mct_in(lo + eh.phoff, ph_bytes, lo, hi)) return WTFG3_MCT_BAD_ELF;

    const uint8_t *ph = (const uint8_t *)(uintptr_t)(lo + eh.phoff);
    int have_load = 0;
    uintptr_t bias = 0;
    for (uint16_t i = 0; i < eh.phnum; i++) {
        struct wtfg3_mct_phdr p;
        memcpy(&p, ph + (size_t)i * sizeof p, sizeof p);
        if (p.type == WTFG3_MCT_PT_LOAD && p.offset == 0) {
            uint64_t page = p.vaddr & ~(WTFG3_MCT_PAGE - 1);
            if (page > lo) return WTFG3_MCT_BAD_ELF;
            bias = (uintptr_t)(lo - page);
            have_load = 1;
            break;
        }
    }
    if (!have_load) return WTFG3_MCT_BAD_ELF;

    for (uint16_t i = 0; i < eh.phnum; i++) {
        struct wtfg3_mct_phdr p;
        memcpy(&p, ph + (size_t)i * sizeof p, sizeof p);
        if (p.type != WTFG3_MCT_PT_NOTE) continue;
        uint64_t at = (uint64_t)bias + p.vaddr;
        if (p.vaddr > UINT64_MAX - bias || !wtfg3_mct_in(at, p.filesz, lo, hi)) continue;
        uint64_t off = 0;
        while (off + 12 <= p.filesz) {
            const uint8_t *n = (const uint8_t *)(uintptr_t)(at + off);
            uint32_t namesz, descsz, type;
            memcpy(&namesz, n, 4);
            memcpy(&descsz, n + 4, 4);
            memcpy(&type, n + 8, 4);
            uint64_t name_al = ((uint64_t)namesz + 3) & ~3ULL;
            uint64_t desc_al = ((uint64_t)descsz + 3) & ~3ULL;
            if (name_al > p.filesz || desc_al > p.filesz ||
                off + 12 + name_al + desc_al > p.filesz)
                break;
            if (type == 3 && namesz == 4 && memcmp(n + 12, "GNU", 4) == 0 &&
                descsz > 0 && descsz <= 20) {
                *bias_out = bias;
                *id_out = n + 12 + name_al;
                *id_len_out = descsz;
                return WTFG3_MCT_ARMED; /* "found" */
            }
            off += 12 + name_al + desc_al;
        }
    }
    *bias_out = bias;
    return WTFG3_MCT_NO_BUILD_ID;
}

/* Run the guard.  `profiles` lets host tests inject synthetic profiles. */
static inline struct wtfg3_mct_result wtfg3_mct_arm(const struct wtfg3_mct_ops *ops,
                                                  const struct wtfg3_mct_profile *profiles,
                                                  size_t nprofiles)
{
    struct wtfg3_mct_result res = {WTFG3_MCT_NOT_RUN, NULL, 0, NULL};

    struct wtfg3_mct_scan sc;
    memset(&sc, 0, sizeof sc);
    sc.lib = WTFG3_MCT_LIB_NAME;
    if (!wtfg3_mct_scan_maps(ops, &sc)) { res.status = WTFG3_MCT_MAPS_UNAVAILABLE; return res; }
    if (!sc.lib_found) { res.status = WTFG3_MCT_NO_LIB; return res; }

    uintptr_t bias = 0;
    const uint8_t *id = NULL;
    uint32_t id_len = 0;
    enum wtfg3_mct_status st = wtfg3_mct_read_elf(sc.lib_start, sc.lib_end, &bias, &id, &id_len);
    if (st != WTFG3_MCT_ARMED) { res.status = st; return res; }
    res.bias = bias;

    const struct wtfg3_mct_profile *pf = NULL;
    for (size_t i = 0; i < nprofiles; i++) {
        if (profiles[i].build_id_len == id_len &&
            memcmp(profiles[i].build_id, id, id_len) == 0) {
            pf = &profiles[i];
            break;
        }
    }
    if (!pf) { res.status = WTFG3_MCT_UNKNOWN_BUILD; return res; }
    res.profile = pf;

    /* Permission queries: code + GOT readable, mInstance/mLock read-write. */
    struct wtfg3_mct_query q[WTFG3_MCT_MAX_CODE + 4];
    size_t nq = 0;
    for (size_t i = 0; i < WTFG3_MCT_MAX_CODE; i++) {
        if (!pf->code[i].len) continue;
        q[nq].start = bias + pf->code[i].vaddr;
        q[nq].end = q[nq].start + pf->code[i].len;
        q[nq].need_write = 0;
        q[nq].ok = 0;
        nq++;
    }
    const uint64_t slots[4][2] = {
        {pf->got_instance_vaddr, 0}, {pf->got_lock_vaddr, 0},
        {pf->instance_vaddr, 1}, {pf->lock_vaddr, 1},
    };
    for (size_t i = 0; i < 4; i++) {
        q[nq].start = bias + slots[i][0];
        q[nq].end = q[nq].start + 8;
        q[nq].need_write = (int)slots[i][1];
        q[nq].ok = 0;
        nq++;
    }
    struct wtfg3_mct_scan sc2;
    memset(&sc2, 0, sizeof sc2);
    sc2.q = q;
    sc2.nq = nq;
    if (!wtfg3_mct_scan_maps(ops, &sc2)) { res.status = WTFG3_MCT_MAPS_UNAVAILABLE; return res; }
    for (size_t i = 0; i < nq; i++) {
        if (!q[i].ok) { res.status = WTFG3_MCT_MAPPING_PERMS; return res; }
    }

    for (size_t i = 0; i < WTFG3_MCT_MAX_CODE; i++) {
        if (!pf->code[i].len) continue;
        const uint8_t *code = (const uint8_t *)(bias + pf->code[i].vaddr);
        if (wtfg3_mct_fnv1a64(code, pf->code[i].len) != pf->code[i].fnv1a64) {
            res.status = WTFG3_MCT_CODE_MISMATCH;
            return res;
        }
    }

    uint64_t got_inst, got_lock;
    memcpy(&got_inst, (const void *)(bias + pf->got_instance_vaddr), 8);
    memcpy(&got_lock, (const void *)(bias + pf->got_lock_vaddr), 8);
    if (got_inst != (uint64_t)(bias + pf->instance_vaddr) ||
        got_lock != (uint64_t)(bias + pf->lock_vaddr)) {
        res.status = WTFG3_MCT_GOT_MISMATCH;
        return res;
    }

    void **inst = (void **)(bias + pf->instance_vaddr);
    void *mutex = (void *)(bias + pf->lock_vaddr);
    if (!ops->lock || !ops->unlock || !ops->alloc_zero || ops->lock(ops->ctx, mutex) != 0) {
        res.status = WTFG3_MCT_LOCK_FAILED;
        return res;
    }
    void *cur = __atomic_load_n(inst, __ATOMIC_ACQUIRE);
    if (cur) {
        ops->unlock(ops->ctx, mutex);
        res.status = WTFG3_MCT_EXISTS;
        res.instance = cur;
        return res;
    }
    void *fresh = ops->alloc_zero(ops->ctx, pf->object_size);
    if (!fresh) {
        ops->unlock(ops->ctx, mutex);
        res.status = WTFG3_MCT_ALLOC_FAILED;
        return res;
    }
    __atomic_store_n(inst, fresh, __ATOMIC_RELEASE);
    ops->unlock(ops->ctx, mutex);
    res.status = WTFG3_MCT_ARMED;
    res.instance = fresh;
    return res;
}

#endif /* WTFG3_MCTUTORIAL_GUARD_H */
