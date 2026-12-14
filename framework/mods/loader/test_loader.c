/*
 * Host unit tests for mods/loader/loader_config.h (MIT, OpenDJI).
 *
 * Exercises:
 *   1. Load-mode detection (LD_PRELOAD vs self_lib, exact token basename matching)
 *   2. mods_dir resolution in self_lib mode (env -> file -> /vendor fallbacks -> default)
 *   3. LD_PRELOAD upstream equivalence (N3+G3 shared path unchanged vs c140dbf)
 *   4. Mod candidate filtering (loader exclusion, mod_/wtfg3_ prefix in /vendor/lib{,64})
 *   5. Crash-guard state parser (valid, CRLF, malformed/unknown lines)
 *   6. Crash-guard step transitions (clean, unclean, window reset, worker, re-exec, trip)
 *   7. Runtime flag cleanup (rt-* removed, persistent flags and DISABLED preserved)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define WTFG3_MKDIR(p) _mkdir(p)
#else
#define WTFG3_MKDIR(p) mkdir((p), 0755)
#endif

#include "loader_config.h"

static int g_pass;
static int g_fail;

#define CHECK(cond, msg) do { \
    if (cond) { \
        g_pass++; \
    } else { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_fail++; \
    } \
} while (0)

static int make_temp_dir(char *out, size_t out_sz, const char *tag)
{
    const char *base = getenv("TMPDIR");
    if (!base || !*base) base = getenv("TEMP");
    if (!base || !*base) base = getenv("TMP");
    if (!base || !*base) base = "/tmp";
    snprintf(out, out_sz, "%s/wtfg3_test_%s_%ld", base, tag, (long)getpid());
    /* Create fresh directory (ignore EEXIST if reused). */
    WTFG3_MKDIR(out);
    return wtfg3_is_dir(out);
}

static void write_text_file(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "FAIL: cannot open %s for write\n", path);
        g_fail++;
        return;
    }
    fputs(content, f);
    fclose(f);
}

static void test_detect_load_mode(void)
{
    CHECK(wtfg3_detect_load_mode(NULL, "libwtfg3_loader.so") == WTFG3_LOAD_SELF_LIB,
          "NULL LD_PRELOAD -> self_lib");
    CHECK(wtfg3_detect_load_mode("", "libwtfg3_loader.so") == WTFG3_LOAD_SELF_LIB,
          "empty LD_PRELOAD -> self_lib");
    CHECK(wtfg3_detect_load_mode("/vendor/libwtfg3_loader.so", "libwtfg3_loader.so")
          == WTFG3_LOAD_LD_PRELOAD,
          "flat /vendor/libwtfg3_loader.so -> LD_PRELOAD");
    CHECK(wtfg3_detect_load_mode("/vendor/mod_display-hook.so:/vendor/libwtfg3_loader.so",
                                "libwtfg3_loader.so") == WTFG3_LOAD_LD_PRELOAD,
          "colon-separated LD_PRELOAD with loader -> LD_PRELOAD");
    CHECK(wtfg3_detect_load_mode("/vendor/libwtfg3_loader.so /vendor/mod_display-hook.so",
                                "libwtfg3_loader.so") == WTFG3_LOAD_LD_PRELOAD,
          "space-separated LD_PRELOAD (install_mods.py format) -> LD_PRELOAD");
    CHECK(wtfg3_detect_load_mode("/vendor/mod_display-hook.so", "libwtfg3_loader.so")
          == WTFG3_LOAD_SELF_LIB,
          "unrelated LD_PRELOAD without loader -> self_lib");
    CHECK(wtfg3_detect_load_mode("/vendor/libwtfg3_loader.so.bak", "libwtfg3_loader.so")
          == WTFG3_LOAD_SELF_LIB,
          "partial suffix mismatch must not match loader");
    CHECK(wtfg3_detect_load_mode("/vendor/libcustom_loader.so", "libcustom_loader.so")
          == WTFG3_LOAD_LD_PRELOAD,
          "custom self_basename match -> LD_PRELOAD");
}

