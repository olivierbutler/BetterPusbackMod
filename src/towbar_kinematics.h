#ifndef BP_TOWBAR_KINEMATICS_H
#define BP_TOWBAR_KINEMATICS_H

#include <stdbool.h>
#include <math.h>

/* All angles in the solver are radians. The bar points from the aircraft
 * nose pin towards the tractor hitch (opposite the OBJ's +Z direction).
 * a = bar heading - aircraft heading, b = tractor heading - bar heading.
 * The rear axle is d metres ahead of the hitch. */
#define BP_BAR_PI 3.14159265358979323846
#define BP_BAR_RAD(x) ((x) * (BP_BAR_PI / 180.0))
#define BP_BAR_DEG(x) ((x) * (180.0 / BP_BAR_PI))

typedef struct {
    double hitch_z, hitch_h, pin_z, pin_y;
    double min_pitch, max_pitch, carry_pitch, max_yaw;
} bp_bar_geometry_t;

typedef struct {
    bool zero_target, holding, rearming, qualifying;
    double pin_x, pin_z, elapsed;
} bp_bar_hold_t;

typedef struct {
    bool attached, stopping, path_active, sample_valid;
    bool manual;
    bp_bar_hold_t hold;
    double a, b, request, pitch, steer, speed;
    double stop_started, stop_distance, approach_pitch, approach_distance;
    double release_b, release_pitch;
    double tractor_curvature;
} bp_bar_state_t;

/* Use a fixed world-space pin, not a rolling average: slow travel must
 * eventually leave the hold even if every individual sample looks idle. */
static inline bool
bp_bar_manual_hold(bp_bar_hold_t *hold, double x, double z, double v,
    double lateral, double aircraft_speed, double yaw_rate, double dt)
{
    if (!hold->zero_target || !isfinite(x) || !isfinite(z) ||
        !isfinite(v) || !isfinite(lateral) ||
        !isfinite(aircraft_speed) || !isfinite(yaw_rate) ||
        !isfinite(dt) || dt <= 0 || dt > 0.1) {
        *hold = (bp_bar_hold_t){0};
        return false;
    }
    double distance = hypot(x - hold->pin_x, z - hold->pin_z);
    if (fabs(v) >= 0.075 || fabs(lateral) > 0.05 ||
        fabs(aircraft_speed) >= 0.05 || fabs(yaw_rate) >= BP_BAR_RAD(0.30) ||
        (hold->holding && distance > 0.012)) {
        hold->rearming |= hold->holding;
        hold->holding = hold->qualifying = false;
        return false;
    }
    if (hold->holding)
        return true;
    if (hold->rearming) {
        if (!hold->qualifying || distance > 0.00075) {
            hold->pin_x = x;
            hold->pin_z = z;
            hold->elapsed = 0;
            hold->qualifying = true;
            return false;
        }
        hold->elapsed += dt;
        if (hold->elapsed < 0.25)
            return false;
        /* Bound net drift over the whole window, not just the final
         * velocity sample: a single dropout must not rearm on creep. */
        if (distance > 0.00025) {
            hold->qualifying = false;
            return false;
        }
        if (fabs(v) >= 0.001 || fabs(aircraft_speed) >= 0.001)
            return false;
    }
    if (fabs(v) >= 0.005 || fabs(aircraft_speed) >= 0.005)
        return false;
    *hold = (bp_bar_hold_t){.zero_target = true, .holding = true,
        .pin_x = x, .pin_z = z};
    return true;
}

static inline double
bp_bar_clamp(double x, double lo, double hi)
{
    return fmax(lo, fmin(x, hi));
}

static inline bool
bp_bar_geometry_valid(const bp_bar_geometry_t *g, double rear_z)
{
    return isfinite(g->hitch_z) && isfinite(g->hitch_h) &&
        isfinite(g->pin_z) && isfinite(g->pin_y) &&
        isfinite(g->min_pitch) && isfinite(g->max_pitch) &&
        isfinite(g->carry_pitch) && isfinite(g->max_yaw) &&
        isfinite(rear_z) && g->hitch_h > 0 && g->pin_z > 0 &&
        rear_z - g->hitch_z > 0.1 && g->min_pitch > -45 &&
        g->max_pitch < 45 && g->min_pitch <= g->carry_pitch &&
        g->carry_pitch <= g->max_pitch && g->max_yaw > 0 &&
        g->max_yaw <= 60;
}

