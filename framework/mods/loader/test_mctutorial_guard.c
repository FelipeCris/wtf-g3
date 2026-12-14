/*
 * Host tests for loader/mctutorial_guard.h (MIT, visualRea).
 *
 *   gcc -O2 -Wall -Wextra -pthread -o t test_mctutorial_guard.c && ./t
 *
 * Synthetic suites always run.  If WTFG3_MCT_REAL_LIB points at a local copy
 * of the stock libapp_util.so (build 38460, kept in an ignored folder), the
 * real-image suite maps its PT_LOAD segments into a buffer, emulates the two
 * GLOB_DAT relocations and checks the shipped profile end to end.
 */
#define _GNU_SOURCE
#include "mctutorial_guard.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ── fake ops ─────────────────────────────────────────────────────────── */

struct fake {
    const char *maps;
    size_t pos;
    size_t chunk;       /* bytes per read (0 = all)                        */
    int open_fail;
    int read_fail;
    int alloc_fail;
    int lock_fail;
    int opens, locks, unlocks, allocs;
    int dirty_heap;     /* emulate calloc honouring zero even on reuse    */
};

static int f_open(void *c) { struct fake *f = c; f->opens++; f->pos = 0; return f->open_fail ? -1 : 0; }
static ssize_t f_read(void *c, char *b, size_t cap)
{
    struct fake *f = c;
    if (f->read_fail) return -1;
    size_t left = strlen(f->maps) - f->pos;
    size_t n = f->chunk && f->chunk < cap ? f->chunk : cap;
    if (n > left) n = left;
    memcpy(b, f->maps + f->pos, n);
    f->pos += n;
    return (ssize_t)n;
}
static void f_close(void *c) { (void)c; }
static int f_lock(void *c, void *m)
{
    struct fake *f = c;
    if (f->lock_fail) return -1;
    f->locks++;
    return pthread_mutex_lock((pthread_mutex_t *)m);
}
static int f_unlock(void *c, void *m) { ((struct fake *)c)->unlocks++; return pthread_mutex_unlock((pthread_mutex_t *)m); }
static void *f_alloc(void *c, size_t n)
{
    struct fake *f = c;
    f->allocs++;
    if (f->alloc_fail) return NULL;
    if (f->dirty_heap) {
        /* Reuse a block that previously held garbage, like the stock heap. */
        unsigned char *p = malloc(n);
        if (!p) return NULL;
        memset(p, 0x74, n);
        free(p);
    }
    return calloc(1, n);
}

static struct wtfg3_mct_ops ops_for(struct fake *f)
{
    struct wtfg3_mct_ops o = {f, f_open, f_read, f_close, f_lock, f_unlock, f_alloc};
    return o;
}

/* ── synthetic image ──────────────────────────────────────────────────── */

#define S_SIZE      0x8000
#define S_TEXT_LO   0x1000   /* first PT_LOAD vaddr (offset 0) */
#define S_TEXT_HI   0x4000
#define S_NOTE      0x1200
#define S_CODE      0x2000
#define S_DATA_LO   0x5000
#define S_GOT_I     0x5000
#define S_GOT_L     0x5008
#define S_BSS_LO    0x6000
#define S_LOCK      0x6000
#define S_INST      0x6040
#define S_BSS_HI    0x7000

struct synth {
    uint8_t *img;
    struct wtfg3_mct_profile pf;
    char maps[2048];
};

static void synth_maps(struct synth *s, const char *text_perms, const char *bss_perms, const char *lib_path)
{
    uintptr_t b = (uintptr_t)s->img;
    snprintf(s->maps, sizeof s->maps,
             "%lx-%lx r--p 00000000 fd:00 11 /system/lib64/libother.so\n"
             "%lx-%lx %s 00000000 fd:00 1234 %s\n"
             "%lx-%lx rw-p 00004000 fd:00 1234 %s\n"
             "%lx-%lx %s 00000000 00:00 0 [anon:.bss]\n"
             "7ff000000000-7ff000001000 rw-p 00000000 00:00 0 [stack]",
             (unsigned long)(b), (unsigned long)(b + 0x1000),
             (unsigned long)(b + S_TEXT_LO), (unsigned long)(b + S_TEXT_HI), text_perms, lib_path,
             (unsigned long)(b + S_DATA_LO), (unsigned long)(b + S_BSS_LO), lib_path,
             (unsigned long)(b + S_BSS_LO), (unsigned long)(b + S_BSS_HI), bss_perms);
}

