/* SPDX-License-Identifier: MIT */
#include "api.h"
#include "ew_panel_ew.h"

#include <inttypes.h>

#define WTFG3_KEYDIAG_TAG "wtfg3-panel-keydiag"
#define WTFG3_KEYDIAG_VERSION "0.1.0"

/* Runs on the EW GUI thread: wtfg3_log() only queues the line for the worker. */
static bool wtfg3_log_key(void *root, int32_t key, uint8_t edge, enum wtfg3_stock_state stock,
                         uint64_t now)
{
    (void)root;
    const char *event = "unknown";
    if (edge == 0)
        event = "release";
    else if (edge == 1)
        event = "press";
    else if (edge == 2)
        event = "repeat";

    const char *closed = "unknown";
    if (stock == WTFG3_STOCK_CLOSED_250)
        closed = "yes";
    else if (stock == WTFG3_STOCK_OPEN || stock == WTFG3_STOCK_CLOSED_WAIT)
        closed = "no";

    wtfg3_log(WTFG3_LOG_INFO, "ew=%" PRId32 " event=%s raw=%u stock_closed_250=%s t_ms=%" PRIu64,
             key, event, (unsigned)edge, closed, now == UINT64_MAX ? 0 : now);
    return false;
}

static int wtfg3_init(void)
{
    static const struct wtfg3_ew_panel_hooks hooks = {
        .trace_path = WTFG3_PANEL_DIAG_TRACE, .key = wtfg3_log_key,
        /* Its purpose: log stock_closed_250 with every key. */
        .drawer_scan = true,
    };
    wtfg3_log_open(WTFG3_PANEL_DIAG_LOG, WTFG3_KEYDIAG_TAG);
    wtfg3_log(WTFG3_LOG_INFO, "start: panel-keydiag v" WTFG3_KEYDIAG_VERSION " pid=%d",
             (int)getpid());
    if (!wtfg3_flag_enabled(WTFG3_PANEL_DIAG_FLAG)) {
        wtfg3_log(WTFG3_LOG_INFO, "disabled: flag %s absent", WTFG3_PANEL_DIAG_FLAG);
        wtfg3_log_close();
        return -1;
    }
    wtfg3_log(WTFG3_LOG_INFO, "flag: %s present", WTFG3_PANEL_DIAG_FLAG);
    if (wtfg3_flag_enabled(WTFG3_PANEL_VIEW_FLAG)) {
        wtfg3_log(WTFG3_LOG_WARN, "disabled: control-panel flag also present");
        wtfg3_log_close();
        return -1;
    }
    int result = wtfg3_ew_panel_start(&hooks);
    if (result != 0)
        wtfg3_log_close();
    return result;
}

WTFG3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)
{
    static const wtfg3_mod_t mod = {
        .name = "panel-keydiag", .version = WTFG3_KEYDIAG_VERSION,
        .api_version = WTFG3_MOD_API_VERSION, .init = wtfg3_init
    };
    return &mod;
}
