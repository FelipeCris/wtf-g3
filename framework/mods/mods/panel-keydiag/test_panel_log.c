/* SPDX-License-Identifier: MIT */
/* Host test for the per-mod log file and the panel-keydiag startup sequence.
 * Build with -DWTFG3_PANEL_DIR pointing at a scratch directory. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "panel_keydiag.c"
#include <android/log.h>
#include <sys/system_properties.h>

enum { LOGCAT_MAX = 4096 };
static pthread_mutex_t logcat_lock = PTHREAD_MUTEX_INITIALIZER;
static char logcat_text[LOGCAT_MAX][WTFG3_LOG_LINE_MAX];
static int logcat_priority[LOGCAT_MAX];
static const char *logcat_tag[LOGCAT_MAX];
static int logcat_count;

int __android_log_write(int priority, const char *tag, const char *text)
{
    pthread_mutex_lock(&logcat_lock);
    if (logcat_count < LOGCAT_MAX) {
        snprintf(logcat_text[logcat_count], sizeof(logcat_text[0]), "%s", text);
        logcat_priority[logcat_count] = priority;
        logcat_tag[logcat_count] = tag;
        ++logcat_count;
    }
    pthread_mutex_unlock(&logcat_lock);
    errno = EBADF; /* wtfg3_log() must hide this from its caller. */
    return 0;
}

static const char *prop_device = "e3t_zv902";
static const char *prop_build = "38460";

int __system_property_get(const char *name, char *value)
{
    const char *source = !strcmp(name, "ro.product.device") ? prop_device :
                         !strcmp(name, "ro.build.version.incremental") ? prop_build : NULL;
    if (!source) {
        value[0] = '\0';
        return 0;
    }
    snprintf(value, PROP_VALUE_MAX, "%s", source);
    return (int)strlen(value);
}

