/* Final reverse arc: align both joints while there is still room to stop.
 * Distances are measured at the main gear in the reverse end-course frame.
 * All angles here are radians. No simulator state or route ownership here. */
#ifndef BP_TOWBAR_FINISH_H
#define BP_TOWBAR_FINISH_H

#include <math.h>
#include <stddef.h>
#include <stdbool.h>
#include "towbar_kinematics.h"

#define BF_MAX_HEADING 0.8
enum { BF_MODES = 16, BF_VARS = BF_MODES + 1, BF_STEPS = 80,
    BF_POINTS = 2 * BF_STEPS, BF_ROWS = 6 * (BF_STEPS + 1) + 5 };

typedef struct {
    double wheelbase, span, hitch, tractor, nose_max, steer_max, joint_max;
    double radius, sense, rated, factor, tail;
} bf_geometry_t;

typedef struct {
    double x, y, h, a, b, slope, speed;
} bf_sample_t;

typedef struct {
    bool tried, active, neutral, braking, finished, observed;
    double start, speed, projection, elapsed;
    double goal_x, goal_y, goal_hdg, factor;
    /* A nonzero tail identifies a joint profile. Keep the route geometry
     * by value: the route list owns the actual segments. */
    double tail, radius, start_x, start_y, start_hdg;
    double joint_x, joint_y, arc_hdg, line_hdg, line_x, line_y;
    bool turn_right;
    bf_sample_t path[BF_POINTS + 1];
} bp_bar_finish_t;

typedef struct {
    double steer, speed, brake;
} bf_command_t;

static inline double
bf_joint_rate(const bf_geometry_t *g, double a, double b, double rate)
{
    return -(sin(b) / cos(a) + g->span * cos(b) * rate) / g->hitch - rate;
}

/* Parameterize nose angle by distance, not time. A sine basis fixes both
 * endpoint angles. Integrate the same two joints as the reverse pin solver.
 * During fitting return residuals; on the finer final pass enforce hard
 * limits and retain the reference only if the entire profile is feasible. */
static inline bool
bf_integrate(const bf_geometry_t *g, bf_sample_t p, const double *c,
    double *res, bf_sample_t *path)
{
    const int n = path ? BF_POINTS : BF_STEPS;
    const double d = p.x, a0 = p.a, length = c[BF_MODES], ds = length / n;
    double prev = 0;
    if (!(length >= d && length < 2 * d))
        return false;
    p.x = 0;
    for (int i = 0; i <= 2 * n; i++) {
        const double t = (double)i / (2 * n);
        double a = a0 * (1 - t), slope = -a0;
        const double s = sin(BP_BAR_PI * t), u = cos(BP_BAR_PI * t);
        double sk = s, ck = u;
        for (int k = 0; k < BF_MODES; k++) {
            a += c[k] * sk;
            slope += c[k] * (k + 1) * BP_BAR_PI * ck;
            double next = sk * u + ck * s;
            ck = ck * u - sk * s;
            sk = next;
        }
        slope /= length;
        if (!(fabs(a) < g->nose_max && isfinite(slope)))
            return false;
        double yaw = -tan(a) / g->wheelbase, rate = yaw + slope;
        if (i % 2) {
            double mid = p.h + ds * yaw / 2;
            double b = p.b + ds * bf_joint_rate(g, a, p.b, rate) / 2;
            p.b += ds * bf_joint_rate(g, a, b, rate);
            p.x += ds * cos(mid);
            p.y += ds * sin(mid);
            p.h += ds * yaw;
            continue;
        }
        double omega = bf_joint_rate(g, a, p.b, rate) + rate;
        double rear = -cos(p.b) / cos(a) + g->span * rate * sin(p.b);
        double steer = atan(g->tractor * omega / rear);
        /* In the goal frame the tangent runs from the joint to the stop.
         * Past the joint, measure lateral error from the straight line. */
        double along = d - p.x;
        if (g->tail > 0)
            along = fmax(0, along - g->tail);
        double radial = hypot(along, p.y + g->sense * g->radius) - g->radius;
        if (!isfinite(steer) || !isfinite(radial) || !(rear < 0))
            return false;
        if (path) {
            if (!(fabs(a + slope * cos(a) / .65) < g->nose_max &&
                fabs(p.b) < .8 * g->joint_max && fabs(radial) < .95 &&
                fabs(steer) < g->steer_max - BP_BAR_RAD(2) &&
                (i == 0 || p.x > path[i / 2 - 1].x)))
                return false;
            p.a = a;
            p.slope = slope;
            p.speed = g->rated * (g->factor == 1 ? .86 : .94) / fmax(1, -rear);
            path[i / 2] = p;
        } else {
            *res++ = steer;
            *res++ = i ? 1.5 * (steer - prev) : 4 * (steer - .06 * g->sense);
            *res++ = .45 * radial;
            *res++ = 15 * fmax(0, fabs(steer) - .51);
            *res++ = 8 * fmax(0, fabs(radial) - .86);
            /* The tractor must be straight before neutral steering takes over. */
            *res++ = i >= 2 * (n - 3) ? 60 * p.b : 0;
            prev = steer;
        }
        if (i == 2 * n && !path) {
            *res++ = 70 * p.y;
            *res++ = 900 * p.h;
            *res++ = 80 * p.b;
            *res++ = 70 * (p.x - d);
            *res++ = 10 * slope * length;
        }
    }
    return !path || (fabs(p.y) < .04 && fabs(p.x - d) < .02 &&
        fabs(p.h) < .002 && fabs(p.b) < .015);
}

