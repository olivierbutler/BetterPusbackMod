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

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <XPLMGraphics.h>
#include <XPLMDataAccess.h>
#include <XPLMInstance.h>
#include <XPLMProcessing.h>
#include <XPLMScenery.h>

#include "support/base.h"
#include "support/geom.h"
#include "support/math_support.h"

#include "wing_walker.h"
#include "wing_walker_logic.h"
#include "xplane.h"

#define WING_WALKER_NOSE_CLEARANCE 27.432 /* 30 yards */
#define WING_WALKER_CAPTAIN_OFFSET 1.5
#define WING_WALKER_GROUND_CLEARANCE 0.02
#define WALKER_MAX_SEGMENTS 128

typedef struct {
    vect2_t start, end;
    double start_hdg, end_hdg, radius, length;
    bool right;
} walker_segment_t;

struct wing_walker {
    XPLMObjectRef object;
    XPLMInstanceRef instance;
    XPLMProbeRef probe;
    char *object_path;
    bool_t load_in_progress;
    bool_t destroyed;
    bool_t terrain_warning_shown;
    bool_t signal_initialized;
    wing_walker_signal_t last_signal;
    wing_walker_anchor_t anchor;
    wing_walker_motion_t motion;
    walker_entry_t entry;
    walker_segment_t route[WALKER_MAX_SEGMENTS];
    size_t route_count;
    double next_check;
    pushback_step_t last_check;
    size_t route_remaining;
    double signal_gaze;
    bool clear_sent;
    bool can_park;
    bool parked;
    bool timed;
    double last_time;
    double ground_y;
    struct wing_walker *pending_next;
};

static wing_walker_t *pending;
static wing_walker_t *departing;
static XPLMFlightLoopID departure_loop;
static XPLMDataRef sim_time, sim_paused;
static XPLMDataRef view_x, view_z, view_heading, view_fov;

static const char *wing_walker_datarefs[] = {
    WING_WALKER_SIGNAL_DATAREF,
    WING_WALKER_GESTURE_DATAREF,
    WING_WALKER_TURN_DATAREF,
    WING_WALKER_STRIDE_DATAREF,
    WING_WALKER_GAZE_DATAREF,
    NULL
};

static const char *
wing_walker_signal_name(wing_walker_signal_t signal)
{
    switch (signal) {
    case WING_WALKER_SIGNAL_HIDDEN:
        return ("hidden");
    case WING_WALKER_SIGNAL_STOP:
        return ("stop");
    case WING_WALKER_SIGNAL_STANDBY:
        return ("standby");
    case WING_WALKER_SIGNAL_CLEAR:
        return ("clear");
    }
    return ("unknown");
}

static void
wing_walker_destroy_storage(wing_walker_t *walker)
{
    ASSERT(walker != NULL);
    if (walker->probe != NULL)
        XPLMDestroyProbe(walker->probe);
    free(walker->object_path);
    free(walker);
}

static void
wing_walker_load_complete(XPLMObjectRef object, void *refcon)
{
    wing_walker_t *walker = refcon;

    ASSERT(walker != NULL);
    wing_walker_t **link = &pending;
    while (*link != NULL && *link != walker)
        link = &(*link)->pending_next;
    ASSERT(*link == walker);
    *link = walker->pending_next;
    walker->pending_next = NULL;
    walker->load_in_progress = B_FALSE;
    walker->object = object;

    if (walker->destroyed) {
        if (object != NULL)
            XPLMUnloadObject(object);
        wing_walker_destroy_storage(walker);
        return;
    }

    if (object == NULL) {
        logMsg(BP_WARN_LOG "Wing walker object could not be loaded from %s; "
            "pushback will continue without the worker",
            walker->object_path);
        return;
    }

    walker->instance = XPLMCreateInstance(object, wing_walker_datarefs);
    if (walker->instance == NULL) {
        logMsg(BP_WARN_LOG "Wing walker instance could not be created; "
            "pushback will continue without the worker");
    }
}

wing_walker_t *
wing_walker_alloc(const char *object_path)
{
    wing_walker_t *walker;

    ASSERT(object_path != NULL);
    walker = safe_calloc(1, sizeof(*walker));
    walker->object_path = strdup(object_path);
    walker->probe = XPLMCreateProbe(xplm_ProbeY);
    if (walker->probe == NULL) {
        logMsg(BP_WARN_LOG "Wing walker terrain probe could not be created; "
            "pushback will continue without the worker");
        wing_walker_destroy_storage(walker);
        return (NULL);
    }

    walker->load_in_progress = B_TRUE;
    walker->pending_next = pending;
    pending = walker;
    XPLMLoadObjectAsync(walker->object_path, wing_walker_load_complete,
        walker);
    return (walker);
}

