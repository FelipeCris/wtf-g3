/*
 * wtfg3-mods loader pure helpers — MIT, original code for OpenDJI.
 *
 * Header-only portable logic shared between mods/loader/loader.c (aarch64
 * bionic API 28) and mods/loader/test_loader.c (host gcc/clang) so load-mode
 * detection, mods_dir resolution, mod candidate filtering, crash-guard state
 * parsing/stepping, and runtime-flag cleanup are unit-tested directly against
 * the exact code shipped to the goggles.
 *
 * Device scope (CONTRIBUTING.md §9):
 *   - WTFG3_LOAD_LD_PRELOAD keeps upstream N3+G3 behavior identical (c140dbf).
 *   - WTFG3_LOAD_SELF_LIB adds G3 (e3t_zv902, fw 1400/1600) ro.boot.json
 *     persistence helpers without altering the LD_PRELOAD path.
 */
#ifndef WTFG3_LOADER_CONFIG_H
#define WTFG3_LOADER_CONFIG_H

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define WTFG3_DEFAULT_STATE_DIR        "/data/local/tmp/wtfg3"
#define WTFG3_DEFAULT_MODS_DIR         "/vendor/wtfg3/mods"
#define WTFG3_SELF_LIB_MODS_VENDOR_SUB "/vendor/lib64/wtfg3-mods"
#define WTFG3_SELF_LIB_MODS_LEGACY     "/vendor/wtfg3/mods"
#define WTFG3_SELF_LIB_MODS_FLAT       "/vendor"
#define WTFG3_LOADER_DEFAULT_NAME      "libwtfg3_loader.so"

#define WTFG3_CRASH_LIMIT              5
#define WTFG3_CRASH_WINDOW_S           120
#define WTFG3_SURVIVE_S                30
#define WTFG3_HEALTH_WAIT_S            30

/* G3 self_lib stability defaults (two-stage post-dlopen settle):
 *   - Guard stage (500 ms): after libduml_frwk.so finishes duss_sketch_initialize(),
 *     arm the flock/state crash guard early enough to catch early startup crashes.
 *   - Mods stage (+4500 ms, total 5000 ms): wait until gs_gui_init (dlopen libew_gls.so),
 *     ew_gui_start(), and initial UI bring-up settle before scanning/loading mods. */
#define WTFG3_SELF_LIB_TARGET_EXE      "dji_glasses"
#define WTFG3_SELF_LIB_GUARD_DELAY_MS  500
#define WTFG3_SELF_LIB_MODS_DELAY_MS   4500
#define WTFG3_SELF_LIB_MAX_DELAY_MS    60000

typedef enum wtfg3_load_mode {
    WTFG3_LOAD_SELF_LIB   = 0, /* dlopen()ed by stock libduml_frwk.so via ro.boot.json self_lib */
    WTFG3_LOAD_LD_PRELOAD = 1  /* loaded via LD_PRELOAD environment variable (N3+G3 shared) */
} wtfg3_load_mode_t;

typedef enum wtfg3_mods_src {
    WTFG3_MODS_SRC_ENV      = 1, /* WTFG3_MODS_DIR environment variable */
    WTFG3_MODS_SRC_FILE     = 2, /* <state_dir>/mods_dir config file (self_lib only) */
    WTFG3_MODS_SRC_FALLBACK = 3, /* first existing /vendor fallback dir (self_lib only) */
    WTFG3_MODS_SRC_DEFAULT  = 4  /* static default directory */
} wtfg3_mods_src_t;

typedef struct wtfg3_crash_state {
    long last_start;
    long crashes;
    long unclean;
    long last_pid;
} wtfg3_crash_state_t;

