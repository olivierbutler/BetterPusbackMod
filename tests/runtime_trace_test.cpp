#include "trace.h"
#include <cassert>
#include <chrono>
#include <cstring>
#include <thread>
#if defined(__MINGW32__) && !defined(_GLIBCXX_HAS_GTHREADS)
#include "../../libacfutils/mingw-std-threads/mingw.thread.h"
#endif
#include <cstdlib>

// Exercise the real producer with a non-zero nose gear index and a short array.
enum dr_t { CONTACT, LEG, DEFLECTION, LOAD };
static struct { dr_t gear_on_ground, leg_len; } drs = {CONTACT, LEG};
static struct { struct { int nw_i; } acf; } bp = {{3}};
static int dr_getvi(const dr_t *dr, int *values, int index, int count)
{
    assert(*dr == CONTACT);
    if (count == 1) {
        assert(index == 3);
        *values = 0;
        return 1;
    }
    assert(index == 0 && count == BP_TRACE_GEAR_SLOTS);
    values[0] = 1; values[1] = 0; values[2] = 1; values[3] = 0;
    return 4;
}
static bool dr_find(dr_t *dr, const char *path)
{
    if (!std::strcmp(path, "sim/flightmodel2/gear/tire_vertical_deflection_mtr"))
        *dr = DEFLECTION;
    else if (!std::strcmp(path, "sim/flightmodel2/gear/tire_vertical_force_n_mtr"))
        *dr = LOAD;
    else
        return false;
    return true;
}
static int dr_getvf32(const dr_t *dr, float *value, int index, int count)
{
    assert(index == 3 && count == 1);
    if (*dr == LEG) *value = 2.5f;
    else if (*dr == DEFLECTION) *value = .015625f;
    else if (*dr == LOAD) *value = 5000;
    else return 0;
    return 1;
}
#include "gear_trace.inc"

int main(int argc, char **argv)
{
    assert(argc == 3);
    bp_telemetry_sample_t s = {};
    char step[] = "pushing", segment[] = "turn", fault[] = "quoted,\"fault\"";
    s.step_name = step; s.segment_type = segment; s.motion_fault_reason = fault;
    s.step = 12; s.motion_factor = 2; s.route_steer_cmd_deg = -75;
    assert(bp_trace_enabled() == 0 && bp_trace_status() == BP_TRACE_OFF);
    if (std::getenv("BP_TRACE_BUDGET_TEST")) {
        assert(bp_trace_set_enabled(1));
        for (int i = 0; i < 80; ++i) {
            bp_trace_begin(); bp_trace_submit(argv[1], "budget", "AST", &s);
            bp_trace_end();
        }
        for (int i = 0; i < 200 && bp_trace_status() != BP_TRACE_LIMIT; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        assert(bp_trace_status() == BP_TRACE_LIMIT);
        bp_trace_shutdown();
        return 0;
    }
    bp_trace_submit(argv[1], "test", "AST", &s);
    assert(bp_trace_set_enabled(1) == 1);
    assert(bp_trace_set_enabled(17) == 1);
    for (int i = 0; i < 80; ++i) {
        bp_trace_begin(); s.sim_time_s = 100 + i * .02;
        double q[] = {1, 0, 0, 0};
        bp_trace_orientation(.1, q);
        bp_trace_force(-10, 20);
        bp_trace_route(-40, 25, 1, -75, -.5, 1, 2, 3, 4, 5);
        bp_trace_steering(60, .04);
        auto *o = bp_trace_observation();
        trace_gear_snapshot(o);
        o->own_pitch_moment = -120;
        o->tug_weight_force_n = 200;
        int contact = 1;
        bp_trace_gear_contact(BP_TRACE_GEAR_GUARD, 1, &contact);
        bp_trace_gear_contact(BP_TRACE_GEAR_TOWBAR, 0, nullptr);
        assert(trace_read_gear_contact(BP_TRACE_GEAR_FORCE, &contact) == 1);
        assert(contact == 0);
        contact = 1;
        bp_trace_gear_contact(BP_TRACE_GEAR_FORCE, 1, &contact);
        bp_trace_submit(argv[1], "test", "AST", &s);
        o->gear_on_ground[3] = 1;
        bp_trace_submit(argv[1], "must-not-repeat", "AST", &s);
    }
    std::memset(step, 'X', sizeof(step)-1);
    std::memset(fault, 'X', sizeof(fault)-1);
    bp_trace_end();
    bp_trace_set_enabled(0);
    assert(bp_trace_status() == BP_TRACE_OFF);
    s.step_name = "after_toggle";
    s.motion_fault_reason = "";
    for (int j = 0; j < 5; ++j) {
        assert(bp_trace_set_enabled(1));
        bp_trace_begin(); bp_trace_submit(argv[1], "test", "AST", &s);
        bp_trace_set_enabled(0);
    }
    assert(bp_trace_set_enabled(1));
    s.step_name = "flood";
    for (int i = 0; i < 100000; ++i) {
        bp_trace_begin(); bp_trace_submit(argv[1], "test", "AST", &s);
    }
    assert(bp_trace_dropped() > 0);
    bp_trace_shutdown();
    assert(!bp_trace_enabled());
    // Missing Output parent: failure stays in the diagnostics, not the controller.
    assert(bp_trace_set_enabled(1));
    bp_trace_begin(); bp_trace_submit(argv[2], "test", "AST", &s);
    for (int i = 0; i < 100 && bp_trace_status() != BP_TRACE_IO_ERROR; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(bp_trace_status() == BP_TRACE_IO_ERROR);
    bp_trace_reset(); bp_trace_shutdown();
    // Close/stop ordering must preserve every accepted final sample.
    for (int i = 0; i < 100; ++i) {
        assert(bp_trace_set_enabled(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        bp_trace_begin(); s.step_name = "close_race";
        bp_trace_submit(argv[1], "test", "AST", &s);
        bp_trace_shutdown();
    }
}