void
wing_walker_free(wing_walker_t *walker)
{
    if (walker == NULL)
        return;

    if (walker->instance != NULL) {
        XPLMDestroyInstance(walker->instance);
        walker->instance = NULL;
    }
    if (walker->object != NULL) {
        XPLMUnloadObject(walker->object);
        walker->object = NULL;
    }
    if (walker->load_in_progress) {
        walker->destroyed = B_TRUE;
        if (walker->probe != NULL) {
            XPLMDestroyProbe(walker->probe);
            walker->probe = NULL;
        }
        return;
    }
    wing_walker_destroy_storage(walker);
}

static double
walker_delta(wing_walker_t *walker)
{
    if (sim_time == NULL || sim_paused == NULL)
        return (NAN);
    const double now = XPLMGetDataf(sim_time);
    if (!isfinite(now))
        return (NAN);
    const double dt = walker->timed ? now - walker->last_time : 0;
    walker->last_time = now;
    walker->timed = !XPLMGetDatai(sim_paused);
    if (!walker->timed)
        return (0);
    return (dt < 0 || dt > 0.5 ? NAN : dt);
}

static void
walker_hide(wing_walker_t *walker)
{
    const XPLMDrawInfo_t draw_info = {.structSize = sizeof(draw_info)};
    const float hidden[5] = {0};
    walker->clear_sent = false;
    walker->motion = (wing_walker_motion_t){0};
    XPLMInstanceSetPosition(walker->instance, &draw_info, hidden);
}

static bool
walker_draw(wing_walker_t *walker, bool walking)
{
    XPLMDrawInfo_t draw_info = {.structSize = sizeof(draw_info)};
    XPLMProbeInfo_t probe_info = {.structSize = sizeof(probe_info)};
    const wing_walker_motion_t *m = &walker->motion;
    const wing_walker_anchor_t *anchor = &walker->anchor;
    const vect2_t side = vect2_norm(hdg2dir(anchor->heading), B_TRUE);
    vect2_t walker_pos = vect2_add(VECT2(anchor->x, anchor->y),
        vect2_scmul(side, m->side * m->distance));
    /* The OBJ walks along local -Z, the positive heading direction. */
    double walker_heading = anchor->heading + 180 + 90 * m->turn;
    const walker_entry_t *e = &walker->entry;
    if (e->phase >= WALKER_APPROACH && e->phase <= WALKER_WATCH) {
        const vect2_t right = vect2_norm(hdg2dir(e->target.heading), B_TRUE);
        walker_pos = vect2_add(VECT2(e->target.x, e->target.y),
            vect2_scmul(right, e->side * (e->length - e->distance)));
        walker_heading = e->heading;
    }
    walker_heading = normalize_hdg(walker_heading);

    if (XPLMProbeTerrainXYZ(walker->probe, walker_pos.x, 0,
        -walker_pos.y, &probe_info) != xplm_ProbeHitTerrain ||
        !isfinite(probe_info.locationY) || !isfinite(probe_info.normalX) ||
        !isfinite(probe_info.normalY) || !isfinite(probe_info.normalZ) ||
        probe_info.normalY < 0.5 ||
        (walking && fabs(probe_info.locationY - walker->ground_y) > 0.25)) {
        if (!walker->terrain_warning_shown) {
            logMsg(BP_WARN_LOG "Wing walker terrain probe failed; hiding "
                "the worker until terrain becomes available");
            walker->terrain_warning_shown = B_TRUE;
        }
        walker_hide(walker);
        return (false);
    }
    walker->terrain_warning_shown = B_FALSE;
    walker->ground_y = probe_info.locationY;

    vect3_t normal = VECT3(probe_info.normalX, probe_info.normalY,
        probe_info.normalZ);
    vect3_t grounded_pos = VECT3(walker_pos.x, probe_info.locationY, -walker_pos.y);
    grounded_pos = vect3_add(grounded_pos, vect3_set_abs(normal,
        WING_WALKER_GROUND_CLEARANCE));
    vect3_t normal_heading = vect3_rot(VECT3(probe_info.normalX,
        probe_info.normalY, -probe_info.normalZ), walker_heading, 1);

    draw_info.x = grounded_pos.x;
    draw_info.y = grounded_pos.y;
    draw_info.z = grounded_pos.z;
    draw_info.heading = walker_heading;
    draw_info.pitch = -RAD2DEG(atan(normal_heading.z / normal_heading.y));
    draw_info.roll = RAD2DEG(atan(normal_heading.x / normal_heading.y));
    const float instance_data[] = {
        (float)m->signal, (float)m->gesture, (float)m->turn, (float)m->stride,
        (float)(e->phase == WALKER_RETIRED ? walker->signal_gaze : e->gaze)
    };
    XPLMInstanceSetPosition(walker->instance, &draw_info, instance_data);
    walker->clear_sent = m->signal == WING_WALKER_SIGNAL_CLEAR;
    return (true);
}