static void test_ld_preload_upstream_equivalence(void)
{
    /* CONTRIBUTING.md §9: demonstrate that the shared LD_PRELOAD path (N3+G3)
     * behaves identically to upstream c140dbf even when self_lib config files
     * or /vendor fallback dirs exist on disk. */
    char root[256], state[384], fb_dir[384], cfg[512], out[512];
    if (!make_temp_dir(root, sizeof root, "ldp")) {
        CHECK(0, "create temp root for LD_PRELOAD equivalence");
        return;
    }
    snprintf(state, sizeof state, "%s/state", root);
    snprintf(fb_dir, sizeof fb_dir, "%s/vendor_fallback", root);
    WTFG3_MKDIR(state);
    WTFG3_MKDIR(fb_dir);
    snprintf(cfg, sizeof cfg, "%s/mods_dir", state);
    write_text_file(cfg, "/vendor/lib64/wtfg3-mods\n");

    const char *fbs[] = { fb_dir };

    /* 1. Unset WTFG3_MODS_DIR in LD_PRELOAD MUST ignore mods_dir file and fallbacks
     *    and return upstream DEFAULT_MODS_DIR ("/vendor/wtfg3/mods"). */
    wtfg3_mods_src_t src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_LD_PRELOAD, NULL, state, fbs, 1, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_DEFAULT && strcmp(out, "/vendor/wtfg3/mods") == 0,
          "LD_PRELOAD unset env returns exact upstream /vendor/wtfg3/mods");

    /* 2. Set WTFG3_MODS_DIR in LD_PRELOAD returns env verbatim. */
    src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_LD_PRELOAD, "/vendor", state, fbs, 1, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_ENV && strcmp(out, "/vendor") == 0,
          "LD_PRELOAD env WTFG3_MODS_DIR=/vendor returned verbatim");

    /* 3. Candidate filtering in LD_PRELOAD allows arbitrary *.so (even in /vendor/lib64)
     *    except libwtfg3_loader.so — exact upstream behavior. */
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_LD_PRELOAD, "/vendor/lib64", "custom.so", NULL) == 1,
          "LD_PRELOAD accepts arbitrary *.so (no self_lib prefix restriction)");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_LD_PRELOAD, "/vendor", "libwtfg3_loader.so", NULL) == 0,
          "LD_PRELOAD skips libwtfg3_loader.so");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_LD_PRELOAD, "/vendor", "readme.txt", NULL) == 0,
          "LD_PRELOAD ignores non-.so");

    unlink(cfg);
    rmdir(state);
    rmdir(fb_dir);
    rmdir(root);
}

