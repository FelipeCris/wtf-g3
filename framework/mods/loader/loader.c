/*
 * wtfg3-mods loader — original MIT implementation for OpenDJI.
 *
 * Supports two load paths inside the goggles' UI process (dji_glasses):
 *   1. LD_PRELOAD (shared N3+G3 session path via install_mods.py /
 *      field_daemon.py; behavior kept identical to upstream c140dbf).
 *   2. Firmware-native self_lib (additive G3 e3t_zv902 fw 1400/1600 boot-
 *      persistent path via /vendor/default.prop ro.boot.json=/vendor/etc/wtfg3.json
 *      -> process.dji_glasses.self_lib -> libduml_frwk.so dlopen(path, 0x2)
 *      = RTLD_NOW | RTLD_LOCAL on aarch64 LP64).
 *
 * Key self_lib design (G3 01.00.1400/01.00.1600, Android 9 API 28 bionic):
 *   - Process-identity guard in ctor: readlink("/proc/self/exe") must match
 *     dji_glasses before spawning any thread or touching state files.
 *   - Early raw-syscall kill-switch check (<state>/DISABLED) before pthread.
 *   - Native ELF DT_FLAGS_1 (linked with -Wl,-z,global -Wl,-z,nodelete in
 *     Makefile) exposes wtfg3_health_signal to dlsym(RTLD_DEFAULT) and pins
 *     the DSO at initial load time without any runtime dlopen()/dlclose()
 *     self-promotion calls (device linker64 does not add already-linked DSOs
 *     to the global group via RTLD_NOLOAD|RTLD_GLOBAL).
 *   - Two-stage post-dlopen settle in a single detached worker thread:
 *       Stage 1 (500 ms): arm flock/state crash-guard via raw POSIX syscalls
 *       after libduml_frwk.so's duss_sketch_initialize() unwinds, early enough
 *       to catch early startup crashes (5 strikes -> DISABLED -> stock).
 *       Stage 2 (+4500 ms, total 5000 ms): let dji_glasses finish gs_gui_init
 *       (dlopen libew_gls.so), ew_gui_start(), and initial UI render before
 *       clearing rt-* flags and scanning/loading mods.
 *   - Zero stdio (no FILE *, fopen/fprintf/fflush/fclose), zero heap churn
 *     (no strdup/free/qsort), and zero extra threads when 0 mods are loaded.
 *     Atomic O_APPEND raw writes to loader.log include monotonic +<ms>ms
 *     timestamps for hardware diagnostics.
 *
 * NOT copied from natartos/toolya; any resemblance is the shared public
 * pattern only. See mods/NOTICE for attribution.
 *
 * Device layout:
 *   LD_PRELOAD (install_mods.py):
 *     /vendor/wtfg3/libwtfg3_loader.so or /vendor/libwtfg3_loader.so
 *     /vendor/wtfg3/mods/ (or WTFG3_MODS_DIR=/vendor)
 *   self_lib (tools/root/g3_boot_json_install.py, G3 1400/1600):
 *     /vendor/lib64/libwtfg3_loader.so      this loader (self_lib target)
 *     /vendor/etc/wtfg3.json                stock dji.json superset (<=31 chars)
 *     /vendor/lib64/wtfg3-mods/ or /vendor  mods (dji_services can dlopen /vendor)
 *   Shared state:
 *     /data/local/tmp/wtfg3/loader.log      loader log
 *     /data/local/tmp/wtfg3/state           crash-guard state
 *     /data/local/tmp/wtfg3/DISABLED        kill switch (touch to disable mods)
 *
 * Env overrides (host-side testing): WTFG3_MODS_DIR, WTFG3_STATE_DIR,
 * WTFG3_SELF_LIB_DELAY_MS, WTFG3_ALLOW_ANY_EXE.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#include "../api.h"
#include "marker.h"
#include "loader_config.h"
#include "mctutorial_guard.h"

#define MAX_MODS       32
#define CRASH_LIMIT    WTFG3_CRASH_LIMIT
#define CRASH_WINDOW_S WTFG3_CRASH_WINDOW_S
#define SURVIVE_S      WTFG3_SURVIVE_S
#define HEALTH_WAIT_S  WTFG3_HEALTH_WAIT_S

typedef const wtfg3_mod_t *(*entry_fn)(void);

static void           *g_handles[MAX_MODS];
static wtfg3_mod_t     *g_mods[MAX_MODS];
static int             g_nmods;
static FILE           *g_log; /* LD_PRELOAD path only */
static int             g_main_lock_fd = -1; /* held for the process lifetime by the main */
static volatile int    g_exiting;
static pthread_mutex_t g_state_mu = PTHREAD_MUTEX_INITIALIZER;

/* self_lib mode state (raw-syscall path, zero stdio) */
static volatile int    g_self_lib_started;
static volatile int    g_self_lib_active;
static uint64_t        g_self_ctor_mono_ms;
static char            g_self_state_dir[256];

/* ── Render health signal (see api.h) ──────────────────────────────────
 * One counter per process, exported so any mod can bump it. A mod that
 * presents a frame calls wtfg3_health_frame(); the loader writes
 * <state>/frames so the host can tell "pid alive" from "UI alive". */
