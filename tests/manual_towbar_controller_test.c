/* Real BPB manual steering and lifecycle functions with SDK boundaries stubbed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "driving.h"
#include "support/math_support.h"
#include "pushback_step.h"
#include "towbar_kinematics.h"
#include "towbar_speed.h"
#include "fast_brake_handoff.h"

#define _(x) (x)
#define BP_INFO_LOG ""
void log_impl(const char *file, int line, const char *fmt, ...)
{ fprintf(stderr, "%s:%d: %s\n", file, line, fmt); }
enum { LIFT_GRAB, LIFT_WINCH, LIFT_TOWBAR, MSG_OP_COMPLETE, MSG_CONNECTED,
    MSG_START_PB, MSG_START_TOW, MSG_START_PB_NOSTART, MSG_START_TOW_NOSTART };
typedef int XPLMCommandRef;
typedef int XPLMCommandPhase;
typedef struct {
    int lift_type;
    double rear_z, height;
    bool quick_debug, anim_debug, drive_debug;
    bp_bar_geometry_t bar;
} tug_info_t;
typedef struct {
    tug_info_t *info;
    bp_bar_state_t bar;
    vehicle_t veh;
    vehicle_pos_t pos;
    list_t segs;
    double cur_steer;
} tug_t;
static tug_info_t info;
static tug_t tug;
static struct { tug_t *tug; } bp_ls;
static struct {
    bool active, requested, with_yoke, pause, forward_direction;
    float angle;
} push_manual;
static struct {
    pushback_step_t step;
    double cur_t, step_start_t, last_voice_t, reverse_t, last_force, d_t,
        last_hdg, motion_integral, automatic_push_speed_factor;
    bool stop_from_pause_hold, pause_requested, pause_hold, light_warn,
        last_seg_is_back, reconnect, fast_brakes_relinquished;
    bp_fast_brake_handoff_t fast_brake_handoff;
    struct { double nw_z, tirrad; int nw_i; } acf;
    vehicle_t veh;
    vehicle_pos_t cur_pos, last_pos, d_pos;
    list_t segs;
} bp;
static struct {
    double lbrake, rbrake, axial_force, rot_force_N, joystick,
        tire_steer_cmd, override_steer, num_engns;
} drs;
static struct { double route_steer_cmd_deg, nosewheel_steer_request_deg; } bp_telem;
static struct {
    bool armed, alignment_done, reanchor, fault_handoff, stop_requested;
    bool terminal_crawl;
    const char *fault;
    double previous_tug_speed;
    bp_bar_speed_t bar_speed;
} motion;
static bool slave_mode, coupled, parking, bp_started, cfg_ignore_park_break,
    late_plan_requested, tug_pending_mode, op_complete, plan_complete;
static bool reject_target;
static const char *bp_hint_status_str;
static float joystick[3];
static int joystick_count[3];
static unsigned reads[3], targets, brake_writes, reconnects, end_messages;
static double target_speed, ordinary_steer;

static double dr_getf(const double *v) { return *v; }
static int dr_geti(const double *v) { return (int)*v; }
static int dr_getvf32(const double *ref, float *out, int offset, int count)
{
    assert(ref == &drs.joystick && count == 1 && offset >= 1 && offset <= 2);
    reads[offset]++;
    /* A finite stale value must not be accepted when the SDK count is zero. */
    *out = joystick[offset];
    return joystick_count[offset];
}
static int dr_getvf(const double *ref, double *out, int offset, int count)
{ assert(offset == bp.acf.nw_i && count == 1); *out = *ref; return 1; }
static void dr_setvf(double *ref, const double *value, int offset, int count)
{ assert(offset == bp.acf.nw_i && count == 1); *ref = *value; }
static void dr_setf(double *v, double x) { *v = x; }
static void dr_seti(double *v, int x) { *v = x; }
static void tug_set_TE_snd(tug_t *t, double v, double dt)
{ assert(t == &tug && dt == bp.d_t && v == 0); }
static bool pbrake_is_set(void) { return parking; }
static bool bp_coupling_active(void) { return coupled; }
static bool motion_pilot_interrupt(void)
{ return parking || drs.lbrake >= 0.03 || drs.rbrake >= 0.03; }
static double motion_factor(void) { return motion.armed && !push_manual.active ? 2 : 1; }
static void motion_disarm_watch(void) {}
static void motion_fault(const char *reason) { motion.fault = reason; }
static void motion_reset(void) { memset(&motion, 0, sizeof motion); }
static void brakes_set(bool on) { UNUSED(on); brake_writes++; }
static void tug_set_pos(tug_t *t, vect2_t p, double hdg, double spd)
{ t->pos = (vehicle_pos_t){.pos = p, .hdg = hdg, .spd = spd}; }
static void tug_set_cradle_beeper_on(tug_t *t, bool b) { UNUSED(t); UNUSED(b); }
static void tug_set_lift_in_transit(bool b) { UNUSED(b); }
static void tug_set_TE_override(tug_t *t, bool b) { UNUSED(t); UNUSED(b); }
static void nw_end_requested(void) {}
static void nw_new_operation(bool b) { UNUSED(b); }
static void bp_reconnect_notify(void) { reconnects++; }
static void acf_plg_debut(void) {}
static void msg_play(int m) { if (m == MSG_OP_COMPLETE) end_messages++; }
static double msg_dur(int m) { UNUSED(m); return 1; }
static bool eng_is_running(void) { return false; }
static bool eng_ok2start(void) { return true; }
static void enable_replanning(void) {}
static void disable_replanning(void) {}
static bool bp_cam_is_running(void) { return false; }
bool_t route_geometry_feasible(const vehicle_t *veh, const list_t *segs)
{ UNUSED(veh); UNUSED(segs); return true; }
static const char *bp_route_infeasible_message(void) { return "infeasible"; }
/* pb_step_grab() ends a failed connection through bp_tug_failed() (#90). */
static void bp_tug_failed(const char *msg) { UNUSED(msg); assert(!"unexpected completion"); }
static void pb_step_connect_grab(void) { assert(!"not a towbar"); }
static void pb_step_connect_winch(void) { assert(!"not a towbar"); }
static double artificial_delay(double t) { return t; }
static vehicle_pos_t corr_acf_pos(void) { return bp.cur_pos; }
static double motion_end_course_steer(double h, bool b) { UNUSED(b); return h; }
static void motion_progress(const vehicle_pos_t *p, double speed) { UNUSED(p); UNUSED(speed); }
static void bp_delete_all_segs(void) { while (list_remove_head(&bp.segs)) {} }
#include "manual_towbar_controller.inc"

