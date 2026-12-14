/*
 * Host tests for the G3 analog compositor (x86-64/WSL/MinGW, no device).
 *
 * Covers the pure logic in analog_compositor_core.h and drives the plane
 * engine in analog_compositor_engine.h against a mock /dev/dji_display and
 * /dev/ion injected through dji_vop_ops_t. The VOP backend is built with
 * -DWTFG3_VOP_HOST_TEST.
 */
#define _POSIX_C_SOURCE 200809L
#include "analog_compositor_engine.h"
#include "analog_compositor_gate.h"
#include "analog_compositor_gui.h"
#include "analog_compositor_punch.h"
#include "analog_compositor_test_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include "analog_compositor_watch.h"
#include <poll.h>
#endif

static int g_checks, g_failures;

#define CHECK(cond) do {                                                       \
        g_checks++;                                                            \
        if (!(cond)) {                                                         \
            g_failures++;                                                      \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                      \
    } while (0)

static uint32_t rd32(const void *b, size_t off) { uint32_t v; memcpy(&v, (const uint8_t *)b + off, 4); return v; }
static uint64_t rd64(const void *b, size_t off) { uint64_t v; memcpy(&v, (const uint8_t *)b + off, 8); return v; }
static void wr32(void *b, size_t off, uint32_t v) { memcpy((uint8_t *)b + off, &v, 4); }
static void wr64(void *b, size_t off, uint64_t v) { memcpy((uint8_t *)b + off, &v, 8); }

/* ------------------------------------------------------------------------- */
/* Mock kernel                                                                */
/* ------------------------------------------------------------------------- */

#define FD_ION   10
#define FD_DISP  11
#define FD_SHARE 100
#define MAX_LOG  256

struct rec {
    uint32_t req;
    int32_t  plane;
    uint32_t a, b, c; /* blending: enable/order/alpha; push: w/h/fmt; scale: en/w/h */
};

struct mock {
    uint32_t planes_bitmap;
    uint64_t fmt_bitmap[DJI_VOP_MAX_PLANES];
    uint32_t caps[DJI_VOP_MAX_PLANES];
    uint32_t busy_planes;
    int open_fds, ion_allocs, ion_frees, next_handle, mmaps, munmaps;
    uint64_t ion_alloc_len;
    int scale_einval;   /* SET_SCALE returns EINVAL (plane has no scaler) */
    int feature_einval; /* GET_FEATURE returns EINVAL (enumeration unavailable) */
    uint32_t blend_reject_orders; /* SET_BLENDING returns EINVAL for these Z-orders */
    uint64_t inflight[16];
    int n_inflight;
    struct rec log[MAX_LOG];
    int n_log;
};

static int m_open(const char *path, int flags, void *u)
{
    struct mock *m = u;
    (void)flags;
    if (!strcmp(path, DJI_VOP_DEV_ION)) { m->open_fds++; return FD_ION; }
    if (!strcmp(path, DJI_VOP_DEV_DISPLAY)) { m->open_fds++; return FD_DISP; }
    return DJI_VOP_ERR_ENOENT;
}

static int m_close(int fd, void *u) { (void)fd; ((struct mock *)u)->open_fds--; return 0; }

static void *m_mmap(size_t len, int prot, int flags, int fd, int64_t off, void *u)
{
    (void)prot; (void)flags; (void)fd; (void)off;
    ((struct mock *)u)->mmaps++;
    return calloc(1, len);
}

static int m_munmap(void *addr, size_t len, void *u)
{
    (void)len;
    ((struct mock *)u)->munmaps++;
    free(addr);
    return 0;
}

static void m_sleep(uint32_t ms, void *u) { (void)ms; (void)u; }
static uint64_t m_now(void *u) { (void)u; return 1000u; }
static uint64_t m_phase_clock(void)
{
    static uint64_t us;
    return us += 7u;
}

static int m_ion(struct mock *m, uint32_t req, void *arg)
{
    switch (req) {
    case DJI_ION_IOC_ALLOC:
        m->ion_allocs++;
        m->ion_alloc_len = rd64(arg, 0x00);
        wr32(arg, 0x18, (uint32_t)(++m->next_handle));
        return 0;
    case DJI_ION_IOC_SHARE:
        wr32(arg, 0x04, (uint32_t)(FD_SHARE + (int32_t)rd32(arg, 0x00)));
        m->open_fds++;
        return 0;
    case DJI_ION_IOC_FREE:
        m->ion_frees++;
        return 0;
    case DJI_ION_IOC_CUSTOM: {
        uint32_t cmd = rd32(arg, 0x00);
        void *carg = (void *)(uintptr_t)rd64(arg, 0x08);
        if (cmd == DJI_ION_CUSTOM_GET_PA) {
            wr64(carg, 0x08, 0x80000000ull + (rd64(carg, 0x00) << 24));
            wr64(carg, 0x10, m->ion_alloc_len);
            return 0;
        }
        if (cmd == DJI_ION_CUSTOM_EXPORT_SHARE_HANDLE) {
            wr64(carg, 0x08, 0xabc00000ull + rd32(carg, 0x00));
            return 0;
        }
        return cmd == DJI_ION_CUSTOM_PART_SYNC ? 0 : DJI_VOP_ERR_EINVAL;
    }
    default:
        return DJI_VOP_ERR_EINVAL;
    }
}

static int m_disp(struct mock *m, uint32_t req, void *arg)
{
    int32_t vop = (int32_t)rd32(arg, 0x00);
    int32_t plane = (int32_t)rd32(arg, 0x10);
    struct rec r = {req, plane, 0, 0, 0};
    int rc = 0;

    switch (req) {
    case DJI_DISP_IOC_INIT:
    case DJI_DISP_IOC_CLOSE:
    case DJI_DISP_IOC_VOP_INIT:
    case DJI_DISP_IOC_VOP_CLOSE:
    case DJI_DISP_IOC_VOP_GET_VSYNC:
        break;
    case DJI_DISP_IOC_OVL_SET_SCALE:
        r.a = rd32(arg, 0x18); r.b = rd32(arg, 0x24); r.c = rd32(arg, 0x28);
        if (m->scale_einval) rc = DJI_VOP_ERR_EINVAL;
        break;
    case DJI_DISP_IOC_OVL_SET_BLENDING:
        r.a = rd32(arg, 0x18); r.b = rd32(arg, 0x28); r.c = rd32(arg, 0x20);
        if (r.b < 32u && (m->blend_reject_orders & (1u << r.b))) rc = DJI_VOP_ERR_EINVAL;
        break;
    case DJI_DISP_IOC_GET_FEATURE:
        if (m->feature_einval) {
            rc = DJI_VOP_ERR_EINVAL;
        } else if (vop == 4 && plane == 9) {
            wr32(arg, 0x18, 1u); wr32(arg, 0x1c, 1u);
        } else if (plane == 9) {
            wr32(arg, 0x18, (uint32_t)vop); wr32(arg, 0x20, m->planes_bitmap);
        } else if (plane >= 0 && plane < (int32_t)DJI_VOP_MAX_PLANES) {
            wr32(arg, 0x18, (uint32_t)plane);
            wr64(arg, 0x20, m->fmt_bitmap[plane]);
            wr32(arg, 0x30, m->caps[plane]);
        } else {
            rc = DJI_VOP_ERR_EINVAL;
        }
        break;
    case DJI_DISP_IOC_OVL_ACQUIRE:
        rc = (m->busy_planes & (1u << plane)) ? DJI_VOP_ERR_EBUSY : 0;
        break;
    case DJI_DISP_IOC_OVL_PUSH_FRAME:
        r.a = rd32(arg, 0x38); r.b = rd32(arg, 0x3c); r.c = rd32(arg, 0x8c);
        if (m->n_inflight < 16) m->inflight[m->n_inflight++] = rd64(arg, 0x90);
        break;
    case DJI_DISP_IOC_OVL_POP_FRAME:
    case DJI_DISP_IOC_OVL_RELEASE: {
        int keep = req == DJI_DISP_IOC_OVL_POP_FRAME ? 1 : 0;
        uint32_t n = 0;
        while (m->n_inflight > keep && n < DJI_VOP_MAX_POP_FRAMES) {
            wr64(arg, 0x20 + 8u * n, m->inflight[0]);
            memmove(m->inflight, m->inflight + 1, (size_t)(m->n_inflight - 1) * 8u);
            m->n_inflight--;
            n++;
        }
        wr32(arg, 0x18, n);
        break;
    }
    default:
        rc = DJI_VOP_ERR_EINVAL; /* timing, ports and everything else are forbidden */
        break;
    }
    if (req != DJI_DISP_IOC_GET_FEATURE && req != DJI_DISP_IOC_OVL_POP_FRAME &&
        m->n_log < MAX_LOG)
        m->log[m->n_log++] = r;
    return rc;
}

static int m_ioctl(int fd, uint32_t req, void *arg, void *u)
{
    struct mock *m = u;
    if (fd == FD_ION) return m_ion(m, req, arg);
    if (fd == FD_DISP) return m_disp(m, req, arg);
    return DJI_VOP_ERR_EINVAL;
}

static struct mock *mock_new(dji_vop_ops_t *ops)
{
    struct mock *m = calloc(1, sizeof(*m));
    m->planes_bitmap = 0x7fu;
    for (int p = 0; p < 7; p++) m->fmt_bitmap[p] = (1ull << 2) | (1ull << 32);
    m->caps[4] = DJI_VOP_CAP_SCALE; /* VIDEO0 has the scaler, OSD planes do not */
    ops->open_dev = m_open;
    ops->close_fd = m_close;
    ops->ioctl_fd = m_ioctl;
    ops->mmap_fd = m_mmap;
    ops->munmap_mem = m_munmap;
    ops->sleep_ms = m_sleep;
    ops->now_us = m_now;
    ops->user = m;
    return m;
}

static int count_req(const struct mock *m, uint32_t req)
{
    int n = 0;
    for (int i = 0; i < m->n_log; i++) n += m->log[i].req == req;
    return n;
}

