#include <assert.h>
#include <stdio.h>
#include "wing_walker.c"
#include "clear_signal_gate.h"

static int handles[6], probes, objects, instances, scheduled, paused;
static float clock_sec, ground;
static float camera[4];
static bool ridge;
static bool narrow;
static double obstacle_x = INFINITY;
static double second_obstacle_x = INFINITY;
static XPLMDrawInfo_t pose;
static float data[5];
static XPLMFlightLoop_f tick;
static XPLMObjectLoaded_f loaded;
static void *context;

void log_impl(const char *file, int line, const char *fmt, ...)
{
    (void)file; (void)line; (void)fmt;
}

XPLMDataRef XPLMFindDataRef(const char *name)
{
    if (!strcmp(name, "sim/graphics/view/view_x")) return &camera[0];
    if (!strcmp(name, "sim/graphics/view/view_z")) return &camera[1];
    if (!strcmp(name, "sim/graphics/view/view_heading")) return &camera[2];
    if (!strcmp(name, "sim/graphics/view/field_of_view_deg")) return &camera[3];
    return &handles[strcmp(name, "sim/time/paused") == 0];
}
int XPLMGetDatai(XPLMDataRef ref) { assert(ref == &handles[1]); return paused; }
float XPLMGetDataf(XPLMDataRef ref)
{
    if (ref == handles) return clock_sec;
    for (int i = 0; i < 4; i++)
        if (ref == &camera[i]) return camera[i];
    abort();
}
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *params)
{
    tick = params->callbackFunc;
    return &handles[2];
}
void XPLMDestroyFlightLoop(XPLMFlightLoopID id)
{
    assert(id == &handles[2]);
    tick = NULL;
}
void XPLMScheduleFlightLoop(XPLMFlightLoopID id, float interval, int relative)
{
    assert(id == &handles[2] && interval == -1 && relative);
    scheduled++;
}
XPLMProbeRef XPLMCreateProbe(XPLMProbeType type)
{
    assert(type == xplm_ProbeY);
    probes++;
    return &handles[3];
}
void XPLMDestroyProbe(XPLMProbeRef probe)
{
    assert(probe == &handles[3] && probes-- > 0);
}
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef probe, float x, float y,
    float z, XPLMProbeInfo_t *info)
{
    assert(probe == &handles[3] && isfinite(x) && y == 0 && isfinite(z));
    info->normalY = 1;
    info->locationY = ground + (ridge && x > -1.35f && x < -1.15f ? 1 : 0);
    if (fabs(x - obstacle_x) < .15 || fabs(x - second_obstacle_x) < .15)
        info->locationY += 1;
    if (narrow && fabs(x + 1.5) > .5)
        info->locationY += 1;
    return xplm_ProbeHitTerrain;
}
void XPLMLoadObjectAsync(const char *path, XPLMObjectLoaded_f callback, void *arg)
{
    assert(path);
    loaded = callback;
    context = arg;
}
static void finish_load(void)
{
    objects++;
    loaded(&handles[4], context);
}
void XPLMUnloadObject(XPLMObjectRef object)
{
    assert(object == &handles[4] && objects-- > 0 && !instances);
}
XPLMInstanceRef XPLMCreateInstance(XPLMObjectRef obj, const char **refs)
{
    assert(obj == &handles[4] && !refs[5]);
    assert(!strcmp(refs[0], WING_WALKER_SIGNAL_DATAREF));
    assert(!strcmp(refs[1], WING_WALKER_GESTURE_DATAREF));
    assert(!strcmp(refs[2], WING_WALKER_TURN_DATAREF));
    assert(!strcmp(refs[3], WING_WALKER_STRIDE_DATAREF));
    assert(!strcmp(refs[4], WING_WALKER_GAZE_DATAREF));
    instances++;
    return &handles[5];
}
void XPLMDestroyInstance(XPLMInstanceRef instance)
{
    assert(instance == &handles[5] && instances-- == 1);
}
void XPLMInstanceSetPosition(XPLMInstanceRef instance, const XPLMDrawInfo_t *p,
    const float *values)
{
    assert(instance == &handles[5] && instances);
    pose = *p;
    memcpy(data, values, sizeof(data));
}
static wing_walker_t *begin_walk_after(tug_t *tug, int clear_frames)
{
    wing_walker_t *owner = wing_walker_alloc("walker.obj");
    finish_load();
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_MOVING2CLEAR, B_FALSE, NULL);
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_CLEAR_SIGNAL, B_FALSE, NULL);
    assert(data[0] == 3 && data[1] == 1);
    for (int i = 0; i < clear_frames; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_CLEAR_SIGNAL,
            B_FALSE, NULL);
    }
    if (clear_frames >= 10)
        assert(data[1] == 2);
    wing_walker_depart(&owner, tug, B_TRUE);
    assert(!owner && departing && instances == 1);
    return departing;
}
static wing_walker_t *begin_walk(tug_t *tug)
{
    return begin_walk_after(tug, 0);
}
static float frame(void)
{
    clock_sec += .05f;
    return tick(0, 0, 0, NULL);
}
static void check_clear_duration(tug_t *tug, int clear_frames)
{
    wing_walker_t *walker = begin_walk_after(tug, clear_frames);
    assert(walker->motion.side == 1);
    assert(frame() == -1 && instances == 1);
    assert(walker->motion.departure_time <= .051);
    assert(data[2] == 0 && data[3] == 0);
    if (clear_frames >= 20)
        assert(data[1] > 2 && data[1] < 3);
    bool walked = false;
    for (int i = 0; i < 600 && frame() != 0; i++)
        walked |= data[3] > 0;
    assert(walked && !departing && !instances && !objects);
    assert(fabs(pose.x - 28.5) < .001);
    clock_sec = 0;
}
static void check_routes(tug_t *tug, seg_t *seg)
{
    const wing_walker_anchor_t anchor = {.captured = true, .y = 24};
    seg->end_pos = VECT2(0, 20);
    assert(walker_departure_paths(&anchor, tug, 30) == 0);
    seg->end_pos = VECT2(0, 10);
    assert(walker_departure_paths(&anchor, tug, 30) == (EXIT_LEFT | EXIT_RIGHT));
    seg->end_pos = VECT2(25, 24);
    assert(walker_departure_paths(&anchor, tug, 30) == EXIT_LEFT);
    seg->end_pos = VECT2(-25, 24);
    assert(walker_departure_paths(&anchor, tug, 30) == EXIT_RIGHT);
    seg->type = SEG_TYPE_TURN;
    seg->turn.r = 10;
    seg->turn.right = true;
    seg->end_hdg = 90;
    seg->end_pos = VECT2(10, 10);
    assert(walker_departure_paths(&anchor, tug, 30) == (EXIT_LEFT | EXIT_RIGHT));
    seg->backward = true;
    seg->end_hdg = 270;
    seg->end_pos = VECT2(10, -10);
    assert(walker_departure_paths(&anchor, tug, 30) == (EXIT_LEFT | EXIT_RIGHT));
    seg->end_pos = VECT2(0, 1);
    assert(walker_departure_paths(&anchor, tug, 30) == 0);
    seg->end_pos = VECT2(10, -10);
    tug->info->tug = "unknown.obj";
    assert(walker_departure_paths(&anchor, tug, 30) == 0);
}

