/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "panel_io.h"

#include "ew_panel_log.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Only the tail of loader.log is read: the current session is at its end. */
#define WTFG3_LOADER_TAIL (64 * 1024)

static struct {
    char dir[128];
    char settings[192];
    char loader_log[192];
} wtfg3_paths;

static pthread_mutex_t wtfg3_io_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wtfg3_io_wake = PTHREAD_COND_INITIALIZER;
static pthread_cond_t wtfg3_io_idle = PTHREAD_COND_INITIALIZER;
static pthread_t wtfg3_io_thread;
static atomic_bool wtfg3_io_alive;

/* Guarded by wtfg3_io_lock. */
static struct {
    bool stop, busy;
    bool save;
    struct wtfg3_settings save_value;
    unsigned flag_mask, flag_value; /* bit i: plugin i */
    bool refresh;
    struct wtfg3_status snapshot;
    unsigned generation;
} wtfg3_io;

/* Worker-owned once started (init thread before). */
static struct wtfg3_store_state wtfg3_store;

static void wtfg3_join(char *out, size_t size, const char *name)
{
    snprintf(out, size, "%s/%s", wtfg3_paths.dir, name);
}

void wtfg3_io_setup(const char *dir)
{
    snprintf(wtfg3_paths.dir, sizeof(wtfg3_paths.dir), "%s", dir);
    wtfg3_join(wtfg3_paths.settings, sizeof(wtfg3_paths.settings), "control-panel.settings");
    wtfg3_join(wtfg3_paths.loader_log, sizeof(wtfg3_paths.loader_log), "loader.log");
}

const char *wtfg3_io_settings_path(void)
{
    return wtfg3_paths.settings;
}

void wtfg3_io_load_settings(struct wtfg3_store_state *state)
{
    int error = 0;
    if (wtfg3_store_load(wtfg3_paths.settings, state, &error))
        wtfg3_log(WTFG3_LOG_INFO, "settings: loaded slot %c seq=%u panel_sounds=%s",
                 state->slot ? 'B' : 'A', (unsigned)state->seq,
                 state->value.panel_sounds ? "on" : "off");
    else if (error == ENOENT)
        wtfg3_log(WTFG3_LOG_INFO, "settings: %s absent, defaults (panel_sounds=on)",
                 wtfg3_paths.settings);
    else if (error)
        wtfg3_log(WTFG3_LOG_WARN, "settings: %s unreadable (errno %d), defaults (panel_sounds=on)",
                 wtfg3_paths.settings, error);
    else
        wtfg3_log(WTFG3_LOG_WARN, "settings: no valid slot in %s, defaults (panel_sounds=on)",
                 wtfg3_paths.settings);
    wtfg3_store = *state;
}

static void wtfg3_flag_path(char *out, size_t size, unsigned plugin)
{
    wtfg3_join(out, size, wtfg3_plugins[plugin].flag);
}

void wtfg3_io_read_status(struct wtfg3_status *status)
{
    wtfg3_status_unknown(status);
    for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i) {
        char path[192];
        wtfg3_flag_path(path, sizeof(path), i);
        status->flag[i] = access(path, F_OK) == 0 ? 1 : errno == ENOENT ? 0 : -1;
    }
    int fd = open(wtfg3_paths.loader_log, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return;
    static char text[WTFG3_LOADER_TAIL]; /* one reader at a time: init, then the worker */
    struct stat st;
    off_t from = 0;
    if (fstat(fd, &st) == 0 && st.st_size > WTFG3_LOADER_TAIL)
        from = st.st_size - WTFG3_LOADER_TAIL;
    size_t size = 0;
    while (size < sizeof(text)) {
        ssize_t got = pread(fd, text + size, sizeof(text) - size, from + (off_t)size);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        size += (size_t)got;
    }
    close(fd);
    wtfg3_loader_parse(text, size, (int)getpid(), status);
}

static void wtfg3_do_save(const struct wtfg3_settings *value)
{
    int error = 0;
    if (wtfg3_store_save(wtfg3_paths.settings, &wtfg3_store, value, &error))
        wtfg3_log(WTFG3_LOG_INFO, "settings: saved slot %c seq=%u panel_sounds=%s",
                 wtfg3_store.slot ? 'B' : 'A', (unsigned)wtfg3_store.seq,
                 value->panel_sounds ? "on" : "off");
    else
        wtfg3_log(WTFG3_LOG_WARN, "settings: save failed (errno %d), slot %c seq=%u kept",
                 error, wtfg3_store.slot == 1 ? 'B' : 'A', (unsigned)wtfg3_store.seq);
}

static void wtfg3_do_flag(unsigned plugin, bool on)
{
    char path[192];
    wtfg3_flag_path(path, sizeof(path), plugin);
    int error = 0;
    if (on) {
        int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (fd < 0)
            error = errno;
        else
            close(fd);
    } else if (unlink(path) != 0 && errno != ENOENT) {
        error = errno;
    }
    if (error)
        wtfg3_log(WTFG3_LOG_WARN, "plugins: %s start flag %s failed (errno %d)",
                 wtfg3_plugins[plugin].id, on ? "create" : "remove", error);
    else
        wtfg3_log(WTFG3_LOG_INFO, "plugins: %s start flag %s (%s), applies after reboot",
                 wtfg3_plugins[plugin].id, on ? "created" : "removed", path);
}