__attribute__((visibility("default"))) volatile unsigned long wtfg3_frames_flowed;
__attribute__((visibility("default"))) volatile int wtfg3_health_active;

__attribute__((visibility("default")))
void wtfg3_health_signal(void)
{
    wtfg3_health_active = 1;
    __atomic_add_fetch(&wtfg3_frames_flowed, 1, __ATOMIC_RELAXED);
}

static void log_line(const char *fmt, ...)
{
    va_list ap;
    time_t t = time(NULL);
    if (!g_log) return;
    fprintf(g_log, "[%ld] ", (long)t);
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static const char *state_dir(void)
{
    const char *d = getenv("WTFG3_STATE_DIR");
    return d && *d ? d : WTFG3_DEFAULT_STATE_DIR;
}

static void path_join(char *out, size_t n, const char *dir, const char *name)
{
    snprintf(out, n, "%s/%s", dir, name);
}

/* Raw-syscall kill-switch check safe inside .init_array before stdio/pthread
 * (used on the self_lib boot-persistent path). */
static int early_disabled_present(void)
{
    const char *sd = state_dir();
    const char *suffix = "/DISABLED";
    char buf[512];
    size_t i = 0;

    while (sd[i] && i < sizeof(buf) - 16) {
        buf[i] = sd[i];
        i++;
    }
    for (size_t j = 0; suffix[j] && i < sizeof(buf) - 1; j++) {
        buf[i++] = suffix[j];
    }
    buf[i] = '\0';
    return access(buf, F_OK) == 0;
}

/* ── G3 McTutorial fresh-singleton guard (self_lib ctor only) ────────────
 * Runs synchronously in the self_lib constructor, i.e. inside
 * duss_sketch_initialize() and therefore before dji_glasses main() reaches
 * init_core() -> McTutorial::Manager::getInstance().  See
 * loader/mctutorial_guard.h and docs/temas/MCTUTORIAL_MITIGATION.md.
 * Raw open/read/close only; the single allocation is the zeroed singleton. */
static struct wtfg3_mct_result g_mct_result;

struct mct_io { int fd; };

static int mct_maps_open(void *c)
{
    struct mct_io *io = c;
    io->fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    return io->fd >= 0 ? 0 : -1;
}

static ssize_t mct_maps_read(void *c, char *buf, size_t cap)
{
    struct mct_io *io = c;
    for (;;) {
        ssize_t r = read(io->fd, buf, cap);
        if (r < 0 && errno == EINTR) continue;
        return r;
    }
}

static void mct_maps_close(void *c)
{
    struct mct_io *io = c;
    if (io->fd >= 0) close(io->fd);
    io->fd = -1;
}

static int mct_lock(void *c, void *m) { (void)c; return pthread_mutex_lock((pthread_mutex_t *)m); }
static int mct_unlock(void *c, void *m) { (void)c; return pthread_mutex_unlock((pthread_mutex_t *)m); }
static void *mct_alloc_zero(void *c, size_t n) { (void)c; return calloc(1, n); }

static int mct_opted_out(void)
{
    const char *sd = state_dir();
    const char *suffix = "/" WTFG3_MCT_OPT_OUT_FLAG;
    char buf[512];
    size_t i = 0;
    while (sd[i] && i < sizeof(buf) - 64) {
        buf[i] = sd[i];
        i++;
    }
    for (size_t j = 0; suffix[j] && i < sizeof(buf) - 1; j++)
        buf[i++] = suffix[j];
    buf[i] = '\0';
    return access(buf, F_OK) == 0;
}

static void mct_guard_run(void)
{
    if (mct_opted_out()) {
        g_mct_result.status = WTFG3_MCT_OPTED_OUT;
        return;
    }
    struct mct_io io = {-1};
    struct wtfg3_mct_ops ops = {&io, mct_maps_open, mct_maps_read, mct_maps_close,
                               mct_lock, mct_unlock, mct_alloc_zero};
    g_mct_result = wtfg3_mct_arm(&ops, wtfg3_mct_profiles, WTFG3_MCT_PROFILE_COUNT);
}

static const char *self_path_and_basename(char *base_out, size_t base_sz)
{
    Dl_info info;
    if (dladdr((void *)wtfg3_health_signal, &info) && info.dli_fname && info.dli_fname[0]) {
        const char *slash = strrchr(info.dli_fname, '/');
        if (base_out && base_sz > 0)
            snprintf(base_out, base_sz, "%s", slash ? slash + 1 : info.dli_fname);
        return info.dli_fname;
    }
    if (base_out && base_sz > 0)
        snprintf(base_out, base_sz, "%s", WTFG3_LOADER_DEFAULT_NAME);
    return NULL;
}

/* ── self_lib raw-syscall helpers (G3 boot-persistent path) ──────────── */

static uint64_t self_lib_mono_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void self_lib_write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (w == 0) break;
        off += (size_t)w;
    }
}

static void self_lib_write_file(const char *path, const char *buf, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    self_lib_write_all(fd, buf, len);
    close(fd);
}

