/* Real BPB route guidance, towbar solver and an ideal bicycle aircraft.
 * This checks guidance/geometry, not the X-Plane force/ground model. */
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef strlcpy
#undef strlcpy
#endif
#include <acfutils/helpers.h>
#include <acfutils/math.h>
#include "driving.h"
#include "towbar_kinematics.h"
#include "towbar_route.h"
#include "towbar_speed.h"
#include "pushback_motion_force.h"
#define MIN_STEERING_ARM_LEN 4
#define MAX_OFF_PATH_ANGLE 20
#define OFF_PATH_CORR_ANGLE 35
#define STEER_GATE(x, g) MIN(MAX((x), -(g)), (g))
#define BP_WARN_LOG ""
int bp_xp_ver = 12450;
void log_impl(const char *file, int line, const char *fmt, ...)
{ (void)file; (void)line; (void)fmt; }
void XPLMDebugString(const char *message) { (void)message; }
#include "speed_geometry.inc"
#include "speed_driving.inc"

static void add(list_t *route, vect2_t *pos, double *hdg, bool back,
    double length, double radius, bool right)
{
    seg_t *s = calloc(1, sizeof(*s)); assert(s);
    s->start_pos = *pos; s->start_hdg = *hdg; s->backward = back;
    if (radius == 0) {
        s->type = SEG_TYPE_STRAIGHT;
        s->len = length;
        *pos = vect2_add(*pos, vect2_scmul(hdg2dir(*hdg), back ? -length : length));
    } else {
        s->type = SEG_TYPE_TURN;
        s->turn.r = radius; s->turn.right = right;
        vect2_t c = vect2_add(*pos,
            vect2_scmul(vect2_norm(hdg2dir(*hdg), right), radius));
        *hdg = normalize_hdg(*hdg + length * (right != back ? 1 : -1));
        *pos = vect2_sub(c, vect2_scmul(vect2_norm(hdg2dir(*hdg), right), radius));
    }
    s->end_pos = *pos; s->end_hdg = *hdg;
    list_insert_tail(route, s);
}

static void run(double factor, double fps, bool back, bool right,
    double radius, bool reverse)
{
    const vehicle_t veh = {.wheelbase = 15, .max_steer = 65,
        .max_fwd_spd = 2, .max_rev_spd = 1.11, .max_fwd_ang_vel = 7,
        .max_rev_ang_vel = 7, .max_centr_accel = 0.3,
        .max_accel = 0.5, .max_decel = 0.5, .use_rear_pos = B_TRUE,
        .fixed_z_off = -4};
    list_t route;
    list_create(&route, sizeof(seg_t), offsetof(seg_t, node));
    vect2_t end = {0, 0}, main = {0, 0}; double hdg = 0;
    add(&route, &end, &hdg, back, 25, 0, right);
    add(&route, &end, &hdg, back, 90, radius, right);
    add(&route, &end, &hdg, back, 45, 0, right);
    if (reverse) {
        add(&route, &end, &hdg, !back, 25, 0, right);
        add(&route, &end, &hdg, !back, 45, radius, !right);
        add(&route, &end, &hdg, !back, 45, 0, right);
    }
    bp_bar_state_t bar = {.attached = true};
    bp_bar_speed_t cap = {0};
    vehicle_pos_t p = {.pos = {0, 4}};
    double dt = 1 / fps, mis = 0, target = 0, max_error = 0;
    int step;
    for (step = 0; step < 500 * fps && list_head(&route); step++) {
        const seg_t *seg = list_head(&route);
        vect2_t dir = hdg2dir(seg->start_hdg);
        double cross;
        if (seg->type == SEG_TYPE_STRAIGHT) {
            cross = vect2_dotprod(vect2_sub(main, seg->start_pos), vect2_norm(dir, B_TRUE));
        } else {
            vect2_t center = vect2_add(seg->start_pos, vect2_scmul(vect2_norm(dir,
                seg->turn.right), seg->turn.r));
            cross = vect2_dist(main, center) - seg->turn.r;
        }
        max_error = fmax(max_error, fabs(cross));
        if (p.spd * (seg->backward ? -1 : 1) < -0.02) {
            target = 0;
        } else {
            double steer = 0, speed = 0;
            bool_t decel = B_FALSE;
            vehicle_pos_t ref = p; ref.spd /= factor;
            if (drive_segs(&ref, &veh, &route, &mis, dt * factor,
                &steer, &speed, &decel)) {
                bar.request = BP_BAR_RAD(steer);
                bar.path_active = !seg->backward;
                if (bar.path_active)
                    bar.tractor_curvature = bp_bar_forward_curvature(&route, main,
                        p.hdg, veh.wheelbase, 4.48, 1.6, &bar);
                target = factor * speed;
                if (factor > 1 && target != 0) {
                    double rated = target < 0 ? veh.max_rev_spd : veh.max_fwd_spd;
                    double angular = factor * fabs(ang_vel_speed_limit(&veh,
                        BP_BAR_DEG(bar.a), copysign(rated, target)));
                    target = bp_bar_speed_limit(&cap, target, rated * factor,
                        angular, veh.max_accel * factor * factor, dt);
                }
            } else {
                target = 0;
                mis = 0;
                cap = (bp_bar_speed_t){0};
            }
        }
        bp_bar_speed_pose_t old = {p.pos.x, p.pos.y, BP_BAR_RAD(p.hdg)};
        bp_bar_speed_pose_t rear_old = bp_bar_rear_pose(old, bar.a, bar.b,
            veh.wheelbase + veh.fixed_z_off, 4.48, 1.6);
        p.spd += bp_bar_clamp(target - p.spd, -0.5 * factor * factor * dt,
            0.5 * factor * factor * dt);
        double delta = p.spd * tan(bar.a) / veh.wheelbase * dt;
        double v = p.spd / cos(bar.a);
        if (!bp_bar_advance(&bar, 4.48, 1.6, veh.wheelbase, 3.4,
            BP_BAR_RAD(veh.max_steer), BP_BAR_RAD(35), BP_BAR_RAD(60),
            v, 0, delta, dt)) {
            fprintf(stderr, "articulation fault f=%.1f fps=%.0f back=%d right=%d R=%.0f rev=%d t=%.2f v=%.3f a=%.3f b=%.3f request=%.3f pos=(%.3f,%.3f) hdg=%.3f\n",
                factor, fps, back, right, radius, reverse, step * dt, v,
                BP_BAR_DEG(bar.a), BP_BAR_DEG(bar.b), BP_BAR_DEG(bar.request), main.x, main.y, p.hdg);
            abort();
        }
        main = vect2_add(main, vect2_scmul(hdg2dir(p.hdg + BP_BAR_DEG(delta) / 2),
            p.spd * dt));
        p.hdg = normalize_hdg(p.hdg + BP_BAR_DEG(delta));
        p.pos = vect2_add(main, vect2_scmul(hdg2dir(p.hdg), -veh.fixed_z_off));
        bp_bar_speed_pose_t now = {p.pos.x, p.pos.y, BP_BAR_RAD(p.hdg)};
        bp_bar_speed_observe(&cap, old, now, rear_old,
            bp_bar_rear_pose(now, bar.a, bar.b,
                veh.wheelbase + veh.fixed_z_off, 4.48, 1.6));
    }
    double err = vect2_dist(main, end), dh = fabs(rel_hdg(p.hdg, hdg));
    printf("towbar route factor %.1f fps %.0f back %d right %d R %.0f rev %d: %.2fm %.2fdeg cross %.2fm\n",
        factor, fps, back, right, radius, reverse, err, dh, max_error);
    assert(!list_head(&route));
    assert(err < 0.25 && dh < 1 && max_error < 1);
    list_destroy(&route);
}

