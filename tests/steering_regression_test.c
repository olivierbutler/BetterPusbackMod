/* SDK/object fixtures surround unchanged extracted production functions. */
#include <assert.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef strlcpy
#undef strlcpy
#endif
#include <acfutils/helpers.h>
#include <acfutils/math.h>
#include "driving.h"
#include "steering_constants.inc"

static const char *group = "fixture";
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s: %s (%s:%d)\n", group, #expr, __FILE__, __LINE__); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

void
log_impl(const char *file, int line, const char *format, ...)
{
    va_list args;
    fprintf(stderr, "%s:%d: ", file, line);
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}

static void
close_to(double got, double expected, double tolerance)
{
    if (!isfinite(got) || fabs(got - expected) > tolerance) {
        fprintf(stderr, "FAIL %s: got %.17g expected %.17g +/- %.9g\n",
            group, got, expected, tolerance);
        exit(EXIT_FAILURE);
    }
}

int bp_xp_ver = 12020;
#include "steering_geometry.inc"
#include "steering_driving.inc"

typedef enum { LIFT_WALL_FRONT, LIFT_WALL_CENTER, LIFT_WALL_BACK } lift_wall_loc_t;
typedef struct {
    double max_steer, lift_wall_z;
    lift_wall_loc_t lift_wall_loc;
} tug_info_t;
typedef struct {
    vehicle_t veh;
    vehicle_pos_t pos;
    tug_info_t *info;
    double cur_steer;
    bool_t steer_override;
    list_t segs;
} tug_t;

static struct {
    vehicle_t veh;
    vehicle_pos_t cur_pos, d_pos;
    double d_t;
    struct { double main_z, nw_z, tirrad; int nw_i; } acf;
    list_t segs;
} bp;
static struct { tug_t *tug; } bp_ls;
static struct { double nosewheel_steer_request_deg; } bp_telem;
static struct { double tire_steer_cmd, quaternion, hdg, pitch, roll; } drs;
static double gear_steering[10];
static tug_info_t info;
static tug_t tug;

static double
dr_getf(const double *value)
{
    return value == &drs.tire_steer_cmd ? gear_steering[0] : *value;
}

static int
dr_getvf(const double *value, double *out, int index, int count)
{
    CHECK(value == &drs.tire_steer_cmd && count == 1 && index >= 0 && index < 10);
    *out = gear_steering[index];
    return count;
}

static void
dr_setvf(double *value, const double *input, int index, int count)
{
    if (value == &drs.quaternion) {
        CHECK(index == 0 && count == 4);
        for (int i = 0; i < count; i++) CHECK(isfinite(input[i]));
        return;
    }
    CHECK(value == &drs.tire_steer_cmd && count == 1 && index >= 0 && index < 10);
    CHECK(isfinite(*input));
    gear_steering[index] = (float)*input;
}

#include "steering_control.inc"

static vehicle_t
vehicle(void)
{
    return (vehicle_t){.wheelbase = 10, .max_steer = 60,
        .max_fwd_spd = 4, .max_rev_spd = 1.11,
        .max_fwd_ang_vel = 6, .max_rev_ang_vel = 4,
        .max_centr_accel = 0.1, .max_accel = 0.25, .max_decel = 0.17};
}

static void
clear_route(list_t *route)
{
    seg_t *seg;
    while ((seg = list_remove_head(route)) != NULL) free(seg);
    list_destroy(route);
}

static void
copy_route(list_t *route, const seg_t *segments, size_t count)
{
    list_create(route, sizeof(seg_t), offsetof(seg_t, node));
    for (size_t i = 0; i < count; i++) {
        seg_t *seg = calloc(1, sizeof(*seg));
        CHECK(seg != NULL);
        *seg = segments[i];
        memset(&seg->node, 0, sizeof(seg->node));
        list_insert_tail(route, seg);
    }
}

static seg_t
straight(bool_t backward, double length)
{
    return (seg_t){.type = SEG_TYPE_STRAIGHT,
        .end_pos = {0, backward ? -length : length},
        .len = length, .backward = backward};
}

