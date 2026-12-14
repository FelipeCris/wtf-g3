/* SPDX-License-Identifier: MIT */
#include "ew_panel_state.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    struct wtfg3_stock_observer state = {0};
    assert(wtfg3_stock_update(&state, 1, 0, false, 0) == WTFG3_STOCK_UNKNOWN);
    assert(wtfg3_stock_update(&state, 1, 2, true, 10) == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_stock_update(&state, 1, 2, true, 110) == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_stock_update(&state, 1, 2, true, 210) == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_stock_update(&state, 1, 2, true, 259) == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_stock_update(&state, 1, 2, true, 260) == WTFG3_STOCK_CLOSED_250);
    assert(wtfg3_stock_update(&state, 1, 2, false, 261) == WTFG3_STOCK_OPEN);
    assert(wtfg3_stock_update(&state, 1, 2, true, 262) == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_stock_update(&state, 1, 2, true, 363) == WTFG3_STOCK_CLOSED_WAIT);
    assert(state.closed_since_ms == 363);
    assert(wtfg3_stock_update(&state, 1, 3, true, 364) == WTFG3_STOCK_CLOSED_WAIT);
    assert(state.closed_since_ms == 364);
    assert(wtfg3_stock_update(&state, 4, 3, true, 365) == WTFG3_STOCK_CLOSED_WAIT);
    assert(state.closed_since_ms == 365);
    assert(wtfg3_stock_update(&state, 4, 3, true, 364) == WTFG3_STOCK_CLOSED_WAIT);
    assert(state.closed_since_ms == 364);
    assert(wtfg3_stock_update(&state, 4, 3, true, UINT64_MAX) == WTFG3_STOCK_UNKNOWN);
    assert(state.root == 0 && !state.closed);
    puts("PASS: drawer observation and 250 ms admission");
    return 0;
}
