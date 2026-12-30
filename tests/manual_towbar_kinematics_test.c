#include "towbar_kinematics.h"
#include <assert.h>
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const double d = 1.6, wt = 3.4;
static const double steer = BP_BAR_RAD(35), yaw = BP_BAR_RAD(60);
static double peak_b, peak_speed;

static bool step(bp_bar_state_t *s, double span, double wa, double limit,
    double r, double v, double lateral, double delta, double dt, bool manual)
{
    s->request = r;
    bp_bar_state_t old;
    memcpy(&old, s, sizeof old);
    if (!bp_bar_advance_mode(s, span, d, wa, wt, limit, steer, yaw,
        v, lateral, delta, dt, manual)) {
        assert(!memcmp(s, &old, sizeof old));
        return false;
    }
    if (manual) {
        assert(fabs(s->a) <= limit + 1e-8 && fabs(s->b) < yaw);
        assert(fabs(s->steer) <= steer + 1e-8);
        if (fabs(v) < 0.005) {
            assert(s->speed == 0 && s->steer == 0 && s->b == old.b);
        } else {
            assert(copysign(1, v) * s->speed > 0.001);
            /* Rear axle displacement, projected on the midpoint right axis. */
            double dx = (v * sin(old.a) + lateral * cos(old.a)) * dt +
                span * (sin(delta + s->a) - sin(old.a)) +
                d * (sin(delta + s->a + s->b) - sin(old.a + old.b));
            double dz = (v * cos(old.a) - lateral * sin(old.a)) * dt +
                span * (cos(delta + s->a) - cos(old.a)) +
                d * (cos(delta + s->a + s->b) - cos(old.a + old.b));
            double mid = (old.a + old.b + delta + s->a + s->b) / 2;
            /* First-order substep integration of measured pin displacement. */
            assert(fabs(dx * cos(mid) - dz * sin(mid)) < 0.02);
        }
        peak_b = fmax(peak_b, fabs(s->b));
        peak_speed = fmax(peak_speed, fabs(s->speed));
    }
    return true;
}

static void segment(bp_bar_state_t *s, double span, double wa, double lim,
    double r, double v, double fps, double seconds, double gain,
    double lateral_amplitude, bool jitter)
{
    double t = 0;
    for (unsigned i = 0; t < seconds; i++) {
        double dt = (jitter ? (i % 3 == 0 ? 0.6 : i % 3 == 1 ? 1.4 : 1) : 1) / fps;
        double lateral = v == 0 ? 0 : lateral_amplitude * sin(t * 3);
        double delta = gain * v * sin(s->a) / wa * dt;
        if (!step(s, span, wa, lim, r, v, lateral, delta, dt, true)) {
            fprintf(stderr, "manual fault: wa=%g L=%g lim=%g r=%g v=%g gain=%g t=%g a=%g b=%g dt=%g\n",
                wa, span, BP_BAR_DEG(lim), BP_BAR_DEG(r), v, gain, t,
                BP_BAR_DEG(s->a), BP_BAR_DEG(s->b), dt);
            assert(0);
        }
        t += dt;
    }
}

static void trace_case(const char *file)
{
    FILE *f = fopen(file, "r");
    assert(f);
    bp_bar_state_t old = {.a = BP_BAR_RAD(-50.8999633789),
        .b = BP_BAR_RAD(-9.6142147028)}, candidate = old, measured = old;
    double req, v, lat, dt, delta;
    unsigned frame, count = 0, old_fault = 0;
    const double wa = 15.7368704081, lim = BP_BAR_RAD(65);
    while (fscanf(f, "%u,%lf,%lf,%lf,%lf,%lf\n", &frame, &req, &v,
        &lat, &dt, &delta) == 6) {
        if (!old_fault && !step(&old, 4.48, wa, lim, req, v, lat,
            v * sin(old.a) / wa * dt, dt, false))
            old_fault = frame;
        assert(step(&candidate, 4.48, wa, lim, req, v, lat,
            v * sin(candidate.a) / wa * dt, dt, true));
        /* Fixed observed heading increments are a disturbance replay,
         * not a prediction of the new simulated aircraft trajectory. */
        assert(step(&measured, 4.48, wa, lim, req, v, lat, delta, dt, true));
        count++;
    }
    assert(feof(f) && count == 144 && old_fault == 5544);
    fclose(f);
    printf("Trace-derived splice: old fault frame %u, new passes %u samples (ideal and measured yaw), peak angle %.2f deg, speed %.3f m/s\n",
        old_fault, count, BP_BAR_DEG(peak_b), peak_speed);
    peak_b = peak_speed = 0;
}