/* Trace-shaped first-arc test: use the real route/force/kinematic helpers
 * with a small effective yaw lag and force-induced ground slip. The plant
 * intentionally does not claim to reproduce X-Plane tire physics. */
static bool trace_arc(double factor, double radius, double offset, bool right,
    double slip, bool jitter, bool limit)
{
    const vehicle_t veh = {.wheelbase = 15.7368704081, .max_steer = 75,
        .max_fwd_spd = 2, .max_rev_spd = 1.11, .max_fwd_ang_vel = 6,
        .max_rev_ang_vel = 4, .max_centr_accel = .1, .max_accel = .25,
        .max_decel = .17, .use_rear_pos = B_TRUE, .fixed_z_off = -1.43260634};
    const double nose = 14.3042640686, span = 4.479, d = 1.6, mass = 52468;
    list_t route;
    list_create(&route, sizeof(seg_t), offsetof(seg_t, node));
    vect2_t end = {0, 0}; double hdg = 0;
    add(&route, &end, &hdg, true, 89, radius, right);
    const seg_t *first = list_head(&route);
    vect2_t arc_end = end, center = vect2_scmul(vect2_norm(hdg2dir(0), right), radius);
    double arc_hdg = hdg, max_cross = 0;
    add(&route, &end, &hdg, true, 50, 0, right);
    vect2_t main = {0, -offset};
    vehicle_pos_t p = {.pos = {0, -offset - veh.fixed_z_off}};
    bp_bar_state_t bar = {.attached = true};
    bp_bar_speed_t cap = {0};
    double mis = 0, moment_rate = 0, integral = 0, force = 0, elapsed = 0;
    bool complete = false;
    while (elapsed < 100) {
        max_cross = fmax(max_cross, fabs(vect2_dist(main, center) - radius));
        double dt = 1.0 / 120;
        if (jitter && (int)(elapsed * 120) % 17 == 0)
            dt *= 3;
        elapsed += dt;
        vehicle_pos_t ref = p; ref.spd /= factor;
        double steer, speed;
        bool_t decel = B_FALSE;
        if (!drive_segs(&ref, &veh, &route, &mis, dt * factor,
            &steer, &speed, &decel)) {
            complete = list_head(&route) != first && max_cross < 1.5 &&
                vect2_dist(main, arc_end) < 1.5 &&
                fabs(rel_hdg(p.hdg, arc_hdg)) < 5;
            break;
        }
        bar.request = BP_BAR_RAD(steer);
        double target = speed * factor;
        if (limit) {
            double angular = factor * fabs(ang_vel_speed_limit(&veh,
                BP_BAR_DEG(bar.a), -veh.max_rev_spd));
            double limited = bp_bar_speed_limit(&cap, target,
                veh.max_rev_spd * factor, angular, veh.max_accel * factor * factor, dt);
            if (fabs(limited) < fabs(target) && -p.spd > fabs(limited) && integral < 0)
                integral = 0;
            target = limited;
        }
        bp_motion_force_t cmd;
        assert(bp_motion_pi(factor, dt, mass, 5000, veh.max_accel, target,
            p.spd, integral, force, NAN, &cmd));
        integral = cmd.integral; force = cmd.force;
        p.spd = fmin(0, p.spd + (force / mass * cos(bar.a) + .11) * dt);
        double ideal = p.spd * tan(bar.a) / veh.wheelbase;
        moment_rate += (ideal - moment_rate + slip * force / mass * sin(bar.a)) *
            fmin(1, dt / .15);
        double delta = moment_rate * dt;
        bp_bar_speed_pose_t old = {p.pos.x, p.pos.y, BP_BAR_RAD(p.hdg)};
        bp_bar_speed_pose_t rear_old = bp_bar_rear_pose(old, bar.a, bar.b, nose, span, d);
        main = vect2_add(main, vect2_scmul(hdg2dir(p.hdg + BP_BAR_DEG(delta) / 2),
            p.spd * dt));
        p.hdg = normalize_hdg(p.hdg + BP_BAR_DEG(delta));
        p.pos = vect2_add(main, vect2_scmul(hdg2dir(p.hdg), -veh.fixed_z_off));
        bp_bar_speed_pose_t now = {p.pos.x, p.pos.y, BP_BAR_RAD(p.hdg)};
        double dx = now.x - old.x + nose * (sin(now.hdg) - sin(old.hdg));
        double dy = now.y - old.y + nose * (cos(now.hdg) - cos(old.hdg));
        double bh = old.hdg + bar.a;
        double v = (dx * sin(bh) + dy * cos(bh)) / dt;
        double lateral = (dx * cos(bh) - dy * sin(bh)) / dt;
        if (!bp_bar_advance(&bar, span, d, veh.wheelbase, 3.4,
            BP_BAR_RAD(veh.max_steer), BP_BAR_RAD(35), BP_BAR_RAD(60),
            v, lateral, delta, dt))
            break;
        bp_bar_speed_observe(&cap, old, now, rear_old,
            bp_bar_rear_pose(now, bar.a, bar.b, nose, span, d));
    }
    while (list_head(&route)) {
        seg_t *s = list_head(&route); list_remove(&route, s); free(s);
    }
    list_destroy(&route);
    return complete;
}