static inline int wtfg3_is_dir(const char *path)
{
    struct stat st;
    if (!path || !*path) return 0;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Strip trailing path separators in-place (preserving root "/"). */
static inline void wtfg3_strip_trailing_slashes(char *s)
{
    size_t len;
    if (!s) return;
    len = strlen(s);
    while (len > 1 && (s[len - 1] == '/' || s[len - 1] == '\\')) {
        s[--len] = '\0';
    }
}

/* Detect whether the loader was brought in via LD_PRELOAD or via stock
 * libduml_frwk.so self_lib dlopen(). Matches exact basenames of whitespace-
 * or colon-delimited tokens in LD_PRELOAD so unrelated preloads (or partial
 * prefix matches) do not misclassify self_lib as LD_PRELOAD. */
static inline wtfg3_load_mode_t wtfg3_detect_load_mode(
    const char *ld_preload_env, const char *self_basename)
{
    const char *p;
    if (!ld_preload_env || !*ld_preload_env) return WTFG3_LOAD_SELF_LIB;

    p = ld_preload_env;
    while (*p) {
        const char *tok_start;
        const char *tok_end;
        const char *base;
        size_t base_len;

        while (*p == ' ' || *p == '\t' || *p == ':') p++;
        if (!*p) break;
        tok_start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ':') p++;
        tok_end = p;

        base = tok_start;
        for (const char *q = tok_start; q < tok_end; q++) {
            if (*q == '/') base = q + 1;
        }
        base_len = (size_t)(tok_end - base);

        if (base_len == strlen(WTFG3_LOADER_DEFAULT_NAME) &&
            memcmp(base, WTFG3_LOADER_DEFAULT_NAME, base_len) == 0) {
            return WTFG3_LOAD_LD_PRELOAD;
        }
        if (self_basename && *self_basename &&
            base_len == strlen(self_basename) &&
            memcmp(base, self_basename, base_len) == 0) {
            return WTFG3_LOAD_LD_PRELOAD;
        }
    }
    return WTFG3_LOAD_SELF_LIB;
}

/* Read first non-empty, non-comment line from <state_dir>/mods_dir.
 * Returns 1 if a valid path was written to out, 0 otherwise. */