static double
walker_tug_radius(const tug_info_t *info)
{
    if (info == NULL || info->tug == NULL)
        return (0);
    const char *name = info->tug;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\')
            name = p + 1;
    }
    /* Rounded out from the model extents, including the stowed bar. */
    if (strcmp(name, "AST-1X.obj") == 0)
        return (7);
    if (strcmp(name, "AST-3F.obj") == 0)
        return (6);
    if (strcmp(name, "AP88.obj") == 0)
        return (5);
    if (strcmp(name, "tevy-towbar-animated.obj") == 0)
        return (9);
    return (0);
}

static void
walker_clearance(const wing_walker_anchor_t *anchor, vect2_t p, double length,
    double clearance[2])
{
    const vect2_t lateral = vect2_norm(hdg2dir(anchor->heading), B_TRUE);
    const vect2_t d = vect2_sub(p, VECT2(anchor->x, anchor->y));
    const double x = vect2_dotprod(d, lateral);
    for (int i = 0; i < 2; i++) {
        const double side = i == 0 ? -1 : 1;
        const double along = fmax(0, fmin(length, side * x));
        const double distance = vect2_dist(d, vect2_scmul(lateral, side * along));
        clearance[i] = fmin(clearance[i], distance);
    }
}

static bool
walker_route(wing_walker_t *w, const list_t *route, bool active, double *length)
{
    const size_t count = list_count(route);
    if (count > WALKER_MAX_SEGMENTS || (active && count > w->route_remaining))
        return false;
    const size_t first = active ? w->route_count - count : 0;
    size_t i = first;
    *length = 0;
    for (const seg_t *s = list_head(route); s; s = list_next(route, s), i++) {
        if (!s->backward || !isfinite(s->start_hdg) || !isfinite(s->end_hdg) ||
            !isfinite(s->start_pos.x) || !isfinite(s->start_pos.y) ||
            !isfinite(s->end_pos.x) || !isfinite(s->end_pos.y) ||
            (s->type != SEG_TYPE_STRAIGHT && s->type != SEG_TYPE_TURN))
            return false;
        const bool turn = s->type == SEG_TYPE_TURN;
        const walker_segment_t seg = {s->start_pos, s->end_pos,
            s->start_hdg, s->end_hdg, turn ? s->turn.r : 0, turn ? 0 : s->len,
            turn && s->turn.right};
        if (turn && (!isfinite(seg.radius) || seg.radius <= 0))
            return false;
        if (!turn) {
            const vect2_t delta = vect2_sub(seg.end, seg.start);
            const vect2_t forward = hdg2dir(seg.start_hdg);
            if (!isfinite(s->len) || s->len <= 0 ||
                fabs(s->len - vect2_abs(delta)) > .25 ||
                vect2_dotprod(delta, forward) >= 0 ||
                fabs(vect2_dotprod(delta, vect2_norm(forward, B_TRUE))) > .25)
                return false;
        }
        if (i > first && (vect2_dist(w->route[i-1].end, seg.start) > .25 ||
            fabs(rel_hdg(w->route[i-1].end_hdg, seg.start_hdg)) > 1))
            return false;
        if (active) {
            const walker_segment_t *old = &w->route[i];
            if (!VECT2_EQ(old->start, seg.start) || !VECT2_EQ(old->end, seg.end) ||
                old->start_hdg != seg.start_hdg || old->end_hdg != seg.end_hdg ||
                old->radius != seg.radius || old->length != seg.length ||
                old->right != seg.right)
                return false;
        } else {
            w->route[i] = seg;
        }
        *length += turn ? seg.radius * fabs(DEG2RAD(rel_hdg(seg.start_hdg,
            seg.end_hdg))) : vect2_dist(seg.start, seg.end);
    }
    if (!active)
        w->route_count = count;
    w->route_remaining = count;
    return isfinite(*length);
}