static ssize_t self_lib_read_file(const char *path, char *buf, size_t cap)
{
    if (!buf || cap < 2) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t total = 0;
    while ((size_t)total < cap - 1) {
        ssize_t r = read(fd, buf + total, cap - 1 - (size_t)total);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (r == 0) break;
        total += r;
    }
    close(fd);
    buf[total] = '\0';
    return total;
}

static void self_lib_log(const char *sd, const char *fmt, ...)
{
    if (!sd || !*sd) return;
    char logp[512];
    char line[512];
    uint64_t now_ms = self_lib_mono_ms();
    uint64_t rel_ms = (now_ms >= g_self_ctor_mono_ms) ? (now_ms - g_self_ctor_mono_ms) : 0;
    time_t t = time(NULL);

    int n = snprintf(line, sizeof line, "[%ld +%llums] ",
                     (long)t, (unsigned long long)rel_ms);
    if (n < 0) return;
    if ((size_t)n >= sizeof line - 2) n = (int)(sizeof line - 2);

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;

    size_t total = (size_t)n + (size_t)m;
    if (total >= sizeof line - 1) total = sizeof line - 2;
    line[total++] = '\n';

    path_join(logp, sizeof logp, sd, "loader.log");
    int fd = open(logp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    self_lib_write_all(fd, line, total);
    close(fd);
}

static void self_lib_sleep_ms(int ms)
{
    int remaining = ms;
    while (remaining > 0 && !g_exiting) {
        int slice = remaining > 50 ? 50 : remaining;
        usleep((useconds_t)slice * 1000U);
        remaining -= slice;
    }
}

static int self_lib_exe_is_target(void)
{
    const char *allow_any = getenv("WTFG3_ALLOW_ANY_EXE");
    if (allow_any && allow_any[0] == '1' && allow_any[1] == '\0')
        return 1;

    char exe[256];
    ssize_t r = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (r <= 0) return 0;
    exe[r] = '\0';
    return wtfg3_exe_matches_target(exe, WTFG3_SELF_LIB_TARGET_EXE);
}

static int self_lib_is_ui(void)
{
    char comm[64];
    if (self_lib_read_file("/proc/self/comm", comm, sizeof comm) <= 0)
        return 0;
    return strstr(comm, WTFG3_SELF_LIB_TARGET_EXE) != NULL;
}

static int self_lib_listed_in(const char *name, const char *listpath)
{
    char buf[4096];
    ssize_t r = self_lib_read_file(listpath, buf, sizeof buf);
    if (r <= 0) return 0;

    size_t len = (size_t)r;
    size_t pos = 0;
    while (pos < len) {
        size_t s = pos;
        while (pos < len && buf[pos] != '\n') pos++;
        size_t e = pos;
        if (pos < len && buf[pos] == '\n') pos++;
        while (e > s && (buf[e - 1] == '\r' || buf[e - 1] == ' ' || buf[e - 1] == '\t'))
            e--;
        if (e > s && strlen(name) == (e - s) && memcmp(buf + s, name, e - s) == 0)
            return 1;
    }
    return 0;
}

static const char *mods_src_name(wtfg3_mods_src_t src)
{
    switch (src) {
    case WTFG3_MODS_SRC_ENV:      return "env";
    case WTFG3_MODS_SRC_FILE:     return "file";
    case WTFG3_MODS_SRC_FALLBACK: return "fallback";
    default:                     return "default";
    }
}

static wtfg3_mods_src_t self_lib_resolve_mods_dir(
    const char *sd, char *out, size_t out_sz)
{
    static const char *const k_fallbacks[] = {
        WTFG3_SELF_LIB_MODS_VENDOR_SUB,
        WTFG3_SELF_LIB_MODS_LEGACY,
        WTFG3_SELF_LIB_MODS_FLAT
    };
    const char *env_val = getenv("WTFG3_MODS_DIR");
    if (env_val && *env_val) {
        snprintf(out, out_sz, "%s", env_val);
        wtfg3_strip_trailing_slashes(out);
        return WTFG3_MODS_SRC_ENV;
    }

    char cfgp[512];
    char cfgbuf[512];
    path_join(cfgp, sizeof cfgp, sd, "mods_dir");
    ssize_t r = self_lib_read_file(cfgp, cfgbuf, sizeof cfgbuf);
    if (r > 0 && wtfg3_parse_mods_dir_buf(cfgbuf, (size_t)r, out, out_sz))
        return WTFG3_MODS_SRC_FILE;

    for (size_t i = 0; i < sizeof(k_fallbacks) / sizeof(k_fallbacks[0]); i++) {
        if (wtfg3_is_dir(k_fallbacks[i])) {
            snprintf(out, out_sz, "%s", k_fallbacks[i]);
            wtfg3_strip_trailing_slashes(out);
            return WTFG3_MODS_SRC_FALLBACK;
        }
    }
    snprintf(out, out_sz, "%s", WTFG3_SELF_LIB_MODS_VENDOR_SUB);
    wtfg3_strip_trailing_slashes(out);
    return WTFG3_MODS_SRC_DEFAULT;
}

static int self_lib_crash_guard_allows(const char *sd)
{
    char p[512], disabled[512], lp[512];
    path_join(disabled, sizeof disabled, sd, "DISABLED");
    if (access(disabled, F_OK) == 0) {
        self_lib_log(sd, "crash-guard: DISABLED present, running stock");
        return 0;
    }

    path_join(lp, sizeof lp, sd, "main.lock");
    int am_main = 0;
    int lfd = open(lp, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (lfd >= 0) {
        struct flock fl;
        memset(&fl, 0, sizeof fl);
        fl.l_type = F_WRLCK;
        fl.l_whence = SEEK_SET;
        if (fcntl(lfd, F_SETLK, &fl) == 0) {
            am_main = 1;
            g_main_lock_fd = lfd;
        } else {
            close(lfd);
        }
    }

    path_join(p, sizeof p, sd, "state");
    wtfg3_crash_state_t prev, next;
    memset(&prev, 0, sizeof prev);
    char sbuf[512];
    ssize_t sr = self_lib_read_file(p, sbuf, sizeof sbuf);
    if (sr > 0)
        wtfg3_crash_state_parse_buf(sbuf, (size_t)sr, &prev);

    long now = (long)time(NULL);
    int tripped = 0;
    int allow = wtfg3_crash_guard_step(
        &prev, am_main, now, (long)getpid(),
        CRASH_WINDOW_S, CRASH_LIMIT, &next, &tripped);

    if (am_main && next.crashes > prev.crashes) {
        self_lib_log(sd, "crash-guard: unclean previous boot, crashes=%ld", next.crashes);
    }
    if (!allow || tripped) {
        char dbuf[96];
        int dn = snprintf(dbuf, sizeof dbuf, "crash guard tripped at %ld\n", now);
        if (dn > 0)
            self_lib_write_file(disabled, dbuf, (size_t)dn);
        self_lib_log(sd, "crash-guard: LIMIT reached -> DISABLED written, running stock");
        return 0;
    }
    if (am_main) {
        char out[192];
        int wn = snprintf(out, sizeof out,
                          "last_start=%ld\nunclean=%ld\ncrashes=%ld\nlast_pid=%ld\n",
                          next.last_start, next.unclean, next.crashes, next.last_pid);
        if (wn > 0)
            self_lib_write_file(p, out, (size_t)wn);
    }
    return 1;
}

static void self_lib_write_frames_once(const char *sd, unsigned long frames, int active)
{
    char p[512];
    char buf[96];
    path_join(p, sizeof p, sd, "frames");
    int n = snprintf(buf, sizeof buf, "frames=%lu health=%d\n", frames, active);
    if (n > 0)
        self_lib_write_file(p, buf, (size_t)n);
}

static void *self_lib_health_writer(void *arg)
{
    (void)arg;
    if (g_main_lock_fd < 0 || !g_self_state_dir[0]) return NULL;

    unsigned long last_frames = (unsigned long)-1;
    int last_active = -1;
    while (!g_exiting) {
        unsigned long cur_frames = __atomic_load_n(&wtfg3_frames_flowed, __ATOMIC_RELAXED);
        int cur_active = wtfg3_health_active;
        if (cur_frames != last_frames || cur_active != last_active) {
            self_lib_write_frames_once(g_self_state_dir, cur_frames, cur_active);
            last_frames = cur_frames;
            last_active = cur_active;
        }
        self_lib_sleep_ms(1000);
    }
    return NULL;
}

static void self_lib_run_watchdog(const char *sd)
{
    for (int i = 0; i < SURVIVE_S && !g_exiting; i++)
        self_lib_sleep_ms(1000);
    if (g_exiting || g_main_lock_fd < 0) return;

    if (self_lib_is_ui() && wtfg3_health_active) {
        for (int i = 0; i < HEALTH_WAIT_S && !g_exiting && wtfg3_frames_flowed == 0; i++)
            self_lib_sleep_ms(1000);
        if (g_exiting) return;
        if (wtfg3_frames_flowed == 0) {
            self_lib_log(sd, "crash-guard: UI alive but 0 frames after %ds -> NOT clean",
                         SURVIVE_S + HEALTH_WAIT_S);
            return;
        }
    }

    char p[512];
    char out[128];
    path_join(p, sizeof p, sd, "state");
    int wn = snprintf(out, sizeof out, "last_start=%ld\nunclean=0\ncrashes=0\n",
                      (long)time(NULL));
    if (wn > 0)
        self_lib_write_file(p, out, (size_t)wn);
    self_lib_log(sd, "crash-guard: boot marked clean after %ds (frames=%lu)",
                 SURVIVE_S, wtfg3_frames_flowed);
}

static int self_lib_load_mods(const char *sd)
{
    char dir[512];
    wtfg3_mods_src_t src = self_lib_resolve_mods_dir(sd, dir, sizeof dir);
    self_lib_log(sd, "mods dir: %s (source=%s)", dir, mods_src_name(src));

    char listpath[512];
    snprintf(listpath, sizeof listpath, "%s/preload.%s.list", sd, WTFG3_SELF_LIB_TARGET_EXE);
    int have_list = access(listpath, F_OK) == 0;
    if (have_list)
        self_lib_log(sd, "per-process list: %s", listpath);

    DIR *d = opendir(dir);
    if (!d) {
        self_lib_log(sd, "mods: dir not found: %s", dir);
        return 0;
    }

    char names[MAX_MODS][128];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < MAX_MODS) {
        if (!wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, dir, e->d_name, WTFG3_LOADER_DEFAULT_NAME))
            continue;
        size_t len = strlen(e->d_name);
        if (len >= sizeof names[0]) continue;
        memcpy(names[n], e->d_name, len + 1);
        n++;
    }
    closedir(d);

    if (n == 0)
        return 0;

    /* Resolve own basename via dladdr only when candidates exist so a renamed
     * loader binary is still skipped without touching linker locks on 0 mods. */
    char self_base[128] = {0};
    self_path_and_basename(self_base, sizeof self_base);

    if (n > 1)
        wtfg3_sort_name_table(names, n);

    int loaded = 0;
    for (int i = 0; i < n; i++) {
        if (g_exiting) break;
        if (self_base[0] && strcmp(names[i], self_base) == 0) {
            self_lib_log(sd, "mod %s: loader itself, skipped", names[i]);
            continue;
        }
        if (have_list && !self_lib_listed_in(names[i], listpath)) {
            self_lib_log(sd, "mod %s: not in %s list, skipped", names[i], WTFG3_SELF_LIB_TARGET_EXE);
            continue;
        }
        if (!wtfg3_marker_enabled(sd, names[i])) {
            self_lib_log(sd, "mod %s: no enabled marker, skipped", names[i]);
            continue;
        }
        char path[1024];
        path_join(path, sizeof path, dir, names[i]);
        void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            self_lib_log(sd, "mod %s: dlopen failed: %s", names[i], dlerror());
            continue;
        }
        entry_fn fn = (entry_fn)dlsym(h, "wtfg3_mod_entry");
        if (!fn) {
            self_lib_log(sd, "mod %s: no wtfg3_mod_entry, skipped", names[i]);
            dlclose(h);
            continue;
        }
        const wtfg3_mod_t *m = fn();
        if (!m || m->api_version != WTFG3_MOD_API_VERSION) {
            self_lib_log(sd, "mod %s: api_version mismatch (mod=%u loader=%u), skipped",
                         names[i], m ? m->api_version : 0, WTFG3_MOD_API_VERSION);
            dlclose(h);
            continue;
        }
        int rc = m->init ? m->init() : 0;
        if (rc != 0) {
            self_lib_log(sd, "mod %s (%s v%s): init rc=%d, disabled for session",
                         m->name, names[i], m->version, rc);
            dlclose(h);
            continue;
        }
        pthread_mutex_lock(&g_state_mu);
        if (g_nmods < MAX_MODS) {
            g_handles[g_nmods] = h;
            g_mods[g_nmods] = (wtfg3_mod_t *)m;
            g_nmods++;
        }
        pthread_mutex_unlock(&g_state_mu);
        loaded++;
        self_lib_log(sd, "mod loaded: %s v%s (%s)", m->name, m->version, names[i]);
        if (m->register_menu)
            m->register_menu(m->name, NULL, NULL);
    }
    return loaded;
}