static void check_approach(bool fast, bool classic, double speed, int preferred,
    bool block_long_exit)
{
    vect2_t points[] = {{2, -5}, {18, 8}, {1, 21}};
    acf_outline_t outline = {.pts = points, .num_pts = 3};
    tug_info_t info = {.tug = "AST-3F.obj", .apch_dist = 4};
    tug_t tug = {.info = &info, .pos.pos = VECT2(0, 7)};
    seg_t seg = {.type = SEG_TYPE_STRAIGHT, .backward = B_TRUE, .len = 8,
        .start_pos = VECT2(0, -2), .end_pos = VECT2(0, -10)};
    list_t route;
    list_create(&route, sizeof(seg), offsetof(seg_t, node));
    list_create(&tug.segs, sizeof(seg), offsetof(seg_t, node));
    list_insert_tail(&route, &seg);
    wing_walker_scene_t scene = {.route = &route, .outline = &outline,
        .tug = &tug, .fixed_offset = -2, .nosewheel_forward = 3, .max_speed = speed};
    wing_walker_t *owner = wing_walker_alloc("walker.obj");
    finish_load();
    clock_sec = 0;
    const int scheduled_before = scheduled;
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_GRABBING, B_FALSE, &scene);
    assert(data[0] == 2 && data[1] == 3 && !owner->anchor.captured);
    const double length = speed == 1 ? 7.2 : 3.6;
    assert(fabs(pose.x + 1.5 + length) < .001 && fabs(pose.z + 24.432) < .001);
    assert(pose.heading == 90 && scheduled == scheduled_before);
    bool walked = false, pivoted = false;
    for (int i = 1; i <= 160; i++) {
        const double y = -8 * i / 160.;
        clock_sec += .05f;
        tug.pos.pos.y = y + 7;
        wing_walker_update(owner, VECT2(0, y), 0, 5, PB_STEP_PUSHING, B_FALSE, &scene);
        assert(data[0] == 2 && data[1] == 3 && !owner->clear_sent);
        assert(data[2] == 0 || data[3] == 0);
        walked |= data[3] > 0;
        pivoted |= data[2] != 0;
    }
    assert(walked && pivoted && owner->entry.phase == WALKER_WATCH);
    assert(pose.heading == 180 && data[4] < 0 && fabs(pose.x + 1.5) < .001);
    assert(list_count(&route) == 1 && scheduled == scheduled_before);
    list_remove(&route, &seg);
    wing_walker_update(owner, VECT2(0, -8), 0, 5, PB_STEP_STOPPING, B_FALSE, &scene);
    assert(owner->entry.phase == WALKER_WATCH);
    wing_walker_update(owner, VECT2(0, -8), 0, 5, PB_STEP_STOPPED, B_FALSE, &scene);
    assert(data[0] == 1 && data[1] == 3 && data[4] < 0 && pose.heading == 180);
    assert(fabs(pose.x + 1.5) < .001 && fabs(pose.z + 24.432) < .001);
    for (int i = 0; i < 30; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, VECT2(0, -8), 0, 5, PB_STEP_STOPPED, B_FALSE, &scene);
        assert(data[1] >= 3 || data[1] == 0);
    }
    assert(data[1] == 0 && fabs(data[4]) < .01);
    wing_walker_update(owner, VECT2(0, -8), 0, 5, PB_STEP_MOVING2CLEAR, B_FALSE, NULL);
    bp_clear_signal_gate_t gate = {.displayed = true, .acknowledged = classic};
    const int frames = fast ? 1 : (int)(BP_CLEAR_SIGNAL_MIN_SECONDS * 20);
    for (int i = 0; i <= frames; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, VECT2(0, -8), 0, 5, PB_STEP_CLEAR_SIGNAL, B_FALSE, NULL);
        if (!classic && i == 1)
            assert(bp_clear_signal_acknowledge(&gate, true));
        if (i > 0)
            assert(bp_clear_signal_can_depart_after(&gate, i / 20., fast ? 0 :
                BP_CLEAR_SIGNAL_MIN_SECONDS) == (i == frames));
    }
    assert(scheduled == scheduled_before && owner->clear_sent);
    seg = (seg_t){.type = SEG_TYPE_STRAIGHT, .start_pos = tug.pos.pos,
        .end_pos = VECT2(20, -1), .start_hdg = 90, .end_hdg = 90};
    list_insert_tail(&tug.segs, &seg);
    // Block only the far end of the preferred corridor, leaving 3.6 m clear.
    if (block_long_exit)
        obstacle_x = -1.5 + preferred * 15;
    wing_walker_depart(&owner, &tug, preferred > 0);
    assert(!owner && scheduled == scheduled_before + 1);
    const int side = block_long_exit ? -preferred : preferred;
    assert(departing->motion.side == side);
    assert(departing->motion.exit_length == WING_WALKER_EXIT_METERS);
    for (int i = 0; i < 600 && frame() != 0; i++) {}
    assert(!departing && fabs(pose.x - (-1.5 + side * 30)) < .001);
    assert(pose.heading == (side > 0 ? 90 : 270));
    obstacle_x = INFINITY;
    list_remove(&tug.segs, &seg);
    list_destroy(&tug.segs);
    list_destroy(&route);
    clock_sec = 0;
}