int main(void)
{
    for (int f = 2; f <= 4; f++)
        for (int cadence = 20; cadence <= 60; cadence += 40)
            for (int back = 1; back >= 0; back--)
                for (int right = 0; right < 2; right++)
                    for (int r = 25; r <= 50; r += 25)
                        for (int rev = 0; rev < 2; rev++)
                            run(f / 2.0, cadence, back, right, r, rev);
    puts("96 articulated route guidance cases passed (ideal aircraft plant)");
    unsigned cases = 0, baseline_failures = 0, reported_geometry_failures = 0;
    for (int f = 3; f <= 4; f++)
        for (int route = 0; route < 2; route++)
            for (int offset = 0; offset < 2; offset++)
                for (int right = 0; right < 2; right++)
                    for (int slip = 1; slip <= 2; slip++)
                        for (int jitter = 0; jitter < 2; jitter++) {
                            double radius = route ? 29.10982 : 21.81;
                            double start = offset ? (route ? .38525 : 1.28422) : 0;
                            double ground_slip = slip == 1 ? .025 : .06;
                            bool baseline = trace_arc(f / 2.0, radius, start,
                                right, ground_slip, jitter, false);
                            baseline_failures += !baseline;
                            if (f == 4 && route == 0 && offset)
                                reported_geometry_failures += !baseline;
                            bool passed = trace_arc(f / 2.0, radius, start,
                                right, ground_slip, jitter, true);
                            if (!passed)
                                fprintf(stderr, "trace arc failed f=%g R=%g start=%g right=%d slip=%g jitter=%d\n",
                                    f / 2.0, radius, start, right, ground_slip, jitter);
                            assert(passed);
                            cases++;
                        }
    assert(reported_geometry_failures > 0);
    printf("%u trace-shaped dynamic arc cases passed (%u unbounded baseline failures)\n",
        cases, baseline_failures);
}
