/* SPDX-License-Identifier: MIT */
#include "panel_content.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const struct wtfg3_plugin wtfg3_plugins[WTFG3_PLUGIN_COUNT] = {
    {"analog-compositor", "analog-compositor-on", false},
    {"analog-source", "analog-source-on", false},
    {"menu-inject", "menu-inject-on", false},
    /* panel-keydiag and control-panel refuse to run together (both inits). */
    {"panel-keydiag", "panel-keydiag-on", true},
};

static const char *const wtfg3_menu_names[WTFG3_MENU_PLUGIN0] = {
    "bar", "Plugins", "Settings", "Info",
};

const char *wtfg3_menu_name(unsigned menu)
{
    if (menu < WTFG3_MENU_PLUGIN0)
        return wtfg3_menu_names[menu];
    if (menu < WTFG3_MENU_COUNT)
        return wtfg3_plugins[menu - WTFG3_MENU_PLUGIN0].id;
    return "?";
}

void wtfg3_status_unknown(struct wtfg3_status *status)
{
    memset(status, 0, sizeof(*status));
    for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
        status->flag[i] = status->loaded[i] = -1;
    status->mods_loaded = -1;
    snprintf(status->guard, sizeof(status->guard), "unknown");
}

unsigned wtfg3_menu_rows(const struct wtfg3_model *model, unsigned menu)
{
    switch (menu) {
    case WTFG3_MENU_BAR:
        return 3;
    case WTFG3_MENU_PLUGINS:
        return WTFG3_PLUGIN_COUNT;
    case WTFG3_MENU_SETTINGS:
        return 1;
    case WTFG3_MENU_INFO:
        return 4;
    default:
        if (menu >= WTFG3_MENU_PLUGIN0 && menu < WTFG3_MENU_COUNT)
            return wtfg3_plugins[menu - WTFG3_MENU_PLUGIN0].hides_panel ? 4 : 3;
        (void)model;
        return 0;
    }
}

static const char *wtfg3_tristate(signed char value)
{
    return value < 0 ? "unknown" : value ? "yes" : "no";
}

bool wtfg3_menu_row(const struct wtfg3_model *model, unsigned menu, unsigned row,
                   struct wtfg3_row *out)
{
    if (row >= wtfg3_menu_rows(model, menu))
        return false;
    *out = (struct wtfg3_row){.kind = WTFG3_ROW_LABEL, .child = -1, .action = WTFG3_ACTION_NONE,
                             .plugin = -1};
    char *caption = out->caption;
    const size_t size = sizeof(out->caption);
    switch (menu) {
    case WTFG3_MENU_BAR:
        out->kind = WTFG3_ROW_ENTRY;
        out->child = (int)(WTFG3_MENU_PLUGINS + row);
        snprintf(caption, size, "%s", wtfg3_menu_names[WTFG3_MENU_PLUGINS + row]);
        return true;
    case WTFG3_MENU_PLUGINS:
        out->kind = WTFG3_ROW_SUBMENU;
        out->child = (int)(WTFG3_MENU_PLUGIN0 + row);
        snprintf(caption, size, "< %s", wtfg3_plugins[row].id);
        return true;
    case WTFG3_MENU_SETTINGS:
        out->kind = WTFG3_ROW_SWITCH;
        out->action = WTFG3_ACTION_SOUNDS;
        out->on = model->settings.panel_sounds;
        snprintf(caption, size, "Panel sounds");
        return true;
    case WTFG3_MENU_INFO:
        if (row == 0)
            snprintf(caption, size, "Panel v%s", WTFG3_PANEL_VERSION);
        else if (row == 1)
            snprintf(caption, size, "Firmware build %s",
                     model->build[0] ? model->build : "unknown");
        else if (row == 2 && model->status.mods_loaded >= 0)
            snprintf(caption, size, "Mods loaded: %d", model->status.mods_loaded);
        else if (row == 2)
            snprintf(caption, size, "Mods loaded: unknown");
        else
            snprintf(caption, size, "McTutorial guard: %s", model->status.guard);
        return true;
    default: {
        unsigned plugin = menu - WTFG3_MENU_PLUGIN0;
        if (row == 0) {
            out->kind = WTFG3_ROW_SWITCH;
            out->action = WTFG3_ACTION_PLUGIN_FLAG;
            out->plugin = (int)plugin;
            out->on = model->status.flag[plugin] == 1;
            snprintf(caption, size, "Start at boot");
        } else if (row == 1) {
            snprintf(caption, size, "Running now: %s",
                     wtfg3_tristate(model->status.loaded[plugin]));
        } else if (row == 2) {
            snprintf(caption, size, "Applies after reboot");
        } else {
            snprintf(caption, size, "On: hides this panel");
        }
        return true;
    }
    }
}

