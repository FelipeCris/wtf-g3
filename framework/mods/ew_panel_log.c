/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ew_panel_log.h"

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int wtfg3_log_fd = -1;
static const char *wtfg3_log_tag = "wtfg3-panel";
static int wtfg3_log_pair[2] = {-1, -1};
static pthread_t wtfg3_log_thread;
static atomic_bool wtfg3_log_async;
static atomic_uint wtfg3_log_dropped;

static uint64_t wtfg3_log_now(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
}

static void wtfg3_log_write_all(int fd, const char *data, size_t size)
{
    while (size) {
        ssize_t written = write(fd, data, size);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return;
        data += written;
        size -= (size_t)written;
    }
}

/* packet = level byte + text ending in '\n'. */
static void wtfg3_log_emit(const char *packet, size_t size)
{
    if (size < 2)
        return;
    if (wtfg3_log_fd >= 0)
        wtfg3_log_write_all(wtfg3_log_fd, packet + 1, size - 1);

    char text[WTFG3_LOG_LINE_MAX];
    size_t length = size - 2;
    if (length >= sizeof(text))
        length = sizeof(text) - 1;
    memcpy(text, packet + 1, length);
    text[length] = '\0';
    int priority = ANDROID_LOG_INFO;
    if (packet[0] == WTFG3_LOG_WARN)
        priority = ANDROID_LOG_WARN;
    else if (packet[0] == WTFG3_LOG_ERROR)
        priority = ANDROID_LOG_ERROR;
    (void)__android_log_write(priority, wtfg3_log_tag, text);
}

static size_t wtfg3_log_format(char *packet, size_t capacity, enum wtfg3_log_level level,
                              const char *fmt, va_list args)
{
    static const char letters[] = "IWE";
    packet[0] = (char)level;
    size_t used = 1;
    int prefix = snprintf(packet + used, capacity - used, "[%" PRIu64 "] %c ",
                          wtfg3_log_now(), letters[level <= WTFG3_LOG_ERROR ? level : 0]);
    if (prefix > 0)
        used += (size_t)prefix < capacity - used ? (size_t)prefix : capacity - used - 1;
    int body = vsnprintf(packet + used, capacity - used, fmt, args);
    if (body > 0)
        used += (size_t)body < capacity - used ? (size_t)body : capacity - used - 1;
    /* Keep room for the newline; truncated lines still end in one. */
    if (used > capacity - 1)
        used = capacity - 1;
    packet[used++] = '\n';
    return used;
}

void wtfg3_log(enum wtfg3_log_level level, const char *fmt, ...)
{
    const int saved_errno = errno;
    char packet[WTFG3_LOG_LINE_MAX + 1];
    va_list args;
    va_start(args, fmt);
    size_t size = wtfg3_log_format(packet, sizeof(packet), level, fmt, args);
    va_end(args);
    if (atomic_load_explicit(&wtfg3_log_async, memory_order_acquire)) {
        if (send(wtfg3_log_pair[0], packet, size, MSG_DONTWAIT | MSG_NOSIGNAL) != (ssize_t)size)
            atomic_fetch_add_explicit(&wtfg3_log_dropped, 1, memory_order_relaxed);
    } else {
        wtfg3_log_emit(packet, size);
    }
    errno = saved_errno;
}

static void wtfg3_log_report_drops(void)
{
    unsigned dropped = atomic_exchange_explicit(&wtfg3_log_dropped, 0, memory_order_relaxed);
    if (!dropped)
        return;
    char packet[WTFG3_LOG_LINE_MAX + 1];
    int length = snprintf(packet, sizeof(packet), "%c[%" PRIu64 "] W log: dropped %u lines\n",
                          (char)WTFG3_LOG_WARN, wtfg3_log_now(), dropped);
    if (length > 0 && (size_t)length < sizeof(packet))
        wtfg3_log_emit(packet, (size_t)length);
}

static void *wtfg3_log_worker(void *unused)
{
    (void)unused;
    for (;;) {
        char packet[WTFG3_LOG_LINE_MAX + 1];
        ssize_t size = recv(wtfg3_log_pair[1], packet, sizeof(packet), 0);
        if (size < 0 && errno == EINTR)
            continue;
        wtfg3_log_report_drops();
        if (size <= 0)
            return NULL;
        wtfg3_log_emit(packet, (size_t)size);
    }
}

bool wtfg3_log_open(const char *path, const char *tag)
{
    wtfg3_log_tag = tag;
    wtfg3_log_fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW |
                       O_NONBLOCK, 0600);
    if (wtfg3_log_fd < 0) {
        const int error = errno;
        wtfg3_log(WTFG3_LOG_WARN, "log: %s unavailable errno=%d; logcat only", path, error);
        return false;
    }
    struct stat status;
    if (fstat(wtfg3_log_fd, &status) == 0 && status.st_size > WTFG3_LOG_FILE_MAX) {
        if (ftruncate(wtfg3_log_fd, 0) == 0)
            wtfg3_log(WTFG3_LOG_INFO, "log: truncated after exceeding %ld bytes",
                     WTFG3_LOG_FILE_MAX);
    }
    return true;
}