/* ── Crash guard (LD_PRELOAD path — upstream N3+G3 identical) ───────────
 * state file lines:  last_start=<epoch>  unclean=0|1  crashes=<n>
 *                    last_pid=<pid>
 * Main-vs-worker discriminator: dji_glasses daemonizes helper processes
 * (double-fork -> ppid == 1) and re-execs itself (exec keeps the pid), so
 * ppid and single loader-starts cannot identify "a boot". Counting every
 * loader start tripped the guard within seconds on-device (live finding
 * 2026-12-02). Instead the first loader-bearing process to flock() exclusive
 * on <state>/main.lock is the "main": it writes the state and counts
 * crashes; everyone else (daemonized workers, re-execs) skips accounting.
 * flock releases on process death, so a real crash frees the lock for the
 * respawned main. O_CLOEXEC makes a re-exec'd main re-acquire and skip
 * counting via last_pid (same boot, not a crash). A crash is counted when
 * the previous main did not mark itself clean (died within SURVIVE_S), the
 * start was within CRASH_WINDOW_S, and it was a different pid. At
 * CRASH_LIMIT consecutive unclean boots, write DISABLED and skip all mods.
 * The main's watchdog marks the boot clean after SURVIVE_S.
 */
static int crash_guard_allows(void)
{
    char p[512], disabled[512], lp[512];
    path_join(disabled, sizeof disabled, state_dir(), "DISABLED");
    if (access(disabled, F_OK) == 0) {
        log_line("crash-guard: DISABLED present, running stock");
        return 0;
    }
    path_join(lp, sizeof lp, state_dir(), "main.lock");
    int am_main = 0;
    int lfd = open(lp, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (lfd >= 0) {
        struct flock fl;
        memset(&fl, 0, sizeof fl);
        fl.l_type = F_WRLCK;
        fl.l_whence = SEEK_SET;
        if (fcntl(lfd, F_SETLK, &fl) == 0) { am_main = 1; g_main_lock_fd = lfd; }
        else close(lfd);
    }
    path_join(p, sizeof p, state_dir(), "state");
    wtfg3_crash_state_t prev, next;
    memset(&prev, 0, sizeof prev);
    FILE *f = fopen(p, "r");
    if (f) {
        wtfg3_crash_state_parse(f, &prev);
        fclose(f);
    }
    long now = (long)time(NULL);
    int tripped = 0;
    int allow = wtfg3_crash_guard_step(
        &prev, am_main, now, (long)getpid(),
        CRASH_WINDOW_S, CRASH_LIMIT, &next, &tripped);
    if (am_main && next.crashes > prev.crashes) {
        log_line("crash-guard: unclean previous boot, crashes=%ld", next.crashes);
    }
    if (!allow || tripped) {
        FILE *d = fopen(disabled, "w");
        if (d) { fprintf(d, "crash guard tripped at %ld\n", now); fclose(d); }
        log_line("crash-guard: LIMIT reached -> DISABLED written, running stock");
        return 0;
    }
    if (am_main) {
        f = fopen(p, "w");
        if (f) {
            fprintf(f, "last_start=%ld\nunclean=%ld\ncrashes=%ld\nlast_pid=%ld\n",
                    next.last_start, next.unclean, next.crashes, next.last_pid);
            fclose(f);
        }
    }
    return 1;
}

static int loader_is_ui(void)
{
    char comm[32] = {0};
    FILE *f = fopen("/proc/self/comm", "r");
    if (!f) return 0;
    if (!fgets(comm, sizeof comm, f)) comm[0] = '\0';
    fclose(f);
    return strstr(comm, "dji_glasses") != NULL;
}

/* Publish the render health so the host can require frames. Only the main
 * (lock holder) writes it; a render child's counter is its own. */
static void *health_writer(void *arg)
{
    (void)arg;
    if (g_main_lock_fd < 0) return NULL;
    while (!g_exiting) {
        char p[512];
        path_join(p, sizeof p, state_dir(), "frames");
        FILE *f = fopen(p, "w");
        if (f) {
            fprintf(f, "frames=%lu health=%d\n",
                    wtfg3_frames_flowed, wtfg3_health_active);
            fclose(f);
        }
        sleep(1);
    }
    return NULL;
}

static void run_watchdog(void)
{
    for (int i = 0; i < SURVIVE_S && !g_exiting; i++)
        sleep(1);
    if (g_exiting || g_main_lock_fd < 0) return; /* workers never write boot state */

    /* Render-aware: the UI is not "clean" just because the pid survived.
     * If a health producer is loaded (display-hook/overlay), wait for at
     * least one presented frame before clearing the crash counter. */
    if (loader_is_ui() && wtfg3_health_active) {
        for (int i = 0; i < HEALTH_WAIT_S && !g_exiting && wtfg3_frames_flowed == 0; i++)
            sleep(1);
        if (g_exiting) return;
        if (wtfg3_frames_flowed == 0) {
            log_line("crash-guard: UI alive but 0 frames after %ds -> NOT clean",
                     SURVIVE_S + HEALTH_WAIT_S);
            return; /* leave unclean=1; field_daemon sees frames=0 */
        }
    }

    char p[512];
    path_join(p, sizeof p, state_dir(), "state");
    FILE *f = fopen(p, "w");
    if (f) {
        fprintf(f, "last_start=%ld\nunclean=0\ncrashes=0\n", (long)time(NULL));
        fclose(f);
    }
    log_line("crash-guard: boot marked clean after %ds (frames=%lu)",
             SURVIVE_S, wtfg3_frames_flowed);
}

static void *watchdog(void *arg)
{
    (void)arg;
    run_watchdog();
    return NULL;
}

/* ── Mod discovery + load (LD_PRELOAD path — upstream N3+G3 identical) ── */
static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Per-process mod selection (our take on natartos's enabled/<so> markers,
 * mods/host/dji_sys-inject.md): the UI keeps the historical behavior (every
 * .so in the mods dir); any other target loads mods ONLY from
 * <state_dir>/preload.<exe>.list (one per line), none without it. */
static int exe_basename(char *out, size_t n)
{
    char cmd[256];
    int fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return -1;
    ssize_t r = read(fd, cmd, sizeof cmd - 1);
    close(fd);
    if (r <= 0) return -1;
    cmd[r] = 0; /* argv[0] is the first NUL-terminated string */
    const char *b = strrchr(cmd, '/');
    snprintf(out, n, "%s", b ? b + 1 : cmd);
    return 0;
}

static int listed_in(const char *name, const char *listpath)
{
    FILE *f = fopen(listpath, "r");
    if (!f) return 0;
    char line[128];
    int hit = 0;
    while (fgets(line, sizeof line, f))
    {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r' ||
                     line[l - 1] == ' ')) line[--l] = 0;
        if (l && !strcmp(line, name)) { hit = 1; break; }
    }
    fclose(f);
    return hit;
}