static void reset(void)
{
    memset(&bp, 0, sizeof bp);
    memset(&tug, 0, sizeof tug);
    memset(&drs, 0, sizeof drs);
    memset(&push_manual, 0, sizeof push_manual);
    memset(&bp_telem, 0, sizeof bp_telem);
    motion_reset();
    info = (tug_info_t){.lift_type = LIFT_TOWBAR, .rear_z = -1.7,
        .bar = {.hitch_z = -3.3, .hitch_h = .5861, .pin_z = 4.47993,
            .pin_y = -.220038, .min_pitch = -1, .max_pitch = 12,
            .carry_pitch = 6, .max_yaw = 60}};
    tug.info = &info;
    tug.veh = (vehicle_t){.wheelbase = 3.4, .max_steer = 35};
    tug.bar = (bp_bar_state_t){.attached = true, .sample_valid = true};
    bp_ls.tug = &tug;
    bp.veh = (vehicle_t){.wheelbase = 15.7368704081, .max_steer = 65,
        .max_fwd_spd = 2, .max_rev_spd = 1.11, .max_accel = .25, .max_decel = .25};
    bp.acf.nw_z = -14.304264; bp.acf.tirrad = .366062;
    bp.d_t = .02; bp.cur_t = 100; bp.last_hdg = NAN;
    bp.step = PB_STEP_PUSHING;
    bp_started = true;
    slave_mode = coupled = parking = cfg_ignore_park_break = false;
    reject_target = false;
    late_plan_requested = tug_pending_mode = op_complete = false;
    plan_complete = true;
    joystick[1] = -1; joystick[2] = 1;
    joystick_count[1] = joystick_count[2] = 1;
    memset(reads, 0, sizeof reads);
    targets = brake_writes = reconnects = end_messages = 0;
    list_create(&bp.segs, sizeof(seg_t), offsetof(seg_t, node));
    list_create(&tug.segs, sizeof(seg_t), offsetof(seg_t, node));
}

static void measured_motion(double v)
{
    double h = bp.last_pos.hdg, a = BP_BAR_DEG(tug.bar.a);
    double delta = BP_BAR_DEG(v * sin(tug.bar.a) / bp.veh.wheelbase * bp.d_t);
    vect2_t pin = vect2_scmul(hdg2dir(h + a), v * bp.d_t);
    vect2_t correction = vect2_scmul(vect2_sub(hdg2dir(h + delta), hdg2dir(h)), bp.acf.nw_z);
    bp.cur_pos.pos = vect2_add(bp.last_pos.pos, vect2_add(pin, correction));
    bp.cur_pos.hdg = normalize_hdg(h + delta);
    bp.cur_pos.spd = v;
    bp.d_pos.hdg = delta;
    towbar_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_FALSE);
    bp.last_pos = bp.cur_pos;
}

