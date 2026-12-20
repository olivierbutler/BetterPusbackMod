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
            } else {
                target = 0;
                mis = 0;
            }
        }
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
    }
    double err = vect2_dist(main, end), dh = fabs(rel_hdg(p.hdg, hdg));
    printf("towbar route factor %.1f fps %.0f back %d right %d R %.0f rev %d: %.2fm %.2fdeg cross %.2fm\n",
        factor, fps, back, right, radius, reverse, err, dh, max_error);
    assert(!list_head(&route));
    assert(err < 0.25 && dh < 1 && max_error < 1);
    list_destroy(&route);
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
}