static int load_mods_ld_preload(void)
{
    char dir[512];
    wtfg3_resolve_mods_dir(WTFG3_LOAD_LD_PRELOAD, state_dir(), dir, sizeof dir);

    char exe[128], listpath[512];
    int have_list = 0;
    if (exe_basename(exe, sizeof exe) == 0) {
        snprintf(listpath, sizeof listpath, "%s/preload.%s.list", state_dir(), exe);
        have_list = access(listpath, F_OK) == 0;
        if (have_list) log_line("per-process list: %s", listpath);
        else if (strcmp(exe, "dji_glasses")) {
            /* dji_sys is a fork-server: every duss worker inherits the
             * preload, and pre-per-process lists each worker loaded all
             * mods (live finding 2026-12-03: fork-storm; session reverted
             * with setprop dji.system_service 1). Non-UI targets opt in
             * mod by mod via preload.<exe>.list; no file = no mods. */
            log_line("mods: none for %s (no preload.%s.list)", exe, exe);
            return 0;
        }
    }

    DIR *d = opendir(dir);
    if (!d) { log_line("mods: dir not found: %s", dir); return 0; }

    char *names[MAX_MODS];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < MAX_MODS) {
        size_t l = strlen(e->d_name);
        if (l > 3 && !strcmp(e->d_name + l - 3, ".so"))
            names[n++] = strdup(e->d_name);
    }
    closedir(d);
    if (n > 1)
        qsort(names, (size_t)n, sizeof names[0], cmp_str);

    int loaded = 0;
    /* Skip the loader's own .so if it happens to live in the mods dir
     * (flat /vendor layout: /vendor/libwtfg3_loader.so beside mod_*.so). */
    const char *loader_name = WTFG3_LOADER_DEFAULT_NAME;
    for (int i = 0; i < n; i++) {
        if (g_exiting) { free(names[i]); continue; }
        if (!strcmp(names[i], loader_name)) {
            log_line("mod %s: loader itself, skipped", names[i]);
            free(names[i]); continue;
        }
        if (have_list && !listed_in(names[i], listpath)) {
            log_line("mod %s: not in %s list, skipped", names[i], exe);
            free(names[i]); continue;
        }
        if (!wtfg3_marker_enabled(state_dir(), names[i])) {
            log_line("mod %s: no enabled marker, skipped", names[i]);
            free(names[i]); continue;
        }
        char path[1024];
        path_join(path, sizeof path, dir, names[i]);
        void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!h) { log_line("mod %s: dlopen failed: %s", names[i], dlerror()); free(names[i]); continue; }
        entry_fn fn = (entry_fn)dlsym(h, "wtfg3_mod_entry");
        if (!fn) { log_line("mod %s: no wtfg3_mod_entry, skipped", names[i]); dlclose(h); free(names[i]); continue; }
        const wtfg3_mod_t *m = fn();
        if (!m || m->api_version != WTFG3_MOD_API_VERSION) {
            log_line("mod %s: api_version mismatch (mod=%u loader=%u), skipped",
                     names[i], m ? m->api_version : 0, WTFG3_MOD_API_VERSION);
            dlclose(h); free(names[i]); continue;
        }
        int rc = m->init ? m->init() : 0;
        if (rc != 0) { log_line("mod %s (%s v%s): init rc=%d, disabled for session",
                                m->name, names[i], m->version, rc); dlclose(h); free(names[i]); continue; }
        pthread_mutex_lock(&g_state_mu);
        if (g_nmods < MAX_MODS) {
            g_handles[g_nmods] = h;
            g_mods[g_nmods] = (wtfg3_mod_t *)m;
            g_nmods++;
        }
        pthread_mutex_unlock(&g_state_mu);
        loaded++;
        log_line("mod loaded: %s v%s (%s)", m->name, m->version, names[i]);
        if (m->register_menu)
            m->register_menu(m->name, NULL, NULL); /* menu bridge: placeholder */
        free(names[i]);
    }
    return loaded;
}

