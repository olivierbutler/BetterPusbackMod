#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "support/base.h"
#include "support/math_support.h"
#include "driving.h"
#include "towbar_kinematics.h"
#include "towbar_speed.h"
#include "pushback_motion_force.h"

enum { PB_STEP_PUSHING, PB_STEP_STOPPING, PB_STEP_STOPPED };
enum { LIFT_GRAB, LIFT_TOWBAR };
typedef struct {
    int lift_type;
    double max_tow_rev_speed, max_tow_fwd_speed;
} tug_info_t;
typedef struct { tug_info_t *info; bp_bar_state_t bar; } tug_t;
static tug_info_t info = {LIFT_TOWBAR, 1.11, 2};
static tug_t tug = {&info, {.attached = true}};
static struct { tug_t *tug; } bp_ls = {&tug};
static struct {
    int step;
    bool_t last_seg_is_back;
    vehicle_t veh;
    vehicle_pos_t cur_pos;
    double d_t, motion_integral, motion_brake_force, last_force,
        last_mis_hdg, tug_weight_force;
} bp;
int bp_xp_ver = 12450;
#include "towbar_speed_integration.inc"

int main(void)
{
    bp.veh = (vehicle_t){.wheelbase = 15.7368704081, .max_fwd_ang_vel = 6,
        .max_rev_ang_vel = 4, .max_accel = .25};
    bp.d_t = 1.0 / 120;
    bp.step = PB_STEP_PUSHING;
    motion_reset();
    const seg_t last = {.type = SEG_TYPE_STRAIGHT, .backward = B_TRUE};
    bp.last_seg_is_back = B_TRUE;
    bp.cur_pos.spd = -0.19;
    assert(!motion_terminal_crawl_entry(&last, 2));
    info.lift_type = LIFT_GRAB;
    assert(motion_terminal_crawl_entry(&last, 2));
    info.lift_type = LIFT_TOWBAR;
    tug.bar.a = BP_BAR_RAD(58.1);
    bp.cur_pos.spd = -1.83;
    bp.motion_integral = -.3;
    double target = towbar_limit_speed(-2.22, 2);
    assert(target < -1.36 && target > -1.38 && bp.motion_integral == 0);

    bp.step = PB_STEP_STOPPING;
    tug.bar.a = BP_BAR_RAD(70);
    target = towbar_limit_speed(-1.2, 2);
    assert(target < -.79 && target > -.81);
    motion.bar_speed.aircraft_m = -.01;
    motion.bar_speed.rear_m = -.04;
    motion.bar_speed.observed = true;
    target = towbar_limit_speed(-1.2, 2);
    assert(fabs(target + .555) < 1e-12);
    assert(towbar_limit_speed(0, 2) == 0);

    /* A binding route-envelope brake command still owns the force even
     * when the towbar target is capped; the cap must not replace it. */
    bp_motion_force_t capped, uncapped;
    assert(bp_motion_pi(2, bp.d_t, 52468, 5000, .25, target, -1.2,
        0, 0, 30000, &capped));
    assert(bp_motion_pi(2, bp.d_t, 52468, 5000, .25, -1.2, -1.2,
        0, 0, 30000, &uncapped));
    assert(capped.force == uncapped.force && capped.requested_force == 30000);

    /* Stop/hold and the discontinuity owner clear the cap, not brake state.
     * After resume the next valid observation starts a fresh bound. */
    motion_disarm_watch();
    assert(motion.bar_speed.direction == 0 && !motion.bar_speed.observed);
    tug.bar.a = 0;
    bp.step = PB_STEP_PUSHING;
    assert(towbar_limit_speed(-2.22, 2) == -2.22);
    motion.bar_speed.pending_aircraft_m = .0005;
    tug.bar.hold.holding = tug.bar.hold.zero_target = true;
    motion_discontinuity();
    assert(!tug.bar.hold.holding && !tug.bar.hold.zero_target);
    assert(motion.reanchor && motion.bar_speed.pending_aircraft_m == 0);
    assert(!motion.bar_speed.observed && motion.bar_speed.direction == 0);
    motion_reset();
    assert(!motion.reanchor && towbar_limit_speed(4, 2) == 4);

    tug.bar.a = BP_BAR_RAD(70);
    bp.motion_integral = -.3;
    bp_bar_speed_t before = motion.bar_speed;
    assert(towbar_limit_speed(-1.11, 1) == -1.11);
    info.lift_type = LIFT_GRAB;
    assert(towbar_limit_speed(-2.22, 2) == -2.22);
    info.lift_type = LIFT_TOWBAR;
    tug.bar.attached = false;
    assert(towbar_limit_speed(-2.22, 2) == -2.22);
    tug.bar.attached = true;
    bp.step = PB_STEP_STOPPED;
    assert(towbar_limit_speed(-2.22, 2) == -2.22);
    assert(bp.motion_integral == -.3 && !memcmp(&before, &motion.bar_speed, sizeof before));
    puts("Towbar speed integration: automatic stopping, envelope priority, reset and bypass cases passed");
}
