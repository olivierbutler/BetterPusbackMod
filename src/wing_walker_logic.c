/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source. A copy is also available in the repository's COPYING file.
 *
 * CDDL HEADER END
 */

#include "wing_walker_logic.h"

#include <math.h>
#include <stddef.h>

#define DEG2RAD_FACTOR (3.14159265358979323846 / 180.0)

wing_walker_signal_t
wing_walker_signal_for_step(pushback_step_t step, bool reconnecting)
{
    /*
     * A reconnect from the final disconnect gate returns directly to the
     * grabbing sequence. Keep the STOP signal displayed while equipment is
     * being reattached, but remove the worker before any resumed push begins.
     */
    if (reconnecting && step >= PB_STEP_GRABBING &&
        step <= PB_STEP_CONNECTED) {
        return (WING_WALKER_SIGNAL_STOP);
    }

    if (step >= PB_STEP_STOPPED && step <= PB_STEP_UNGRABBING)
        return (WING_WALKER_SIGNAL_STOP);

    if (step >= PB_STEP_WAITING4OK2DISCO &&
        step <= PB_STEP_MOVING2CLEAR)
        return (WING_WALKER_SIGNAL_STANDBY);

    if (step == PB_STEP_CLEAR_SIGNAL)
        return (WING_WALKER_SIGNAL_CLEAR);

    return (WING_WALKER_SIGNAL_HIDDEN);
}

bool
wing_walker_should_allocate(bool display_enabled,
    bool operation_allows_walker)
{
    return (display_enabled && operation_allows_walker);
}

bool
wing_walker_anchor_capture(wing_walker_anchor_t *anchor,
    double aircraft_x, double aircraft_y, double aircraft_heading,
    double aircraft_nose_forward, double nose_clearance,
    double captain_offset)
{
    double heading_radians, direction_x, direction_y, forward_distance;

    if (anchor == NULL || anchor->captured || !isfinite(aircraft_x) ||
        !isfinite(aircraft_y) || !isfinite(aircraft_heading) ||
        !isfinite(aircraft_nose_forward) || !isfinite(nose_clearance) ||
        !isfinite(captain_offset))
        return (false);

    aircraft_heading = fmod(aircraft_heading, 360.0);
    if (aircraft_heading < 0)
        aircraft_heading += 360.0;
    heading_radians = aircraft_heading * DEG2RAD_FACTOR;
    direction_x = sin(heading_radians);
    direction_y = cos(heading_radians);
    forward_distance = aircraft_nose_forward + nose_clearance;

    anchor->x = aircraft_x + direction_x * forward_distance -
        direction_y * captain_offset;
    anchor->y = aircraft_y + direction_y * forward_distance +
        direction_x * captain_offset;
    /* The current OBJ's visible front is opposite X-Plane's object axis. */
    anchor->heading = aircraft_heading;
    anchor->captured = true;
    return (true);
}

static double
clamp_unit(double x)
{
    return (fmax(0, fmin(x, 1)));
}

#define WALK_SPEED 1.20
#define WALK_RAMP 0.30
#define WALK_PIVOT 0.65

double
wing_walker_entry_seconds(double length)
{
    return (length / WALK_SPEED + WALK_RAMP + WALK_PIVOT);
}

static double
walk_distance(double t, double length)
{
    const double ramp = WALK_RAMP, speed = WALK_SPEED;
    const double duration = length / speed + ramp;
    if (t < ramp)
        return (speed * t * t / (2 * ramp));
    if (t < duration - ramp)
        return (speed * (t - ramp / 2));
    const double left = fmax(0, duration - t);
    return (length - speed * left * left / (2 * ramp));
}

