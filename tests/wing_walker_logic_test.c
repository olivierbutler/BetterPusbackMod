#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <math.h>

#include "wing_walker_logic.h"

static void
test_normal_final_sequence(void)
{
    for (int step = PB_STEP_OFF; step < PB_STEP_STOPPED; step++) {
        assert(wing_walker_signal_for_step((pushback_step_t)step, false) ==
            WING_WALKER_SIGNAL_HIDDEN);
    }

    for (int step = PB_STEP_STOPPED;
        step <= PB_STEP_UNGRABBING; step++) {
        assert(wing_walker_signal_for_step((pushback_step_t)step, false) ==
            WING_WALKER_SIGNAL_STOP);
    }

    for (int step = PB_STEP_WAITING4OK2DISCO;
        step <= PB_STEP_MOVING2CLEAR; step++) {
        assert(wing_walker_signal_for_step((pushback_step_t)step, false) ==
            WING_WALKER_SIGNAL_STANDBY);
    }

    assert(wing_walker_signal_for_step(PB_STEP_CLEAR_SIGNAL, false) ==
        WING_WALKER_SIGNAL_CLEAR);
    assert(wing_walker_signal_for_step(PB_STEP_DRIVING_AWAY, false) ==
        WING_WALKER_SIGNAL_HIDDEN);
}

static void
test_reconnect_holds_stop_until_push_can_resume(void)
{
    assert(wing_walker_signal_for_step(PB_STEP_GRABBING, true) ==
        WING_WALKER_SIGNAL_STOP);
    assert(wing_walker_signal_for_step(PB_STEP_LIFTING, true) ==
        WING_WALKER_SIGNAL_STOP);
    assert(wing_walker_signal_for_step(PB_STEP_CONNECTED, true) ==
        WING_WALKER_SIGNAL_STOP);
    assert(wing_walker_signal_for_step(PB_STEP_STARTING, true) ==
        WING_WALKER_SIGNAL_HIDDEN);
    assert(wing_walker_signal_for_step(PB_STEP_PUSHING, true) ==
        WING_WALKER_SIGNAL_HIDDEN);
}

static bool
nearly_equal(double left, double right)
{
    return (fabs(left - right) < 1e-9);
}

static void
test_display_policy(void)
{
    assert(wing_walker_should_allocate(true, true));
    assert(!wing_walker_should_allocate(false, true));
    assert(!wing_walker_should_allocate(true, false));
    assert(!wing_walker_should_allocate(false, false));
}

static void
test_anchor_is_captured_once_and_faces_the_aircraft(void)
{
    wing_walker_anchor_t anchor = {0};

    assert(wing_walker_anchor_capture(&anchor, 100.0, 200.0, 0.0, 5.0,
        27.432, 1.5));
    assert(anchor.captured);
    assert(nearly_equal(anchor.x, 98.5));
    assert(nearly_equal(anchor.y, 232.432));
    assert(nearly_equal(anchor.heading, 0.0));

    assert(!wing_walker_anchor_capture(&anchor, 900.0, 800.0, 180.0, 20.0,
        27.432, 1.5));
    assert(nearly_equal(anchor.x, 98.5));
    assert(nearly_equal(anchor.y, 232.432));
    assert(nearly_equal(anchor.heading, 0.0));
}

static void
test_anchor_rotates_with_initial_aircraft_heading(void)
{
    wing_walker_anchor_t anchor = {0};

    assert(wing_walker_anchor_capture(&anchor, 100.0, 200.0, 450.0, 5.0,
        27.432, 1.5));
    assert(nearly_equal(anchor.x, 132.432));
    assert(nearly_equal(anchor.y, 201.5));
    assert(nearly_equal(anchor.heading, 90.0));
}