/* Bound the complete walking corridor, not just its endpoints. */
static bool
walker_envelope(const wing_walker_scene_t *sc, const walker_entry_t *entry,
    vect2_t origin, double heading, double clearance[2])
{
    const wing_walker_anchor_t *a = &entry->target;
    const tug_info_t *info = sc->tug->info;
    const double radius = walker_tug_radius(info);
    if (radius == 0 || !isfinite(sc->nosewheel_forward) ||
        !isfinite(sc->tire_radius) || sc->tire_radius < 0 ||
        !isfinite(info->lift_wall_z) || !isfinite(info->apch_dist))
        return false;
    double reach = fabs(info->lift_wall_z) + sc->tire_radius;
    if (info->lift_type == LIFT_TOWBAR) {
        if (!bp_bar_geometry_valid(&info->bar, info->rear_z))
            return false;
        reach = hypot(info->bar.pin_z, info->bar.pin_y) + fabs(info->bar.hitch_z);
    }
    const vect2_t forward = hdg2dir(heading);
    const vect2_t pin = vect2_add(origin, vect2_scmul(forward, sc->nosewheel_forward));
    double gap[] = {INFINITY, INFINITY};
    walker_clearance(a, pin, entry->length, gap);
    const vect2_t delta = vect2_sub(VECT2(a->x, a->y), origin);
    const vect2_t lateral = vect2_norm(hdg2dir(a->heading), B_TRUE);
    const double ahead = vect2_dotprod(delta, forward);
    const double span = entry->length * vect2_dotprod(lateral, forward);
    double front = sc->nosewheel_forward, width = 0;
    for (size_t i = 0; i < sc->outline->num_pts; i++) {
        const vect2_t p = sc->outline->pts[i];
        if (IS_NULL_VECT(p))
            continue;
        if (!isfinite(p.x) || !isfinite(p.y))
            return false;
        front = fmax(front, -p.y);
        width = fmax(width, fabs(p.x));
    }
    if (width <= 0)
        return false;
    for (int i = 0; i < 2; i++) {
        const double edge = ahead + fmin(0, i ? span : -span);
        clearance[i] = fmin(clearance[i], fmin(edge - front,
            gap[i] - radius - fmax(reach, fabs(info->apch_dist))));
    }
    return true;
}

static bool
walker_sweep(const wing_walker_t *w, const wing_walker_scene_t *sc,
    vect2_t current, double clearance[2])
{
    unsigned budget = 2048;
    for (size_t i = 0; i < w->route_count; i++) {
        const walker_segment_t *s = &w->route[i];
        const double sweep = s->radius == 0 ? 0 : (s->right ?
            -normalize_hdg(s->start_hdg - s->end_hdg) :
            normalize_hdg(s->end_hdg - s->start_hdg));
        const double length = s->radius ? s->radius * fabs(DEG2RAD(sweep)) :
            vect2_dist(s->start, s->end);
        const double steps = ceil(fmax(1, fmax(length / .25, fabs(sweep))));
        if (!isfinite(steps) || steps > budget || length <= 0 ||
            (!s->radius && fabs(rel_hdg(s->start_hdg, s->end_hdg)) > 1))
            return false;
        budget -= (unsigned)steps;
        const vect2_t center = vect2_add(s->start, vect2_scmul(
            vect2_norm(hdg2dir(s->start_hdg), s->right), s->radius));
        unsigned begin = 0;
        if (i == 0) {
            double progress;
            if (s->radius) {
                const vect2_t radial = vect2_sub(current, center);
                if (fabs(vect2_abs(radial) - s->radius) > 1)
                    return false;
                /* As in turn_run: recover the aircraft heading, not its
                 * reverse travel direction. Sweep already includes reverse. */
                const double angle = rel_hdg(s->start_hdg, dir2hdg(
                    vect2_norm(radial, s->right)));
                progress = angle / sweep;
            } else {
                const vect2_t line = vect2_sub(s->end, s->start);
                progress = vect2_dotprod(vect2_sub(current, s->start), line) /
                    (length * length);
            }
            if (!isfinite(progress) || progress > 1.05)
                return false;
            /* The clamped product is nonnegative; conversion rounds down. */
            begin = (unsigned)(fmax(0, fmin(1, progress)) * steps);
        }
        for (unsigned j = begin; j <= (unsigned)steps; j++) {
            const double f = j / steps, h = s->start_hdg + f * sweep;
            const vect2_t axle = s->radius ? vect2_sub(center, vect2_scmul(
                vect2_norm(hdg2dir(h), s->right), s->radius)) :
                vect2_add(s->start, vect2_scmul(vect2_sub(s->end, s->start), f));
            const vect2_t origin = vect2_sub(axle, vect2_scmul(hdg2dir(h), sc->fixed_offset));
            if (!isfinite(origin.x) || !isfinite(origin.y) ||
                (j == (unsigned)steps && vect2_dist(axle, s->end) > .25) ||
                !walker_envelope(sc, &w->entry, origin, h, clearance))
                return false;
        }
    }
    return true;
}

static bool
walker_ground_path(wing_walker_t *w, const wing_walker_anchor_t *a, int side,
    double length)
{
    const vect2_t right = vect2_norm(hdg2dir(a->heading), B_TRUE);
    const int steps = (int)ceil(length / .12);
    double previous = 0;
    for (int i = 0; i <= steps; i++) {
        const vect2_t p = vect2_add(VECT2(a->x, a->y), vect2_scmul(right,
            side * length * i / steps));
        XPLMProbeInfo_t info = {.structSize = sizeof(info)};
        if (XPLMProbeTerrainXYZ(w->probe, p.x, 0, -p.y, &info) != xplm_ProbeHitTerrain ||
            !isfinite(info.locationY) || !isfinite(info.normalX) ||
            !isfinite(info.normalY) || !isfinite(info.normalZ) || info.normalY < .5 ||
            (i && fabs(previous - info.locationY) > .25))
            return false;
        previous = info.locationY;
    }
    return true;
}