/* EFIV stand 7. One-second aircraft samples relative to the stand; interpolate
 * the visual frames. Tug poses and the return polyline are test geometry,
 * not a recording of the tug or a replay of the driving controller. */
static void check_efiv(int mirror, bool fast, bool classic, bool on_target,
    FILE *replay, double factor)
{
    static const double samples[][3] = {
        {-16.119, -65.590, 334.350}, {-15.637, -66.581, 333.165},
        {-15.146, -67.550, 332.008}, {-14.633, -68.501, 330.878},
        {-14.099, -69.443, 329.777}, {-13.527, -70.400, 328.682},
        {-12.926, -71.367, 327.598}, {-12.329, -72.289, 326.567},
        {-11.714, -73.201, 325.524}, {-11.086, -74.108, 324.474},
        {-10.456, -74.976, 323.426}, {-9.784, -75.865, 322.291},
        {-9.105, -76.721, 321.155}, {-8.487, -77.463, 320.134},
        {-7.967, -78.059, 319.290}, {-7.540, -78.532, 318.607},
        {-7.126, -78.981, 318.060}, {-6.719, -79.408, 317.696},
        {-6.324, -79.812, 317.435}, {-5.902, -80.238, 317.229},
        {-5.476, -80.666, 317.075}, {-5.046, -81.092, 316.920},
        {-4.639, -81.495, 316.820}, {-4.229, -81.901, 316.706},
        {-3.803, -82.318, 316.609}, {-3.382, -82.745, 316.596},
        {-2.969, -83.154, 316.653}, {-2.563, -83.563, 316.687},
        {-2.161, -83.972, 316.693}, {-1.821, -84.312, 316.686},
        {-1.606, -84.516, 316.659}, {-1.498, -84.607, 316.624},
        {-1.489, -84.595, 316.581}, {-1.480, -84.588, 316.531},
        {-1.470, -84.577, 316.477}
    };
    const double nose = 18.2118;
    vect2_t points[] = {{2, -nose}, {18, 8}, {1, 21}};
    acf_outline_t outline = {.pts = points, .num_pts = 3};
    tug_info_t info = {.tug = "tevy-towbar-animated.obj", .lift_type = LIFT_TOWBAR,
        .rear_z = -1.7, .apch_dist = 11.5, .lift_wall_z = -7.78,
        .bar = {.hitch_z = -3.30, .hitch_h = .5861, .pin_z = 4.47993,
            .pin_y = -.220038, .min_pitch = -1, .max_pitch = 12, .max_yaw = 60}};
    tug_t tug = {.info = &info};
    seg_t turn = {.type = SEG_TYPE_TURN, .backward = B_TRUE,
        .start_pos = VECT2(-6.64417 * mirror, -7.23382),
        .end_pos = VECT2(-6.77165 * mirror, -79.25699),
        .start_hdg = normalize_hdg(42.6 * mirror), .end_hdg = normalize_hdg(317.6 * mirror),
        .turn = {.r = 53.26, .right = mirror == 1}};
    list_t route;
    list_create(&route, sizeof(turn), offsetof(seg_t, node));
    list_create(&tug.segs, sizeof(turn), offsetof(seg_t, node));
    list_insert_tail(&route, &turn);
    wing_walker_scene_t scene = {.route = &route, .outline = &outline, .tug = &tug,
        .fixed_offset = -1.43260658, .nosewheel_forward = 14.3042641,
        .tire_radius = .34747, .max_speed = 1.11 * factor};
    wing_walker_t *owner = wing_walker_alloc("walker.obj");
    finish_load();
    clock_sec = 0;
    const int before = scheduled;
    wing_walker_update(owner, VECT2(0, 0), 0, nose, PB_STEP_TUG_LOAD, B_FALSE, NULL);
    clock_sec += 1; /* Loading hitch before the entry window. */
    bool walking = false, watching = false;
    vect2_t pos = ZERO_VECT2;
    double heading = 0;
    const int seconds = on_target ? 14 : 34;
    /* Optional stream from towbar_finish_test.c: measured main axle pose
     * and both observed joint angles, including jitter and offset cases. */
    if (replay) {
        double row[13], step;
        bool first = true;
        for (;;) {
            assert(fread(&step, sizeof(step), 1, replay) == 1);
            if (step == PB_STEP_STOPPED) {
                assert(!list_head(&route) && !first);
                break;
            }
            assert(step == PB_STEP_PUSHING || step == PB_STEP_STOPPING);
            assert(fread(row, sizeof(row), 1, replay) == 1);
            assert(row[0] == first);
            if (first)
                assert(row[1] * mirror < 0);
            first = false;
            if (row[2] > -55)
                continue;
            heading = normalize_hdg(BP_BAR_DEG(row[3]));
            pos = vect2_sub(VECT2(row[1], row[2]), vect2_scmul(hdg2dir(heading),
                scene.fixed_offset));
            const double bar = heading + BP_BAR_DEG(row[4]);
            const vect2_t pin = vect2_add(pos, vect2_scmul(hdg2dir(heading),
                scene.nosewheel_forward));
            const vect2_t hitch = vect2_add(pin, vect2_scmul(hdg2dir(bar), 4.478979));
            tug.pos.pos = vect2_add(hitch, vect2_scmul(hdg2dir(bar + BP_BAR_DEG(row[5])), 3.3));
            clock_sec += row[12];
            if (step == PB_STEP_STOPPING && list_head(&route)) {
                assert(walking && watching);
                list_remove(&route, &turn);
            }
            assert((step == PB_STEP_PUSHING) == (list_head(&route) != NULL));
            wing_walker_update(owner, pos, heading, nose, (pushback_step_t)step, B_FALSE, &scene);
            if (walking)
                assert(data[0] == 2);
            walking |= owner->entry.phase == WALKER_APPROACH && data[3] > 0;
            watching |= owner->entry.phase == WALKER_WATCH;
        }
    }
    for (int i = 0; !replay && i < seconds * 20; i++) {
        const double *a = samples[i / 20], *b = samples[i / 20 + 1];
        const double f = (i % 20 + 1) / 20.;
        pos = VECT2(mirror * (a[0] + f * (b[0] - a[0])), a[1] + f * (b[1] - a[1]));
        heading = normalize_hdg(mirror * (a[2] + f * (b[2] - a[2])));
        tug.pos.pos = vect2_add(pos, vect2_scmul(hdg2dir(heading), 22.08));
        if (i == 14 * 20)
            list_remove(&route, &turn);
        clock_sec += (float)(.05 / factor);
        wing_walker_update(owner, pos, heading, nose, list_head(&route) ?
            PB_STEP_PUSHING : PB_STEP_STOPPING, B_FALSE, &scene);
        if (walking)
            assert(data[0] == 2);
        walking |= owner->entry.phase == WALKER_APPROACH && data[3] > 0;
        watching |= owner->entry.phase == WALKER_WATCH;
    }
    if (!walking || !watching)
        fprintf(stderr, "EFIV %.1fx mirror %d: walking %d watching %d phase %d "
            "last range %.2f m, entry %.2f m, elapsed %.2f s\n",
            factor, mirror, walking, watching, owner->entry.phase, owner->next_check + 1,
            owner->entry.length, owner->entry.time);
    assert(walking && watching && scheduled == before);
    if (!replay && factor == 2)
        assert(owner->entry.length == 2 * WING_WALKER_STRIDE_METERS);
    const XPLMDrawInfo_t station = pose;
    if (!replay && on_target) {
        list_remove(&route, &turn);
        heading = turn.end_hdg;
        pos = vect2_sub(turn.end_pos, vect2_scmul(hdg2dir(heading), scene.fixed_offset));
        tug.pos.pos = vect2_add(pos, vect2_scmul(hdg2dir(heading), 22.08));
    }
    for (int i = 0; i < 21; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, pos, heading, nose, PB_STEP_STOPPED, B_FALSE, &scene);
        assert(data[0] == 1 && pose.x == station.x && pose.z == station.z);
        assert(fabs(rel_hdg(station.heading, pose.heading)) < .01);
    }
    assert(data[1] == 0);
    for (int i = 0; i < 10; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, pos, heading, nose, PB_STEP_MOVING2CLEAR, B_FALSE, NULL);
    }
    bp_clear_signal_gate_t gate = {.displayed = true, .acknowledged = classic};
    for (int i = 0; i <= 20 * BP_CLEAR_SIGNAL_MIN_SECONDS; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, pos, heading, nose, PB_STEP_CLEAR_SIGNAL, B_FALSE, NULL);
        if (!classic && !i) assert(bp_clear_signal_acknowledge(&gate, true));
        if (i > 0 && bp_clear_signal_can_depart_after(&gate, i / 20.,
            fast ? 0 : BP_CLEAR_SIGNAL_MIN_SECONDS)) break;
    }
    assert(owner->clear_sent && scheduled == before);
    const vect2_t right = vect2_norm(hdg2dir(heading), B_TRUE);
    /* Sample the bend before the return straight, rather than a chord
     * that would cut across the worker's exit corridor. */
    const vect2_t returns[][5] = {
        {{-3.36,-45.90}, {-.03,-44.37}, {1.52,-39.52}, {.34,-22.42}, {0,0}},
        {{-8.87,-39.49}, {-5.51,-38.02}, {-3.76,-33.12}, {-2.23,-15.91}, {0,0}}
    };
    seg_t back[4] = {0};
    for (int i = 0; i < 4; i++) {
        seg_t *s = &back[i];
        s->type = SEG_TYPE_STRAIGHT;
        s->start_pos = returns[on_target][i];
        s->end_pos = returns[on_target][i+1];
        s->start_pos.x *= mirror;
        s->end_pos.x *= mirror;
        s->start_hdg = s->end_hdg = dir2hdg(vect2_sub(s->end_pos, s->start_pos));
        list_insert_tail(&tug.segs, s);
    }
    tug.pos.pos = back[0].start_pos;
    wing_walker_depart(&owner, &tug, mirror == 1);
    assert(!owner && departing && scheduled == before + 1);
    assert(departing->motion.side == mirror && departing->motion.exit_length == 30);
    for (int i = 0; i < 4; i++)
        list_remove(&tug.segs, &back[i]);
    list_destroy(&tug.segs);
    list_destroy(&route);
    camera[0] = pos.x + hdg2dir(heading).x * 16;
    camera[1] = -pos.y - hdg2dir(heading).y * 16;
    camera[2] = heading;
    camera[3] = 120;
    bool saw_clear = data[0] == 3 && data[1] == 2;
    for (int i = 0; i < 600 && !departing->parked; i++) {
        const XPLMDrawInfo_t prev = pose;
        assert(frame() != 0 && departing);
        saw_clear |= data[0] == 3 && data[1] == 2;
        const vect2_t move = VECT2(pose.x - prev.x, prev.z - pose.z);
        if (vect2_abs(move) > .0001) {
            assert(saw_clear && vect2_dotprod(move, right) * mirror > 0);
            assert(vect2_dotprod(move, hdg2dir(pose.heading)) > .99 * vect2_abs(move));
        }
    }
    assert(departing && departing->parked && instances == 1);
    assert(fabs(hypot(pose.x - station.x, pose.z - station.z) - 30) < .001);
    assert(frame() > 0 && instances == 1);
    camera[2] += 180;
    assert(frame() == 0 && !departing && !instances && !probes && !objects);
    memset(camera, 0, sizeof(camera));
    clock_sec = 0;
}