static const struct rec *last_req(const struct mock *m, uint32_t req)
{
    for (int i = m->n_log - 1; i >= 0; i--)
        if (m->log[i].req == req) return &m->log[i];
    return NULL;
}

static int index_of(const struct mock *m, uint32_t req, int from)
{
    for (int i = from; i < m->n_log; i++)
        if (m->log[i].req == req) return i;
    return -1;
}

static char g_last_log[256];
static char g_log_all[16384];
static int g_log_lines;
static void test_log(void *u, const char *line)
{
    (void)u;
    g_log_lines++;
    snprintf(g_last_log, sizeof(g_last_log), "%s", line);
    size_t used = strlen(g_log_all);
    if (used + strlen(line) + 2 < sizeof(g_log_all)) {
        memcpy(g_log_all + used, line, strlen(line));
        g_log_all[used + strlen(line)] = '\n';
        g_log_all[used + strlen(line) + 1] = '\0';
    }
}

static void log_reset(void)
{
    g_log_all[0] = '\0';
    g_last_log[0] = '\0';
    g_log_lines = 0;
}

static int log_count(const char *needle)
{
    int n = 0;
    for (const char *p = g_log_all; (p = strstr(p, needle)) != NULL; p++) n++;
    return n;
}

static struct ac_canvas g_canvas;

static void make_canvas(uint32_t seq)
{
    memset(&g_canvas, 0, sizeof(g_canvas));
    g_canvas.hdr.magic = AC_CANVAS_MAGIC;
    g_canvas.hdr.w = AC_CANVAS_W;
    g_canvas.hdr.h = AC_CANVAS_H;
    g_canvas.hdr.seq = seq;
    g_canvas.hdr.mode = 1;
    for (uint32_t i = 0; i < AC_CANVAS_W * AC_CANVAS_H; i++) g_canvas.pixels[i] = 0xff000000u | i;
}

/* ------------------------------------------------------------------------- */
/* Pure logic                                                                 */
/* ------------------------------------------------------------------------- */

static void test_canvas_and_conf(void)
{
    make_canvas(1);
    CHECK(ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES));
    CHECK(AC_CANVAS_BYTES == 921664u);
    CHECK(!ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES - 4));
    CHECK(!ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES + 4));
    CHECK(!ac_canvas_valid(NULL, AC_CANVAS_BYTES));
    g_canvas.hdr.magic = 0x12345678u;
    CHECK(!ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES));
    make_canvas(1);
    g_canvas.hdr.w = 320;
    CHECK(!ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES));

    struct ac_conf c, d;
    ac_conf_default(&c);
    ac_conf_default(&d);
    CHECK(ac_conf_equal(&c, &d));
    d.release_hide = true;
    CHECK(!ac_conf_equal(&c, &d));
    d = c;
    d.peek = true;
    CHECK(!ac_conf_equal(&c, &d));
    CHECK(c.order == 3 && c.plane == AC_PLANE_AUTO && !c.aspect_4_3);
    CHECK(!c.peek); /* fail-safe default: /dev/input untouched */
    CHECK(c.peek_ms == 8000 && !c.release_hide && c.stale_ms == 3000 && c.frame_ms == 33);

    const char *txt =
        "# comment\n"
        "order = 0\n"
        "  plane=video0   # trailing comment\n"
        "aspect=4:3\r\n"
        "peek=on\n"
        "peek_ms=0\n"
        "release=hide\n"
        "stale_ms=5000\n"
        "frame_ms=20\n"
        "\n";
    CHECK(ac_conf_parse(&c, txt, strlen(txt)) == 0);
    CHECK(c.order == 0 && c.plane == 4 && c.aspect_4_3 && c.peek && c.peek_ms == 0);
    CHECK(c.release_hide && c.stale_ms == 5000 && c.frame_ms == 20);
    CHECK(ac_conf_parse(&c, "peek=off", 8) == 0 && !c.peek);
    CHECK(ac_conf_parse(&c, "peek=yes", 8) == 1 && !c.peek); /* invalid keeps previous */

    const char *bad = "order=9\nplane=graph0\naspect=21:9\npeek_ms=-1\nrelease=x\n"
                      "stale_ms=10\nframe_ms=5\nunknown=1\nnoequals\nplane=osd2";
    CHECK(ac_conf_parse(&c, bad, strlen(bad)) == 9);
    CHECK(c.order == 0 && c.plane == 2 && c.aspect_4_3 && c.stale_ms == 5000);
    CHECK(ac_conf_parse(&c, "plane=auto", 10) == 0 && c.plane == AC_PLANE_AUTO);
    CHECK(ac_conf_parse(&c, "order=12345678901", 17) == 1 && c.order == 0);

    /* /dev/input is wanted only with peek on, peek_ms>0 and analog selected */
    struct ac_conf pc;
    ac_conf_default(&pc);
    CHECK(!ac_input_wanted(&pc, true));   /* peek off by default */
    pc.peek = true;
    CHECK(ac_input_wanted(&pc, true));
    CHECK(!ac_input_wanted(&pc, false));  /* idle: never */
    pc.peek_ms = 0;
    CHECK(!ac_input_wanted(&pc, true));
}

static void test_decide(void)
{
    struct ac_inputs in = {true, true, true, 100, 50000, 0, 3000};
    CHECK(ac_decide(&in) == AC_VIEW_CANVAS);
    in.canvas_age_ms = 3001;
    CHECK(ac_decide(&in) == AC_VIEW_PLACEHOLDER);
    in.canvas_age_ms = -500;
    CHECK(ac_decide(&in) == AC_VIEW_CANVAS);
    in.canvas_age_ms = -5000;
    CHECK(ac_decide(&in) == AC_VIEW_PLACEHOLDER);
    in.canvas_age_ms = 0;
    in.canvas_valid = false;
    CHECK(ac_decide(&in) == AC_VIEW_PLACEHOLDER);
    in.canvas_valid = true;
    in.peek_until_ms = 50001;
    CHECK(ac_decide(&in) == AC_VIEW_PEEK);
    in.peek_until_ms = 50000;
    CHECK(ac_decide(&in) == AC_VIEW_CANVAS);
    in.analog_on = false;
    CHECK(ac_decide(&in) == AC_VIEW_OFF);
    in.analog_on = true;
    in.enabled = false;
    in.peek_until_ms = 90000;
    CHECK(ac_decide(&in) == AC_VIEW_OFF);
    CHECK(!strcmp(ac_view_name(AC_VIEW_PEEK), "peek"));

    struct ac_file_id none = {false, 0, 0, 0};
    struct ac_file_id boot = {true, 42, 1000, 5};
    struct ac_file_id same = boot;
    struct ac_file_id touched = {true, 42, 1000, 6};
    struct ac_file_id recreated = {true, 43, 1000, 5};
    CHECK(!ac_selection_current(&none, &none));
    CHECK(ac_selection_current(&none, &same));        /* created after start */
    CHECK(!ac_selection_current(&boot, &same));       /* left from previous boot */
    CHECK(ac_selection_current(&boot, &touched));
    CHECK(ac_selection_current(&boot, &recreated));
    CHECK(!ac_selection_current(&boot, &none));
}

static void test_input_and_pixels(void)
{
    CHECK(ac_input_name_wanted("gpio_keys") && ac_input_name_wanted("ext_touch"));
    CHECK(!ac_input_name_wanted("gpio_keys2") && !ac_input_name_wanted(NULL));
    CHECK(ac_input_is_press(1, 158, 1) && ac_input_is_press(1, 330, 1));
    CHECK(!ac_input_is_press(1, 158, 0) && !ac_input_is_press(1, 158, 2));
    CHECK(!ac_input_is_press(3, 0, 1));

    make_canvas(1);
    size_t stride = AC_PANEL_W * 4u + 256u; /* padded stride */
    uint8_t *fb = calloc(AC_PANEL_H, stride);
    ac_upscale3x(g_canvas.pixels, fb, stride);
    uint32_t *row0 = (uint32_t *)(void *)fb;
    uint32_t *row2 = (uint32_t *)(void *)(fb + 2 * stride);
    uint32_t *rowl = (uint32_t *)(void *)(fb + (AC_PANEL_H - 1) * stride);
    CHECK(row0[0] == g_canvas.pixels[0] && row0[2] == g_canvas.pixels[0]);
    CHECK(row0[3] == g_canvas.pixels[1] && row2[5] == g_canvas.pixels[1]);
    CHECK(rowl[AC_PANEL_W - 1] == g_canvas.pixels[AC_CANVAS_W * AC_CANVAS_H - 1]);
    CHECK(row0[AC_PANEL_W] == 0u); /* padding untouched */
    free(fb);

    uint32_t *ph = malloc(AC_CANVAS_W * AC_CANVAS_H * 4u);
    ac_fill_placeholder(ph);
    CHECK(ph[0] == AC_PLACEHOLDER_ACCENT && ph[10 * AC_CANVAS_W + 10] == AC_PLACEHOLDER_BG);
    CHECK(ph[180 * AC_CANVAS_W + 320] == AC_PLACEHOLDER_ACCENT);
    free(ph);
}