static bool
walker_observe(wing_walker_t *w, const wing_walker_scene_t *sc, vect2_t pos,
    double heading, double nose, pushback_step_t step, double dt)
{
    walker_entry_t *e = &w->entry;
    const bool active = e->phase != WALKER_IDLE;
    if (e->phase == WALKER_RETIRED || step < PB_STEP_GRABBING ||
        step > PB_STEP_STOPPING || !sc || !sc->route || !sc->outline ||
        !sc->outline->pts || !sc->tug || !sc->tug->info ||
        !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(heading) ||
        !isfinite(nose) || nose <= 0 || !isfinite(sc->fixed_offset) ||
        !isfinite(sc->max_speed) || sc->max_speed <= 0 ||
        !isfinite(sc->tug->pos.pos.x) || !isfinite(sc->tug->pos.pos.y))
        return false;
    const size_t old_count = w->route_count;
    const vect2_t axle = vect2_add(pos, vect2_scmul(hdg2dir(heading), sc->fixed_offset));
    double length;
    if (!walker_route(w, sc->route, active, &length))
        return false;
    if (!active) {
        if (!w->route_count || step == PB_STEP_STOPPING)
            return false;
        const walker_segment_t *tail = &w->route[w->route_count-1];
        const vect2_t dir = hdg2dir(tail->end_hdg);
        const vect2_t origin = vect2_sub(tail->end, vect2_scmul(dir, sc->fixed_offset));
        const double remaining = vect2_dist(axle, tail->end);
        const double available = fmin(remaining, length) / sc->max_speed - .25;
        e->length = WING_WALKER_ENTRY_METERS;
        /* At higher push speeds the tug may clear the corridor late.
         * Shorten the path by a full gait cycle, never speed up the walk. */
        if (step == PB_STEP_PUSHING && available < wing_walker_entry_seconds(e->length)) {
            e->length = 2 * WING_WALKER_STRIDE_METERS;
            if (available < wing_walker_entry_seconds(e->length))
                return false;
        }
        if (available >= wing_walker_entry_seconds(2 * e->length))
            e->length *= 2;
        if (step == w->last_check && old_count == w->route_count &&
            remaining > w->next_check)
            return false;
        w->last_check = step;
        w->next_check = remaining - 1;
        e->target = (wing_walker_anchor_t){0};
        if (!wing_walker_anchor_capture(&e->target, origin.x, origin.y,
            tail->end_hdg, nose, WING_WALKER_NOSE_CLEARANCE, WING_WALKER_CAPTAIN_OFFSET))
            return false;
    }
    double clearance[] = {INFINITY, INFINITY};
    if (!walker_envelope(sc, e, pos, heading, clearance))
        return false;
    double actual[] = {INFINITY, INFINITY};
    walker_clearance(&e->target, sc->tug->pos.pos, e->length, actual);
    for (int i = 0; i < 2; i++)
        clearance[i] = fmin(clearance[i], actual[i] - walker_tug_radius(sc->tug->info));
    if (!active) {
        if (fmax(clearance[0], clearance[1]) <= 2.5 ||
            !walker_sweep(w, sc, axle, clearance))
            return false;
        const int preferred = clearance[0] >= clearance[1] ? -1 : 1;
        for (int i = 0; i < 2; i++) {
            const int side = i ? -preferred : preferred;
            if (clearance[side > 0] > 2.5 &&
                walker_ground_path(w, &e->target, side, e->length)) {
                e->side = side;
                break;
            }
        }
        if (!e->side)
            return false;
        logMsg(BP_INFO_LOG "Wing walker approach: %s, %.1f m (step %d)",
            e->side < 0 ? "left" : "right", e->length, step);
        dt = 0;
    } else if (clearance[e->side > 0] <= 1.5) {
        return false;
    }
    const vect2_t target = vect2_add(pos, vect2_scmul(hdg2dir(heading), nose));
    do {
        const double delta = fmin(dt, .1);
        wing_walker_approach(e, &w->motion, delta, target.x, target.y);
        if (!walker_draw(w, active))
            return false;
        dt -= delta;
    } while (dt > 0);
    return true;
}

/* Final alignment can take the aircraft beyond the planned endpoint. Keep a
 * visible worker's feet planted if the old spot is still ahead of the nose,
 * within a few degrees of the signal line and the live corridor is clear. */