void
wing_walker_approach(walker_entry_t *e, wing_walker_motion_t *m,
    double dt, double nose_x, double nose_y)
{
    const double total = wing_walker_entry_seconds(e->length);
    const double duration = total - WALK_PIVOT;
    e->time = fmin(total, e->time + dt);
    e->distance = walk_distance(e->time, e->length);
    m->signal = WING_WALKER_SIGNAL_STANDBY;
    m->gesture = 3;
    m->stride = 0;
    m->turn = 0;
    e->heading = e->target.heading - 90 * e->side;
    if (e->time < duration) {
        e->phase = WALKER_APPROACH;
        m->stride = fmod(e->distance, WING_WALKER_STRIDE_METERS) /
            WING_WALKER_STRIDE_METERS;
        return;
    }
    const double fraction = clamp_unit((e->time - duration) / WALK_PIVOT);
    e->phase = e->time < total ? WALKER_PIVOT : WALKER_WATCH;
    m->turn = -e->side * fraction;
    e->heading = fmod(e->heading + 90 * m->turn + 720, 360);
    const double dx = nose_x - e->target.x, dy = nose_y - e->target.y;
    double error = atan2(dx, dy) / DEG2RAD_FACTOR - e->heading;
    if (error < -180)
        error += 360;
    else if (error > 180)
        error -= 360;
    if (fabs(error) < 1)
        error = 0;
    const double target = fmax(-35, fmin(35, error));
    const double delta = (target - e->gaze) * (1 - exp(-dt / .18));
    e->gaze += fmax(-90 * dt, fmin(90 * dt, delta));
}

void
wing_walker_gesture(wing_walker_motion_t *m, wing_walker_signal_t signal,
    double dt)
{
    if (signal == WING_WALKER_SIGNAL_HIDDEN) {
        *m = (wing_walker_motion_t){0};
        return;
    }
    const double target = signal - 1;
    if (m->signal == WING_WALKER_SIGNAL_HIDDEN) {
        m->gesture = target;
        dt = 0;
    }
    if (signal != m->signal)
        m->clear_time = 0;
    m->signal = signal;
    /* A walk-to-STOP transition must not pass through the raised CLEAR wand. */
    if (signal == WING_WALKER_SIGNAL_STOP && m->gesture >= 3) {
        m->gesture += dt / .90;
        if (m->gesture >= 4)
            m->gesture = 0;
        return;
    }
    if (m->gesture >= 3 && m->gesture < 3.5) {
        const double remaining = (3.5 - m->gesture) * .90;
        if (dt < remaining) {
            m->gesture += dt / .90;
            return;
        }
        dt -= remaining;
        m->gesture = 3.5;
    }
    if (m->gesture >= 3.5)
        m->gesture = 2 * (4 - m->gesture);
    const double rate = signal == WING_WALKER_SIGNAL_CLEAR ?
        1 / 0.40 : 1 / 0.45;
    const double delta = target - m->gesture;
    const double step = fmin(fabs(delta), dt * rate);
    m->gesture += copysign(step, delta);
    if (signal == WING_WALKER_SIGNAL_CLEAR && step >= fabs(delta)) {
        m->gesture = target;
        m->clear_time += fmax(0, dt - step / rate);
    }
}

bool
wing_walker_walk(wing_walker_motion_t *m, double dt)
{
    const double hold = 0.45, lower = 0.45, pivot = WALK_PIVOT;
    const double stride = WING_WALKER_STRIDE_METERS;
    const double duration = m->exit_length / WALK_SPEED + WALK_RAMP;
    m->elapsed += dt;
    if (m->elapsed >= duration + 4)
        return (false);
    if (m->signal == WING_WALKER_SIGNAL_CLEAR) {
        wing_walker_gesture(m, WING_WALKER_SIGNAL_CLEAR, dt);
        if (m->clear_time < hold)
            return (true);
        /* Time spent displaying CLEAR before handoff cannot advance the walk. */
        dt = fmin(dt, m->clear_time - hold);
        m->signal = WING_WALKER_SIGNAL_STANDBY;
    }
    m->departure_time += dt;
    double t = m->departure_time;
    m->gesture = 2 + clamp_unit(t / lower);
    if (t < lower)
        return (true);
    if (m->side == 0)
        return (false);
    t -= lower;
    m->turn = -m->side * clamp_unit(t / pivot);
    t -= pivot;
    if (t < 0)
        return (true);
    m->distance = walk_distance(t, m->exit_length);
    m->stride = t >= duration ? 1 : fmod(m->distance, stride) / stride;
    return (t < duration + 0.25);
}