static char *slurp(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        *size = 0;
        return calloc(1, 1);
    }
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *data = calloc(1, (size_t)length + 1);
    assert(fread(data, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    *size = (size_t)length;
    return data;
}

static void touch(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    close(fd);
}

/* Every line must look like "[<ms>] <I|W|E> <text>\n". */
static void assert_line_format(const char *data)
{
    for (const char *line = data; *line;) {
        const char *end = strchr(line, '\n');
        assert(end && end - line < WTFG3_LOG_LINE_MAX);
        assert(line[0] == '[');
        const char *bracket = strchr(line, ']');
        assert(bracket && bracket < end && bracket[1] == ' ');
        assert(bracket[2] == 'I' || bracket[2] == 'W' || bracket[2] == 'E');
        assert(bracket[3] == ' ');
        line = end + 1;
    }
}

/* The fragments must appear in order. */
static void assert_sequence(const char *data, const char *const *fragments, size_t count)
{
    const char *cursor = data;
    for (size_t i = 0; i < count; ++i) {
        const char *hit = strstr(cursor, fragments[i]);
        if (!hit) {
            fprintf(stderr, "missing in order: \"%s\"\n--- log ---\n%s", fragments[i], data);
            assert(false);
        }
        cursor = hit + strlen(fragments[i]);
    }
}

static void test_sync_lines(const char *path)
{
    unlink(path);
    assert(wtfg3_log_open(path, "wtfg3-test"));
    int before = logcat_count;
    errno = EDOM;
    wtfg3_log(WTFG3_LOG_INFO, "hello %d", 1);
    assert(errno == EDOM);
    wtfg3_log(WTFG3_LOG_WARN, "warn %s", "two");
    char wide[1000];
    memset(wide, 'x', sizeof(wide) - 1);
    wide[sizeof(wide) - 1] = '\0';
    wtfg3_log(WTFG3_LOG_ERROR, "%s", wide);
    wtfg3_log_close();

    size_t size;
    char *data = slurp(path, &size);
    assert_line_format(data);
    const char *expected[] = {"] I hello 1\n", "] W warn two\n", "] E xxx"};
    assert_sequence(data, expected, 3);
    assert(data[size - 1] == '\n');
    assert(logcat_count == before + 3);
    assert(!strcmp(logcat_tag[before], "wtfg3-test"));
    assert(logcat_priority[before] == ANDROID_LOG_INFO);
    assert(logcat_priority[before + 1] == ANDROID_LOG_WARN);
    assert(logcat_priority[before + 2] == ANDROID_LOG_ERROR);
    assert(strstr(logcat_text[before], "] I hello 1") && !strchr(logcat_text[before], '\n'));
    /* Filesystems without POSIX modes (WSL DrvFs) report a fixed mode; the
     * check only applies when a plain 0600 probe keeps its mode. */
    char probe[600];
    snprintf(probe, sizeof(probe), "%s.probe", path);
    unlink(probe);
    touch(probe);
    struct stat status;
    assert(stat(probe, &status) == 0);
    if ((status.st_mode & 0777) == 0600)
        assert(stat(path, &status) == 0 && (status.st_mode & 0777) == 0600);
    unlink(probe);
    free(data);
    puts("PASS: synchronous lines, truncation, errno, logcat copy, mode 0600");
}

enum { THREADS = 4, PER_THREAD = 300 };

static void *writer(void *argument)
{
    int id = (int)(intptr_t)argument;
    for (int i = 0; i < PER_THREAD; ++i)
        wtfg3_log(WTFG3_LOG_INFO, "thread=%d seq=%d", id, i);
    return NULL;
}

static void test_worker(const char *path)
{
    unlink(path);
    assert(wtfg3_log_open(path, "wtfg3-test"));
    assert(wtfg3_log_start_worker());
    pthread_t threads[THREADS];
    for (int i = 0; i < THREADS; ++i)
        assert(!pthread_create(&threads[i], NULL, writer, (void *)(intptr_t)i));
    for (int i = 0; i < THREADS; ++i)
        assert(!pthread_join(threads[i], NULL));
    wtfg3_log_close();

    size_t size;
    char *data = slurp(path, &size);
    assert_line_format(data);
    int last[THREADS] = {-1, -1, -1, -1};
    unsigned received = 0, dropped = 0;
    for (char *line = data; *line;) {
        char *end = strchr(line, '\n');
        *end = '\0';
        int id, seq;
        unsigned count;
        const char *text = strstr(line, "] ") + 4;
        if (sscanf(text, "thread=%d seq=%d", &id, &seq) == 2) {
            assert(id >= 0 && id < THREADS && seq > last[id]);
            last[id] = seq;
            ++received;
        } else if (sscanf(text, "log: dropped %u lines", &count) == 1) {
            dropped += count;
        } else {
            assert(false);
        }
        line = end + 1;
    }
    assert(received + dropped == THREADS * PER_THREAD);
    assert(received > 0);
    printf("PASS: worker keeps per-thread order; burst of %d threads wrote %u lines, %u dropped and reported\n",
           THREADS, received, dropped);
    free(data);
}

static void test_open_failures(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/missing-dir/x.log", dir);
    int before = logcat_count;
    assert(!wtfg3_log_open(path, "wtfg3-test"));
    assert(logcat_count == before + 1 && strstr(logcat_text[before], "unavailable errno=2"));
    assert(!wtfg3_log_start_worker());
    wtfg3_log(WTFG3_LOG_INFO, "logcat only");
    assert(logcat_count == before + 2);
    wtfg3_log_close();

    char target[512], alias[512];
    snprintf(target, sizeof(target), "%s/target.log", dir);
    snprintf(alias, sizeof(alias), "%s/link.log", dir);
    touch(target);
    unlink(alias);
    assert(symlink(target, alias) == 0);
    assert(!wtfg3_log_open(alias, "wtfg3-test"));
    wtfg3_log_close();
    size_t size;
    free(slurp(target, &size));
    assert(size == 0);

    snprintf(path, sizeof(path), "%s/big.log", dir);
    FILE *big = fopen(path, "wb");
    assert(big);
    for (long i = 0; i <= WTFG3_LOG_FILE_MAX / 64; ++i)
        fputs("0123456789012345678901234567890123456789012345678901234567890123", big);
    fclose(big);
    assert(wtfg3_log_open(path, "wtfg3-test"));
    wtfg3_log_close();
    char *data = slurp(path, &size);
    assert(size < 128 && strstr(data, "log: truncated after exceeding 1048576 bytes"));
    free(data);
    puts("PASS: missing directory, symlink refusal and size cap");
}

static char *run_init(const char *log, int expected)
{
    unlink(log);
    assert(wtfg3_mod_entry()->init() == expected);
    size_t size;
    char *data = slurp(log, &size);
    assert(size > 0);
    assert_line_format(data);
    return data;
}

static void test_keydiag_init(void)
{
    unlink(WTFG3_PANEL_DIAG_FLAG);
    unlink(WTFG3_PANEL_VIEW_FLAG);
    char *data = run_init(WTFG3_PANEL_DIAG_LOG, -1);
    const char *absent[] = {"I start: panel-keydiag v0.1.0 pid=",
                            "I disabled: flag " WTFG3_PANEL_DIAG_FLAG " absent\n"};
    assert_sequence(data, absent, 2);
    free(data);

    touch(WTFG3_PANEL_DIAG_FLAG);
    touch(WTFG3_PANEL_VIEW_FLAG);
    data = run_init(WTFG3_PANEL_DIAG_LOG, -1);
    const char *both[] = {"I start: panel-keydiag", "I flag: " WTFG3_PANEL_DIAG_FLAG " present\n",
                          "W disabled: control-panel flag also present\n"};
    assert_sequence(data, both, 3);
    free(data);
    unlink(WTFG3_PANEL_VIEW_FLAG);

    prop_device = "other";
    data = run_init(WTFG3_PANEL_DIAG_LOG, -1);
    const char *device[] = {"I flag: ",
                            "I target: ro.product.device=other "
                            "ro.build.version.incremental=38460\n",
                            "W disabled: unsupported device or firmware\n"};
    assert_sequence(data, device, 3);
    free(data);

    prop_device = "e3t_zv902";
    prop_build = "99999";
    data = run_init(WTFG3_PANEL_DIAG_LOG, -1);
    assert(strstr(data, "ro.build.version.incremental=99999\n") &&
           strstr(data, "W disabled: unsupported device or firmware\n"));
    free(data);

    /* The host process has no EW images: the first image gate fails. */
    prop_build = "38460";
    data = run_init(WTFG3_PANEL_DIAG_LOG, -1);
    const char *gate[] = {"I target: ro.product.device=e3t_zv902 "
                          "ro.build.version.incremental=38460\n",
                          "I target: G3 build 38460 supported\n",
                          "W gate: libew_gls.so mapped=0, need exactly 1\n",
                          "W disabled: image gate libew_gls.so\n"};
    assert_sequence(data, gate, 4);
    assert(!strstr(data, "ready:"));
    free(data);
    unlink(WTFG3_PANEL_DIAG_FLAG);
    puts("PASS: panel-keydiag logs flag, target and image gate results to its file");
}

static void test_key_line(void)
{
    unlink(WTFG3_PANEL_DIAG_LOG);
    assert(wtfg3_log_open(WTFG3_PANEL_DIAG_LOG, WTFG3_KEYDIAG_TAG));
    assert(wtfg3_log_start_worker());
    assert(!wtfg3_log_key(NULL, 208, 1, WTFG3_STOCK_CLOSED_250, 12345));
    assert(!wtfg3_log_key(NULL, 208, 0, WTFG3_STOCK_CLOSED_WAIT, 12428));
    assert(!wtfg3_log_key(NULL, 201, 2, WTFG3_STOCK_UNKNOWN, UINT64_MAX));
    wtfg3_log_close();
    size_t size;
    char *data = slurp(WTFG3_PANEL_DIAG_LOG, &size);
    const char *keys[] = {"I ew=208 event=press raw=1 stock_closed_250=yes t_ms=12345\n",
                          "I ew=208 event=release raw=0 stock_closed_250=no t_ms=12428\n",
                          "I ew=201 event=repeat raw=2 stock_closed_250=unknown t_ms=0\n"};
    assert_sequence(data, keys, 3);
    free(data);
    puts("PASS: key lines queue from the caller and reach the file");
}

int main(void)
{
    mkdir(WTFG3_PANEL_DIR, 0755);
    char path[512];
    snprintf(path, sizeof(path), "%s/unit.log", WTFG3_PANEL_DIR);
    test_sync_lines(path);
    test_worker(path);
    test_open_failures(WTFG3_PANEL_DIR);
    test_keydiag_init();
    test_key_line();
    return 0;
}