static void check_late_entry(void)
{
    vect2_t points[] = {{2, -5}, {18, 8}, {1, 21}};
    acf_outline_t outline = {.pts = points, .num_pts = 3};
    tug_info_t info = {.tug = "tevy-towbar-animated.obj", .lift_type = LIFT_TOWBAR,
        .rear_z = -1, .bar = {.hitch_z = -2.6, .hitch_h = .5, .pin_z = 4.5,
            .min_pitch = -15, .max_pitch = 15, .max_yaw = 60}};
    tug_t tug = {.info = &info, .pos.pos = VECT2(0, 10)};
    seg_t seg = {.type = SEG_TYPE_STRAIGHT, .backward = B_TRUE, .len = 30,
        .start_pos = VECT2(0, 0), .end_pos = VECT2(0, -30)};
    list_t route;
    list_create(&route, sizeof(seg), offsetof(seg_t, node));
    list_insert_tail(&route, &seg);
    wing_walker_scene_t scene = {.route = &route, .outline = &outline,
        .tug = &tug, .nosewheel_forward = 3, .max_speed = 2};
    wing_walker_t *owner = wing_walker_alloc("walker.obj");
    finish_load();
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_GRABBING, B_FALSE, &scene);
    assert(!data[0] && owner->entry.phase == WALKER_IDLE);
    tug.pos.pos.y = -10;
    clock_sec += .05f;
    wing_walker_update(owner, VECT2(0, -20), 0, 5, PB_STEP_PUSHING, B_FALSE, &scene);
    assert(data[0] == 2 && owner->entry.phase == WALKER_APPROACH);
    paused = 1;
    clock_sec += .25f;
    wing_walker_update(owner, VECT2(0, -20), 0, 5, PB_STEP_PUSHING, B_FALSE, &scene);
    assert(owner->entry.time == 0);
    paused = 0;
    const XPLMDrawInfo_t paused_pose = pose;
    clock_sec += .05f;
    wing_walker_update(owner, VECT2(0, -30), 0, 5, PB_STEP_STOPPED, B_FALSE, &scene);
    assert(data[0] == 1 && pose.heading == paused_pose.heading);
    for (int i = 0; i < 20; i++) {
        clock_sec += .05f;
        wing_walker_update(owner, VECT2(0, -30), 0, 5, PB_STEP_STOPPED, B_FALSE, &scene);
        assert(data[0] == 1 && pose.x == paused_pose.x && pose.z == paused_pose.z);
    }
    assert(data[1] == 0 && pose.heading == 180);
    wing_walker_free(owner);
    for (int i = 0; i < 5; i++) {
        owner = wing_walker_alloc("walker.obj");
        finish_load();
        clock_sec = 0;
        tug.pos.pos = VECT2(0, -10);
        wing_walker_update(owner, VECT2(0, -20), 0, 5, PB_STEP_PUSHING, B_FALSE, &scene);
        assert(data[0] == 2);
        clock_sec = i == 0 ? 1 : .05f;
        if (i == 1)
            tug.pos.pos = VECT2(-1.5, 2.432);
        if (i == 2)
            seg.end_pos.y = -29;
        wing_walker_update(owner, VECT2(0, -20), 0, 5,
            i == 4 ? PB_STEP_GRABBING : PB_STEP_PUSHING, i == 4,
            i == 3 ? NULL : &scene);
        assert(!data[0] && !data[4] && owner->entry.phase == WALKER_RETIRED);
        if (i == 4) {
            clock_sec += .05f;
            wing_walker_update(owner, VECT2(0, -20), 0, 5, PB_STEP_CONNECTED, B_TRUE, NULL);
            assert(data[0] == 1 && pose.heading == 180);
            wing_walker_update(owner, VECT2(0, -20), 0, 5, PB_STEP_STARTING, B_TRUE, NULL);
            assert(!data[0] && !owner->anchor.captured);
            wing_walker_update(owner, VECT2(0, -22), 0, 5, PB_STEP_PUSHING, B_TRUE, NULL);
            assert(!data[0]);
            wing_walker_update(owner, VECT2(1, -30), 90, 5, PB_STEP_STOPPED, B_TRUE, NULL);
            assert(data[0] == 1 && pose.heading == 270);
            assert(fabs(pose.x - 33.432) < .001 && fabs(pose.z - 28.5) < .001);
        } else {
            clock_sec += .05f;
            wing_walker_update(owner, VECT2(0, -30), 0, 5, PB_STEP_STOPPED, B_FALSE, &scene);
            assert(!data[0] && !owner->anchor.captured);
        }
        seg.end_pos.y = -30;
        wing_walker_free(owner);
    }
    owner = wing_walker_alloc("walker.obj");
    finish_load();
    clock_sec = 0;
    seg.end_pos = VECT2(0, 30);
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_GRABBING, B_FALSE, &scene);
    assert(!data[0] && owner->entry.phase == WALKER_IDLE);
    wing_walker_free(owner);
    list_remove(&route, &seg);
    list_destroy(&route);
    clock_sec = 0;
}