static void test_gate_helpers(void)
{
    /* GNU build-id note: namesz=4, descsz=16, type=3, "GNU\0", id */
    unsigned char note[32];
    uint32_t hdr[3] = {4, 16, 3};
    memcpy(note, hdr, 12);
    memcpy(note + 12, "GNU", 4);
    memcpy(note + 16, AC_HAL_BUILD_ID, 16);
    CHECK(ac_note_has_build_id(note, sizeof(note), AC_HAL_BUILD_ID));
    unsigned char other[16];
    memcpy(other, AC_HAL_BUILD_ID, 16);
    other[15] ^= 1;
    CHECK(!ac_note_has_build_id(note, sizeof(note), other));
    CHECK(!ac_note_has_build_id(note, sizeof(note) - 4, AC_HAL_BUILD_ID));
    unsigned char two[64];
    memcpy(two, note, 32);
    memcpy(two + 32, note, 32);
    CHECK(!ac_note_has_build_id(two, sizeof(two), AC_HAL_BUILD_ID)); /* duplicate */
    CHECK(AC_HAL_BUILD_ID[0] == 0x44 && AC_HAL_BUILD_ID[15] == 0x3b);
    /* libdisp_eng.so 3bcbbf26b01a84d0202b0c8871b002f7; JUMP_SLOT in RELRO
     * 0x1fc20..0x20000 (llvm-readelf, Paso 7) */
    static const unsigned char de_id[16] = {0x3b, 0xcb, 0xbf, 0x26, 0xb0, 0x1a, 0x84, 0xd0,
                                            0x20, 0x2b, 0x0c, 0x88, 0x71, 0xb0, 0x02, 0xf7};
    CHECK(memcmp(AC_DISP_ENG_BUILD_ID, de_id, 16) == 0);
    CHECK(AC_DISP_ENG_PUSH_GOT >= 0x1fc20u && AC_DISP_ENG_PUSH_GOT + 8u <= 0x20000u);
    CHECK(AC_DISP_ENG_PUSH_GOT % 8u == 0u);
    CHECK(AC_HAL_PUSH_FRAME_VA == 0x1fd3cu && AC_HAL_MEM_MAP_VA == 0x21c78u &&
          AC_HAL_MEM_SYNC_VA == 0x21de0u);

    /* Encodings match llvm-objdump of libduml_hal.so 1600 (see bitácora). */
    CHECK(ac_insn_mov_w1(0xc4204400u) == 0x52888001u);   /* 01 80 88 52 @0x77b7c */
    CHECK(ac_insn_mov_w1(0xc4204473u) == 0x52888e61u);   /* 61 8e 88 52 @0x7af10 */
    CHECK(ac_insn_mov_w1(0xc4204476u) == 0x52888ec1u);   /* c1 8e 88 52 @0x7b0c8 */
    CHECK(ac_insn_movk_w1_hi(0xc4204462u) == 0x72b88401u); /* 01 84 b8 72 */

    /* Every request the backend issues is probed, and the table uses the
     * backend's own constants. */
    static const uint32_t used[] = {
        DJI_DISP_IOC_INIT, DJI_DISP_IOC_CLOSE, DJI_DISP_IOC_GET_FEATURE,
        DJI_DISP_IOC_VOP_INIT, DJI_DISP_IOC_VOP_CLOSE, DJI_DISP_IOC_VOP_GET_VSYNC,
        DJI_DISP_IOC_OVL_ACQUIRE, DJI_DISP_IOC_OVL_RELEASE, DJI_DISP_IOC_OVL_PUSH_FRAME,
        DJI_DISP_IOC_OVL_POP_FRAME, DJI_DISP_IOC_OVL_SET_CROP,
        DJI_DISP_IOC_OVL_SET_BLENDING, DJI_DISP_IOC_OVL_SET_SCALE,
    };
    CHECK(sizeof(used) / sizeof(used[0]) == AC_HAL_PROBE_COUNT);
    for (size_t i = 0; i < sizeof(used) / sizeof(used[0]); i++) {
        int found = 0;
        for (size_t j = 0; j < AC_HAL_PROBE_COUNT; j++)
            found += AC_HAL_PROBES[j].req == used[i];
        CHECK(found == 1);
    }
    for (size_t j = 0; j < AC_HAL_PROBE_COUNT; j++)
        CHECK(AC_HAL_PROBES[j].va >= 0x77b14u && AC_HAL_PROBES[j].va < 0x7d450u);
}

/* ------------------------------------------------------------------------- */
/* Engine against the mock kernel                                             */
/* ------------------------------------------------------------------------- */

static void check_clean_teardown(const struct mock *m)
{
    CHECK(m->open_fds == 0);
    CHECK(m->ion_allocs == m->ion_frees);
    CHECK(m->mmaps == m->munmaps);
}

static void check_no_forbidden(const struct mock *m)
{
    for (int i = 0; i < m->n_log; i++) {
        uint32_t r = m->log[i].req;
        CHECK(r != 0xc4204421u && r != 0xc4204430u && r != 0xc4204431u);
        /* never touches the stock GUI planes */
        if (r == DJI_DISP_IOC_OVL_ACQUIRE || r == DJI_DISP_IOC_OVL_SET_BLENDING ||
            r == DJI_DISP_IOC_OVL_PUSH_FRAME || r == DJI_DISP_IOC_OVL_RELEASE)
            CHECK(m->log[i].plane != DJI_VOP_PLANE_GRAPH0 &&
                  m->log[i].plane != DJI_VOP_PLANE_GRAPH1);
    }
}

static void test_engine_scaler_path(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);

    /* analog selected, no canvas yet: placeholder */
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->open && e->shown && !e->upscale && e->placeholder_on_plane);
    CHECK(e->vop.plane_id == DJI_VOP_PLANE_VIDEO0);
    const struct rec *sc = last_req(m, DJI_DISP_IOC_OVL_SET_SCALE);
    CHECK(sc && sc->a == 1 && sc->b == 1920 && sc->c == 1080);
    /* open enables, engine hides, pushes, then shows: hidden before first push */
    int acq = index_of(m, DJI_DISP_IOC_OVL_ACQUIRE, 0);
    int b1 = index_of(m, DJI_DISP_IOC_OVL_SET_BLENDING, acq);
    int b2 = index_of(m, DJI_DISP_IOC_OVL_SET_BLENDING, b1 + 1);
    int push = index_of(m, DJI_DISP_IOC_OVL_PUSH_FRAME, 0);
    int b3 = index_of(m, DJI_DISP_IOC_OVL_SET_BLENDING, push);
    CHECK(acq >= 0 && b1 > acq && b2 > b1 && push > b2 && b3 > push);
    CHECK(m->log[b2].a == 0 && m->log[b3].a == 1);
    CHECK(m->log[b3].b == 3 && m->log[b3].c == 255); /* order 3, opaque */
    const struct rec *pf = last_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME);
    CHECK(pf && pf->a == 640 && pf->b == 360 && pf->c == DJI_VOP_KAPI_ARGB8888);

    /* fresh canvas replaces the placeholder; same seq is not re-pushed */
    make_canvas(7);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 10, 2) == true);
    CHECK(!e->placeholder_on_plane && e->last_seq == 7);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 20, 3) == false);
    g_canvas.hdr.seq = 8;
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 30, 4) == true);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME) == 3);
    CHECK(e->frames == 3);

    /* first pixel of the pushed canvas reached the ION buffer */
    uint32_t prev = (e->vop.next_slot + e->vop.ring_count - 1) % e->vop.ring_count;
    CHECK(rd32(e->vop.ring[prev].vaddr, e->vop.planes[0].offset) == g_canvas.pixels[0]);

    /* peek hides without releasing, and shows again without a new push */
    int releases = count_req(m, DJI_DISP_IOC_OVL_RELEASE);
    CHECK(ac_engine_apply(e, AC_VIEW_PEEK, NULL, 40, 5) == false);
    CHECK(e->open && !e->shown);
    CHECK(last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING)->a == 0);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 50, 6) == false);
    CHECK(e->shown && last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING)->a == 1);
    CHECK(last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING)->c == 255);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_RELEASE) == releases);

    /* stale canvas: placeholder goes back on the plane once */
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 60, 7) == true);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 70, 8) == false);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 80, 9) == true); /* same seq, but placeholder shown */

    /* analog-on removed: full release back to stock */
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 90, 10) == false);
    CHECK(!e->open && !e->shown);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_RELEASE) == releases + 1);
    CHECK(count_req(m, DJI_DISP_IOC_VOP_CLOSE) == 1 && count_req(m, DJI_DISP_IOC_CLOSE) == 1);
    check_clean_teardown(m);
    check_no_forbidden(m);
    CHECK(strstr(g_last_log, "plane: released") != NULL);

    /* OFF again is idempotent */
    int n = m->n_log;
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 100, 11) == false);
    CHECK(m->n_log == n);
    free(e);
    free(m);
}

static void test_engine_upscale_path(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->busy_planes = 1u << DJI_VOP_PLANE_VIDEO0; /* held by the media server */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);

    make_canvas(3);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 0, 1) == true);
    CHECK(e->open && e->upscale && e->vop.plane_id == DJI_VOP_PLANE_OSD0);
    CHECK(e->vop.src_w == 1920 && e->vop.src_h == 1080);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_SET_SCALE) == 0);
    const struct rec *pf = last_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME);
    CHECK(pf && pf->a == 1920 && pf->b == 1080 && pf->c == DJI_VOP_KAPI_ARGB8888);
    const uint8_t *buf = (const uint8_t *)e->vop.ring[0].vaddr + e->vop.planes[0].offset;
    uint32_t stride = e->vop.planes[0].stride;
    CHECK(rd32(buf, 0) == g_canvas.pixels[0]);
    CHECK(rd32(buf, 2u * stride + 8u) == g_canvas.pixels[0]);
    CHECK(rd32(buf, 3u * stride + 12u) == g_canvas.pixels[AC_CANVAS_W + 1]);
    CHECK(rd32(buf, (size_t)1079u * stride + 1919u * 4u) ==
          g_canvas.pixels[AC_CANVAS_W * AC_CANVAS_H - 1]);
    /* the first open (640x360) was closed before the full-panel reopen */
    CHECK(count_req(m, DJI_DISP_IOC_OVL_RELEASE) == 1);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_ACQUIRE) >= 3); /* VIDEO0 busy, OSD0, OSD0 */

    ac_engine_close(e, "test");
    check_clean_teardown(m);
    check_no_forbidden(m);
    free(e);
    free(m);
}

static void test_engine_open_failure_and_hide(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->busy_planes = 0x1fu; /* VIDEO0 and OSD0..3 all busy */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 1000, 1) == false);
    CHECK(!e->open && e->retry_at_ms == 1000 + AC_OPEN_RETRY_MS);
    CHECK(strstr(g_last_log, "open failed") != NULL && e->open_failures == 1);
    check_clean_teardown(m);
    int n = m->n_log;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 2000, 2) == false);
    CHECK(m->n_log == n); /* backoff: no syscalls */
    m->busy_planes = 0;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 3000, 3) == true);
    CHECK(e->open && e->shown);

    /* release=hide keeps the plane on analog-on removal */
    /* first attempt: 5 candidates x 2 passes busy; second attempt: VIDEO0 */
    CHECK(count_req(m, DJI_DISP_IOC_OVL_ACQUIRE) == 11);
    e->conf.release_hide = true;
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 3100, 4) == false);
    CHECK(e->open && !e->shown);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_RELEASE) == 0);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 3200, 5) == false);
    CHECK(e->shown && count_req(m, DJI_DISP_IOC_OVL_ACQUIRE) == 11);

    ac_engine_close(e, "test");
    check_clean_teardown(m);
    check_no_forbidden(m);
    free(e);
    free(m);
}

