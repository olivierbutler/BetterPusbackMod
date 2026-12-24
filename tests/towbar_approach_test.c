/* ENGM #92: run the tug from spawn to the actual coupling guard. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <acfutils/helpers.h>
#include <acfutils/math.h>
#include <acfutils/safe_alloc.h>
#include "driving.h"
#include "pushback_step.h"
#include "towbar_kinematics.h"
#include "fast_brake_handoff.h"

#define _(s) (s)
#define BP_WARN_LOG ""
#define BP_INFO_LOG ""
enum { LIFT_GRAB, LIFT_WINCH, LIFT_TOWBAR, MSG_DRIVING_UP, MSG_RDY2CONN };
int bp_xp_ver = 12450;
void log_impl(const char *file, int line, const char *fmt, ...)
{ UNUSED(file); UNUSED(line); UNUSED(fmt); }
void XPLMDebugString(const char *msg) { UNUSED(msg); }
typedef struct {
    double rear_z, height, apch_dist, lift_wall_z, plat_z;
    int lift_type;
    bool drive_debug, anim_debug;
    bp_bar_geometry_t bar;
} tug_info_t;
typedef struct {
    tug_info_t *info;
    vehicle_t veh, veh_slow;
    vehicle_pos_t pos;
    list_t segs;
    double last_mis_hdg, cur_steer;
    bool load_in_prog, steer_override;
    bp_bar_state_t bar;
} tug_t;
static tug_info_t info;
static tug_t tug;
static struct { tug_t *tug; } bp_ls = {&tug};
static struct {
    vehicle_pos_t cur_pos;
    struct { double nw_z, tirrad; } acf;
    struct { vect2_t start_acf_pos; } winching;
    list_t segs;
    pushback_step_t step;
    double cur_t, step_start_t, last_voice_t;
    bool preserve_rejected_legacy_route, reconnect, fast_brakes_relinquished;
    bp_fast_brake_handoff_t fast_brake_handoff;
} bp;
static bool near, fast, late_plan_requested, plan_complete, slave_mode,
    cfg_ignore_park_break, parking;
static int bp_conf, failures, brake_writes;
static void conf_get_b(int cfg, const char *key, bool_t *value)
{ UNUSED(cfg); assert(!strcmp(key, "tug_starts_next_plane")); *value = near; }
static void msg_play(int msg) { assert(msg == MSG_DRIVING_UP); }
static double msg_dur(int msg) { assert(msg == MSG_RDY2CONN); return 1; }
static bool bp_fast_ground_handling(void) { return fast; }
static double artificial_delay(double t) { return fast ? 0 : t; }
static bool pbrake_is_set(void) { return parking; }
static void brakes_set(bool on) { assert(on); brake_writes++; }
void XPLMSpeakString(const char *msg) { assert(msg); }
#if HAVE_PLAN_RETENTION
static bool bp_connected;
static bool emergency_tow_is_active(void) { return false; }
static bool bp_cam_is_running(void) { return false; }
#endif
static void bp_complete(void)
{
    failures++;
    bp.step = PB_STEP_OFF;
    bp.preserve_rejected_legacy_route = plan_complete = false;
    while (list_head(&bp.segs)) free(list_remove_head(&bp.segs));
}
typedef struct { bool writable; } dr_t;
static bool dr_find(dr_t *dr, const char *name) { UNUSED(dr); UNUSED(name); return false; }
static int dr_geti(dr_t *dr) { UNUSED(dr); return 0; }
static void dr_seti(dr_t *dr, int v) { UNUSED(dr); UNUSED(v); }
static double tug_lift_wall_off(tug_t *t) { UNUSED(t); return 0; }
static void towbar_update(vect2_t pos, double hdg, bool_t pos_only)
{ UNUSED(pos); UNUSED(hdg); UNUSED(pos_only); assert(tug.bar.attached); }
#include "approach.inc"

static void init(double heading, double tire)
{
    memset(&bp, 0, sizeof bp);
    memset(&tug, 0, sizeof tug);
    info = (tug_info_t){.lift_type = LIFT_TOWBAR, .height = MODEL_HEIGHT,
        .rear_z = MODEL_REAR_Z, .apch_dist = MODEL_APCH_DIST};
    const double hitch[] = {MODEL_TOWBAR_HITCH}, pin[] = {MODEL_TOWBAR_PIN};
    const double pitch[] = {MODEL_TOWBAR_PITCH_RANGE};
    info.bar = (bp_bar_geometry_t){.hitch_z = hitch[0], .hitch_h = hitch[1],
        .pin_z = pin[0], .pin_y = pin[1], .min_pitch = pitch[0],
        .max_pitch = pitch[1], .carry_pitch = pitch[2]};
    tug.info = &info;
    tug.bar.pitch = BP_BAR_RAD(info.bar.carry_pitch);
    tug.veh = (vehicle_t){.wheelbase = MODEL_FRONT_Z - MODEL_REAR_Z,
        .max_steer = MODEL_MAX_STEER, .fixed_z_off = MODEL_REAR_Z,
        .max_fwd_spd = MODEL_MAX_FWD_SPEED, .max_rev_spd = MODEL_MAX_REV_SPEED,
        .max_fwd_ang_vel = TUG_MAX_ANG_VEL, .max_rev_ang_vel = TUG_MAX_ANG_VEL,
        .max_centr_accel = TUG_MAX_CENTR_ACCEL, .max_accel = TUG_MAX_ACCEL,
        .max_decel = TUG_MAX_DECEL, .xp10_bug_ign = B_TRUE};
    tug.veh_slow = tug.veh;
    tug.veh_slow.max_rev_spd /= 10;
    tug.veh_slow.max_fwd_spd /= 10;
    tug.veh_slow.max_accel /= 3;
    tug.veh_slow.max_decel /= 3;
    bp.cur_pos.pos = VECT2(5141.81605775, -33999.1504767);
    bp.cur_pos.hdg = heading;
    bp.acf.nw_z = -14.3042640686;
    bp.acf.tirrad = tire;
    bp.step = PB_STEP_START;
    bp.cur_t = 100;
    parking = plan_complete = bp.preserve_rejected_legacy_route = true;
    failures = brake_writes = 0;
    list_create(&bp.segs, sizeof(seg_t), offsetof(seg_t, node));
    list_create(&tug.segs, sizeof(seg_t), offsetof(seg_t, node));
    list_insert_tail(&bp.segs, calloc(1, sizeof(seg_t)));
}

static void cleanup(void)
{
    while (list_head(&tug.segs)) free(list_remove_head(&tug.segs));
    while (list_head(&bp.segs)) free(list_remove_head(&bp.segs));
    list_destroy(&tug.segs);
    list_destroy(&bp.segs);
}

static void drive(bool slow, int fps)
{
    for (int i = 0; !tug_is_stopped(&tug); i++) {
        assert(i < 120 * 120);
        double dt = fps ? 1.0 / fps : (i % 3 ? .01 : .05);
        tug_run_impl(&tug, dt, slow, 1, 0);
        bp.cur_t += dt;
        if (slow) pb_step_driving_up_connect();
    }
}

static void check_failure(void)
{
    assert(failures == 1 && bp.step == PB_STEP_OFF && !tug.bar.attached);
#if HAVE_PLAN_RETENTION
    assert(plan_complete && bp.preserve_rejected_legacy_route && list_count(&bp.segs) == 1);
#else
    assert(!plan_complete && !list_head(&bp.segs));
#endif
}

static void approach(double h, double tire, int fps, bool original)
{
    init(h, tire);
    if (original) { old_spawn(near); old_start(); }
    else { spawn(near); pb_step_start(); }
    assert(bp.step == PB_STEP_DRIVING_UP_CLOSE && !failures);
    if (!near) {
        const seg_t *straight = list_tail(&tug.segs);
        assert(straight && straight->type == SEG_TYPE_STRAIGHT && straight->backward);
        assert(fabs(straight->len - (original ? 2.1 : 10.2)) < 1e-6);
    }
    drive(false, fps);
    if (original) {
        /* Verify that it is the second planner call, not the pitch check. */
        const vect2_t dir = hdg2dir(h);
        const vect2_t stage = vect2_add(bp.cur_pos.pos,
            vect2_scmul(dir, -bp.acf.nw_z + info.apch_dist));
        const double offset = vect2_dotprod(vect2_sub(tug.pos.pos, stage),
            vect2_norm(dir, B_TRUE));
        assert(offset > 1 && offset < 1.5);
        assert(rel_hdg(h, tug.pos.hdg) > 12 && rel_hdg(h, tug.pos.hdg) < 15);
        bp_bar_state_t target = tug.bar;
        assert(towbar_connection_pitch(&target.pitch));
        const vect2_t pin = towbar_origin(bp.cur_pos.pos, h, &target);
        assert(compute_segs(&tug.veh, tug.pos.pos, tug.pos.hdg, pin, h, &tug.segs) == -1);
        assert(!list_head(&tug.segs));
    }
    bp.step = PB_STEP_WAITING_FOR_PBRAKE;
    bp.step_start_t = bp.cur_t - STATE_TRANS_DELAY;
    pb_step_waiting_for_pbrake();
    if (original) {
        check_failure();
    } else {
        assert(!failures && bp.step == PB_STEP_DRIVING_UP_CONNECT && list_head(&tug.segs));
        drive(true, fps);
        if (bp.step == PB_STEP_DRIVING_UP_CONNECT) {
            bp.cur_t += STATE_TRANS_DELAY + .01;
            pb_step_driving_up_connect();
        }
        assert(bp.step == PB_STEP_GRABBING && !tug.bar.attached);
        pb_step_grab();
        assert(tug.bar.attached && !failures && brake_writes > 0);
    }
    cleanup();
}