static void manual_inputs(void)
{
    reset();
    push_manual.active = push_manual.with_yoke = true;
    assert(bp_run_push_manual());
    assert(tug.bar.manual && reads[1] == 1 && reads[2] == 1);
    assert(fabs(tug.bar.request - BP_BAR_RAD(65)) < 1e-12);
    assert(fabs(target_speed + 1.11 * cos(BP_BAR_RAD(65))) < 1e-12);
    assert(bp_telem.route_steer_cmd_deg == 65 && brake_writes == 0);
    push_manual.with_yoke = false; push_manual.angle = -100;
    assert(bp_run_push_manual() && reads[1] == 1 && reads[2] == 1);
    assert(tug.bar.request == BP_BAR_RAD(-65));
    drs.lbrake = .2; drs.axial_force = drs.rot_force_N = bp.last_force = 100;
    unsigned n = targets;
    assert(bp_run_push_manual() && tug.bar.manual && targets == n);
    assert(drs.axial_force == 0 && drs.rot_force_N == 0 && bp.last_force == 0);
    assert(brake_writes == 0);
    drs.lbrake = 0; push_manual.pause = true;
    assert(bp_run_push_manual() && target_speed == 0 && tug.bar.manual);
    push_manual.pause = false;
    push_manual.forward_direction = true;
    assert(bp_run_push_manual() && target_speed > 0);
    for (unsigned i = 0; i < 4; i++) {
        reset(); push_manual.active = push_manual.with_yoke = true;
        if (i == 0) joystick_count[1] = 0;
        if (i == 1) joystick_count[2] = 0;
        if (i == 2) joystick[1] = NAN;
        if (i == 3) joystick[2] = INFINITY;
        assert(bp_run_push_manual() && motion.fault && target_speed == 0);
        assert(tug.bar.manual && tug.bar.request == 0 && brake_writes == 0);
    }
    reset(); push_manual.active = push_manual.with_yoke = true;
    info.lift_type = LIFT_GRAB;
    assert(bp_run_push_manual() && !tug.bar.manual && ordinary_steer == 65);
    assert(fabs(target_speed + 1.11 * cos(BP_BAR_RAD(65))) < 1e-12);
}

static void stationary_hold(void)
{
    for (int sign = -1; sign <= 1; sign += 2) {
        reset();
        push_manual.active = push_manual.with_yoke = true;
        push_manual.forward_direction = sign > 0;
        joystick[1] = 0;
        tug.bar.a = -.4;
        tug.bar.b = .3;
        measured_motion(0);
        assert(!tug.bar.hold.holding);
        assert(bp_run_push_manual() && tug.bar.hold.zero_target);
        measured_motion(-.00465);
        assert(tug.bar.hold.holding);
        for (int i = 0; i < 500; i++) {
            bp.d_t = i % 2 ? .017 : .023;
            assert(bp_run_push_manual());
            measured_motion(i % 2 ? -.011 : .008);
            assert(tug.bar.hold.holding && !motion.fault);
            assert(tug.cur_steer == 0 && tug.pos.spd == 0 && tug.bar.b == .3);
        }
        bp_bar_state_t before = tug.bar;
        towbar_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_TRUE);
        assert(!memcmp(&before, &tug.bar, sizeof before));
        joystick[1] = -.001f;
        assert(bp_run_push_manual() && !tug.bar.hold.zero_target);
        measured_motion(sign * .01);
        assert(!tug.bar.hold.holding && sign * tug.pos.spd > 0 && !motion.fault);
        assert(brake_writes == 0);
    }
    reset();
    push_manual.active = push_manual.pause = true;
    assert(bp_run_push_manual());
    measured_motion(0);
    assert(tug.bar.hold.holding);
    /* A light warning bypasses bp_run_push_manual and orders deceleration. */
    push_at_speed(0, bp.veh.max_accel, true, true);
    measured_motion(.01);
    assert(!tug.bar.hold.holding && tug.pos.spd > 0);
    assert(bp_run_push_manual());
    measured_motion(0);
    assert(tug.bar.hold.holding);
    parking = true;
    assert(bp_run_push_manual() && !tug.bar.hold.zero_target);
    measured_motion(.01);
    assert(!tug.bar.hold.holding);
    parking = false;
    bp.reverse_t = bp.cur_t;
    assert(bp_run_push_manual() && !tug.bar.hold.zero_target);
    bp.reverse_t = 0;
    reject_target = true;
    assert(bp_run_push_manual() && !tug.bar.hold.zero_target && motion.fault);

    reset();
    push_manual.active = push_manual.pause = true;
    assert(bp_run_push_manual());
    measured_motion(0);
    tug.bar.b = BP_BAR_RAD(60);
    measured_motion(.01);
    assert(motion.fault && !tug.bar.sample_valid && !tug.bar.hold.holding);
}