static void test_engine_conf_plane_and_order(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->caps[1] = DJI_VOP_CAP_SCALE;
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    const char *conf = "plane=osd1\norder=0\naspect=4:3\n";
    CHECK(ac_conf_parse(&e->conf, conf, strlen(conf)) == 0);

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->vop.plane_id == DJI_VOP_PLANE_OSD1 && !e->upscale);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_ACQUIRE) == 1);
    const struct rec *sc = last_req(m, DJI_DISP_IOC_OVL_SET_SCALE);
    CHECK(sc && sc->b == 1440 && sc->c == 1080);
    const struct rec *bl = last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING);
    CHECK(bl && bl->a == 1 && bl->b == 0);
    CHECK(e->vop.dst_x == 240);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

/* Stage B on G3: dji_vop_open returned -22. These cases cover the tolerant
 * probe and the per-step "vop:" diagnostics written to the mod log. */
static void test_engine_scale_rejected(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->scale_einval = 1;                     /* VIDEO0 claims a scaler, kernel says no */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->open && e->upscale && e->vop.plane_id == DJI_VOP_PLANE_VIDEO0);
    CHECK(e->vop.src_w == AC_PANEL_W && e->vop.src_h == AC_PANEL_H);
    CHECK(log_count("vop: disp_init detail=-1 rc=0") >= 1);
    CHECK(log_count("vop: vop_init detail=0 rc=0") >= 1);
    CHECK(log_count("vop: acquire detail=4 rc=0") >= 1);
    CHECK(log_count("vop: set_scale detail=4 rc=-22") >= 1);
    CHECK(log_count("vop: set_blending detail=3 rc=0") >= 1);
    CHECK(log_count("plane: acquired VIDEO0") == 1);
    CHECK(log_count("open failed") == 0);
    const struct rec *pf = last_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME);
    CHECK(pf && pf->a == 1920 && pf->b == 1080);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    check_no_forbidden(m);
    free(e);
    free(m);
}

static void test_engine_feature_down(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->feature_einval = 1;                   /* enumeration unavailable */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->open && e->upscale && e->vop.plane_id == DJI_VOP_PLANE_VIDEO0);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_SET_SCALE) == 0); /* never assumes a scaler */
    CHECK(log_count("vop: get_feature detail=-1 rc=-22") >= 1);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_explicit_and_busy(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->planes_bitmap = 0x10u;                /* feature bitmap lists only VIDEO0 */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);

    /* plane=osd2 is tried even though the bitmap omits it */
    CHECK(ac_conf_parse(&e->conf, "plane=osd2", 10) == 0);
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->open && e->vop.plane_id == DJI_VOP_PLANE_OSD2 && e->upscale);
    CHECK(log_count("vop: acquire detail=2 rc=0") >= 1);
    CHECK(log_count("plane: acquired OSD2") == 1);
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 100, 2) == false);
    check_clean_teardown(m);

    /* plane=auto with VIDEO0 busy: unlisted OSD planes are skipped -> EBUSY */
    m->busy_planes = 1u << DJI_VOP_PLANE_VIDEO0;
    e->conf.plane = AC_PLANE_AUTO;
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 200, 3) == false);
    CHECK(!e->open);
    CHECK(log_count("vop: acquire detail=4 rc=-16") >= 1);
    CHECK(log_count("open failed rc=-16") == 1);
    CHECK(log_count("vop: acquire detail=0") == 0);
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_diag_budget(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->busy_planes = 0x1fu;                  /* every candidate busy */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    /* each failed open: disp_init + get_feature + vop_init + 10 acquires */
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == false);
    CHECK(log_count("vop: ") == 13);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 2000, 2) == false);
    CHECK(log_count("vop: ") == 26);
    /* backoff: the 3rd attempt is due at 2000 + 4000 ms, not at 4000 */
    int n_before = m->n_log;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 4000, 3) == false);
    CHECK(m->n_log == n_before && log_count("vop: ") == 26);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 6000, 4) == false);
    CHECK(log_count("vop: ") == AC_DIAG_BUDGET); /* bounded */
    /* a new selection (off -> placeholder) re-arms the budget */
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 7000, 5) == false);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 8000, 6) == false);
    CHECK(log_count("vop: ") == AC_DIAG_BUDGET + 13);
    check_clean_teardown(m);
    free(e);
    free(m);
}

/* Stage B on G3 (Paso 6): the kernel accepts plane 4 but rejects order 3. */
static void test_order_candidates(void)
{
    struct ac_conf c;
    int cand[AC_ORDER_MAX_CANDIDATES];
    ac_conf_default(&c);
    CHECK(!c.order_explicit && c.order == 3);
    int n = ac_order_candidates(&c, cand);
    CHECK(n == 7);
    CHECK(cand[0] == 3 && cand[1] == 8 && cand[2] == 7 && cand[3] == 6 &&
          cand[4] == 5 && cand[5] == 4 && cand[6] == 0);
    for (int i = 0; i < n; i++)
        CHECK(cand[i] != 1 && cand[i] != 2); /* GRAPH1/GRAPH0 never automatic */
    CHECK(ac_conf_parse(&c, "order=2", 7) == 0 && c.order_explicit && c.order == 2);
    n = ac_order_candidates(&c, cand);
    CHECK(n == 1 && cand[0] == 2);
    struct ac_conf d;
    ac_conf_default(&d);
    d.order = 3;
    CHECK(!ac_conf_equal(&c, &d));
    d.order = 2;
    d.order_explicit = true;
    CHECK(ac_conf_equal(&c, &d));
}

/* Mirrors the HW log: GET_FEATURE 240 (planes 4..7), VIDEO0 without scaler,
 * every order but 0 rejected. */
static struct mock *hw_like_mock(dji_vop_ops_t *ops, uint32_t reject)
{
    struct mock *m = mock_new(ops);
    m->planes_bitmap = 0xf0u;
    m->caps[4] = 0u;
    m->blend_reject_orders = reject;
    return m;
}

static void test_engine_order_fallback_to_zero(void)
{
    dji_vop_ops_t ops;
    struct mock *m = hw_like_mock(&ops, 0x1feu); /* orders 1..8 rejected */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->open && e->shown && e->vop.plane_id == DJI_VOP_PLANE_VIDEO0 && e->upscale);
    CHECK(e->vop.z_order == 0 && e->order_from == 3);
    CHECK(log_count("vop: set_blending detail=3 rc=-22") >= 1);
    CHECK(log_count("vop: set_blending detail=8 rc=-22") == 1);
    CHECK(log_count("vop: set_blending detail=4 rc=-22") == 1);
    CHECK(log_count("vop: set_blending detail=0 rc=0") == 1);
    CHECK(log_count("vop: set_blending detail=1 ") == 0);
    CHECK(log_count("vop: set_blending detail=2 ") == 0);
    CHECK(log_count("plane: acquired VIDEO0 fmt=ARGB8888 scaler=0 upscale=1 order=0 "
                    "(fallback from 3) dst=1920x1080@0,0") == 1);
    /* hide/show use the accepted order */
    const struct rec *bl = last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING);
    CHECK(bl && bl->a == 1 && bl->b == 0 && bl->c == 255);
    CHECK(ac_engine_apply(e, AC_VIEW_PEEK, NULL, 10, 2) == false);
    bl = last_req(m, DJI_DISP_IOC_OVL_SET_BLENDING);
    CHECK(bl && bl->a == 0 && bl->b == 0 && !e->shown);
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 20, 3) == false);
    check_clean_teardown(m);
    check_no_forbidden(m);
    free(e);
    free(m);
}

static void test_engine_order_prefers_above_gui(void)
{
    dji_vop_ops_t ops;
    /* 3, 8, 7, 6 rejected; 5 accepted before 4 and 0 are tried */
    struct mock *m = hw_like_mock(&ops, (1u << 3) | (1u << 8) | (1u << 7) | (1u << 6));
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == true);
    CHECK(e->vop.z_order == 5 && e->order_from == 3);
    CHECK(log_count("vop: set_blending detail=5 rc=0") == 1);
    CHECK(log_count("vop: set_blending detail=4 ") == 0);
    CHECK(log_count("vop: set_blending detail=0 ") == 0);
    CHECK(log_count("order=5 (fallback from 3)") == 1);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_no_order_accepted(void)
{
    dji_vop_ops_t ops;
    struct mock *m = hw_like_mock(&ops, 0x1ffu); /* every order rejected */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == false);
    CHECK(!e->open && e->inert);
    CHECK(log_count("plane: no Z-order accepted (tried 3,8,7,6,5,4,0)") == 1);
    CHECK(log_count("compositor inert until analog-on is re-created") == 1);
    check_clean_teardown(m);
    /* inert: no syscalls, no retry loop, however long analog stays selected */
    int n = m->n_log;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 2000, 2) == false);
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 600000, 3) == false);
    CHECK(m->n_log == n);
    /* re-creating analog-on (view OFF, then a new selection) re-arms it */
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 600100, 4) == false);
    CHECK(!e->inert);
    m->blend_reject_orders = 0x1feu;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 600200, 5) == true);
    CHECK(e->open && e->vop.z_order == 0);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_order_explicit(void)
{
    dji_vop_ops_t ops;
    struct mock *m = hw_like_mock(&ops, 0x1feu); /* only 0 accepted */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);

    /* explicit order=3: no fallback even though 0 would be accepted */
    CHECK(ac_conf_parse(&e->conf, "order=3", 7) == 0 && e->conf.order_explicit);
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1) == false);
    CHECK(!e->open && e->inert);
    CHECK(log_count("plane: order=3 rejected rc=-22 (explicit in conf, no fallback)") == 1);
    CHECK(log_count("vop: set_blending detail=0 ") == 0);
    check_clean_teardown(m);

    /* explicit order=0: accepted directly, no fallback note */
    CHECK(ac_engine_apply(e, AC_VIEW_OFF, NULL, 100, 2) == false);
    CHECK(ac_conf_parse(&e->conf, "order=0", 7) == 0);
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 200, 3) == true);
    CHECK(e->open && e->vop.z_order == 0 && e->order_from == -1);
    CHECK(log_count("order=0 dst=") == 1 && log_count("fallback from") == 0);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_backoff_and_give_up(void)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->busy_planes = 0x1fu;                  /* generic, non-deterministic failure */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    log_reset();

    /* attempts at 0, +2 s, +4 s, +8 s, +16 s, +30 s (capped): 6 then inert */
    static const uint64_t due[] = {0, 2000, 6000, 14000, 30000, 60000};
    for (size_t i = 0; i < 6; i++) {
        if (i > 0) {
            int n = m->n_log;
            CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, due[i] - 1, 1) == false);
            CHECK(m->n_log == n);            /* not yet due */
        }
        CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, due[i], 1) == false);
    }
    CHECK(e->inert && e->sel_failures == AC_OPEN_MAX_ATTEMPTS);
    CHECK(count_req(m, DJI_DISP_IOC_OVL_ACQUIRE) == 6 * 10);
    CHECK(log_count("retry in 2000 ms") == 1 && log_count("retry in 4000 ms") == 1);
    CHECK(log_count("retry in 16000 ms") == 1 && log_count("retry in 30000 ms") == 1);
    CHECK(log_count("giving up after 6 attempts") == 1);
    int n = m->n_log;
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 10000000, 2) == false);
    CHECK(m->n_log == n);
    check_clean_teardown(m);
    free(e);
    free(m);
}