static void synth_build(struct synth *s)
{
    if (posix_memalign((void **)&s->img, 4096, S_SIZE) != 0) abort();
    memset(s->img, 0, S_SIZE);
    uint8_t *base = s->img + S_TEXT_LO;
    struct wtfg3_mct_ehdr eh;
    memset(&eh, 0, sizeof eh);
    memcpy(eh.ident, "\177ELF", 4);
    eh.ident[4] = 2;
    eh.ident[5] = 1;
    eh.machine = WTFG3_MCT_EM_AARCH64;
    eh.phoff = sizeof eh;
    eh.phentsize = sizeof(struct wtfg3_mct_phdr);
    eh.phnum = 3;
    memcpy(base, &eh, sizeof eh);
    struct wtfg3_mct_phdr ph[3];
    memset(ph, 0, sizeof ph);
    ph[0].type = WTFG3_MCT_PT_LOAD; ph[0].offset = 0; ph[0].vaddr = S_TEXT_LO; ph[0].filesz = 0x3000;
    ph[1].type = WTFG3_MCT_PT_LOAD; ph[1].offset = 0x4000; ph[1].vaddr = S_DATA_LO; ph[1].memsz = 0x2000;
    ph[2].type = WTFG3_MCT_PT_NOTE; ph[2].vaddr = S_NOTE; ph[2].filesz = 12 + 4 + 16;
    memcpy(base + sizeof eh, ph, sizeof ph);
    uint32_t nh[3] = {4, 16, 3};
    memcpy(s->img + S_NOTE, nh, sizeof nh);
    memcpy(s->img + S_NOTE + 12, "GNU", 4);
    for (int i = 0; i < 16; i++) s->img[S_NOTE + 16 + i] = (uint8_t)(0xa0 + i);
    for (int i = 0; i < 0x200; i++) s->img[S_CODE + i] = (uint8_t)(i * 7 + 3);
    uintptr_t b = (uintptr_t)s->img;
    uint64_t gi = b + S_INST, gl = b + S_LOCK;
    memcpy(s->img + S_GOT_I, &gi, 8);
    memcpy(s->img + S_GOT_L, &gl, 8);

    memset(&s->pf, 0, sizeof s->pf);
    s->pf.name = "synthetic";
    for (int i = 0; i < 16; i++) s->pf.build_id[i] = (uint8_t)(0xa0 + i);
    s->pf.build_id_len = 16;
    const uint32_t lens[3] = {0x4c, 0xa4, 0x34};
    uint64_t at = S_CODE;
    for (int i = 0; i < 3; i++) {
        s->pf.code[i].vaddr = at;
        s->pf.code[i].len = lens[i];
        s->pf.code[i].fnv1a64 = wtfg3_mct_fnv1a64(s->img + at, lens[i]);
        at += 0x100;
    }
    s->pf.instance_vaddr = S_INST;
    s->pf.lock_vaddr = S_LOCK;
    s->pf.got_instance_vaddr = S_GOT_I;
    s->pf.got_lock_vaddr = S_GOT_L;
    s->pf.object_size = 232;
    s->pf.state_machine_off = 0x38;
    synth_maps(s, "r-xp", "rw-p", "/system/lib64/libapp_util.so");
}

static void **synth_inst(struct synth *s) { return (void **)(s->img + S_INST); }

static int all_zero(const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) if (b[i]) return 0;
    return 1;
}