static void faults(void)
{
    bp_bar_state_t s = {.manual = true, .a = 0.2, .b = 0.3};
    const double lim = BP_BAR_RAD(65);
    bp_bar_state_t old = s;
    assert(!step(&s, 4.48, 15, lim, 0, NAN, 0, 0, 0.02, true));
    assert(!step(&s, 4.48, 15, lim, 0, 0, 1, 0, 0.02, true));
    assert(!step(&s, 4.48, 15, lim, NAN, 1, 0, 0, 0.02, true));
    assert(!step(&s, 4.48, 15, lim, 0, 1, 0, DBL_MAX, 0.02, true));
    assert(!step(&s, 4.48, 15, lim, 0, 1, 0, 0, 0.26, true));
    assert(!step(&s, 4.48, 1, lim, lim, 1, 0, 0, 0.02, true));
    assert(!step(&s, DBL_MAX, 15, lim, 0, 1, 0, 0, 0.02, true));
    assert(!bp_bar_manual_curvature_valid(0.4, DBL_MAX, 4, tan(steer) / wt));
    s = old;
    s.a = lim - 0.001;
    s.b = -0.5;
    assert(!step(&s, 4.48, 15, lim, lim, -1, 0, -0.5, 0.02, true));
    s = old;
    s.b = yaw;
    assert(!step(&s, 4.48, 15, lim, 0, 1, 0, 0, 0.02, true));
    s = old;
    assert(step(&s, 4.48, 15, lim, 0, 0.004, 0, 0, 0.02, true));
    assert(s.a == old.a && s.b == old.b);
    assert(step(&s, 4.48, 15, lim, 0, -0.005, 0, 0, 0.02, true));
    double w;
    assert(bp_bar_manual_project(0, -0.2, -0.1, 0, yaw, 1, 2, 1, &w));
    assert(w == -0.1);
    assert(bp_bar_manual_project(0, 0.1, 0.2, 0, yaw, 1, 2, -1, &w));
    assert(w == 0.1);
    assert(bp_bar_manual_project(1, -1, 1, 0, yaw, 1, 2, 0, &w));
    assert(fabs(w - 0.65 * 0.8 * yaw / 2) < 1e-12);
    /* A real incompatible interval must remain a fault, not a bypass. */
    s = (bp_bar_state_t){0};
    bool failed = false;
    for (int i = 0; i < 2500; i++) {
        if (!step(&s, 4.48, 10, lim, -lim, 1, 0,
            0.75 * sin(s.a) / 10 * 0.02, 0.02, true)) {
            failed = true;
            break;
        }
    }
    assert(failed);
    puts("Invalid samples, low speed, soft endpoint fallbacks and hard infeasibility passed");
}

static uint32_t random_state = 384;
static unsigned random_index(unsigned n)
{
    random_state = random_state * UINT32_C(1664525) + UINT32_C(1013904223);
    return (random_state >> 8) % n;
}