static void
reset_controller(bool_t backward, double length)
{
    memset(&bp, 0, sizeof(bp));
    memset(&drs, 0, sizeof(drs));
    memset(&tug, 0, sizeof(tug));
    memset(&bp_telem, 0, sizeof(bp_telem));
    memset(gear_steering, 0, sizeof(gear_steering));
    bp.veh = vehicle();
    bp.d_t = 0.02;
    bp.acf.nw_z = -10;
    info = (tug_info_t){.max_steer = 60, .lift_wall_z = 0.5,
        .lift_wall_loc = LIFT_WALL_CENTER};
    tug.info = &info;
    tug.veh = vehicle();
    tug.veh.wheelbase = 4;
    bp_ls.tug = &tug;
    copy_route(&tug.segs, NULL, 0);
    seg_t seg = straight(backward, length);
    copy_route(&bp.segs, &seg, 1);
}

static void
finish_fixture(void)
{
    clear_route(&bp.segs);
    clear_route(&tug.segs);
}

static unsigned
damping_tests(void)
{
    unsigned cases = 0;
    for (int asymmetric = 0; asymmetric < 2; asymmetric++)
    for (int direction = -1; direction <= 1; direction += 2)
    for (int side = -1; side <= 1; side += 2) {
        reset_controller(direction < 0, 1000);
        bp.d_t = 0.09;
        bp.cur_pos.spd = tug.pos.spd = direction * 3;
        tug.veh.max_fwd_ang_vel = asymmetric ? 5 : 4;
        tug.veh.max_rev_ang_vel = asymmetric ? 3 : 4;
        const double limit = ang_vel_speed_limit(&tug.veh, 60, direction * 3);
        const double expected = direction * side * 60 * fabs(limit) / 3;
        CHECK(fabs(limit) > 0 && fabs(limit) < 0.25);
        turn_nosewheel(side * 60);
        close_to(tug.cur_steer, expected, 1e-9);
        finish_fixture();
        cases++;
    }
    return cases;
}

static unsigned
lookahead_tests(void)
{
    const vehicle_t veh = vehicle();
    const double headings[] = {0, 10, 180, 350};
    const int angles[] = {30, 90, 150, 180};
    unsigned cases = 0;
    for (int back = 0; back < 2; back++)
    for (size_t h = 0; h < sizeof(headings) / sizeof(*headings); h++)
    for (size_t a = 0; a < sizeof(angles) / sizeof(*angles); a++) {
        double mirrored_speed = 0;
        for (int side = -1; side <= 1; side += 2) {
            seg_t segs[2] = {straight(back, 10), {0}};
            const double heading = headings[h];
            segs[0].start_hdg = segs[0].end_hdg = heading;
            segs[0].end_pos = vect2_scmul(hdg2dir(heading), back ? -10 : 10);
            segs[1] = (seg_t){.type = SEG_TYPE_TURN,
                .start_pos = segs[0].end_pos, .start_hdg = heading,
                .end_hdg = normalize_hdg(heading + side * angles[a]), .backward = back,
                .turn = {.r = 40, .right = (side > 0) != back}};
            list_t route;
            copy_route(&route, segs, 2);
            const seg_t *next = list_next(&route, list_head(&route));
            const double speed = next_seg_speed(&veh, &route, next, back);
            CHECK(speed > CRAWL_SPEED(bp_xp_ver, &veh));
            if (side < 0) mirrored_speed = speed;
            else close_to(speed, mirrored_speed, 1e-12);
            vehicle_pos_t pos = {.pos = vect2_scmul(hdg2dir(heading),
                back ? -9.95 : 9.95), .hdg = heading, .spd = back ? -0.1 : 0.1};
            double mis = 0, steer = NAN, target = NAN;
            bool_t decel = B_FALSE;
            CHECK(drive_segs(&pos, &veh, &route, &mis, 0.02,
                &steer, &target, &decel));
            close_to(fabs(target), speed, 1e-12);
            close_to(steer, 0, 1e-9);
            clear_route(&route);
            cases++;
        }
    }
    return cases;
}