/* The pin height is an aircraft-ground datum, not a gear leg length. */
static inline bool
bp_bar_pitch(const bp_bar_geometry_t *g, double origin_height,
    double pin_height, double *pitch)
{
    double length = hypot(g->pin_z, g->pin_y);
    double ratio = (pin_height - origin_height - g->hitch_h) / length;
    if (!isfinite(ratio) || fabs(ratio) >= 1)
        return false;
    double p = asin(ratio) - atan2(g->pin_y, g->pin_z);
    if (p < BP_BAR_RAD(g->min_pitch) || p > BP_BAR_RAD(g->max_pitch))
        return false;
    *pitch = p;
    return true;
}

static inline double
bp_bar_span(const bp_bar_geometry_t *g, double pitch)
{
    return g->pin_z * cos(pitch) - g->pin_y * sin(pitch);
}

/* Inverse no-slip kinematics. With a signed nose-pin velocity v and bar
 * yaw rate w, hitch velocity is v*e_bar + L*w*right_bar. Projection on
 * the tractor's forward/right axes gives rear axle speed and yaw rate.
 * Solve the inverse for w/v at the steering limits before integration. */
static inline double
bp_bar_rate_for_curvature(double beta, double span, double d, double k)
{
    return (sin(beta) - d * k * cos(beta)) /
        (span * (cos(beta) + d * k * sin(beta)));
}

static inline bool
bp_bar_manual_curvature_valid(double beta, double span, double d, double k)
{
    double numerator = sin(beta) - d * k * cos(beta);
    double denominator = span * (cos(beta) + d * k * sin(beta));
    return isfinite(numerator) && isfinite(denominator) && denominator != 0 &&
        isfinite(numerator / denominator);
}

/* Check the full planner steering envelope before selecting the model.
 * Leave articulation and tractor-steering margin for transitions. */
static inline bool
bp_bar_compatible(double span, double d, double wa, double wt,
    double nose, double steer, double yaw)
{
    if (!isfinite(wa) || wa <= 0 || !isfinite(nose) || nose <= 0 ||
        nose >= BP_BAR_PI / 2 || !isfinite(span) || span <= 0 || d <= 0 || wt <= 0)
        return false;
    double f = sin(nose) / wa, c = span * f, e = d * f;
    if (fabs(e) >= hypot(1, c))
        return false;
    double beta = atan(c) + asin(e / hypot(1, c));
    return fabs(beta) < yaw * 0.8 &&
        fabs(atan(wt * f / (cos(beta) + span * f * sin(beta)))) < steer * 0.8;
}

/* Signed spatial pole placement for manual motion in either direction. */
static inline bool
bp_bar_manual_rate(double a, double b, double request, double span,
    double d, double wa, double wt, double max_steer, double max_yaw,
    double v, double *rate)
{
    double f = sin(request) / wa, c = span * f, e = d * f;
    double hyp = hypot(1, c);
    if (!isfinite(c) || !isfinite(e) || !isfinite(hyp) || fabs(e) >= hyp)
        return false;
    double beta = atan(c) + asin(e / hyp);
    double steady_denom = cos(beta) + c * sin(beta);
    double steady_ratio = wt * f / steady_denom;
    if (!isfinite(beta) || fabs(beta) >= 0.8 * max_yaw ||
        !isfinite(steady_denom) || steady_denom <= 0 ||
        !isfinite(steady_ratio) || fabs(atan(steady_ratio)) >= 0.8 * max_steer)
        return false;
    double sigma = copysign(1, v);
    double A = sigma * cos(request) / wa;
    double Q = sigma * steady_denom / d;
    double C = 1 + span * cos(beta) / d;
    double T = -0.75 + A - Q;
    double denom = C * (A + Q);
    if (!isfinite(A) || !isfinite(Q) || !isfinite(C) || !isfinite(T) ||
        !isfinite(denom) || fabs(denom) < 1e-12)
        return false;
    double kb = (0.125 - Q * (T - A)) / denom;
    double ka = T + C * kb;
    *rate = fabs(v) * (sigma * f + ka * (a - request) + kb * (b - beta));
    return isfinite(kb) && isfinite(ka) && isfinite(*rate);
}