static void test_self_lib_mods_dir_and_candidates(void)
{
    char root[256], state[384], fb1[384], fb2[384], cfg[512], out[512];
    if (!make_temp_dir(root, sizeof root, "selflib")) {
        CHECK(0, "create temp root for self_lib tests");
        return;
    }
    snprintf(state, sizeof state, "%s/state", root);
    snprintf(fb1, sizeof fb1, "%s/fb_missing", root);
    snprintf(fb2, sizeof fb2, "%s/fb_vendor", root);
    WTFG3_MKDIR(state);
    WTFG3_MKDIR(fb2);

    const char *fbs[] = { fb1, fb2 };

    /* 1. Env wins over file and fallbacks. */
    snprintf(cfg, sizeof cfg, "%s/mods_dir", state);
    write_text_file(cfg, "# comment\n  /vendor/lib64/wtfg3-mods/  \n");
    wtfg3_mods_src_t src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_SELF_LIB, "/custom/mods/", state, fbs, 2, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_ENV && strcmp(out, "/custom/mods") == 0,
          "self_lib env wins and strips trailing slash");

    /* 2. Config file wins over fallbacks when env is empty; ignores # comments. */
    src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_SELF_LIB, "", state, fbs, 2, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_FILE && strcmp(out, "/vendor/lib64/wtfg3-mods") == 0,
          "self_lib reads <state>/mods_dir ignoring comments and spaces");

    /* 3. Fallback picks first existing dir when env + file absent. */
    unlink(cfg);
    src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_SELF_LIB, NULL, state, fbs, 2, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_FALLBACK && strcmp(out, fb2) == 0,
          "self_lib skips missing fallback and selects existing fallback dir");

    /* 4. Static default when no fallback exists. */
    const char *missing_fbs[] = { fb1 };
    src = wtfg3_resolve_mods_dir_for_mode(
        WTFG3_LOAD_SELF_LIB, NULL, state, missing_fbs, 1, out, sizeof out);
    CHECK(src == WTFG3_MODS_SRC_DEFAULT && strcmp(out, fb1) == 0,
          "self_lib returns first fallback as static default when none exist");

    /* 5. Prefix protection for shared /vendor/lib64 and /vendor/lib in self_lib mode. */
    CHECK(wtfg3_dir_requires_mod_prefix("/vendor/lib64") == 1,
          "/vendor/lib64 requires mod prefix");
    CHECK(wtfg3_dir_requires_mod_prefix("/vendor/lib64/") == 1,
          "/vendor/lib64/ requires mod prefix");
    CHECK(wtfg3_dir_requires_mod_prefix("/vendor/lib") == 1,
          "/vendor/lib requires mod prefix");
    CHECK(wtfg3_dir_requires_mod_prefix("/vendor/lib64/wtfg3-mods") == 0,
          "/vendor/lib64/wtfg3-mods does not require prefix");
    CHECK(wtfg3_dir_requires_mod_prefix("/vendor") == 0,
          "/vendor root does not require prefix");

    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64", "libduml_hal.so", "libwtfg3_loader.so") == 0,
          "self_lib rejects stock HAL lib in /vendor/lib64");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64", "libwtfg3_loader.so", "libwtfg3_loader.so") == 0,
          "self_lib rejects loader itself");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64", "mod_menu_inject.so", "libwtfg3_loader.so") == 1,
          "self_lib accepts mod_*.so in /vendor/lib64");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64", "wtfg3_overlay.so", "libwtfg3_loader.so") == 1,
          "self_lib accepts wtfg3_*.so in /vendor/lib64");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64/wtfg3-mods", "custom.so", "libwtfg3_loader.so") == 1,
          "self_lib accepts any *.so in dedicated /vendor/lib64/wtfg3-mods");
    CHECK(wtfg3_is_mod_candidate(WTFG3_LOAD_SELF_LIB, "/vendor/lib64/wtfg3-mods", "alt_loader.so", "alt_loader.so") == 0,
          "self_lib skips self_basename even if renamed");

    rmdir(state);
    rmdir(fb2);
    rmdir(root);
}

static void test_crash_state_parse_and_step(void)
{
    char root[256], stfile[384];
    if (!make_temp_dir(root, sizeof root, "state")) {
        CHECK(0, "create temp root for state parser");
        return;
    }
    snprintf(stfile, sizeof stfile, "%s/state", root);
    write_text_file(stfile,
        "last_start=1000\r\n"
        "garbage line without equals\n"
        "unknown_key=999\n"
        "unclean=1\n"
        "crashes=3\n"
        "last_pid=4242\n");

    wtfg3_crash_state_t st;
    FILE *f = fopen(stfile, "r");
    CHECK(f != NULL, "open state fixture");
    if (f) {
        wtfg3_crash_state_parse(f, &st);
        fclose(f);
    }
    CHECK(st.last_start == 1000 && st.unclean == 1 && st.crashes == 3 && st.last_pid == 4242,
          "state parser handles CRLF + malformed + unknown lines");

    wtfg3_crash_state_t next;
    int tripped = 0;

    /* 1. Worker (am_main=0) skips crash accounting. */
    int allow = wtfg3_crash_guard_step(&st, 0, 1010, 5000, WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 1 && tripped == 0 && next.crashes == 3,
          "worker does not increment crashes");

    /* 2. Re-exec (same pid) skips crash accounting. */
    allow = wtfg3_crash_guard_step(&st, 1, 1010, 4242, WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 1 && tripped == 0 && next.crashes == 3,
          "same-pid re-exec does not increment crashes");

    /* 3. Unclean boot within window increments crashes (3 -> 4, still allowed). */
    allow = wtfg3_crash_guard_step(&st, 1, 1050, 5001, WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 1 && tripped == 0 && next.crashes == 4 && next.last_pid == 5001,
          "4th unclean boot increments crashes without tripping");

    /* 4. 5th unclean boot within window trips CRASH_LIMIT -> returns 0 + tripped=1. */
    wtfg3_crash_state_t st4 = next;
    allow = wtfg3_crash_guard_step(&st4, 1, 1090, 5002, WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 0 && tripped == 1 && next.crashes == 5,
          "5th unclean boot trips crash guard");

    /* 5. Boot outside CRASH_WINDOW_S resets crashes to 0. */
    allow = wtfg3_crash_guard_step(&st4, 1, 1050 + WTFG3_CRASH_WINDOW_S + 1, 5003,
                                  WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 1 && tripped == 0 && next.crashes == 0,
          "boot after CRASH_WINDOW_S resets crash counter");

    /* 6. Previous clean boot (unclean=0) does not increment crashes. */
    wtfg3_crash_state_t clean = { 2000, 0, 0, 6000 };
    allow = wtfg3_crash_guard_step(&clean, 1, 2005, 6001, WTFG3_CRASH_WINDOW_S, WTFG3_CRASH_LIMIT, &next, &tripped);
    CHECK(allow == 1 && tripped == 0 && next.crashes == 0 && next.unclean == 1,
          "clean previous boot starts fresh with crashes=0, unclean=1");

    unlink(stfile);
    rmdir(root);
}