static void unchanged_path(int type, bool debug)
{
    init(16.22, .4);
    info.lift_type = type;
    info.drive_debug = debug;
    old_spawn(near);
    old_start();
    vehicle_pos_t before = tug.pos;
    list_t original;
    list_create(&original, sizeof(seg_t), offsetof(seg_t, node));
    list_move_tail(&original, &tug.segs);
    bp.step = PB_STEP_START;
    spawn(near);
    pb_step_start();
    assert(vect2_dist(before.pos, tug.pos.pos) == 0 && before.hdg == tug.pos.hdg &&
           before.spd == tug.pos.spd && list_count(&original) == list_count(&tug.segs));
    for (seg_t *s = list_head(&tug.segs); s; s = list_next(&tug.segs, s)) {
        seg_t *old = list_remove_head(&original);
        assert(s->type == old->type && s->backward == old->backward &&
               vect2_dist(s->start_pos, old->start_pos) == 0 &&
               vect2_dist(s->end_pos, old->end_pos) == 0 &&
               s->start_hdg == old->start_hdg && s->end_hdg == old->end_hdg);
        free(old);
    }
    list_destroy(&original);
    cleanup();
}

static void check_limits(double offset, double angle)
{
    init(0, .4);
    bp.step = PB_STEP_GRABBING;
    assert(towbar_connection_pitch(&tug.bar.pitch));
    tug.pos.pos = towbar_origin(bp.cur_pos.pos, bp.cur_pos.hdg, &tug.bar);
    tug.pos.pos.x += offset;
    tug.pos.hdg = angle;
    pb_step_grab();
    check_failure();
    cleanup();
}

