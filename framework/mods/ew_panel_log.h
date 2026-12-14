/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_EW_PANEL_LOG_H
#define WTFG3_EW_PANEL_LOG_H

#include <stdbool.h>
#include <stddef.h>

/* Per-mod log file under /data/local/tmp/wtfg3/ with an optional logcat copy.
 *
 * logd's main ring on G3 recycles within seconds under the DJI DUSS traffic,
 * so boot-time lines must persist in a file (docs/temas/CONTROL_PANEL_IMPL_SOL.md).
 *
 * Threading contract:
 *   - wtfg3_log_open(), wtfg3_log_start_worker() and wtfg3_log_close() run on the
 *     init thread, before the EW hooks are installed or after they failed.
 *   - Before the worker starts, wtfg3_log() writes the file from the caller
 *     (the loader's init thread, never the GUI thread).
 *   - After the worker starts, wtfg3_log() only formats and sends one datagram
 *     with MSG_DONTWAIT. The worker thread owns every file write. A full queue
 *     drops the line and the worker reports the count later.
 *   - wtfg3_log() preserves errno. */

#define WTFG3_LOG_LINE_MAX 256
#define WTFG3_LOG_FILE_MAX (1024L * 1024L) /* Truncated at open beyond this. */

enum wtfg3_log_level { WTFG3_LOG_INFO, WTFG3_LOG_WARN, WTFG3_LOG_ERROR };

/* Opens path in append mode (0600, O_NOFOLLOW). Returns false when only the
 * logcat copy is available. The tag is used for the logcat copy. */
bool wtfg3_log_open(const char *path, const char *tag);
/* Starts the writer thread. On failure the file is closed so later lines,
 * possibly from the GUI thread, never block on file I/O. */
bool wtfg3_log_start_worker(void);
void wtfg3_log(enum wtfg3_log_level level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
/* Drains queued lines, joins the worker and closes the file. Only for the
 * init failure path and tests: no hook may log concurrently. */
void wtfg3_log_close(void);

/* Crash breadcrumb: a small ASCII file mapped MAP_SHARED. Updates are plain
 * memory stores, so the GUI thread never issues a syscall for them, and the
 * page cache keeps the last stage after the process dies:
 *
 *   wtfg3-trace 1 / pid= / stage= / passes= / keys= / last_ms=
 *
 * Stages: init, bsp, scan, census, frame, key, stock (inside the stock call
 * made by our wrapper), teardown, idle (outside every wrapper). Single
 * writer: the init thread before the slots change, the GUI thread after. */
#define WTFG3_TRACE_PREVIOUS_MAX 160

/* Saves the previous content in previous (one line, '\n' -> ' ', may be
 * empty), then starts a new session for this pid. False: tracing is off and
 * the update calls do nothing. */
bool wtfg3_trace_open(const char *path, char *previous, size_t previous_size);
void wtfg3_trace_stage(const char *stage);
void wtfg3_trace_pass(unsigned long long now_ms);
void wtfg3_trace_key(void);
/* True when a previous session's stage names code of ours (bsp, scan,
 * census, frame, key or teardown). */
bool wtfg3_trace_ended_in_hook(const char *previous, char stage[9]);

#endif