static void
test_approach(int fps, int side, double length)
{
    walker_entry_t e = {.target = {.heading = 359}, .side = side, .length = length};
    wing_walker_motion_t entry = {0};
    double last = 0;
    for (int i = 0; i <= 9 * fps; i++) {
        const double dt = i ? 1.0 / fps : 0;
        wing_walker_approach(&e, &entry, dt, -1, -20);
        assert(e.distance >= last && e.distance - last <= 1.2 * dt + 1e-8);
        assert(entry.gesture == 3 && entry.signal == WING_WALKER_SIGNAL_STANDBY);
        assert(entry.stride == 0 || entry.turn == 0);
        assert(fabs(e.gaze) <= 35);
        assert(entry.clear_time == 0 && entry.departure_time == 0);
        last = e.distance;
    }
    assert(e.phase == WALKER_WATCH && nearly_equal(e.distance, length));
    assert(nearly_equal(e.heading, 179) && fabs(e.gaze - 3.8624) < .1);
    const double gaze = e.gaze;
    wing_walker_approach(&e, &entry, 0, -20, -5);
    assert(e.gaze == gaze);
    wing_walker_approach(&e, &entry, .10, -20, -5);
    assert(e.gaze > gaze && e.gaze - gaze <= 9);
    wing_walker_approach(&e, &entry, .10, 20, -5);
    assert(e.gaze < gaze + 1);
}

static void
test_motion(int fps, int side)
{
    if (side) {
        test_approach(fps, side, 2.4);
        test_approach(fps, side, 3.6);
        test_approach(fps, side, 7.2);
    }
    wing_walker_motion_t m = {.exit_length = WING_WALKER_EXIT_METERS};
    const double dt = 1.0 / fps;
    wing_walker_motion_t early = {
        .gesture = 3, .signal = WING_WALKER_SIGNAL_STANDBY
    };
    wing_walker_gesture(&early, WING_WALKER_SIGNAL_STOP, .09);
    wing_walker_gesture(&early, WING_WALKER_SIGNAL_STANDBY, .09);
    assert(nearly_equal(early.gesture, 3.2));
    wing_walker_gesture(&early, WING_WALKER_SIGNAL_STANDBY, .30);
    assert(nearly_equal(early.gesture, 1));
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_STOP, dt);
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_STANDBY, 0.225);
    assert(nearly_equal(m.gesture, 0.5));
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_STOP, 0.225);
    assert(m.gesture == 0);
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_STANDBY, 0.45);
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_CLEAR, 0);
    m.side = side;
    double previous = 0;
    for (int i = 1; i < fps * 30; i++) {
        assert(wing_walker_walk(&m, 0));
        if (!wing_walker_walk(&m, dt))
            break;
        const double t = i * dt;
        if (t <= 0.40)
            assert(nearly_equal(m.gesture, 1 + t / 0.40));
        if (t > 0.40 && t < 0.85)
            assert(m.gesture == 2 && m.signal == WING_WALKER_SIGNAL_CLEAR);
        if (t > 0.85 + 1e-8)
            assert(m.signal == WING_WALKER_SIGNAL_STANDBY);
        if (t < 1.30 - 1e-8)
            assert(m.turn == 0);
        if (t < 1.95)
            assert(m.distance < 1e-8);
        if (t > 1.95 + 1e-8)
            assert(m.turn == -side && m.gesture == 3);
        assert(m.distance >= previous && m.distance - previous <= 1.2 * dt + 1e-8);
        assert(m.stride >= 0 && m.stride <= 1);
        previous = m.distance;
    }
    assert(fabs(m.elapsed - (side ? 27.50 : 1.30)) <= dt + 1e-8);
    assert(nearly_equal(previous, side ? 30.0 : 0));
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_HIDDEN, dt);
    assert(m.distance == 0 && m.signal == WING_WALKER_SIGNAL_HIDDEN);
    wing_walker_gesture(&m, WING_WALKER_SIGNAL_CLEAR, 0.45);
    assert(m.clear_time == 0);
}

int
main(void)
{
    test_normal_final_sequence();
    test_reconnect_holds_stop_until_push_can_resume();
    test_display_policy();
    test_anchor_is_captured_once_and_faces_the_aircraft();
    test_anchor_rotates_with_initial_aircraft_heading();
    const int rates[] = {20, 30, 60, 120};
    for (unsigned i = 0; i < sizeof(rates) / sizeof(*rates); i++)
        for (int side = -1; side <= 1; side++)
            test_motion(rates[i], side);
    puts("wing walker logic tests passed");
    return (0);
}