int main(void)
{
    const double headings[] = {16.2202739716, 0, 1, 45, 90, 135, 180, 270, 359.9, 359.99, .01};
    const int fps[] = {20, 30, 60, 120, 0};
    for (int mode = 0; mode < 4; mode++) {
        fast = mode & 1;
        late_plan_requested = mode & 2;
        near = false;
        approach(headings[0], .4, 60, true);
        for (int short_path = 0; short_path < 2; short_path++) {
            near = short_path;
            unchanged_path(LIFT_GRAB, false);
            unchanged_path(LIFT_WINCH, false);
            unchanged_path(LIFT_TOWBAR, true);
            if (near) unchanged_path(LIFT_TOWBAR, false);
            for (size_t h = 0; h < sizeof headings / sizeof *headings; h++)
                for (size_t f = 0; f < sizeof fps / sizeof *fps; f++)
                    for (int r = 30; r <= 50; r++)
                        approach(headings[h], r / 100., fps[f], false);
        }
    }
    check_limits(0, 5.01);
    check_limits(1.01, 0);
    /* A custom tug with insufficient steering must fail safely, not attach. */
    near = false;
    init(headings[0], .4);
    tug.veh.max_steer = 25;
    spawn(near);
    pb_step_start();
    assert(!failures);
    drive(false, 60);
    bp.step = PB_STEP_WAITING_FOR_PBRAKE;
    bp.step_start_t = bp.cur_t - STATE_TRANS_DELAY;
    pb_step_waiting_for_pbrake();
    check_failure();
    cleanup();
    puts("ENGM: old failure reproduced; 9240 long/short coupling cases passed.");
    return 0;
}