static struct wtfg3_mct_result run(struct synth *s, struct fake *f)
{
    f->maps = s->maps;
    struct wtfg3_mct_ops o = ops_for(f);
    return wtfg3_mct_arm(&o, &s->pf, 1);
}

/* ── suites ───────────────────────────────────────────────────────────── */

static void test_fnv_and_names(void)
{
    CHECK(wtfg3_mct_fnv1a64((const uint8_t *)"", 0) == 0xcbf29ce484222325ULL);
    CHECK(wtfg3_mct_fnv1a64((const uint8_t *)"a", 1) == 0xaf63dc4c8601ec8cULL);
    for (int s = WTFG3_MCT_NOT_RUN; s <= WTFG3_MCT_ALLOC_FAILED; s++)
        CHECK(strcmp(wtfg3_mct_status_name((enum wtfg3_mct_status)s), "unknown") != 0);
    puts("PASS fnv+names");
}

static void test_parse_line(void)
{
    struct wtfg3_mct_map m;
    const char *l = "7f12340000-7f12350000 r-xp 00000000 fd:00 1234 /system/lib64/libapp_util.so";
    CHECK(wtfg3_mct_parse_line(l, strlen(l), &m));
    CHECK(m.start == 0x7f12340000ULL && m.end == 0x7f12350000ULL && m.offset == 0);
    CHECK(strcmp(m.perms, "r-xp") == 0);
    CHECK(wtfg3_mct_path_is_lib(m.path, m.path_len, WTFG3_MCT_LIB_NAME));
    const char *anon = "1000-2000 rw-p 00000000 00:00 0";
    CHECK(wtfg3_mct_parse_line(anon, strlen(anon), &m) && m.path_len == 0);
    const char *bad[] = {"", "zz-10 r-xp 0 0:0 0", "2000-1000 r-xp 00000000 fd:00 1 x",
                         "1000-2000 r-x 00000000 fd:00 1 x", "1000-2000 r-xp 00000000 fd00 1 x",
                         "11112222333344445-2 r-xp 0 0:0 0"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!wtfg3_mct_parse_line(bad[i], strlen(bad[i]), &m));
    CHECK(!wtfg3_mct_path_is_lib("/system/lib64/libapp_util.so.old", 32, WTFG3_MCT_LIB_NAME));
    CHECK(!wtfg3_mct_path_is_lib("/x/mylibapp_util.so", 19, WTFG3_MCT_LIB_NAME));
    CHECK(!wtfg3_mct_path_is_lib("libapp_util.so", 14, WTFG3_MCT_LIB_NAME));
    CHECK(wtfg3_mct_path_is_lib("/vendor/lib64/libapp_util.so", 28, WTFG3_MCT_LIB_NAME));
    puts("PASS parse-line");
}

static void test_armed(void)
{
    struct synth s; synth_build(&s);
    struct fake f = {0};
    f.dirty_heap = 1;
    struct wtfg3_mct_result r = run(&s, &f);
    CHECK(r.status == WTFG3_MCT_ARMED);
    CHECK(r.bias == (uintptr_t)s.img);
    CHECK(*synth_inst(&s) == r.instance && r.instance != NULL);
    CHECK(all_zero(r.instance, 232));
    uint64_t sm; memcpy(&sm, (uint8_t *)r.instance + 0x38, 8);
    CHECK(sm == 0); /* mStateMachine == nullptr => stock "is nullptr" path */
    CHECK(f.locks == 1 && f.unlocks == 1 && f.allocs == 1 && f.opens == 2);
    /* Second run: manager exists, live state untouched. */
    memset((uint8_t *)r.instance + 0x38, 0x11, 8);
    struct fake f2 = {0};
    struct wtfg3_mct_result r2 = run(&s, &f2);
    CHECK(r2.status == WTFG3_MCT_EXISTS && r2.instance == r.instance);
    CHECK(f2.allocs == 0 && f2.locks == 1 && f2.unlocks == 1);
    CHECK(((uint8_t *)r.instance)[0x38] == 0x11);
    free(r.instance);
    free(s.img);
    puts("PASS armed+exists");
}

