#ifndef AG_WEB_PREVIEW_CLOCK_H
#define AG_WEB_PREVIEW_CLOCK_H
#include <stdbool.h>
#include <stdint.h>
/* Own finite-preview timing, no wall clock, GPU or platform operations.
 * Caller uses one monotonic millisecond timebase; input never renews the lease. */
typedef struct {uint64_t marker,last_ms,deadline_ms,animate_until_ms;} ag_web_preview_clock;
typedef struct {bool expired,draw;unsigned wait_ms;} ag_web_preview_plan;
bool ag_web_preview_clock_init(ag_web_preview_clock *clock,uint64_t now_ms,unsigned lifetime_ms);
bool ag_web_preview_clock_changed(ag_web_preview_clock *clock,uint64_t now_ms);
bool ag_web_preview_clock_plan(ag_web_preview_clock *clock,uint64_t now_ms,ag_web_preview_plan *out);
#endif
