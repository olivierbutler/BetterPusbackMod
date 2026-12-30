#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef strlcpy
#undef strlcpy
#endif
#include "support/math_support.h"
#include <XPLMUtilities.h>
#include "driving.h"
#include "gate_route_cache.h"

#define _(str) (str)
#define BP_INFO_LOG ""
#define BP_WARN_LOG ""
#define STATE_TRANS_DELAY 1
#define GATE_ROUTE_SAVE_NEEDS_REPLACEMENT 1
enum { MSG_CONNECTED, MSG_START_PB, MSG_START_PB_NOSTART,
    MSG_START_TOW, MSG_START_TOW_NOSTART };
enum { PLANNER_ROUTE_PROMPT_NONE, PLANNER_ROUTE_PROMPT_SELECT,
    PLANNER_ROUTE_PROMPT_REPLACE };
typedef int gate_route_save_policy_t;
static struct {
    vehicle_t veh;
    list_t segs;
    int step;
    double cur_t, step_start_t, last_voice_t;
    bool_t preserve_rejected_legacy_route;
} bp;
static struct { bool_t active; } push_manual;
static struct { int num_engns; } drs = {2};
static bool_t slave_mode, late_plan_requested, plan_complete, parking,
    planner_running, allow_load;
static unsigned replans, disables, messages, closes, notices;
static const char *bp_hint_status_str;
static gate_route_context_t planner_gate_context;
static struct {
    gate_route_slot_info_t slots[GATE_ROUTE_CACHE_SLOT_COUNT];
    int prompt, loaded_slot, save_slot, hover_choice, mouse_down_choice;
    unsigned slot_count;
    bool_t dirty, new_route, suppress_save;
} planner_gate_routes;
static int planner_pred_key;
static double load_radius;

void log_impl(const char *file, int line, const char *fmt, ...)
{ (void)file; (void)line; (void)fmt; }
static bool_t acf_is_compatible(void) { return B_TRUE; }
static bool_t acf_on_gnd_stopped(const char **reason) { (void)reason; return B_TRUE; }
static bool_t eng_ok2start(void) { return B_TRUE; }
static bool_t eng_is_running(void) { return B_FALSE; }
static bool_t pbrake_is_set(void) { return parking; }
static bool_t bp_cam_is_running(void) { return planner_running; }
static int dr_geti(const int *dr) { return *dr; }
static double msg_dur(int id) { (void)id; return 0; }
static double artificial_delay(double value) { return value; }
static void msg_play(int id) { (void)id; messages++; }
static void enable_replanning(void) { replans++; }
static void disable_replanning(void) { disables++; }
static bool_t towbar_manual_begin(void) { assert(push_manual.active && !slave_mode); return B_FALSE; }
static void planner_clear_predicted_segments(void) {}
static void planner_prediction_key_invalidate(int *key) { (void)key; }
static void planner_route_show_message(const char *format, ...) { (void)format; notices++; }
XPLMCommandRef XPLMFindCommand(const char *name) { assert(name); return &closes; }
void XPLMCommandOnce(XPLMCommandRef cmd) { assert(cmd == &closes); closes++; }
static gate_route_save_policy_t gate_route_slot_save_policy(bool recognized,
    bool have_route, bool suppress, int loaded, int save, bool dirty, bool new_route)
{
    (void)recognized; (void)have_route; (void)suppress; (void)loaded;
    (void)save; (void)dirty; (void)new_route;
    return 0;
}
static void bp_delete_all_segs(void) {
    seg_t *seg;
    while ((seg = list_remove_head(&bp.segs)) != NULL) free(seg);
    plan_complete = B_FALSE;
}
static void add(seg_type_t type, double radius, bool_t backward, bool_t right) {
    seg_t *seg = calloc(1, sizeof(*seg));
    assert(seg);
    seg->type = type;
    seg->turn.r = radius;
    seg->turn.right = right;
    seg->backward = backward;
    list_insert_tail(&bp.segs, seg);
}
bool_t gate_route_cache_load(const gate_route_context_t *context,
    unsigned slot, list_t *segs, gate_route_slot_info_t *info) {
    assert(context == &planner_gate_context && segs == &bp.segs);
    if (!allow_load) return B_FALSE;
    *info = planner_gate_routes.slots[slot];
    add(SEG_TYPE_TURN, load_radius, B_TRUE, B_FALSE);
    return B_TRUE;
}
unsigned gate_route_cache_list(const gate_route_context_t *context,
    gate_route_slot_info_t slots[GATE_ROUTE_CACHE_SLOT_COUNT]) {
    (void)context; (void)slots; return 0;
}
static int planner_first_empty_route_slot(void) {
    for (unsigned i = 0; i < GATE_ROUTE_CACHE_SLOT_COUNT; i++)
        if (!planner_gate_routes.slots[i].valid) return (int)i;
    return -1;
}

#include "route_feasibility.inc"

static void reset(void) {
    bp_delete_all_segs();
    bp.veh.wheelbase = 15.7368704081;
    bp.veh.max_steer = 35;
    bp.cur_t = 10;
    bp.step = 3;
    bp.step_start_t = bp.last_voice_t = 0;
    bp.preserve_rejected_legacy_route = B_FALSE;
    slave_mode = push_manual.active = late_plan_requested = parking =
        planner_running = B_FALSE;
    allow_load = B_TRUE;
    plan_complete = B_TRUE;
    replans = disables = messages = closes = notices = 0;
    bp_hint_status_str = NULL;
    memset(&planner_gate_routes, 0, sizeof(planner_gate_routes));
    planner_gate_routes.loaded_slot = planner_gate_routes.save_slot = -1;
}

