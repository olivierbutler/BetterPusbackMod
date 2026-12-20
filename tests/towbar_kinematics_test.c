#include "towbar_kinematics.h"
#include <assert.h>
#include <stdio.h>

static void run(double speed, double fps, double wa, double angle)
{
    bp_bar_state_t s = {.attached = true};
    double dt = 1 / fps, x = 0, y = 0, heading = 0;
    const double L = 4.45, d = 1.6, wt = 3.4;
    for (int i = 0; i < fps * 220 / fabs(speed); i++) {
        double dist = i * dt * fabs(speed);
        s.request = BP_BAR_RAD(angle) * fmin(1, fmax(0,
            fmin((dist - 10) / 20, (150 - dist) / 20)));
        double old_a = s.a, old_b = s.b;
        double delta = speed * sin(old_a) / wa * dt;
        double old_heading = heading;
        double old_rx = x + L * sin(heading + old_a) +
            d * sin(heading + old_a + old_b);
        double old_ry = y + L * cos(heading + old_a) +
            d * cos(heading + old_a + old_b);
        if (!bp_bar_advance(&s, L, d, wa, wt, BP_BAR_RAD(65),
            BP_BAR_RAD(35), BP_BAR_RAD(55), speed, 0, delta, dt)) {
            fprintf(stderr, "invalid at %.2f m v %.2f a %.2f b %.2f req %.2f\n",
                dist, speed, BP_BAR_DEG(old_a), BP_BAR_DEG(old_b),
                BP_BAR_DEG(s.request));
            assert(0);
        }
        x += speed * sin(old_heading + old_a) * dt;
        y += speed * cos(old_heading + old_a) * dt;
        heading += delta;
        double rx = x + L * sin(heading + s.a) +
            d * sin(heading + s.a + s.b);
        double ry = y + L * cos(heading + s.a) +
            d * cos(heading + s.a + s.b);
        double th = (old_heading + old_a + old_b + heading + s.a + s.b) / 2;
        /* Discrete no-slip residual is second order in travel distance. */
        assert(fabs((rx - old_rx) * cos(th) - (ry - old_ry) * sin(th)) < 0.015);
        assert(fabs(s.steer) <= BP_BAR_RAD(35) + 1e-8);
        assert(fabs(s.b) <= BP_BAR_RAD(55) + 1e-8);
        assert(s.speed * speed > 0);
        if (dist > 95 && dist < 120)
            assert(fabs(s.a - BP_BAR_RAD(angle)) < BP_BAR_RAD(1));
    }
    assert(fabs(s.a) < BP_BAR_RAD(0.1) && fabs(s.b) < BP_BAR_RAD(0.1));
}

static void transition_cases(void)
{
    bp_bar_state_t s = {.attached = true};
    double dt = 0.05, max_a = BP_BAR_RAD(65), max_b = BP_BAR_RAD(55);
    for (int i = 0; i < 4400; i++) {
        /* Drive, hold at nonzero articulation, reverse, then straighten. */
        double v = i < 900 ? -2 : i < 1100 ? 0 : i < 2200 ? 2 : -2;
        s.request = i < 2200 ? BP_BAR_RAD(20) : 0;
        double lateral = v != 0 && i < 3000 ? 0.04 * sin(i * dt) : 0;
        double before_a = s.a, before_b = s.b;
        assert(bp_bar_advance(&s, 4.48, 1.6, 15, 3.4, max_a,
            BP_BAR_RAD(35), max_b, v, lateral, v * sin(s.a) / 15 * dt, dt));
        if (v == 0) {
            assert(s.a == before_a && s.b == before_b);
            assert(s.speed == 0);
        }
    }
    assert(fabs(s.a) < BP_BAR_RAD(0.25) && fabs(s.b) < BP_BAR_RAD(0.25));
    bp_bar_state_t saved = s;
    assert(!bp_bar_advance(&s, 4.48, 1.6, 15, 3.4, max_a,
        BP_BAR_RAD(35), max_b, NAN, 0, 0, dt));
    assert(s.a == saved.a && s.b == saved.b);
    assert(!bp_bar_advance(&s, 4.48, 1.6, 15, 3.4, max_a,
        BP_BAR_RAD(35), max_b, 0, 2, 0, dt));
    assert(!bp_bar_compatible(4.48, 1.6, 3, 3.4, max_a,
        BP_BAR_RAD(35), max_b));
    assert(bp_bar_compatible(4.48, 1.6, 15, 3.4, max_a,
        BP_BAR_RAD(35), max_b));
}

int main(void)
{
    const double speeds[] = {-4, -3, -2, 2, 3, 4};
    const double fps[] = {20, 30, 60, 120};
    const double angles[] = {-45, -25, 0, 25, 45};
    const double bases[] = {10, 15, 25};
    unsigned n = 0;
    for (unsigned v = 0; v < sizeof speeds / sizeof *speeds; v++)
        for (unsigned f = 0; f < sizeof fps / sizeof *fps; f++)
            for (unsigned a = 0; a < sizeof angles / sizeof *angles; a++)
                for (unsigned w = 0; w < sizeof bases / sizeof *bases; w++) {
                    run(speeds[v], fps[f], bases[w], angles[a]);
                    n++;
                }
    printf("%u bidirectional articulation and rear-axle continuity cases passed\n", n);
    transition_cases();
    puts("Direction reversal, articulated hold, lateral disturbances, invalid observation and compatibility passed");
}