static void lifecycle(void)
{
    reset(); bp.step = PB_STEP_CONNECTED;
    push_manual.active = true;
    pb_step_connected(); assert(bp.step == PB_STEP_STARTING && tug.bar.manual);
    measured_motion(-.3); /* First observation, before STARTING releases BPB brakes. */
    assert(tug.bar.manual && !motion.fault && brake_writes == 0);
    starting(); assert(tug.bar.manual && brake_writes == 1);
    bp.cur_t += PB_START_DELAY; starting(); assert(bp.step == PB_STEP_PUSHING);
    push_manual.angle = -100;
    for (int i = 0; i < 1000; i++) {
        bp_run_push_manual(); measured_motion(-1);
        assert(!motion.fault);
    }
    assert(fabs(tug.bar.a) > BP_BAR_RAD(20));
    manual_bp_stop(); /* Real command owner clears active before bp_stop. */
    assert(!push_manual.active && tug.bar.manual && tug.bar.request == 0);
    assert(bp_stop() && !bp.stop_from_pause_hold);
    measured_motion(-.5); assert(tug.bar.manual && !motion.fault);
    bp.step = PB_STEP_STOPPING;
    pb_step_stopping(); assert(tug.bar.manual && !motion.fault);
    assert(target_speed <= 0);
    bp.cur_t += 16; bp.cur_pos.spd = 0;
    pb_step_stopping(); assert(bp.step == PB_STEP_STOPPED && end_messages == 1);

    reset(); push_manual.active = push_manual.pause = true;
    tug.bar.a = -.4; tug.bar.b = .3;
    bp_run_push_manual(); manual_bp_stop();
    assert(bp_stop() && bp.stop_from_pause_hold);
    bp.step = PB_STEP_STOPPING; bp.step_start_t = bp.cur_t;
    pb_step_stopping(); assert(target_speed == 0 && tug.bar.manual);
    bp.cur_t += 3; pb_step_stopping();
    assert(bp.step == PB_STEP_STOPPED && target_speed == 0);

    /* Stop between CONNECTED and the very first STARTING sample. */
    reset(); bp.step = PB_STEP_CONNECTED; push_manual.active = true;
    pb_step_connected(); assert(bp.step == PB_STEP_STARTING && tug.bar.manual);
    manual_bp_stop(); assert(bp_stop() && motion.stop_requested);
    coupled = true; measured_motion(-.2); assert(motion.fault && tug.bar.manual);
    starting(); assert(bp.step == PB_STEP_STARTING && brake_writes == 0);
    bp.cur_pos.spd = 0;
    starting(); assert(bp.step == PB_STEP_STOPPING && motion.fault_handoff);
    assert(target_speed == 0 && brake_writes == 0);

    /* Stop already confirmed, then fault during residual PUSHING. */
    reset(); push_manual.active = true; bp_run_push_manual();
    manual_bp_stop(); assert(bp_stop() && motion.stop_requested);
    coupled = true; measured_motion(-.2); assert(motion.fault && tug.bar.manual);
    bp.cur_pos.spd = 0; motion_fault_hold();
    assert(bp.step == PB_STEP_STOPPING && motion.fault_handoff && target_speed == 0);

    /* A newly accepted manual Start must not inherit the previous Stop. */
    reset(); push_manual.active = push_manual.pause = true; bp_run_push_manual();
    manual_bp_stop(); assert(bp_stop() && motion.stop_requested && bp.stop_from_pause_hold);
    manual_bp_start();
    assert(push_manual.active && tug.bar.manual && !motion.stop_requested && !bp.stop_from_pause_hold);
    coupled = true; measured_motion(0);
    assert(motion.fault); motion_fault_hold();
    assert(bp.step == PB_STEP_PUSHING && !motion.fault_handoff);
    manual_bp_stop(); assert(bp_stop() && motion.stop_requested);
    manual_bp_start(); /* An active fault must not revoke a confirmed Stop. */
    assert(motion.stop_requested);
    motion_fault_hold(); assert(bp.step == PB_STEP_STOPPING && motion.fault_handoff);
    motion.fault = NULL;
    manual_bp_start(); assert(motion.stop_requested); /* STOPPING owns the handoff. */

    bp.step = PB_STEP_WAITING4OK2DISCO; tug.bar.attached = false;
    tug.bar.hold.holding = true;
    assert(recon_handler(0, 0, NULL) == 1 && reconnects == 1 && !tug.bar.manual);
    assert(!tug.bar.hold.holding);
    tug.bar.manual = true; /* New attachment must clear stale ownership as well. */
    tug.bar.hold.holding = true;
    tug.bar.pitch = 0;
    assert(towbar_connection_pitch(&tug.bar.pitch));
    tug.pos.pos = towbar_origin(bp.cur_pos.pos, bp.cur_pos.hdg, &tug.bar);
    tug.pos.hdg = normalize_hdg(bp.cur_pos.hdg + BP_BAR_DEG(tug.bar.a + tug.bar.b));
    pb_step_grab(); assert(tug.bar.attached && !tug.bar.manual);
    assert(!tug.bar.hold.holding);

    reset(); tug.bar.manual = tug.bar.hold.holding = true; seg_t seg = {0};
    list_insert_tail(&bp.segs, &seg); bp.pause_hold = true;
    assert(dispatch_prefix(true) && !tug.bar.manual && target_speed == 0);
    assert(!tug.bar.hold.holding);
    bp_delete_all_segs();
    reset(); push_manual.active = true; bp_run_push_manual();
    coupled = true; measured_motion(-.5);
    assert(motion.fault && tug.bar.manual);
    manual_bp_stop(); assert(bp_stop() && motion.stop_requested);
    bp.cur_pos.spd = 0; motion_fault_hold();
    assert(bp.step == PB_STEP_STOPPING && motion.fault_handoff && target_speed == 0);
}

