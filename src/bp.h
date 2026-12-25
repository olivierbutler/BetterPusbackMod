/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
*/
/*
 * Copyright 2023 Saso Kiselkov. All rights reserved.
 * Copyright 2024 Robert Wellinger. All rights reserved.
 */

#ifndef    _BP_H_
#define    _BP_H_

#include <XPLMDisplay.h>

#include "support/geom.h"
#include "support/base.h"

#include "acf_outline.h"
#include "clear_signal_gate.h"
#include "driving.h"
#include "fast_brake_handoff.h"
#include "pushback_step.h"
#include "tug.h"
#include "wing_walker.h"

#ifdef    __cplusplus
extern "C" {
#endif

typedef struct {
    int nw_i;        /* nose gear index the gear tables */
    double nw_z;        /* nose gear long offset (meters) */
    double main_z;        /* main gear long offset (meters) */
    double nw_len;        /* nose gear leg length (meters) */
    unsigned nw_type;    /* nosewheel gear arrangement type */
    double tirrad;        /* nosewheel tire radius (meters) */
    int n_gear;        /* number of gear */
    int gear_is[10];    /* gear index in the gear tables */

    /*
     * The following flags are extracted from the aircraft's .acf file
     * at boot.
     */
    struct {
        bool_t is_airliner;        /* acf/_is_airliner */
        bool_t is_experimental;    /* acf/_is_experimental */
        bool_t is_general_aviation;    /* acf/_is_general_aviation */
        bool_t is_glider;        /* acf/_is_glider */
        bool_t is_helicopter;        /* acf/_is_helicopter */
        bool_t is_military;        /* acf/_is_military */
        bool_t is_sci_fi;        /* acf/_is_sci_fi */
        bool_t is_seaplane;        /* acf/_is_seaplane */
        bool_t is_ultralight;        /* acf/_is_ultralight */
        bool_t is_vtol;        /* acf/_is_vtol*/
        bool_t fly_like_a_helo;    /* acf/_fly_like_a_helo */
    } model_flags;
} acf_t;


/*
 * This is the pushback state structure.
 * CAUTION: do not store anything in here that requires teardown in bp_fini
 * because bp_state_init() wipes this struct to all 0x00 each time without
 * checking any pre-existing state. Use bp_long_state_t for that.
 */
typedef struct {
    vehicle_t veh;            /* our driving params */
    double automatic_push_speed_factor; /* fixed for this operation */
    acf_t acf;            /* aux params of aircraft gear */

    struct {
        vect2_t start_acf_pos;
        bool_t pbrk_rele_called;
        bool_t pbrk_set_called;
        bool_t complete;
    } winching;

    vehicle_pos_t cur_pos;
    vehicle_pos_t last_pos;

    double cur_t;          /* current time in seconds */
    double last_t;         /* cur_t from previous run */
    double last_mis_hdg;   /* previous steering misalignment */

    /* deltas from last_* to cur_* */
    vehicle_pos_t d_pos;          /* delta from last_pos to cur_pos */
    double d_t;            /* delta time from last_t to cur_t */

    double last_steer;
    double last_force;
    double motion_integral;    /* Fast PI acceleration, m/s^2 */
    double motion_brake_force; /* signed physical N; NAN for PI */
    bool_t pause_requested;
    bool_t pause_hold;
    bool_t stop_from_pause_hold;
    bool_t awaiting_plan;
    double tug_weight_force;

    pushback_step_t step;        /* current PB step */
    double step_start_t;    /* PB step start time */
    double last_voice_t;    /* last voice message start time */
    bp_fast_brake_handoff_t fast_brake_handoff;
    bool_t fast_brakes_relinquished;

    double reverse_t;    /* when reversing direction */

    bool_t ok2disco;    /* user has ok'd disconnection */
    bool_t reconnect;    /* user has requested reconnection */
    bp_clear_signal_gate_t clear_signal_gate;

    vect2_t start_pos;    /* where the pushback originated */
    double start_hdg;    /* which way we were facing at start */

    list_t segs;
    bool_t preserve_rejected_legacy_route;
    bool_t last_seg_is_back;
    double last_hdg;

    bool_t light_warn;

    struct {
        float nosewheel_rot_spd;    /* rad/sec */
    } anim;
} bp_state_t;

/*
 * Stores state information which needs teardown in bp_fini and persists for
 * a longer time than bp_state_t (which is wiped every time in bp_state_init).
 */
typedef struct {
    XPLMWindowID disco_win;
    XPLMWindowID recon_win;
    XPLMWindowID planner_win;
    XPLMWindowID start_pb_win;
    XPLMWindowID pb_status_win;
    XPLMWindowID conn_tug_first;
    tug_t *tug;
    wing_walker_t *wing_walker;
    acf_outline_t *outline;    /* size & outline of aircraft shape */
} bp_long_state_t;

typedef struct {
    bool_t active;
    bool_t requested;
    bool_t pause;
    float angle;
    bool_t forward_direction;
    bool_t with_yoke;
} push_manual_t;

extern bp_state_t bp;
extern bp_long_state_t bp_ls;
extern push_manual_t push_manual;



void bp_boot_init(void);

void bp_shut_fini(void);

/* Version-1 nosewheel status reasons; internal lifecycle API, not a DLL ABI. */
typedef enum {
    BP_NW_NONE = 0,
    BP_NW_NORMAL_COMPLETE = 1,
    BP_NW_SOFT_END = 2,
    BP_NW_HARD_ABORT = 3,
    BP_NW_AIRCRAFT_RESET = 4,
    BP_NW_PROVIDER_DISABLED = 5,
    BP_NW_CORE_RELOAD = 6,
    BP_NW_INITIALIZATION_FAILED = 7,
    BP_NW_INVALID_GEOMETRY = 8,
    BP_NW_INVALID_RATE = 9,
    BP_NW_TIME_RESET = 10,
    BP_NW_UNSUPPORTED_SLAVE = 11,
    BP_NW_DEBUG_MODE = 12,
    BP_NW_CONTRACT_NOT_READY = 13,
    BP_NW_CONTROLLER_FAILURE = 14
} bp_nosewheel_status_reason_t;

void bp_nosewheel_status_enable(void);
void bp_nosewheel_status_invalidate(bp_nosewheel_status_reason_t reason);

bool_t bp_init(void);

void bp_fini(void);

bool_t bp_start(void);
const char *bp_route_infeasible_message(void);

bool_t bp_stop(void);

bool_t bp_motion_fault_held(void);
const char *bp_motion_fault_reason(void);

bool_t bp_request_pause(void);

bool_t bp_request_resume(void);

bool_t bp_pause_is_requested(void);

bool_t bp_pause_is_held(void);

bool_t bp_is_awaiting_plan(void);

bool_t bp_can_replan(void);

void bp_get_ground_ops_metrics(double *speed_mps, bool_t *speed_valid,
    double *distance_remaining_m, bool_t *distance_valid);

bool_t bp_can_start(const char **reason);

unsigned bp_num_segs(void);

void bp_delete_all_segs(void);

bool_t acf_is_compatible(void);

bool_t acf_doors_closed(bool_t);

bool_t acf_is_airliner(void);

void read_acf_airline(char airline[1024]);

bool_t find_nearest_airport(char icao[8]);
bool_t find_nearest_airport_at(double latitude, double longitude,
    char icao[8]);

bool_t audio_sys_init(void);

void main_intf(bool_t);

void main_intf_hide(void);

void main_intf_reposition(void);

void manual_bp_start(void);
void manual_bp_request(bool_t);
void manual_bp_stop(void);
bool_t manual_bp_is_running(void);

extern bool_t late_plan_requested;

extern bool_t tug_starts_next_plane;
extern bool_t tug_auto_start;
extern bool_t tug_pending_mode;

#ifdef    __cplusplus
}
#endif

#endif    /* _BP_H_ */

/* P5 include/diagnostic adaptation by wahltho (2026). */