int main(void)
{
    wing_walker_init();
    check_late_entry();
    for (int fast = 0; fast <= 1; fast++)
        for (int classic = 0; classic <= 1; classic++)
            for (int i = 0; i < 3; i++)
                for (int side = -1; side <= 1; side += 2) {
                    check_approach(fast, classic, 1 + .5 * i, side, false);
                    check_approach(fast, classic, 1 + .5 * i, side, true);
                }
    const int scheduled_before = scheduled;
    wing_walker_t *owner = wing_walker_alloc("walker.obj");
    wing_walker_depart(&owner, NULL, B_FALSE);
    assert(!owner && !probes && scheduled == scheduled_before);
    finish_load();
    assert(!objects && !instances && !pending);
    owner = wing_walker_alloc("walker.obj");
    finish_load();
    wing_walker_update(owner, VECT2(0, 0), 0, 5, PB_STEP_CLEAR_SIGNAL, B_FALSE, NULL);
    XPLMFlightLoopID loop = departure_loop;
    departure_loop = NULL;
    wing_walker_depart(&owner, NULL, B_FALSE);
    assert(!owner && !instances && scheduled == scheduled_before);
    departure_loop = loop;
    for (int mirror = -1; mirror <= 1; mirror += 2)
        for (int fast = 0; fast <= 1; fast++)
            for (int classic = 0; classic <= 1; classic++)
                for (int on_target = 0; on_target <= 1; on_target++)
                    for (double f = 1; f <= 2; f += .5)
                        check_efiv(mirror, fast, classic, on_target, NULL, f);
    const char *replay = getenv("BPB_WALKER_REPLAY");
    if (replay) {
        FILE *input = fopen(replay, "rb");
        assert(input);
        for (double factor = 1; factor <= 2; factor += .5) {
            for (int mirror = 1; mirror >= -1; mirror -= 2)
                for (int i = 0; i < 24; i++)
                    check_efiv(mirror, i & 1, i & 2, true, input, factor);
            printf("EFIV %.1fx: 48 approach, signal and departure replays passed\n", factor);
            fflush(stdout);
        }
        assert(fgetc(input) == EOF && !ferror(input));
        fclose(input);
    }
    tug_info_t info = {.tug = "AST-3F.obj"};
    tug_t tug = {.info = &info};
    seg_t seg = {.type = SEG_TYPE_STRAIGHT, .end_pos = VECT2(20, 0)};
    list_create(&tug.segs, sizeof(seg), offsetof(seg_t, node));
    list_insert_tail(&tug.segs, &seg);
    char *const models[] = {
        "AST-3F.obj", "TEVY-Towbar.tug/tevy-towbar-animated.obj"
    };
    for (size_t i = 0; i < sizeof(models) / sizeof(models[0]); i++) {
        info.tug = models[i];
        check_clear_duration(&tug, 1);  /* Fast: depart on the next frame. */
        check_clear_duration(&tug, 20); /* Acknowledgement after one second. */
        check_clear_duration(&tug, (int)(BP_CLEAR_SIGNAL_MIN_SECONDS * 20));
        check_clear_duration(&tug, 600); /* Late acknowledgement. */
    }
    info.tug = models[0];
    assert(begin_walk(&tug)->motion.side == 1);
    list_remove(&tug.segs, &seg);
    paused = 1;
    for (int i = 0; i < 30; i++)
        assert(frame() == -1 && data[1] == 1);
    paused = 0;
    for (int i = 0; i < 100 && data[3] == 0; i++)
        assert(frame() == -1);
    assert(data[2] == -1 && data[3] > 0 && pose.x > -1.5);
    assert(pose.heading == 90);
    for (int i = 0; i < 600 && frame() != 0; i++) {}
    assert(fabs(pose.x - 28.5) < .001 && !departing && !instances && !objects);
    list_insert_tail(&tug.segs, &seg);
    begin_walk(&tug);
    for (int i = 0; i < 39; i++)
        assert(frame() == -1);
    ridge = true;
    clock_sec += .49f;
    assert(tick(0, 0, 0, NULL) == 0 && !departing);
    ridge = false;
    obstacle_x = 1;
    assert(begin_walk(&tug)->motion.side == -1);
    wing_walker_cancel_departure();
    obstacle_x = 15;
    second_obstacle_x = -15;
    camera[3] = 90;
    assert(begin_walk(&tug)->motion.side == 1 && departing->motion.exit_length == 3.6);
    for (int i = 0; i < 150 && !departing->parked; i++)
        assert(frame() != 0);
    assert(departing->parked && fabs(pose.x - 2.1) < .001);
    camera[1] = -50; /* Taxi past the worker. */
    assert(frame() == 0 && !instances);
    camera[1] = 0;
    obstacle_x = INFINITY;
    second_obstacle_x = INFINITY;
    // The tug crosses the long right corridor beyond the short exit.
    seg.end_pos = VECT2(20, 32.432);
    assert(begin_walk(&tug)->motion.side == -1);
    assert(departing->motion.exit_length == WING_WALKER_EXIT_METERS);
    wing_walker_cancel_departure();
    seg.end_pos = VECT2(20, 0);
    narrow = true;
    assert(begin_walk(&tug)->motion.side == 0 && departing->can_park);
    for (int i = 0; i < 40 && !departing->parked; i++)
        assert(frame() != 0);
    assert(departing->parked && fabs(pose.x + 1.5) < .001);
    camera[1] = 160;
    assert(frame() == 0 && !instances);
    narrow = false;
    camera[1] = 0;
    seg.end_pos = VECT2(-1.5, 32.432);
    assert(begin_walk(&tug)->motion.side == 0 && !departing->can_park);
    for (int i = 0; i < 40 && frame() != 0; i++) {}
    assert(!departing && !instances);
    memset(camera, 0, sizeof(camera));
    check_routes(&tug, &seg);
    list_remove(&tug.segs, &seg);
    list_destroy(&tug.segs);
    assert(begin_walk(NULL)->motion.side == 0);
    ground = 1;
    assert(frame() == 0 && !departing);
    begin_walk(NULL);
    clock_sec -= 5;
    assert(frame() == 0 && !departing);
    begin_walk(NULL);
    wing_walker_cancel_departure();
    wing_walker_cancel_departure();
    assert(frame() == 0 && !probes);
    owner = wing_walker_alloc("walker.obj");
    wing_walker_free(owner);
    wing_walker_shutdown();
    assert(!tick && !pending && !instances && !probes && !objects);
    puts("wing walker lifecycle tests passed");
    return 0;
}
