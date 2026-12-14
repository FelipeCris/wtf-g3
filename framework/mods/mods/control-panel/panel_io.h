/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_CONTROL_PANEL_IO_H
#define WTFG3_CONTROL_PANEL_IO_H

#include "panel_content.h"
#include "settings_store.h"

#include <stdbool.h>

/* File work of the control panel, kept off the GUI thread (CONTROL_PANEL_V03.md §4.3).
 *
 * Init thread: wtfg3_io_setup() fixes the paths, wtfg3_io_load_settings() and
 * wtfg3_io_read_status() run synchronously before the EW hooks exist, then
 * wtfg3_io_start() launches one worker thread.
 *
 * GUI thread: wtfg3_io_save/flag/refresh only record a request under a mutex
 * the worker never holds across I/O (a few stores), and wtfg3_io_poll() uses
 * trylock, so the GUI thread never waits on the disk. Requests coalesce: the
 * latest settings, the latest wish per plugin flag, one refresh. Each batch
 * ends with a new status snapshot (generation + 1). */

void wtfg3_io_setup(const char *dir);
const char *wtfg3_io_settings_path(void);
/* Init thread only (before wtfg3_io_start). Logs the result. */
void wtfg3_io_load_settings(struct wtfg3_store_state *state);
void wtfg3_io_read_status(struct wtfg3_status *status);
/* Takes over the store state; false (logged) when the thread cannot start. */
bool wtfg3_io_start(const struct wtfg3_store_state *state);
bool wtfg3_io_running(void);
/* Joins the worker after it finished the queued work (tests, init failure). */
void wtfg3_io_stop(void);

void wtfg3_io_save(const struct wtfg3_settings *value);
void wtfg3_io_flag(unsigned plugin, bool on);
void wtfg3_io_refresh(void);
/* Copies the latest snapshot when its generation differs from *generation.
 * Never blocks: false when nothing new or the worker holds the lock. */
bool wtfg3_io_poll(struct wtfg3_status *status, unsigned *generation);
/* Tests: waits until every queued request is done. */
void wtfg3_io_flush(void);

#endif