static inline int wtfg3_read_mods_dir_file(const char *state_dir, char *out, size_t out_sz)
{
    char cfg_path[1024];
    FILE *f;
    char line[512];
    int found = 0;
    int n;

    if (!state_dir || !*state_dir || !out || out_sz < 2) return 0;
    n = snprintf(cfg_path, sizeof cfg_path, "%s/mods_dir", state_dir);
    if (n < 0 || (size_t)n >= sizeof cfg_path) return 0;
    f = fopen(cfg_path, "r");
    if (!f) return 0;

    while (fgets(line, sizeof line, f)) {
        char *p = line;
        size_t l;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == '\0' || *p == '#') continue;
        l = strlen(p);
        while (l > 0 && (p[l - 1] == ' ' || p[l - 1] == '\t' ||
                         p[l - 1] == '\r' || p[l - 1] == '\n')) {
            p[--l] = '\0';
        }
        if (l > 0) {
            snprintf(out, out_sz, "%s", p);
            wtfg3_strip_trailing_slashes(out);
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Resolve the mods directory for a given load mode.
 *
 * WTFG3_LOAD_LD_PRELOAD (upstream N3+G3 identical):
 *   1. env_val (WTFG3_MODS_DIR) verbatim if non-empty
 *   2. WTFG3_DEFAULT_MODS_DIR ("/vendor/wtfg3/mods")
 *   Never reads <state_dir>/mods_dir or falls back to /vendor.
 *
 * WTFG3_LOAD_SELF_LIB (G3 boot-persistent additive):
 *   1. env_val (WTFG3_MODS_DIR) if non-empty
 *   2. <state_dir>/mods_dir config file
 *   3. First existing directory in fallbacks[] (default:
 *      /vendor/lib64/wtfg3-mods, /vendor/wtfg3/mods, /vendor)
 *   4. Static default fallback (/vendor/lib64/wtfg3-mods)
 */
static inline wtfg3_mods_src_t wtfg3_resolve_mods_dir_for_mode(
    wtfg3_load_mode_t mode,
    const char *env_val,
    const char *state_dir,
    const char *const *fallbacks,
    size_t n_fallbacks,
    char *out,
    size_t out_sz)
{
    if (mode == WTFG3_LOAD_LD_PRELOAD) {
        if (env_val && *env_val) {
            snprintf(out, out_sz, "%s", env_val);
            return WTFG3_MODS_SRC_ENV;
        }
        snprintf(out, out_sz, "%s", WTFG3_DEFAULT_MODS_DIR);
        return WTFG3_MODS_SRC_DEFAULT;
    }

    if (env_val && *env_val) {
        snprintf(out, out_sz, "%s", env_val);
        wtfg3_strip_trailing_slashes(out);
        return WTFG3_MODS_SRC_ENV;
    }
    if (wtfg3_read_mods_dir_file(state_dir, out, out_sz)) {
        return WTFG3_MODS_SRC_FILE;
    }
    for (size_t i = 0; i < n_fallbacks; i++) {
        if (fallbacks[i] && wtfg3_is_dir(fallbacks[i])) {
            snprintf(out, out_sz, "%s", fallbacks[i]);
            wtfg3_strip_trailing_slashes(out);
            return WTFG3_MODS_SRC_FALLBACK;
        }
    }
    snprintf(out, out_sz, "%s",
             (n_fallbacks > 0 && fallbacks[0]) ? fallbacks[0] : WTFG3_SELF_LIB_MODS_VENDOR_SUB);
    wtfg3_strip_trailing_slashes(out);
    return WTFG3_MODS_SRC_DEFAULT;
}

static inline wtfg3_mods_src_t wtfg3_resolve_mods_dir(
    wtfg3_load_mode_t mode, const char *state_dir, char *out, size_t out_sz)
{
    static const char *const k_fallbacks[] = {
        WTFG3_SELF_LIB_MODS_VENDOR_SUB,
        WTFG3_SELF_LIB_MODS_LEGACY,
        WTFG3_SELF_LIB_MODS_FLAT
    };
    return wtfg3_resolve_mods_dir_for_mode(
        mode, getenv("WTFG3_MODS_DIR"), state_dir,
        k_fallbacks, sizeof(k_fallbacks) / sizeof(k_fallbacks[0]),
        out, out_sz);
}

/* Shared vendor library dirs (/vendor/lib64, /vendor/lib) hold stock HAL
 * libraries; when configured as mods_dir in self_lib mode, only load
 * explicitly prefixed wtfg3 mods (mod_*.so or wtfg3_*.so) so stock vendor
 * libraries are never dlopen()ed or counted against MAX_MODS. */
static inline int wtfg3_dir_requires_mod_prefix(const char *mods_dir)
{
    char norm[512];
    size_t len;
    const char *s64 = "/vendor/lib64";
    const char *s32 = "/vendor/lib";
    size_t l64 = 13;
    size_t l32 = 11;

    if (!mods_dir || !*mods_dir) return 0;
    snprintf(norm, sizeof norm, "%s", mods_dir);
    wtfg3_strip_trailing_slashes(norm);
    len = strlen(norm);
    if (len >= l64 && strcmp(norm + len - l64, s64) == 0) return 1;
    if (len >= l32 && strcmp(norm + len - l32, s32) == 0) return 1;
    return 0;
}

/* Decide whether directory entry `name` under `mods_dir` is a mod candidate.
 * In LD_PRELOAD mode this matches upstream: any *.so except libwtfg3_loader.so.
 * In self_lib mode it also excludes self_basename and enforces mod_/wtfg3_
 * prefixes inside shared /vendor/lib{,64} directories. */
static inline int wtfg3_is_mod_candidate(
    wtfg3_load_mode_t mode,
    const char *mods_dir,
    const char *name,
    const char *self_basename)
{
    size_t l;
    if (!name) return 0;
    l = strlen(name);
    if (l <= 3 || strcmp(name + l - 3, ".so") != 0) return 0;
    if (strcmp(name, WTFG3_LOADER_DEFAULT_NAME) == 0) return 0;

    if (mode == WTFG3_LOAD_LD_PRELOAD) {
        return 1;
    }

    if (self_basename && *self_basename && strcmp(name, self_basename) == 0)
        return 0;
    if (wtfg3_dir_requires_mod_prefix(mods_dir)) {
        if (strncmp(name, "mod_", 4) != 0 && strncmp(name, "wtfg3_", 5) != 0)
            return 0;
    }
    return 1;
}

/* Parse key=value crash-guard state file safely line by line.
 * Tolerates blank lines, trailing CR/LF, and unknown/malformed lines. */
static inline void wtfg3_crash_state_parse(FILE *f, wtfg3_crash_state_t *st)
{
    char line[128];
    memset(st, 0, sizeof *st);
    if (!f) return;

    while (fgets(line, sizeof line, f)) {
        char key[32];
        long val = 0;
        if (sscanf(line, "%31[^=\r\n]=%ld", key, &val) == 2) {
            if (!strcmp(key, "last_start")) st->last_start = val;
            else if (!strcmp(key, "crashes")) st->crashes = val;
            else if (!strcmp(key, "unclean")) st->unclean = val;
            else if (!strcmp(key, "last_pid")) st->last_pid = val;
        }
    }
}

/* Evaluate one boot transition of the flock crash guard (exact upstream
 * state machine from loader.c c140dbf).
 * Returns 1 if mods are allowed to load, 0 if crash_limit was tripped. */
static inline int wtfg3_crash_guard_step(
    const wtfg3_crash_state_t *prev,
    int am_main,
    long now,
    long pid,
    long crash_window_s,
    long crash_limit,
    wtfg3_crash_state_t *next,
    int *tripped)
{
    long crashes = prev->crashes;
    *tripped = 0;

    if (am_main && prev->last_pid != pid) {
        if (prev->unclean && now - prev->last_start <= crash_window_s) {
            crashes++;
            if (crashes >= crash_limit) {
                *tripped = 1;
                next->last_start = now;
                next->unclean = 1;
                next->crashes = crashes;
                next->last_pid = pid;
                return 0;
            }
        } else if (now - prev->last_start > crash_window_s) {
            crashes = 0;
        }
    }

    next->last_start = now;
    next->unclean = 1;
    next->crashes = crashes;
    next->last_pid = pid;
    return 1;
}

/* Check whether an executable path (e.g. from readlink("/proc/self/exe")) has
 * a basename exactly matching expected_basename (e.g. "dji_glasses"). */
static inline int wtfg3_exe_matches_target(
    const char *exe_path, const char *expected_basename)
{
    const char *slash;
    const char *base;

    if (!exe_path || !*exe_path || !expected_basename || !*expected_basename)
        return 0;
    slash = strrchr(exe_path, '/');
    base = slash ? slash + 1 : exe_path;
    if (!*base) return 0;
    return strcmp(base, expected_basename) == 0;
}

/* Parse a non-negative millisecond delay override from an env string, clamping
 * to [0, max_ms]. Returns fallback_ms on NULL, empty, or malformed input. */
static inline int wtfg3_parse_delay_ms(
    const char *env_val, int fallback_ms, int max_ms)
{
    long acc = 0;
    const char *p;

    if (!env_val || !*env_val) return fallback_ms;
    p = env_val;
    if (*p < '0' || *p > '9') return fallback_ms;
    while (*p >= '0' && *p <= '9') {
        if (acc <= max_ms)
            acc = acc * 10 + (*p - '0');
        p++;
    }
    if (*p != '\0') return fallback_ms;
    if (acc < 0) return 0;
    if (acc > max_ms) return max_ms;
    return (int)acc;
}

/* Parse <state_dir>/mods_dir content from an in-memory buffer (no stdio).
 * Skips leading whitespace, blank lines, and '#' comments; strips trailing
 * whitespace and trailing path slashes. Returns 1 if a path was extracted. */
static inline int wtfg3_parse_mods_dir_buf(
    const char *buf, size_t len, char *out, size_t out_sz)
{
    size_t pos = 0;

    if (!buf || len == 0 || !out || out_sz < 2) return 0;
    while (pos < len) {
        size_t line_start = pos;
        size_t line_end;
        size_t s, e, copy_len;

        while (pos < len && buf[pos] != '\n') pos++;
        line_end = pos;
        if (pos < len && buf[pos] == '\n') pos++;

        s = line_start;
        while (s < line_end && (buf[s] == ' ' || buf[s] == '\t' || buf[s] == '\r'))
            s++;
        if (s >= line_end || buf[s] == '#') continue;

        e = line_end;
        while (e > s && (buf[e - 1] == ' ' || buf[e - 1] == '\t' || buf[e - 1] == '\r'))
            e--;
        if (e <= s) continue;

        copy_len = e - s;
        if (copy_len >= out_sz) copy_len = out_sz - 1;
        memcpy(out, buf + s, copy_len);
        out[copy_len] = '\0';
        wtfg3_strip_trailing_slashes(out);
        return out[0] != '\0';
    }
    return 0;
}

/* Parse key=value crash-guard state from an in-memory buffer (no stdio/sscanf).
 * Tolerates blank lines, CR/LF, missing trailing newline, unknown/malformed lines. */
static inline void wtfg3_crash_state_parse_buf(
    const char *buf, size_t len, wtfg3_crash_state_t *st)
{
    size_t pos = 0;

    memset(st, 0, sizeof *st);
    if (!buf || len == 0) return;

    while (pos < len) {
        size_t line_start = pos;
        size_t line_end, eq;
        size_t klen, vpos;
        int neg = 0;
        long val = 0;
        int digits = 0;

        while (pos < len && buf[pos] != '\n') pos++;
        line_end = pos;
        if (pos < len && buf[pos] == '\n') pos++;
        while (line_end > line_start && buf[line_end - 1] == '\r')
            line_end--;
        if (line_end <= line_start) continue;

        eq = line_start;
        while (eq < line_end && buf[eq] != '=') eq++;
        if (eq >= line_end || eq == line_start) continue;

        klen = eq - line_start;
        vpos = eq + 1;
        if (vpos < line_end && (buf[vpos] == '-' || buf[vpos] == '+')) {
            neg = (buf[vpos] == '-');
            vpos++;
        }
        while (vpos < line_end && buf[vpos] >= '0' && buf[vpos] <= '9') {
            val = val * 10 + (buf[vpos] - '0');
            digits = 1;
            vpos++;
        }
        if (!digits) continue;
        if (neg) val = -val;

        if (klen == 10 && memcmp(buf + line_start, "last_start", 10) == 0)
            st->last_start = val;
        else if (klen == 7 && memcmp(buf + line_start, "crashes", 7) == 0)
            st->crashes = val;
        else if (klen == 7 && memcmp(buf + line_start, "unclean", 7) == 0)
            st->unclean = val;
        else if (klen == 8 && memcmp(buf + line_start, "last_pid", 8) == 0)
            st->last_pid = val;
    }
}

/* Lexicographical in-place insertion sort for a stack-allocated mod name table
 * (avoids strdup/free/qsort inside dji_glasses self_lib mode). */
static inline void wtfg3_sort_name_table(char names[][128], int count)
{
    for (int i = 1; i < count; i++) {
        char key[128];
        int j = i - 1;
        memcpy(key, names[i], sizeof key);
        while (j >= 0 && strcmp(names[j], key) > 0) {
            memcpy(names[j + 1], names[j], sizeof key);
            j--;
        }
        memcpy(names[j + 1], key, sizeof key);
    }
}

/* Clear runtime flags (rt-*) under state_dir, leaving persistent flags and
 * DISABLED untouched. Returns number of files unlinked. */
static inline int wtfg3_clear_rt_flags(const char *state_dir)
{
    DIR *d = opendir(state_dir);
    struct dirent *e;
    int removed = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char p[1024];
        int n;
        if (strncmp(e->d_name, "rt-", 3) != 0) continue;
        n = snprintf(p, sizeof p, "%s/%s", state_dir, e->d_name);
        if (n < 0 || (size_t)n >= sizeof p) continue;
        if (unlink(p) == 0) removed++;
    }
    closedir(d);
    return removed;
}

#endif /* WTFG3_LOADER_CONFIG_H */