/* Open loop: use the actual aircraft samples but evolve the linkage with
 * the current controller, without feeding the recorded steering back in. */
static void replay(void)
{
    reset();
    push_manual.active = true;
    assert(towbar_manual_begin() && towbar_connection_pitch(&tug.bar.pitch));
    unsigned frame, last_frame = 0, count = 0, held = 0;
    unsigned old_locks = 0, new_locks = 0, outside_old = 0, outside_new = 0;
    double nose, heading, request, target, steer;
    while (scanf("%u%lf%lf%lf%lf%lf%lf%lf%lf%lf%lf%lf", &frame,
        &bp.cur_pos.pos.x, &bp.cur_pos.pos.y, &bp.cur_pos.hdg, &bp.cur_pos.spd,
        &bp.d_pos.hdg, &bp.d_t, &nose, &heading, &request, &target, &steer) == 12) {
        if (count++ == 0) {
            tug.bar.a = BP_BAR_RAD(nose);
            tug.bar.b = BP_BAR_RAD(rel_hdg(bp.cur_pos.hdg, heading) - nose);
        } else {
            assert(frame == last_frame + 1);
            const bool zero = tug.bar.hold.zero_target;
            towbar_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_FALSE);
            if (motion.fault)
                fprintf(stderr, "Replay fault at frame %u\n", frame);
            assert(!motion.fault);
            if (tug.bar.hold.holding) {
                assert(zero && tug.cur_steer == 0 && tug.pos.spd == 0);
                held++;
                old_locks += fabs(steer) >= 34.999;
                new_locks += fabs(tug.cur_steer) >= 34.999;
            } else {
                outside_old += fabs(steer) >= 34.999;
                outside_new += fabs(tug.cur_steer) >= 34.999;
            }
        }
        last_frame = frame;
        bp.last_pos = bp.cur_pos;
        turn_nosewheel(request);
        push_at_speed(target, bp.veh.max_accel, true, false);
    }
    assert(feof(stdin) && count > 1);
    printf("Manual trace: %u frames, %u held, full locks in held frames: %u -> %u\n",
        count, held, old_locks, new_locks);
    printf("Full locks outside hold: %u -> %u\n", outside_old, outside_new);
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--replay")) {
        replay();
        return 0;
    }
    manual_inputs(); stationary_hold(); lifecycle();
    puts("Manual input, pilot priority, first STARTING sample, residual stop, paused stop, reconnect and automatic dispatch tests passed");
    return 0;
}