static inline double
bf_dot(const double *v, const double *w)
{
    double sum = 0;
    for (int i = 0; i < BF_ROWS; i++)
        sum += v[i] * w[i];
    return sum;
}

/* Bounded damped least squares, once on entry, never per flight loop.
 * J'J + damping is positive definite, so elimination needs no pivoting. */
static inline bool
bf_plan(bp_bar_finish_t *s, const bf_geometry_t *g, bf_sample_t p)
{
    double c[BF_VARS] = {0}, r[BF_ROWS], jac[BF_VARS][BF_ROWS];
    if (!(g->wheelbase > 0 && g->span > 0 && g->hitch > 0 && g->tractor > 0 &&
        g->rated > 0 && isfinite(g->rated) && g->radius > p.x &&
        g->tail >= 0 && p.x > g->tail &&
        fabs(g->sense) == 1 && fabs(p.h) < BF_MAX_HEADING && p.h * g->sense > 0))
        return false;
    c[BF_MODES] = g->tail + g->radius * asin((p.x - g->tail) / g->radius);
    if (!bf_integrate(g, p, c, r, NULL))
        return false;
    for (int iter = 0; iter < 10; iter++) {
        double m[BF_VARS][BF_VARS + 1], step[BF_VARS];
        for (int j = 0; j < BF_VARS; j++) {
            double old = c[j];
            c[j] += 1e-5;
            if (!bf_integrate(g, p, c, jac[j], NULL))
                return false;
            c[j] = old;
            for (int k = 0; k < BF_ROWS; k++)
                jac[j][k] = (jac[j][k] - r[k]) * 1e5;
            for (int k = 0; k <= j; k++)
                m[j][k] = m[k][j] = bf_dot(jac[j], jac[k]);
            m[j][j] += .1;
            m[j][BF_VARS] = bf_dot(jac[j], r);
        }
        for (int i = 0; i < BF_VARS; i++) {
            if (!(m[i][i] > 0))
                return false;
            for (int j = i + 1; j < BF_VARS; j++) {
                double scale = m[j][i] / m[i][i];
                for (int k = i + 1; k <= BF_VARS; k++)
                    m[j][k] -= scale * m[i][k];
            }
        }
        for (int i = BF_VARS - 1; i >= 0; i--) {
            double x = m[i][BF_VARS];
            for (int j = i + 1; j < BF_VARS; j++)
                x -= m[i][j] * step[j];
            step[i] = x / m[i][i];
        }
        bool improved = false;
        for (double t = 1; t >= .125; t *= .5) {
            double trial[BF_VARS], q[BF_ROWS];
            for (int j = 0; j < BF_VARS; j++)
                trial[j] = c[j] - t * step[j];
            if (bf_integrate(g, p, trial, q, NULL) && bf_dot(q, q) < bf_dot(r, r)) {
                for (int j = 0; j < BF_VARS; j++)
                    c[j] = trial[j];
                for (int j = 0; j < BF_ROWS; j++)
                    r[j] = q[j];
                improved = true;
                break;
            }
        }
        if (!improved)
            break;
    }
    if (!bf_integrate(g, p, c, NULL, s->path))
        return false;
    /* Bound approach speed by rear-axle travel and upcoming deceleration. */
    for (int i = BF_POINTS - 1; i >= 0; i--) {
        bf_sample_t *q = &s->path[i];
        q->speed = fmin(q->speed, sqrt(q[1].speed * q[1].speed +
            .24 * (q[1].x - q->x)));
    }
    s->start = p.x;
    s->active = true;
    return true;
}