/* Prefer the soft articulation envelope without relaxing the hard interval. */
static inline bool
bp_bar_manual_project(double rate, double lo, double hi, double b,
    double max_yaw, double v, double C, double drift, double *w)
{
    double B = 0.8 * max_yaw, lambda = 0.65 * fabs(v);
    double wlo = (drift - lambda * (B - b)) / C;
    double whi = (drift + lambda * (B + b)) / C;
    if (!isfinite(wlo) || !isfinite(whi) || wlo > whi)
        return false;
    if (whi < lo)
        *w = lo;
    else if (wlo > hi)
        *w = hi;
    else
        *w = bp_bar_clamp(rate, fmax(lo, wlo), fmin(hi, whi));
    return true;
}

static inline bool
bp_bar_advance_mode(bp_bar_state_t *state, double span, double d, double wa,
    double wt, double max_nose, double max_steer, double max_yaw,
    double v, double lateral, double aircraft_delta, double dt, bool manual)
{
    bp_bar_state_t s = *state;
    if (!isfinite(s.a) || !isfinite(s.b) || !isfinite(s.request) ||
        (s.path_active && !isfinite(s.tractor_curvature)) ||
        !isfinite(span) || span <= 0 || !isfinite(d) || d <= 0 ||
        !isfinite(wa) || wa <= 0 || !isfinite(wt) || wt <= 0 ||
        !isfinite(max_nose) || max_nose <= 0 || max_nose >= BP_BAR_PI / 2 ||
        !isfinite(max_steer) || max_steer <= 0 || max_steer >= BP_BAR_PI / 2 ||
        !isfinite(max_yaw) || max_yaw <= 0 || max_yaw >= BP_BAR_PI / 2 ||
        !isfinite(v) || !isfinite(lateral) || hypot(v, lateral) > 30 ||
        !isfinite(aircraft_delta) ||
        !isfinite(dt) || dt <= 0 || dt > 0.25)
        return false;

    const double request = bp_bar_clamp(s.request, -max_nose, max_nose);
    const double yaw_rate = aircraft_delta / dt;
    if (manual && !isfinite(yaw_rate))
        return false;
    /* No division by speed at a stationary pilot hold. */
    if (fabs(v) < 0.005) {
        if (fabs(lateral) > 0.05)
            return false;
        s.a -= aircraft_delta;
        s.speed = s.steer = 0;
        if (fabs(s.a) > max_nose || fabs(s.b) > max_yaw)
            return false;
        *state = s;
        return true;
    }

    const int steps = (int)ceil(fmax(dt / 0.02, fabs(v) * dt / 0.04));
    const double h = dt / steps, sigma = copysign(1, v);
    const double k = tan(max_steer) / wt;
    if (manual && (!isfinite(k) || !isfinite(h) || h <= 0))
        return false;
    for (int i = 0; i < steps; i++) {
        double rate;
        if (fabs(s.b) >= max_yaw || fabs(s.a) > max_nose + 1e-8 ||
            cos(s.b) <= fabs(d * k * sin(s.b)))
            return false;
        if (manual) {
            double r = bp_bar_clamp(request, -0.9 * max_nose, 0.9 * max_nose);
            if (!bp_bar_manual_rate(s.a, s.b, r, span, d, wa, wt,
                max_steer, max_yaw, v, &rate))
                return false;
        } else if (v < 0) {
            /* Hitch-leading travel: the tractor articulation is stable
             * when the bar is commanded to track the nose steering. */
            rate = yaw_rate + fabs(v) * 0.65 * (request - s.a);
        } else if (s.path_active) {
            rate = v * bp_bar_rate_for_curvature(s.b, span, d,
                bp_bar_clamp(s.tractor_curvature, -k, k)) - lateral / span;
        } else {
            /* Hitch-trailing travel is non-minimum-phase. Stabilize both
             * joints, not just the requested nosewheel angle. Linearize
             * about the requested steady curvature and place the two
             * spatial poles at -0.25 and -0.50 per metre. */
            double c = span * sin(request) / wa;
            double e = d * sin(request) / wa;
            if (fabs(e) >= hypot(1, c))
                return false;
            double beta = atan(c) + asin(e / hypot(1, c));
            beta = bp_bar_clamp(beta, -max_yaw * 0.8, max_yaw * 0.8);
            double A = cos(request) / wa;
            double B = (cos(beta) + c * sin(beta)) / d;
            double C = 1 + span * cos(beta) / d;
            double T = -0.75 + A - B;
            double kb = (0.125 - B * (T - A)) / (C * (A + B));
            double ka = T + C * kb;
            rate = v * (sin(request) / wa + ka * (s.a - request) +
                kb * (s.b - beta));
        }

        if (manual && (!bp_bar_manual_curvature_valid(s.b, span, d, k) ||
            !bp_bar_manual_curvature_valid(s.b, span, d, -k)))
            return false;
        double f1 = bp_bar_rate_for_curvature(s.b, span, d, k);
        double f2 = bp_bar_rate_for_curvature(s.b, span, d, -k);
        if (manual && (!isfinite(v * f1 - lateral / span) ||
            !isfinite(v * f2 - lateral / span) ||
            !isfinite(yaw_rate + (-max_nose - s.a) / h) ||
            !isfinite(yaw_rate + (max_nose - s.a) / h)))
            return false;
        double lo = fmin(v * f1, v * f2) - lateral / span;
        double hi = fmax(v * f1, v * f2) - lateral / span;
        /* Bound the next nose angle and articulation, in the same rate
         * interval as the tractor steering constraint. */
        lo = fmax(lo, yaw_rate + (-max_nose - s.a) / h);
        hi = fmin(hi, yaw_rate + (max_nose - s.a) / h);
        double C = 1 + span * cos(s.b) / d;
        double drift = (v * sin(s.b) - lateral * cos(s.b)) / d;
        if (manual && (!isfinite(C) || C <= 0 || !isfinite(drift) ||
            !isfinite((drift - (max_yaw - s.b) / h) / C) ||
            !isfinite((drift - (-max_yaw - s.b) / h) / C)))
            return false;
        lo = fmax(lo, (drift - (max_yaw - s.b) / h) / C);
        hi = fmin(hi, (drift - (-max_yaw - s.b) / h) / C);
        if (!isfinite(lo) || !isfinite(hi) || lo > hi)
            return false;
        double w = bp_bar_clamp(rate, lo, hi);
        if (manual && !bp_bar_manual_project(rate, lo, hi, s.b,
            max_yaw, v, C, drift, &w))
            return false;
        double hitch_lateral = lateral + span * w;
        double omega = (v * sin(s.b) - hitch_lateral * cos(s.b)) / d;
        double u = v * cos(s.b) + hitch_lateral * sin(s.b);
        if (!isfinite(u) || sigma * u <= 0.001)
            return false;
        s.steer = atan(wt * omega / u);
        s.speed = u;
        s.a += (w - yaw_rate) * h;
        s.b += (omega - w) * h;
        if (manual && (!isfinite(s.a) || !isfinite(s.b) ||
            !isfinite(s.steer) || !isfinite(omega) ||
            fabs(s.a) > max_nose + 1e-8 || fabs(s.b) >= max_yaw ||
            fabs(s.steer) > max_steer + 1e-8))
            return false;
    }
    *state = s;
    return true;
}

static inline bool
bp_bar_advance_observed(bp_bar_state_t *state, double span, double d,
    double wa, double wt, double max_nose, double max_steer, double max_yaw,
    double v, double lateral, double aircraft_delta, double dt, bool hold)
{
    /* A hold must never mask a fault in the measured moving geometry.
     * Only commit the stationary solution after the raw step succeeds. */
    bp_bar_state_t measured = *state;
    if (!bp_bar_advance_mode(&measured, span, d, wa, wt, max_nose,
        max_steer, max_yaw, v, lateral, aircraft_delta, dt, state->manual))
        return false;
    if (hold && state->manual && fabs(v) >= 0.005)
        return bp_bar_advance_mode(state, span, d, wa, wt, max_nose,
            max_steer, max_yaw, 0, lateral, aircraft_delta, dt, true);
    *state = measured;
    return true;
}

static inline bool
bp_bar_advance(bp_bar_state_t *state, double span, double d, double wa,
    double wt, double max_nose, double max_steer, double max_yaw,
    double v, double lateral, double aircraft_delta, double dt)
{
    return bp_bar_advance_mode(state, span, d, wa, wt, max_nose, max_steer,
        max_yaw, v, lateral, aircraft_delta, dt, false);
}

#endif