int main(void) {
    list_create(&bp.segs, sizeof(seg_t), offsetof(seg_t, node));
    const double steering[] = {35, 50, 75};
    const double radii[] = {17.219, 21.81, 24, 26, 29.11, 50};
    unsigned cases = 0;
    for (unsigned i = 0; i < 3; i++) for (unsigned j = 0; j < 6; j++)
        for (unsigned flags = 0; flags < 4; flags++) {
            reset();
            bp.veh.max_steer = steering[i];
            add(SEG_TYPE_STRAIGHT, 51.60, B_TRUE, B_FALSE);
            add(SEG_TYPE_TURN, radii[j], flags & 1, (flags >> 1) & 1);
            bool_t want = RAD2DEG(atan(bp.veh.wheelbase / radii[j])) <=
                steering[i] * 0.9;
            seg_t snapshot = *(seg_t *)list_tail(&bp.segs);
            assert(route_geometry_feasible(&bp.veh, &bp.segs) == want);
            assert(!memcmp(&snapshot, list_tail(&bp.segs), sizeof(snapshot)));
            const char *reason = NULL;
            assert(bp_can_start(&reason) == want);
            assert((reason == NULL) == want);
            assert(late_plan_end_cond() == want);
            planner_route_accept_and_close();
            assert(closes == (unsigned)want && notices == (unsigned)!want);
            pb_step_connected();
            assert(bp.step == 3 + (int)want && messages == (unsigned)want);
            assert(plan_complete == want);
            cases++;
        }
    reset();
    add(SEG_TYPE_TURN, 17.219, B_TRUE, B_FALSE);
    parking = B_TRUE;
    pb_step_connected();
    assert(bp.step == 3 && replans == 1 && !plan_complete && !messages);
    parking = B_FALSE;
    pb_step_connected();
    assert(bp.step == 3 && disables == 1 && !messages);
    bp.step_start_t = 0;
    push_manual.active = B_TRUE;
    assert(bp_can_start(NULL));
    pb_step_connected();
    assert(bp.step == 4 && messages == 1);
    push_manual.active = B_FALSE;
    slave_mode = plan_complete = B_TRUE;
    assert(bp_can_start(NULL) && late_plan_end_cond());

    reset();
    pb_step_connected();
    assert(bp.step == 3 && bp.step_start_t == bp.cur_t && late_plan_requested);
    reset();
    add(SEG_TYPE_TURN, 29.11, B_TRUE, B_FALSE);
    planner_running = B_TRUE;
    pb_step_connected();
    assert(bp.step == 3 && !messages && !late_plan_end_cond());
    planner_running = B_FALSE;
    plan_complete = B_FALSE;
    pb_step_connected();
    assert(bp.step == 3 && !messages && !late_plan_end_cond());
    plan_complete = B_TRUE;
    bp.cur_t += STATE_TRANS_DELAY + 1;
    pb_step_connected();
    assert(bp.step == 4 && messages == 1);

    for (unsigned occupied = 1; occupied <= 2; occupied++) {
        reset();
        for (unsigned slot = 0; slot < occupied; slot++) {
            planner_gate_routes.slots[slot].valid = B_TRUE;
            planner_gate_routes.slots[slot].slot = slot;
        }
        load_radius = 17.219;
        planner_route_select_saved(0);
        assert(!list_head(&bp.segs) && !plan_complete && notices == 1);
        assert(planner_gate_routes.slots[0].valid && planner_gate_routes.loaded_slot == -1);
        assert(planner_gate_routes.new_route && !planner_gate_routes.suppress_save);
        assert(planner_gate_routes.save_slot == (occupied == 1 ? 1 : -1));
        /* Same cache becomes usable if steering authority permits it. */
        bp.veh.max_steer = 75;
        planner_route_select_saved(0);
        assert(list_head(&bp.segs) && planner_gate_routes.loaded_slot == 0);
        assert(!planner_gate_routes.dirty && !planner_gate_routes.new_route);
        cases++;
    }
    reset();
    add(SEG_TYPE_TURN, 17.219, B_TRUE, B_FALSE);
    assert(!admit_close(B_TRUE));
    assert(list_head(&bp.segs) && notices == 1);
    assert(admit_close(B_FALSE));
    assert(!list_head(&bp.segs) && !plan_complete);
    assert(admit_close(B_FALSE)); /* Empty cancellation is harmless. */
    assert(notices == 1);
    add(SEG_TYPE_TURN, round(planner_min_turn_radius(&bp.veh) * 1000) / 1000,
        B_TRUE, B_FALSE);
    assert(route_geometry_feasible(&bp.veh, &bp.segs));
    assert(admit_close(B_TRUE));
    assert(list_head(&bp.segs) && notices == 1);
    ((seg_t *)list_head(&bp.segs))->turn.r = NAN;
    assert(!route_geometry_feasible(&bp.veh, &bp.segs));
    ((seg_t *)list_head(&bp.segs))->turn.r = 100;
    bp.veh.max_steer = NAN;
    assert(!route_geometry_feasible(&bp.veh, &bp.segs));
    bp_delete_all_segs();
    assert(route_geometry_feasible(&bp.veh, &bp.segs));
    list_destroy(&bp.segs);
    printf("%u route geometry/admission cases plus manual, slave, late plan, invalid samples and close passed\n", cases);
}