static inline bf_sample_t
bf_at(const bp_bar_finish_t *s, double x)
{
    int lo = 0, hi = BF_POINTS;
    while (lo + 1 < hi) {
        int mid = (lo + hi) / 2;
        if (x > s->path[mid].x)
            lo = mid;
        else
            hi = mid;
    }
    bf_sample_t p = s->path[lo], q = s->path[hi];
    double t = bp_bar_clamp((x - p.x) / (q.x - p.x), 0, 1);
    p.y += t * (q.y - p.y);
    p.h += t * (q.h - p.h);
    p.a += t * (q.a - p.a);
    p.b += t * (q.b - p.b);
    p.slope += t * (q.slope - p.slope);
    p.speed += t * (q.speed - p.speed);
    return p;
}

/* Positive v and force are in the direction of reverse travel. Return
 * normalized speed and an opposing acceleration, not a brake dataref. */
static inline bool
bf_follow(bp_bar_finish_t *s, bf_sample_t p, double f, double dt,
    double v, double force, bf_command_t *out)
{
    double g = cos(p.a), x = s->start - p.x;
    bf_sample_t ref = bf_at(s, x);
    if (!(dt > 0 && dt <= .1 && isfinite(force) && isfinite(v) &&
        v > -.01 && g > .1 && fabs(p.y - ref.y) < 1 &&
        fabs(p.h - ref.h) < BP_BAR_RAD(5) && x >= -.25 && p.x >= -.25))
        return false;
    out->steer = ref.a + ref.slope * cos(ref.a) / .65 +
        3.5 * (p.h - ref.h) + .38 * (p.y - ref.y) -
        .3 * (p.a - ref.a) + .04 * (p.b - ref.b);
    s->neutral |= p.x <= .9;
    v = fmax(0, v);
    double resistance = s->observed ?
        fmax(0, force * s->projection - (v - s->speed) / dt) : 0;
    s->observed = true;
    s->speed = v;
    s->projection = g;
    double limit = .25 * f * f, decel = .17 * f * f;
    double high = force, accel = fmax(0, force * g);
    double reaction = fmax(dt, .055), target = .1;
    if (f > 1) {
        decel = fmin(decel, .8 * g * limit);
        high = fmin(5, force + .5);
        accel = fmax(limit, high);
        reaction = .1;
        target = .15;
    }
    /* Account for the full force slew (5 m/s^3) before steady braking. */
    reaction += fmax(0, high + decel / g) / 5;
    double peak = v + accel * reaction;
    double reserve = v * reaction + .5 * accel * reaction * reaction +
        peak * peak / (2 * decel);
    s->braking |= p.x <= reserve + target;
    out->speed = fmin(ref.speed, bf_at(s, x + 1).speed);
    out->brake = NAN;
    if (s->braking) {
        double need = p.x > target ? v * v / (2 * (p.x - target)) : limit;
        need *= 1 + .25 * (f - 1) * bp_bar_clamp(p.x - .30, 0, 1);
        /* Leave enough speed to ramp force back to zero. Reserve one
         * maximum-length frame plus the triangular impulse B^2/(2*5). */
        double release = sqrt(.25 + 10 * v) - .5;
        out->brake = v < .01 ? 0 :
            fmin(release, fmin(limit, fmax(0, need - resistance) / g));
        out->speed = 0;
        s->elapsed += dt;
    }
    return isfinite(out->steer) && s->elapsed < 15;
}

#endif