static void random_and_boundary_cases(void)
{
    const double bases[] = {10, 15.7368704081, 25};
    const double speeds[] = {-0.7, -1.11, 1, 2};
    const double demands[] = {-65, -45, 0, 45, 65};
    double lim = BP_BAR_RAD(65);
    peak_b = peak_speed = 0;
    for (unsigned w = 0; w < 3; w++)
        for (unsigned i = 0; i < 50; i++) {
            bp_bar_state_t s = {0};
            double previous = 0;
            for (unsigned k = 0; k < 8; k++) {
                double v = speeds[random_index(4)], r = BP_BAR_RAD(demands[random_index(5)]);
                if (previous * v < 0)
                    segment(&s, 4.48, bases[w], lim, r, 0, 50, 0.5, 1, 0, false);
                segment(&s, 4.48, bases[w], lim, r, v, 50,
                    (40 + random_index(660)) * .02, 1, .015, false);
                previous = v;
            }
        }
    printf("150 deterministic mixed-command cases: peak angle %.2f deg, speed %.3f m/s\n",
        BP_BAR_DEG(peak_b), peak_speed);
    peak_b = peak_speed = 0;
    unsigned boundaries = 0;
    for (int angle = 35; angle <= 75; angle += 20) {
        lim = BP_BAR_RAD(angle);
        for (int pitch = -1; pitch <= 12; pitch += 13) {
            bp_bar_geometry_t g = {.pin_z = 4.479930830, .pin_y = -0.220037629};
            double span = bp_bar_span(&g, BP_BAR_RAD(pitch));
            double low = 1, high = 25;
            for (int i = 0; i < 50; i++) {
                double mid = (low + high) / 2;
                if (bp_bar_compatible(span, d, mid, wt, lim, steer, yaw))
                    high = mid;
                else low = mid;
            }
            assert(!bp_bar_compatible(span, d, low, wt, lim, steer, yaw));
            double wa = high * 1.001;
            assert(bp_bar_compatible(span, d, wa, wt, lim, steer, yaw));
            for (int sign = -1; sign <= 1; sign += 2) {
                bp_bar_state_t s = {0};
                segment(&s, span, wa, lim, lim, sign, 30, 25, 1, 0, false);
                segment(&s, span, wa, lim, -lim, sign, 30, 25, 1, 0, false);
                segment(&s, span, wa, lim, 0, sign, 30, 40, 1, 0, false);
                assert(fabs(s.a) < BP_BAR_RAD(.5) && fabs(s.b) < BP_BAR_RAD(.5));
                boundaries++;
            }
        }
    }
    printf("%u near-compatibility-boundary cases: peak angle %.2f deg, speed %.3f m/s\n",
        boundaries, BP_BAR_DEG(peak_b), peak_speed);
}