/* ---- gui mode (Paso 7): draw into the GUI frame pushed to GRAPH0 -------- */

static struct { void *inst; uint32_t plane; void *fb; int calls; } g_push;
static int fake_push(void *inst, uint32_t plane, void *fb)
{
    g_push.inst = inst; g_push.plane = plane; g_push.fb = fb; g_push.calls++;
    return 77;
}
static int g_map_calls;
static void *g_map_va;
static int fake_map(void *mb, void **out)
{
    (void)mb; g_map_calls++; *out = g_map_va; return g_map_va ? 0 : -1;
}
static int g_sync_calls;
static uint32_t g_sync_flags;
static int fake_sync(void *mb, uint32_t flags)
{
    (void)mb; g_sync_calls++; g_sync_flags = flags; return 0;
}

struct fake_frame {
    uint8_t fb[0x330];
    uint8_t mb[0x60];
    uint8_t *pixels;     /* 1080 rows of `stride` bytes */
    uint32_t stride;
};

static void frame_setup(struct fake_frame *f, uint32_t stride, bool mapped, uint32_t mb_flags)
{
    memset(f->fb, 0, sizeof(f->fb));
    memset(f->mb, 0, sizeof(f->mb));
    f->stride = stride;
    f->pixels = calloc(AC_PANEL_H, stride);
    void *mbp = f->mb;
    memcpy(f->fb + AC_FB_MEM_BUF, &mbp, sizeof(mbp));
    wr32(f->fb, AC_FB_PIX_FMT, AC_DUSS_ARGB8_I32);
    wr32(f->fb, AC_FB_WIDTH, 1920);
    wr32(f->fb, AC_FB_HEIGHT, 1080);
    wr32(f->fb, AC_FB_P0_STRIDE, stride);
    wr32(f->fb, AC_FB_P0_OFFSET, 0);
    wr32(f->fb, AC_FB_PLANE_COUNT, 1);
    wr32(f->mb, AC_MB_FLAGS, mb_flags);
    void *va = mapped ? f->pixels : NULL;
    memcpy(f->mb + AC_MB_VADDR, &va, sizeof(va));
}

static uint32_t px_at(const struct fake_frame *f, uint32_t x, uint32_t y)
{
    return rd32(f->pixels, (size_t)y * f->stride + (size_t)x * 4u);
}

static size_t count_nonzero(const struct fake_frame *f)
{
    size_t n = 0;
    for (size_t i = 0; i < (size_t)AC_PANEL_H * f->stride; i++) n += f->pixels[i] != 0;
    return n;
}

static void test_gui_conf_and_frame(void)
{
    struct ac_conf c;
    ac_conf_default(&c);
    CHECK(c.mode == AC_MODE_GUI && c.layout == AC_LAYOUT_WINDOW);
    const char *t = "mode=plane\nlayout=full\n";
    CHECK(ac_conf_parse(&c, t, strlen(t)) == 0 && c.mode == AC_MODE_PLANE && c.layout == AC_LAYOUT_FULL);
    CHECK(ac_conf_parse(&c, "mode=vop\nlayout=big", 19) == 2 && c.mode == AC_MODE_PLANE);
    struct ac_conf d;
    ac_conf_default(&d);
    CHECK(!ac_conf_equal(&c, &d));

    struct ac_frame_info fi = {AC_DUSS_ARGB8_I32, 1920, 1080, 7680, 0, 1};
    CHECK(ac_frame_drawable(&fi));
    fi.pix_fmt = 2;          CHECK(!ac_frame_drawable(&fi)); fi.pix_fmt = AC_DUSS_ARGB8_I32;
    fi.width = 1280;         CHECK(!ac_frame_drawable(&fi)); fi.width = 1920;
    fi.plane_count = 2;      CHECK(!ac_frame_drawable(&fi)); fi.plane_count = 1;
    fi.stride = 7676;        CHECK(!ac_frame_drawable(&fi)); fi.stride = 8192;
    CHECK(ac_frame_drawable(&fi));
}

static void test_gui_blit_geometry(void)
{
    make_canvas(1);
    struct fake_frame f;
    frame_setup(&f, 8192, true, 0);
    ac_blit_canvas(g_canvas.pixels, f.pixels, f.stride, AC_LAYOUT_WINDOW);
    CHECK(px_at(&f, 320, 180) == g_canvas.pixels[0]);
    CHECK(px_at(&f, 321, 181) == g_canvas.pixels[0]);
    CHECK(px_at(&f, 322, 180) == g_canvas.pixels[1]);
    CHECK(px_at(&f, 320 + 1279, 180 + 719) == g_canvas.pixels[AC_CANVAS_W * AC_CANVAS_H - 1]);
    CHECK(px_at(&f, 318, 178) == AC_PLACEHOLDER_ACCENT);   /* frame corner */
    CHECK(px_at(&f, 1601, 901) == AC_PLACEHOLDER_ACCENT);
    CHECK(px_at(&f, 317, 500) == 0 && px_at(&f, 1602, 500) == 0); /* GUI untouched */
    CHECK(px_at(&f, 900, 177) == 0 && px_at(&f, 900, 902) == 0);
    CHECK(px_at(&f, 0, 0) == 0 && px_at(&f, 1919, 1079) == 0);
    CHECK(rd32(f.pixels, 7680) == 0);                       /* stride padding */
    free(f.pixels);

    frame_setup(&f, 7680, true, 0);
    ac_blit_canvas(g_canvas.pixels, f.pixels, f.stride, AC_LAYOUT_FULL);
    CHECK(px_at(&f, 0, 0) == g_canvas.pixels[0] && px_at(&f, 2, 2) == g_canvas.pixels[0]);
    CHECK(px_at(&f, 1919, 1079) == g_canvas.pixels[AC_CANVAS_W * AC_CANVAS_H - 1]);
    free(f.pixels);
}

static void test_gui_triple_buffer(void)
{
    struct ac_gui *g = malloc(sizeof(*g));
    ac_gui_init(g, fake_push, NULL, NULL);
    static uint32_t a[AC_CANVAS_W * AC_CANVAS_H], b[AC_CANVAS_W * AC_CANVAS_H],
                    c[AC_CANVAS_W * AC_CANVAS_H];
    for (size_t i = 0; i < AC_CANVAS_W * AC_CANVAS_H; i++) { a[i] = 0xA; b[i] = 0xB; c[i] = 0xC; }
    CHECK(ac_gui_pin(g) == -1);
    atomic_store(&g->reading, -1);
    ac_gui_publish(g, a);
    int sa = atomic_load(&g->ready);
    CHECK(sa >= 0 && g->slots[sa][0] == 0xA);
    CHECK(ac_gui_pin(g) == sa);              /* hook reads A */
    ac_gui_publish(g, b);                    /* worker must not touch A */
    int sb = atomic_load(&g->ready);
    CHECK(sb != sa && g->slots[sa][0] == 0xA && g->slots[sb][0] == 0xB);
    ac_gui_publish(g, c);                    /* still reading A; ready is B */
    int sc = atomic_load(&g->ready);
    CHECK(sc != sa && sc != sb && g->slots[sa][0] == 0xA && g->slots[sc][0] == 0xC);
    CHECK(g->slots[sb][0] == 0xB);
    atomic_store(&g->reading, -1);
    free(g);
}

