/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_CONTROL_PANEL_CONTENT_H
#define WTFG3_CONTROL_PANEL_CONTENT_H

#include "settings_store.h"

#include <stdbool.h>
#include <stddef.h>

/* Panel content (CONTROL_PANEL_V03.md §4): pure data, no EW and no I/O, so
 * the host tests cover every caption and row kind.
 *
 *   bar (menu 0)      Plugins <  | Settings <  | Info <
 *   Plugins (1)       "< <mod>" per known mod with a startup flag
 *     <mod> (4 + i)   [switch] Start at boot / Running now: .. / Applies after reboot
 *   Settings (2)      [switch] Panel sounds
 *   Info (3)          Panel v.. / Firmware build .. / Mods loaded: .. / McTutorial guard: ..
 */

#define WTFG3_PANEL_VERSION "0.3.1"

/* Mods with a startup flag <dir>/<id>-on checked by their own init. The
 * control panel itself is not listed: it cannot switch itself off here. */
enum { WTFG3_PLUGIN_COUNT = 4 };

struct wtfg3_plugin {
    const char *id;   /* wtfg3_mod_t.name, as logged by the loader */
    const char *flag; /* file name under the state dir */
    bool hides_panel; /* its flag keeps control-panel off (panel-keydiag) */
};

extern const struct wtfg3_plugin wtfg3_plugins[WTFG3_PLUGIN_COUNT];

enum wtfg3_menu_id {
    WTFG3_MENU_BAR,
    WTFG3_MENU_PLUGINS,
    WTFG3_MENU_SETTINGS,
    WTFG3_MENU_INFO,
    WTFG3_MENU_PLUGIN0, /* + plugin index */
    WTFG3_MENU_COUNT = WTFG3_MENU_PLUGIN0 + WTFG3_PLUGIN_COUNT,
};

enum { WTFG3_MENU_ROWS_MAX = 6, WTFG3_CAPTION_MAX = 48, WTFG3_GUARD_MAX = 24 };

/* Read from the state dir off the GUI thread (panel_io.c). -1 = unknown. */
struct wtfg3_status {
    signed char flag[WTFG3_PLUGIN_COUNT];   /* desired: <id>-on present */
    signed char loaded[WTFG3_PLUGIN_COUNT]; /* actual: "mod loaded: <id>" this boot */
    int mods_loaded;                       /* "mod loaded:" lines this boot */
    char guard[WTFG3_GUARD_MAX];            /* McTutorial guard, short form */
};

struct wtfg3_model {
    struct wtfg3_settings settings;
    struct wtfg3_status status;
    char build[24];  /* ro.build.version.incremental */
};

enum wtfg3_row_kind {
    WTFG3_ROW_ENTRY,   /* bar: icon + text (DuThemedControlsIconTextMenuItem) */
    WTFG3_ROW_SUBMENU, /* text with the "<" indicator (DuThemedControlsLabelMenuItem) */
    WTFG3_ROW_SWITCH,  /* text + stock switch (DuThemedControlsSwitchMenuItem) */
    WTFG3_ROW_LABEL,   /* read-only text (DuThemedControlsLabelMenuItem) */
};

enum wtfg3_row_action {
    WTFG3_ACTION_NONE,
    WTFG3_ACTION_SOUNDS,      /* toggle settings.panel_sounds */
    WTFG3_ACTION_PLUGIN_FLAG, /* toggle wtfg3_plugins[plugin].flag */
};

struct wtfg3_row {
    enum wtfg3_row_kind kind;
    int child;  /* submenu id, -1 for none */
    enum wtfg3_row_action action;
    int plugin; /* for WTFG3_ACTION_PLUGIN_FLAG */
    bool on;    /* switch state */
    char caption[WTFG3_CAPTION_MAX];
};

void wtfg3_status_unknown(struct wtfg3_status *status);
unsigned wtfg3_menu_rows(const struct wtfg3_model *model, unsigned menu);
/* False for an unknown menu or row. */
bool wtfg3_menu_row(const struct wtfg3_model *model, unsigned menu, unsigned row,
                   struct wtfg3_row *out);
const char *wtfg3_menu_name(unsigned menu);

/* Loader log (loader.c): finds the last "=== wtfg3-mods loader start, pid
 * <pid>" line and, after it, counts "mod loaded: <name> v" lines (marking
 * known plugins as loaded) and reads "mctutorial-guard: <status>". Without
 * that session the counts and guard stay unknown. */
void wtfg3_loader_parse(const char *text, size_t size, int pid, struct wtfg3_status *status);

#endif