static void hold_limits(void)
{
    const double rates[] = {.002, .004, .005, .006, .02};
    for (unsigned j = 0; j < sizeof rates / sizeof rates[0]; j++) {
        for (int sign = -1; sign <= 1; sign += 2) {
            double x = 0, v = sign * rates[j];
            bp_bar_hold_t hold = {.zero_target = true};
            assert(bp_bar_manual_hold(&hold, 0, 0, 0, 0, 0, 0, .02));
            for (int i = 0; i < 800; i++) {
                double dt = i % 2 ? .01 : .03;
                x += v * dt;
                bool active = bp_bar_manual_hold(&hold, x, 0, v, 0, v, 0, dt);
                assert(active == (fabs(x) <= .012));
            }
            assert(hold.rearming);
            assert(!bp_bar_manual_hold(&hold, x, 0, .075, 0, 0, 0, .02));
            assert(!bp_bar_manual_hold(&hold, x, 0, 0, 0, 0, 0, .02));
            for (int i = 0; i < 12; i++) {
                x += sign * .002 * .02;
                assert(!bp_bar_manual_hold(&hold, x, 0, sign * .002, 0,
                    sign * .002, 0, .02));
            }
            assert(!bp_bar_manual_hold(&hold, x, 0, 0, 0, 0, 0, .02));
            assert(!bp_bar_manual_hold(&hold, x, 0, 0, 0, 0, 0, .02));
            for (int i = 0; i < 12; i++)
                assert(!bp_bar_manual_hold(&hold, x, 0, 0, 0, 0, 0, .02));
            assert(bp_bar_manual_hold(&hold, x, 0, 0, 0, 0, 0, .02));
        }
    }
    const bp_bar_hold_t idle = {.zero_target = true, .holding = true};
    bp_bar_hold_t hold = idle;
    assert(!bp_bar_manual_hold(&hold, 0, 0, .075, 0, 0, 0, .02));
    hold = idle;
    assert(!bp_bar_manual_hold(&hold, 0, 0, 0, 0, -.05, 0, .02));
    hold = idle;
    assert(!bp_bar_manual_hold(&hold, 0, 0, 0, .051, 0, 0, .02));
    hold = idle;
    assert(!bp_bar_manual_hold(&hold, 0, 0, 0, 0, 0, BP_BAR_RAD(.30), .02));
    hold = idle;
    assert(!bp_bar_manual_hold(&hold, 0, 0, 0, 0, 0, 0, NAN));
    bp_bar_state_t s = {.manual = true, .a = .2, .b = -.2};
    assert(bp_bar_advance_observed(&s, 4.48, d, 15, wt, 1, steer, yaw,
        -.01, 0, .00005, .02, true));
    assert(s.a == .2 - .00005 && s.b == -.2 && s.steer == 0 && s.speed == 0);
    s.b = yaw;
    assert(!bp_bar_advance_observed(&s, 4.48, d, 15, wt, 1, steer, yaw,
        .01, 0, 0, .02, true));
    s.b = 0;
    assert(!bp_bar_advance_observed(&s, 4.48, d, 15, wt, 1, steer, yaw,
        NAN, 0, 0, .02, true));
    puts("Manual hold: fixed anchor, creep, rearm, motion and joint limits passed");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    hold_limits();
    trace_case(argv[1]);
    unsigned count = 0;
    const double bases[] = {10, 15.7368704081, 25};
    const double cadences[] = {20, 30, 60, 120};
    const double limits[] = {35, 50, 65, 75};
    const double speeds[] = {-0.5, -1.11, 1, 2};
    for (unsigned w = 0; w < 3; w++)
        for (unsigned a = 0; a < 4; a++)
            for (unsigned f = 0; f < 4; f++)
                for (unsigned k = 0; k < 4; k++)
                    for (int sign = -1; sign <= 1; sign += 2) {
                        double wa = bases[w], lim = BP_BAR_RAD(limits[a]);
                        double v = speeds[k], fps = cadences[f];
                        bp_bar_geometry_t g = {.pin_z = 4.479930830, .pin_y = -0.220037629};
                        double span = bp_bar_span(&g, BP_BAR_RAD(f % 2 ? 12 : -1));
                        assert(bp_bar_compatible(span, d, wa, wt, lim, steer, yaw));
                        double r = sign * lim, lat = fmin(0.025, fabs(v) * 0.03);
                        double gain = f % 2 ? 0.95 : 1.05;
                        bp_bar_state_t s = {.manual = true};
                        segment(&s, span, wa, lim, r, v, fps, 25, gain, lat, true);
                        segment(&s, span, wa, lim, -r, v, fps, 25, gain, lat, true);
                        segment(&s, span, wa, lim, r, 0, fps, 2, 1, 0, true);
                        segment(&s, span, wa, lim, r, -v, fps, 25, gain, lat, true);
                        segment(&s, span, wa, lim, 0, -v, fps, 40 / fabs(v), 1, 0, true);
                        assert(fabs(s.a) < BP_BAR_RAD(0.5) && fabs(s.b) < BP_BAR_RAD(0.5));
                        count++;
                    }
    for (int sign = -1; sign <= 1; sign += 2) {
        bp_bar_state_t s = {0};
        double lim = BP_BAR_RAD(65), request = sign * lim;
        segment(&s, 4.48, 15, lim, request, sign, 60, 80, 1, 0, false);
        assert(fabs(s.a - request * 0.9) < BP_BAR_RAD(0.1));
    }
    printf("%u varied geometry/cadence/reversal cases; peak articulation %.2f deg, tractor speed %.3f m/s\n",
        count, BP_BAR_DEG(peak_b), peak_speed);
    random_and_boundary_cases();
    faults();
    return 0;
}
