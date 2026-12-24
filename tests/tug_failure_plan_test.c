/* Copyright 2026 xpxop. Supplied under the CDDL 1.0 (see COPYING). */
#include <assert.h>
#include <stddef.h>
#include <string.h>

typedef int bool_t;
enum { B_FALSE, B_TRUE };
typedef struct { int count; } list_t;
typedef struct { int node; } seg_t;
#define BP_WARN_LOG ""
#define BP_INFO_LOG ""

static struct { list_t segs; int step; bool_t preserve_rejected_legacy_route; } bp;
static int slave_mode, bp_connected, emergency, planner_running;
static int plan_complete, complete_calls, speak_calls, log_calls;

static void list_create(list_t *l, size_t size, size_t off) {
    (void)size; (void)off;
    l->count = 0;
}
static void list_move_tail(list_t *dst, list_t *src) {
    dst->count += src->count;
    src->count = 0;
}
static void list_destroy(list_t *l) { assert(l->count == 0); }
static void *list_head(const list_t *l) { return l->count ? (void *)l : NULL; }
static int emergency_tow_is_active(void) { return emergency; }
static int bp_cam_is_running(void) { return planner_running; }
static void XPLMSpeakString(const char *msg) { (void)msg; ++speak_calls; }
static void logMsg(const char *fmt, ...) { (void)fmt; ++log_calls; }
/* Like the real one: deletes the plan and resets all pushback state. */
static void bp_complete(void) {
    bp.segs.count = 0;
    plan_complete = B_FALSE;
    memset(&bp, 0, sizeof(bp));
    ++complete_calls;
}

#include "tug_failure.inc"

int main(void) {
    for (unsigned mask = 0; mask < 128; ++mask) {
        memset(&bp, 0, sizeof(bp));
        slave_mode = !!(mask & 1);
        bp_connected = !!(mask & 2);
        emergency = !!(mask & 4);
        planner_running = !!(mask & 8);
        bp.segs.count = (mask & 16) ? 3 : 0;
        bp.preserve_rejected_legacy_route = !!(mask & 64);
        plan_complete = bp.segs.count != 0;
        complete_calls = speak_calls = 0;
        int keep = !slave_mode && !bp_connected && !emergency &&
            !planner_running && (mask & 16);

        bp_tug_failed((mask & 32) ? "message" : NULL);
        assert(complete_calls == 1);
        assert(speak_calls == !!(mask & 32));
        assert(bp.segs.count == (keep ? 3 : 0));
        assert(!keep || plan_complete);
        /* The legacy route protection stays with a kept plan. */
        assert(bp.preserve_rejected_legacy_route == (keep && (mask & 64)));
    }
    return 0;
}