static void test_gui_on_push(void)
{
    struct ac_gui *g = malloc(sizeof(*g));
    ac_gui_init(g, fake_push, NULL, fake_sync);
    struct fake_frame f;
    frame_setup(&f, 7680, true, 0);
    memset(&g_push, 0, sizeof(g_push));

    /* inactive: pure pass-through */
    CHECK(ac_gui_on_push(g, (void *)0x11, 5, f.fb) == 77);
    CHECK(g_push.calls == 1 && g_push.inst == (void *)0x11 && g_push.plane == 5 && g_push.fb == f.fb);
    CHECK(count_nonzero(&f) == 0 && atomic_load(&g->pushes) == 1 && atomic_load(&g->draws) == 0);

    /* active but nothing published yet: no draw */
    ac_gui_set_active(g, true, AC_LAYOUT_WINDOW);
    CHECK(ac_gui_on_push(g, (void *)0x11, 5, f.fb) == 77);
    CHECK(count_nonzero(&f) == 0 && atomic_load(&g->draws) == 0);
    CHECK(atomic_load(&g->reading) == -1);

    /* placeholder published: drawn, then forwarded */
    uint32_t *ph = malloc(AC_CANVAS_W * AC_CANVAS_H * 4u);
    ac_fill_placeholder(ph);
    ac_gui_publish(g, ph);
    CHECK(ac_gui_on_push(g, (void *)0x11, 5, f.fb) == 77);
    CHECK(atomic_load(&g->draws) == 1 && px_at(&f, 320, 180) == AC_PLACEHOLDER_ACCENT);
    CHECK(px_at(&f, 340, 200) == AC_PLACEHOLDER_BG && px_at(&f, 0, 0) == 0);
    CHECK(g_push.calls == 3 && g_push.fb == f.fb && g_sync_calls == 0); /* uncached */
    CHECK(atomic_load(&g->reading) == -1);

    /* other planes (GRAPH1 = 6, VIDEO0 = 4) are never touched */
    struct fake_frame o;
    frame_setup(&o, 7680, true, 0);
    CHECK(ac_gui_on_push(g, (void *)0x22, 6, o.fb) == 77 && count_nonzero(&o) == 0);
    CHECK(ac_gui_on_push(g, (void *)0x22, 4, o.fb) == 77 && count_nonzero(&o) == 0);
    CHECK(g_push.plane == 4 && atomic_load(&g->draws) == 1);

    /* wrong format on GRAPH0: skipped and recorded */
    wr32(o.fb, AC_FB_WIDTH, 1280);
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77 && count_nonzero(&o) == 0);
    CHECK(atomic_load(&g->skip_format) == 1 && atomic_load(&g->last_w) == 1280);
    wr32(o.fb, AC_FB_WIDTH, 1920);

    /* cached frame: drawn and cleaned with flag 0x2 */
    wr32(o.mb, AC_MB_FLAGS, AC_MB_FLAG_CACHED);
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77);
    CHECK(count_nonzero(&o) > 0 && g_sync_calls == 1 && g_sync_flags == AC_MEM_SYNC_CLEAN);
    free(o.pixels);

    /* cached frame without a sync function: skipped */
    g->mem_sync = NULL;
    frame_setup(&o, 7680, true, AC_MB_FLAG_CACHED);
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77);
    CHECK(count_nonzero(&o) == 0 && atomic_load(&g->skip_nosync) == 1);
    free(o.pixels);
    g->mem_sync = fake_sync;

    /* frame without vaddr: mapped through mem_map when available */
    frame_setup(&o, 7680, false, 0);
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77);
    CHECK(count_nonzero(&o) == 0 && atomic_load(&g->skip_unmapped) == 1); /* no mem_map */
    g->mem_map = fake_map;
    g_map_va = o.pixels;
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77);
    CHECK(g_map_calls == 1 && count_nonzero(&o) > 0);
    g_map_va = NULL;
    memset(o.pixels, 0, (size_t)AC_PANEL_H * o.stride);
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, o.fb) == 77);
    CHECK(count_nonzero(&o) == 0 && atomic_load(&g->skip_unmapped) == 2);
    free(o.pixels);

    /* NULL frame on GRAPH0: forwarded, nothing drawn */
    CHECK(ac_gui_on_push(g, (void *)0x22, 5, NULL) == 77);

    /* full layout covers the panel; deactivate restores pass-through */
    make_canvas(9);
    ac_gui_publish(g, g_canvas.pixels);
    ac_gui_set_active(g, true, AC_LAYOUT_FULL);
    memset(f.pixels, 0, (size_t)AC_PANEL_H * f.stride);
    CHECK(ac_gui_on_push(g, (void *)0x11, 5, f.fb) == 77);
    CHECK(px_at(&f, 0, 0) == g_canvas.pixels[0] && px_at(&f, 1919, 1079) != 0);
    ac_gui_set_active(g, false, AC_LAYOUT_FULL);
    memset(f.pixels, 0, (size_t)AC_PANEL_H * f.stride);
    CHECK(ac_gui_on_push(g, (void *)0x11, 5, f.fb) == 77 && count_nonzero(&f) == 0);

    /* GOT swap only replaces the expected value */
    uintptr_t slot = 0x1000;
    CHECK(!ac_got_swap(&slot, 0x2000, 0x3000) && slot == 0x1000);
    CHECK(ac_got_swap(&slot, 0x1000, 0x3000) && slot == 0x3000);

    free(ph);
    free(f.pixels);
    free(g);
}

/* ---- plane-punch mode (Paso 8) ----------------------------------------- */

static void test_punch_conf(void)
{
    struct ac_conf c;
    ac_conf_default(&c);
    CHECK(c.mode == AC_MODE_GUI && c.vop_fmt == AC_VOPFMT_AUTO);
    CHECK(!ac_want_nv12(&c));                       /* gui: no plane */
    c.mode = AC_MODE_PLANE;
    CHECK(!ac_want_nv12(&c));                       /* plane auto -> ARGB (unchanged) */
    c.mode = AC_MODE_PLANE_PUNCH;
    CHECK(ac_want_nv12(&c));                        /* plane-punch auto -> NV12 */
    const char *t = "mode=plane-punch\nfmt=argb\n";
    CHECK(ac_conf_parse(&c, t, strlen(t)) == 0 && c.mode == AC_MODE_PLANE_PUNCH &&
          c.vop_fmt == AC_VOPFMT_ARGB);
    CHECK(!ac_want_nv12(&c));                       /* explicit argb overrides */
    CHECK(ac_conf_parse(&c, "fmt=nv12", 8) == 0 && c.vop_fmt == AC_VOPFMT_NV12);
    c.mode = AC_MODE_PLANE;
    CHECK(ac_want_nv12(&c));                        /* explicit nv12 on plane too */
    CHECK(ac_conf_parse(&c, "fmt=bad", 7) == 1 && c.vop_fmt == AC_VOPFMT_NV12);
    CHECK(ac_conf_parse(&c, "mode=vop", 8) == 1);   /* unknown mode rejected */
    struct ac_conf d;
    ac_conf_default(&d);
    CHECK(!ac_conf_equal(&c, &d));
}

static void test_nv12_3x_matches_reference(void)
{
    const size_t stride = 2048u, y_bytes = stride * AC_PANEL_H;
    const size_t total = y_bytes + stride * (AC_PANEL_H / 2u);
    uint8_t *reference = malloc(total + 2u);
    uint8_t *actual = malloc(total + 2u);
    uint32_t *argb = malloc(AC_PANEL_W * AC_PANEL_H * sizeof(*argb));

    /* Dense color transitions exercise all nine positions of each chroma
     * tile, including mixed colors across the last source row and column. */
    uint32_t rng = 0x15345713u;
    for (size_t i = 0; i < AC_CANVAS_W * AC_CANVAS_H; ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        g_canvas.pixels[i] = rng;
    }
    ac_upscale3x(g_canvas.pixels, (uint8_t *)argb, AC_PANEL_W * 4u);
    for (int swap = 0; swap <= 1; ++swap) {
        memset(reference, 0xa5, total + 2u);
        memset(actual, 0xa5, total + 2u);
        dji_vop_argb_to_nv12(argb, AC_PANEL_W, AC_PANEL_W, AC_PANEL_H,
                            reference + 1, stride, reference + 1 + y_bytes, stride, swap);
        ac_argb_to_nv12_3x(g_canvas.pixels, actual + 1, stride,
                         actual + 1 + y_bytes, stride, swap != 0);
        CHECK(memcmp(reference, actual, total + 2u) == 0);
    }
    free(argb);
    free(actual);
    free(reference);
}

static void test_argb_cached_rows_match_reference(void)
{
    const size_t stride = (AC_PANEL_W + 16u) * sizeof(uint32_t);
    const size_t bytes = stride * AC_PANEL_H;
    uint8_t *reference = malloc(bytes);
    uint8_t *actual = malloc(bytes);
    for (size_t i = 0; i < AC_CANVAS_W * AC_CANVAS_H; ++i)
        g_canvas.pixels[i] = 0x77665544u * (uint32_t)i;
    memset(reference, 0x5a, bytes);
    memset(actual, 0x5a, bytes);
    ac_upscale3x(g_canvas.pixels, reference, stride);
    ac_argb_upscale3x_cached_rows(g_canvas.pixels, actual, stride);
    CHECK(memcmp(reference, actual, bytes) == 0);
    free(actual);
    free(reference);
}