static void test_chunked_reads(void)
{
    for (size_t chunk = 1; chunk <= 7; chunk += 3) {
        struct synth s; synth_build(&s);
        struct fake f = {0};
        f.chunk = chunk;
        struct wtfg3_mct_result r = run(&s, &f);
        CHECK(r.status == WTFG3_MCT_ARMED);
        free(r.instance);
        free(s.img);
    }
    puts("PASS chunked-maps");
}

static void test_rejections(void)
{
    struct synth s; synth_build(&s);
    struct fake f;
    struct wtfg3_mct_result r;

    memset(&f, 0, sizeof f); f.open_fail = 1;
    r = run(&s, &f); CHECK(r.status == WTFG3_MCT_MAPS_UNAVAILABLE);
    memset(&f, 0, sizeof f); f.read_fail = 1;
    r = run(&s, &f); CHECK(r.status == WTFG3_MCT_MAPS_UNAVAILABLE);

    synth_maps(&s, "r-xp", "rw-p", "/system/lib64/libapp_util.so.bak");
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_NO_LIB);
    synth_maps(&s, "r-xp", "rw-p", "/system/lib64/libapp_util.so (deleted)");
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_NO_LIB);

    synth_maps(&s, "r-xp", "r--p", "/system/lib64/libapp_util.so");
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_MAPPING_PERMS);
    synth_maps(&s, "--xp", "rw-p", "/system/lib64/libapp_util.so");
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_NO_LIB); /* never read an unreadable header */
    synth_maps(&s, "r-xp", "rw-p", "/system/lib64/libapp_util.so");

    s.img[S_CODE + 0x101] ^= 1; /* getInstance fingerprint */
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_CODE_MISMATCH);
    s.img[S_CODE + 0x101] ^= 1;

    uint64_t bad = (uintptr_t)s.img + S_INST + 8;
    uint64_t good; memcpy(&good, s.img + S_GOT_I, 8);
    memcpy(s.img + S_GOT_I, &bad, 8);
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_GOT_MISMATCH);
    memcpy(s.img + S_GOT_I, &good, 8);

    s.img[S_NOTE + 16] ^= 0xff; /* build-id byte */
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_UNKNOWN_BUILD);
    s.img[S_NOTE + 16] ^= 0xff;

    uint32_t t = 4; memcpy(s.img + S_NOTE + 8, &t, 4); /* not NT_GNU_BUILD_ID */
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_NO_BUILD_ID);
    t = 3; memcpy(s.img + S_NOTE + 8, &t, 4);

    s.img[S_TEXT_LO + 18] = 62; /* e_machine x86_64 */
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_BAD_ELF);
    s.img[S_TEXT_LO + 18] = WTFG3_MCT_EM_AARCH64;
    s.img[S_TEXT_LO] = 0;       /* magic */
    memset(&f, 0, sizeof f); r = run(&s, &f); CHECK(r.status == WTFG3_MCT_BAD_ELF);
    s.img[S_TEXT_LO] = 0x7f;

    memset(&f, 0, sizeof f); f.lock_fail = 1;
    r = run(&s, &f); CHECK(r.status == WTFG3_MCT_LOCK_FAILED && f.allocs == 0);
    memset(&f, 0, sizeof f); f.alloc_fail = 1;
    r = run(&s, &f); CHECK(r.status == WTFG3_MCT_ALLOC_FAILED && f.unlocks == 1);

    /* No profile at all => unknown build, nothing written. */
    memset(&f, 0, sizeof f); f.maps = s.maps;
    struct wtfg3_mct_ops o = ops_for(&f);
    r = wtfg3_mct_arm(&o, NULL, 0);
    CHECK(r.status == WTFG3_MCT_UNKNOWN_BUILD);
    /* Shipped 38460 profile does not match the synthetic image. */
    r = wtfg3_mct_arm(&o, wtfg3_mct_profiles, WTFG3_MCT_PROFILE_COUNT);
    CHECK(r.status == WTFG3_MCT_UNKNOWN_BUILD);

    CHECK(*synth_inst(&s) == NULL); /* every rejection left mInstance alone */
    free(s.img);
    puts("PASS rejections");
}