/* ── Entry points ─────────────────────────────────────────────────────── */
/* Clear runtime flags (rt-*, see api.h/README "Runtime vs persistent flags").
 * Persistent flags (plain <mod-id>, DISABLED) survive — they carry user
 * intent. Stale runtime flags must not: natartos had a stale overlay flag
 * cause an eternal cleanup->restart loop across respawns. */
static void clear_runtime_flags_ld_preload(void)
{
    const char *dir = state_dir();
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "rt-", 3) != 0) continue;
        char p[512];
        path_join(p, sizeof p, dir, e->d_name);
        if (unlink(p) == 0)
            log_line("rt-flag cleared: %s", e->d_name);
    }
    closedir(d);
}

static void *loader_self_lib_worker(void *arg)
{
    (void)arg;
    snprintf(g_self_state_dir, sizeof g_self_state_dir, "%s", state_dir());
    const char *sd = g_self_state_dir;
    g_self_lib_active = 1;

    int default_total = WTFG3_SELF_LIB_GUARD_DELAY_MS + WTFG3_SELF_LIB_MODS_DELAY_MS;
    int total_delay = wtfg3_parse_delay_ms(
        getenv("WTFG3_SELF_LIB_DELAY_MS"), default_total, WTFG3_SELF_LIB_MAX_DELAY_MS);
    int guard_delay = total_delay < WTFG3_SELF_LIB_GUARD_DELAY_MS
                      ? total_delay
                      : WTFG3_SELF_LIB_GUARD_DELAY_MS;
    int mods_delay = total_delay - guard_delay;

    /* Stage 1: let libduml_frwk.so's duss_sketch_initialize() unwind all
     * self_lib dlopen() calls cleanly before arming the raw-syscall crash guard. */
    self_lib_sleep_ms(guard_delay);
    if (g_exiting) return NULL;

    mkdir(sd, 0755);
    self_lib_log(sd, "=== wtfg3-mods loader start, pid %d, mode=self_lib ===", (int)getpid());
    self_lib_log(sd, "mctutorial-guard: %s (profile=%s)",
                 wtfg3_mct_status_name(g_mct_result.status),
                 g_mct_result.profile ? g_mct_result.profile->name : "none");

    if (!self_lib_crash_guard_allows(sd)) {
        self_lib_log(sd, "mods skipped, running stock");
        return NULL;
    }

    /* Stage 2: wait until dji_glasses finishes gs_gui_init (dlopen libew_gls.so),
     * ew_gui_start(), and initial UI bring-up before scanning/loading mods. */
    self_lib_sleep_ms(mods_delay);
    if (g_exiting) return NULL;

    self_lib_log(sd, "self-lib: post-init settle complete, scanning mods");

    int cleared = wtfg3_clear_rt_flags(sd);
    if (cleared > 0)
        self_lib_log(sd, "rt-flags cleared: %d", cleared);

    int n = self_lib_load_mods(sd);
    self_lib_log(sd, "mods loaded: %d", n);

    if (g_main_lock_fd >= 0) {
        self_lib_write_frames_once(
            sd, __atomic_load_n(&wtfg3_frames_flowed, __ATOMIC_RELAXED), wtfg3_health_active);
        if (n > 0) {
            pthread_t hth;
            if (pthread_create(&hth, NULL, self_lib_health_writer, NULL) == 0)
                pthread_detach(hth);
        }
    }

    self_lib_run_watchdog(sd);
    return NULL;
}