static bool
walker_keep_station(const wing_walker_anchor_t *target,
    const wing_walker_anchor_t *actual)
{
    const vect2_t delta = VECT2(target->x - actual->x, target->y - actual->y);
    const vect2_t dir = hdg2dir(actual->heading);
    const double along = vect2_dotprod(dir, delta);
    return actual->captured && fabs(rel_hdg(target->heading, actual->heading)) <= 5 &&
        along >= -2 && along <= 12 &&
        fabs(vect2_dotprod(vect2_norm(dir, B_TRUE), delta)) <= 3;
}

void
wing_walker_update(wing_walker_t *walker, vect2_t aircraft_pos,
    double aircraft_heading, double aircraft_nose_forward,
    pushback_step_t step, bool_t reconnecting, const wing_walker_scene_t *scene)
{
    if (walker == NULL)
        return;
    const wing_walker_signal_t signal =
        wing_walker_signal_for_step(step, reconnecting != B_FALSE);
    if (!walker->signal_initialized || signal != walker->last_signal) {
        logMsg(BP_INFO_LOG "Wing walker signal changed to %s (step %d)",
            wing_walker_signal_name(signal), step);
        walker->last_signal = signal;
        walker->signal_initialized = B_TRUE;
    }
    if (walker->instance == NULL)
        return;
    const double dt = walker_delta(walker);
    walker_entry_t *e = &walker->entry;
    if (signal == WING_WALKER_SIGNAL_HIDDEN) {
        /* Reconnection retains STOP only until the next movement starts.
         * The next approach must not inherit the previous world position. */
        if (walker->anchor.captured && step >= PB_STEP_STARTING &&
            step <= PB_STEP_STOPPING) {
            walker->anchor = (wing_walker_anchor_t){0};
            walker->signal_gaze = 0;
            walker->last_check = PB_STEP_OFF;
            walker->route_count = walker->route_remaining = 0;
            *e = (walker_entry_t){0};
            walker_hide(walker);
        }
        if (isfinite(dt) && !reconnecting && !walker->anchor.captured &&
            walker_observe(walker, scene, aircraft_pos, aircraft_heading,
                aircraft_nose_forward, step, dt))
            return;
        if (e->phase != WALKER_IDLE && e->phase != WALKER_RETIRED) {
            logMsg(BP_INFO_LOG "Wing walker approach interrupted (step %d)", step);
            *e = (walker_entry_t){.phase = WALKER_RETIRED};
        }
        walker_hide(walker);
        return;
    }
    if (!walker->anchor.captured) {
        /* A cancelled approach is not a first appearance. Never respawn at
         * a different position one frame after losing the walking corridor. */
        if (e->phase == WALKER_RETIRED && !reconnecting)
            return;
        const bool appeared = e->phase >= WALKER_APPROACH && e->phase <= WALKER_WATCH;
        wing_walker_anchor_capture(&walker->anchor, aircraft_pos.x,
            aircraft_pos.y, aircraft_heading, aircraft_nose_forward,
            WING_WALKER_NOSE_CLEARANCE, WING_WALKER_CAPTAIN_OFFSET);
        if (appeared &&
            !reconnecting && step == PB_STEP_STOPPED && isfinite(dt) && scene &&
            walker_keep_station(&e->target, &walker->anchor) &&
            walker_observe(walker, scene, aircraft_pos, aircraft_heading,
                aircraft_nose_forward, PB_STEP_STOPPING, 0)) {
            logMsg(BP_INFO_LOG "Wing walker retained station (stop offset %.2f m)",
                hypot(e->target.x - walker->anchor.x, e->target.y - walker->anchor.y));
            walker->anchor = e->target;
            walker->signal_gaze = e->gaze;
            /* A stop during entry starts the STOP gesture immediately. Turn
             * in place from the last rendered pose instead of sliding. */
            const vect2_t right = vect2_norm(hdg2dir(e->target.heading), B_TRUE);
            const double remaining = e->side * (e->length - e->distance);
            walker->anchor.x += right.x * remaining;
            walker->anchor.y += right.y * remaining;
            walker->motion.stride = 0;
            walker->motion.turn = e->side + walker->motion.turn;
        } else if (appeared) {
            logMsg(BP_INFO_LOG "Wing walker station rejected (phase %d, step %d)",
                e->phase, step);
            *e = (walker_entry_t){.phase = WALKER_RETIRED};
            walker->anchor = (wing_walker_anchor_t){0};
            walker_hide(walker);
            return;
        } else {
            logMsg(BP_INFO_LOG "Wing walker signal only (phase %d, step %d)",
                e->phase, step);
        }
        *e = (walker_entry_t){.phase = WALKER_RETIRED};
    }
    if (!isfinite(dt) || !walker->anchor.captured) {
        walker_hide(walker);
        return;
    }
    wing_walker_gesture(&walker->motion, signal, dt);
    const double turn = walker->motion.turn;
    walker->motion.turn -= copysign(fmin(fabs(turn), dt / .65), turn);
    walker->signal_gaze *= exp(-dt / .18);
    walker_draw(walker, false);
}