static void test_long_line_skipped(void)
{
    struct synth s; synth_build(&s);
    char big[4096];
    size_t n = 0;
    n += (size_t)snprintf(big + n, sizeof big - n, "1000-2000 r-xp 00000000 fd:00 1 /");
    while (n < 900) big[n++] = 'a';
    n += (size_t)snprintf(big + n, sizeof big - n, "/libapp_util.so\n%s", s.maps);
    struct fake f = {0};
    f.maps = big;
    struct wtfg3_mct_ops o = ops_for(&f);
    struct wtfg3_mct_result r = wtfg3_mct_arm(&o, &s.pf, 1);
    CHECK(r.status == WTFG3_MCT_ARMED);
    free(r.instance);
    free(s.img);
    puts("PASS long-line");
}

struct race { struct synth *s; void *other; };
static void *racer(void *arg)
{
    struct race *rc = arg;
    pthread_mutex_t *m = (pthread_mutex_t *)(rc->s->img + S_LOCK);
    pthread_mutex_lock(m);
    usleep(50000);
    /* Stock getInstance() wins the race while holding mLock. */
    *synth_inst(rc->s) = rc->other;
    pthread_mutex_unlock(m);
    return NULL;
}

static void test_lock_race(void)
{
    struct synth s; synth_build(&s);
    struct race rc = {&s, calloc(1, 232)};
    pthread_t th;
    pthread_create(&th, NULL, racer, &rc);
    usleep(10000);
    struct fake f = {0};
    struct wtfg3_mct_result r = run(&s, &f);
    pthread_join(th, NULL);
    CHECK(r.status == WTFG3_MCT_EXISTS && *synth_inst(&s) == rc.other && f.allocs == 0);
    free(rc.other);
    free(s.img);
    puts("PASS lock-race");
}

/* ── real stock image (optional) ──────────────────────────────────────── */