static unsigned
endpoint_tests(void)
{
    unsigned cases = 0;
    const double headings[] = {0, 45, 179, 359};
    const double main_offsets[] = {-3, 0, 1.271016, 5};
    for (int back = 0; back < 2; back++)
    for (size_t h = 0; h < sizeof(headings) / sizeof(*headings); h++)
    for (size_t m = 0; m < sizeof(main_offsets) / sizeof(*main_offsets); m++)
    for (int near = 0; near < 2; near++) {
        reset_controller(back, 100);
        const double hdg = headings[h];
        const vect2_t dir = hdg2dir(hdg), end = VECT2(20, -40);
        const double remaining = near ? 0.99 : 1.01;
        const vect2_t main = vect2_add(end,
            vect2_scmul(dir, (back ? 1 : -1) * remaining));
        bp.acf.main_z = main_offsets[m];
        bp.acf.nw_z = bp.acf.main_z - bp.veh.wheelbase;
        bp.veh.use_rear_pos = B_TRUE;
        bp.veh.fixed_z_off = -bp.acf.main_z;
        bp.cur_pos.pos = vect2_add(main, vect2_scmul(dir, bp.acf.main_z));
        bp.cur_pos.hdg = hdg;
        gear_steering[0] = 25;
        seg_t *seg = list_head(&bp.segs);
        seg->end_pos = end; seg->start_hdg = seg->end_hdg = hdg;
        const vehicle_pos_t corrected = corr_acf_pos();
        close_to(vect2_dist(veh_pos2fixed_pos(&corrected, &bp.veh), main), 0, 1e-10);
        CHECK(nearing_end(&corrected) == (bool_t)near);
        bp.veh.use_rear_pos = B_FALSE;
        const vehicle_pos_t fixed_pose = {main, hdg, 0};
        CHECK(nearing_end(&fixed_pose) == (bool_t)near);
        seg->type = SEG_TYPE_TURN;
        CHECK(!nearing_end(&fixed_pose));
        seg->type = SEG_TYPE_STRAIGHT;
        seg_t *extra = calloc(1, sizeof(*extra)); CHECK(extra != NULL);
        *extra = straight(back, 10);
        list_insert_tail(&bp.segs, extra);
        CHECK(!nearing_end(&fixed_pose));
        finish_fixture();
        cases++;
    }
    return cases;
}

static unsigned
gear_index_tests(void)
{
    unsigned cases = 0;
    for (int index = 0; index < 10; index++)
    for (int direction = -1; direction <= 1; direction += 2) {
        reset_controller(direction < 0, 100);
        bp.acf.nw_i = index;
        gear_steering[0] = 70;
        gear_steering[index] = -30;
        bp.cur_pos.spd = direction * 1.5;
        bp.d_pos.hdg = direction * 0.04;
        const double expected = DEG2RAD(bp.d_pos.hdg / bp.d_t) *
            bp.veh.wheelbase * sin(DEG2RAD(-30)) +
            bp.cur_pos.spd * cos(DEG2RAD(-30));
        close_to(tug_speed(), expected, 1e-12);
        CHECK(gear_steering[index] == -30);
        if (index != 0) CHECK(gear_steering[0] == 70);
        finish_fixture();
        cases++;
    }
    return cases;
}

int
main(int argc, char **argv)
{
    static const struct {
        const char *name;
        unsigned (*run)(void);
        unsigned expected;
    } groups[] = {
        {"damping", damping_tests, 8},
        {"lookahead", lookahead_tests, 64},
        {"endpoint", endpoint_tests, 64},
        {"gear-index", gear_index_tests, 20},
    };
    if (argc != 2) return 2;
    unsigned total = 0;
    for (size_t i = 0; i < sizeof(groups) / sizeof(*groups); i++) {
        if (strcmp(argv[1], "all") != 0 && strcmp(argv[1], groups[i].name) != 0) continue;
        group = groups[i].name;
        unsigned count = groups[i].run();
        CHECK(count == groups[i].expected);
        printf("%u production %s cases passed\n", count, group);
        total += count;
    }
    return total == 0 ? 2 : 0;
}
