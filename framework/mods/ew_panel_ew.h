/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_EW_PANEL_EW_H
#define WTFG3_EW_PANEL_EW_H

#include "ew_panel_log.h"
#include "ew_panel_state.h"

/* Host tests override these paths. */
#ifndef WTFG3_PANEL_DIR
#define WTFG3_PANEL_DIR "/data/local/tmp/wtfg3"
#endif
#define WTFG3_PANEL_DIAG_FLAG WTFG3_PANEL_DIR "/panel-keydiag-on"
#define WTFG3_PANEL_VIEW_FLAG WTFG3_PANEL_DIR "/control-panel-on"
/* Opt-in: force the control panel open once, without hunting the 5D gesture. */
#define WTFG3_PANEL_OPEN_FLAG WTFG3_PANEL_DIR "/control-panel-open"
/* Opt-in (v0.3.1): run the drawer scan diagnostic in the control panel too. */
#define WTFG3_PANEL_SCAN_FLAG WTFG3_PANEL_DIR "/control-panel-scan-on"
#define WTFG3_PANEL_DIAG_LOG WTFG3_PANEL_DIR "/panel-keydiag.log"
#define WTFG3_PANEL_VIEW_LOG WTFG3_PANEL_DIR "/control-panel.log"
#define WTFG3_PANEL_DIAG_TRACE WTFG3_PANEL_DIR "/panel-keydiag.trace"
#define WTFG3_PANEL_VIEW_TRACE WTFG3_PANEL_DIR "/control-panel.trace"

enum wtfg3_ew_library { WTFG3_EW_GLS, WTFG3_EW_RUNTIME };

struct wtfg3_ew_panel_hooks {
    const char *trace_path; /* Crash breadcrumb, see ew_panel_log.h. */
    bool (*bind)(void);
    void (*frame)(void *root, uint64_t now);
    void (*teardown)(void);
    bool (*key)(void *root, int32_t key, uint8_t edge, enum wtfg3_stock_state stock,
                uint64_t now);
    /* Opt-in drawer walks (DuDrawerContainer scan and census). False: no walk
     * ever runs and the stock drawer state stays WTFG3_STOCK_UNKNOWN. The
     * crash-trace fail-safe can still turn requested walks off. */
    bool drawer_scan;
    /* Optional, GUI thread, asked before each walk: true skips the scan and
     * the census and drops the drawer observation (stock reads UNKNOWN until
     * a walk runs again), e.g. while the mod's own views are attached. */
    bool (*walks_paused)(void);
};

/* Bind callbacks run at init. Frame and key callbacks run inside EwGuiRun.
 * The caller opens the log first. Each startup step logs its result; on
 * success the log worker is running before the stock slots change. */
int wtfg3_ew_panel_start(const struct wtfg3_ew_panel_hooks *hooks);
void *wtfg3_ew_panel_symbol(enum wtfg3_ew_library library, const char *symbol, bool function);
/* Read-only bounds check for stock code fingerprints: true when
 * [address, address + size) lies inside one PT_LOAD segment of the gated image
 * with PF_R (and PF_X when code). False before the image gate passed. */
bool wtfg3_ew_panel_mapped(enum wtfg3_ew_library library, const void *address, size_t size,
                          bool code);
/* Most recent stock drawer observation, refreshed each GUI pass just before the
 * frame callback runs. Read-only; it never changes the scan or hook behavior. */
enum wtfg3_stock_state wtfg3_ew_panel_stock_state(void);

/* Stock key focus (CONTROL_PANEL_NATIVE_MENU.md §9). The GUI root is the
 * DuFPVApplication; its updateFocus slot hands CoreGroup.Focus to the highest
 * active layer (global dialog, hint, drawers, dialogs, menus) and back to the
 * base DuOSDView layer only when none of them is active. Stock's own
 * DuFPVApplication_onCursorKey uses the same test as "nothing open". */
enum wtfg3_stock_focus {
    WTFG3_FOCUS_UNKNOWN, /* unbound, not the FPV application, or layout mismatch */
    WTFG3_FOCUS_BASE,    /* DuOSDView owns the 5D: the stock UI is clean */
    WTFG3_FOCUS_OVERLAY, /* a stock menu/drawer/dialog layer (or nothing) owns it */
};
/* Resolves the classes the focus reading needs. Call from a bind hook; the
 * reading stays UNKNOWN until this succeeds. */
bool wtfg3_ew_panel_focus_bind(void);
/* GUI thread, read-only, no tree walk and no dereference of the focused view.
 * *focus receives the root's focused child (NULL when unknown or none). */
enum wtfg3_stock_focus wtfg3_ew_panel_stock_focus(void *root, void **focus);

#endif