static void test_engine_nv12_plane(bool punch_mode)
{
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->caps[4] = 0u;                 /* VIDEO0 without scaler, like G3 */
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    e->conf.mode = punch_mode ? AC_MODE_PLANE_PUNCH : AC_MODE_PLANE;
    e->want_nv12 = true;
    e->clock_us = m_phase_clock;
    log_reset();
    CHECK(ac_engine_apply(e, AC_VIEW_PLACEHOLDER, NULL, 0, 1));
    CHECK(e->open && e->upscale && e->vop.plane_id == DJI_VOP_PLANE_VIDEO0);
    CHECK(e->vop.kapi_fmt == DJI_VOP_KAPI_NV12 && (e->nv12_scratch == NULL) == punch_mode);
    const struct rec *pf = last_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME);
    CHECK(pf && pf->a == 1920 && pf->b == 1080 && pf->c == DJI_VOP_KAPI_NV12);
    const int push_at = index_of(m, DJI_DISP_IOC_OVL_PUSH_FRAME, 0);
    const int show_at = index_of(m, DJI_DISP_IOC_OVL_SET_BLENDING, push_at + 1);
    CHECK(push_at >= 0 && show_at > push_at && m->log[show_at].a == 1);
    CHECK(e->vop.ring[0].state == DJI_VOP_SLOT_IN_FLIGHT);
    CHECK(e->vop.ring[0].alloc_len == 3317760u);
    CHECK(log_count("nv12: submit plane=4 slot=0 frame=1 fmt=2 1920x1080 planes=2 bytes=3317760 "
                    "ion_alloc=3317760 ion_size=3317760 cached=0 rc=0") == 1);
    CHECK(log_count("nv12: Y stride=2048 off=0 rows=1080 bytes=2211840 "
                    "UV stride=2048 off=2211840 rows=540 bytes=1105920") == 1);
    CHECK(log_count("nv12: sample x=0 y=0 Y=154 U=148 V=57") == 1);
    CHECK(log_count("nv12: sample x=32 y=32 Y=30 U=133 V=123") == 1);
    CHECK(log_count("nv12: sample x=960 y=540 Y=154 U=148 V=57") == 1);

    /* Four 2x2-aligned colors after 3x upscale, including the final Y/UV row. */
    static const uint32_t colors[] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu};
    make_canvas(1);
    for (size_t y = 0; y < AC_CANVAS_H; y++) {
        for (size_t x = 0; x < AC_CANVAS_W; x++) {
            size_t quadrant = 2u * (y / (AC_CANVAS_H / 2u)) + x / (AC_CANVAS_W / 2u);
            g_canvas.pixels[y * AC_CANVAS_W + x] = colors[quadrant];
        }
    }
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 1, 2));
    CHECK(e->frames == 2 && e->push_errors == 0);
    CHECK(e->vop.ring[1].state == DJI_VOP_SLOT_IN_FLIGHT);
    const uint8_t *y = e->vop.ring[1].vaddr;
    const uint8_t *uv = y + 2211840u;
    CHECK(y[0] == 82u && uv[0] == 90u && uv[1] == 240u);
    CHECK(y[1919] == 144u && uv[1918] == 54u && uv[1919] == 34u);
    CHECK(y[1079u * 2048u] == 41u && uv[539u * 2048u] == 240u && uv[539u * 2048u + 1u] == 110u);
    CHECK(y[1079u * 2048u + 1919u] == 235u && uv[539u * 2048u + 1918u] == 128u &&
          uv[539u * 2048u + 1919u] == 128u);
    CHECK(log_count("nv12: submit") == 1);
    CHECK(!ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 2, 3));
    e->canvas_dirty = true;
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 2, 3));
    CHECK(!e->canvas_dirty && e->last_seq == g_canvas.hdr.seq);
    CHECK(e->render_time.samples == 3u && ac_timing_avg(&e->render_time) == 7u &&
          e->render_time.max_us == 7u);
    CHECK(e->vop_time.samples == 3u && ac_timing_avg(&e->vop_time) == 14u &&
          e->vop_time.max_us == 14u);

    ac_engine_close(e, "test");
    CHECK(e->nv12_scratch == NULL);
    check_clean_teardown(m);
    free(e);
    free(m);
}

static void test_engine_plane_argb_unchanged(void)
{
    /* mode=plane (want_nv12 false): still ARGB, raw 3x into the ring. */
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    m->caps[4] = 0u;
    struct ac_engine *e = malloc(sizeof(*e));
    ac_engine_init(e, &ops, test_log, NULL);
    CHECK(!e->want_nv12 && e->nv12_scratch == NULL);
    make_canvas(2);
    CHECK(ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, 0, 1) == true);
    CHECK(e->vop.kapi_fmt == DJI_VOP_KAPI_ARGB8888 && e->upscale && e->nv12_scratch == NULL);
    const uint8_t *buf = (const uint8_t *)e->vop.ring[0].vaddr + e->vop.planes[0].offset;
    CHECK(rd32(buf, 0) == g_canvas.pixels[0]);
    const struct rec *pf = last_req(m, DJI_DISP_IOC_OVL_PUSH_FRAME);
    CHECK(pf && pf->c == DJI_VOP_KAPI_ARGB8888);
    ac_engine_close(e, "test");
    check_clean_teardown(m);
    free(e);
    free(m);
}

/* Simulate only the stock fields reached through one GUI context. */
struct fake_punch_context {
    uint8_t root[AC_CR_BG_PTR + sizeof(void *)];
    uint8_t background[AC_BG_IMG + AC_VIEW_COLOR_OFF + sizeof(uint32_t)];
    const uint8_t *root_ptr;
};

static const char fake_vmt_zv902, fake_vmt_dufpv, fake_vmt_background, fake_vmt_other;
static const struct ac_punch_vmt fake_classes = {
    &fake_vmt_zv902, &fake_vmt_dufpv, &fake_vmt_background,
};

static void fake_punch_context_init(struct fake_punch_context *f)
{
    memset(f, 0, sizeof(*f));
    f->root_ptr = f->root;
    uint8_t *bg = f->background;
    memcpy(f->root, &fake_classes.zv902, sizeof(void *));
    memcpy(f->root + AC_CR_BG_PTR, &bg, sizeof(bg));
    memcpy(bg, &fake_classes.background, sizeof(void *));
}

static int g_alpha_calls, g_color_calls, g_last_alpha;
static uint32_t g_last_color;
static int g_order_log[8], g_order_n;   /* records interleaving of the two setters */
static void fake_set_alpha(void *img, int on)
{
    g_alpha_calls++; g_last_alpha = on;
    uint8_t *st = (uint8_t *)img + AC_VIEW_STATE_OFF;
    if (on) *st |= AC_STATE_ALPHABLEND; else *st &= (uint8_t)~AC_STATE_ALPHABLEND;
    if (g_order_n < 8) g_order_log[g_order_n++] = 1;
}
static void fake_set_color(void *img, uint32_t argb)
{
    g_color_calls++; g_last_color = argb;
    wr32(img, AC_VIEW_COLOR_OFF, argb);
    if (g_order_n < 8) g_order_log[g_order_n++] = 2;
}

static void test_punch_tick(void)
{
    struct fake_punch_context f, other;
    fake_punch_context_init(&f);
    fake_punch_context_init(&other);
    uint8_t *img = f.background + AC_BG_IMG;
    uint32_t orig = 0xff123456u;
    wr32(img, AC_VIEW_COLOR_OFF, orig);
    img[AC_VIEW_STATE_OFF] = AC_STATE_ALPHABLEND | 0x4u;
    g_alpha_calls = g_color_calls = g_order_n = 0;

    struct ac_punch p;
    ac_punch_init(&p, fake_classes, fake_set_alpha, fake_set_color);
    CHECK(ac_view_color(img) == orig && ac_view_alpha_blended(img) == 1);

    CHECK(!ac_punch_tick(&p, &f.root_ptr));
    CHECK(atomic_load(&p.locate_tries) == 0 && g_alpha_calls == 0 && g_color_calls == 0);

    /* open the hole: saves state, sets alpha 0 then color 0 */
    ac_punch_set_want(&p, true);
    CHECK(!ac_punch_tick(&p, NULL) && atomic_load(&p.locate_tries) == 0);
    CHECK(ac_punch_tick(&p, &f.root_ptr));
    CHECK(atomic_load(&p.applied) && p.saved_color == orig && p.saved_alpha == 1);
    CHECK(g_last_alpha == 0 && g_last_color == 0u);
    CHECK(g_order_n == 2 && g_order_log[0] == 1 && g_order_log[1] == 2); /* alpha, then color */
    CHECK(ac_view_color(img) == 0u && img[AC_VIEW_STATE_OFF] == 0x4u);
    CHECK(atomic_load(&p.punches) == 1 && atomic_load(&p.locate_tries) == 1);

    /* idempotent while wanted */
    CHECK(!ac_punch_tick(&p, &f.root_ptr) && g_alpha_calls == 1 && g_color_calls == 1);
    CHECK(atomic_load(&p.locate_tries) == 1);

    /* Restore only on the same live image, with color first. */
    g_order_n = 0;
    ac_punch_set_want(&p, false);
    CHECK(!ac_punch_tick(&p, NULL) && !ac_punch_tick(&p, &other.root_ptr));
    CHECK(atomic_load(&p.applied) && g_order_n == 0 && ac_view_color(img) == 0u);
    CHECK(ac_punch_tick(&p, &f.root_ptr));
    CHECK(!atomic_load(&p.applied) && ac_view_color(img) == orig && ac_view_alpha_blended(img) == 1);
    CHECK(g_order_n == 2 && g_order_log[0] == 2 && g_order_log[1] == 1);
    CHECK(atomic_load(&p.restores) == 1);
    CHECK(!ac_punch_tick(&p, &f.root_ptr));

    /* A later selection saves the then-current stock color and alpha. */
    wr32(img, AC_VIEW_COLOR_OFF, 0xff123457u);
    img[AC_VIEW_STATE_OFF] = 0;
    ac_punch_set_want(&p, true);
    CHECK(ac_punch_tick(&p, &f.root_ptr));
    ac_punch_set_want(&p, false);
    CHECK(ac_punch_tick(&p, &f.root_ptr));
    CHECK(ac_view_color(img) == 0xff123457u && ac_view_alpha_blended(img) == 0);
}

static void test_punch_locate(void)
{
    struct fake_punch_context f;
    fake_punch_context_init(&f);
    CHECK(ac_punch_locate(&f.root_ptr, &fake_classes) == f.background + AC_BG_IMG);
    memcpy(f.root, &fake_classes.dufpv, sizeof(void *));
    CHECK(ac_punch_locate(&f.root_ptr, &fake_classes) == f.background + AC_BG_IMG);
    CHECK(ac_punch_locate(NULL, &fake_classes) == NULL);

    /* A valid root next to a null or wrong first field must be ignored.
     * The wrong object has room for its VMT only, so ASan catches any read
     * of the background offset before validating the application. */
    const void *wrong_vmt = &fake_vmt_other;
    const uint8_t *two_fields[] = {NULL, f.root};
    CHECK(ac_punch_locate(two_fields, &fake_classes) == NULL);
    two_fields[0] = (const uint8_t *)&wrong_vmt;
    CHECK(ac_punch_locate(two_fields, &fake_classes) == NULL);

    memcpy(f.background, &wrong_vmt, sizeof(wrong_vmt));
    CHECK(ac_punch_locate(&f.root_ptr, &fake_classes) == NULL);
    uint8_t *no_background = NULL;
    memcpy(f.root + AC_CR_BG_PTR, &no_background, sizeof(no_background));
    CHECK(ac_punch_locate(&f.root_ptr, &fake_classes) == NULL);
}

