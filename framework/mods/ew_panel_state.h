/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_EW_PANEL_STATE_H
#define WTFG3_EW_PANEL_STATE_H

#include <stdbool.h>
#include <stdint.h>

enum wtfg3_stock_state {
    WTFG3_STOCK_UNKNOWN,
    WTFG3_STOCK_OPEN,
    WTFG3_STOCK_CLOSED_WAIT,
    WTFG3_STOCK_CLOSED_250,
};

struct wtfg3_stock_observer {
    uintptr_t root;
    uintptr_t container;
    uint64_t last_ms;
    uint64_t closed_since_ms;
    bool closed;
};

static inline enum wtfg3_stock_state wtfg3_stock_update(
    struct wtfg3_stock_observer *observer, uintptr_t root, uintptr_t container,
    bool closed, uint64_t now)
{
    if (!root || !container || now == UINT64_MAX) {
        *observer = (struct wtfg3_stock_observer){0};
        return WTFG3_STOCK_UNKNOWN;
    }
    if (!observer->closed || !closed || observer->root != root ||
        observer->container != container || now < observer->last_ms ||
        now - observer->last_ms > 100) {
        observer->closed_since_ms = now;
    }
    observer->root = root;
    observer->container = container;
    observer->last_ms = now;
    observer->closed = closed;
    if (!closed)
        return WTFG3_STOCK_OPEN;
    return now - observer->closed_since_ms >= 250 ?
           WTFG3_STOCK_CLOSED_250 : WTFG3_STOCK_CLOSED_WAIT;
}

#endif
