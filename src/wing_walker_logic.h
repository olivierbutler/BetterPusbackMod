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

#ifndef _WING_WALKER_LOGIC_H_
#define _WING_WALKER_LOGIC_H_

#include <stdbool.h>

#include "pushback_step.h"

typedef enum {
    WING_WALKER_SIGNAL_HIDDEN = 0,
    WING_WALKER_SIGNAL_STOP = 1,
    WING_WALKER_SIGNAL_STANDBY = 2,
    WING_WALKER_SIGNAL_CLEAR = 3
} wing_walker_signal_t;

typedef struct {
    bool captured;
    double x;
    double y;
    double heading;
} wing_walker_anchor_t;

typedef struct {
    wing_walker_signal_t signal;
    double gesture;
    double clear_time;
    double elapsed;
    double departure_time;
    double turn;
    double stride;
    double distance;
    double exit_length;
    int side;
} wing_walker_motion_t;

#define WING_WALKER_STRIDE_METERS 1.20
#define WING_WALKER_ENTRY_METERS 3.60
#define WING_WALKER_EXIT_METERS 30.0

typedef enum {
    WALKER_IDLE, WALKER_APPROACH, WALKER_PIVOT, WALKER_WATCH, WALKER_RETIRED
} walker_phase_t;

typedef struct {
    walker_phase_t phase;
    wing_walker_anchor_t target;
    int side;
    double length, time, distance, heading, gaze;
} walker_entry_t;

double wing_walker_entry_seconds(double length);
void wing_walker_approach(walker_entry_t *entry, wing_walker_motion_t *motion,
    double dt, double nose_x, double nose_y);

void wing_walker_gesture(wing_walker_motion_t *motion,
    wing_walker_signal_t signal, double dt);
bool wing_walker_walk(wing_walker_motion_t *motion, double dt);

wing_walker_signal_t wing_walker_signal_for_step(pushback_step_t step,
    bool reconnecting);

bool wing_walker_should_allocate(bool display_enabled,
    bool operation_allows_walker);

bool wing_walker_anchor_capture(wing_walker_anchor_t *anchor,
    double aircraft_x, double aircraft_y, double aircraft_heading,
    double aircraft_nose_forward, double nose_clearance,
    double captain_offset);

#endif /* _WING_WALKER_LOGIC_H_ */
