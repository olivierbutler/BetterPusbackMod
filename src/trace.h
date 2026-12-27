/* Runtime diagnostics only. No controller state or SDK calls in the writer. */
#ifndef BP_TRACE_H
#define BP_TRACE_H

#include <stdint.h>
#include "telemetry.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BP_TRACE_OFF, BP_TRACE_ARMED, BP_TRACE_RECORDING, BP_TRACE_LIMIT,
    BP_TRACE_IO_ERROR, BP_TRACE_WORKER_ERROR
};

enum { BP_TRACE_GEAR_SLOTS = 10 };
typedef enum {
    BP_TRACE_GEAR_GUARD, BP_TRACE_GEAR_TOWBAR, BP_TRACE_GEAR_FORCE,
    BP_TRACE_GEAR_SOURCES
} bp_trace_gear_source_t;

typedef struct {
    unsigned reads, missing;
    double contact;
} bp_trace_gear_read_t;

typedef struct {
    double heading_delta, body_p, body_q, body_r, q_before[4], q_written[4];
    double heading_write_delta, own_axial_force, own_yaw_moment;
    double route_mis_hdg, route_rhdg, route_steer, route_speed;
    double tug_hdg_before_run, tug_hdg_after_run, tug_hdg_after_anchor;
    double tug_speed_before_run, tug_speed_after_run, tug_speed_after_anchor;
    double tug_steer_target, tug_steer_dt;
    double segment_start_x, segment_start_z, segment_start_hdg;
    double segment_end_x, segment_end_z, wheelbase, nose_gear_z;
    double route_line_x, route_line_z, route_line_hdg, route_fixed_x, route_fixed_z;
    double nosewheel_actual_deg;
    int step_before, route_overcorrecting, route_owner, orientation_writes, force_writes;
    int force_replacements;
    double nose_gear_index, gear_on_ground[BP_TRACE_GEAR_SLOTS];
    double nose_gear_leg_m, nose_gear_deflection_m, nose_gear_vertical_force_n;
    double own_pitch_moment, tug_weight_force_n;
    bp_trace_gear_read_t gear_read[BP_TRACE_GEAR_SOURCES];
} bp_trace_observation_t;

/* Producer APIs are called only on X-Plane's main thread. */
int bp_trace_set_enabled(int enabled);
int bp_trace_enabled(void);
int bp_trace_status(void);
int bp_trace_dropped(void);
void bp_trace_end(void);
void bp_trace_reset(void);
void bp_trace_shutdown(void);
void bp_trace_begin(void);
void bp_trace_gear_contact(bp_trace_gear_source_t source, int count,
    const int *value);
bp_trace_observation_t *bp_trace_observation(void);
void bp_trace_route(double mis, double rhdg, int overcorrecting,
    double steer, double speed, double line_x, double line_z,
    double line_hdg, double fixed_x, double fixed_z);
void bp_trace_route_owner(int aircraft);
void bp_trace_orientation(double delta, const double q[4]);
void bp_trace_force(double axial, double yaw);
void bp_trace_force_clear(void);
void bp_trace_steering(double target, double dt);
void bp_trace_submit(const char *xpdir, const char *version,
    const char *tug_name, const bp_telemetry_sample_t *sample);

#ifdef __cplusplus
}
#endif
#endif