enum { EXIT_LEFT = 1, EXIT_RIGHT = 2 };

static int
walker_departure_paths(const wing_walker_anchor_t *anchor, const tug_t *tug,
    double length)
{
    if (tug == NULL || !isfinite(tug->pos.pos.x) || !isfinite(tug->pos.pos.y))
        return (0);
    const double radius = walker_tug_radius(tug->info);
    if (radius == 0 || !isfinite(tug->veh.fixed_z_off))
        return (0);

    double clearance[] = {INFINITY, INFINITY};
    vect2_t previous = tug->pos.pos;
    walker_clearance(anchor, previous, length, clearance);
    unsigned budget = 2048;
    const double offset = tug->veh.use_rear_pos ? fabs(tug->veh.fixed_z_off) : 0;
    for (const seg_t *seg = list_head(&tug->segs); seg != NULL;
        seg = list_next(&tug->segs, seg)) {
        if (!isfinite(seg->start_pos.x) || !isfinite(seg->start_pos.y) ||
            !isfinite(seg->end_pos.x) || !isfinite(seg->end_pos.y) ||
            !isfinite(seg->start_hdg) || !isfinite(seg->end_hdg) ||
            vect2_dist(previous, seg->start_pos) > 0.25 + offset)
            return (0);
        const bool turn = seg->type == SEG_TYPE_TURN;
        if (!turn && seg->type != SEG_TYPE_STRAIGHT)
            return (0);
        double sweep = 0;
        double travel = vect2_dist(seg->start_pos, seg->end_pos);
        vect2_t center = seg->start_pos;
        if (turn) {
            const double r = seg->turn.r;
            if (!isfinite(r) || r <= 0)
                return (0);
            const bool clockwise = seg->turn.right != seg->backward;
            sweep = clockwise ? normalize_hdg(seg->end_hdg - seg->start_hdg) :
                -normalize_hdg(seg->start_hdg - seg->end_hdg);
            travel = r * fabs(DEG2RAD(sweep));
            center = vect2_add(center, vect2_scmul(
                vect2_norm(hdg2dir(seg->start_hdg), seg->turn.right), r));
        }
        if (!isfinite(travel) || travel > budget * 0.25)
            return (0);
        const unsigned steps = (unsigned)fmax(1, ceil(travel / 0.25));
        if (steps > budget)
            return (0);
        budget -= steps;
        walker_clearance(anchor, seg->start_pos, length, clearance);
        for (unsigned i = 1; i <= steps; i++) {
            const double f = (double)i / steps;
            const vect2_t p = turn ? vect2_sub(center, vect2_scmul(
                vect2_norm(hdg2dir(seg->start_hdg + f * sweep),
                    seg->turn.right), seg->turn.r)) :
                vect2_add(seg->start_pos, vect2_scmul(
                    vect2_sub(seg->end_pos, seg->start_pos), f));
            if (!isfinite(p.x) || !isfinite(p.y))
                return (0);
            walker_clearance(anchor, p, length, clearance);
            previous = p;
        }
        if (vect2_dist(previous, seg->end_pos) > 0.25)
            return (0);
    }
    /* A sample is at most 0.125 m from any point along a sampled arc. */
    const double required = radius + offset + 1.0 + 0.5 + 0.125;
    if (budget == 2048)
        return (0);
    return (clearance[0] > required ? EXIT_LEFT : 0) |
        (clearance[1] > required ? EXIT_RIGHT : 0);
}

static void
walker_plan_exit(wing_walker_t *w, const tug_t *tug, bool_t tug_right)
{
    const double length[] = {WING_WALKER_EXIT_METERS, WING_WALKER_ENTRY_METERS};
    int paths[] = {-1, -1};
    /* Prefer the side announced by the crew. Never walk through a returning
     * vehicle or over a known discontinuity just to reach that side. */
    const int preferred = tug_right ? 1 : -1;
    for (int i = 0; i < 2; i++) {
        const int side = i ? -preferred : preferred;
        for (int j = 0; j < 2; j++) {
            if (paths[j] < 0)
                paths[j] = walker_departure_paths(&w->anchor, tug, length[j]);
            if ((paths[j] & (side > 0 ? EXIT_RIGHT : EXIT_LEFT)) &&
                walker_ground_path(w, &w->anchor, side, length[j])) {
                w->motion.exit_length = length[j];
                w->motion.side = side;
                w->can_park = true;
                return;
            }
        }
    }
    /* Finish CLEAR in place, but never leave a stationary instance on an
     * obstructed or unknown return path just because the camera sees it. */
    w->can_park = walker_departure_paths(&w->anchor, tug, 0) != 0;
}