/* Next line in [at, end): returns its length, *next past the newline. */
static size_t wtfg3_line(const char *at, const char *end, const char **next)
{
    const char *nl = memchr(at, '\n', (size_t)(end - at));
    *next = nl ? nl + 1 : end;
    return (size_t)((nl ? nl : end) - at);
}

static const char *wtfg3_find(const char *line, size_t length, const char *needle)
{
    size_t n = strlen(needle);
    for (size_t i = 0; n <= length && i <= length - n; ++i)
        if (!memcmp(line + i, needle, n))
            return line + i;
    return NULL;
}

/* "fresh-allocation armed" -> "armed", "skipped: ..." -> "skipped", ... */
static void wtfg3_guard_short(const char *text, size_t length, char *out, size_t size)
{
    static const struct {
        const char *prefix;
        const char *name;
    } names[] = {
        {"fresh-allocation armed", "armed"},
        {"manager already exists", "not needed"},
        {"opted out", "opted out"},
        {"not-run", "not run"},
        {"skipped", "skipped"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t n = strlen(names[i].prefix);
        if (length >= n && !memcmp(text, names[i].prefix, n)) {
            snprintf(out, size, "%s", names[i].name);
            return;
        }
    }
    snprintf(out, size, "unknown");
}

void wtfg3_loader_parse(const char *text, size_t size, int pid, struct wtfg3_status *status)
{
    static const char start[] = "=== wtfg3-mods loader start, pid ";
    static const char loaded[] = "mod loaded: ";
    static const char guard[] = "mctutorial-guard: ";
    for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
        status->loaded[i] = -1;
    status->mods_loaded = -1;
    snprintf(status->guard, sizeof(status->guard), "unknown");
    if (!text || pid <= 0)
        return;
    const char *end = text + size, *session = NULL, *next;
    for (const char *at = text; at < end; at = next) {
        size_t length = wtfg3_line(at, end, &next);
        const char *hit = wtfg3_find(at, length, start);
        if (!hit)
            continue;
        const char *number = hit + sizeof(start) - 1;
        size_t left = length - (size_t)(number - at);
        char digits[16];
        size_t n = 0;
        while (n < left && n + 1 < sizeof(digits) && number[n] >= '0' && number[n] <= '9') {
            digits[n] = number[n];
            ++n;
        }
        digits[n] = '\0';
        if (n && n < left && (number[n] == ',' || number[n] == ' ') && atoi(digits) == pid)
            session = next;
    }
    if (!session)
        return;
    status->mods_loaded = 0;
    for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
        status->loaded[i] = 0;
    for (const char *at = session; at < end; at = next) {
        size_t length = wtfg3_line(at, end, &next);
        if (wtfg3_find(at, length, start))
            break; /* a later session of another process */
        const char *hit = wtfg3_find(at, length, guard);
        if (hit) {
            const char *value = hit + sizeof(guard) - 1;
            wtfg3_guard_short(value, length - (size_t)(value - at), status->guard,
                             sizeof(status->guard));
            continue;
        }
        hit = wtfg3_find(at, length, loaded);
        if (!hit)
            continue;
        const char *name = hit + sizeof(loaded) - 1;
        size_t left = length - (size_t)(name - at);
        const char *space = memchr(name, ' ', left);
        if (!space || space == name)
            continue;
        ++status->mods_loaded;
        size_t name_length = (size_t)(space - name);
        for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i)
            if (strlen(wtfg3_plugins[i].id) == name_length &&
                !memcmp(wtfg3_plugins[i].id, name, name_length))
                status->loaded[i] = 1;
    }
}