__attribute__((constructor))
static void wtfg3_loader_ctor(void)
{
    /* Determine load mode without invoking dladdr() on the standard paths
     * (LD_PRELOAD absent => self_lib; LD_PRELOAD contains libwtfg3_loader.so => LD_PRELOAD). */
    const char *ld_preload = getenv("LD_PRELOAD");
    wtfg3_load_mode_t mode = WTFG3_LOAD_SELF_LIB;
    if (ld_preload && *ld_preload) {
        mode = wtfg3_detect_load_mode(ld_preload, NULL);
        if (mode == WTFG3_LOAD_SELF_LIB) {
            char self_base[128];
            self_path_and_basename(self_base, sizeof self_base);
            mode = wtfg3_detect_load_mode(ld_preload, self_base);
        }
    }

    if (mode == WTFG3_LOAD_SELF_LIB) {
        /* Guard against non-target processes and re-entry, then check the
         * raw-syscall kill-switch before touching pthread. */
        if (!self_lib_exe_is_target()) return;
        if (early_disabled_present()) return;
        if (__atomic_exchange_n(&g_self_lib_started, 1, __ATOMIC_ACQ_REL) != 0) return;

        g_self_ctor_mono_ms = self_lib_mono_ms();
        /* Before init_core(): make McTutorial::Manager start zeroed (G3 38460). */
        mct_guard_run();
        pthread_t th;
        if (pthread_create(&th, NULL, loader_self_lib_worker, NULL) == 0) {
            pthread_detach(th);
            return;
        }
        /* Fail closed if worker thread cannot be created rather than re-entering
         * bionic's dynamic linker lock synchronously inside dlopen(). */
        return;
    }

    /* ── LD_PRELOAD path (shared N3+G3, identical to upstream c140dbf) ── */
    char logp[512];
    snprintf(logp, sizeof logp, "%s/loader.log", state_dir());
    mkdir(state_dir(), 0755);
    g_log = fopen(logp, "a");
    if (!g_log) return;
    log_line("=== wtfg3-mods loader start, pid %d ===", (int)getpid());

    clear_runtime_flags_ld_preload();
    if (!crash_guard_allows()) { log_line("mods skipped, running stock"); return; }

    /* Resolve dlopen/pthread lazily — we are already inside the dynamic
     * linker when LD_PRELOADed, so plain dlopen works on glibc/bionic. */
    int n = load_mods_ld_preload();
    log_line("mods loaded: %d", n);

    pthread_t th;
    if (pthread_create(&th, NULL, watchdog, NULL) == 0)
        pthread_detach(th);
    if (pthread_create(&th, NULL, health_writer, NULL) == 0)
        pthread_detach(th);
}

__attribute__((destructor))
static void wtfg3_loader_dtor(void)
{
    g_exiting = 1;
    pthread_mutex_lock(&g_state_mu);
    for (int i = 0; i < g_nmods; i++)
        if (g_mods[i] && g_mods[i]->exit) g_mods[i]->exit();
    if (g_log) {
        log_line("=== wtfg3-mods loader exit ===");
        fclose(g_log);
        g_log = NULL;
    } else if (g_self_lib_active && g_self_state_dir[0]) {
        self_lib_log(g_self_state_dir, "=== wtfg3-mods loader exit ===");
    }
    pthread_mutex_unlock(&g_state_mu);
}