void
wing_walker_cancel_departure(void)
{
    wing_walker_free(departing);
    departing = NULL;
}

/* A wide cockpit view can still include the end of the walk. Leave the
 * stationary instance in place until the camera turns away or we taxi on.
 * The camera may affect retirement, never the walk direction or timing. */
static bool
walker_in_view(const wing_walker_t *w)
{
    if (!view_x || !view_z || !view_heading || !view_fov)
        return false;
    const double hdg = XPLMGetDataf(view_heading), fov = XPLMGetDataf(view_fov);
    const vect2_t right = vect2_norm(hdg2dir(w->anchor.heading), B_TRUE);
    const vect2_t d = vect2_add(VECT2(w->anchor.x - XPLMGetDataf(view_x),
        w->anchor.y + XPLMGetDataf(view_z)), vect2_scmul(right,
        w->motion.side * w->motion.distance));
    if (!isfinite(d.x) || !isfinite(d.y) || !isfinite(hdg) ||
        !isfinite(fov) || fov <= 0 || fov >= 180)
        return false;
    const double range = vect2_abs(d);
    return range < 150 && (range < 2 ||
        fabs(rel_hdg(normalize_hdg(hdg), dir2hdg(d))) <= fov / 2 + 5);
}

static float
walker_departure_tick(float elapsed, float elapsed_loop, int counter,
    void *refcon)
{
    UNUSED(elapsed);
    UNUSED(elapsed_loop);
    UNUSED(counter);
    UNUSED(refcon);
    if (departing == NULL)
        return (0);
    if (departing->parked)
        goto retire;
    double dt = walker_delta(departing);
    if (!isfinite(dt))
        goto done;
    /* Sample the ground every 12 cm at most, even on a slow frame. */
    do {
        const double step = fmin(dt, 0.1);
        if (!wing_walker_walk(&departing->motion, step))
            goto retire;
        if (!walker_draw(departing, true))
            goto done;
        dt -= step;
    } while (dt > 0);
    return (-1);
retire:
    if (departing->can_park && walker_in_view(departing)) {
        departing->parked = true;
        return (.25f);
    }
done:
    logMsg(BP_INFO_LOG "Wing walker removed after %.2f m", departing->motion.distance);
    wing_walker_cancel_departure();
    return (0);
}

void
wing_walker_depart(wing_walker_t **owner, const tug_t *tug, bool_t tug_right)
{
    wing_walker_cancel_departure();
    wing_walker_t *walker = *owner;
    *owner = NULL;
    if (walker == NULL)
        return;
    if (departure_loop == NULL || !walker->clear_sent || !walker->anchor.captured ||
        walker->instance == NULL || walker->load_in_progress) {
        wing_walker_free(walker);
        return;
    }
    wing_walker_motion_t *m = &walker->motion;
    walker_plan_exit(walker, tug, tug_right);
    logMsg(BP_INFO_LOG "Wing walker departure: %s, %.1f m (tug %s)",
        !m->side ? "stationary" : m->side < 0 ? "left" : "right",
        m->side ? m->exit_length : 0, tug_right ? "right" : "left");
    walker->signal_gaze = 0;
    departing = walker;
    XPLMScheduleFlightLoop(departure_loop, -1, 1);
}

void
wing_walker_init(void)
{
    sim_time = XPLMFindDataRef("sim/time/total_running_time_sec");
    sim_paused = XPLMFindDataRef("sim/time/paused");
    view_x = XPLMFindDataRef("sim/graphics/view/view_x");
    view_z = XPLMFindDataRef("sim/graphics/view/view_z");
    view_heading = XPLMFindDataRef("sim/graphics/view/view_heading");
    view_fov = XPLMFindDataRef("sim/graphics/view/field_of_view_deg");
    XPLMCreateFlightLoop_t loop = {
        .structSize = sizeof(loop),
        .phase = xplm_FlightLoop_Phase_BeforeFlightModel,
        .callbackFunc = walker_departure_tick
    };
    if (departure_loop == NULL)
        departure_loop = XPLMCreateFlightLoop(&loop);
}

void
wing_walker_shutdown(void)
{
    wing_walker_cancel_departure();
    if (departure_loop != NULL) {
        XPLMDestroyFlightLoop(departure_loop);
        departure_loop = NULL;
    }
    /* On plugin unload the SDK drops undelivered loads, not our refcons. */
    while (pending != NULL) {
        wing_walker_t *walker = pending;
        pending = walker->pending_next;
        wing_walker_destroy_storage(walker);
    }
    sim_time = sim_paused = NULL;
    view_x = view_z = view_heading = view_fov = NULL;
}

/* P5 include/diagnostic adaptation by wahltho (2026). */