bool wtfg3_log_start_worker(void)
{
    if (wtfg3_log_fd < 0)
        return false;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, wtfg3_log_pair) != 0) {
        wtfg3_log(WTFG3_LOG_WARN, "log: socketpair failed errno=%d; file closed, logcat only",
                 errno);
        wtfg3_log_pair[0] = wtfg3_log_pair[1] = -1;
        close(wtfg3_log_fd);
        wtfg3_log_fd = -1;
        return false;
    }
    int error = pthread_create(&wtfg3_log_thread, NULL, wtfg3_log_worker, NULL);
    if (error) {
        wtfg3_log(WTFG3_LOG_WARN, "log: worker failed error=%d; file closed, logcat only", error);
        close(wtfg3_log_pair[0]);
        close(wtfg3_log_pair[1]);
        wtfg3_log_pair[0] = wtfg3_log_pair[1] = -1;
        close(wtfg3_log_fd);
        wtfg3_log_fd = -1;
        return false;
    }
    (void)pthread_setname_np(wtfg3_log_thread, "wtfg3-panel-log");
    atomic_store_explicit(&wtfg3_log_async, true, memory_order_release);
    return true;
}

void wtfg3_log_close(void)
{
    if (atomic_load_explicit(&wtfg3_log_async, memory_order_acquire)) {
        /* The reader sees end of stream only after draining queued lines. */
        (void)shutdown(wtfg3_log_pair[0], SHUT_WR);
        (void)pthread_join(wtfg3_log_thread, NULL);
        atomic_store_explicit(&wtfg3_log_async, false, memory_order_release);
        close(wtfg3_log_pair[0]);
        close(wtfg3_log_pair[1]);
        wtfg3_log_pair[0] = wtfg3_log_pair[1] = -1;
    }
    if (wtfg3_log_fd >= 0) {
        close(wtfg3_log_fd);
        wtfg3_log_fd = -1;
    }
}

static const char wtfg3_trace_template[] =
    "wtfg3-trace 1\n"
    "pid=0000000000\n"
    "stage=init    \n"
    "passes=0000000000\n"
    "keys=0000000000\n"
    "last_ms=000000000000\n";

static char *wtfg3_trace_map;
static char *wtfg3_trace_stage_field, *wtfg3_trace_passes_field, *wtfg3_trace_keys_field,
            *wtfg3_trace_last_field;
static unsigned long long wtfg3_trace_passes, wtfg3_trace_keys;

static void wtfg3_trace_digits(char *field, size_t width, unsigned long long value)
{
    for (size_t i = width; i > 0; --i) {
        field[i - 1] = (char)('0' + value % 10);
        value /= 10;
    }
}

static char *wtfg3_trace_field(const char *key)
{
    return wtfg3_trace_map + (strstr(wtfg3_trace_template, key) - wtfg3_trace_template) +
           strlen(key);
}

bool wtfg3_trace_open(const char *path, char *previous, size_t previous_size)
{
    const size_t size = sizeof(wtfg3_trace_template) - 1;
    if (wtfg3_trace_map) {
        (void)munmap(wtfg3_trace_map, size);
        wtfg3_trace_map = NULL;
    }
    if (previous_size)
        previous[0] = '\0';
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        wtfg3_log(WTFG3_LOG_WARN, "trace: %s unavailable errno=%d", path, errno);
        return false;
    }
    if (previous_size > 1) {
        ssize_t length = pread(fd, previous, previous_size - 1, 0);
        if (length < 0)
            length = 0;
        previous[length] = '\0';
        for (ssize_t i = 0; i < length; ++i) {
            if (previous[i] == '\n' || previous[i] == '\0')
                previous[i] = ' ';
        }
    }
    char *map = MAP_FAILED;
    if (ftruncate(fd, (off_t)size) == 0 &&
        pwrite(fd, wtfg3_trace_template, size, 0) == (ssize_t)size)
        map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    const int error = errno;
    close(fd);
    if (map == MAP_FAILED) {
        wtfg3_log(WTFG3_LOG_WARN, "trace: %s not mapped errno=%d", path, error);
        return false;
    }
    wtfg3_trace_map = map;
    wtfg3_trace_stage_field = wtfg3_trace_field("stage=");
    wtfg3_trace_passes_field = wtfg3_trace_field("passes=");
    wtfg3_trace_keys_field = wtfg3_trace_field("keys=");
    wtfg3_trace_last_field = wtfg3_trace_field("last_ms=");
    wtfg3_trace_passes = wtfg3_trace_keys = 0;
    wtfg3_trace_digits(wtfg3_trace_field("pid="), 10, (unsigned long long)getpid());
    return true;
}

void wtfg3_trace_stage(const char *stage)
{
    if (!wtfg3_trace_map)
        return;
    size_t i = 0;
    for (; i < 8 && stage[i]; ++i)
        wtfg3_trace_stage_field[i] = stage[i];
    for (; i < 8; ++i)
        wtfg3_trace_stage_field[i] = ' ';
}

void wtfg3_trace_pass(unsigned long long now_ms)
{
    if (!wtfg3_trace_map)
        return;
    wtfg3_trace_digits(wtfg3_trace_passes_field, 10, ++wtfg3_trace_passes);
    wtfg3_trace_digits(wtfg3_trace_last_field, 12, now_ms);
}

void wtfg3_trace_key(void)
{
    if (wtfg3_trace_map)
        wtfg3_trace_digits(wtfg3_trace_keys_field, 10, ++wtfg3_trace_keys);
}

bool wtfg3_trace_ended_in_hook(const char *previous, char stage[9])
{
    static const char *const ours[] = {"bsp", "scan", "census", "frame", "key", "teardown"};
    stage[0] = '\0';
    const char *field = strstr(previous, "stage=");
    if (!field)
        return false;
    field += strlen("stage=");
    size_t length = 0;
    while (length < 8 && field[length] && field[length] != ' ') {
        stage[length] = field[length];
        ++length;
    }
    stage[length] = '\0';
    for (size_t i = 0; i < sizeof(ours) / sizeof(ours[0]); ++i) {
        if (!strcmp(stage, ours[i]))
            return true;
    }
    return false;
}