static void test_punch_retry_budget(void)
{
    struct fake_punch_context f;
    fake_punch_context_init(&f);
    struct ac_punch p;
    ac_punch_init(&p, fake_classes, fake_set_alpha, fake_set_color);
    const uint8_t *no_root = NULL;
    ac_punch_set_want(&p, true);
    for (unsigned i = 0; i < AC_PUNCH_LOCATE_MAX + 1; ++i)
        (void)ac_punch_tick(&p, &no_root);
    CHECK(atomic_load(&p.locate_tries) == AC_PUNCH_LOCATE_MAX);
    CHECK(!ac_punch_tick(&p, &f.root_ptr) && atomic_load(&p.punches) == 0);
    ac_punch_set_want(&p, false);
    CHECK(!ac_punch_tick(&p, &f.root_ptr) && atomic_load(&p.locate_tries) == 0);
    ac_punch_set_want(&p, true);
    CHECK(ac_punch_tick(&p, &f.root_ptr) && atomic_load(&p.locate_tries) == 1);
    ac_punch_set_want(&p, false);
    CHECK(ac_punch_tick(&p, &f.root_ptr) && atomic_load(&p.restores) == 1);
}

static void test_synthetic_source(void)
{
    struct ac_conf config, before;
    ac_conf_default(&config);
    CHECK(!config.test_source && config.test_fps == 60u);
    before = config;
    const char conf[] = "mode=plane-punch\nsource=test\ntest_fps=0\n";
    CHECK(ac_conf_parse(&config, conf, sizeof(conf) - 1u) == 0);
    CHECK(config.mode == AC_MODE_PLANE_PUNCH && config.test_source && config.test_fps == 0u);
    CHECK(!ac_conf_equal(&before, &config));
    const char invalid[] = "source=camera\ntest_fps=241\ntest_fps=-1\n";
    CHECK(ac_conf_parse(&config, invalid, sizeof(invalid) - 1u) == 3);
    CHECK(config.test_source && config.test_fps == 0u);
    CHECK(ac_conf_set(&config, "source", 6, "file", 4) && !config.test_source);

    struct ac_test_source source = {.epoch_us = 1000000u};
    uint32_t seq = 0;
    uint64_t skipped = 0;
    CHECK(ac_test_take_frame(&source, 0, source.epoch_us, &seq, &skipped) && seq == 1u);
    CHECK(ac_test_take_frame(&source, 0, source.epoch_us, &seq, &skipped) && seq == 2u);
    CHECK(skipped == 0u);
    source.next_frame = 0;
    for (uint32_t frame = 1; frame <= 600u; ++frame) {
        uint64_t due = ac_test_deadline(&source, 60);
        if (frame > 1)
            CHECK(!ac_test_take_frame(&source, 60, due - 1u, &seq, &skipped));
        CHECK(ac_test_take_frame(&source, 60, due, &seq, &skipped) && seq == frame);
    }
    CHECK(ac_test_deadline(&source, 60) == source.epoch_us + 10000000u);
    CHECK(skipped == 0u);
    CHECK(ac_test_take_frame(&source, 60, 11100000u, &seq, &skipped) &&
          seq == 607u && skipped == 6u);
    CHECK(!ac_test_take_frame(&source, 60, 11100000u, &seq, &skipped));

    ac_fill_test_canvas(&g_canvas, 1);
    CHECK(ac_canvas_valid(&g_canvas.hdr, AC_CANVAS_BYTES) && g_canvas.hdr.seq == 1u);
    CHECK(g_canvas.pixels[0] == 0xffffffffu &&
          g_canvas.pixels[AC_CANVAS_W * AC_CANVAS_H - 1u] == 0xffffffffu);
    CHECK(g_canvas.pixels[11u * AC_CANVAS_W + 14u] == 0xffffffffu);
    uint32_t bar = g_canvas.pixels[100u * AC_CANVAS_W + 60u];
    ac_fill_test_canvas(&g_canvas, 21);
    CHECK(g_canvas.hdr.seq == 21u && g_canvas.pixels[100u * AC_CANVAS_W + 60u] != bar &&
          g_canvas.pixels[11u * AC_CANVAS_W + 14u] != 0xffffffffu);
}

#ifndef _WIN32
static void test_canvas_watch(void)
{
    /* In WSL the repo lives on DrvFS. Exercise inotify on its Linux fs. */
    char dir[] = "/tmp/test-canvas-watch.XXXXXX";
    char *created = mkdtemp(dir);
    CHECK(created != NULL);
    if (!created)
        return;
    int fd = ac_watch_open(dir);
    CHECK(fd >= 0);
    if (fd < 0) {
        (void)rmdir(dir);
        return;
    }
    char tmp[96], canvas[96];
    snprintf(tmp, sizeof(tmp), "%s/%s.tmp", dir, AC_CANVAS_NAME);
    snprintf(canvas, sizeof(canvas), "%s/%s", dir, AC_CANVAS_NAME);
    CHECK(ac_watch_read(fd) == AC_WATCH_IDLE);
    FILE *file = fopen(tmp, "wb");
    CHECK(file != NULL);
    if (file)
        CHECK(fclose(file) == 0);
    CHECK(ac_watch_read(fd) == AC_WATCH_IDLE); /* temp name is ignored */
    CHECK(rename(tmp, canvas) == 0);
    struct pollfd event = {.fd = fd, .events = POLLIN};
    CHECK(poll(&event, 1, 0) == 1 && (event.revents & POLLIN));
    CHECK(ac_watch_read(fd) == AC_WATCH_CHANGED);
    CHECK(ac_watch_read(fd) == AC_WATCH_IDLE);
    CHECK(unlink(canvas) == 0);
    CHECK(ac_watch_read(fd) == AC_WATCH_CHANGED);
    CHECK(rmdir(dir) == 0);
    CHECK(ac_watch_read(fd) == AC_WATCH_LOST);
    CHECK(close(fd) == 0);
}
#endif

static uint64_t test_clock_us(void)
{
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    LARGE_INTEGER ticks;
    if (!frequency.QuadPart)
        QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&ticks);
    return (uint64_t)ticks.QuadPart * 1000000u / (uint64_t)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

static int bench_plane(bool synthetic, bool nv12)
{
    enum { WARMUP = 24, FRAMES = 600 };
    dji_vop_ops_t ops;
    struct mock *m = mock_new(&ops);
    struct ac_engine *e = malloc(sizeof(*e));
    FILE *file = synthetic ? NULL : tmpfile();
    int rc = 1;
    ac_engine_init(e, &ops, NULL, NULL);
    m->caps[DJI_VOP_PLANE_VIDEO0] = 0u;
    e->conf.mode = AC_MODE_PLANE_PUNCH;
    e->want_nv12 = nv12;
    e->clock_us = test_clock_us;
    make_canvas(1);
    if ((!synthetic && (!file || fwrite(&g_canvas, 1, AC_CANVAS_BYTES, file) != AC_CANVAS_BYTES)) ||
        ac_engine_open(e, 0) != 0 || !e->upscale ||
        e->vop.planes[0].stride != (nv12 ? 2048u : AC_PANEL_W * 4u))
        goto out;

    struct ac_timing source_time = {0};
    uint64_t start = 0;
    for (uint32_t i = 0; i < WARMUP + FRAMES; ++i) {
        if (i == WARMUP) {
            source_time = e->render_time = e->vop_time = (struct ac_timing){0};
            start = test_clock_us();
        }
        uint64_t source_start = test_clock_us();
        if (synthetic) {
            ac_fill_test_canvas(&g_canvas, i + 1u);
        } else {
            rewind(file);
            if (fread(&g_canvas, 1, AC_CANVAS_BYTES, file) != AC_CANVAS_BYTES)
                goto out;
            g_canvas.hdr.seq = i + 1u;
        }
        ac_timing_add(&source_time, (uint32_t)(test_clock_us() - source_start));
        if (!ac_engine_apply(e, AC_VIEW_CANVAS, &g_canvas, i, source_start))
            goto out;
    }
    uint64_t elapsed = test_clock_us() - start;
    printf("bench_%s: %u frames %.1f fps %s_us=%u/%u render_us=%u/%u vop_mock_us=%u/%u\n",
           nv12 ? "nv12" : "argb", FRAMES, FRAMES * 1e6 / (double)elapsed, synthetic ? "gen" : "read",
           ac_timing_avg(&source_time), source_time.max_us,
           ac_timing_avg(&e->render_time), e->render_time.max_us,
           ac_timing_avg(&e->vop_time), e->vop_time.max_us);
    rc = 0;
out:
    if (file)
        fclose(file);
    ac_engine_close(e, "benchmark");
    free(e);
    free(m);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--bench-nv12") == 0)
        return bench_plane(false, true);
    if (argc == 2 && strcmp(argv[1], "--bench-test-nv12") == 0)
        return bench_plane(true, true);
    if (argc == 2 && strcmp(argv[1], "--bench-argb") == 0)
        return bench_plane(false, false);
    test_canvas_and_conf();
    test_decide();
    test_input_and_pixels();
    test_gate_helpers();
    test_engine_scaler_path();
    test_engine_upscale_path();
    test_engine_open_failure_and_hide();
    test_engine_conf_plane_and_order();
    test_engine_scale_rejected();
    test_engine_feature_down();
    test_engine_explicit_and_busy();
    test_engine_diag_budget();
    test_order_candidates();
    test_engine_order_fallback_to_zero();
    test_engine_order_prefers_above_gui();
    test_engine_no_order_accepted();
    test_engine_order_explicit();
    test_engine_backoff_and_give_up();
    test_gui_conf_and_frame();
    test_gui_blit_geometry();
    test_gui_triple_buffer();
    test_gui_on_push();
    test_punch_conf();
    test_nv12_3x_matches_reference();
    test_argb_cached_rows_match_reference();
    test_engine_nv12_plane(false);
    test_engine_nv12_plane(true);
    test_engine_plane_argb_unchanged();
    test_punch_tick();
    test_punch_locate();
    test_punch_retry_budget();
    test_synthetic_source();
#ifndef _WIN32
    test_canvas_watch();
#endif
    printf("test_analog_compositor: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