static void *wtfg3_io_main(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&wtfg3_io_lock);
    for (;;) {
        while (!wtfg3_io.stop && !wtfg3_io.save && !wtfg3_io.flag_mask && !wtfg3_io.refresh)
            pthread_cond_wait(&wtfg3_io_wake, &wtfg3_io_lock);
        if (!wtfg3_io.save && !wtfg3_io.flag_mask && !wtfg3_io.refresh)
            break; /* stop with nothing queued */
        bool save = wtfg3_io.save, refresh = wtfg3_io.refresh;
        struct wtfg3_settings value = wtfg3_io.save_value;
        unsigned mask = wtfg3_io.flag_mask, wish = wtfg3_io.flag_value;
        wtfg3_io.save = wtfg3_io.refresh = false;
        wtfg3_io.flag_mask = 0;
        wtfg3_io.busy = true;
        pthread_mutex_unlock(&wtfg3_io_lock);

        if (save)
            wtfg3_do_save(&value);
        for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
            if (mask & 1u << i)
                wtfg3_do_flag(i, (wish >> i) & 1u);
        struct wtfg3_status status;
        if (refresh || mask)
            wtfg3_io_read_status(&status);

        pthread_mutex_lock(&wtfg3_io_lock);
        if (refresh || mask) {
            /* A wish queued meanwhile is shown as wished until it is done. */
            for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
                if (wtfg3_io.flag_mask & 1u << i)
                    status.flag[i] = (wtfg3_io.flag_value >> i) & 1u ? 1 : 0;
            wtfg3_io.snapshot = status;
            ++wtfg3_io.generation;
        }
        wtfg3_io.busy = false;
        pthread_cond_broadcast(&wtfg3_io_idle);
    }
    wtfg3_io.busy = false;
    pthread_cond_broadcast(&wtfg3_io_idle);
    pthread_mutex_unlock(&wtfg3_io_lock);
    return NULL;
}

bool wtfg3_io_start(const struct wtfg3_store_state *state)
{
    if (atomic_load(&wtfg3_io_alive))
        return true;
    wtfg3_store = *state;
    pthread_mutex_lock(&wtfg3_io_lock);
    wtfg3_io.stop = false;
    pthread_mutex_unlock(&wtfg3_io_lock);
    int error = pthread_create(&wtfg3_io_thread, NULL, wtfg3_io_main, NULL);
    if (error) {
        wtfg3_log(WTFG3_LOG_WARN, "io: worker unavailable (error %d), switches read-only", error);
        return false;
    }
    atomic_store(&wtfg3_io_alive, true);
    wtfg3_log(WTFG3_LOG_INFO, "io: worker running (settings %s)", wtfg3_paths.settings);
    return true;
}

bool wtfg3_io_running(void)
{
    return atomic_load(&wtfg3_io_alive);
}

void wtfg3_io_stop(void)
{
    if (!atomic_load(&wtfg3_io_alive))
        return;
    pthread_mutex_lock(&wtfg3_io_lock);
    wtfg3_io.stop = true;
    pthread_cond_signal(&wtfg3_io_wake);
    pthread_mutex_unlock(&wtfg3_io_lock);
    pthread_join(wtfg3_io_thread, NULL);
    atomic_store(&wtfg3_io_alive, false);
}

void wtfg3_io_save(const struct wtfg3_settings *value)
{
    pthread_mutex_lock(&wtfg3_io_lock);
    wtfg3_io.save = true;
    wtfg3_io.save_value = *value;
    pthread_cond_signal(&wtfg3_io_wake);
    pthread_mutex_unlock(&wtfg3_io_lock);
}

void wtfg3_io_flag(unsigned plugin, bool on)
{
    if (plugin >= WTFG3_PLUGIN_COUNT)
        return;
    pthread_mutex_lock(&wtfg3_io_lock);
    wtfg3_io.flag_mask |= 1u << plugin;
    wtfg3_io.flag_value = on ? wtfg3_io.flag_value | 1u << plugin :
                              wtfg3_io.flag_value & ~(1u << plugin);
    pthread_cond_signal(&wtfg3_io_wake);
    pthread_mutex_unlock(&wtfg3_io_lock);
}

void wtfg3_io_refresh(void)
{
    pthread_mutex_lock(&wtfg3_io_lock);
    wtfg3_io.refresh = true;
    pthread_cond_signal(&wtfg3_io_wake);
    pthread_mutex_unlock(&wtfg3_io_lock);
}

bool wtfg3_io_poll(struct wtfg3_status *status, unsigned *generation)
{
    if (pthread_mutex_trylock(&wtfg3_io_lock) != 0)
        return false;
    bool fresh = wtfg3_io.generation != *generation;
    if (fresh) {
        *status = wtfg3_io.snapshot;
        *generation = wtfg3_io.generation;
    }
    pthread_mutex_unlock(&wtfg3_io_lock);
    return fresh;
}

void wtfg3_io_flush(void)
{
    if (!atomic_load(&wtfg3_io_alive))
        return;
    pthread_mutex_lock(&wtfg3_io_lock);
    while (wtfg3_io.busy || wtfg3_io.save || wtfg3_io.flag_mask || wtfg3_io.refresh)
        pthread_cond_wait(&wtfg3_io_idle, &wtfg3_io_lock);
    pthread_mutex_unlock(&wtfg3_io_lock);
}