static void test_clear_rt_flags(void)
{
    char root[256], p1[384], p2[384], p3[384], p4[384];
    if (!make_temp_dir(root, sizeof root, "rtflags")) {
        CHECK(0, "create temp root for rt-flag cleanup");
        return;
    }
    snprintf(p1, sizeof p1, "%s/rt-overlay", root);
    snprintf(p2, sizeof p2, "%s/rt-sdr", root);
    snprintf(p3, sizeof p3, "%s/DISABLED", root);
    snprintf(p4, sizeof p4, "%s/menu-inject", root);
    write_text_file(p1, "1");
    write_text_file(p2, "1");
    write_text_file(p3, "1");
    write_text_file(p4, "1");

    int removed = wtfg3_clear_rt_flags(root);
    CHECK(removed == 2, "removed exactly 2 rt-* flags");
    CHECK(access(p1, F_OK) != 0 && access(p2, F_OK) != 0, "rt-* files unlinked");
    CHECK(access(p3, F_OK) == 0 && access(p4, F_OK) == 0, "DISABLED and persistent flags preserved");

    unlink(p3);
    unlink(p4);
    rmdir(root);
}

static void test_self_lib_stability_helpers(void)
{
    /* 1. Process-identity guard (/proc/self/exe basename matching). */
    CHECK(wtfg3_exe_matches_target("/system/bin/dji_glasses", WTFG3_SELF_LIB_TARGET_EXE) == 1,
          "exe match accepts /system/bin/dji_glasses");
    CHECK(wtfg3_exe_matches_target("dji_glasses", WTFG3_SELF_LIB_TARGET_EXE) == 1,
          "exe match accepts bare dji_glasses");
    CHECK(wtfg3_exe_matches_target("/system/bin/dji_glasses_csdk", WTFG3_SELF_LIB_TARGET_EXE) == 0,
          "exe match rejects prefix-only dji_glasses_csdk");
    CHECK(wtfg3_exe_matches_target("/system/bin/dji_sys", WTFG3_SELF_LIB_TARGET_EXE) == 0,
          "exe match rejects dji_sys");
    CHECK(wtfg3_exe_matches_target("/system/bin/dji_glasses/", WTFG3_SELF_LIB_TARGET_EXE) == 0,
          "exe match rejects trailing slash");
    CHECK(wtfg3_exe_matches_target(NULL, WTFG3_SELF_LIB_TARGET_EXE) == 0,
          "exe match rejects NULL");
    CHECK(wtfg3_exe_matches_target("", WTFG3_SELF_LIB_TARGET_EXE) == 0,
          "exe match rejects empty string");

    /* 2. Delay override parser (clamped [0, max_ms], fallback on invalid). */
    CHECK(wtfg3_parse_delay_ms(NULL, 4500, 60000) == 4500,
          "delay parser returns fallback on NULL");
    CHECK(wtfg3_parse_delay_ms("", 4500, 60000) == 4500,
          "delay parser returns fallback on empty");
    CHECK(wtfg3_parse_delay_ms("0", 4500, 60000) == 0,
          "delay parser accepts 0 ms");
    CHECK(wtfg3_parse_delay_ms("1250", 4500, 60000) == 1250,
          "delay parser parses valid integer");
    CHECK(wtfg3_parse_delay_ms("999999", 4500, 60000) == 60000,
          "delay parser clamps to max_ms");
    CHECK(wtfg3_parse_delay_ms("-10", 4500, 60000) == 4500,
          "delay parser rejects negative value");
    CHECK(wtfg3_parse_delay_ms("100ms", 4500, 60000) == 4500,
          "delay parser rejects trailing garbage");

    /* 3. Zero-stdio mods_dir buffer parser. */
    char out[256];
    const char *cfg1 = "\r\n# comment\n  \t/vendor/lib64/wtfg3-mods///  \r\n/ignored\n";
    CHECK(wtfg3_parse_mods_dir_buf(cfg1, strlen(cfg1), out, sizeof out) == 1 &&
          strcmp(out, "/vendor/lib64/wtfg3-mods") == 0,
          "mods_dir buf parser skips comments/blanks and strips trailing slashes");
    const char *cfg2 = "# only comments\n   \n";
    CHECK(wtfg3_parse_mods_dir_buf(cfg2, strlen(cfg2), out, sizeof out) == 0,
          "mods_dir buf parser returns 0 when only comments");
    const char *cfg3 = "/vendor";
    CHECK(wtfg3_parse_mods_dir_buf(cfg3, strlen(cfg3), out, sizeof out) == 1 &&
          strcmp(out, "/vendor") == 0,
          "mods_dir buf parser handles missing trailing newline");

    /* 4. Zero-stdio crash-guard state buffer parser. */
    wtfg3_crash_state_t st;
    const char *sbuf =
        "last_start=1700000123\r\n"
        "garbage\n"
        "=123\n"
        "crashes=abc\n"
        "unknown=77\n"
        "unclean=1\n"
        "crashes=4\n"
        "last_pid=977";
    wtfg3_crash_state_parse_buf(sbuf, strlen(sbuf), &st);
    CHECK(st.last_start == 1700000123 && st.unclean == 1 &&
          st.crashes == 4 && st.last_pid == 977,
          "state buf parser handles CRLF, malformed lines, and no trailing LF");

    /* 5. Stack-table insertion sort (0, 1, and multiple names). */
    char tbl[4][128];
    wtfg3_sort_name_table(tbl, 0);
    strcpy(tbl[0], "mod_z.so");
    wtfg3_sort_name_table(tbl, 1);
    CHECK(strcmp(tbl[0], "mod_z.so") == 0, "sort table handles count=0 and count=1");
    strcpy(tbl[0], "mod_sdr.so");
    strcpy(tbl[1], "mod_analog.so");
    strcpy(tbl[2], "mod_menu.so");
    strcpy(tbl[3], "mod_display.so");
    wtfg3_sort_name_table(tbl, 4);
    CHECK(strcmp(tbl[0], "mod_analog.so") == 0 &&
          strcmp(tbl[1], "mod_display.so") == 0 &&
          strcmp(tbl[2], "mod_menu.so") == 0 &&
          strcmp(tbl[3], "mod_sdr.so") == 0,
          "sort table sorts mod names lexicographically");
}

int main(void)
{
    test_detect_load_mode();
    test_ld_preload_upstream_equivalence();
    test_self_lib_mods_dir_and_candidates();
    test_crash_state_parse_and_step();
    test_clear_rt_flags();
    test_self_lib_stability_helpers();

    if (g_fail == 0) {
        printf("test_loader: OK (%d checks passed)\n", g_pass);
        return 0;
    }
    fprintf(stderr, "test_loader: FAILED (%d passed, %d failed)\n", g_pass, g_fail);
    return 1;
}