static int test_real(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) { printf("SKIP real-image (%s not readable)\n", path); return 0; }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)fsz);
    if (!file || fread(file, 1, (size_t)fsz, fp) != (size_t)fsz) abort();
    fclose(fp);

    struct wtfg3_mct_ehdr eh;
    memcpy(&eh, file, sizeof eh);
    uint64_t top = 0, text_lo = 0, text_hi = 0, rw_lo = 0, rw_file_hi = 0;
    struct wtfg3_mct_phdr ph[64];
    for (int i = 0; i < eh.phnum && i < 64; i++) {
        memcpy(&ph[i], file + eh.phoff + (size_t)i * sizeof ph[0], sizeof ph[0]);
        if (ph[i].type != WTFG3_MCT_PT_LOAD) continue;
        if (ph[i].vaddr + ph[i].memsz > top) top = ph[i].vaddr + ph[i].memsz;
        if (ph[i].offset == 0) { text_lo = ph[i].vaddr; text_hi = ph[i].vaddr + ph[i].filesz; }
        else { rw_lo = ph[i].vaddr; rw_file_hi = ph[i].vaddr + ph[i].filesz; }
    }
    top = (top + 0xfff) & ~0xfffULL;
    uint8_t *img;
    if (posix_memalign((void **)&img, 4096, top) != 0) abort();
    memset(img, 0, top);
    for (int i = 0; i < eh.phnum && i < 64; i++)
        if (ph[i].type == WTFG3_MCT_PT_LOAD)
            memcpy(img + ph[i].vaddr, file + ph[i].offset, ph[i].filesz);

    const struct wtfg3_mct_profile *pf = &wtfg3_mct_profiles[0];
    uintptr_t b = (uintptr_t)img;
    uint64_t gi = b + pf->instance_vaddr, gl = b + pf->lock_vaddr;
    memcpy(img + pf->got_instance_vaddr, &gi, 8);   /* emulate GLOB_DAT */
    memcpy(img + pf->got_lock_vaddr, &gl, 8);

    uint64_t a_text_lo = text_lo & ~0xfffULL, a_text_hi = (text_hi + 0xfff) & ~0xfffULL;
    uint64_t a_rw_lo = rw_lo & ~0xfffULL, a_rw_hi = (rw_file_hi + 0xfff) & ~0xfffULL;
    char maps[1024];
    snprintf(maps, sizeof maps,
             "%lx-%lx r-xp 00000000 fd:00 77 /system/lib64/libapp_util.so\n"
             "%lx-%lx r--p %08lx fd:00 77 /system/lib64/libapp_util.so\n"
             "%lx-%lx rw-p %08lx fd:00 77 /system/lib64/libapp_util.so\n"
             "%lx-%lx rw-p 00000000 00:00 0 [anon:.bss]\n",
             (unsigned long)(b + a_text_lo), (unsigned long)(b + a_text_hi),
             (unsigned long)(b + a_rw_lo), (unsigned long)(b + 0x380000), (unsigned long)a_rw_lo,
             (unsigned long)(b + 0x380000), (unsigned long)(b + a_rw_hi), (unsigned long)0x380000,
             (unsigned long)(b + a_rw_hi), (unsigned long)(b + top));

    struct fake f = {0};
    f.maps = maps;
    f.dirty_heap = 1;
    struct wtfg3_mct_ops o = ops_for(&f);
    struct wtfg3_mct_result r = wtfg3_mct_arm(&o, wtfg3_mct_profiles, WTFG3_MCT_PROFILE_COUNT);
    printf("real-image: status=%s profile=%s bias=%#lx\n", wtfg3_mct_status_name(r.status),
           r.profile ? r.profile->name : "-", (unsigned long)r.bias);
    CHECK(r.status == WTFG3_MCT_ARMED);
    CHECK(r.profile == pf && r.bias == b);
    CHECK(r.instance && *(void **)(img + pf->instance_vaddr) == r.instance);
    CHECK(r.instance && all_zero(r.instance, pf->object_size));

    /* The stock image must still encode new(232) inside getInstance(). */
    uint32_t insn;
    memcpy(&insn, img + 0x1b8564, 4);
    CHECK(insn == 0x52801d00u); /* mov w0, #232 */
    memcpy(&insn, img + 0x1b9d8c, 4);
    CHECK(insn == 0xf9401e60u); /* ldr x0, [x19, #56] */

    /* Tampered code => rejected and mInstance left as found. */
    free(r.instance);
    *(void **)(img + pf->instance_vaddr) = NULL;
    img[0x1b8568] ^= 0x01;
    memset(&f, 0, sizeof f); f.maps = maps;
    r = wtfg3_mct_arm(&o, wtfg3_mct_profiles, WTFG3_MCT_PROFILE_COUNT);
    CHECK(r.status == WTFG3_MCT_CODE_MISMATCH && *(void **)(img + pf->instance_vaddr) == NULL);
    img[0x1b8568] ^= 0x01;
    /* Unrelocated GOT (file bytes) => rejected. */
    memset(img + pf->got_instance_vaddr, 0, 8);
    memset(&f, 0, sizeof f); f.maps = maps;
    r = wtfg3_mct_arm(&o, wtfg3_mct_profiles, WTFG3_MCT_PROFILE_COUNT);
    CHECK(r.status == WTFG3_MCT_GOT_MISMATCH);

    free(img);
    free(file);
    puts("PASS real-image");
    return 1;
}

int main(void)
{
    test_fnv_and_names();
    test_parse_line();
    test_armed();
    test_chunked_reads();
    test_rejections();
    test_long_line_skipped();
    test_lock_race();
    const char *real = getenv("WTFG3_MCT_REAL_LIB");
    if (real && *real) test_real(real);
    printf("mctutorial-guard: %d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
