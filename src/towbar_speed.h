#ifndef BP_TOWBAR_SPEED_H
#define BP_TOWBAR_SPEED_H

#include <math.h>
#include <stdbool.h>

typedef struct {
    double x, y, hdg;
} bp_bar_speed_pose_t;

typedef struct {
    double aircraft_m, rear_m;
    double pending_aircraft_m, pending_rear_m, pending_dt;
    double geometry_mps;
    int direction;
    bool observed;
} bp_bar_speed_t;

static inline bp_bar_speed_pose_t
bp_bar_rear_pose(bp_bar_speed_pose_t acf, double a, double b,
    double nose, double span, double hitch_to_rear)
{
    double bar = acf.hdg + a, tractor = bar + b;
    return (bp_bar_speed_pose_t){
        acf.x + nose * sin(acf.hdg) + span * sin(bar) +
            hitch_to_rear * sin(tractor),
        acf.y + nose * cos(acf.hdg) + span * cos(bar) +
            hitch_to_rear * cos(tractor), tractor};
}

static inline double
bp_bar_longitudinal_travel(bp_bar_speed_pose_t old, bp_bar_speed_pose_t now)
{
    double delta = now.hdg - old.hdg;
    double mid = old.hdg + atan2(sin(delta), cos(delta)) / 2;
    return (now.x - old.x) * sin(mid) + (now.y - old.y) * cos(mid);
}

static inline void
bp_bar_speed_observe(bp_bar_speed_t *s, bp_bar_speed_pose_t acf_old,
    bp_bar_speed_pose_t acf_now, bp_bar_speed_pose_t rear_old,
    bp_bar_speed_pose_t rear_now)
{
    s->aircraft_m = bp_bar_longitudinal_travel(acf_old, acf_now);
    s->rear_m = bp_bar_longitudinal_travel(rear_old, rear_now);
    s->observed = isfinite(s->aircraft_m) && isfinite(s->rear_m);
}

/* Compare travel over the same pose interval, not X-Plane velocity with
 * the inverse solver's last substep speed. Clock jitter then cancels. */
static inline double
bp_bar_speed_limit(bp_bar_speed_t *s, double target, double rated,
    double angular, double acceleration, double dt)
{
    if (target == 0)
        return target;
    int direction = target < 0 ? -1 : 1;
    if (s->direction != direction) {
        s->direction = direction;
        s->geometry_mps = rated;
        s->pending_aircraft_m = s->pending_rear_m = s->pending_dt = 0;
    }
    if (s->observed) {
        s->pending_aircraft_m += s->aircraft_m * direction;
        s->pending_rear_m += s->rear_m * direction;
        if (s->aircraft_m != 0 || s->rear_m != 0)
            s->pending_dt += dt;
        /* Retain small opposite-signed pose jitter; discard a net rollback
         * rather than combining it with a later movement interval. */
        if (s->pending_aircraft_m < -0.001 || s->pending_rear_m < -0.001)
            s->pending_aircraft_m = s->pending_rear_m = s->pending_dt = 0;
    } else {
        s->pending_aircraft_m = s->pending_rear_m = s->pending_dt = 0;
    }
    s->observed = false;
    if (s->pending_aircraft_m >= 0.001 && s->pending_rear_m >= 0.001) {
        double bound = rated * fmin(1, s->pending_aircraft_m / s->pending_rear_m);
        /* Tighten immediately; restore authority at the existing physical
         * acceleration limit. Accumulate sub-millimetre travel so recovery
         * is independent of the frame cadence at a slow crawl. */
        s->geometry_mps = fmin(bound, s->geometry_mps + acceleration * s->pending_dt);
        s->pending_aircraft_m = s->pending_rear_m = s->pending_dt = 0;
    }
    return copysign(fmin(fabs(target), fmin(s->geometry_mps, angular)), target);
}

#endif
