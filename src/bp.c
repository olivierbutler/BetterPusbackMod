/*
 * CDDL HEADER START
 *
 * The contents of this file are subject to the terms of the
 * Common Development and Distribution License, Version 1.0 only
 * (the "License").  You may not use this file except in compliance
 * with the License.
 *
 * You can obtain a copy of the license in the file COPYING
 * or http://www.opensource.org/licenses/CDDL-1.0.
 * See the License for the specific language governing permissions
 * and limitations under the License.
 *
 * When distributing Covered Code, include this CDDL HEADER in each
 * file and include the License file COPYING.
 * If applicable, add the following below this CDDL HEADER, with the
 * fields enclosed by brackets "[]" replaced with your own identifying
 * information: Portions Copyright [yyyy] [name of copyright owner]
 *
 * CDDL HEADER END
 */
/*
 * Copyright 2022 Saso Kiselkov. All rights reserved.
 * Copyright 2024 Robert Wellinger. All rights reserved.
 * Portions Copyright 2026 xpxop. All rights reserved.
 */

#include <string.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <stdint.h>
#include <stdlib.h>

#if IBM
#include <windows.h>
#include <bcrypt.h>
#elif !APL
#include <fcntl.h>
#include <unistd.h>
#endif

#include <png.h>

#include <XPLMCamera.h>
#include <XPLMGraphics.h>
#include <XPLMNavigation.h>
#include <XPLMScenery.h>
#include <XPLMUtilities.h>
#include <XPLMPlanes.h>
#include <XPLMProcessing.h>
#include <XPStandardWidgets.h>
#include <XPLMPlugin.h>

#include <acfutils/assert.h>
#include <acfutils/dr.h>
#include <acfutils/dr_cmd_reg.h>
#include <acfutils/geom.h>
#include <acfutils/glew.h>
#include <acfutils/intl.h>
#include <acfutils/math.h>
#include <acfutils/list.h>
#include <acfutils/perf.h>
#include <acfutils/safe_alloc.h>
#include <acfutils/time.h>
#include <acfutils/wav.h>
#include <acfutils/widget.h>

#include "bp.h"
#include "bp_cam.h"
#include "cfg.h"
#include "emergency_tow.h"
#include "ground_ops_ui.h"
#include "handling_timing.h"
#include "msg.h"
#include "plugin_exclusion.h"
#include "post_push_automation.h"
#include "telemetry.h"
/* BP_TRACE_BEGIN */
#include "trace.h"
/* BP_TRACE_END */
#include "wing_walker_logic.h"
#include "xplane.h"
/* BP_TOWBAR_BEGIN */
#include "towbar_route.h"
#include "towbar_speed.h"
/* BP_BAR_FINISH_BEGIN */
#include "towbar_finish.h"
/* BP_BAR_FINISH_END */
/* BP_TOWBAR_END */

#define    MIN_XPLANE_VERSION    11550    /* X-Plane 11.55 */
#define    MIN_XPLANE_VERSION_STR    "11.55"    /* X-Plane 11.55 */

#define    MAX_FWD_SPEED        4    /* m/s [~8 knots] */
#define    MAX_SPEED_MED_FRICTION    2    /* m/s */
#define    MAX_SPEED_POOR_FRICTION    1.11    /* m/s */
#define    MAX_REV_SPEED        1.11    /* m/s [4 km/h, "walking speed"] */
#define    NORMAL_ACCEL        0.25    /* m/s^2 */
#define    NORMAL_DECEL        0.17    /* m/s^2 */
#define    BRAKE_PEDAL_THRESH    0.03    /* brake pedal angle, 0..1 */
#define    FORCE_PER_TON        5000    /* max push force per ton, Newtons */
#define    TELEMETRY_SAMPLE_HZ    10
/*
 * X-Plane 10's tire model is a bit less forgiving of slow creeping,
 * so bump the minimum breakaway speed on that version.
 */
#define    BREAKAWAY_THRESH    (bp_xp_ver >= 11000 ? 0.09 : 0.35)
#define    SEG_TURN_MULT        0.9    /* leave 10% for oversteer */
#define    SPEED_COMPLETE_THRESH    0.08    /* m/s */
#define    MIN_STEER_ANGLE        35    /* minimum sensible tire steer angle */
#define    MAX_FWD_ANG_VEL        6    /* degrees per second */
#define    MAX_REV_ANG_VEL        4    /* degrees per second */
#define    MAX_CENTR_ACCEL        0.1    /* m/s^2 */
#define    PB_CRADLE_DELAY        10    /* seconds */
#define    PB_CONN_LIFT_DELAY    13.0    /* seconds */
#define    PB_CONN_LIFT_DURATION    9.0    /* seconds */
#define    PB_START_DELAY        5    /* seconds */
#define    PB_LIFT_TE        0.075    /* fraction */
#define    STATE_TRANS_DELAY    2    /* seconds, state transition delay */
#define    TUG_DRIVE_AWAY_DIST    80    /* meters */
#define    MAX_DRIVING_AWAY_DELAY    30    /* seconds */

#define    TUG_APPCH_LONG_DIST    (6 * bp_ls.tug->veh.wheelbase)
#define    TUG_APPCH_SHORT_DIST    (2 * bp_ls.tug->veh.wheelbase)

#define    MIN_STEP_TIME        0.001    /* minimum simulation step in secs */

static double
artificial_delay(double seconds)
{
    return bp_handling_duration(seconds, bp_fast_ground_handling() != B_FALSE);
}

static double
handling_fraction(double elapsed, double duration)
{
    return bp_handling_fraction(elapsed, duration,
        bp_fast_ground_handling() != B_FALSE);
}

#define    MSG_DOORS_GPU "Some doors are still opened or the GPU or the ASU are still connected. I'm waiting for all of them closed and disconnected then I will proceed."
#define	   HINTBAR_HEIGHT	20

/*
 * When stopping the operation, tug and aircraft steering deflections must
 * be below these thresholds before we let the aircraft come to a complete
 * stop. Otherwise we continue pushing/towing at MIN_SPEED_XP10 to let the
 * steering straighten out.
 */
#define    TOW_COMPLETE_TUG_STEER_THRESH    5    /* degrees */
#define    TOW_COMPLETE_ACF_STEER_THRESH    2.5    /* degrees */

/* Begin neutralizing the final straight at the upstream legacy threshold. */
#define    NEARING_END_THRESHOLD        1    /* meters */

enum {
    RWY_FRICTION_GOOD = 0,
    RWY_FRICTION_MED = 1,
    RWY_FRICTION_POOR = 2
};

typedef struct {
    const char *acf;
    const char *author;
} acf_info_t;

static struct {
    dr_t lbrake, rbrake;
    dr_t pbrake, pbrake_rat, pbrake_valve, pbrake_trap;
    bool_t pbrake_is_custom;
    dr_t rot_force_M, rot_force_N;
    dr_t axial_force;
    dr_t override_planepath;
    dr_t local_x, local_y, local_z;
    dr_t local_vx, local_vy, local_vz;
    dr_t lat, lon;
    dr_t pitch, roll, hdg, quaternion;
    dr_t sim_time;
    dr_t acf_mass;
    dr_t mtow;
    dr_t tire_z, tire_x, leg_len, tirrad, tire_rot_spd;
    dr_t nw_steerdeg1, nw_steerdeg2;
    dr_t tire_steer_cmd;
    dr_t override_steer;
    dr_t nw_steer_on;
    dr_t gear_types;
    dr_t gear_steers;
    dr_t gear_on_ground;
    dr_t onground_any;
    dr_t gear_deploy;
    dr_t num_engns;
    dr_t engn_running;
    dr_t acf_livery_path;
    dr_t rwy_friction;

    dr_t landing_lights_on;
    dr_t taxi_light_on;

    dr_t beacon_light;
    dr_t joystick;
    dr_t author;
    dr_t sim_paused;
} drs;

#define MAX_DOOR 20
static struct {
	const char	ICAO[8];
	const char	acf_filename[64];
	const char	studio[64];
    bool_t      info_valid;
    bool_t      info_initialised;
	int		    nb_doors;
	char	    dr[MAX_DOOR][64];
	bool_t	    dr_neg[MAX_DOOR];
} doors_info = {0};

bp_state_t bp = {0};
bp_long_state_t bp_ls = {0};

static bool_t inited = B_FALSE;
static XPLMFlightLoopID bp_floop = NULL;
static struct {
    char path[512];
    acf_t info;
} idle_aircraft;

/* Stable semantic values, deliberately independent of pushback_step_t. */
typedef enum {
    NW_IDLE = 0, NW_APPROACH = 1, NW_CAPTURE_PREP = 2,
    NW_WINCH_LOADING = 3, NW_CAPTURED_PRE_LIFT = 4, NW_LIFTING = 5,
    NW_CARRIED_STILL = 6, NW_CARRIED_MOVING = 7, NW_PARTIAL_HELD = 8,
    NW_LOWERING = 9, NW_UNGRABBING = 10, NW_WAIT_DISCONNECT = 11,
    NW_WINCH_ROLL_OFF = 12, NW_RELEASED_CLEARING = 13,
    NW_COMPLETED = 14, NW_INVALID_STATE = 15
} nw_phase_t;

enum { NW_XP = 0, NW_HOLD = 1, NW_RATE = 2, NW_INVALID = 3 };
enum {
    NW_READY = 1 << 0, NW_CUSTODY = 1 << 1, NW_FULLY_LIFTED = 1 << 2,
    NW_RECONNECT = 1 << 3, NW_END_REQUESTED = 1 << 4,
    NW_MASTER = 1 << 5, NW_RATE_HELD_SAMPLE = 1 << 6
};
enum { NW_STATUS_COUNT = 17 };
typedef char nw_int_word_size[(sizeof(int) == sizeof(uint32_t)) ? 1 : -1];

/* Never feeds the controller, and survives bp_state_init's memset. */
static struct {
    int snapshot[NW_STATUS_COUNT];
    uint32_t boot_token[4];
    uint64_t epoch, revision;
    bool_t booted, boot_ok, enabled, basis_valid, exhausted;
    bool_t custody, fully_lifted, reconnect, end_requested, terminal;
    bool_t rate_window;
    int nosegear_index, lift_kind, rate_sample_cycle;
    nw_phase_t phase;
    bp_nosewheel_status_reason_t reason, fault;
} nw_status = { .nosegear_index = -1, .lift_kind = -1,
    .rate_sample_cycle = -1 };

static bool_t
nw_boot_identity(void)
{
#if IBM
    if (BCryptGenRandom(NULL, (PUCHAR)nw_status.boot_token,
        sizeof(nw_status.boot_token), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return (B_FALSE);
#elif APL
    arc4random_buf(nw_status.boot_token, sizeof(nw_status.boot_token));
#else
    int fd = open("/dev/urandom", O_RDONLY | O_NONBLOCK);
    ssize_t n;

    if (fd < 0)
        return (B_FALSE);
    n = read(fd, nw_status.boot_token, sizeof(nw_status.boot_token));
    close(fd);
    if (n != (ssize_t)sizeof(nw_status.boot_token))
        return (B_FALSE);
#endif
    return ((nw_status.boot_token[0] | nw_status.boot_token[1] |
        nw_status.boot_token[2] | nw_status.boot_token[3]) != 0);
}

static void
nw_close_rate(void)
{
    nw_status.rate_window = B_FALSE;
    nw_status.rate_sample_cycle = -1;
}

static void
nw_fault(bp_nosewheel_status_reason_t reason)
{
    nw_status.fault = reason;
    nw_close_rate();
}

static void
nw_advance(uint64_t *counter)
{
    if (*counter == UINT64_MAX) {
        nw_status.exhausted = B_TRUE;
        nw_fault(BP_NW_CONTRACT_NOT_READY);
    } else {
        (*counter)++;
    }
}

static int
nw_word(uint32_t word)
{
    int result;

    /* IntArray words carry bit patterns, not signed numeric conversions. */
    memcpy(&result, &word, sizeof(result));
    return (result);
}

static void
nw_publish(void)
{
    int s[NW_STATUS_COUNT] = {0};
    int cycle, flags, mode;
    nw_phase_t phase = nw_status.phase;
    bp_nosewheel_status_reason_t reason = nw_status.reason;
    bool_t ready;

    if (!nw_status.booted)
        return;
    nw_advance(&nw_status.revision);
    cycle = XPLMGetCycleNumber();
    ready = nw_status.boot_ok && !nw_status.exhausted &&
        nw_status.enabled && nw_status.basis_valid;
    flags = (ready ? NW_READY : 0) | (!slave_mode ? NW_MASTER : 0) |
        (nw_status.reconnect ? NW_RECONNECT : 0) |
        (nw_status.end_requested ? NW_END_REQUESTED : 0);
    mode = nw_status.rate_window ? NW_RATE :
        (nw_status.custody ? NW_HOLD : NW_XP);

    if (nw_status.fault != BP_NW_NONE) {
        mode = NW_INVALID;
        phase = NW_INVALID_STATE;
        reason = nw_status.fault;
    } else if (nw_status.terminal) {
        mode = NW_XP;
        phase = NW_COMPLETED;
    } else if (!ready) {
        mode = NW_INVALID;
        phase = NW_INVALID_STATE;
        if (reason == BP_NW_NONE)
            reason = BP_NW_CONTRACT_NOT_READY;
    }
    /* draw_tugs also refreshes position on MIN_STEP_TIME frames. */
    if (mode == NW_HOLD && nw_status.fully_lifted &&
        (phase == NW_CARRIED_STILL || phase == NW_CARRIED_MOVING)) {
        if (bp_ls.tug == NULL || !isfinite(bp_ls.tug->pos.spd)) {
            mode = NW_INVALID;
            phase = NW_INVALID_STATE;
            reason = BP_NW_INVALID_GEOMETRY;
        } else {
            phase = bp_ls.tug->pos.spd == 0 ? NW_CARRIED_STILL :
                NW_CARRIED_MOVING;
        }
    }
    if (slave_mode) {
        mode = NW_INVALID;
        phase = NW_INVALID_STATE;
        reason = BP_NW_UNSUPPORTED_SLAVE;
    } else if (bp_ls.tug != NULL && (bp_ls.tug->info->anim_debug ||
        bp_ls.tug->info->quick_debug)) {
        mode = NW_INVALID;
        phase = NW_INVALID_STATE;
        reason = BP_NW_DEBUG_MODE;
    }
    if (!nw_status.boot_ok || nw_status.exhausted) {
        flags &= ~NW_READY;
        mode = NW_INVALID;
        phase = NW_INVALID_STATE;
        reason = BP_NW_CONTRACT_NOT_READY;
    }
    if (mode == NW_HOLD || mode == NW_RATE) {
        flags |= NW_CUSTODY;
        if (nw_status.fully_lifted)
            flags |= NW_FULLY_LIFTED;
    }
    if (mode == NW_RATE && nw_status.rate_sample_cycle != cycle)
        flags |= NW_RATE_HELD_SAMPLE;

    s[0] = 1;
    s[1] = mode;
    s[2] = phase;
    s[3] = flags;
    s[4] = nw_status.basis_valid ? nw_status.nosegear_index : -1;
    s[5] = nw_status.lift_kind;
    for (unsigned i = 0; i < 4; i++)
        s[6 + i] = nw_word(nw_status.boot_token[i]);
    s[10] = nw_word((uint32_t)nw_status.epoch);
    s[11] = nw_word((uint32_t)(nw_status.epoch >> 32));
    s[12] = nw_word((uint32_t)nw_status.revision);
    s[13] = nw_word((uint32_t)(nw_status.revision >> 32));
    s[14] = cycle;
    s[15] = mode == NW_RATE ? nw_status.rate_sample_cycle : -1;
    s[16] = reason;
    /* SDK getters only copy this committed array, on the main thread. */
    memcpy(nw_status.snapshot, s, sizeof(s));
}

static void
nw_clear_authority(void)
{
    nw_close_rate();
    nw_status.custody = B_FALSE;
    nw_status.fully_lifted = B_FALSE;
}

void
bp_nosewheel_status_invalidate(bp_nosewheel_status_reason_t reason)
{
    nw_advance(&nw_status.epoch);
    nw_clear_authority();
    nw_status.basis_valid = B_FALSE;
    nw_status.nosegear_index = -1;
    nw_status.lift_kind = -1;
    nw_status.terminal = B_FALSE;
    nw_status.reconnect = B_FALSE;
    nw_status.end_requested = B_FALSE;
    if (reason == BP_NW_PROVIDER_DISABLED || reason == BP_NW_CORE_RELOAD)
        nw_status.enabled = B_FALSE;
    /* Disable is nested inside reload; retain the more specific cause. */
    if (reason != BP_NW_PROVIDER_DISABLED ||
        nw_status.reason != BP_NW_CORE_RELOAD)
        nw_status.reason = reason;
    nw_status.fault = nw_status.reason;
    nw_publish();
}

void
bp_nosewheel_status_enable(void)
{
    nw_status.enabled = B_TRUE;
    nw_status.reason = BP_NW_NONE;
    nw_status.fault = BP_NW_NONE;
    nw_status.terminal = B_FALSE;
    nw_status.phase = NW_IDLE;
    nw_publish();
}

static void
nw_reset_basis(void)
{
    nw_clear_authority();
    nw_status.basis_valid = B_FALSE;
    nw_status.nosegear_index = -1;
    nw_status.lift_kind = -1;
    if (!nw_status.terminal)
        nw_status.phase = NW_IDLE;
    nw_publish();
}

static void
nw_basis_ready(void)
{
    nw_status.basis_valid = bp.acf.nw_i >= 0 && bp.acf.nw_i < 10 &&
        bp.acf.n_gear > 1 && isfinite(bp.acf.nw_len) &&
        bp.acf.nw_len >= 0 && isfinite(bp.acf.nw_z) &&
        isfinite(bp.acf.tirrad) && bp.acf.tirrad > 0;
    nw_status.nosegear_index = nw_status.basis_valid ? bp.acf.nw_i : -1;
    if (!nw_status.basis_valid)
        nw_fault(BP_NW_INVALID_GEOMETRY);
    nw_publish();
}

static void
nw_new_operation(bool_t reconnect)
{
    nw_advance(&nw_status.epoch);
    nw_close_rate();
    nw_status.fully_lifted = B_FALSE;
    if (!reconnect)
        nw_status.custody = B_FALSE;
    nw_status.reconnect = reconnect;
    nw_status.end_requested = B_FALSE;
    nw_status.terminal = B_FALSE;
    nw_status.reason = BP_NW_NONE;
    nw_status.fault = nw_status.basis_valid ? BP_NW_NONE :
        BP_NW_INVALID_GEOMETRY;
    nw_status.phase = reconnect ? NW_CAPTURE_PREP : NW_APPROACH;
    nw_publish();
}

static void
nw_end_window(void)
{
    nw_close_rate();
    if (nw_status.custody && !nw_status.fully_lifted)
        nw_status.phase = NW_PARTIAL_HELD;
    else if (nw_status.fully_lifted && bp_ls.tug != NULL &&
        isfinite(bp_ls.tug->pos.spd))
        nw_status.phase = bp_ls.tug->pos.spd == 0 ? NW_CARRIED_STILL :
            NW_CARRIED_MOVING;
    else if (nw_status.fully_lifted)
        nw_fault(BP_NW_INVALID_GEOMETRY);
}

static void
nw_end_requested(void)
{
    nw_end_window();
    nw_status.end_requested = B_TRUE;
    nw_status.reason = BP_NW_SOFT_END;
    nw_publish();
}

static void
nw_completed(void)
{
    nw_clear_authority();
    if (!nw_status.terminal) {
        if (nw_status.fault != BP_NW_NONE)
            nw_status.reason = nw_status.fault;
        else if (nw_status.reason == BP_NW_NONE && bp_started)
            nw_status.reason = BP_NW_NORMAL_COMPLETE;
    }
    nw_status.fault = BP_NW_NONE;
    nw_status.terminal = B_TRUE;
    nw_status.phase = NW_COMPLETED;
    nw_publish();
}

static void
nw_phase(nw_phase_t phase)
{
    nw_close_rate();
    nw_status.phase = phase;
}

static bool_t
nw_tug_basis(void)
{
    const tug_info_t *ti;
    double platform, wall_offset;

    if (!nw_status.basis_valid || bp_ls.tug == NULL) {
        nw_fault(BP_NW_INVALID_GEOMETRY);
        return (B_FALSE);
    }
    ti = bp_ls.tug->info;
/* BP_TOWBAR_BEGIN */
    if (ti->lift_type == LIFT_TOWBAR) {
        /* V1 only describes lifting mechanisms. A towbar never owns
         * the rolling angle, and uses the existing XP passthrough. */
        nw_status.lift_kind = -1;
        nw_clear_authority();
        return (B_TRUE);
    }
/* BP_TOWBAR_END */
    if ((ti->lift_type != LIFT_GRAB && ti->lift_type != LIFT_WINCH) ||
        !isfinite(ti->lift_height) || ti->lift_height <= 0) {
        nw_fault(BP_NW_INVALID_GEOMETRY);
        return (B_FALSE);
    }
    nw_status.lift_kind = ti->lift_type == LIFT_GRAB ? 0 : 1;
    if (ti->lift_type == LIFT_WINCH) {
        platform = ti->lift_wall_z - ti->plat_z;
        if (!isfinite(ti->plat_h) || ti->plat_h < 0 ||
            !isfinite(platform) || platform <= 0 ||
            !isfinite(bp_ls.tug->tirrad) || bp_ls.tug->tirrad <= 0 ||
            (ti->lift_wall_loc != LIFT_WALL_FRONT &&
            ti->lift_wall_loc != LIFT_WALL_CENTER &&
            ti->lift_wall_loc != LIFT_WALL_BACK)) {
            nw_fault(BP_NW_INVALID_GEOMETRY);
            return (B_FALSE);
        }
        wall_offset = ti->lift_wall_loc == LIFT_WALL_FRONT ?
            bp_ls.tug->tirrad : (ti->lift_wall_loc == LIFT_WALL_BACK ?
            -bp_ls.tug->tirrad : 0);
        if (!isfinite(platform - wall_offset) ||
            platform - wall_offset <= 0) {
            nw_fault(BP_NW_INVALID_GEOMETRY);
            return (B_FALSE);
        }
    }
    return (B_TRUE);
}

static void
nw_captured(void)
{
    nw_phase(NW_CAPTURED_PRE_LIFT);
    if (nw_tug_basis()) {
        nw_status.custody = B_TRUE;
        nw_status.fault = BP_NW_NONE;
    }
}

static void
nw_support_written(double lift, double fraction, bool_t lowering)
{
    if (!nw_tug_basis() || !isfinite(lift) ||
        lift < bp.acf.nw_len || !isfinite(fraction)) {
        nw_fault(BP_NW_INVALID_GEOMETRY);
        return;
    }
    if (lift > bp.acf.nw_len)
        nw_status.custody = B_TRUE;
    if (lowering) {
        if (fraction < 1)
            nw_status.fully_lifted = B_FALSE;
    } else if (fraction == 1) {
        nw_status.fully_lifted = B_TRUE;
        if (!isfinite(bp_ls.tug->pos.spd)) {
            nw_fault(BP_NW_INVALID_GEOMETRY);
            return;
        }
        nw_status.phase = bp_ls.tug->pos.spd == 0 ? NW_CARRIED_STILL :
            NW_CARRIED_MOVING;
    }
    nw_status.fault = BP_NW_NONE;
}

static bool_t
nw_winch_geometry(double total, double distance, double platform)
{
    if (!nw_tug_basis() || !isfinite(total) || total <= 0 ||
        !isfinite(platform) || platform <= 0 ||
        !isfinite(distance)) {
        nw_fault(BP_NW_INVALID_GEOMETRY);
        return (B_FALSE);
    }
    return (B_TRUE);
}

static void
nw_rate_written(nw_phase_t phase)
{
    float rate = bp.anim.nosewheel_rot_spd;

    nw_phase(phase);
    if (!nw_tug_basis() || nw_status.lift_kind != 1)
        return;
    nw_status.custody = B_TRUE;
    nw_status.fully_lifted = B_FALSE;
    if (!isfinite(rate) || (phase == NW_WINCH_LOADING && rate < 0) ||
        (phase == NW_WINCH_ROLL_OFF && rate > 0)) {
        nw_fault(BP_NW_INVALID_RATE);
        return;
    }
    nw_status.fault = BP_NW_NONE;
    nw_status.rate_window = B_TRUE;
    nw_status.rate_sample_cycle = XPLMGetCycleNumber();
}

static void
nw_released(void)
{
    nw_clear_authority();
    nw_status.fault = BP_NW_NONE;
    nw_status.phase = NW_RELEASED_CLEARING;
}

static void
nw_observe_step(void)
{
    if (bp_ls.tug != NULL)
        (void)nw_tug_basis();
/* BP_TOWBAR_BEGIN */
    if (bp_ls.tug != NULL && bp_ls.tug->info->lift_type == LIFT_TOWBAR) {
        nw_phase(bp.step < PB_STEP_GRABBING ? NW_APPROACH :
            bp.step < PB_STEP_WAITING4OK2DISCO ? NW_CAPTURE_PREP :
            NW_RELEASED_CLEARING);
        return;
    }
/* BP_TOWBAR_END */
    switch (bp.step) {
    case PB_STEP_OFF:
        nw_phase(NW_IDLE);
        break;
    case PB_STEP_TUG_LOAD:
    case PB_STEP_START:
    case PB_STEP_DRIVING_UP_CLOSE:
    case PB_STEP_WAITING_FOR_DOORS:
    case PB_STEP_OPENING_CRADLE:
    case PB_STEP_WAITING_FOR_PBRAKE:
    case PB_STEP_DRIVING_UP_CONNECT:
        nw_phase(NW_APPROACH);
        break;
    case PB_STEP_GRABBING:
        nw_phase(NW_CAPTURE_PREP);
        break;
    case PB_STEP_LIFTING:
        nw_phase(late_plan_requested ? NW_CAPTURED_PRE_LIFT : NW_LIFTING);
        break;
    case PB_STEP_CONNECTED:
    case PB_STEP_STARTING:
    case PB_STEP_PUSHING:
    case PB_STEP_STOPPING:
    case PB_STEP_STOPPED:
        if (!nw_status.custody) {
            nw_phase(NW_CAPTURE_PREP);
        } else if (!nw_status.fully_lifted) {
            nw_phase(NW_PARTIAL_HELD);
        } else if (bp_ls.tug == NULL || !isfinite(bp_ls.tug->pos.spd)) {
            nw_fault(BP_NW_INVALID_GEOMETRY);
        } else {
            nw_phase(bp_ls.tug->pos.spd == 0 ? NW_CARRIED_STILL :
                NW_CARRIED_MOVING);
        }
        break;
    case PB_STEP_LOWERING:
        nw_phase(NW_LOWERING);
        break;
    case PB_STEP_UNGRABBING:
        nw_phase(NW_UNGRABBING);
        break;
    case PB_STEP_WAITING4OK2DISCO:
        nw_phase(NW_WAIT_DISCONNECT);
        break;
    case PB_STEP_MOVING_AWAY:
        if (!nw_status.custody)
            nw_phase(NW_RELEASED_CLEARING);
        break;
    case PB_STEP_CLOSING_CRADLE:
    case PB_STEP_STARTING2CLEAR:
    case PB_STEP_MOVING2CLEAR:
    case PB_STEP_CLEAR_SIGNAL:
    case PB_STEP_DRIVING_AWAY:
        if (nw_status.custody)
            nw_fault(BP_NW_INVALID_GEOMETRY);
        else
            nw_phase(NW_RELEASED_CLEARING);
        break;
    }
}

static bool_t cfg_disco_when_done = B_FALSE;
static bool_t cfg_ignore_park_break = B_FALSE;
const char *bp_hint_status_str = NULL;

/* An automatic movement is armed only at STARTING -> PUSHING, never by
 * STOPPING itself (also reachable from manual and pre-motion Soft Stop). */
static struct {
    bool_t armed, stop_requested, fault_handoff, alignment_done, reanchor;
    bool_t terminal_crawl;
    const char *fault;
    double previous_tug_speed;
    double progress_t;
    vect2_t progress_pos, progress_dir;
    motion_envelope_watch_t envelope_watch;
/* BP_TOWBAR_BEGIN */
    bp_bar_speed_t bar_speed;
/* BP_BAR_FINISH_BEGIN */
    bp_bar_finish_t finish;
    motion_envelope_watch_t finish_watch;
/* BP_BAR_FINISH_END */
/* BP_TOWBAR_END */
} motion;

static double
motion_factor(void)
{
    if (!motion.armed || motion.alignment_done || !bp_started || slave_mode ||
        push_manual.active || push_manual.requested || bp_ls.tug == NULL ||
        (bp.step != PB_STEP_PUSHING && bp.step != PB_STEP_STOPPING) ||
        list_head(&bp_ls.tug->segs) != NULL)
        return 1;
    return bp.automatic_push_speed_factor;
}

static void
motion_disarm_watch(void)
{
    motion.progress_t = NAN;
    memset(&motion.envelope_watch, 0, sizeof(motion.envelope_watch));
    bp.motion_brake_force = NAN;
/* BP_TOWBAR_BEGIN */
    motion.bar_speed = (bp_bar_speed_t){0};
/* BP_BAR_FINISH_BEGIN */
    motion.finish_watch = (motion_envelope_watch_t){0};
/* BP_BAR_FINISH_END */
/* BP_TOWBAR_END */
}

static void
motion_reset(void)
{
    memset(&motion, 0, sizeof(motion));
    motion.previous_tug_speed = NAN;
    bp.motion_integral = 0;
    motion_disarm_watch();
}

bool_t
bp_motion_fault_held(void)
{
    return motion.fault != NULL;
}

const char *
bp_motion_fault_reason(void)
{
    return motion.fault_handoff ? NULL : motion.fault;
}

/* Reasons are persistent string literals and can also be used by the UI. */
static void
motion_fault(const char *reason)
{
    motion.terminal_crawl = B_FALSE;
    if (!motion.fault) {
        motion.fault = reason;
        logMsg(BP_WARN_LOG "%s", reason);
        XPLMSpeakString(_(reason));
    }
    bp_hint_status_str = _(motion.fault);
    bp.motion_integral = 0;
    motion_disarm_watch();
}

static struct {
    bp_telemetry_t writer;
    double published_factor, frame_factor;
    double motion_limit_mps, motion_distance_m, motion_decel_mps2;
    double motion_requested_force_n;
    double motion_reaction_s;
    double route_steer_cmd_deg;
    double nosewheel_steer_request_deg;
    double target_speed_raw_mps;
    double target_speed_limited_mps;
    double max_accel_cmd_mps2;
    double force_limit_n;
    double turn_profile_progress_m;
    double turn_profile_total_m;
    double turn_profile_target_deg;
    double controller_target_steer_deg;
    double tail_feedback_steer_deg;
    double tail_feedback_weight;
    double route_path_correction_deg;
    double route_path_weight;
    double route_reference_x_m;
    double route_reference_z_m;
    double route_cross_track_m;
    double route_heading_error_deg;
    double planned_end_x_m;
    double planned_end_z_m;
    double planned_end_heading_deg;
    double main_gear_x_m;
    double main_gear_z_m;
    double tail_x_m;
    double tail_z_m;
    double target_tail_x_m;
    double target_tail_z_m;
    double tail_cross_track_m;
    double tail_along_remaining_m;
    double final_heading_error_deg;
    double applied_steer_cmd_deg;
    bool_t command_active;
    bool_t decelerating;
} bp_telem = {0};

bool_t tug_starts_next_plane = B_FALSE;
bool_t tug_auto_start = B_FALSE;
static int previous_beacon;
bool_t tug_pending_mode;

push_manual_t push_manual = {0};

static XPWidgetID bp_hint_status = NULL;
const char *bp_hint_previous_status_str = NULL;

static bool_t read_acf_file_info(void);
static const acf_t *idle_aircraft_info(void);

static float bp_run(float elapsed, float elapsed2, int counter, void *refcon);

static void bp_complete(void);
static void bp_tug_failed(const char *msg);
/* BP_TOWBAR_BEGIN */
static bool_t is_towbar(void);
static bool_t motion_observation_valid(void);
/* BP_TOWBAR_END */

static void tug_pos_update(vect2_t my_pos, double my_hdg, bool_t pos_only);

static double aircraft_nose_forward_offset(void);

static double route_distance_remaining(void);

static void disco_intf_hide(void);

static void main_intf_show(void);

void main_intf_hide(void);

static int disco_handler(XPLMCommandRef, XPLMCommandPhase, void *);
static int clear_ack_handler(XPLMCommandRef, XPLMCommandPhase, void *);
static int recon_handler(XPLMCommandRef, XPLMCommandPhase, void *);

static bool_t bp_run_push_manual(void);

void acf_plg_debut(void);
void acf_plg_fini(void);

static char current_icao[8] = {0};

static bool_t radio_volume_warn = B_FALSE;

static const acf_info_t incompatible_acf[] = {
        {.acf = NULL, .author = NULL}
};

static const char *const bp_step_names[] = {
    "off",
    "tug_load",
    "start",
    "driving_up_close",
    "waiting_for_doors",
    "opening_cradle",
    "waiting_for_parking_brake",
    "driving_up_connect",
    "grabbing",
    "lifting",
    "connected",
    "starting",
    "pushing",
    "stopping",
    "stopped",
    "lowering",
    "ungrabbing",
    "waiting_to_disconnect",
    "moving_away",
    "closing_cradle",
    "starting_to_clear",
    "moving_to_clear",
    "clear_signal",
    "driving_away"
};

static XPLMCommandRef disco_cmd = NULL;
static XPLMCommandRef clear_ack_cmd = NULL;
static XPLMCommandRef recon_cmd = NULL;
static button_t disco_buttons[] = {
        {.filename = "disconnect.png", .vk = -1, .tex = 0, .tex_data = NULL},
        {.filename = "reconnect.png", .vk = -1, .tex = 0, .tex_data = NULL},
        {.filename = NULL},
};

static button_t magic_buttons[] = {
        {.filename = "planner.png", .vk = -1, .tex = 0, .tex_data = NULL, .wind_id = NULL},
        {.filename = "conn_first_mb.png", .vk = -1, .tex = 0, .tex_data = NULL, .wind_id = NULL},
        {.filename = "push-back.png", .vk = -1, .tex = 0, .tex_data = NULL, .wind_id = NULL},
        {.filename = "status.png", .vk = -1, .tex = 0, .tex_data = NULL, .wind_id = NULL},
        {.filename = NULL},
};

static struct
{
    int exclusion_started;
    int plg_status;
    XPLMPluginID plg_id;
} acf_tracker_plg_exclude = {0, 0, -1};

/*
 * This flag is set by the planner if the user clicked on the "connect first"
 * button. This commands us to start pushback without a plan, but stop just
 * short of actually starting to move the aircraft. This is used when the
 * pushback direction isn't known ahead of time and the tower assigns the
 * direction at the last moment. The user can attach the tug and wait for
 * pushback clearance, then do a quick plan and immediately commence pushing.
 */
bool_t late_plan_requested = B_FALSE;

static double
max_steer_angle(void) {
    switch (dr_geti(&drs.rwy_friction)) {
        case RWY_FRICTION_MED:
            return (50);
        case RWY_FRICTION_POOR:
            return (35);
        default:
            return (bp_xp_ver < 11000 ? 50 : 75);
    }
}

static bool_t
pbrake_is_set(void) {
    bool_t result;

    if(slave_mode && pb_set_override) 
        return pb_set_remote;

    if (drs.pbrake_is_custom) {
        result = (dr_getf(&drs.pbrake) != 0);
    } else {
        result = (dr_getf(&drs.pbrake) != 0 || dr_getf(&drs.pbrake_rat) != 0);
    }
    return result;
}

/*
 * X-Plane 12.2 replaced parking_brake_ratio with wheel_brake_ratio, but the
 * replacement reports pressure requested at the master cylinder.  That
 * pressure can come from BetterPushback's own temporary toe-brake hold, so it
 * is not an independent parking-brake indication for the Fast disconnect
 * handoff.  Use the parking-brake control itself, or the hydraulic parking
 * valve on aircraft configured with one.  Keep the legacy detector above
 * unchanged for the established non-Fast workflow.
 */
static bool_t
fast_pbrake_is_set(void)
{
    if (slave_mode && pb_set_override)
        return (pb_set_remote);

    if (drs.pbrake_is_custom)
        return (dr_getf(&drs.pbrake) != 0);
    if (dr_getf(&drs.pbrake) != 0)
        return (B_TRUE);
    if (bp_xp_ver >= 12200)
        return (dr_geti(&drs.pbrake_trap) != 0 &&
            dr_geti(&drs.pbrake_valve) != 0);
    return (dr_getf(&drs.pbrake_rat) != 0);
}

static bool_t
fast_pedal_release_observable(void)
{
    if (drs.pbrake_is_custom)
        return (B_FALSE);
    if (bp_xp_ver < 12200)
        return (B_TRUE);
    return (dr_geti(&drs.pbrake_trap) != 0);
}

static const char *
telemetry_step_name(pushback_step_t step)
{
    if (step < 0 || (unsigned)step >= sizeof(bp_step_names) /
        sizeof(bp_step_names[0]))
        return ("unknown");
    return (bp_step_names[step]);
}

static void
telemetry_begin_frame(void)
{
    bp_telem.frame_factor = motion_factor();
    bp_telem.motion_limit_mps = bp_telem.motion_distance_m = NAN;
    bp_telem.motion_requested_force_n = NAN;
    bp_telem.motion_decel_mps2 = bp_telem.motion_reaction_s = NAN;
    bp_telem.route_steer_cmd_deg = NAN;
    bp_telem.nosewheel_steer_request_deg = NAN;
    bp_telem.target_speed_raw_mps = NAN;
    bp_telem.target_speed_limited_mps = NAN;
    bp_telem.max_accel_cmd_mps2 = NAN;
    bp_telem.force_limit_n = NAN;
    bp_telem.turn_profile_progress_m = NAN;
    bp_telem.turn_profile_total_m = NAN;
    bp_telem.turn_profile_target_deg = NAN;
    bp_telem.controller_target_steer_deg = NAN;
    bp_telem.tail_feedback_steer_deg = NAN;
    bp_telem.tail_feedback_weight = NAN;
    bp_telem.route_path_correction_deg = NAN;
    bp_telem.route_path_weight = NAN;
    bp_telem.route_reference_x_m = NAN;
    bp_telem.route_reference_z_m = NAN;
    bp_telem.route_cross_track_m = NAN;
    bp_telem.route_heading_error_deg = NAN;
    bp_telem.planned_end_x_m = NAN;
    bp_telem.planned_end_z_m = NAN;
    bp_telem.planned_end_heading_deg = NAN;
    bp_telem.main_gear_x_m = NAN;
    bp_telem.main_gear_z_m = NAN;
    bp_telem.tail_x_m = NAN;
    bp_telem.tail_z_m = NAN;
    bp_telem.target_tail_x_m = NAN;
    bp_telem.target_tail_z_m = NAN;
    bp_telem.tail_cross_track_m = NAN;
    bp_telem.tail_along_remaining_m = NAN;
    bp_telem.final_heading_error_deg = NAN;
    bp_telem.applied_steer_cmd_deg = NAN;
    bp_telem.command_active = B_FALSE;
    bp_telem.decelerating = B_FALSE;
}

void
bp_get_ground_ops_metrics(double *speed_mps, bool_t *speed_valid,
    double *distance_remaining_m, bool_t *distance_valid)
{
    if (speed_mps != NULL)
        *speed_mps = 0;
    if (speed_valid != NULL)
        *speed_valid = B_FALSE;
    if (distance_remaining_m != NULL)
        *distance_remaining_m = 0;
    if (distance_valid != NULL)
        *distance_valid = B_FALSE;
    if (!bp_started)
        return;

    if (speed_mps != NULL)
        *speed_mps = fabs(bp.cur_pos.spd);
    if (speed_valid != NULL)
        *speed_valid = isfinite(bp.cur_pos.spd) ? B_TRUE : B_FALSE;
    if (bp.step == PB_STEP_PUSHING && list_head(&bp.segs) != NULL) {
        double remaining = route_distance_remaining();

        if (distance_remaining_m != NULL) {
            *distance_remaining_m = MAX(remaining, 0);
        }
        if (distance_valid != NULL && isfinite(remaining))
            *distance_valid = B_TRUE;
    }
}

bool_t
bp_request_pause(void)
{
    if (!bp_started || slave_mode || push_manual.active ||
        bp.step != PB_STEP_PUSHING || bp.pause_requested || motion.fault) {
        return (B_FALSE);
    }

    bp.pause_requested = B_TRUE;
    bp.pause_hold = B_FALSE;
    logMsg(BP_INFO_LOG "Automatic push pause requested; preserving route");
    return (B_TRUE);
}

bool_t
bp_request_resume(void)
{
    if (!bp_started || slave_mode || push_manual.active ||
        bp.step != PB_STEP_PUSHING || !bp.pause_requested || motion.fault ||
        (!cfg_ignore_park_break && pbrake_is_set())) {
        return (B_FALSE);
    }

    bp.pause_requested = B_FALSE;
    bp.pause_hold = B_FALSE;
    logMsg(BP_INFO_LOG "Automatic push resume requested; continuing route");
    return (B_TRUE);
}

bool_t
bp_pause_is_requested(void)
{
    return (bp_started && bp.step == PB_STEP_PUSHING &&
        bp.pause_requested);
}

bool_t
bp_pause_is_held(void)
{
    return (bp_pause_is_requested() && bp.pause_hold);
}

bool_t
bp_can_replan(void)
{
    return (bp_started && !slave_mode && !push_manual.active &&
        bp.step == PB_STEP_CONNECTED && pbrake_is_set() &&
        list_head(&bp.segs) != NULL && !bp_cam_is_running());
}

bool_t
bp_is_awaiting_plan(void)
{
    return (bp_started && bp.awaiting_plan);
}

static void
telemetry_sanitize_name(const char *input, char *output, size_t capacity)
{
    size_t j = 0;

    if (capacity == 0)
        return;
    for (size_t i = 0; input != NULL && input[i] != '\0' &&
        j + 1 < capacity; i++) {
        char c = input[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_') {
            output[j++] = c;
        } else if (c == '.') {
            output[j++] = '_';
        }
    }
    if (j == 0 && capacity > 1) {
        output[0] = 't';
        output[1] = '\0';
    } else {
        output[j] = '\0';
    }
}

static void
telemetry_start_impl(bool_t reset_frame)
{
    bp_telemetry_close(&bp_telem.writer);
    if (reset_frame)
        telemetry_begin_frame();

    if (!BP_ENABLE_RUNTIME_TELEMETRY)
        return;

    char aircraft_file[512] = {0}, aircraft_path[512] = {0};
    char aircraft_icao[16] = {0}, tug_name[128] = {0};
    char timestamp[32] = {0}, filename[256];
    char *directory, *path = NULL;
    bool_t is_directory = B_FALSE;
    bp_telemetry_metadata_t metadata;
    dr_t icao_dr;
    time_t wall_time;
    struct tm *local_time;

    directory = mkpathname(bp_xpdir, "Output", "BetterPushback",
        "telemetry", NULL);
    if (file_exists(directory, &is_directory)) {
        if (!is_directory) {
            logMsg(BP_ERROR_LOG "Telemetry path is not a directory: %s",
                directory);
            free(directory);
            return;
        }
    } else if (!create_directory_recursive(directory)) {
        logMsg(BP_ERROR_LOG "Cannot create telemetry directory %s: %s",
            directory, strerror(errno));
        free(directory);
        return;
    }

    XPLMGetNthAircraftModel(0, aircraft_file, aircraft_path);
    fdr_find(&icao_dr, "sim/aircraft/view/acf_ICAO");
    dr_gets(&icao_dr, aircraft_icao, sizeof(aircraft_icao));
    telemetry_sanitize_name(bp_ls.tug->info->tug_name, tug_name,
        sizeof(tug_name));

    wall_time = time(NULL);
    local_time = localtime(&wall_time);
    if (local_time != NULL)
        strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", local_time);
    else
        strlcpy(timestamp, "unknown_time", sizeof(timestamp));

    for (unsigned suffix = 0; suffix < 1000; suffix++) {
        if (suffix == 0) {
            snprintf(filename, sizeof(filename), "push_%s_%s.csv",
                timestamp, tug_name);
        } else {
            snprintf(filename, sizeof(filename), "push_%s_%s_%u.csv",
                timestamp, tug_name, suffix);
        }
        free(path);
        path = mkpathname(directory, filename, NULL);
        if (!file_exists(path, NULL))
            break;
        free(path);
        path = NULL;
    }
    if (path == NULL) {
        logMsg(BP_ERROR_LOG "Cannot allocate a unique telemetry filename "
            "in %s", directory);
        free(directory);
        return;
    }
    free(directory);

    memset(&metadata, 0, sizeof(metadata));
    metadata.plugin_version = BP_PLUGIN_VERSION;
    metadata.aircraft_icao = aircraft_icao;
    metadata.aircraft_file = aircraft_file;
    metadata.aircraft_path = aircraft_path;
    metadata.tug_name = bp_ls.tug->info->tug_name;
    metadata.aircraft_mass_kg = dr_getf(&drs.acf_mass);
    metadata.aircraft_mtow_kg = dr_getf(&drs.mtow);
    metadata.aircraft_wheelbase_m = bp.veh.wheelbase;
    metadata.aircraft_tail_arm_m = NAN;
    metadata.aircraft_max_steer_deg = bp.veh.max_steer;
    metadata.effective_max_fwd_speed_mps = bp.veh.max_fwd_spd;
    metadata.effective_max_rev_speed_mps = bp.veh.max_rev_spd;
    if (bp_telem.frame_factor > 1) {
        metadata.effective_max_fwd_speed_mps *= bp_telem.frame_factor;
        metadata.effective_max_rev_speed_mps *= bp_telem.frame_factor;
    }
    metadata.push_start_accel_ramp_time_s = NAN;
    metadata.push_start_jerk_limit_mps3 = NAN;
    metadata.turn_profile_transition_m = NAN;
    metadata.turn_profile_steer_rate_dps = NAN;
    metadata.route_path_deadband_deg = NAN;
    metadata.route_path_max_correction_deg = NAN;
    metadata.route_path_terminal_fade_m = NAN;
    metadata.tug_mass_kg = bp_ls.tug->info->mass;
    metadata.tug_wheelbase_m = bp_ls.tug->veh.wheelbase;
    metadata.tug_max_steer_deg = bp_ls.tug->veh.max_steer;
    metadata.tug_max_fwd_speed_mps = bp_ls.tug->info->max_fwd_speed;
    metadata.tug_max_rev_speed_mps = bp_ls.tug->info->max_rev_speed;
    metadata.tug_max_tow_fwd_speed_mps =
        bp_ls.tug->info->max_tow_fwd_speed;
    metadata.tug_max_tow_rev_speed_mps =
        bp_ls.tug->info->max_tow_rev_speed;
    metadata.tug_max_accel_mps2 = bp_ls.tug->info->max_accel;
    metadata.tug_max_decel_mps2 = bp_ls.tug->info->max_decel;
    metadata.tug_max_tractive_effort_n = bp_ls.tug->info->max_TE;
    bp_telem.published_factor = bp_telem.frame_factor;

    if (!bp_telemetry_open(&bp_telem.writer, path, &metadata,
        TELEMETRY_SAMPLE_HZ)) {
        logMsg(BP_ERROR_LOG "Cannot open telemetry file %s: %s", path,
            strerror(errno));
    } else {
        logMsg(BP_INFO_LOG "Recording pushback telemetry to %s", path);
    }
    free(path);
}

static void
telemetry_start(void)
{
    telemetry_start_impl(B_TRUE);
}

static void
telemetry_refresh_speed_limits(void)
{
    if (!BP_ENABLE_RUNTIME_TELEMETRY || bp_telem.writer.fp == NULL)
        return;
    if (bp_telem.frame_factor != bp_telem.published_factor) {
        /* Keep CSV metadata truthful after a mode switch; preserve this frame. */
        telemetry_start_impl(B_FALSE);
    }
}

static void
telemetry_record(bool_t force)
{
    telemetry_refresh_speed_limits();
    if (!BP_ENABLE_RUNTIME_TELEMETRY || bp_telem.writer.fp == NULL)
        return;

    bp_telemetry_sample_t sample = {
        .segment_backward = -1,
        .segment_end_distance_m = NAN,
        .segment_end_heading_deg = NAN,
        .segment_radius_m = NAN,
        .turn_profile_progress_m = NAN,
        .turn_profile_total_m = NAN,
        .turn_profile_target_deg = NAN,
        .controller_target_steer_deg = NAN,
        .tail_feedback_steer_deg = NAN,
        .tail_feedback_weight = NAN,
        .planned_end_x_m = NAN,
        .planned_end_z_m = NAN,
        .planned_end_heading_deg = NAN,
        .main_gear_x_m = NAN,
        .main_gear_z_m = NAN,
        .tail_x_m = NAN,
        .tail_z_m = NAN,
        .target_tail_x_m = NAN,
        .target_tail_z_m = NAN,
        .tail_cross_track_m = NAN,
        .tail_along_remaining_m = NAN,
        .final_heading_error_deg = NAN,
        .applied_steer_cmd_deg = NAN,
        .tug_x_m = NAN,
        .tug_z_m = NAN,
        .tug_heading_deg = NAN,
        .tug_speed_mps = NAN,
        .tug_steer_deg = NAN,
        .tug_turn_radius_m = NAN,
        .nosewheel_steer_deg = NAN,
        .tug_aircraft_heading_delta_deg = NAN
    };
    seg_t *segment;
    double nosewheel_steer = NAN;

    segment = list_head(&bp.segs);
    sample.sim_time_s = bp.cur_t;
    sample.step = bp.step;
    sample.step_name = telemetry_step_name(bp.step);
    sample.segment_type = "none";
    if (segment != NULL) {
        sample.segment_type = (segment->type == SEG_TYPE_TURN ? "turn" :
            "straight");
        sample.segment_backward = segment->backward;
        sample.segment_end_distance_m = vect2_dist(bp.cur_pos.pos,
            segment->end_pos);
        sample.segment_end_heading_deg = segment->end_hdg;
        if (segment->type == SEG_TYPE_TURN)
            sample.segment_radius_m = segment->turn.r;
    }

    sample.aircraft_x_m = bp.cur_pos.pos.x;
    sample.aircraft_z_m = bp.cur_pos.pos.y;
    sample.aircraft_heading_deg = bp.cur_pos.hdg;
    sample.aircraft_speed_mps = bp.cur_pos.spd;
    sample.aircraft_accel_mps2 = (bp.d_t > 0 ? bp.d_pos.spd / bp.d_t :
        NAN);
    sample.aircraft_yaw_rate_dps = (bp.d_t > 0 ? bp.d_pos.hdg / bp.d_t :
        NAN);

    if (bp_ls.tug != NULL) {
        sample.tug_x_m = bp_ls.tug->pos.pos.x;
        sample.tug_z_m = bp_ls.tug->pos.pos.y;
        sample.tug_heading_deg = bp_ls.tug->pos.hdg;
        sample.tug_speed_mps = bp_ls.tug->pos.spd;
        sample.tug_steer_deg = bp_ls.tug->cur_steer;
        sample.tug_turn_radius_m =
            tan(DEG2RAD(90 - bp_ls.tug->cur_steer)) *
            bp_ls.tug->veh.wheelbase;
        sample.tug_aircraft_heading_delta_deg = rel_hdg(bp.cur_pos.hdg,
            bp_ls.tug->pos.hdg);
        dr_getvf(&drs.tire_steer_cmd, &nosewheel_steer, bp.acf.nw_i, 1);
    }
    sample.nosewheel_steer_deg = nosewheel_steer;
    sample.command_active = bp_telem.command_active;
    sample.pause_requested = bp.pause_requested;
    sample.pause_held = bp.pause_hold;
    sample.route_steer_cmd_deg = bp_telem.route_steer_cmd_deg;
    sample.nosewheel_steer_request_deg =
        bp_telem.nosewheel_steer_request_deg;
    sample.turn_profile_progress_m = bp_telem.turn_profile_progress_m;
    sample.turn_profile_total_m = bp_telem.turn_profile_total_m;
    sample.turn_profile_target_deg = bp_telem.turn_profile_target_deg;
    sample.controller_target_steer_deg = bp_telem.controller_target_steer_deg;
    sample.tail_feedback_steer_deg = bp_telem.tail_feedback_steer_deg;
    sample.tail_feedback_weight = bp_telem.tail_feedback_weight;
    sample.route_path_correction_deg = bp_telem.route_path_correction_deg;
    sample.route_path_weight = bp_telem.route_path_weight;
    sample.route_reference_x_m = bp_telem.route_reference_x_m;
    sample.route_reference_z_m = bp_telem.route_reference_z_m;
    sample.route_cross_track_m = bp_telem.route_cross_track_m;
    sample.route_heading_error_deg = bp_telem.route_heading_error_deg;
    sample.planned_end_x_m = bp_telem.planned_end_x_m;
    sample.planned_end_z_m = bp_telem.planned_end_z_m;
    sample.planned_end_heading_deg = bp_telem.planned_end_heading_deg;
    sample.main_gear_x_m = bp_telem.main_gear_x_m;
    sample.main_gear_z_m = bp_telem.main_gear_z_m;
    sample.tail_x_m = bp_telem.tail_x_m;
    sample.tail_z_m = bp_telem.tail_z_m;
    sample.target_tail_x_m = bp_telem.target_tail_x_m;
    sample.target_tail_z_m = bp_telem.target_tail_z_m;
    sample.tail_cross_track_m = bp_telem.tail_cross_track_m;
    sample.tail_along_remaining_m = bp_telem.tail_along_remaining_m;
    sample.final_heading_error_deg = bp_telem.final_heading_error_deg;
    sample.applied_steer_cmd_deg = bp_telem.applied_steer_cmd_deg;
    sample.target_speed_raw_mps = bp_telem.target_speed_raw_mps;
    sample.target_speed_limited_mps = bp_telem.target_speed_limited_mps;
    sample.max_accel_cmd_mps2 = bp_telem.max_accel_cmd_mps2;
    sample.decelerating = bp_telem.decelerating;
    sample.applied_force_n = bp.last_force;
    sample.force_limit_n = bp_telem.force_limit_n;
    sample.heading_error_deg = bp.last_mis_hdg;
    sample.left_brake_ratio = dr_getf(&drs.lbrake);
    sample.right_brake_ratio = dr_getf(&drs.rbrake);
    sample.parking_brake_set = pbrake_is_set();
    sample.runway_friction = dr_geti(&drs.rwy_friction);
    sample.frame_dt_s = bp.d_t;
    sample.motion_factor = bp_telem.frame_factor;
    sample.motion_limit_mps = bp_telem.motion_limit_mps;
    sample.motion_requested_force_n = bp_telem.motion_requested_force_n;
    sample.motion_distance_m = bp_telem.motion_distance_m;
    sample.motion_decel_mps2 = bp_telem.motion_decel_mps2;
    sample.motion_reaction_s = bp_telem.motion_reaction_s;
    sample.motion_fault_reason = motion.fault;

    (void)bp_telemetry_write(&bp_telem.writer, &sample, force);
}

static void
telemetry_stop(void)
{
    if (bp_telem.writer.fp == NULL)
        return;
    telemetry_record(B_TRUE);
    bp_telemetry_close(&bp_telem.writer);
    telemetry_begin_frame();
}

/* BP_TRACE_BEGIN */
static int
trace_read_gear_contact(bp_trace_gear_source_t source, int *contact)
{
    int count = dr_getvi(&drs.gear_on_ground, contact, bp.acf.nw_i, 1);
    bp_trace_gear_contact(source, count, contact);
    return count;
}

static void
trace_gear_snapshot(bp_trace_observation_t *o)
{
    int contacts[BP_TRACE_GEAR_SLOTS];
    int n = dr_getvi(&drs.gear_on_ground, contacts, 0, BP_TRACE_GEAR_SLOTS);
    for (int i = 0; i < n && i < BP_TRACE_GEAR_SLOTS; ++i)
        o->gear_on_ground[i] = contacts[i];
    const int nw = bp.acf.nw_i;
    if (nw < 0 || nw >= BP_TRACE_GEAR_SLOTS)
        return;
    o->nose_gear_index = nw;
    float value;
    if (dr_getvf32(&drs.leg_len, &value, nw, 1) == 1)
        o->nose_gear_leg_m = value;
    static dr_t deflection, load;
    if (dr_find(&deflection, "sim/flightmodel2/gear/tire_vertical_deflection_mtr") &&
        dr_getvf32(&deflection, &value, nw, 1) == 1)
        o->nose_gear_deflection_m = value;
    if (dr_find(&load, "sim/flightmodel2/gear/tire_vertical_force_n_mtr") &&
        dr_getvf32(&load, &value, nw, 1) == 1)
        o->nose_gear_vertical_force_n = value;
}

static void
trace_begin_frame(void)
{
    bp_trace_begin();
    if (!bp_trace_enabled())
        return;
    bp_trace_observation_t *o = bp_trace_observation();
    trace_gear_snapshot(o);
    static dr_t p, q, r;
    static bool_t found;
    if (!found)
        found = dr_find(&p, "sim/flightmodel/position/P") &&
            dr_find(&q, "sim/flightmodel/position/Q") &&
            dr_find(&r, "sim/flightmodel/position/R");
    if (found) {
        o->body_p = dr_getf(&p);
        o->body_q = dr_getf(&q);
        o->body_r = dr_getf(&r);
    }
    dr_getvf(&drs.quaternion, o->q_before, 0, 4);
    o->heading_delta = bp.d_pos.hdg;
    o->step_before = bp.step;
    o->wheelbase = bp.veh.wheelbase;
    o->nose_gear_z = bp.acf.nw_z;
    if (bp_ls.tug != NULL) {
        o->tug_hdg_before_run = bp_ls.tug->pos.hdg;
        o->tug_speed_before_run = bp_ls.tug->pos.spd;
    }
}

static void
trace_record_frame(void)
{
    if (!bp_trace_enabled() || bp_ls.tug == NULL)
        return;
    bp_telemetry_sample_t s = {0};
    seg_t *seg = list_head(&bp.segs);
    bp_trace_observation_t *o = bp_trace_observation();
    s.sim_time_s = bp.cur_t;
    s.step = bp.step;
    s.step_name = telemetry_step_name(bp.step);
    s.segment_type = "none";
    s.segment_backward = -1;
    s.segment_end_distance_m = s.segment_end_heading_deg = s.segment_radius_m = NAN;
    if (seg != NULL) {
        s.segment_type = seg->type == SEG_TYPE_TURN ? "turn" : "straight";
        s.segment_backward = seg->backward;
        s.segment_end_distance_m = vect2_dist(bp.cur_pos.pos, seg->end_pos);
        s.segment_end_heading_deg = seg->end_hdg;
        s.segment_radius_m = seg->type == SEG_TYPE_TURN ? seg->turn.r : NAN;
        o->segment_start_x = seg->start_pos.x;
        o->segment_start_z = seg->start_pos.y;
        o->segment_start_hdg = seg->start_hdg;
        o->segment_end_x = seg->end_pos.x;
        o->segment_end_z = seg->end_pos.y;
    }
    s.aircraft_x_m = bp.cur_pos.pos.x;
    s.aircraft_z_m = bp.cur_pos.pos.y;
    s.aircraft_heading_deg = bp.cur_pos.hdg;
    s.aircraft_speed_mps = bp.cur_pos.spd;
    s.aircraft_yaw_rate_dps = bp.d_t > 0 ? bp.d_pos.hdg / bp.d_t : NAN;
    s.tug_x_m = bp_ls.tug->pos.pos.x;
    s.tug_z_m = bp_ls.tug->pos.pos.y;
    s.tug_heading_deg = bp_ls.tug->pos.hdg;
    s.tug_speed_mps = bp_ls.tug->pos.spd;
    s.tug_steer_deg = bp_ls.tug->cur_steer;
    s.nosewheel_steer_deg = NAN;
    dr_getvf(&drs.tire_steer_cmd, &s.nosewheel_steer_deg, bp.acf.nw_i, 1);
    static dr_t actual;
    if (dr_find(&actual, "sim/flightmodel2/gear/tire_steer_actual_deg"))
        dr_getvf(&actual, &o->nosewheel_actual_deg, bp.acf.nw_i, 1);
    s.route_steer_cmd_deg = bp_telem.route_steer_cmd_deg;
    s.nosewheel_steer_request_deg = bp_telem.nosewheel_steer_request_deg;
    s.target_speed_raw_mps = bp_telem.target_speed_raw_mps;
    s.target_speed_limited_mps = bp_telem.target_speed_limited_mps;
    s.applied_force_n = bp.last_force;
    s.force_limit_n = bp_telem.force_limit_n;
    s.frame_dt_s = bp.d_t;
    s.motion_factor = bp_telem.frame_factor;
    s.motion_limit_mps = bp_telem.motion_limit_mps;
    s.motion_requested_force_n = bp_telem.motion_requested_force_n;
    s.motion_distance_m = bp_telem.motion_distance_m;
    s.motion_decel_mps2 = bp_telem.motion_decel_mps2;
    s.motion_reaction_s = bp_telem.motion_reaction_s;
    s.motion_fault_reason = motion.fault;
    s.route_reference_x_m = bp_telem.route_reference_x_m;
    s.route_reference_z_m = bp_telem.route_reference_z_m;
    s.route_cross_track_m = bp_telem.route_cross_track_m;
    s.route_heading_error_deg = bp_telem.route_heading_error_deg;
    s.left_brake_ratio = dr_getf(&drs.lbrake);
    s.right_brake_ratio = dr_getf(&drs.rbrake);
    s.parking_brake_set = pbrake_is_set();
    bp_trace_submit(bp_xpdir, BP_PLUGIN_VERSION, bp_ls.tug->info->tug_name, &s);
}
/* BP_TRACE_END */
/*
 * Checks if ANY engine of the aircraft is running.
 */
static bool_t
eng_is_running(void) {
    int num_engns = MIN(dr_geti(&drs.num_engns), 100);
    int engn_running[num_engns];

    dr_getvi(&drs.engn_running, engn_running, 0, num_engns);
    for (int i = 0; i < num_engns; i++) {
        if (engn_running[i] != 0) {
            return (B_TRUE);
        }
    }
    return (B_FALSE);
}

/*
 * Returns true if the engines may be started during pushback. Engines may
 * be started IF:
 *	1) there are two or more engines (i.e. they are on the wings and
 *	   won't risk hitting the tug.
 *	2) if there is one engine only, it may be started it if is a jet
 *	   engine. Civillian jet engines generally do not have their intake
 *	   on the nose of the aircraft.
 */
static bool_t
eng_ok2start(void) {
    dr_t eng_type_dr;
    int eng_type;

    if (dr_geti(&drs.num_engns) > 1)
        return (B_TRUE);

    fdr_find(&eng_type_dr, "sim/aircraft/prop/acf_en_type");
    eng_type = dr_geti(&eng_type_dr);

    /*
     * From X-Plane's DataRefs.txt, the engine types are:
     *	0=recip carb		(prop, not OK to start)
     *	1=recip injected	(prop, not OK to start)
     *	2=free turbine		(prop, not OK to start)
     *	3=electric		(prop, not OK to start)
     *	4=lo bypass jet		(jet, OK to start)
     *	5=hi bypass jet		(jet, OK to start)
     *	6=rocket		(don't care, doesn't exist)
     *	7=multi spool jet  (don't care, doesn't exist)
     *	8=fixed turbine		(prop, not OK to start)
     */
    return (eng_type >= 4 && eng_type <= 5);
}

/*
 * Determines if an aircraft is likely to be an airliner.
 */
bool_t
acf_is_airliner(void) {
    /* For our purposes, airliners don't exist in the light category. */
    /* for Airliners considered also a GA (i.e Legacy 650) airliner flag override GA flag */
    enum {
        AIRLINE_MIN_MTOW = 7000
    };
    const acf_t *acf = &bp.acf;
    double mtow;

    if (inited) {
        mtow = dr_getf(&drs.mtow);
    } else {
        /* Idle UI runs before the pushback engine has bound its datarefs. */
        XPLMDataRef ref = XPLMFindDataRef("sim/aircraft/weight/acf_m_max");
        if (ref == NULL)
            return (B_FALSE);
        XPLMDataTypeID type = XPLMGetDataRefTypes(ref);
        if (type & xplmType_Double)
            mtow = XPLMGetDatad(ref);
        else if (type & xplmType_Float)
            mtow = XPLMGetDataf(ref);
        else if (type & xplmType_Int)
            mtow = XPLMGetDatai(ref);
        else
            return (B_FALSE);
        if (!isfinite(mtow) || mtow < AIRLINE_MIN_MTOW)
            return (B_FALSE);
        acf = idle_aircraft_info();
        if (acf == NULL)
            return (B_FALSE);
    }
    bool_t result = (mtow >= AIRLINE_MIN_MTOW &&
                     !acf->model_flags.is_experimental &&
                     (!acf->model_flags.is_general_aviation || acf->model_flags.is_airliner ) &&
                     !acf->model_flags.is_glider &&
                     !acf->model_flags.is_helicopter &&
                     !acf->model_flags.is_military &&
                     !acf->model_flags.is_sci_fi &&
                     !acf->model_flags.is_ultralight &&
                     !acf->model_flags.is_vtol &&
                     !acf->model_flags.fly_like_a_helo);

    return result;
}

void
read_acf_airline(char airline[1024]) {
    int n;
    char *p;

    (void) dr_gets(&drs.acf_livery_path, airline, 1024);
    n = strlen(airline);
    /* strip the final directory separator */
    if (n > 0) {
        airline[n - 1] = '\0';
        n--;
    }
    /* strip away any leading path components, leave only the last one */
    if ((p = strrchr(airline, '/')) != NULL) {
        int l;
        p++;
        l = n - (p - airline);
        memmove(airline, p, l + 1);
        n -= l;
    }
    if ((p = strrchr(airline, '\\')) != NULL) {
        int l;
        p++;
        l = n - (p - airline);
        memmove(airline, p, l + 1);
        n -= l;
    }
}

/*
 * On single-engine prop aircraft we must rotate the propeller prior to
 * attaching so that the blades are as far away from the ground as possible,
 * so they don't catch on our tug. Any other aircraft type, we leave alone.
 */
static void
prop_single_adjust(void) {
    dr_t eng_type_dr, prop_angle_dr, num_blades_dr;
    int eng_type, num_blades;

    if (dr_geti(&drs.num_engns) > 1)
        return;
    fdr_find(&eng_type_dr, "sim/aircraft/prop/acf_en_type");
    eng_type = dr_geti(&eng_type_dr);
    /* See eng_ok2start for engine type designators */
    if (eng_type > 3 && eng_type < 8)
        return;
    fdr_find(&prop_angle_dr,
             "sim/flightmodel2/engines/prop_rotation_angle_deg");
    fdr_find(&num_blades_dr, "sim/aircraft/prop/acf_num_blades");
    num_blades = dr_geti(&num_blades_dr);
    if (num_blades % 2 == 1) {
        /* odd numbers of blades mean we always go to 0 degrees */
        dr_setf(&prop_angle_dr, 0);
    } else {
        /* even numbers we rotate to put a gap at the bottom */
        dr_setf(&prop_angle_dr, 180 / num_blades);
    }
}

static void
brakes_set(bool_t flag) {
    /*
     * Maximum we can set is 0.9. Any more and we might kick the parking
     * brake off.
     */
    double val = (flag ? 0.9 : 0.0);
    ASSERT(!slave_mode);
    dr_setf(&drs.lbrake, val);
    dr_setf(&drs.rbrake, val);
}

static bool_t
fast_brake_handoff_active(void)
{
    return bp_fast_brake_handoff_enabled(&bp.fast_brake_handoff,
        bp_fast_ground_handling() != B_FALSE, slave_mode != B_FALSE,
        cfg_ignore_park_break != B_FALSE);
}

static bool_t
fast_brake_handoff_ready(void)
{
    bool_t parking_brake_set = fast_pbrake_is_set();
    bool_t pedal_release_observable = fast_pedal_release_observable();
    double left = dr_getf(&drs.lbrake);
    double right = dr_getf(&drs.rbrake);
    bool_t pedals_released = isfinite(left) && isfinite(right) &&
        left >= 0 && right >= 0 && left < BRAKE_PEDAL_THRESH &&
        right < BRAKE_PEDAL_THRESH;
    bp_fast_brake_action_t action = bp_fast_brake_handoff_update(
        &bp.fast_brake_handoff, parking_brake_set != B_FALSE,
        pedal_release_observable != B_FALSE, pedals_released != B_FALSE);

    switch (action) {
    case BP_FAST_BRAKE_HOLD:
    case BP_FAST_BRAKE_RESTORE:
        brakes_set(B_TRUE);
        bp.fast_brakes_relinquished = B_FALSE;
        bp_hint_status_str = _("Waiting for the parking brakes set");
        return (B_FALSE);
    case BP_FAST_BRAKE_WITHDRAW:
        bp.fast_brakes_relinquished = B_TRUE;
        logMsg(BP_INFO_LOG "Fast parking-brake handoff: BPB toe-brake "
            "writes stopped; waiting for independent pedal readback");
        bp_hint_status_str = _("Waiting for brake pedals to be released (or abort pushback)");
        return (B_FALSE);
    case BP_FAST_BRAKE_WAIT_PEDALS:
        bp_hint_status_str = _("Waiting for brake pedals to be released (or abort pushback)");
        return (B_FALSE);
    case BP_FAST_BRAKE_COMPLETE:
        return (B_TRUE);
    }
    VERIFY_FAIL();
    return (B_FALSE);
}

static void
pb_enter_ungrabbing(bool_t require_parking_brake)
{
    nw_phase(NW_UNGRABBING);
    bp.fast_brake_handoff.required = require_parking_brake != B_FALSE;
    bp.step = PB_STEP_UNGRABBING;
    bp.step_start_t = bp.cur_t;
}

/*
 * Initializes the doors dataref list
 *
 * This function attempts to match the currently loaded aircraft with our
 * door datarefs in  BetterPushback_doors.cfg. The file is
 * parsed here. It consists of a set of whitespace-separated keywords with
 * optional arguments. String arguments allow for "%XY" escape sequences.
 * See unescape_percent in helpers.c.
 * A typical config file will consists from one or more blocks like this:
 *	icao	ABCD
 *	studio	Foo%20Bar%20Studios
 *	author	Bob%20The%20Aircraft%20Builder
 *	acf	WrightFlyer3000.acf
 *	door	737u/doors/L1
 *	door	737u/doors/L2
 *  door	@737u/doors/cargos     <-- @ indicate here that this dataref returns an array
 *  door!	laminar/B738/gpu_available     <-- ! indicates here that a value below 0.1 is considered as open or active

 * These keywords have the following meanings:
 *	icao (required): Denotes the start of an aircraft block and must be
 *		followed by a 4-letter ICAO aircraft type identifier (e.g.
 *		"B752"). This must be matched by the ICAO identifier of the
 *		currently loaded aircraft.
 *	studio (optional): When specified, checks if the currently loaded
 *		aircraft's studio (as defined in Plane Maker) matches the
 *		string argument.
 *	author (optional): When specified, checks if the currently loaded
 *		aircraft's author (as defined in Plane Maker) matches the
 *		string argument.
 *	acf	(optional): When specified, checks if the currently loaded
 *		aircraft's ACF filename matches the string argument.
 *	door or door! (required): the dataref of 1 door. you may provide multiple 
 *	    door block as necessary ( maximum 20 per aircraft )
 *		format can be 737u/doors/L1 or @737u/doorsarray in case of an array
 *      with door tag,  if the value of the door dataref is below 0.1, the door/GPU/ASU is considered as closed or inactive
 *      with door! tag, if the value of the door/GPU/ASU dataref is below 0.1, the door/GPU/ASU is considered as open or active
*/
static void
doors_refs_init(void)
{
	char		buf[128] = { 0 };
	FILE		*fp;
	char		*filename;
	char		my_icao[8] = { 0 }, my_author[256] = { 0 };
	char		my_studio[256] = { 0 }, my_acf[256] = { 0 };
	char		acf_path[512] = { 0 };
	char		*line = NULL;
	size_t		line_len = 0;
	dr_t		icao_dr, auth_dr;
	bool_t		skip = B_FALSE;

    memset(&doors_info, 0, sizeof(doors_info));
    // we flag here that doors_refs_init was executed
    doors_info.info_initialised = B_TRUE;
	fdr_find(&icao_dr, "sim/aircraft/view/acf_ICAO");
	fdr_find(&auth_dr, "sim/aircraft/view/acf_author");

	XPLMGetNthAircraftModel(0, my_acf, acf_path);
	dr_gets(&icao_dr, my_icao, sizeof (my_icao));
	dr_gets(&auth_dr, my_author, sizeof (my_author));

	/*
	 * Unfortunately the studio isn't available via datarefs, so parse
	 * our acf file instead.
	 */
	fp = fopen(acf_path, "r");
	if (fp == NULL)
		return;
	while (getline(&line, &line_len, fp) > 0) {
		if (strstr(line, "P acf/_studio ") == line) {
			strip_space(line);
			strlcpy(my_studio, &line[14], sizeof (my_studio));
			break;
		}
	}
	fclose(fp);
	free(line);


	filename = mkpathname(bp_xpdir, "Output", "preferences",  "BetterPushback_doors.cfg", NULL);
	fp = fopen(filename, "r");
	free(filename);
	if (fp == NULL) {
		filename = mkpathname(bp_xpdir, bp_plugindir, "BetterPushback_doors.cfg", NULL); 
		fp = fopen(filename, "r");
		free(filename);
		if (fp == NULL) {
			return;
		}
		logMsg(BP_INFO_LOG "found : BetterPushback_doors.cfg in plugins folder");	
	} else {
	logMsg(BP_INFO_LOG "found : BetterPushback_doors.cfg in Output/preferences folder");
	}

#define	FILTER_PARAM(param) \
	do { \
		char param[256]; \
		int res; \
		if (!doors_info.info_valid) \
			continue; \
		if (fscanf(fp, "%255s", param) != 1) { \
			logMsg(BP_ERROR_LOG "Error parsing BetterPushback_doors.cfg: expected " \
			    "string following \"" #param "\"."); \
			goto errout; \
		} \
		unescape_percent(param); \
		res = strcmp(param, my_ ## param); \
		if (res != 0) { \
			doors_info.info_valid = B_FALSE; \
			skip = B_TRUE; \
		} \
	} while (0)


	while (!feof(fp) && fscanf(fp, "%127s", buf) == 1) {
		if (buf[0] == '#') {
			while (fgetc(fp) != '\n' && !feof(fp))
				;
			continue;
		}
		if (strcmp(buf, "icao") == 0) {
			char icao[8];
			int res;
			if (doors_info.info_valid) {
				/* We're done parsing the entry we wanted */
				break;
			}
			if (fscanf(fp, "%7s", icao) != 1) {
				logMsg(BP_ERROR_LOG "Error parsing BetterPushback_doors.cfg: "
				    "expected string following \"icao\".");
				goto errout;
			}
			unescape_percent(icao);
			res = strcmp(icao, my_icao);

			if (res == 0) {
                doors_info.info_valid = B_TRUE;
                skip = B_FALSE;
			} else {
				skip = B_TRUE;
			}
		} else if (strcmp(buf, "studio") == 0) {
			FILTER_PARAM(studio);
		} else if (strcmp(buf, "acf") == 0) {
			FILTER_PARAM(acf);
		} else if (strcmp(buf, "author") == 0) {
			FILTER_PARAM(author);
		} else if ( (strcmp(buf, "door") == 0) || (strcmp(buf, "door!") == 0) ) {
			if ((!doors_info.info_valid) || (doors_info.nb_doors >= MAX_DOOR -1) )
				continue;
    		if (fscanf(fp, "%63s", doors_info.dr[doors_info.nb_doors]) != 1) { 
	    		logMsg(BP_ERROR_LOG "Error parsing BetterPushback_doors.cfg: expected " 
		    	    "string following \"door\"."); 
			    goto errout; 
		        } else {
                    doors_info.dr_neg[doors_info.nb_doors] = (strcmp(buf, "door!") == 0);
                    doors_info.nb_doors++;
                }
		}  else if (!skip) {
			logMsg(BP_ERROR_LOG "Error parsing BetterPushback_doors.cfg: "
			    "unknown keyword \"%s\".", buf);
			goto errout;
		}
	}
#undef	FILTER_PARAM

	fclose(fp);
	return;

errout:
    doors_info.nb_doors = 0;
    doors_info.info_valid = B_FALSE;
    logMsg(BP_ERROR_LOG "Fail reading doors info :%d", doors_info.nb_doors);
	fclose(fp);
}

/* check the  door status 
* return true if the door is closed OR if the dataref is not found 
* this avoid to block the process 
*/
bool_t
dr_door_check(char *dr) {
    dr_t door;
    if (dr_find(&door, "%s", dr)) {
        if (dr_getf(&door) > 0.1) {
            return B_FALSE;
        }
    }
    return B_TRUE;
}

bool_t
dr_door_check_vf32(char *dr) {
    dr_t door;
    int vf_size;
    float door_pos;
    if (dr_find(&door, "%s", dr)) {
        vf_size = dr_getvf32(&door, NULL , 0, 0);
        for ( int i=0; i < vf_size; i++) {
            dr_getvf32(&door, &door_pos , i, 1);
            if (door_pos > 0.1) {
                return B_FALSE;
            }
        }  
    }
    return B_TRUE;
}

bool_t
acf_doors_closed(bool_t with_cfg_flag) {
    bool_t result = B_TRUE;

    if  (!doors_info.info_initialised) {
        doors_refs_init();
    }

    if (with_cfg_flag) {
        int doors_check = DOOR_CHECK_ActiveWithMessage;
        conf_get_i_per_acf((char *)"doors_check", &doors_check);
        if (doors_check == DOOR_CHECK_Ignore) {
            return result;
        }
    }

    
    for (int i = 0 ; i< doors_info.nb_doors ; i++) {
        if (doors_info.dr[i][0] == '@') {
            result = dr_door_check_vf32(doors_info.dr[i]+1);
        } else {
            result = dr_door_check(doors_info.dr[i]);
        }
        result = doors_info.dr_neg[i] ? !result : result;
        if (!result) 
            break;
    }

    return result;
}

bool_t
acf_is_compatible(void) {
    char my_acf[512], my_path[512];
    char my_author[512];

    XPLMGetNthAircraftModel(0, my_acf, my_path);
    dr_gets(&drs.author, my_author, sizeof(my_author));

    for (int i = 0; incompatible_acf[i].acf != NULL; i++) {
        if (strcmp(incompatible_acf[i].acf, my_acf) == 0 &&
            (incompatible_acf[i].author == NULL ||
             strcmp(incompatible_acf[i].author, my_author) == 0))
            return (B_FALSE);
    }

    return (B_TRUE);
}

typedef struct {
    vect3_t pos_ecef;
    char *icao;
    double min_dist;
} nearest_airport_search_t;

static void
consider_nearest_airport(const bp_airport_view_t *arpt, void *user)
{
    nearest_airport_search_t *search = user;
    vect3_t ecef = geo2ecef_ft(GEO_POS3(arpt->lat, arpt->lon,
        arpt->elev_ft), &wgs84);
    double dist = vect3_dist(ecef, search->pos_ecef);
    if (dist < search->min_dist) {
        strlcpy(search->icao, arpt->icao, sizeof(arpt->icao));
        search->min_dist = dist;
    }
}

/*
 * Locates the airport nearest to the supplied location, but which is also
 * within the catalog's legacy 8 NM search range. If an airport is found, its ICAO
 * code is placed in the return argument `icao' and the function returns
 * B_TRUE. Otherwise the output is cleared and B_FALSE is returned.
 */
bool_t
find_nearest_airport_at(double latitude, double longitude, char icao[8]) {
    if (icao == NULL)
        return (B_FALSE);
    *icao = 0;
    if (airportdb == NULL || !isfinite(latitude) || !isfinite(longitude) ||
        latitude < -90.0 || latitude > 90.0 || longitude < -180.0 ||
        longitude > 180.0) {
        return (B_FALSE);
    }

    nearest_airport_search_t search = {
        .pos_ecef = geo2ecef_mtr(GEO_POS3(latitude, longitude, 0), &wgs84),
        .icao = icao,
        .min_dist = 1e10
    };
    if (!bp_airport_catalog_visit_near(airportdb, latitude, longitude,
        consider_nearest_airport, &search))
        *icao = 0;

    return (*icao != 0);
}

/*
 * Operation code calls this only after bp_init() has populated drs. The
 * startup UI must use find_nearest_airport_at() with X-Plane core datarefs
 * instead, because the BP operation datarefs do not exist yet at startup.
 */
bool_t
find_nearest_airport(char icao[8]) {
    return (find_nearest_airport_at(dr_getf(&drs.lat), dr_getf(&drs.lon),
        icao));
}

static void
bp_gather(void) {
    /*
     * CAREFUL!
     * X-Plane's north-south axis (Z) is flipped to our understanding, so
     * whenever we access 'local_z' or 'vz', we need to flip it.
     */
    bp.cur_pos.pos = VECT2(dr_getf(&drs.local_x),
                           -dr_getf(&drs.local_z));
    double hdg = dr_getf(&drs.hdg);
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && !isfinite(hdg)) {
        bp.cur_pos.hdg = bp.cur_pos.spd = NAN;
        bp.cur_t = dr_getf(&drs.sim_time);
        return;
    }
/* BP_TOWBAR_END */
    bp.cur_pos.hdg = (motion.armed && !isfinite(hdg)) ? NAN : normalize_hdg(hdg);
    bp.cur_pos.spd = vect2_dotprod(hdg2dir(bp.cur_pos.hdg),
                                   VECT2(dr_getf(&drs.local_vx), -dr_getf(&drs.local_vz)));
    bp.cur_t = dr_getf(&drs.sim_time);
}

static void
reorient_aircraft(double d_roll, double d_pitch, double d_hdg) {
    double phi = dr_getf(&drs.roll) + d_roll;
    double phi_mod = DEG2RAD(phi) / 2;
    double sin_phi_mod = sin(phi_mod), cos_phi_mod = cos(phi_mod);
    double theta = dr_getf(&drs.pitch) + d_pitch;
    double theta_mod = DEG2RAD(theta) / 2;
    double sin_theta_mod = sin(theta_mod), cos_theta_mod = cos(theta_mod);
    double psi = dr_getf(&drs.hdg) + d_hdg;
    double psi_mod = DEG2RAD(psi) / 2;
    double sin_psi_mod = sin(psi_mod), cos_psi_mod = cos(psi_mod);
    double q[4];

    q[0] = cos_psi_mod * cos_theta_mod * cos_phi_mod +
           sin_psi_mod * sin_theta_mod * sin_phi_mod;
    q[1] = cos_psi_mod * cos_theta_mod * sin_phi_mod -
           sin_psi_mod * sin_theta_mod * cos_phi_mod;
    q[2] = cos_psi_mod * sin_theta_mod * cos_phi_mod +
           sin_psi_mod * cos_theta_mod * sin_phi_mod;
    q[3] = -cos_psi_mod * sin_theta_mod * sin_phi_mod +
           sin_psi_mod * cos_theta_mod * cos_phi_mod;

    dr_setvf(&drs.quaternion, q, 0, 4);
/* BP_TRACE_BEGIN */
    bp_trace_orientation(d_hdg, q);
/* BP_TRACE_END */
}

/*
 * Computes the distance from the tug's fixed steering (rear) axle
 * to the aircraft's nosewheel.
 */
static double
tug_rear2acf_nw(void) {
    double nlg_tug_z_off;
    switch (bp_ls.tug->info->lift_wall_loc) {
        case LIFT_WALL_FRONT:
            nlg_tug_z_off = bp_ls.tug->info->lift_wall_z - bp.acf.tirrad;
            break;
        case LIFT_WALL_CENTER:
            nlg_tug_z_off = bp_ls.tug->info->lift_wall_z;
            break;
        default:
            ASSERT3U(bp_ls.tug->info->lift_wall_loc, ==, LIFT_WALL_BACK);
            nlg_tug_z_off = bp_ls.tug->info->lift_wall_z + bp.acf.tirrad;
            break;
    }
    return (nlg_tug_z_off - bp_ls.tug->veh.fixed_z_off);
}

#include "pushback_motion_force.h"
#include <float.h>

static bool_t motion_pilot_interrupt(void);
static void motion_discontinuity(void);

static void
motion_invalid_sample(const char *reason)
{
    motion_discontinuity();
    motion_fault(reason);
}
/* BP_TOWBAR_BEGIN */

static bool_t
is_towbar(void)
{
    return bp_ls.tug != NULL && bp_ls.tug->info->lift_type == LIFT_TOWBAR;
}

static bool_t
towbar_manual_begin(void)
{
    if (!is_towbar() || !bp_ls.tug->bar.attached)
        return B_FALSE;
    if (!bp_ls.tug->bar.manual)
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
    bp_ls.tug->bar.manual = true;
    bp_ls.tug->bar.path_active = false;
    return B_TRUE;
}

static double
towbar_short_approach(double original)
{
    return is_towbar() ? fmax(original, bp_ls.tug->info->apch_dist + 3) : original;
}

static double
towbar_long_approach(void)
{
    const double wheelbase = bp_ls.tug->veh.wheelbase;
    /* The 90-degree reverse turn uses the two-wheelbase lateral offset.
     * Leave three more wheelbases to straighten before the final approach. */
    const double turn_radius = 2 * wheelbase;
    const double alignment_run = 3 * wheelbase;
    return fmax(TUG_APPCH_LONG_DIST,
        bp_ls.tug->info->apch_dist + turn_radius + alignment_run);
}

/* Position closure at both pins. All heading/steering evolution belongs
 * to the flight-loop owner below, never the drawing/instance update. */
static vect2_t
towbar_origin(vect2_t pos, double hdg, const bp_bar_state_t *bar)
{
    const bp_bar_geometry_t *g = &bp_ls.tug->info->bar;
    vect2_t nose = vect2_add(pos, vect2_scmul(hdg2dir(hdg), -bp.acf.nw_z));
    double bh = normalize_hdg(hdg + BP_BAR_DEG(bar->a));
    double th = normalize_hdg(bh + BP_BAR_DEG(bar->b));
    vect2_t hitch = vect2_add(nose, vect2_scmul(hdg2dir(bh),
        bp_bar_span(g, bar->pitch)));
    return vect2_add(hitch, vect2_scmul(hdg2dir(th), -g->hitch_z));
}

static bool_t
towbar_connection_pitch(double *pitch)
{
    const tug_info_t *ti = bp_ls.tug->info;
    return bp_bar_pitch(&ti->bar, ti->height, bp.acf.tirrad, pitch);
}

static void
towbar_update(vect2_t pos, double hdg, bool_t pos_only)
{
    tug_t *tug = bp_ls.tug;
    bp_bar_state_t *s = &tug->bar;
    if (!s->attached)
        return;
    if (!isfinite(pos.x) || !isfinite(pos.y) || !isfinite(hdg))
        return;
    if (!pos_only && !slave_mode) {
        if (bp.step == PB_STEP_STARTING && push_manual.active)
            towbar_manual_begin();
        bp_bar_state_t old = *s;
        s->sample_valid = true;
        vect2_t old_dir = hdg2dir(bp.last_pos.hdg);
        vect2_t new_dir = hdg2dir(hdg);
        vect2_t delta = vect2_add(vect2_sub(pos, bp.last_pos.pos),
            vect2_scmul(vect2_sub(new_dir, old_dir), -bp.acf.nw_z));
        vect2_t bar_dir = hdg2dir(normalize_hdg(bp.last_pos.hdg + BP_BAR_DEG(s->a)));
        double v = vect2_dotprod(delta, bar_dir) / bp.d_t;
        double lateral = vect2_dotprod(delta, vect2_norm(bar_dir, B_TRUE)) / bp.d_t;
        bool_t moving = bp.step >= PB_STEP_STARTING && bp.step <= PB_STEP_STOPPING;
        if (moving && bp_coupling_active())
            motion_fault("Towbar pushback stopped: shared cockpit connected");
        bool hold = false;
        if (bp.step == PB_STEP_PUSHING && push_manual.active && s->manual &&
            !motion.reanchor && !motion.fault && bp.d_t > 0) {
            vect2_t pin = vect2_add(pos, vect2_scmul(new_dir, -bp.acf.nw_z));
            hold = bp_bar_manual_hold(&s->hold, pin.x, pin.y, v, lateral,
                bp.cur_pos.spd, BP_BAR_RAD(bp.d_pos.hdg) / bp.d_t, bp.d_t);
            /* Consume the command even if this frame bypasses manual input
             * (e.g. the landing/taxi light warning). */
            s->hold.zero_target = false;
        } else {
            s->hold = (bp_bar_hold_t){0};
        }
/* BP_BAR_FINISH_BEGIN */
        /* Cancel tractor yaw from this frame's observed pin velocity.
         * The request from the preceding frame cannot predict pin slip. */
        if (((bp.step == PB_STEP_PUSHING && motion.finish.neutral) ||
            (bp.step == PB_STEP_STOPPING && motion.finish.finished)) &&
            !push_manual.active && !push_manual.requested && !slave_mode &&
            !motion.reanchor && !motion.fault && v <= -.005) {
            double span = bp_bar_span(&tug->info->bar, s->pitch);
            double rate = (v * tan(s->b) - lateral) / span;
            s->request = s->a + (rate - BP_BAR_RAD(bp.d_pos.hdg) / bp.d_t) /
                (.65 * fabs(v));
        }
/* BP_BAR_FINISH_END */
        if (moving && !motion.reanchor && !motion.fault &&
            !bp_bar_advance_observed(s, bp_bar_span(&tug->info->bar, s->pitch),
                tug->info->rear_z - tug->info->bar.hitch_z,
                bp.veh.wheelbase, tug->veh.wheelbase,
                BP_BAR_RAD(fmin(bp.veh.max_steer, 80)),
                BP_BAR_RAD(tug->veh.max_steer), BP_BAR_RAD(tug->info->bar.max_yaw),
                v, lateral, BP_BAR_RAD(bp.d_pos.hdg), bp.d_t, hold)) {
            s->sample_valid = false;
            s->hold = (bp_bar_hold_t){0};
            motion_fault("Towbar pushback stopped: articulation limit or invalid motion");
        }
        if (!moving || motion.reanchor || motion.fault) {
            s->speed = 0;
            s->steer = 0;
        }
        motion.bar_speed.observed = false;
        if (motion_factor() > 1 &&
            (bp.step == PB_STEP_PUSHING || bp.step == PB_STEP_STOPPING) &&
            s->sample_valid && !motion.reanchor && !motion.fault) {
            bp_bar_speed_pose_t acf_old = {bp.last_pos.pos.x,
                bp.last_pos.pos.y, BP_BAR_RAD(bp.last_pos.hdg)};
            bp_bar_speed_pose_t acf_now = {pos.x, pos.y, BP_BAR_RAD(hdg)};
            double span = bp_bar_span(&tug->info->bar, s->pitch);
            double d = tug->info->rear_z - tug->info->bar.hitch_z;
            bp_bar_speed_observe(&motion.bar_speed, acf_old, acf_now,
                bp_bar_rear_pose(acf_old, old.a, old.b, -bp.acf.nw_z,
                    span, d),
                bp_bar_rear_pose(acf_now, s->a, s->b, -bp.acf.nw_z,
                    span, d));
        }
        double steer = BP_BAR_DEG(s->a);
        dr_setvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1);
        tug->cur_steer = BP_BAR_DEG(s->steer);
    }
    tug_set_pos(tug, towbar_origin(pos, hdg, s),
        normalize_hdg(hdg + BP_BAR_DEG(s->a + s->b)), s->speed);
    if (!pos_only && motion_factor() > 1)
        motion.previous_tug_speed = s->speed;
}

static double
towbar_limit_speed(double speed, double factor)
{
    if (factor <= 1 || !is_towbar() || !bp_ls.tug->bar.attached ||
        speed == 0 || (bp.step != PB_STEP_PUSHING && bp.step != PB_STEP_STOPPING))
        return speed;
    const tug_t *tug = bp_ls.tug;
    double rated = speed < 0 ? tug->info->max_tow_rev_speed :
        tug->info->max_tow_fwd_speed;
    double angular = factor * fabs(ang_vel_speed_limit(&bp.veh,
        BP_BAR_DEG(tug->bar.a), copysign(rated, speed)));
    double limited = bp_bar_speed_limit(&motion.bar_speed,
        speed, factor * rated, angular,
        bp.veh.max_accel * factor * factor, bp.d_t);
    if (fabs(limited) < fabs(speed) &&
        copysign(1, speed) * bp.cur_pos.spd > fabs(limited) &&
        copysign(1, speed) * bp.motion_integral > 0)
        bp.motion_integral = 0;
    return limited;
}
/* BP_TOWBAR_END */

static void
turn_nosewheel_fast(double request, double factor)
{
    const tug_t *tug = bp_ls.tug;
    double dt = bp.d_t, spd, dt_motion, radius, inc, nw, steer = 0;
    double off, d_hdg;
    vect2_t v;

    if (motion.reanchor || bp_motion_fault_held())
        return;
    if (!bp_motion_sample_ok(factor, dt) || !isfinite(request) ||
        !isfinite(tug->pos.spd) || !isfinite(tug->pos.hdg) ||
        !isfinite(bp.cur_pos.hdg) || !isfinite(bp.d_pos.hdg) ||
        !isfinite(tug->cur_steer) || !isfinite(bp.veh.max_steer) ||
        !isfinite(tug->veh.max_steer) || !isfinite(tug->info->max_steer) ||
        !isfinite(tug->veh.max_fwd_ang_vel) ||
        !isfinite(tug->veh.max_rev_ang_vel) ||
        !isfinite(tug->veh.wheelbase) || tug->veh.wheelbase <= 0 ||
        !isfinite(bp.veh.wheelbase) || bp.veh.wheelbase <= 0)
        goto invalid;

    spd = tug->pos.spd / factor;
    dt_motion = dt * factor;
    /* Both tug pose updates omit yaw on a straight run. A large finite
     * surrogate radius seeds an artificial heading error in reverse. */
    inc = -bp.d_pos.hdg;
    if (fabs(tug->cur_steer) > 0.01) {
        radius = tug->veh.wheelbase / tan(DEG2RAD(tug->cur_steer));
        if (!isfinite(radius) || radius == 0)
            goto invalid;
        inc = bp_motion_turn_increment(spd, 2 * M_PI * radius, bp.d_pos.hdg,
            dt, factor);
    }
    if (!isfinite(inc))
        goto invalid;
    nw = bp_motion_clamp(rel_hdg(bp.cur_pos.hdg, tug->pos.hdg) + inc, -85, 85);
    request = bp_motion_clamp(request, -bp.veh.max_steer, bp.veh.max_steer);
    if (fabs(spd) > 0.01) {
        double limited;
        steer = bp_motion_clamp((spd >= 0 ? 3 : -3) * (request - nw),
            -tug->veh.max_steer, tug->veh.max_steer);
        limited = ang_vel_speed_limit(&tug->veh, steer, spd);
        if (!isfinite(limited))
            goto invalid;
        steer = bp_motion_limited_steer(steer, spd, limited);
    }

    off = tug_rear2acf_nw() / tug->veh.wheelbase;
    v = vect2_rot(VECT2(sin(DEG2RAD(inc)) * off,
        (cos(DEG2RAD(inc)) - 1) * off), nw);
    d_hdg = 10 * RAD2DEG(asin(v.x / bp.veh.wheelbase));
    if (!isfinite(steer) || !isfinite(d_hdg) || !isfinite(dr_getf(&drs.roll)) ||
        !isfinite(dr_getf(&drs.pitch)) || !isfinite(dr_getf(&drs.hdg)))
        goto invalid;

    bp_telem.nosewheel_steer_request_deg = request;
    if (fabs(spd) > 0.01)
        tug_set_steering(bp_ls.tug, steer, dt_motion);
/* BP_TRACE_BEGIN */
    if (fabs(spd) > 0.01)
        bp_trace_steering(steer, dt_motion);
/* BP_TRACE_END */
    dr_setvf(&drs.tire_steer_cmd, &nw, bp.acf.nw_i, 1);
    reorient_aircraft(0, 0, d_hdg);
    return;

invalid:
    motion_invalid_sample("Invalid fast steering sample");
}

static void
turn_nosewheel(double req_steer) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        bp_ls.tug->bar.path_active = false;
        if (isfinite(req_steer)) {
            double request = bp_bar_clamp(req_steer,
                -bp.veh.max_steer, bp.veh.max_steer);
            bp_ls.tug->bar.request = BP_BAR_RAD(request);
            bp_telem.nosewheel_steer_request_deg = request;
        }
        return;
    }
/* BP_TOWBAR_END */
    double factor = motion_factor();
    if (factor != 1) {
        turn_nosewheel_fast(req_steer, factor);
        return;
    }
    int dir_mult = (bp_ls.tug->pos.spd >= 0 ? 1 : -1);
    double cur_nw_steer, tug_turn_r, tug_turn_rate, rel_tug_turn_rate;
    double d_steer, nlg_tug_rear_off, d_hdg, turn_inc;
    vect2_t off_v;

    cur_nw_steer = rel_hdg(bp.cur_pos.hdg, bp_ls.tug->pos.hdg);

    /* limit the steering request to what we can actually do */
    req_steer = MIN(req_steer, bp.veh.max_steer);
    req_steer = MAX(req_steer, -bp.veh.max_steer);
    bp_telem.nosewheel_steer_request_deg = req_steer;

    if (ABS(bp_ls.tug->cur_steer) > 0.01) {
        tug_turn_r = (1 / tan(DEG2RAD(bp_ls.tug->cur_steer))) *
                     bp_ls.tug->veh.wheelbase;
    } else {
        tug_turn_r = 1e10;
    }
    tug_turn_rate = (bp_ls.tug->pos.spd / (2 * M_PI * tug_turn_r)) * 360;
    rel_tug_turn_rate = tug_turn_rate - bp.d_pos.hdg / bp.d_t;

    cur_nw_steer += rel_tug_turn_rate * bp.d_t;
    cur_nw_steer = MIN(cur_nw_steer, 85);
    cur_nw_steer = MAX(cur_nw_steer, -85);
    d_steer = req_steer - cur_nw_steer;

    if (ABS(bp_ls.tug->pos.spd) > 0.01) {
        /*
         * Limit steering of the tug at high speeds to prevent the
         * tug swinging like crazy around.
         */
        double tug_steer = dir_mult * 3 * d_steer;
        double speed;

        tug_steer = MIN(MAX(tug_steer, -bp_ls.tug->veh.max_steer),
                        bp_ls.tug->veh.max_steer);
        speed = ang_vel_speed_limit(&bp_ls.tug->veh, tug_steer,
                                    bp_ls.tug->pos.spd);
        if (fabs(speed) < fabs(bp_ls.tug->pos.spd))
            tug_steer *= speed / bp_ls.tug->pos.spd;
        tug_set_steering(bp_ls.tug, tug_steer, bp.d_t);
/* BP_TRACE_BEGIN */
        bp_trace_steering(tug_steer, bp.d_t);
/* BP_TRACE_END */
    }

    dr_setvf(&drs.tire_steer_cmd, &cur_nw_steer, bp.acf.nw_i, 1);

    /*
     * Since the nosewheel always isn't exactly over the tug's fixed
     * steering axle, we need to manually shift the aircraft's heading,
     * so as appear as if it steering around the tug's fixed steering
     * axle. We do so by calculating an incremental lateral displacement
     * from the aircraft's point of view.
     * nlg_tug_z_off: is the long offset along the tug's axis of the
     *	centerpoint of the aircraft's nose landing gear.
     * nlg_tug_rear_off: is the long offset along the tug's axis of
     *	the center of the aircraft's nose landing gear relative to
     *	where the fixed steering axle is located. This forms a
     *	similar triangle to the triangle being formed when the tug's
     *	steering turns.
     * We compute the lateral steering displacement of the tug, apply
     * a sin() function to reduce it based on how far the nosewheel is
     * deflected (obviously we don't want any deflection at near 90
     * degrees) and scale the similar triangles. The result is an
     * absolute lateral displacement that the nosewheel should
     * experience from the aircraft's point of view. We then translate
     * that into a heading change and write that to the orientation
     * quaternion, overriding the aircraft's heading.
     */
    nlg_tug_rear_off = tug_rear2acf_nw();
    turn_inc = rel_tug_turn_rate * bp.d_t;

    /*
     * We compute the lateral & longitudinal displacement in the
     * tug's coordinates. We then rotate this vector to the aircraft's
     * vector and apply the x component to the aircraft's heading.
     */
    off_v.x = sin(DEG2RAD(turn_inc)) * (nlg_tug_rear_off /
                                        bp_ls.tug->veh.wheelbase);
    off_v.y = (cos(DEG2RAD(turn_inc)) - 1) * (nlg_tug_rear_off /
                                              bp_ls.tug->veh.wheelbase);
    off_v = vect2_rot(off_v, cur_nw_steer);
    d_hdg = RAD2DEG(asin(off_v.x / bp.veh.wheelbase));
    /*
     * For some inexplicable reason, we have to amplify the heading change
     * by around 10x to get it to show properly in the sim. Probably
     * something to do with ground stickiness or heading change
     * granularity/float rounding errors. Definitely file under "WTF".
     */
    reorient_aircraft(0, 0, 10 * d_hdg);
}

static double
tug_speed(void) {
    vect2_t v = VECT2(DEG2RAD(bp.d_pos.hdg / bp.d_t) * bp.veh.wheelbase,
                      bp.cur_pos.spd);
    double steer;
    VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1), ==, 1);
    vect2_t u = hdg2dir(steer);
    return (vect2_dotprod(u, v));
}

/* Validate the full additive write set before publishing any contribution. */
static bool_t
push_at_speed_fast(double raw_target, double target, double max_accel,
    bool_t decelerating, bool_t sound, double factor, double steer,
    double *applied)
{
    bp_motion_force_t cmd;
    double mass, weight = 0, fx, fz, axial, yaw, pitch;
    int contact;

    if (motion.reanchor)
        return (B_FALSE);
    if (!bp_motion_sample_ok(factor, bp.d_t) || !isfinite(raw_target) ||
        !isfinite(steer) || !isfinite(bp.cur_pos.spd))
        goto invalid;

    if (motion_pilot_interrupt()) {
        bp.motion_integral = bp.last_force = 0;
        bp.motion_brake_force = NAN;
        tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
        dr_setf(&drs.axial_force, 0);
        dr_setf(&drs.rot_force_N, 0);
/* BP_TRACE_BEGIN */
        bp_trace_force_clear();
/* BP_TRACE_END */
        return (B_FALSE);
    }
    /* A steering or planner fault earlier this frame vetoes the stale
     * nonzero request. The lifecycle supplies zero on valid hold frames. */
    if (bp_motion_fault_held() && target != 0)
        return (B_FALSE);

    mass = dr_getf(&drs.acf_mass);
    if (!bp_motion_pi(factor, bp.d_t, mass, FORCE_PER_TON, max_accel,
        target, bp.cur_pos.spd, bp.motion_integral, bp.last_force,
        bp.motion_brake_force, &cmd))
        goto invalid;

    if (trace_read_gear_contact(BP_TRACE_GEAR_FORCE, &contact) != 1)
        goto invalid;
    if (contact != 1) {
        double tug_weight = MASS2GFORCE(bp_ls.tug->info->mass);
        if (!isfinite(tug_weight) || tug_weight <= 0 ||
            !isfinite(bp.tug_weight_force))
            goto invalid;
        weight = fmin(tug_weight, bp.tug_weight_force + tug_weight * bp.d_t);
        bp_motion_no_contact(&cmd, bp.last_force, bp.d_t);
    }
    fx = cmd.force * sin(DEG2RAD(steer));
    fz = cmd.force * cos(DEG2RAD(steer));
    axial = dr_getf(&drs.axial_force) - fz;
    yaw = dr_getf(&drs.rot_force_N) - fx * bp.acf.nw_z;
    pitch = dr_getf(&drs.rot_force_M) + fz * bp.acf.nw_len +
        weight * bp.acf.nw_z;
    if (!isfinite(axial) || fabs(axial) > FLT_MAX ||
        !isfinite(yaw) || fabs(yaw) > FLT_MAX ||
        !isfinite(pitch) || fabs(pitch) > FLT_MAX)
        goto invalid;
    if (sound && (!(bp_ls.tug->info->max_fwd_speed > 0) ||
        !(bp_ls.tug->info->max_TE > 0) ||
        !isfinite(fabs(bp.cur_pos.spd) / bp_ls.tug->info->max_fwd_speed +
        fabs(cmd.force) / bp_ls.tug->info->max_TE)))
        goto invalid;

    if (contact != 1)
        motion_fault("Nose gear lost ground contact");
    dr_setf(&drs.axial_force, axial);
    dr_setf(&drs.rot_force_N, yaw);
    dr_setf(&drs.rot_force_M, pitch);
/* BP_TRACE_BEGIN */
    bp_trace_force(-fz, -fx * bp.acf.nw_z);
    if (bp_trace_enabled()) {
        bp_trace_observation_t *o = bp_trace_observation();
        o->own_pitch_moment = fz * bp.acf.nw_len + weight * bp.acf.nw_z;
        o->tug_weight_force_n = weight;
    }
/* BP_TRACE_END */
    bp.tug_weight_force = weight;
    bp.last_force = *applied = cmd.force;
    bp.motion_integral = cmd.integral;
    bp_telem.command_active = B_TRUE;
    bp_telem.target_speed_raw_mps = raw_target;
    bp_telem.target_speed_limited_mps = target;
    bp_telem.max_accel_cmd_mps2 = max_accel * factor * factor;
    bp_telem.force_limit_n = cmd.limit;
    bp_telem.motion_requested_force_n = cmd.requested_force;
    bp_telem.decelerating = decelerating;
    return (B_TRUE);

invalid:
    motion_invalid_sample("Invalid fast force sample");
    return (B_FALSE);
}

static void
push_at_speed(double targ_speed, double max_accel, bool_t allow_snd_ctl,
              bool_t decelerating) {
    double force_lim, force_incr, force, accel_now, d_v, Fx, Fz, steer;
    double cur_spd, nose_down_moment;
    double raw_targ_speed = targ_speed;
    double factor = motion_factor();
    double surface_limit = 0;
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && bp_ls.tug->bar.attached) {
        int contact;
        if (!bp_ls.tug->bar.sample_valid ||
            !motion_observation_valid() || !isfinite(bp.d_t) || bp.d_t <= 0 ||
            bp.d_t > 0.1 || !isfinite(bp.d_pos.spd) ||
            !isfinite(bp.d_pos.hdg) || !isfinite(bp.d_pos.pos.x) ||
            !isfinite(bp.d_pos.pos.y) ||
            trace_read_gear_contact(BP_TRACE_GEAR_TOWBAR, &contact) != 1 ||
            contact != 1) {
            bp.last_force = bp.motion_integral = 0;
            bp.tug_weight_force = 0;
            motion_fault("Towbar pushback stopped: invalid motion or nose gear contact");
            return;
        }
    }
    if (is_towbar() && factor == 1) {
        if (motion_pilot_interrupt()) {
            bp.last_force = 0;
            tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
            dr_setf(&drs.axial_force, 0);
            dr_setf(&drs.rot_force_N, 0);
            return;
        }
        if (motion.fault && targ_speed != 0)
            return;
    }
/* BP_TOWBAR_END */

    if (factor != 1) {
        if (dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1) != 1) {
            motion_invalid_sample("Missing nose gear steering sample");
            return;
        }
    } else {
        VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1), ==, 1);
    }

    /*
     * Limit our speed hard when on slippery surfaces.
     */
    switch (dr_geti(&drs.rwy_friction)) {
        case RWY_FRICTION_MED:
            surface_limit = MAX_SPEED_MED_FRICTION;
            break;
        case RWY_FRICTION_POOR:
            surface_limit = MAX_SPEED_POOR_FRICTION;
            break;
    }
    if (surface_limit > 0) {
        if (factor != 1) {
            /* Preserve the legacy tug-speed cap in longitudinal units. */
            double defl = rel_hdg(bp.cur_pos.hdg, bp_ls.tug->pos.hdg);
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                defl = BP_BAR_DEG(bp_ls.tug->bar.a);
/* BP_TOWBAR_END */
            surface_limit *= MAX(cos(DEG2RAD(defl)), 0.1);
        }
        targ_speed = MIN(MAX(targ_speed, -surface_limit), surface_limit);
    }

    /*
     * Fast targets are signed aircraft-longitudinal speeds, in the same
     * frame as the movement envelope. The applied force still follows the tug.
     */
    if (factor != 1) {
/* BP_TOWBAR_BEGIN */
        targ_speed = towbar_limit_speed(targ_speed, factor);
/* BP_TOWBAR_END */
        if (!push_at_speed_fast(raw_targ_speed, targ_speed, max_accel,
            decelerating, allow_snd_ctl, factor, steer, &force))
            return;
        goto sound;
    }

    /*
     * Multiply force limit by weight in tons - that's at most how
     * hard we'll try to push the aircraft. This prevents us from
     * flinging the aircraft across the tarmac in case some external
     * factor is blocking us (like chocks).
     */
    force_lim = FORCE_PER_TON * (dr_getf(&drs.acf_mass) / 1000);
/* BP_TOWBAR_BEGIN */
    /* towbar_update runs before manual input. Record only an accepted
     * pilot target, never a reversal delay or a fault/stop command. */
    if (push_manual.active && bp.step == PB_STEP_PUSHING && is_towbar() &&
        bp_ls.tug->bar.attached && bp_ls.tug->bar.manual && !motion.fault &&
        !motion.reanchor && !decelerating && bp.reverse_t == 0)
        bp_ls.tug->bar.hold.zero_target = raw_targ_speed == 0;
/* BP_TOWBAR_END */
    bp_telem.command_active = B_TRUE;
    bp_telem.target_speed_raw_mps = raw_targ_speed;
    bp_telem.target_speed_limited_mps = targ_speed;
    bp_telem.max_accel_cmd_mps2 = max_accel;
    bp_telem.force_limit_n = force_lim;
    bp_telem.decelerating = decelerating;

    /*
     * Scale the maximum force increment by frame time. This means it'll
     * take up to 1s for us to apply full pushback force.
     */
    force_incr = force_lim * bp.d_t;

    /*
     * We actually control ground speed to be the speed of the tug rather
     * than the longitudinal speed of the aircraft. So scale the
     * longitudinal speed based on nosewheel steering angle.
     */
    if (bp_xp_ver >= 11000) {
        cur_spd = tug_speed();
        accel_now = (bp.d_pos.spd / cos(DEG2RAD(fabs(steer)))) / bp.d_t;
    } else {
        /*
         * XP10's buggy sticky tire model prevents us from reducing
         * longitudinal speed below MIN_SPEED_XP10, so make sure we
         * keep the speed up above that value.
         */
        cur_spd = bp.cur_pos.spd;
        accel_now = bp.d_pos.spd / bp.d_t;
    }

    force = bp.last_force;
    d_v = targ_speed - cur_spd;

    /*
     * This is some fudge needed to get some high-thrust aircraft
     * going, otherwise we'll just jitter in-place due to thinking
     * we're overdoing acceleration.
     */
    if (ABS(cur_spd) < BREAKAWAY_THRESH)
        max_accel *= 100;

    if (d_v > 0) {        /* speed up */
        /*
         * Modulate the acceleration to reach our target speed smoothly,
         * unless we're trying to decelerate or we've not yet broken
         * away (to prevent jumpiness on XP10's sticky tires).
         */
        if (d_v < max_accel && !decelerating &&
            ABS(bp.cur_pos.spd) >= BREAKAWAY_THRESH)
            max_accel = d_v;
        if (accel_now > max_accel)
            force -= force_incr;
        else if (accel_now < max_accel)
            force += force_incr;
    } else if (d_v < 0) {    /* slow down */
        max_accel *= -1;
        if (d_v > max_accel && !decelerating &&
            ABS(bp.cur_pos.spd) >= BREAKAWAY_THRESH)
            max_accel = d_v;
        if (accel_now < max_accel)
            force += force_incr;
        else if (accel_now > max_accel)
            force -= force_incr;
    }

/* BP_BAR_FINISH_BEGIN */
    if (motion.finish.braking && (bp.step == PB_STEP_PUSHING ||
        (bp.step == PB_STEP_STOPPING && motion.finish.finished)) &&
        factor == 1 && isfinite(bp.motion_brake_force) && !motion.fault &&
        !push_manual.active && targ_speed == 0)
        force = bp.last_force + bp_bar_clamp(bp.motion_brake_force -
            bp.last_force, -force_incr, force_incr);
/* BP_BAR_FINISH_END */
    /*
     * Calculate the vector components of our force on the aircraft
     * to correctly apply angular momentum forces below.
     * N.B. we only push in the horizontal plane, hence no Fy component.
     */
    Fx = force * sin(DEG2RAD(steer));
    Fz = force * cos(DEG2RAD(steer));

    dr_setf(&drs.axial_force, dr_getf(&drs.axial_force) - Fz);
    dr_setf(&drs.rot_force_N, dr_getf(&drs.rot_force_N) +
                              Fx * (-bp.acf.nw_z));
/* BP_TRACE_BEGIN */
    bp_trace_force(-Fz, Fx * (-bp.acf.nw_z));
/* BP_TRACE_END */

    /*
     * The nose-down force moment is composed of two parts:
     * 1) Us pushing or pulling on the aircraft. This will tend
     *	apply a nose-down moment when pushing (because we're
     *	pushing below the CG), and a nose-up moment when towing.
     * 2) As a safety, if for whatever reason the aircraft's nose gear
     *	wants to lift off the ground, we will simulate that it's
     *	trying to lift our tug up. So as soon as ground contact is
     *	lost on that wheel, we start incrementing the
     *	tug_weight_force until the nosewheel is again in contact
     *	with the ground (at which point we will reset it to 0 again).
     *	This should prevent any possibility of the aircraft's nose
     *	lifting off the ground in case of a sudden application of
     *	brakes, or some landing gear friction bug. In that case we
     *	also start reducing the force pushing or pulling on the NLG.
     */
    nose_down_moment = dr_getf(&drs.rot_force_M) + Fz * bp.acf.nw_len;
    if (bp_xp_ver >= 11000) {
        int on_gnd;
        VERIFY3S(trace_read_gear_contact(BP_TRACE_GEAR_FORCE, &on_gnd), ==, 1);
        if (on_gnd != 1) {
            bp.tug_weight_force +=
                    MASS2GFORCE(bp_ls.tug->info->mass) * bp.d_t;
            bp.tug_weight_force = MIN(bp.tug_weight_force,
                                      MASS2GFORCE(bp_ls.tug->info->mass));
            nose_down_moment += bp.tug_weight_force * bp.acf.nw_z;
            /*
             * Start neutralizing push force to get rid of
             * the problem.
             */
            if (force < 0)
                force += 2 * force_incr;
            else
                force -= 2 * force_incr;
        } else {
            bp.tug_weight_force = 0;
        }
    }
    dr_setf(&drs.rot_force_M, nose_down_moment);
/* BP_TRACE_BEGIN */
    if (bp_trace_enabled()) {
        bp_trace_observation_t *o = bp_trace_observation();
        o->own_pitch_moment = Fz * bp.acf.nw_len + bp.tug_weight_force * bp.acf.nw_z;
        o->tug_weight_force_n = bp.tug_weight_force;
    }
/* BP_TRACE_END */

    /* Don't overstep the force limits for this aircraft */
    force = MIN(force_lim, force);
    force = MAX(-force_lim, force);

    bp.last_force = force;

sound:
    if (allow_snd_ctl) {
        tug_set_TE_override(bp_ls.tug, B_TRUE);
        if ((bp.cur_pos.spd > 0 && force > 0) ||
            (bp.cur_pos.spd < 0 && force < 0)) {
            double spd_fract = (ABS(bp.cur_pos.spd) /
                                bp_ls.tug->info->max_fwd_speed);
            double force_fract = fabs(force /
                                      bp_ls.tug->info->max_TE);
            tug_set_TE_snd(bp_ls.tug, AVG(force_fract, spd_fract),
                           bp.d_t);
        } else {
            tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
        }
    }
}

static bool_t
read_gear_info(void) {
    double tire_z[10];
    int gear_steers[10], gear_types[10], gear_on_ground[10];
    int gear_deploy[10];

    dr_getvi(&drs.gear_deploy, gear_deploy, 0, 10);
    if (bp_xp_ver >= 11000)
        dr_getvi(&drs.gear_on_ground, gear_on_ground, 0, 10);
    else
        memset(gear_on_ground, 0xff, sizeof(gear_on_ground));

    /* First determine where the gears are */
    for (int i = 0, n = dr_getvi(&drs.gear_types, gear_types, 0, 10);
         i < n; i++) {
        /*
         * Gear types are:
         * 0) Nothing.
         * 1) Skid.
         * 2+) Wheel based gear in various arrangements. A tug can
         *	provide a filter for this.
         *
         * Also make sure to ONLY select gears which are deployed and
         * are touching the ground. Some aircraft models have weird
         * gears which are, for whatever reason, hovering in mid air
         * (huh?).
         */
        if (gear_types[i] >= 2 && gear_on_ground[i] != 0 &&
            gear_deploy[i] != 0)
            bp.acf.gear_is[bp.acf.n_gear++] = i;
    }

    /* Read nosegear long axis deflections */
    VERIFY3S(dr_getvf(&drs.tire_z, tire_z, 0, 10), >=, bp.acf.n_gear);
    bp.acf.nw_i = -1;
    bp.acf.nw_z = 1e10;

    /* Next determine which gear steers. Pick the one most forward. */
    VERIFY3S(dr_getvi(&drs.gear_steers, gear_steers, 0, 10), >=,
             bp.acf.n_gear);
    for (int i = 0; i < bp.acf.n_gear; i++) {
        if (gear_steers[bp.acf.gear_is[i]] == 1 &&
            tire_z[bp.acf.gear_is[i]] < bp.acf.nw_z) {
            bp.acf.nw_i = bp.acf.gear_is[i];
            bp.acf.nw_z = tire_z[bp.acf.gear_is[i]];
        }
    }

    /*
     * Aircraft appears to not have any steerable gears.
     * Hope same fix as on the tu154 helps here...
     */
    if (bp.acf.nw_i == -1) {
        bp.acf.nw_i = bp.acf.gear_is[0];
        bp.acf.nw_z = tire_z[bp.acf.gear_is[0]];
    }

    /* Nose gear strut length and tire radius */
    VERIFY3S(dr_getvf(&drs.leg_len, &bp.acf.nw_len, bp.acf.nw_i, 1), ==, 1);
    VERIFY3S(dr_getvf(&drs.tirrad, &bp.acf.tirrad, bp.acf.nw_i, 1), ==, 1);

    /* Read nosewheel type */
    bp.acf.nw_type = gear_types[bp.acf.nw_i];

    /* Compute main gear Z deflection as mean of all main gears */
    for (int i = 0; i < bp.acf.n_gear; i++) {
        if (bp.acf.gear_is[i] != bp.acf.nw_i)
            bp.acf.main_z += tire_z[bp.acf.gear_is[i]];
    }
    bp.acf.main_z /= bp.acf.n_gear - 1;

    return (B_TRUE);
}

static bool_t
bp_state_init(void) {
    nw_reset_basis();
    memset(&bp, 0, sizeof(bp));
    motion_reset();
    list_create(&bp.segs, sizeof(seg_t), offsetof(seg_t, node));

    if (bp_xp_ver < MIN_XPLANE_VERSION) {
        char msg[256];
        snprintf(msg, sizeof(msg), _("Pushback failure: X-Plane "
                                     "version too old. This plugin requires at least X-Plane "
                                     "%s to operate."), MIN_XPLANE_VERSION_STR);
        XPLMSpeakString(msg);
        logMsg(BP_FATAL_LOG "x-plane version %d to old. Minimal version supported is X-Plane %s", bp_xp_ver,
               MIN_XPLANE_VERSION_STR);
        return (B_FALSE);
    }

    if (!read_acf_file_info()) {
        XPLMSpeakString(_("Pushback failure: error reading aircraft "
                          "files from disk."));
        logMsg(BP_ERROR_LOG "Error reading aircraft files from disk.");
        return (B_FALSE);
    }
    if (bp.acf.model_flags.is_helicopter ||
        bp.acf.model_flags.fly_like_a_helo) {
        //XPLMSpeakString(_("Pushback failure: Are you seriously "
        //                  "trying to call pushback for a helicopter?"));
        // no need to speak up here
        logMsg(BP_INFO_LOG "User is starting flight with an helicopter: BpB idle for now");
        return (B_FALSE);
    }

    if (!read_gear_info()) {
        logMsg(BP_WARN_LOG "Not able to read gear information");
        return (B_FALSE);
    }

    bp.veh.wheelbase = bp.acf.main_z - bp.acf.nw_z;
    bp.veh.fixed_z_off = -bp.acf.main_z;    /* X-Plane's Z is negative */
    if (bp.veh.wheelbase <= 0) {
        //XPLMSpeakString(_("Pushback failure: aircraft has non-positive "
        //                  "wheelbase. Sorry, tail daggers aren't supported."));
        // No need to speak up here
        logMsg(BP_INFO_LOG "aircraft has still non-positive wheelbase. (wheelbase = %f): BpB idle for now", bp.veh.wheelbase);
        return (B_FALSE);
    }

    bp.veh.max_steer = MIN(MAX(dr_getf(&drs.nw_steerdeg1), dr_getf(&drs.nw_steerdeg2)), max_steer_angle());
    /*
     * Some aircraft have a broken declaration here and only declare the
     * high-speed rudder steering angle. For those, ignore what they say
     * and use our max_steer_angle().
     */
    if (bp.veh.max_steer < MIN_STEER_ANGLE)
        bp.veh.max_steer = (max_steer_angle() + MIN_STEER_ANGLE) / 2;
    bp.veh.max_fwd_spd = MAX_FWD_SPEED;
    bp.veh.max_rev_spd = MAX_REV_SPEED;
    bp.automatic_push_speed_factor = 1.0;
    bp.veh.max_fwd_ang_vel = MAX_FWD_ANG_VEL;
    bp.veh.max_rev_ang_vel = MAX_REV_ANG_VEL;
    bp.veh.max_centr_accel = MAX_CENTR_ACCEL;
    bp.veh.max_accel = NORMAL_ACCEL;
    bp.veh.max_decel = NORMAL_DECEL;
    /*
     * To achieve more accurate pushback results, we use our rear axle
     * position to actually direct the pushback, not our aircraft's
     * origin point.
     */
    bp.veh.use_rear_pos = B_TRUE;

    bp.step = PB_STEP_OFF;
    bp.step_start_t = 0;

    nw_basis_ready();
    return (B_TRUE);
}

bool_t
audio_sys_init(void) {
    lang_pref_t lang_pref = LANG_PREF_MATCH_REAL;
    char icao[8];
    find_nearest_airport(icao);
    if ((strcmp(icao, current_icao) != 0 ) || !mgs_initiated() ) {
        logMsg(BP_INFO_LOG "Initialising audio: At airport %s, initialising messages languages", icao);
        (void) conf_get_i(bp_conf, "lang_pref", (int *) &lang_pref);
        msg_fini();
        if (!msg_init(bp_get_lang(), icao, lang_pref)) {
            XPLMSpeakString(_("Pushback failure: error initialising audio "
                            "messages. Please reinstall BetterPushback."));
            logMsg(BP_FATAL_LOG "Error initialising audio");
            return (B_FALSE);
        }
        strlcpy(current_icao, icao, sizeof(current_icao));
    }

    return (B_TRUE);
}




/*
 * main_intf() runs from the status_check timer and calls
 * acf_on_gnd_stopped() whether or not bp_init() has run. Normally the
 * PLANE_LOADED message triggers bp_init() first, but after a plugin
 * reload (e.g. DataRefTool's "Reload plugins") no such message arrives,
 * and reading the zeroed drs entries tripped a libacfutils assertion.
 * Look up the datarefs used here on demand; bp_init() clears and
 * re-finds them as before.
 */
static void
gnd_stopped_drs_find(void) {
    if (drs.onground_any.dr != NULL)
        return;
    fdr_find(&drs.onground_any, "sim/flightmodel/failures/onground_any");
    fdr_find(&drs.local_vx, "sim/flightmodel/position/local_vx");
    fdr_find(&drs.local_vy, "sim/flightmodel/position/local_vy");
    fdr_find(&drs.local_vz, "sim/flightmodel/position/local_vz");
    fdr_find(&drs.gear_deploy, "sim/aircraft/parts/acf_gear_deploy");
}

static bool_t
acf_on_gnd_stopped(const char **reason) {
    gnd_stopped_drs_find();
    if (dr_geti(&drs.onground_any) != 1) {
        if (reason != NULL) {
            *reason = _("Pushback failure: aircraft not on ground.");
            logMsg(BP_WARN_LOG "Aircraft not on the ground.");
        }
        return (B_FALSE);
    }
    if (vect3_abs(VECT3(dr_getf(&drs.local_vx), dr_getf(&drs.local_vy),
                        dr_getf(&drs.local_vz))) >= 1) {
        if (reason != NULL) {
            *reason = _("Pushback failure: aircraft not stationary.");
            logMsg(BP_WARN_LOG "Aircraft not stationary.");
        }
        return (B_FALSE);
    }
    if (dr_getf(&drs.gear_deploy) != 1) {
        if (reason != NULL) {
            *reason = _("Pushback failure: gear not extended.");
            logMsg(BP_WARN_LOG "Gear not extended.");
        }
        return (B_FALSE);
    }
    return (B_TRUE);
}

/*
 * Normally, we delay calling bp_init and bp_fini until the plugin is actually
 * needed. This can mess with 3rd party plugin integration which might need to
 * look for things such as commands we create much earlier. To solve this, we
 * have bp_boot_init and bp_shut_fini, which are called from XPluginStart and
 * XPluginStop.
 */
void
bp_boot_init(void) {
    disco_cmd = XPLMCreateCommand("BetterPushback/disconnect",
                                  _("Disconnect tow + headset and switch to hand signals."));
    recon_cmd = XPLMCreateCommand("BetterPushback/reconnect",
                                  _("Reconnect tow and await further instructions."));
    clear_ack_cmd = XPLMCreateCommand("BetterPushback/acknowledge_clear",
        _("Acknowledge the displayed pin and clear signal."));

    DCR_CREATE_F(NULL, &bp.anim.nosewheel_rot_spd, false, "bp/anim/nosewheel_rotation_speed_rad_sec");
    nw_status.booted = B_TRUE;
    nw_status.boot_ok = nw_boot_identity();
    if (!nw_status.boot_ok)
        memset(nw_status.boot_token, 0, sizeof(nw_status.boot_token));
    nw_publish();
    DCR_CREATE_VI(NULL, nw_status.snapshot, NW_STATUS_COUNT, false,
        "bp/anim/nosewheel_rotation_status");
}

void
bp_shut_fini(void) {
    bp_nosewheel_status_invalidate(BP_NW_PROVIDER_DISABLED);
    nw_status.booted = B_FALSE;
}

/*
 * Reads the aircraft's .acf file and grabs the info we want from it.
 */
static bool_t
read_acf_model_flags(const char *path, acf_t *acf) {
    FILE *fp;
    char *line = NULL;
    size_t cap = 0;
    bool_t parsing_props = B_FALSE;
    bool_t complete_props = B_FALSE;

    fp = fopen(path, "rb");
    if (fp == NULL)
        return (B_FALSE);

#define    PARSE_FLAG_PARAM(flag) \
    do { \
        size_t n; \
        char **comps = strsplit(line, " ", B_TRUE, &n); \
        if (n != 3) { \
            free_strlist(comps, n); \
            continue; \
        } \
        sscanf(comps[2], "%d", &acf->model_flags.flag); \
        free_strlist(comps, n); \
    } while (0)

    while (getline(&line, &cap, fp) > 0) {
        strip_space(line);
        if (!parsing_props) {
            if (strcmp(line, "PROPERTIES_BEGIN") == 0)
                parsing_props = B_TRUE;
            continue;
        }
        if (strcmp(line, "PROPERTIES_END") == 0) {
            complete_props = B_TRUE;
            break;
        }
        if (strstr(line, "acf/_is_airliner") != NULL)
            PARSE_FLAG_PARAM(is_airliner);
        else if (strstr(line, "acf/_is_experimental") != NULL)
            PARSE_FLAG_PARAM(is_experimental);
        else if (strstr(line, "acf/_is_general_aviation") != NULL)
            PARSE_FLAG_PARAM(is_general_aviation);
        else if (strstr(line, "acf/_is_glider") != NULL)
            PARSE_FLAG_PARAM(is_glider);
        else if (strstr(line, "acf/_is_helicopter") != NULL)
            PARSE_FLAG_PARAM(is_helicopter);
        else if (strstr(line, "acf/_is_military") != NULL)
            PARSE_FLAG_PARAM(is_military);
        else if (strstr(line, "acf/_is_sci_fi") != NULL)
            PARSE_FLAG_PARAM(is_sci_fi);
        else if (strstr(line, "acf/_is_seaplane") != NULL)
            PARSE_FLAG_PARAM(is_seaplane);
        else if (strstr(line, "acf/_is_ultralight") != NULL)
            PARSE_FLAG_PARAM(is_ultralight);
        else if (strstr(line, "acf/_is_vtol") != NULL)
            PARSE_FLAG_PARAM(is_vtol);
        else if (strstr(line, "acf/_fly_like_a_helo") != NULL)
            PARSE_FLAG_PARAM(fly_like_a_helo);
    }

#undef    PARSE_FLAG_PARAM

    int error = ferror(fp) ? EIO : (!complete_props ? EINVAL : 0);
    fclose(fp);
    free(line);

    if (error != 0) {
        errno = error;
        return (B_FALSE);
    }
    return (B_TRUE);
}

static bool_t
read_acf_file_info(void) {
    char my_acf[512], my_path[512];
    XPLMGetNthAircraftModel(0, my_acf, my_path);
    if (!read_acf_model_flags(my_path, &bp.acf)) {
        logMsg(BP_ERROR_LOG "error reading %s: %s", my_acf, strerror(errno));
        return (B_FALSE);
    }
    return (B_TRUE);
}

static const acf_t *
idle_aircraft_info(void) {
    char name[512] = {0}, path[512] = {0};
    XPLMGetNthAircraftModel(0, name, path);
    if (path[0] == '\0')
        return (NULL);
    if (strcmp(path, idle_aircraft.path) != 0) {
        acf_t info = {0};
        idle_aircraft.path[0] = '\0';
        if (!read_acf_model_flags(path, &info))
            return (NULL);
        idle_aircraft.info = info;
        strlcpy(idle_aircraft.path, path, sizeof(idle_aircraft.path));
    }
    return (&idle_aircraft.info);
}

bool_t
bp_init(void) {
    const char *reason;
    char my_acf[512], my_path[512];
    char *acf_override_file;


    if (inited)
        return (B_TRUE);

    memset(&drs, 0, sizeof(drs));

    fdr_find(&drs.lbrake, "sim/cockpit2/controls/left_brake_ratio");
    fdr_find(&drs.rbrake, "sim/cockpit2/controls/right_brake_ratio");
    if (/* FlightFactor A320 */
            !dr_find(&drs.pbrake, "model/controls/park_break") &&
            /* Felis Tu-154M */
            !dr_find(&drs.pbrake, "sim/custom/controll/parking_brake")) {
        fdr_find(&drs.pbrake, "sim/flightmodel/controls/parkbrake");
        drs.pbrake_is_custom = B_FALSE;
    } else {
        drs.pbrake_is_custom = B_TRUE;
    }
    if (bp_xp_ver >= 12200) {
        fdr_find(&drs.pbrake_rat, "sim/cockpit2/controls/wheel_brake_ratio");
        fdr_find(&drs.pbrake_valve,
            "sim/cockpit2/controls/park_brake_valve");
        fdr_find(&drs.pbrake_trap,
            "sim/aircraft/gear/acf_park_brake_trap");
    } else {
        fdr_find(&drs.pbrake_rat, "sim/cockpit2/controls/parking_brake_ratio");
    }
    fdr_find(&drs.rot_force_M, "sim/flightmodel/forces/M_plug_acf");
    fdr_find(&drs.rot_force_N, "sim/flightmodel/forces/N_plug_acf");
    fdr_find(&drs.axial_force, "sim/flightmodel/forces/faxil_plug_acf");
    fdr_find(&drs.override_planepath,
             "sim/operation/override/override_planepath");
    fdr_find(&drs.local_x, "sim/flightmodel/position/local_x");
    fdr_find(&drs.local_y, "sim/flightmodel/position/local_y");
    fdr_find(&drs.local_z, "sim/flightmodel/position/local_z");
    fdr_find(&drs.lat, "sim/flightmodel/position/latitude");
    fdr_find(&drs.lon, "sim/flightmodel/position/longitude");
    fdr_find(&drs.roll, "sim/flightmodel/position/phi");
    fdr_find(&drs.pitch, "sim/flightmodel/position/theta");
    fdr_find(&drs.hdg, "sim/flightmodel/position/psi");
    fdr_find(&drs.quaternion, "sim/flightmodel/position/q");
    fdr_find(&drs.local_vx, "sim/flightmodel/position/local_vx");
    fdr_find(&drs.local_vy, "sim/flightmodel/position/local_vy");
    fdr_find(&drs.local_vz, "sim/flightmodel/position/local_vz");
    fdr_find(&drs.sim_time, "sim/time/total_running_time_sec");
    fdr_find(&drs.acf_mass, "sim/flightmodel/weight/m_total");
    fdr_find(&drs.tire_z, "sim/flightmodel/parts/tire_z_no_deflection");
    fdr_find(&drs.tire_x, "sim/flightmodel/parts/tire_x_no_deflection");
    fdr_find(&drs.tire_rot_spd,
             "sim/flightmodel2/gear/tire_rotation_speed_rad_sec");
    fdr_find(&drs.mtow, "sim/aircraft/weight/acf_m_max");
    fdr_find(&drs.leg_len, "sim/aircraft/parts/acf_gear_leglen");
    if (bp_xp_ver >= 12100) {
        fdr_find(&drs.tirrad, "sim/flightmodel2/gear/tire_radius_mtrs");
    } else {
        fdr_find(&drs.tirrad, "sim/aircraft/parts/acf_gear_tirrad");
    }
    fdr_find(&drs.nw_steerdeg1, "sim/aircraft/gear/acf_nw_steerdeg1");
    fdr_find(&drs.nw_steerdeg2, "sim/aircraft/gear/acf_nw_steerdeg2");
    fdr_find(&drs.tire_steer_cmd,
             "sim/flightmodel/parts/tire_steer_cmd");
    fdr_find(&drs.override_steer,
             "sim/operation/override/override_wheel_steer");
    fdr_find(&drs.nw_steer_on, "sim/cockpit2/controls/nosewheel_steer_on");
    fdr_find(&drs.gear_types, "sim/aircraft/parts/acf_gear_type");
    if (bp_xp_ver >= 11000) {
        fdr_find(&drs.gear_on_ground,
                 "sim/flightmodel2/gear/on_ground");
    }
    fdr_find(&drs.onground_any, "sim/flightmodel/failures/onground_any");
    fdr_find(&drs.gear_steers, "sim/aircraft/overflow/acf_gear_steers");
    fdr_find(&drs.gear_deploy, "sim/aircraft/parts/acf_gear_deploy");
    fdr_find(&drs.num_engns, "sim/aircraft/engine/acf_num_engines");
    fdr_find(&drs.engn_running, "sim/flightmodel/engine/ENGN_running");
    fdr_find(&drs.acf_livery_path, "sim/aircraft/view/acf_livery_path");

    // runway_friction has changed on XP12
    if (bp_xp_ver >= 12000) {
        fdr_find(&drs.rwy_friction, "sim/weather/region/runway_friction");
    } else {
        fdr_find(&drs.rwy_friction, "sim/weather/runway_friction");
    }

    fdr_find(&drs.landing_lights_on,
             "sim/cockpit/electrical/landing_lights_on");
    fdr_find(&drs.taxi_light_on, "sim/cockpit/electrical/taxi_light_on");

    fdr_find(&drs.author, "sim/aircraft/view/acf_author");
    fdr_find(&drs.sim_paused, "sim/time/paused");

    fdr_find(&drs.beacon_light, "sim/cockpit2/switches/beacon_on");

    fdr_find(&drs.joystick, "sim/joystick/joy_mapped_axis_value");

    bp_cache_register_command(disco_cmd, disco_handler, 1);
    bp_cache_register_command(clear_ack_cmd, clear_ack_handler, 1);
    bp_cache_register_command(recon_cmd, recon_handler, 1);

    /*
     * We do this check before attempting to read gear info, because
     * in-flight the gear info check will fail with "non-steerable"
     * gears, which is a little cryptic to understand to the user.
     */
    if (!acf_on_gnd_stopped(&reason))
        goto errout;

    if (!bp_state_init())
        goto errout;
    if (!audio_sys_init() || !load_buttons() ||
        (bp_interface_mode_uses_legacy_magic_squares(
            bp_get_interface_mode()) &&
        (!load_icon(&disco_buttons[0]) ||
        !load_icon(&disco_buttons[1]))))
        goto errout;

    XPLMGetNthAircraftModel(0, my_acf, my_path);

    cfg_disco_when_done = B_FALSE;
    conf_get_b_per_acf("disco_when_done", &cfg_disco_when_done);

    cfg_ignore_park_break = B_FALSE;
    conf_get_b_per_acf("ignore_park_brake", &cfg_ignore_park_break);



    previous_beacon = dr_geti(&drs.beacon_light);

    doors_refs_init();
    
    acf_override_file  = mkpathname(bp_xpdir, bp_plugindir, "objects", "override", my_acf, NULL);
    if (file_exists(acf_override_file, NULL)) {
        logMsg(BP_INFO_LOG "acf override file found in %s : using it  ", acf_override_file);
        bp_ls.outline = acf_outline_read(acf_override_file);
    } else {
        bp_ls.outline = acf_outline_read(my_path);
    }
    free(acf_override_file);

    if (bp_ls.outline == NULL)
        goto errout;

    inited = B_TRUE;

    return (B_TRUE);
    errout:
    nw_reset_basis();
    nw_fault(BP_NW_INITIALIZATION_FAILED);
    nw_publish();
    bp_cache_unregister_command(disco_cmd, disco_handler, 1);
    bp_cache_unregister_command(clear_ack_cmd, clear_ack_handler, 1);
    bp_cache_unregister_command(recon_cmd, recon_handler, 1);
    msg_fini();
    if (bp_interface_mode_uses_legacy_magic_squares(
        bp_get_interface_mode())) {
        unload_icon(&disco_buttons[0]);
        unload_icon(&disco_buttons[1]);
    }
    unload_buttons();
    if (bp_ls.outline != NULL) {
        acf_outline_free(bp_ls.outline);
        bp_ls.outline = NULL;
    }
    return (B_FALSE);
}

static void
draw_tugs(void) {
    if (bp_ls.tug == NULL) {
        /*
         * If we have no tug loaded, we must either be in the
         * tug-selection phase, or be slaved to a master instance
         * which has not yet notified us which tug to use.
         */
        ASSERT(bp.step <= PB_STEP_TUG_LOAD || slave_mode);
        return;
    }

    if (list_head(&bp_ls.tug->segs) == NULL &&
        bp.step >= PB_STEP_GRABBING &&
        bp.step <= PB_STEP_UNGRABBING) {
        vect2_t my_pos = VECT2(dr_getf(&drs.local_x),
                               -dr_getf(&drs.local_z));
        double my_hdg = dr_getf(&drs.hdg);
        tug_pos_update(my_pos, my_hdg, B_TRUE);
    }

    tug_draw(bp_ls.tug, bp.cur_t);
    if (bp_ls.wing_walker != NULL) {
        const tug_t *tug = bp_ls.tug;
        const bool observe = !slave_mode && !bp.reconnect &&
            !push_manual.active && !push_manual.requested &&
            !emergency_tow_is_active() && !bp_coupling_active() &&
            !tug->info->drive_debug && !tug->info->quick_debug &&
            !tug->info->anim_debug && !motion.fault && !motion.stop_requested &&
            !nw_status.end_requested &&
            !bp.awaiting_plan && !bp_cam_is_running() &&
            (plan_complete || bp.step == PB_STEP_STOPPING || bp.step == PB_STEP_STOPPED) &&
            list_head(&tug->segs) == NULL;
        const wing_walker_scene_t scene = {
            .route = &bp.segs, .outline = bp_ls.outline, .tug = tug,
            .fixed_offset = bp.veh.use_rear_pos ? bp.veh.fixed_z_off : 0,
            .nosewheel_forward = -bp.acf.nw_z, .tire_radius = bp.acf.tirrad,
            .max_speed = bp.veh.max_rev_spd * MAX(1, bp.automatic_push_speed_factor)
        };
        wing_walker_update(bp_ls.wing_walker, bp.cur_pos.pos,
            bp.cur_pos.hdg, aircraft_nose_forward_offset(), bp.step,
            bp.reconnect, observe ? &scene : NULL);
    }
}

static double
aircraft_nose_forward_offset(void)
{
    double nose_y = HUGE_VAL;
    double nosewheel_forward = MAX(-bp.acf.nw_z, 0);

    if (bp_ls.outline != NULL) {
        for (size_t i = 0; i < bp_ls.outline->num_pts; i++) {
            vect2_t point = bp_ls.outline->pts[i];

            if (!IS_NULL_VECT(point) && isfinite(point.y))
                nose_y = MIN(nose_y, point.y);
        }
    }
    if (isfinite(nose_y))
        return (MAX(-nose_y, nosewheel_forward));
    return (nosewheel_forward);
}

const char *
bp_route_infeasible_message(void) {
    return _("Pushback route is too tight for the current steering limits. Please replan.");
}

bool_t
bp_can_start(const char **reason) {
    seg_t *seg;
    if (!acf_is_compatible()) {
        if (reason != NULL)
            *reason = _("Pushback failure: aircraft is not "
                        "compatible with BetterPushback.");
        return (B_FALSE);
    }

    if (!acf_on_gnd_stopped(reason))
        return (B_FALSE);

    if (!eng_ok2start() && eng_is_running()) {
        if (reason != NULL) {
            *reason = _("Pushback failure: cannot push this "
                        "aircraft with engines running. Shutdown "
                        "engines first.");
        }
        return (B_FALSE);
    }


    if (!push_manual.active) {
        seg = list_head(&bp.segs);
        if (seg == NULL && !late_plan_requested && !slave_mode) {
            if (reason != NULL) {
                *reason = _("Pushback failure: please first plan your "
                            "pushback to tell me where you want to go.");
            }
            return (B_FALSE);
        }
        if (!slave_mode && !route_geometry_feasible(&bp.veh, &bp.segs)) {
            if (reason != NULL)
                *reason = bp_route_infeasible_message();
            return (B_FALSE);
        }
    } else {
        logMsg(BP_INFO_LOG "Manual push: Just started, not checking the pre-plan");
    }

    return (B_TRUE);
}

void
bp_delete_all_segs(void) {
    seg_t *seg;
    while ((seg = list_remove_head(&bp.segs)) != NULL)
        free(seg);
    if (!slave_mode)
        plan_complete = B_FALSE; /* BP_DATAREF plan_complete */
}

bool_t
bp_start(void) {
    const char *reason;
    XPLMCreateFlightLoop_t floop = {
            .structSize = sizeof(XPLMCreateFlightLoop_t),
            .phase = xplm_FlightLoop_Phase_BeforeFlightModel,
            .callbackFunc = bp_run,
            .refcon = NULL
    };

    if (bp_started)
        return (B_TRUE);
    if (!bp_can_start(&reason)) {
        XPLMSpeakString(reason);
        return (B_FALSE);
    }

    wing_walker_cancel_departure();
    bp.automatic_push_speed_factor = bp_pushback_speed_factor();
    bp_gather();
    bp.last_pos = bp.cur_pos;
    bp.last_t = bp.cur_t;

    bp.step = 1;
    bp.step_start_t = bp.cur_t;

    /*
     * Memorize where we were at the start. We will use this to determine
     * which way to turn when disconnecting and where to attempt to go
     * once we're done.
     */
    bp.start_pos = bp.cur_pos.pos;
    bp.start_hdg = bp.cur_pos.hdg;

    if (bp_floop == NULL)
        bp_floop = XPLMCreateFlightLoop(&floop);
    XPLMScheduleFlightLoop(bp_floop, -1, 1);

    if (bp_legacy_routes() && emergency_tow_allows_persistent_routes() &&
        !slave_mode && !late_plan_requested && !push_manual.active &&
        !bp.preserve_rejected_legacy_route &&
        list_head(&bp.segs) != NULL) {
        route_save_legacy(&bp.segs);
    }

    bp_started = B_TRUE;
    nw_new_operation(B_FALSE);
    bp_conf_set_save_enabled(!bp_started);

    /*
     * Some aircraft (like the MD-80) do not have a taxi light switch,
     * so if the previously loaded aircraft had taxi lights on, the
     * dataref could left set to '1' with the pilot having no way of
     * switching the lights off. So we manually make sure the lights
     * are off here. This way we can be sure that if we see the light
     * on during pushback, it was the pilot who turned it on.
     */
    dr_seti(&drs.landing_lights_on, 0);
    dr_seti(&drs.taxi_light_on, 0);

    // reload voices in case of a new pushback at the destination airport
    logMsg(BP_INFO_LOG "bp-start: re-initialising messages languages"); 
    audio_sys_init();

    return (B_TRUE);
}

bool_t
bp_stop(void) {
    seg_t *seg;

    if (!bp_started)
        return (B_FALSE);

    nw_end_requested();
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && bp_ls.tug->bar.manual)
        motion.stop_requested = B_TRUE;
/* BP_TOWBAR_END */
    if (motion.fault) {
        motion.stop_requested = B_TRUE;
        return (B_TRUE);
    }
    bp.stop_from_pause_hold = (motion.armed && bp.stop_from_pause_hold) ||
        pushback_stop_is_stationary_handoff(bp.step,
        bp.pause_requested != B_FALSE, bp.pause_hold != B_FALSE);
    if (motion_factor() > 1) {
        motion_disarm_watch();
        /* A stationary interrupt is not permission to start alignment
         * travel. Keep the real force history for a moving Soft Stop. */
        if (fabs(bp.cur_pos.spd) < SPEED_COMPLETE_THRESH &&
            (bp.pause_requested || bp.reverse_t != 0 || bp.light_warn ||
            motion_pilot_interrupt()))
            bp.stop_from_pause_hold = B_TRUE;
    }
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && fabs(bp.cur_pos.spd) < SPEED_COMPLETE_THRESH &&
        (bp.pause_requested || bp.reverse_t != 0 || bp.light_warn ||
        motion_pilot_interrupt() || (bp_ls.tug->bar.manual && push_manual.pause)))
        bp.stop_from_pause_hold = B_TRUE;
/* BP_TOWBAR_END */
/* BP_BAR_FINISH_BEGIN */
    if (motion.finish.active || motion.finish.finished || motion.finish.tail > 0) {
        bp.stop_from_pause_hold = B_TRUE;
        motion.finish = (bp_bar_finish_t){0};
    }
/* BP_BAR_FINISH_END */
    if (bp.stop_from_pause_hold) {
        logMsg(BP_INFO_LOG "End operation confirmed from stationary pause "
            "hold; preserving zero speed through parking-brake request");
    }
    bp.pause_requested = B_FALSE;
    bp.pause_hold = B_FALSE;

    /* prevent trying to reach segment end hdg and apply correct back */
    motion.terminal_crawl = B_FALSE;
    bp.last_hdg = NAN;
    seg = motion_factor() > 1 ? list_head(&bp.segs) : list_tail(&bp.segs);
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        seg = list_head(&bp.segs);
        if (fabs(bp.cur_pos.spd) >= SPEED_COMPLETE_THRESH) {
            bp.last_seg_is_back = bp.cur_pos.spd < 0;
            seg = NULL;
        }
    }
/* BP_TOWBAR_END */
    if (seg != NULL)
        bp.last_seg_is_back = seg->backward;
    bp_delete_all_segs();
    late_plan_requested = B_FALSE;
    tug_pending_mode = B_FALSE;

    return (B_TRUE);
}

void
bp_fini(void) {
    wing_walker_cancel_departure();
    idle_aircraft.path[0] = '\0';
    if (bp_started && (nw_status.reason == BP_NW_NONE ||
        nw_status.reason == BP_NW_SOFT_END))
        bp_nosewheel_status_invalidate(BP_NW_HARD_ABORT);
    nw_reset_basis();
    if (!inited)
        return;

    bp_cam_cancel();

    if (bp_ls.outline != NULL) {
        acf_outline_free(bp_ls.outline);
        bp_ls.outline = NULL;
    }

    if (bp_floop != NULL) {
        XPLMDestroyFlightLoop(bp_floop);
        bp_floop = NULL;
    }

    bp_cache_unregister_command(disco_cmd, disco_handler, 1);
    bp_cache_unregister_command(recon_cmd, recon_handler, 1);

    msg_fini();
    bp_cache_unregister_command(clear_ack_cmd, clear_ack_handler, 1);
    bp_complete();

    /* segs have been released in bp_complete */
    list_destroy(&bp.segs);

    unload_buttons();
    if (bp_interface_mode_uses_legacy_magic_squares(
        bp_get_interface_mode())) {
        unload_icon(&disco_buttons[0]);
        unload_icon(&disco_buttons[1]);
    }

    radio_volume_warn = B_FALSE;

    inited = B_FALSE;
}

static bool_t
nearing_end(const vehicle_pos_t *pos) {
    double long_displ;
    seg_t *seg = list_head(&bp.segs);
    vect2_t end_dir, end2acf;

    if (seg->type != SEG_TYPE_STRAIGHT || seg != list_tail(&bp.segs))
        return (B_FALSE);

    end_dir = hdg2dir(seg->end_hdg);
    if (seg->backward)
        end_dir = vect2_neg(end_dir);
    /* Match the fixed-axle position used for route segment completion. */
    vect2_t fixed_pos = bp.veh.use_rear_pos ? vect2_add(pos->pos,
        vect2_scmul(hdg2dir(pos->hdg), bp.veh.fixed_z_off)) : pos->pos;
    end2acf = vect2_sub(fixed_pos, seg->end_pos);
    long_displ = vect2_dotprod(end_dir, end2acf);
    return (long_displ > -NEARING_END_THRESHOLD);
}

static double
motion_end_course_steer(double rhdg, bool_t backward)
{
    double amp = fx_lin(bp.veh.wheelbase / bp_ls.tug->veh.wheelbase,
        1, 3, 5, 10);
    return (backward ? -1 : 1) * rhdg * MAX(MIN(amp, 10), 2);
}

/* Preview the final heading over half an aircraft wheelbase. Stay on
 * route steering for at least the first half of even a short segment. */
static bool_t
motion_terminal_steer(const seg_t *seg, const vehicle_pos_t *pos, double *steer)
{
    if (seg != list_tail(&bp.segs) || pos->spd * (seg->backward ? -1 : 1) <= 0)
        return B_FALSE;
    double err = rel_hdg(pos->hdg, seg->end_hdg);
    if (fabs(err) >= 90)
        return B_FALSE;
    vect2_t fixed = bp.veh.use_rear_pos ? vect2_add(pos->pos,
        vect2_scmul(hdg2dir(pos->hdg), bp.veh.fixed_z_off)) : pos->pos;
    double dist = vect2_dist(fixed, seg->end_pos);
    double lead = bp.veh.wheelbase * 0.5;
    if (seg->type == SEG_TYPE_TURN) {
        int sense = (seg->turn.right != seg->backward) ? 1 : -1;
        double length = DEG2RAD(motion_envelope_sweep(seg->start_hdg,
            seg->end_hdg, sense)) * seg->turn.r;
        lead = fmin(lead, fmin(length * 0.5, DEG2RAD(15) * seg->turn.r));
        double arc = motion_envelope_arc_m(seg->start_pos.x, seg->start_pos.y,
            seg->start_hdg, seg->end_hdg, seg->turn.r, seg->turn.right,
            seg->backward, true, fixed.x, fixed.y);
        /* The chord alone is ambiguous near the start of a long turn. */
        if (!isfinite(arc) || arc > lead)
            return B_FALSE;
    } else {
        lead = fmin(lead, seg->len * 0.5);
    }
    if (!(lead > 0 && dist < lead))
        return B_FALSE;
    double end_steer = motion_end_course_steer(err, seg->backward);
    end_steer = bp_motion_clamp(end_steer, -bp.veh.max_steer, bp.veh.max_steer);
    *steer += (1 - dist / lead) * (end_steer - *steer);
    return B_TRUE;
}

/*
 * We need to compute a fake position for drive_segs. This is because when
 * steering, we don't actually perform simple steering around our nosewheel.
 * Instead, the nosewheel swings by being articulated with the tug service
 * as the platform. So instead of simply passing our true position to
 * drive_segs, we pretend that our centerline actually passes through the
 * tug's fixed steering axle.
 */
static vehicle_pos_t
corr_acf_pos(void) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar())
        return bp.cur_pos;
/* BP_TOWBAR_END */
    vect2_t dir = hdg2dir(bp.cur_pos.hdg);
    vect2_t main_pos = vect2_add(bp.cur_pos.pos,
                                 vect2_scmul(dir, -bp.acf.main_z));
    vect2_t nw_pos = vect2_add(bp.cur_pos.pos,
                               vect2_scmul(dir, -bp.acf.nw_z));
    double tug_rear2acf_nw_l = tug_rear2acf_nw();
    double steer, corr_hdg;
    vect2_t tug_rear_pos, corr_dir, corr_pos;

    VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1), ==, 1);
    tug_rear_pos = vect2_add(nw_pos, vect2_scmul(hdg2dir(normalize_hdg(
            bp.cur_pos.hdg + steer + 180)), tug_rear2acf_nw_l));
    corr_dir = vect2_sub(tug_rear_pos, main_pos);
    corr_pos = vect2_add(main_pos, vect2_set_abs(corr_dir, bp.acf.main_z));
    corr_hdg = dir2hdg(corr_dir);

    return ((vehicle_pos_t) {corr_pos, corr_hdg, bp.cur_pos.spd});
}

/*
 * Read-only route distance for the Ground Operations display. This mirrors
 * the legacy drive_segs distance inputs and never feeds back into steering,
 * speed control or segment completion.
 */
static double
route_distance_remaining(void)
{
    const seg_t *seg = list_head(&bp.segs);
    vehicle_pos_t pos;
    double remaining = 0;

    if (seg == NULL)
        return (NAN);

    pos = corr_acf_pos();
    if (seg->type == SEG_TYPE_STRAIGHT) {
        vect2_t fixed_pos = vect2_add(pos.pos,
            vect2_scmul(hdg2dir(pos.hdg), bp.veh.fixed_z_off));
        vect2_t dir = seg->backward ?
            vect2_neg(hdg2dir(seg->start_hdg)) :
            hdg2dir(seg->start_hdg);
        double travelled = vect2_dotprod(
            vect2_sub(fixed_pos, seg->start_pos), dir);

        remaining = MAX(seg->len - travelled, 0);
    } else {
        remaining = DEG2RAD(fabs(rel_hdg(pos.hdg, seg->end_hdg))) *
            seg->turn.r;
    }

    for (seg = list_next(&bp.segs, seg); seg != NULL;
        seg = list_next(&bp.segs, seg)) {
        if (seg->type == SEG_TYPE_STRAIGHT) {
            remaining += seg->len;
        } else {
            remaining += DEG2RAD(fabs(rel_hdg(seg->start_hdg,
                seg->end_hdg))) * seg->turn.r;
        }
    }

    return (remaining);
}

/*
 * Record the closest point on the active planner segment to the same fixed
 * steering point used by drive_segs. Straight-segment cross-track is signed
 * right-positive; turn cross-track is signed outside-positive.
 */
static void
telemetry_route_tracking(const seg_t *seg, const vehicle_pos_t *corr_pos)
{
    vect2_t fixed_pos = vect2_add(corr_pos->pos,
        vect2_scmul(hdg2dir(corr_pos->hdg), bp.veh.fixed_z_off));
    vect2_t reference, route_dir;
    double cross_track, route_hdg;

    if (seg->type == SEG_TYPE_STRAIGHT) {
        vect2_t offset;

        route_dir = hdg2dir(seg->start_hdg);
        reference = vect2_add(seg->start_pos, vect2_scmul(route_dir,
            vect2_dotprod(vect2_sub(fixed_pos, seg->start_pos),
            route_dir)));
        offset = vect2_sub(fixed_pos, reference);
        cross_track = vect2_dotprod(offset,
            vect2_norm(route_dir, B_TRUE));
        route_hdg = seg->start_hdg;
    } else {
        vect2_t center = vect2_add(seg->start_pos,
            vect2_set_abs(vect2_norm(hdg2dir(seg->start_hdg),
            seg->turn.right), seg->turn.r));
        vect2_t radial = vect2_sub(fixed_pos, center);
        double radial_distance = vect2_abs(radial);

        if (radial_distance < 1e-6)
            return;
        reference = vect2_add(center,
            vect2_set_abs(radial, seg->turn.r));
        route_dir = vect2_norm(vect2_sub(reference, center),
            seg->turn.right);
        cross_track = radial_distance - seg->turn.r;
        route_hdg = dir2hdg(route_dir);
    }

    bp_telem.route_reference_x_m = reference.x;
    bp_telem.route_reference_z_m = reference.y;
    bp_telem.route_cross_track_m = cross_track;
    bp_telem.route_heading_error_deg = rel_hdg(corr_pos->hdg, route_hdg);
}

static bool_t
motion_pilot_interrupt(void)
{
    return dr_getf(&drs.lbrake) >= BRAKE_PEDAL_THRESH ||
        dr_getf(&drs.rbrake) >= BRAKE_PEDAL_THRESH || pbrake_is_set();
}

static void
motion_progress(const vehicle_pos_t *pose, double target)
{
    vect2_t dir = hdg2dir(pose->hdg);
    vect2_t fixed = vect2_add(pose->pos, vect2_scmul(dir, bp.veh.fixed_z_off));
    if (target == 0) {
        motion.progress_t = NAN;
        return;
    }
    if (target < 0)
        dir = vect2_neg(dir);
    if (!isfinite(motion.progress_t) ||
        vect2_dotprod(vect2_sub(fixed, motion.progress_pos),
            motion.progress_dir) >= 0.02) {
        motion.progress_pos = fixed;
        motion.progress_dir = dir;
        motion.progress_t = bp.cur_t;
    } else if (bp.cur_t - motion.progress_t >= 2) {
        motion_fault("Fast pushback stopped: no forward progress");
    }
}

static bool_t
motion_envelope(const vehicle_pos_t *pos, const seg_t *seg, double factor,
    double steer, bool_t monitor, motion_envelope_t *env)
{
    double mass = dr_getf(&drs.acf_mass);
    double cruise = seg->backward ? bp.veh.max_rev_spd : bp.veh.max_fwd_spd;
    if (!drive_route_envelope(pos, &bp.veh, &bp.segs, factor,
        bp.cur_pos.spd, cruise * factor, steer, mass,
        FORCE_PER_TON * (mass / 1000), bp.last_force, env)) {
        motion_fault("Fast pushback stopped: no valid braking envelope");
        return B_FALSE;
    }
    bp_telem.motion_distance_m = env->binding ? env->distance_m : NAN;
    bp_telem.motion_limit_mps = env->allowed_mps;
    bp_telem.motion_decel_mps2 = env->b_mps2;
    bp_telem.motion_reaction_s = env->reaction_s;
    if (monitor) {
        motion_envelope_fault_t err = motion_envelope_monitor(
            &motion.envelope_watch, env, bp.last_force, bp.d_t);
        if (err != MOTION_ENV_OK) {
            motion_fault(err == MOTION_ENV_OVERSPEED ?
                "Fast pushback stopped: braking envelope exceeded" :
                err == MOTION_ENV_NO_DECEL ?
                "Fast pushback stopped: aircraft not decelerating" :
                "Fast pushback stopped: invalid braking observation");
            return B_FALSE;
        }
    }
    return B_TRUE;
}

/* BP_BAR_FINISH_BEGIN */
static vect2_t
towbar_main_pos(void)
{
    return vect2_add(bp.cur_pos.pos,
        vect2_scmul(hdg2dir(bp.cur_pos.hdg), -bp.acf.main_z));
}

static bool
towbar_finish_aligned(void)
{
    const bp_bar_finish_t *s = &motion.finish;
    const tug_t *tug = bp_ls.tug;
    vect2_t p = towbar_main_pos();
    return hypot(p.x - s->goal_x, p.y - s->goal_y) <= .25 &&
        fabs(rel_hdg(bp.cur_pos.hdg, s->goal_hdg)) <= 1 &&
        fabs(tug->cur_steer) <= TOW_COMPLETE_TUG_STEER_THRESH &&
        fabs(BP_BAR_DEG(tug->bar.a)) <= TOW_COMPLETE_ACF_STEER_THRESH &&
        fabs(BP_BAR_DEG(tug->bar.b)) <= 2;
}

/* Only a short, tangent reverse straight may share a profile with the
 * preceding arc. Check the cached endpoints as well as the headings. */
static bool
towbar_finish_pair(const seg_t *arc, const seg_t *line)
{
    if (!line || line != list_tail(&bp.segs) ||
        line->type != SEG_TYPE_STRAIGHT || !line->backward ||
        !(line->len > 0 && line->len < .5 * bp.veh.wheelbase) ||
        !is_valid_hdg(line->start_hdg) || !is_valid_hdg(line->end_hdg) ||
        !(fabs(rel_hdg(arc->end_hdg, line->start_hdg)) < .01 &&
        fabs(rel_hdg(line->start_hdg, line->end_hdg)) < .01 &&
        vect2_dist(arc->end_pos, line->start_pos) < .01))
        return false;
    vect2_t center = vect2_add(arc->start_pos, vect2_scmul(
        vect2_norm(hdg2dir(arc->start_hdg), arc->turn.right), arc->turn.r));
    vect2_t joint = vect2_sub(center, vect2_scmul(
        vect2_norm(hdg2dir(arc->end_hdg), arc->turn.right), arc->turn.r));
    vect2_t end = vect2_sub(line->start_pos,
        vect2_scmul(hdg2dir(line->start_hdg), line->len));
    return vect2_dist(joint, arc->end_pos) < .25 &&
        vect2_dist(end, line->end_pos) < .02;
}

/* A final arc needs one aircraft wheelbase plus room for both joints
 * to unwind. A tangent tail gives the joints additional travel. */
static double
towbar_finish_lead(const seg_t *seg)
{
    const tug_t *tug = bp_ls.tug;
    if (!seg || !seg->backward || seg->type != SEG_TYPE_TURN ||
        !is_valid_hdg(seg->start_hdg) || !is_valid_hdg(seg->end_hdg) ||
        !isfinite(seg->turn.r) || !tug->bar.attached || !tug->bar.sample_valid ||
        push_manual.requested || slave_mode ||
        dr_geti(&drs.rwy_friction) != RWY_FRICTION_GOOD)
        return 0;
    double lead = bp.veh.wheelbase + 2 * (bp_bar_span(&tug->info->bar,
        tug->bar.pitch) + tug->info->rear_z - tug->info->bar.hitch_z);
    double arc = BP_BAR_RAD(motion_envelope_sweep(seg->start_hdg,
        seg->end_hdg, seg->turn.right ? -1 : 1)) * seg->turn.r;
    const seg_t *line = list_next(&bp.segs, seg);
    if (line && !towbar_finish_pair(seg, line))
        return 0;
    /* At takeover the ideal remaining sweep must fit the solver's
     * heading domain, even at the early edge of the entry window. */
    if (line && lead - line->len >= seg->turn.r * sin(BF_MAX_HEADING))
        return 0;
    double radius_min = line ? 1.15 : 1.8;
    return seg->turn.r >= radius_min * lead && arc >= 1.25 * lead ? lead : 0;
}

/* Reserve tractor travel before the bend and before profile takeover.
 * The old 1x regulator measures the pin, not the rear axle. */
static double
towbar_finish_approach(const seg_t *seg, double speed, double factor)
{
    const seg_t *last = list_tail(&bp.segs);
    if (speed >= 0 || !seg->backward || motion.finish.tried)
        return speed;
    if (seg != last && seg->type == SEG_TYPE_TURN) {
        double lead = towbar_finish_lead(seg);
        if (lead > 0) {
            vect2_t fixed = towbar_main_pos();
            double arc = motion_envelope_arc_m(seg->start_pos.x, seg->start_pos.y,
                seg->start_hdg, seg->end_hdg, seg->turn.r, seg->turn.right,
                true, true, fixed.x, fixed.y);
            if (arc < lead + bp.veh.wheelbase)
                return fmax(speed, -bp.veh.max_rev_spd * (factor == 1 ? .81 : .84));
        }
        return speed;
    }
    if ((seg != last && (seg->type != SEG_TYPE_STRAIGHT ||
        list_next(&bp.segs, seg) != last)) || !towbar_finish_lead(last))
        return speed;
    double along = vect2_dotprod(vect2_sub(last->start_pos, towbar_main_pos()),
        hdg2dir(last->start_hdg));
    if (seg != last && along < -bp.veh.wheelbase)
        return speed;
    const bp_bar_state_t *bar = &bp_ls.tug->bar;
    double scale = along < 10 ? (factor == 1 ? .81 : .84) :
        (factor == 1 ? .89 : .94) * cos(bar->a) * cos(bar->b);
    return fmax(speed, -bp.veh.max_rev_spd * scale);
}

/* Return true if this frame belongs to the terminal controller. Keep the
 * terminal segments in the list (including during pause) until a verified stop. */
static bool
towbar_finish(seg_t *seg, bool hold, double factor, const motion_envelope_t *env)
{
    bp_bar_finish_t *s = &motion.finish;
    const tug_t *tug = bp_ls.tug;
    const bp_bar_state_t *bar = &tug->bar;
    seg_t *goal = list_tail(&bp.segs);
    bool pair = seg != goal;
    double lead = (!s->active || pair) ? towbar_finish_lead(seg) : 0;
    /* Bind the pair before speed preparation. Never revert to the ordinary
     * segment driver if a prepared route or its prerequisites change. */
    if (pair && lead > 0 && !s->active && !s->tail && !hold && !s->tried) {
        s->tail = goal->len;
        s->radius = seg->turn.r;
        s->turn_right = seg->turn.right;
        s->start_x = seg->start_pos.x;
        s->start_y = seg->start_pos.y;
        s->start_hdg = seg->start_hdg;
        s->joint_x = seg->end_pos.x;
        s->joint_y = seg->end_pos.y;
        s->arc_hdg = seg->end_hdg;
        s->line_hdg = goal->start_hdg;
        s->line_x = goal->start_pos.x;
        s->line_y = goal->start_pos.y;
        s->goal_x = goal->end_pos.x;
        s->goal_y = goal->end_pos.y;
        s->goal_hdg = goal->end_hdg;
        s->factor = factor;
    }
    if ((s->active || s->tail > 0) && (pair != (s->tail > 0) || !seg->backward ||
        seg->type != SEG_TYPE_TURN || goal->end_pos.x != s->goal_x ||
        goal->end_pos.y != s->goal_y || goal->end_hdg != s->goal_hdg ||
        factor != s->factor || !bar->attached || push_manual.requested))
        goto invalid;
    if (s->tail > 0 && (!(lead > 0) || s->tail != goal->len ||
        s->radius != seg->turn.r || s->turn_right != seg->turn.right ||
        s->start_x != seg->start_pos.x || s->start_y != seg->start_pos.y ||
        s->start_hdg != seg->start_hdg || s->arc_hdg != seg->end_hdg ||
        s->joint_x != seg->end_pos.x || s->joint_y != seg->end_pos.y ||
        s->line_hdg != goal->start_hdg || s->line_x != goal->start_pos.x ||
        s->line_y != goal->start_pos.y))
        goto invalid;
    if (hold) {
        /* Do not let drive_segs consume a prepared arc while braking. */
        if (!s->active && !s->tail)
            return false;
        s->observed = false;
        push_at_speed(0, bp.veh.max_decel, B_TRUE, B_TRUE);
        return true;
    }
    if (!s->active && (s->tried || !(lead > 0) ||
        (!pair && bp.cur_pos.spd >= -SPEED_COMPLETE_THRESH)))
        return false;
    vect2_t fixed = towbar_main_pos(), dir = hdg2dir(goal->end_hdg);
    vect2_t delta = vect2_sub(fixed, goal->end_pos);
    bf_sample_t p = { .x = vect2_dotprod(delta, dir),
        .y = -vect2_dotprod(delta, vect2_norm(dir, B_TRUE)),
        .h = BP_BAR_RAD(rel_hdg(goal->end_hdg, bp.cur_pos.hdg)),
        .a = bar->a, .b = bar->b };
    if (!s->active) {
        bf_geometry_t g = {bp.veh.wheelbase,
            bp_bar_span(&tug->info->bar, bar->pitch),
            tug->info->rear_z - tug->info->bar.hitch_z, tug->veh.wheelbase,
            BP_BAR_RAD(fmin(80, bp.veh.max_steer)), BP_BAR_RAD(tug->veh.max_steer),
            BP_BAR_RAD(tug->info->bar.max_yaw), seg->turn.r,
            seg->turn.right ? 1 : -1, bp.veh.max_rev_spd, factor, pair ? goal->len : 0};
        /* Do not silently fall through to ordinary segment retirement
         * after missing the takeover window for a joint profile. */
        if (pair && (!isfinite(p.x) || p.x < .95 * lead))
            goto invalid;
        if (!(p.x <= lead && p.x >= .95 * lead))
            return false;
        double arc = motion_envelope_arc_m(seg->start_pos.x, seg->start_pos.y,
            seg->start_hdg, seg->end_hdg, seg->turn.r, seg->turn.right,
            true, true, fixed.x, fixed.y);
        if (!(arc > 0 && arc < 1.25 * lead)) {
            if (pair)
                goto invalid;
            return false;
        }
        s->tried = true;
        if (!bf_plan(s, &g, p)) {
            if (pair)
                goto invalid;
            return false;
        }
        s->goal_x = goal->end_pos.x;
        s->goal_y = goal->end_pos.y;
        s->goal_hdg = goal->end_hdg;
        s->factor = factor;
    }

    bf_command_t cmd;
    double mass = dr_getf(&drs.acf_mass);
    if (!(isfinite(mass) && mass > 0) || !bf_follow(s, p, factor, bp.d_t,
        -bp.cur_pos.spd, -bp.last_force / mass, &cmd) ||
        fabs(BP_BAR_DEG(cmd.steer)) > bp.veh.max_steer)
        goto invalid;
    bool stopped = s->braking && fabs(bp.cur_pos.spd) < .01;
    if (stopped && !towbar_finish_aligned())
        goto invalid;

    bp_telem.route_steer_cmd_deg = BP_BAR_DEG(cmd.steer);
    telemetry_route_tracking(seg, &bp.cur_pos);
    bp_telem.applied_steer_cmd_deg = BP_BAR_DEG(cmd.steer);
    turn_nosewheel(BP_BAR_DEG(cmd.steer));
    double speed = -cmd.speed * factor;
    double brake = cmd.brake * mass;
    if (factor > 1) {
        /* Towbar steering changes the request only; the observed steering
         * used to construct the envelope is still current. */
        motion_envelope_t zero = *env;
        /* The zero-speed bound is at the stop, not the tangent point. */
        double remaining = pair ? fmax(0, p.x) : motion_envelope_arc_m(
            seg->start_pos.x, seg->start_pos.y, seg->start_hdg, seg->end_hdg,
            seg->turn.r, seg->turn.right, true, true, fixed.x, fixed.y);
        if (!motion_envelope_bound(&zero, remaining, 0, MOTION_BOUND_END) ||
            motion_envelope_monitor(&motion.finish_watch, &zero, bp.last_force,
            bp.d_t) != MOTION_ENV_OK)
            goto invalid;
        motion_progress(&bp.cur_pos, speed);
        if (motion.fault)
            return true;
        speed = fmax(speed, -env->allowed_mps);
        if (env->intervene)
            brake = env->brake_force_n;
        motion.envelope_watch.was_intervening = env->intervene;
        motion.envelope_watch.previous_brake_n = env->brake_force_n;
    } else {
        speed /= fmax(.1, cos(p.a));
    }
    if (isfinite(brake))
        bp.motion_integral = 0;
    bp.motion_brake_force = brake;
    push_at_speed(speed, bp.veh.max_accel, B_TRUE, s->braking);
    bp.motion_brake_force = NAN;
    if (motion.fault || motion.reanchor || motion_pilot_interrupt() ||
        !stopped || bp.last_force != 0)
        return true;
    s->finished = true;
    s->active = s->neutral = false;
    if (pair) {
        list_remove(&bp.segs, goal);
        free(goal);
    }
    list_remove(&bp.segs, seg);
    free(seg);
    return true;

invalid:
    motion_fault("Towbar pushback stopped: invalid final alignment");
    s->neutral = false;
    return true;
}

/* BP_BAR_FINISH_END */
static bool_t
bp_run_push(bool_t hold_requested) {
    double factor = motion_factor();
    bool_t monitor = !hold_requested;

    if ( push_manual.active) {
        return bp_run_push_manual();
    }

/* BP_TOWBAR_BEGIN */
    if (is_towbar() && list_head(&bp.segs) != NULL) {
        bp_ls.tug->bar.manual = false;
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
    }
/* BP_TOWBAR_END */
    if (hold_requested && bp.pause_hold) {
        /*
         * The route and steering command are intentionally frozen after the
         * stationary hold is reached. Resume re-enters the normal route
         * controller with its preserved segment and legacy steering state.
         */
        push_at_speed(0, bp.veh.max_decel, B_TRUE, B_TRUE);
        return (list_head(&bp.segs) != NULL);
    }

    seg_t *seg = list_head(&bp.segs);
    /*
     * We memorize the direction of this segment in case we flip segments
     * and the next one goes in the opposite direction.
     */
    bool_t last_backward = (seg != NULL ? seg->backward : B_FALSE);

    while (seg != NULL) {
        double steer, speed;
        double measured_steer = NAN;
        motion_envelope_t env;
        /* The planner's final crawl can return without setting this flag. */
        bool_t decel = B_FALSE;
        vehicle_pos_t corr_pos;

        /* Pilot pressed brake pedals or set parking brake, stop */
        if (factor == 1 && (dr_getf(&drs.lbrake) >= BRAKE_PEDAL_THRESH ||
            dr_getf(&drs.rbrake) >= BRAKE_PEDAL_THRESH ||
            pbrake_is_set())) {
            tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
            dr_setf(&drs.axial_force, 0);
            dr_setf(&drs.rot_force_N, 0);
/* BP_TRACE_BEGIN */
            bp_trace_force_clear();
/* BP_TRACE_END */
            bp.last_force = 0;
            break;
        }
        /*
         * If we have reversed direction, wait a little to simulate
         * the driver changing gear and flipping around.
         */
        if (bp.reverse_t != 0.0) {
/* BP_TOWBAR_BEGIN */
            if (is_towbar() && fabs(bp.cur_pos.spd) >= SPEED_COMPLETE_THRESH) {
                push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
                break;
            }
/* BP_TOWBAR_END */
            if (bp.cur_t - bp.reverse_t <
                artificial_delay(2 * STATE_TRANS_DELAY) ||
                (factor > 1 && fabs(bp.cur_pos.spd) >= SPEED_COMPLETE_THRESH)) {
                push_at_speed(0, bp.veh.max_accel, B_TRUE,
                              B_FALSE);
                break;
            }
            bp.reverse_t = 0.0;
        }
        corr_pos = corr_acf_pos();
        vehicle_pos_t ref_pos = corr_pos;
        double dt = bp.d_t;
        if (factor > 1) {
            dr_getvf(&drs.tire_steer_cmd, &measured_steer, bp.acf.nw_i, 1);
            if (!motion_envelope(&corr_pos, seg, factor, measured_steer,
                monitor, &env)) {
                push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
                return B_TRUE;
            }
            monitor = B_FALSE;
            ref_pos.spd /= factor;
            dt *= factor;
        }
/* BP_BAR_FINISH_BEGIN */
        if (is_towbar() && towbar_finish(seg, hold_requested, factor,
            factor > 1 ? &env : NULL))
            return !motion.finish.finished;
/* BP_BAR_FINISH_END */
/* BP_TRACE_BEGIN */
        bp_trace_route_owner(1);
/* BP_TRACE_END */
        bool_t driving = drive_segs(&ref_pos, &bp.veh, &bp.segs,
            &bp.last_mis_hdg, dt, &steer, &speed, &decel);
/* BP_TRACE_BEGIN */
        bp_trace_route_owner(0);
/* BP_TRACE_END */
        if (driving) {
/* BP_BAR_FINISH_BEGIN */
            if (is_towbar() && !hold_requested)
                speed = towbar_finish_approach(seg, speed, factor);
/* BP_BAR_FINISH_END */
            if (factor > 1) {
                if (!isfinite(steer) || !isfinite(speed))
                    motion_invalid_sample("Fast pushback stopped: invalid route command");
                else if (!hold_requested)
                    motion_progress(&corr_pos, speed);
                if (motion.fault) {
                    push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
                    return B_TRUE;
                }
            }
            bp_telem.route_steer_cmd_deg = steer;
            telemetry_route_tracking(seg, &corr_pos);
            if (!(factor == 2 && !hold_requested &&
                motion_terminal_steer(seg, &corr_pos, &steer)) && nearing_end(&corr_pos))
                steer = 0;
            bp_telem.applied_steer_cmd_deg = steer;
            turn_nosewheel(steer);
/* BP_TOWBAR_BEGIN */
            if (is_towbar() && !seg->backward) {
                tug_t *tug = bp_ls.tug;
                bp_bar_state_t *bar = &tug->bar;
                vect2_t main = vect2_add(corr_pos.pos,
                    vect2_scmul(hdg2dir(corr_pos.hdg), -bp.acf.main_z));
                bar->tractor_curvature = bp_bar_forward_curvature(&bp.segs,
                    main, corr_pos.hdg, bp.veh.wheelbase,
                    bp_bar_span(&tug->info->bar, bar->pitch),
                    tug->info->rear_z - tug->info->bar.hitch_z, bar);
                bar->path_active = true;
                if (!isfinite(bar->tractor_curvature)) {
                    motion_fault("Towbar pushback stopped: invalid route projection");
                    push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
                    return B_TRUE;
                }
            }
/* BP_TOWBAR_END */
            if (factor > 1 && !hold_requested) {
                /* G1 will use the angle just written by turn_nosewheel. */
                double applied;
                dr_getvf(&drs.tire_steer_cmd, &applied, bp.acf.nw_i, 1);
                if (motion.fault)
                    return B_TRUE;
                if (applied != measured_steer &&
                    !motion_envelope(&corr_pos, seg, factor, applied,
                        B_FALSE, &env)) {
                    push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
                    return B_TRUE;
                }
                speed = copysign(fmin(fabs(speed * factor), env.allowed_mps),
                    speed);
                if (env.intervene) {
                    bp.motion_integral = 0;
                    bp.motion_brake_force = env.brake_force_n;
                }
                motion.envelope_watch.was_intervening = env.intervene;
                motion.envelope_watch.previous_brake_n = env.brake_force_n;
            }
            if (factor == 1) {
                /* Only the legacy regulator measures speed along the tug. */
                double nw_defl = rel_hdg(bp.cur_pos.hdg, bp_ls.tug->pos.hdg);
/* BP_TOWBAR_BEGIN */
                if (is_towbar())
                    nw_defl = BP_BAR_DEG(bp_ls.tug->bar.a);
/* BP_TOWBAR_END */
                speed /= MAX(cos(DEG2RAD(nw_defl)), 0.1);
            }
            if (hold_requested) {
                /*
                 * Keep running route and steering control while slowing so
                 * segment progress and legacy steering remain continuous.
                 * Only the longitudinal target is replaced with zero.
                 */
                push_at_speed(0, bp.veh.max_decel, B_TRUE, B_TRUE);
            } else {
                push_at_speed(speed, bp.veh.max_accel, B_TRUE, decel);
            }
            break;
        }
        seg = list_head(&bp.segs);
        if (factor > 1)
            motion.progress_t = NAN;
        if (seg != NULL && seg->backward != last_backward) {
            if (factor > 1) {
                bp.motion_integral = 0;
                motion_disarm_watch();
            }
            bp.reverse_t = bp.cur_t;
            last_backward = seg->backward;
        }
    }

    return (seg != NULL);
}

static bool_t
bp_run_push_manual(void) {
    double speed = 0;
    float angle = 0;

/* BP_TOWBAR_BEGIN */
    bool_t manual_towbar = towbar_manual_begin();
/* BP_TOWBAR_END */
    /* Pilot pressed brake pedals or set parking brake or manual pause, stop */
    if (dr_getf(&drs.lbrake) >= BRAKE_PEDAL_THRESH ||
        dr_getf(&drs.rbrake) >= BRAKE_PEDAL_THRESH ||
        pbrake_is_set()) {
        tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
        dr_setf(&drs.axial_force, 0);
        dr_setf(&drs.rot_force_N, 0);
/* BP_TRACE_BEGIN */
        bp_trace_force_clear();
/* BP_TRACE_END */
        bp.last_force = 0;
        return (push_manual.active);
    }
    /*
        * If we have reversed direction, wait a little to simulate
        * the driver changing gear and flipping around.
        */
    if (bp.reverse_t != 0.0) {
        if (bp.cur_t - bp.reverse_t <
            artificial_delay(2 * STATE_TRANS_DELAY)) {
            push_at_speed(0, bp.veh.max_accel, B_TRUE,
                            B_FALSE);
            return (push_manual.active);                
        }
        bp.reverse_t = 0.0;
    }


    if (push_manual.with_yoke) { 
/* BP_TOWBAR_BEGIN */
        if (manual_towbar) {
            if (dr_getvf32(&drs.joystick, &angle, 2, 1) != 1 ||
                !isfinite(angle))
                goto invalid_manual_input;
        } else
/* BP_TOWBAR_END */
        dr_getvf32(&drs.joystick, &angle, 2, 1);
    } else {
        angle = push_manual.angle/100.0;
    }
    angle *= bp.veh.max_steer;
/* BP_TOWBAR_BEGIN */
    if (manual_towbar && !isfinite(angle))
        goto invalid_manual_input;
/* BP_TOWBAR_END */
    bp_telem.route_steer_cmd_deg = angle;


    if (push_manual.with_yoke) {
        float speed_;
/* BP_TOWBAR_BEGIN */
        if (manual_towbar) {
            if (dr_getvf32(&drs.joystick, &speed_, 1, 1) != 1 ||
                !isfinite(speed_))
                goto invalid_manual_input;
        } else
/* BP_TOWBAR_END */
        dr_getvf32(&drs.joystick, &speed_, 1, 1);
        // pushing the yoke forward as accelerator
        // dr is negative when pushin forward
        speed_ = -speed_ ;
        if (speed_ < 0) {
            speed_ = 0;
        }
        speed = bp.veh.max_fwd_spd * (double)speed_;
    } else {
        //without yoke, always at "full" speed
        speed = bp.veh.max_fwd_spd;
    }
/* BP_TOWBAR_BEGIN */
    if (manual_towbar && !isfinite(speed))
        goto invalid_manual_input;
/* BP_TOWBAR_END */

    if (!push_manual.forward_direction){
        speed = -speed; 
    }


    // if in reverse (by default the max speed is the forward speed) , limiting also at the max reverse speed
    if ( speed < -bp.veh.max_rev_spd) {
        speed = -bp.veh.max_rev_spd;
    }
    // for high angle the forward speed is limit to the max rev speed value 
    if ( speed > bp.veh.max_rev_spd) {
        if ( fabs(angle)> MIN_STEER_ANGLE) {
        speed = bp.veh.max_rev_spd;
        }   
    }

    turn_nosewheel((double) angle);
   
    // reducing the speed using the angle of the tug or set to 0 if paused
    speed *= push_manual.pause ? 0 : MAX(cos(DEG2RAD(fabs(angle))), 0.1);
    push_at_speed(speed, bp.veh.max_accel, B_TRUE, false);

    return (push_manual.active);
/* BP_TOWBAR_BEGIN */
invalid_manual_input:
    turn_nosewheel(0);
    motion_fault("Towbar pushback stopped: articulation limit or invalid motion");
    push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
    return (push_manual.active);
/* BP_TOWBAR_END */
}


void manual_bp_start() {
/* BP_BAR_FINISH_BEGIN */
    motion.finish = (bp_bar_finish_t){0};
/* BP_BAR_FINISH_END */
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && bp_ls.tug->bar.manual && !motion.fault &&
        bp.step < PB_STEP_STOPPING) {
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
        /* A new accepted manual start supersedes a pending Stop. */
        motion.stop_requested = B_FALSE;
        bp.stop_from_pause_hold = B_FALSE;
    }
/* BP_TOWBAR_END */
    push_manual.active = true;
    push_manual.requested = false;
    push_manual.pause = false;
    push_manual.forward_direction = false;
    push_manual.angle = 0;
    logMsg(BP_INFO_LOG "Manual push:  Starting %s yoke support", push_manual.with_yoke ? "with" : "without");
}

void manual_bp_request(bool_t with_yoke) {
    push_manual.active = false;
    push_manual.requested = true;
    push_manual.with_yoke = with_yoke;
}

void manual_bp_stop(void) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && bp_ls.tug->bar.manual) {
        bp_ls.tug->bar.request = 0;
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
    }
/* BP_TOWBAR_END */
    push_manual.active = false;
    push_manual.requested = false;
}

bool_t manual_bp_is_running(void) {
    return (push_manual.active || push_manual.requested) ;
}

/*
 * Tears down a pushback session. This resets all state variables, unloads the
 * tug model and prepares us for another start.
 */
static void
bp_complete(void) {
/* BP_TOWBAR_BEGIN */
    const bool_t restore_leg = !is_towbar();
    const bool_t release_brakes = restore_leg || !bp.reconnect ||
        bp_ls.tug->bar.attached;
/* BP_TOWBAR_END */
    bool_t emergency_session = emergency_tow_is_active();
    bool_t emergency_completed = emergency_session &&
        bp.step == PB_STEP_DRIVING_AWAY;

    nw_completed();
/* BP_TRACE_BEGIN */
    if (bp_started)
        trace_record_frame();
    bp_trace_end();
/* BP_TRACE_END */
    telemetry_stop();
    motion_reset();
    bp_cam_cancel();
    /*
     * Needs to go before the bp_started check in case the planner has
     * placed segments, but user has not yet started pushback.
     */
    bp_delete_all_segs();

    manual_bp_stop();
    if (!bp_started) {
        late_plan_requested = B_FALSE;
        bp_done_notify();
        return;
    }

    bp_started = B_FALSE;
    bp_connected = B_FALSE;
    bp_conf_set_save_enabled(!bp_started);
    late_plan_requested = B_FALSE;
    plan_complete = B_FALSE; /* BP_DATAREF plan_complete */

    if (bp_ls.tug != NULL) {
        tug_free(bp_ls.tug);
        bp_ls.tug = NULL;
    }
    if (bp_ls.wing_walker != NULL) {
        wing_walker_free(bp_ls.wing_walker);
        bp_ls.wing_walker = NULL;
    }

    disco_intf_hide();

    if (!slave_mode) {
        dr_seti(&drs.override_steer, 0);
/* BP_TOWBAR_BEGIN */
        if (release_brakes)
/* BP_TOWBAR_END */
        if (!bp.fast_brakes_relinquished)
            brakes_set(B_FALSE);
/* BP_TOWBAR_BEGIN */
        if (restore_leg)
/* BP_TOWBAR_END */
        dr_setvf(&drs.leg_len, &bp.acf.nw_len, bp.acf.nw_i, 1);
    }

    bp_done_notify();
    /*
     * Reinitialize our state so we're starting with a clean slate
     * next time.
     */
    bp_state_init();
    if (emergency_session)
        bp_emergency_tow_session_end_notify(emergency_completed);
}

/*
 * Ends the operation after a tug failure. A tug that is not yet attached
 * keeps an accepted plan, so the next tug request can use it. The plan
 * keeps its legacy route policy: a saved route rejected for the current
 * aircraft stays protected from being overwritten.
 */
static void
bp_tug_failed(const char *msg)
{
    list_t segs;
    const bool_t preserve_rejected = bp.preserve_rejected_legacy_route;
    const bool_t keep_plan = !slave_mode && !bp_connected &&
        !emergency_tow_is_active() && !bp_cam_is_running() &&
        list_head(&bp.segs) != NULL;

    if (msg != NULL) {
        XPLMSpeakString(msg);
        logMsg(BP_WARN_LOG "Tug failure: %s", msg);
    }
    if (!keep_plan) {
        bp_complete();
        return;
    }
    list_create(&segs, sizeof(seg_t), offsetof(seg_t, node));
    list_move_tail(&segs, &bp.segs);
    bp_complete();
    list_move_tail(&bp.segs, &segs);
    list_destroy(&segs);
    bp.preserve_rejected_legacy_route = preserve_rejected;
    plan_complete = B_TRUE; /* BP_DATAREF plan_complete */
    logMsg(BP_INFO_LOG "Accepted plan kept for the next tug request");
}

/*
 * Returns B_TRUE when the late plan phase can be exited. This occurs when:
 * 1) if the machine is a master, the user must have completed the plan
 *	AND exited the pushback camera.
 * 2) if the machine is a slave, the plan_completed flag is synced from the
 *	master machine.
 */
static bool_t
late_plan_end_cond(void) {
    return ((!slave_mode && plan_complete && list_head(&bp.segs) != NULL &&
            !bp_cam_is_running() &&
            route_geometry_feasible(&bp.veh, &bp.segs)) ||
            (slave_mode && plan_complete)); /* BP_DATAREF plan_complete */
}

static bool_t
pb_step_tug_load(void) {
    bool_t tug_starts_next_plane = B_FALSE;
    (void) conf_get_b(bp_conf,"tug_starts_next_plane", &tug_starts_next_plane);

    if (!slave_mode) {
        char icao[8] = {0};
        char airline[1024] = {0};

        (void) find_nearest_airport(icao);
        if (acf_is_airliner())
            read_acf_airline(airline);

        bp_ls.tug = tug_alloc_auto(dr_getf(&drs.mtow),
                                   dr_getf(&drs.leg_len), bp.acf.tirrad,
                                   bp.acf.nw_type, strcmp(icao, "") != 0 ? icao : NULL,
                                   airline);
        if (bp_ls.tug == NULL) {
            /* tug_alloc_auto already spoke the error */
            nw_fault(BP_NW_CONTROLLER_FAILURE);
            bp_tug_failed(NULL);
            return (B_FALSE);
        }
        strlcpy(bp_tug_name, bp_ls.tug->info->tug_name,
                sizeof(bp_tug_name));
    } else {
        char tug_name[sizeof(bp_tug_name)];
        char *ext;
        char icao[8] = {0};
        char airline[1024] = {0};

        /* make sure the tug name is properly terminated */
        memcpy(tug_name, bp_tug_name, sizeof(tug_name));
        tug_name[sizeof(tug_name) - 1] = '\0';

        /* wait until the tug name has been synced */
        if (strcmp(tug_name, "") == 0)
            return (B_TRUE);

        /* security check - must not contain a dir separator */
        if (strchr(tug_name, '/') != NULL ||
            strchr(tug_name, '\\') != NULL)
            return (B_TRUE);

        /* sanity check - must end in '.tug' */
        ext = strrchr(tug_name, '.');
        if (ext == NULL || strcmp(&ext[1], "tug") != 0)
            return (B_TRUE);

        (void) find_nearest_airport(icao);

        if (acf_is_airliner())
            read_acf_airline(airline);
        bp_ls.tug = tug_alloc_man(tug_name, bp.acf.tirrad, icao,
                                  airline);
        if (bp_ls.tug == NULL) {
            char msg[256];
            snprintf(msg, sizeof(msg), _("ERROR: "
                                         "master requested tug \"%s\", which we don't have "
                                         "in our in our library. Please sync your tug "
                                         "libraries before trying again."), tug_name);
            logMsg(BP_ERROR_LOG "%s", msg);
            XPLMSpeakString(msg);
            nw_fault(BP_NW_CONTROLLER_FAILURE);
            bp_tug_failed(NULL);
            return (B_FALSE);
        }
    }
    bp.veh.max_fwd_spd = MIN(bp.veh.max_fwd_spd,
        bp_ls.tug->info->max_tow_fwd_speed);
    bp.veh.max_rev_spd = MIN(bp.veh.max_rev_spd,
        bp_ls.tug->info->max_tow_rev_speed);
    bool_t display_marshaller = B_TRUE;
    (void)conf_get_b(bp_conf, "display_marshaller", &display_marshaller);
    if (wing_walker_should_allocate(display_marshaller != B_FALSE,
        emergency_tow_allows_wing_walker()) && bp_ls.wing_walker == NULL) {
        char *walker_path = mkpathname(bp_xpdir, bp_plugindir, "objects",
            "wing_walker", "wing_walker.obj", NULL);

        bp_ls.wing_walker = wing_walker_alloc(walker_path);
        free(walker_path);
    } else if (!emergency_tow_allows_wing_walker()) {
        ASSERT(bp_ls.wing_walker == NULL);
        logMsg(BP_INFO_LOG "Emergency Tow wing-walker guard active; no "
            "wing-walker object will be loaded or rendered");
    } else if (!display_marshaller) {
        ASSERT(bp_ls.wing_walker == NULL);
        logMsg(BP_INFO_LOG "Marshaller display disabled in Preferences; no "
            "wing-walker object will be loaded or rendered");
    }
    telemetry_start();
    if (!bp_ls.tug->info->drive_debug) {
        vect2_t p_start, dir;
        dir = hdg2dir(bp.cur_pos.hdg);
        if (tug_starts_next_plane) {
            p_start = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                            -bp.acf.nw_z + TUG_APPCH_SHORT_DIST));
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                p_start = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_short_approach(TUG_APPCH_SHORT_DIST)));
/* BP_TOWBAR_END */
            tug_set_pos(bp_ls.tug, p_start, normalize_hdg(bp.cur_pos.hdg), 0);
        } else {
            p_start = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                            -bp.acf.nw_z + TUG_APPCH_LONG_DIST));
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                p_start = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_long_approach()));
/* BP_TOWBAR_END */
            p_start = vect2_add(p_start, vect2_scmul(vect2_norm(dir,
                                                                B_TRUE), 10 * bp_ls.tug->veh.wheelbase));
            tug_set_pos(bp_ls.tug, p_start, normalize_hdg(bp.cur_pos.hdg -
                                                    90), bp_ls.tug->veh.max_fwd_spd);
        }                                               
    } else {
        tug_set_pos(bp_ls.tug, bp.cur_pos.pos, bp.cur_pos.hdg, 0);
    }
    bp.step++;
    bp.step_start_t = bp.cur_t;

    return (B_TRUE);
}

static void
pb_step_start(void) {
    if (!bp_ls.tug->info->drive_debug) {
        vect2_t left_off, p_end, dir;
        bool_t tug_starts_next_plane = B_FALSE;
        (void) conf_get_b(bp_conf,"tug_starts_next_plane", &tug_starts_next_plane);

        dir = hdg2dir(bp.cur_pos.hdg);

        if (tug_starts_next_plane) {
            left_off = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                            -bp.acf.nw_z + TUG_APPCH_SHORT_DIST));
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                left_off = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_short_approach(TUG_APPCH_SHORT_DIST)));
/* BP_TOWBAR_END */
            tug_set_pos(bp_ls.tug, left_off, normalize_hdg(bp.cur_pos.hdg), 0.1 * bp_ls.tug->veh.max_fwd_spd);                                                
            p_end = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                        (-bp.acf.nw_z) + bp_ls.tug->info->apch_dist));
/* BP_TOWBAR_BEGIN */
            if (is_towbar()) {
                if (!tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg)) {
                    bp_tug_failed(_("Towbar tug cannot plan a clear path"));
                    return;
                }
            } else
/* BP_TOWBAR_END */
             VERIFY(tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg));
        } else {
            left_off = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                            -bp.acf.nw_z + TUG_APPCH_LONG_DIST));
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                left_off = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_long_approach()));
/* BP_TOWBAR_END */
            left_off = vect2_add(left_off, vect2_scmul(
                    vect2_norm(dir, B_FALSE), 2 * bp_ls.tug->veh.wheelbase));
            p_end = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                        (-bp.acf.nw_z) + bp_ls.tug->info->apch_dist));

/* BP_TOWBAR_BEGIN */
            if (is_towbar()) {
                if (!tug_drive2point(bp_ls.tug, left_off,
                    normalize_hdg(bp.cur_pos.hdg - 90)) ||
                    !tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg)) {
                    bp_tug_failed(_("Towbar tug cannot plan a clear path"));
                    return;
                }
            } else {
/* BP_TOWBAR_END */
            VERIFY(tug_drive2point(bp_ls.tug, left_off,
                                normalize_hdg(bp.cur_pos.hdg - 90)));
            VERIFY(tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg));
/* BP_TOWBAR_BEGIN */
            }
/* BP_TOWBAR_END */
        }
    } else {
        for (seg_t *seg = list_head(&bp.segs); seg != NULL;
             seg = list_next(&bp.segs, seg)) {
            seg_t *seg2 = safe_calloc(1, sizeof(*seg2));
            memcpy(seg2, seg, sizeof(*seg2));
            list_insert_tail(&bp_ls.tug->segs, seg2);
        }
    }

    msg_play(MSG_DRIVING_UP);
    bp.step++;
    bp.step_start_t = bp.cur_t;
    bp.last_voice_t = bp.cur_t;
}

static void
pb_step_driving_up_close(void) {
    if (!tug_is_stopped(bp_ls.tug)) {
        /*
         * Keep resetting the start time to enforce the state
         * transition delay once the tug stops.
         */
        bp.step_start_t = bp.cur_t;
    } else if (bp.cur_t - bp.step_start_t >=
        artificial_delay(STATE_TRANS_DELAY)) {
        tug_set_cradle_beeper_on(bp_ls.tug, B_TRUE);
        tug_set_cradle_lights_on(B_TRUE);
        tug_set_hazard_lights_on(B_TRUE);
        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_waiting_for_pbrake(void) {
    vect2_t p_end, dir;
    dr_t zibo_chocks;

    if (late_plan_requested) {
        /*
         * The automatic ground workflow owns the connection sequence.
         * Secure the aircraft without presenting a pilot gate before the
         * tug is physically attached.
         */
        if (!slave_mode && !cfg_ignore_park_break)
            brakes_set(B_TRUE);
    } else if ((!pbrake_is_set() && !cfg_ignore_park_break) ||
        /* wait until the rdy2conn message has stopped playing */
        bp.cur_t - bp.last_voice_t <
            artificial_delay(msg_dur(MSG_RDY2CONN))) {
        /* keep resetting the start time to enforce a delay */
        bp.step_start_t = bp.cur_t;
        return;
    }
    /*
     * After the parking brake is set and the message has finished
     * playing, wait a short moment until starting to move again.
     */
    if (bp.cur_t - bp.step_start_t < artificial_delay(STATE_TRANS_DELAY))
        return;

    /* Workaround for Zibo 737 chocks being set - remove them. */
    if (dr_find(&zibo_chocks, "laminar/B738/fms/chock_status") &&
        dr_geti(&zibo_chocks) != 0) {
        if (zibo_chocks.writable) {
            dr_seti(&zibo_chocks, 0);
        } else {
            XPLMSpeakString(_("Pushback warning: unable to remove "
                              "your chocks. Remove them yourself, or else I "
                              "won't be able to push your aircraft."));
            logMsg(BP_WARN_LOG "unable to remove your chocks.");
        }
    }

    dir = hdg2dir(bp_ls.tug->pos.hdg);
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        bp_bar_state_t *s = &bp_ls.tug->bar;
        bp_bar_state_t target = *s;
        if (!towbar_connection_pitch(&target.pitch)) {
            bp_tug_failed(_("Towbar tug cannot reach the aircraft tow pin"));
            return;
        }
        p_end = towbar_origin(bp.cur_pos.pos, bp.cur_pos.hdg, &target);
        s->approach_pitch = target.pitch;
        s->approach_distance = vect2_dist(bp_ls.tug->pos.pos, p_end);
        if (!tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg)) {
            bp_tug_failed(_("Towbar tug cannot reach the aircraft tow pin"));
            return;
        }
        bp.step++;
        bp.step_start_t = bp.cur_t;
        return;
    } else
/* BP_TOWBAR_END */
    if (bp_ls.tug->info->lift_type == LIFT_GRAB) {
        p_end = vect2_add(bp_ls.tug->pos.pos, vect2_scmul(dir,
                                                          -(bp_ls.tug->info->apch_dist +
                                                            bp_ls.tug->info->lift_wall_z -
                                                            tug_lift_wall_off(bp_ls.tug))));
    } else {
        p_end = vect2_add(bp_ls.tug->pos.pos, vect2_scmul(dir,
                                                          -(bp_ls.tug->info->apch_dist + bp_ls.tug->info->plat_z)));
    }
    VERIFY(tug_drive2point(bp_ls.tug, p_end, bp.cur_pos.hdg));
    bp.step++;
    bp.step_start_t = bp.cur_t;
}

static void
pb_step_driving_up_connect(void) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        bp_bar_state_t *s = &bp_ls.tug->bar;
        bp_bar_state_t target = *s;
        target.pitch = s->approach_pitch;
        double remaining = vect2_dist(bp_ls.tug->pos.pos,
            towbar_origin(bp.cur_pos.pos, bp.cur_pos.hdg, &target));
        double fraction = bp_fast_ground_handling() ? 1 :
            1 - bp_bar_clamp(remaining / fmax(s->approach_distance, 0.01), 0, 1);
        double carry = BP_BAR_RAD(bp_ls.tug->info->bar.carry_pitch);
        s->pitch = carry + fraction * (s->approach_pitch - carry);
    }
/* BP_TOWBAR_END */
    if (!slave_mode && !cfg_ignore_park_break)
        brakes_set(B_TRUE);
    if (!tug_is_stopped(bp_ls.tug)) {
        /*
         * Keep resetting the start time to enforce a state
         * transition delay once the tug stops.
         */
        bp.step_start_t = bp.cur_t;
    } else if (bp.cur_t - bp.step_start_t >=
        artificial_delay(STATE_TRANS_DELAY)) {
        bp.winching.start_acf_pos = bp.cur_pos.pos;
        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_connect_grab(void) {
    double d_t = bp.cur_t - bp.step_start_t;
    double cradle_closed_fract =
        handling_fraction(d_t, PB_CONN_LIFT_DELAY);

    cradle_closed_fract = MAX(MIN(cradle_closed_fract, 1), 0);
    tug_set_lift_arm_pos(bp_ls.tug, 1 - cradle_closed_fract, B_TRUE);

    if (!slave_mode) {
        /* When grabbing, keep the aircraft firmly in place */
        if (!cfg_ignore_park_break)
            brakes_set(B_TRUE);
    }

    if (cradle_closed_fract >= 1) {
        nw_captured();
        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_connect_winch(void) {
    double d_t = bp.cur_t - bp.step_start_t;
    const tug_info_t *ti = bp_ls.tug->info;
    double winch_total, winched_dist;
    int rate_count;

    /* spend some time putting the winching strap in place */
    if (!bp.winching.complete &&
        d_t < artificial_delay(STATE_TRANS_DELAY))
        return;

    tug_set_lift_pos(0);
    tug_set_winch_on(bp_ls.tug, B_TRUE);

    /* after installing the strap, wait some more to make the pbrake call */
    if (!bp.winching.complete &&
        d_t < artificial_delay(2 * STATE_TRANS_DELAY)) {
        tug_set_lift_arm_pos(bp_ls.tug, 1.0, B_TRUE);
        return;
    }

    if (!bp.winching.complete && pbrake_is_set()) {
        if (!bp.winching.pbrk_rele_called) {
            msg_play(MSG_WINCH);
            bp.last_voice_t = bp.cur_t;
            bp.winching.pbrk_rele_called = B_TRUE;
        }
        return;
    }

    if (!slave_mode) {
        brakes_set(B_FALSE);
    }

    winch_total = ti->lift_wall_z - ti->plat_z -
                  tug_lift_wall_off(bp_ls.tug);
    winched_dist = vect2_dist(bp.winching.start_acf_pos, bp.cur_pos.pos);
    if (winched_dist < winch_total && !bp.winching.complete) {
        /*
         * While 'winch_total' tells us how far we need to winch,
         * the animation values are as a proportion of the maximum
         * possible winching distance (i.e. at the smallest tirrad).
         */
        double x = winched_dist / (ti->lift_wall_z - ti->plat_z);
        if (!slave_mode) {
            double lift = ti->plat_h * x + bp.acf.nw_len;
            push_at_speed(0.05, 0.05, B_FALSE, B_FALSE);
            dr_setvf(&drs.leg_len, &lift, bp.acf.nw_i, 1);
        }
        tug_set_lift_arm_pos(bp_ls.tug, 1 - x, B_TRUE);
        tug_set_TE_override(bp_ls.tug, B_TRUE);
        tug_set_TE_snd(bp_ls.tug, PB_LIFT_TE, bp.d_t);
        /*
         * While winching, we can simply look at the normal nose gear
         * animation speed to determine the gear rotation speed,
         * since our tug is standing still and it's the aircraft
         * which is moving.
         */
        rate_count = dr_getvf32(&drs.tire_rot_spd, &bp.anim.nosewheel_rot_spd,
                   bp.acf.nw_i, 1);
        if (rate_count != 1)
            nw_fault(BP_NW_INVALID_RATE);
        else if (nw_winch_geometry(winch_total, winched_dist,
            ti->lift_wall_z - ti->plat_z))
            nw_rate_written(NW_WINCH_LOADING);
    } else {
        bp.winching.complete = B_TRUE;
        /*
         * Stop nosewheel animation when we're done winching.
         */
        bp.anim.nosewheel_rot_spd = 0;
        if (nw_winch_geometry(winch_total, winched_dist,
            ti->lift_wall_z - ti->plat_z))
            nw_captured();
    }

    if (bp.winching.complete) {
        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_grab(void) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        tug_t *tug = bp_ls.tug;
        bp_bar_state_t *s = &tug->bar;
        if (!s->attached) {
            if (!towbar_connection_pitch(&s->pitch) ||
                vect2_dist(tug->pos.pos,
                    towbar_origin(bp.cur_pos.pos, bp.cur_pos.hdg, s)) > 1 ||
                fabs(rel_hdg(tug->pos.hdg, normalize_hdg(bp.cur_pos.hdg +
                    BP_BAR_DEG(s->a + s->b)))) > 5) {
                bp_tug_failed(_("Towbar tug cannot reach the aircraft tow pin"));
                return;
            }
            s->attached = true;
            s->sample_valid = true;
            s->stopping = false;
            s->path_active = false;
            s->manual = false;
            s->hold = (bp_bar_hold_t){0};
            if (bp.reconnect) {
                bp.fast_brakes_relinquished = B_FALSE;
                bp_fast_brake_handoff_reset(&bp.fast_brake_handoff, B_TRUE);
            }
            s->speed = s->steer = s->request = 0;
            towbar_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_FALSE);
        }
        if (!slave_mode && !cfg_ignore_park_break)
            brakes_set(B_TRUE);
        if (bp.cur_t - bp.step_start_t >= artificial_delay(PB_CONN_LIFT_DELAY)) {
            bp.step++;
            bp.step_start_t = bp.cur_t;
        }
        return;
    }
/* BP_TOWBAR_END */
    if (!slave_mode) {
        double steer = 0;
        dr_setvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1);
    }
    tug_set_cradle_beeper_on(bp_ls.tug, B_TRUE);
    tug_set_lift_in_transit(B_TRUE);
    if (bp_ls.tug->info->lift_type == LIFT_GRAB)
        pb_step_connect_grab();
    else
        pb_step_connect_winch();
}

static void
pb_step_lift(void) {
    double d_t;
    double lift;
    double lift_fract;

    if (late_plan_requested) {
        /*
         * Nose-gear capture is complete, but the lift has not started.
         * This is the first and only pilot gate in the automatic connection
         * workflow: the accepted plan releases us into the lift sequence.
         */
        bp.awaiting_plan = B_TRUE;
        bp_connected = B_TRUE;
        tug_set_lift_pos(0);
        tug_set_lift_in_transit(B_FALSE);
        tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
        tug_set_TE_override(bp_ls.tug, B_FALSE);
        if (emergency_tow_is_active())
            bp_emergency_tow_planner_notify();
        if (!late_plan_end_cond()) {
            bp_hint_status_str = emergency_tow_is_active() ?
                _("Tug connected, waiting for emergency tow plan") :
                _("Tug connected, waiting for pushback plan");
            if (!slave_mode && !bp_cam_is_running() &&
                !route_geometry_feasible(&bp.veh, &bp.segs)) {
                plan_complete = B_FALSE;
                bp_hint_status_str = bp_route_infeasible_message();
            }
            enable_replanning();
            return;
        }

        bp.awaiting_plan = B_FALSE;
        late_plan_requested = B_FALSE;
        if (!slave_mode) {
            plan_complete = B_TRUE; /* BP_DATAREF plan_complete */
            /* Late planning reaches the 1.13 save point after connection. */
            if (bp_legacy_routes() &&
                emergency_tow_allows_persistent_routes() &&
                !bp.preserve_rejected_legacy_route &&
                !push_manual.active && list_head(&bp.segs) != NULL) {
                route_save_legacy(&bp.segs);
            }
        }
        bp.step_start_t = bp.cur_t;
        logMsg(BP_INFO_LOG "%s plan accepted; beginning nose-gear lift "
            "after the pre-lift connection hold",
            emergency_tow_is_active() ? "Emergency Tow" : "Pushback");
    }

    d_t = bp.cur_t - bp.step_start_t;
    lift_fract = handling_fraction(d_t, PB_CONN_LIFT_DURATION);

    lift_fract = MAX(MIN(lift_fract, 1), 0);
    tug_set_lift_pos(lift_fract);

    /* Iterate the lift */
    lift = (bp_ls.tug->info->lift_height * lift_fract) + bp.acf.nw_len +
           tug_plat_h(bp_ls.tug);
    if (!slave_mode && !cfg_ignore_park_break) {
        brakes_set(B_TRUE);
/* BP_TOWBAR_BEGIN */
        if (!is_towbar()) {
/* BP_TOWBAR_END */
        dr_setvf(&drs.leg_len, &lift, bp.acf.nw_i, 1);
        nw_support_written(lift, lift_fract, B_FALSE);
/* BP_TOWBAR_BEGIN */
        }
/* BP_TOWBAR_END */
    }
/* BP_TOWBAR_BEGIN */

    if (is_towbar()) {
        if (d_t >= artificial_delay(PB_CONN_LIFT_DURATION + STATE_TRANS_DELAY)) {
            tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
            bp_connected = B_TRUE;
            msg_play(MSG_CONNECTED);
            bp.last_voice_t = bp.cur_t;
            bp.step++;
            bp.step_start_t = bp.cur_t;
        }
        return;
    }
/* BP_TOWBAR_END */

    /*
     * While lifting, we simulate a ramp-up and ramp-down of the
     * tug's Tractive Effort to simulate that the engine is
     * being used to pressurize a hydraulic lift system.
     */
    if (d_t < artificial_delay(PB_CONN_LIFT_DURATION)) {
        tug_set_TE_override(bp_ls.tug, B_TRUE);
        tug_set_TE_snd(bp_ls.tug, PB_LIFT_TE, bp.d_t);
    }
    if (d_t >= artificial_delay(PB_CONN_LIFT_DURATION)) {
        tug_set_TE_override(bp_ls.tug, B_TRUE);
        tug_set_TE_snd(bp_ls.tug, 0, bp.d_t);
        tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
        tug_set_lift_in_transit(B_FALSE);
        tug_set_TE_override(bp_ls.tug, B_FALSE);
    }

    if (d_t >= artificial_delay(PB_CONN_LIFT_DURATION +
        STATE_TRANS_DELAY)) {
        bp_connected = B_TRUE;
        if (bp_ls.tug->info->lift_type != LIFT_WINCH) {
            msg_play(MSG_CONNECTED);
            bp.last_voice_t = bp.cur_t;
        }
        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_connected(void) {
    seg_t *seg = NULL;
    bool_t parking_brake_set = pbrake_is_set();

    if ( !push_manual.active ) {
        seg = list_head(&bp.segs);
        if (slave_mode && seg == NULL) {
            bp_hint_status_str = _("Waiting for planning the pushback");
            return;
        }
    }
    if (parking_brake_set)
        enable_replanning();
    else
        disable_replanning();

    if (!slave_mode && !push_manual.active) {
        bool_t feasible = route_geometry_feasible(&bp.veh, &bp.segs);
        if (seg == NULL || !feasible || bp_cam_is_running() || !plan_complete) {
            bp.step_start_t = bp.cur_t;
            late_plan_requested = B_TRUE;
            if (!feasible) {
                plan_complete = B_FALSE;
                bp_hint_status_str = bp_route_infeasible_message();
            } else {
                bp_hint_status_str = _("Waiting for planning the pushback");
            }
            return;
        }
    }

    if (parking_brake_set ||
        bp.cur_t - bp.last_voice_t <
            artificial_delay(msg_dur(MSG_CONNECTED))) {
        /*
         * Keep resetting the start time to enforce the state delay
         * after the message is done and the parking brake is released.
         */
        bp.step_start_t = bp.cur_t;
        bp_hint_status_str = _("Waiting for the parking brakes release");
    } else if (bp.cur_t - bp.step_start_t >=
        artificial_delay(STATE_TRANS_DELAY)) {
        if (!slave_mode) {
            bool_t backward = true; 
            if (!push_manual.active) {
                ASSERT(seg != NULL);
                backward = seg->backward;
            }
            if (dr_geti(&drs.num_engns) == 0 ||
                eng_is_running() || !eng_ok2start()) {
                msg_play(backward ? MSG_START_PB_NOSTART :
                         MSG_START_TOW_NOSTART);
            } else {
                msg_play(backward ? MSG_START_PB :
                         MSG_START_TOW);
            }
        } else {
            /*
             * Since we don't know the segs, we'll just
             * assume it's going to be backward (as that's
             * the most likely direction anyhow).
             */
            msg_play(MSG_START_PB);
        }

/* BP_TOWBAR_BEGIN */
        if (!slave_mode && push_manual.active)
            towbar_manual_begin();
/* BP_TOWBAR_END */
        bp.step++;
        bp.step_start_t = bp.cur_t;
        bp.last_voice_t = bp.cur_t;
    }
}


static void
pb_step_waiting_for_doors(void) {
    if (!acf_doors_closed(B_TRUE)) {
        int doors_check = DOOR_CHECK_ActiveWithMessage;
        conf_get_i_per_acf((char *)"doors_check", &doors_check);
        if (doors_check == DOOR_CHECK_ActiveWithMessage) {
            XPLMSpeakString(_(MSG_DOORS_GPU));
        }
    } 
    bp.step++;
    bp.step_start_t = bp.cur_t;
}

static bool_t
motion_terminal_crawl_entry(const seg_t *last, double factor)
{
    if (factor != 2 || bp_xp_ver < 11000 || last == NULL ||
        last->type != SEG_TYPE_STRAIGHT || last->backward != bp.last_seg_is_back)
        return B_FALSE;
/* BP_TOWBAR_BEGIN */
    if (is_towbar())
        return B_FALSE;
/* BP_TOWBAR_END */
    const double speed = last->backward ? -bp.cur_pos.spd : bp.cur_pos.spd;
    return speed >= SPEED_COMPLETE_THRESH &&
        speed <= factor * CRAWL_SPEED(bp_xp_ver, &bp.veh);
}

static void
pb_step_pushing(void) {
    bool_t route_active;
/* BP_BAR_FINISH_BEGIN */
    if (motion.finish.active && (bp.pause_requested || motion_pilot_interrupt() ||
        dr_geti(&drs.landing_lights_on) || dr_geti(&drs.taxi_light_on)))
        motion.finish.observed = false;
/* BP_BAR_FINISH_END */

    if (motion_factor() > 1) {
        /* Do not let route release win the race with G4. The force owner
         * still handles pilot priority and the actual no-contact ramp. */
        int contact;
        if (motion_pilot_interrupt()) {
            motion_disarm_watch();
            push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
            return;
        }
        if (trace_read_gear_contact(BP_TRACE_GEAR_GUARD, &contact) != 1 ||
            contact != 1) {
            push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
            return;
        }
        if (bp.pause_requested || dr_geti(&drs.landing_lights_on) ||
            dr_geti(&drs.taxi_light_on))
            motion_disarm_watch();
    }
    if (bp.pause_requested) {
        if (!slave_mode) {
            dr_seti(&drs.override_steer, 1);
            route_active = bp_run_push(B_TRUE);
            if (motion.fault)
                return;
            if (!route_active) {
                bp.pause_requested = B_FALSE;
                bp.pause_hold = B_FALSE;
                bp.step++;
                bp.step_start_t = bp.cur_t;
                op_complete = B_TRUE;
                manual_bp_stop();
                return;
            }
        }

        if (ABS(bp.cur_pos.spd) < SPEED_COMPLETE_THRESH) {
            if (!bp.pause_hold) {
                bp.pause_hold = B_TRUE;
                logMsg(BP_INFO_LOG "Automatic push stationary hold reached");
            }
        } else {
            bp.pause_hold = B_FALSE;
        }
        return;
    }
    bp.pause_hold = B_FALSE;

    if (dr_geti(&drs.landing_lights_on) != 0 ||
        dr_geti(&drs.taxi_light_on) != 0) {
        if (!slave_mode)
            push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
        if (!bp.light_warn) {
            if (dr_geti(&drs.landing_lights_on) != 0) {
                XPLMSpeakString(_("Hey! Quit blinding me with "
                                  "your landing lights! Turn them off!"));
            } else {
                XPLMSpeakString(_("Hey! Quit blinding me with "
                                  "your taxi light! Turn it off!"));
            }
        }
        bp.light_warn = B_TRUE;
        return;
    } else if (bp.light_warn) {
        bp.light_warn = B_FALSE;
    }

    if (!slave_mode) {
        dr_seti(&drs.override_steer, 1);
        /* Route consumption can free the tail. Only keep the decision. */
        const bool_t terminal_crawl = !push_manual.active && !push_manual.requested &&
            motion_terminal_crawl_entry(list_tail(&bp.segs), motion_factor());
        if (!bp_run_push(B_FALSE) && !motion.fault) {
            motion.terminal_crawl = terminal_crawl;
            bp.step++;
            bp.step_start_t = bp.cur_t;
            op_complete = B_TRUE;
            manual_bp_stop();
        }
    } else {
        /*
         * Since in slave mode we don't actually know our
         * tractive effort, just simulate it by following
         * the aircraft's speed of motion.
         */
        tug_set_TE_override(bp_ls.tug, B_FALSE);
    }
}

static void
stopping_alignment(const vehicle_pos_t *pose, double steer, double factor)
{
    double speed = bp.last_seg_is_back ? -MIN_SPEED_XP10 : MIN_SPEED_XP10;
    if (factor > 1) {
        speed *= factor;
        /* Do not accelerate back to 1.2 m/s just to center the steering. */
        if (factor == 2 && motion.terminal_crawl && isnan(bp.last_hdg) && steer == 0) {
            const double alignment_speed_mps = 0.25;
            speed = copysign(alignment_speed_mps, speed);
        }
        motion_progress(pose, speed);
        if (motion.fault) {
            push_at_speed(0, bp.veh.max_accel, B_FALSE, B_TRUE);
            return;
        }
    }
    turn_nosewheel(steer);
    if (!motion.fault)
        push_at_speed(speed, bp.veh.max_accel, B_FALSE, B_FALSE);
}

static void
pb_step_stopping(void) {
    bool_t done = B_TRUE;
    double factor = motion_factor();
/* BP_TOWBAR_BEGIN */
    if (is_towbar() && !slave_mode) {
        bp_bar_state_t *s = &bp_ls.tug->bar;
        if (!s->stopping) {
            s->stopping = true;
            s->stop_started = bp.cur_t;
            s->stop_distance = 0;
        }
        s->stop_distance += fabs(bp.cur_pos.spd) * bp.d_t;
        /* Do not force alignment travel indefinitely, or restart when the
         * pilot has stopped an angled combination. Detach in that pose. */
        if (motion_pilot_interrupt() || s->stop_distance >= 8 ||
            bp.cur_t - s->stop_started >= 15)
            bp.stop_from_pause_hold = B_TRUE;
    }
/* BP_TOWBAR_END */

    tug_set_TE_override(bp_ls.tug, B_FALSE);
    if (!slave_mode) {
        vehicle_pos_t corr_pos;
        double steer, rhdg;

/* BP_BAR_FINISH_BEGIN */
        if (motion.finish.finished && !motion.fault_handoff) {
            if (!towbar_finish_aligned()) {
                motion_fault("Towbar pushback stopped: invalid final alignment");
                return;
            }
            turn_nosewheel(0);
            if (fabs(bp.cur_pos.spd) < .01)
                bp.motion_brake_force = 0;
            push_at_speed(0, bp.veh.max_accel, B_FALSE, B_TRUE);
            bp.motion_brake_force = NAN;
        } else
/* BP_BAR_FINISH_END */
        if (motion.alignment_done) {
            /* Fast has relinquished the aircraft to the original aligned
             * STOPPING controller. Do not restart translation if it drifts. */
            turn_nosewheel(0);
            push_at_speed(0, bp.veh.max_accel, B_FALSE, B_TRUE);
        } else if (factor > 1 && motion_pilot_interrupt()) {
            motion_disarm_watch();
            push_at_speed(0, bp.veh.max_accel, B_FALSE, B_TRUE);
            if (!bp.stop_from_pause_hold) {
                dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1);
                corr_pos = corr_acf_pos();
                done = (isnan(bp.last_hdg) ||
                    fabs(rel_hdg(corr_pos.hdg, bp.last_hdg)) <= 1) &&
                    fabs(bp_ls.tug->cur_steer) <= TOW_COMPLETE_TUG_STEER_THRESH &&
                    fabs(steer) <= TOW_COMPLETE_ACF_STEER_THRESH;
            }
        } else if (bp.stop_from_pause_hold) {
            /*
             * The pause controller already established a stationary hold.
             * Keep zero speed while the normal stopping state supplies the
             * operation-complete/parking-brake prompt. Steering can be
             * neutralized without translating the aircraft.
             */
            turn_nosewheel(0);
            push_at_speed(0, bp.veh.max_decel, B_TRUE, B_TRUE);
        } else {
            VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i,
                              1), ==, 1);
            corr_pos = corr_acf_pos();
            if (!isnan(bp.last_hdg) &&
            fabs(rhdg = rel_hdg(corr_pos.hdg, bp.last_hdg)) > 1) {
                double nsteer = motion_end_course_steer(rhdg, bp.last_seg_is_back);
                stopping_alignment(&corr_pos, nsteer, factor);
                done = B_FALSE;
            } else if (ABS(bp_ls.tug->cur_steer) >
                       TOW_COMPLETE_TUG_STEER_THRESH ||
/* BP_TOWBAR_BEGIN */
                       (is_towbar() && fabs(BP_BAR_DEG(bp_ls.tug->bar.b)) > 2) ||
/* BP_TOWBAR_END */
                       ABS(steer) > TOW_COMPLETE_ACF_STEER_THRESH) {
                /* Keep pushing until steering is neutralized */
                stopping_alignment(&corr_pos, 0, factor);
                done = B_FALSE;
            } else {
                if (factor > 1)
                    motion_disarm_watch();
                turn_nosewheel(0);
                if (!motion.fault)
                    push_at_speed(0, bp.veh.max_accel, B_FALSE, B_TRUE);
            }
        }
    }
    if (motion.reanchor || (motion.fault && !motion.fault_handoff))
        return;
    if (ABS(bp.cur_pos.spd) >= SPEED_COMPLETE_THRESH || !done) {
        /*
         * Keep resetting the start time to enforce a delay
         * once stopped.
         */
        bp.step_start_t = bp.cur_t;
    } else {
        if (factor > 1) {
            motion.alignment_done = B_TRUE;
            motion.terminal_crawl = B_FALSE;
            motion.armed = B_FALSE;
            motion.previous_tug_speed = NAN;
            bp.motion_integral = 0;
            motion_disarm_watch();
            if (motion.fault_handoff && !op_complete)
                op_complete = B_TRUE;
        }
        if (!slave_mode && !cfg_ignore_park_break)
            brakes_set(B_TRUE);
        if (bp.cur_t - bp.step_start_t >=
            artificial_delay(STATE_TRANS_DELAY)) {
            msg_play(MSG_OP_COMPLETE);
            motion_reset();
            bp.stop_from_pause_hold = B_FALSE;
            bp_fast_brake_handoff_reset(&bp.fast_brake_handoff, B_TRUE);
            bp.step++;
            bp.step_start_t = bp.cur_t;
            bp.last_voice_t = bp.cur_t;
        }
    }
}

static void
pb_step_stopped(void) {
    bool_t parking_brake_set;

/* BP_TOWBAR_BEGIN */
    if (is_towbar())
        bp_ls.tug->bar.manual = false;
/* BP_TOWBAR_END */
    if (!slave_mode) {
        turn_nosewheel(0);
        push_at_speed(0, bp.veh.max_accel, B_FALSE, B_FALSE);
        if (!cfg_ignore_park_break && !fast_brake_handoff_active())
            brakes_set(B_TRUE);
    }
    if (fast_brake_handoff_active() && !fast_brake_handoff_ready())
        return;
    parking_brake_set = bp_fast_ground_handling() ?
        fast_pbrake_is_set() : pbrake_is_set();
    if (!parking_brake_set && !cfg_ignore_park_break) {
        /*
         * Ignoring Brake status if ignore_park_break is set
         * Keep resetting the start time to enforce a delay
         * when the parking brake is set.
         */
        bp.step_start_t = bp.cur_t;
        bp_hint_status_str = _("Waiting for the parking brakes set");
    } else if (bp.cur_t - bp.step_start_t >=
               artificial_delay(STATE_TRANS_DELAY) &&
               bp.cur_t - bp.last_voice_t >=
               artificial_delay(msg_dur(MSG_OP_COMPLETE) +
                   STATE_TRANS_DELAY)) {
        msg_play(MSG_DISCO);
        bp.step++;
        bp.step_start_t = bp.cur_t;
        bp.last_voice_t = bp.cur_t;
    }
}

static void
pb_step_lowering(void) {
    double d_t = bp.cur_t - bp.step_start_t;
    double lift_fract = 1 - handling_fraction(
        d_t - artificial_delay(STATE_TRANS_DELAY), PB_CONN_LIFT_DURATION);
    double lift;

    if (fast_brake_handoff_active() && !fast_brake_handoff_ready())
        return;

    if (!slave_mode) {
        turn_nosewheel(0);
        if (!cfg_ignore_park_break && !bp.fast_brakes_relinquished)
            brakes_set(B_TRUE);
    }

    if (bp.cur_t - bp.last_voice_t <
        artificial_delay(msg_dur(MSG_OP_COMPLETE))) {
        /*
         * Keep resetting step_start_t to properly calculate
         * lift_fract relative to our step_start_t.
         */
        bp.step_start_t = bp.cur_t;
        return;
    }

    tug_set_lift_in_transit(B_TRUE);

    /* Slight delay after the parking brake ann was made */
    if (d_t <= artificial_delay(STATE_TRANS_DELAY))
        return;
/* BP_TOWBAR_BEGIN */

    if (is_towbar()) {
        if (lift_fract <= 0)
            pb_enter_ungrabbing(B_TRUE);
        return;
    }
/* BP_TOWBAR_END */

    lift_fract = MAX(MIN(lift_fract, 1), 0);

    /* Iterate the lift */
    lift = (bp_ls.tug->info->lift_height * lift_fract) + bp.acf.nw_len +
           tug_plat_h(bp_ls.tug);
    if (!slave_mode) {
        dr_setvf(&drs.leg_len, &lift, bp.acf.nw_i, 1);
        nw_support_written(lift, lift_fract, B_TRUE);
    }

    tug_set_lift_pos(lift_fract);
    tug_set_cradle_air_on(bp_ls.tug, B_TRUE, bp.cur_t);
    tug_set_cradle_beeper_on(bp_ls.tug, B_TRUE);

    if (lift_fract == 0) {
        tug_set_cradle_air_on(bp_ls.tug, B_FALSE, bp.cur_t);
        pb_enter_ungrabbing(B_TRUE);
    }
}

static bool_t
pb_step_ungrabbing_grab(void) {
    double d_t = bp.cur_t - bp.step_start_t;
    double cradle_fract = handling_fraction(d_t, PB_CRADLE_DELAY);

    cradle_fract = MAX(MIN(cradle_fract, 1), 0);
    tug_set_lift_arm_pos(bp_ls.tug, cradle_fract, B_TRUE);

    if (cradle_fract >= 1.0) {
        tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
        nw_released();
    }

    return (d_t >= artificial_delay(PB_CRADLE_DELAY + STATE_TRANS_DELAY));
}

static bool_t
pb_step_ungrabbing_winch(void) {
    double d_t = bp.cur_t - bp.step_start_t;

    /*
     * enforce some delays between removing the winch strap and
     * driving away
     */
    if (d_t < artificial_delay(STATE_TRANS_DELAY))
        return (B_FALSE);

    tug_set_winch_on(bp_ls.tug, B_FALSE);

    if (d_t < artificial_delay(2 * STATE_TRANS_DELAY))
        return (B_FALSE);

    return (B_TRUE);
}

static void
pb_step_ungrabbing(void) {
    bool_t complete;

    if (fast_brake_handoff_active() && !fast_brake_handoff_ready())
        return;

/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        complete = bp.cur_t - bp.step_start_t >=
            artificial_delay(PB_CRADLE_DELAY + STATE_TRANS_DELAY);
        if (complete) {
            bp_ls.tug->bar.attached = false;
            bp_ls.tug->bar.manual = false;
            bp_ls.tug->bar.release_b = bp_ls.tug->bar.b;
            bp_ls.tug->bar.release_pitch = bp_ls.tug->bar.pitch;
            tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
        }
    } else
/* BP_TOWBAR_END */
    if (bp_ls.tug->info->lift_type == LIFT_GRAB)
        complete = pb_step_ungrabbing_grab();
    else
        complete = pb_step_ungrabbing_winch();

    if (complete) {
        if (!slave_mode) {
            if (!bp.fast_brakes_relinquished)
                brakes_set(B_FALSE);
        }

        tug_set_lift_in_transit(B_FALSE);
        tug_set_TE_override(bp_ls.tug, B_FALSE);

        /* reset the state for the disconnection phase */
        bp.reconnect = B_FALSE;
        bp.ok2disco = B_FALSE;

        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

/*
 * This determines whether we perform a right or left turn. The direction of
 * the turn depends on whether our original starting position is to the left
 * or to the right of the aircraft.
 */
static bool_t
tug_clear_is_right(void) {
    if (VECT2_EQ(bp.start_pos, bp.cur_pos.pos)) {
        return (B_TRUE);
    } else {
        return (rel_hdg(bp.cur_pos.hdg, dir2hdg(vect2_sub(bp.start_pos,
                                                          bp.cur_pos.pos))) >= 0);
    }
}

static void
pb_step_closing_cradle(void) {
    double d_t = bp.cur_t - bp.step_start_t;

    tug_set_lift_in_transit(B_TRUE);
    double cradle_fract = handling_fraction(d_t, PB_CRADLE_DELAY);
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        bp_bar_state_t *s = &bp_ls.tug->bar;
        double remain = 1 - bp_bar_clamp(cradle_fract, 0, 1);
        s->b = s->release_b * remain;
        s->pitch = BP_BAR_RAD(bp_ls.tug->info->bar.carry_pitch) +
            (s->release_pitch - BP_BAR_RAD(bp_ls.tug->info->bar.carry_pitch)) * remain;
    }
/* BP_TOWBAR_END */
    tug_set_tire_sense_pos(bp_ls.tug, 1 - cradle_fract);
    tug_set_lift_pos(cradle_fract);

    if (d_t >= artificial_delay(PB_CRADLE_DELAY)) {
        tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
        tug_set_lift_in_transit(B_FALSE);
    }

    if (d_t >= artificial_delay(PB_CRADLE_DELAY + STATE_TRANS_DELAY)) {
        /* determine which direction we'll drive away */
        bool_t right = tug_clear_is_right();
        msg_play(right ? MSG_DONE_RIGHT : MSG_DONE_LEFT);
        tug_set_cradle_lights_on(B_FALSE);

        tug_set_hazard_lights_on(B_FALSE);

        bp.step++;
        bp.step_start_t = bp.cur_t;
        bp.last_voice_t = bp.cur_t;
    }
}

/* Original legacy disconnect/reconnect magic-square windows. */
static void
disco_win_draw(XPLMWindowID inWindowID, void *inRefcon) {
    int w, h, mx, my;

    UNUSED(inRefcon);
    h = monitor_def.h;
    w = monitor_def.w;
    XPLMGetMouseLocationGlobal(&mx, &my);

    XPLMSetGraphicsState(0, 1, 0, 0, 1, 0, 0);
    if (inWindowID == bp_ls.disco_win) {
        bool_t is_lit = (mx >= monitor_def.x_origin + w / 2 - 1.5 * disco_buttons[0].w &&
                         mx <= monitor_def.x_origin + w / 2 - 0.5 * disco_buttons[0].w &&
                         my >= monitor_def.y_origin + h - 1.5 * disco_buttons[0].h &&
                         my <= monitor_def.y_origin + h - 0.5 * disco_buttons[0].h);
        draw_icon(&disco_buttons[0], monitor_def.x_origin + w / 2 - 1.5 * disco_buttons[0].w,
                  monitor_def.y_origin + h - 1.5 * disco_buttons[0].h, 1.0,
                  B_FALSE, is_lit);
    } else {
        bool_t is_lit = (mx >= monitor_def.x_origin + w / 2 + 0.5 * disco_buttons[1].w &&
                         mx <= monitor_def.x_origin + w / 2 + 1.5 * disco_buttons[1].w &&
                         my >= monitor_def.y_origin + h - 1.5 * disco_buttons[1].h &&
                         my <= monitor_def.y_origin + h - 0.5 * disco_buttons[1].h);
        ASSERT(inWindowID == bp_ls.recon_win);
        draw_icon(&disco_buttons[1], monitor_def.x_origin + w / 2 + 0.5 * disco_buttons[1].w,
                  monitor_def.y_origin + h - 1.5 * disco_buttons[1].h, 1.0,
                  B_FALSE, is_lit);
    }
}

static int
disco_handler(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon) {
    UNUSED(cmd);
    UNUSED(phase);
    UNUSED(refcon);

    if (bp.step != PB_STEP_WAITING4OK2DISCO)
        return (0);
    bp.ok2disco = B_TRUE;

    return (1);
}

static int
clear_ack_handler(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon)
{
    UNUSED(cmd);
    UNUSED(refcon);
    if (!bp_started || bp.step != PB_STEP_CLEAR_SIGNAL)
        return (0);
    if (phase == xplm_CommandBegin &&
        bp_clear_signal_acknowledge(&bp.clear_signal_gate, true)) {
        logMsg(BP_INFO_LOG "Pilot acknowledged the pin and clear signal");
    }
    return (1);
}

static int
recon_handler(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon) {
    UNUSED(cmd);
    UNUSED(phase);
    UNUSED(refcon);

    if (bp.step != PB_STEP_WAITING4OK2DISCO)
        return (0);

    nw_new_operation(B_TRUE);
    motion_reset();
    /*
     * Reconnection works as follows:
     * 1) We shift state back to the grabbing step, so the tug starts
     *    the reattachment and lift process.
     * 2) We notify the GUI portion that a reconnection has taken place.
     */
    op_complete = B_FALSE;
    bp.reconnect = B_TRUE;
/* BP_TOWBAR_BEGIN */
    if (!is_towbar()) {
/* BP_TOWBAR_END */
    bp.fast_brakes_relinquished = B_FALSE;
    bp_fast_brake_handoff_reset(&bp.fast_brake_handoff, B_TRUE);
/* BP_TOWBAR_BEGIN */
    }
    else {
        bp_ls.tug->bar.manual = false;
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
    }
/* BP_TOWBAR_END */
    bp.step = PB_STEP_GRABBING;
    bp.step_start_t = bp.cur_t;
    bp_reconnect_notify();
    return (1);
}

static int
disco_win_click(XPLMWindowID inWindowID, int x, int y, XPLMMouseStatus inMouse,
                void *inRefcon) {
    UNUSED(x);
    UNUSED(y);
    UNUSED(inRefcon);

    if (inMouse != xplm_MouseUp)
        return (1);
    if (inWindowID == bp_ls.disco_win) {
        XPLMCommandOnce(disco_cmd);
    } else if (inWindowID == bp_ls.recon_win)
        XPLMCommandOnce(recon_cmd);

    return (1);
}

static XPLMCursorStatus
nil_win_cursor(XPLMWindowID inWindowID, int x, int y, void *inRefcon) {
    UNUSED(inWindowID);
    UNUSED(x);
    UNUSED(y);
    UNUSED(inRefcon);
    return (xplm_CursorDefault);
}

static int
nil_win_wheel(XPLMWindowID inWindowID, int x, int y, int wheel, int clicks,
              void *inRefcon) {
    UNUSED(inWindowID);
    UNUSED(x);
    UNUSED(y);
    UNUSED(wheel);
    UNUSED(clicks);
    UNUSED(inRefcon);
    return (1);
}

static void
disco_intf_show(void) {
    XPLMCreateWindow_t disco_ops = {
            .structSize = sizeof(XPLMCreateWindow_t),
            .left = 0, .top = 0, .right = 0, .bottom = 0, .visible = 1,
            .drawWindowFunc = disco_win_draw,
            .handleMouseClickFunc = disco_win_click,
            .handleKeyFunc = nil_win_key,
            .handleCursorFunc = nil_win_cursor,
            .handleMouseWheelFunc = nil_win_wheel,
            .refcon = NULL
    };
    int w, h;

    initMonitorOrigin();
    h = monitor_def.h;
    w = monitor_def.w;

    disco_ops.left = monitor_def.x_origin + w / 2 - 1.5 * disco_buttons[0].w;
    disco_ops.right = monitor_def.x_origin + w / 2 - 0.5 * disco_buttons[0].w;
    disco_ops.top = monitor_def.y_origin + h - 0.5 * disco_buttons[0].h;
    disco_ops.bottom = monitor_def.y_origin + h - 1.5 * disco_buttons[0].h;
    bp_ls.disco_win = XPLMCreateWindowEx(&disco_ops);
    ASSERT(bp_ls.disco_win != NULL);
    XPLMBringWindowToFront(bp_ls.disco_win);

    disco_ops.left = monitor_def.x_origin + w / 2 + 0.5 * disco_buttons[1].w;
    disco_ops.right = monitor_def.x_origin + w / 2 + 1.5 * disco_buttons[1].w;
    disco_ops.top = monitor_def.y_origin + h - 0.5 * disco_buttons[1].h;
    disco_ops.bottom = monitor_def.y_origin + h - 1.5 * disco_buttons[1].h;
    bp_ls.recon_win = XPLMCreateWindowEx(&disco_ops);
    ASSERT(bp_ls.recon_win != NULL);
    XPLMBringWindowToFront(bp_ls.recon_win);
}

static void
disco_intf_hide(void) {
    if (bp_ls.disco_win != NULL) {
        XPLMDestroyWindow(bp_ls.disco_win);
        bp_ls.disco_win = NULL;
    }
    if (bp_ls.recon_win != NULL) {
        XPLMDestroyWindow(bp_ls.recon_win);
        bp_ls.recon_win = NULL;
    }
}

static int
magic_buttons_hit_check(int mx, int my) {
    bool_t is_hit;
    int max_x = 0;

    if (!bp_cam_is_running()) {
        for (int i = 0; magic_buttons[i].filename != NULL; i++) {
            max_x = MAX(max_x, magic_buttons[i].w);
        }    
        // pre-check only on x axis
        is_hit = (mx >= monitor_def.x_origin && mx <= monitor_def.x_origin + max_x);

        if (is_hit) {
            for (int i = 0; magic_buttons[i].filename != NULL; i++) {
                if (magic_buttons[i].wind_id != NULL) {
                    is_hit = (mx >= monitor_def.x_origin && mx <= monitor_def.x_origin + magic_buttons[i].w &&
                                    my >= monitor_def.y_origin + monitor_def.magic_squares_height - i * 1.5 * magic_buttons[i].h - magic_buttons[i].h &&
                                    my <= monitor_def.y_origin + monitor_def.magic_squares_height - i * 1.5 * magic_buttons[i].h);
                    if (is_hit) {
                        return i;
                    }
                }    
            }
        }
    }
    return -1;
}

static int
main_win_click(XPLMWindowID inWindowID, int mx, int my, XPLMMouseStatus inMouse,
                void *inRefcon) {
    int button_hit = magic_buttons_hit_check( mx,  my);

    UNUSED(inWindowID);
    UNUSED(inRefcon);

    if (inMouse != xplm_MouseUp)
        return (1);

    if (button_hit == 0 ) {
        XPLMCommandOnce(start_cam);
        return (1);
    }
    
    if (button_hit == 1) {
        XPLMCommandOnce(conn_first);
        return (1);
    }    
    
    if (button_hit == 2) {
        XPLMCommandOnce(start_pb);
        return (1);
    }    

    return (1);
}

static void
hide_bp_status(void) {
    	if (bp_hint_status != NULL) {
		XPDestroyWidget(bp_hint_status, 1);
		bp_hint_status = NULL;
	}
}


static void
show_bp_status(int mx, int my) {
    if ( bp_hint_previous_status_str != bp_hint_status_str) {
        hide_bp_status();
    }
    if ((bp_hint_status == NULL) && (bp_hint_status_str != NULL)) {
		int w = XPLMMeasureString(xplmFont_Proportional,
		    bp_hint_status_str, strlen(bp_hint_status_str));
		XPWidgetID caption;

		bp_hint_status = create_widget_rel(mx,
		     my, B_TRUE, w + 20,
		    HINTBAR_HEIGHT, 0, "", 1, NULL, xpWidgetClass_MainWindow);
		XPSetWidgetProperty(bp_hint_status, xpProperty_MainWindowType,
		    xpMainWindowStyle_Translucent);

		caption = create_widget_rel(5, 0, B_FALSE, w, HINTBAR_HEIGHT,
		    1, bp_hint_status_str, 0, bp_hint_status, xpWidgetClass_Caption);
		XPSetWidgetProperty(caption, xpProperty_CaptionLit, 1);

		XPShowWidget(bp_hint_status);
        bp_hint_previous_status_str = bp_hint_status_str;
	}
}


static void
main_win_draw(XPLMWindowID inWindowID, void *inRefcon) {
    int mx, my;
    int button_hit;

    UNUSED(inWindowID);
    UNUSED(inRefcon);


    XPLMGetMouseLocationGlobal(&mx, &my);
    button_hit = magic_buttons_hit_check( mx,  my);

    XPLMSetGraphicsState(0, 1, 0, 0, 1, 0, 0);
    if (!bp_cam_is_running()) {
        if (magic_buttons[0].wind_id != NULL)  {
        draw_icon(&magic_buttons[0], monitor_def.x_origin,
                    monitor_def.y_origin + monitor_def.magic_squares_height - magic_buttons[0].h, 1.0,
                    B_FALSE, button_hit == 0);
        }
        if (magic_buttons[1].wind_id  != NULL)  {
        draw_icon(&magic_buttons[1], monitor_def.x_origin,
                    monitor_def.y_origin + monitor_def.magic_squares_height - 1.5 * magic_buttons[0].h - magic_buttons[0].h, 1.0,
                    B_FALSE, button_hit == 1);
        }            
        if (magic_buttons[2].wind_id  != NULL)  {
             draw_icon(&magic_buttons[2], monitor_def.x_origin,
                        monitor_def.y_origin + monitor_def.magic_squares_height - 3 * magic_buttons[0].h - magic_buttons[0].h, 1.0,
                        B_FALSE, button_hit == 2);
        }

        int pos_x = monitor_def.x_origin;
        int pos_y = monitor_def.y_origin + monitor_def.magic_squares_height - 4.5 * magic_buttons[3].h - magic_buttons[3].h;
        if (magic_buttons[3].wind_id  != NULL)  {
            draw_icon(&magic_buttons[3], pos_x,pos_y, 1.0,
                        B_FALSE, button_hit == 3);
            if (button_hit == 3) {
                show_bp_status(pos_x,pos_y);
            } else {
                hide_bp_status();
            }
        }
    }
}

/*
 * The legacy magic-squares UI historically owned this automation check.
 * Keep it active even when that UI is disabled so the compatibility switch
 * changes presentation only, never tug behavior.
 */
static void
main_intf_update_automation(void)
{
    bool_t always_connect_tug_first = B_FALSE;
    (void) conf_get_b(bp_conf,"always_connect_tug_first", &always_connect_tug_first);

    if ((start_pb_enable) && (tug_auto_start && tug_starts_next_plane) && acf_doors_closed(B_TRUE)) {
        int beacon_light = dr_geti(&drs.beacon_light);
        if ( (previous_beacon == 0) && (beacon_light) ) {
            previous_beacon = beacon_light;
            tug_pending_mode = B_TRUE;
            XPLMCommandOnce(conn_first);
        }
        previous_beacon = beacon_light; 
    }
}

static void
main_intf_show(void) {
    bool_t always_connect_tug_first = B_FALSE;
    (void) conf_get_b(bp_conf,"always_connect_tug_first", &always_connect_tug_first);

    if ((bp_ls.planner_win == NULL) && (bp_ls.start_pb_win == NULL) && (bp_ls.conn_tug_first == NULL) && (bp_ls.pb_status_win == NULL) ) {
        initMonitorOrigin();
    }
    if ((bp_ls.planner_win == NULL) || (bp_ls.start_pb_win == NULL) || (bp_ls.conn_tug_first == NULL) || (bp_ls.pb_status_win == NULL) ) {
        XPLMCreateWindow_t magic_ops = {
                .structSize = sizeof(XPLMCreateWindow_t),
                .left = 0, .top = 0, .right = 0, .bottom = 0, .visible = 1,
                .drawWindowFunc = main_win_draw,
                .handleMouseClickFunc = main_win_click,
                .handleKeyFunc = nil_win_key,
                .handleCursorFunc = nil_win_cursor,
                .handleMouseWheelFunc = nil_win_wheel,
                .refcon = NULL
        };

        if (bp_ls.planner_win == NULL)  {
            load_icon(&magic_buttons[0]);
            magic_ops.left = monitor_def.x_origin ;
            magic_ops.right = magic_ops.left + magic_buttons[0].w;
            magic_ops.top = monitor_def.y_origin + monitor_def.magic_squares_height ;
            magic_ops.bottom = magic_ops.top - magic_buttons[0].h;
            bp_ls.planner_win = XPLMCreateWindowEx(&magic_ops);
            ASSERT(bp_ls.planner_win != NULL);
            XPLMBringWindowToFront(bp_ls.planner_win);
        }

        if (bp_ls.conn_tug_first == NULL) {
            load_icon(&magic_buttons[1]);
            magic_ops.left = monitor_def.x_origin ;
            magic_ops.right = magic_ops.left + magic_buttons[1].w;
            magic_ops.top = monitor_def.y_origin + monitor_def.magic_squares_height - 1.5 * magic_buttons[1].h;
            magic_ops.bottom =  magic_ops.top - magic_buttons[1].h;
            bp_ls.conn_tug_first = XPLMCreateWindowEx(&magic_ops);
            ASSERT(bp_ls.conn_tug_first != NULL);
            XPLMBringWindowToFront(bp_ls.conn_tug_first);
        }


        if  (bp_ls.start_pb_win == NULL) {
            load_icon(&magic_buttons[2]);
            magic_ops.left = monitor_def.x_origin ;
            magic_ops.right = magic_ops.left + magic_buttons[2].w;
            magic_ops.top = monitor_def.y_origin + monitor_def.magic_squares_height - 3 * magic_buttons[2].h;
            magic_ops.bottom =  magic_ops.top - magic_buttons[2].h;
            bp_ls.start_pb_win = XPLMCreateWindowEx(&magic_ops);
            ASSERT(bp_ls.start_pb_win != NULL);
            XPLMBringWindowToFront(bp_ls.start_pb_win);
        }

        if (bp_ls.pb_status_win == NULL) {
            load_icon(&magic_buttons[3]);
            magic_ops.left = monitor_def.x_origin ;
            magic_ops.right = magic_ops.left + magic_buttons[3].w;
            magic_ops.top = monitor_def.y_origin + monitor_def.magic_squares_height - 4.5 * magic_buttons[3].h;
            magic_ops.bottom =  magic_ops.top - magic_buttons[3].h;
            bp_ls.pb_status_win = XPLMCreateWindowEx(&magic_ops);
            ASSERT(bp_ls.pb_status_win != NULL);
            XPLMBringWindowToFront(bp_ls.pb_status_win);
        }
    }
    if (tug_starts_next_plane && tug_auto_start) {
    magic_buttons[0].wind_id =  NULL;
    magic_buttons[1].wind_id =  NULL;
    magic_buttons[2].wind_id = tug_pending_mode || ( ( bp.step == PB_STEP_LIFTING) && late_plan_requested) ? bp_ls.start_pb_win : NULL;
    } else {
    magic_buttons[0].wind_id = (!bp_started && !always_connect_tug_first) ? bp_ls.planner_win : NULL;
    magic_buttons[1].wind_id = (!bp_started && !always_connect_tug_first) ? bp_ls.conn_tug_first : NULL;
    magic_buttons[2].wind_id = !bp_started  || ( (( bp.step == PB_STEP_LIFTING) ||  (bp.step == PB_STEP_CONNECTED) ) && late_plan_requested) ? bp_ls.start_pb_win : NULL;
    }
    magic_buttons[3].wind_id = bp_started ? bp_ls.pb_status_win : NULL;
}

void
main_intf_hide(void) {
    if (bp_ls.planner_win != NULL) {
        XPLMDestroyWindow(bp_ls.planner_win);
        unload_icon(&magic_buttons[0]);
        magic_buttons[0].wind_id = NULL;
        bp_ls.planner_win = NULL;
    }
    if (bp_ls.start_pb_win != NULL) {
        XPLMDestroyWindow(bp_ls.start_pb_win);
        unload_icon(&magic_buttons[2]);
        magic_buttons[2].wind_id = NULL;
        bp_ls.start_pb_win = NULL;
    }
    if (bp_ls.pb_status_win != NULL) {
        XPLMDestroyWindow(bp_ls.pb_status_win);
        unload_icon(&magic_buttons[3]);
        magic_buttons[3].wind_id = NULL;
        bp_ls.pb_status_win = NULL;
    }
    if (bp_ls.conn_tug_first != NULL) {
        XPLMDestroyWindow(bp_ls.conn_tug_first);
        unload_icon(&magic_buttons[1]);
        magic_buttons[1].wind_id = NULL;
        bp_ls.conn_tug_first = NULL;
    }
    hide_bp_status();
}

void
main_intf_reposition(void)
{
    int top;

    initMonitorOrigin();

    if (bp_ls.planner_win != NULL) {
        top = monitor_def.y_origin + monitor_def.magic_squares_height;
        XPLMSetWindowGeometry(bp_ls.planner_win, monitor_def.x_origin, top,
            monitor_def.x_origin + magic_buttons[0].w,
            top - magic_buttons[0].h);
    }
    if (bp_ls.conn_tug_first != NULL) {
        top = monitor_def.y_origin + monitor_def.magic_squares_height -
            1.5 * magic_buttons[1].h;
        XPLMSetWindowGeometry(bp_ls.conn_tug_first, monitor_def.x_origin, top,
            monitor_def.x_origin + magic_buttons[1].w,
            top - magic_buttons[1].h);
    }
    if (bp_ls.start_pb_win != NULL) {
        top = monitor_def.y_origin + monitor_def.magic_squares_height -
            3 * magic_buttons[2].h;
        XPLMSetWindowGeometry(bp_ls.start_pb_win, monitor_def.x_origin, top,
            monitor_def.x_origin + magic_buttons[2].w,
            top - magic_buttons[2].h);
    }
    if (bp_ls.pb_status_win != NULL) {
        top = monitor_def.y_origin + monitor_def.magic_squares_height -
            4.5 * magic_buttons[3].h;
        XPLMSetWindowGeometry(bp_ls.pb_status_win, monitor_def.x_origin, top,
            monitor_def.x_origin + magic_buttons[3].w,
            top - magic_buttons[3].h);
    }

    hide_bp_status();
}

void
main_intf(bool_t force_hide) {
    bool_t ground_ops_eligible = bp_started || acf_is_airliner();

    /*
     * Preserve the owner's legacy visibility gate for the replacement Ground
     * Operations panel. The hard aircraft gate cannot be bypassed by startup
     * or manual show commands; an active operation remains eligible so its
     * status is not lost. The separate speed gate can still be overridden by
     * an eligible pilot using the show command while taxiing.
     */
    ground_ops_ui_set_aircraft_eligible(ground_ops_eligible);
    ground_ops_ui_set_legacy_visibility(ground_ops_eligible &&
        (bp_started || acf_on_gnd_stopped(NULL)));
    main_intf_update_automation();

    if (!bp_interface_mode_uses_legacy_magic_squares(
        bp_get_interface_mode())) {
        main_intf_hide();
        return;
    }

    if (get_pref_widget_status() // show also the magic button while in the pref window
     || ((bp_started || (acf_is_airliner() && acf_on_gnd_stopped(NULL))) && !force_hide)) {
        main_intf_show();
    } else {
        main_intf_hide();
    }
}

static void
pb_step_waiting4ok2disco(void) {
    if (bp_post_push_should_auto_disconnect(cfg_disco_when_done != B_FALSE,
        slave_mode != B_FALSE, bp.ok2disco != B_FALSE)) {
        bp.ok2disco = B_TRUE;
        logMsg(BP_INFO_LOG "Automatic post-push tug disconnect approved");
    }

    if (!bp.ok2disco) {
        if (bp_interface_mode_uses_legacy_magic_squares(
            bp_get_interface_mode()) && bp_ls.disco_win == NULL &&
            !slave_mode) {
            disco_intf_show();
        }
        /* Start the post-approval delay only after the pilot chooses. */
        bp.step_start_t = bp.cur_t;
        return;
    }

    /* Be defensive if upgrading while an old interface is still visible. */
    disco_intf_hide();

    if (bp.cur_t - bp.step_start_t >=
        artificial_delay(STATE_TRANS_DELAY)) {
        vect2_t dir, p;

        dir = hdg2dir(bp.cur_pos.hdg);
        p = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                                                  -bp.acf.nw_z + bp_ls.tug->info->apch_dist));
/* BP_TOWBAR_BEGIN */
        if (is_towbar()) {
            /* Pull straight away before centering/raising the free bar. */
            double hdg = bp_ls.tug->pos.hdg;
            p = vect2_add(bp_ls.tug->pos.pos, vect2_scmul(hdg2dir(hdg), 4));
            if (!tug_drive2point(bp_ls.tug, p, hdg)) {
                XPLMSpeakString(_("Towbar tug cannot plan a clear path"));
                bp_complete();
                return;
            }
        } else
/* BP_TOWBAR_END */
        (void) tug_drive2point(bp_ls.tug, p, bp.cur_pos.hdg);

        bp.step++;
        bp.step_start_t = bp.cur_t;
    }
}

static void
pb_step_starting2clear(void) {
    bool_t right;
    vect2_t turn_p, abeam_p, dir, norm_dir;
    double turn_hdg, back_hdg, square_side;

    /* Let the message play out before starting to move */
    if (bp.cur_t - bp.step_start_t <
        artificial_delay(MAX(msg_dur(MSG_DONE_RIGHT),
            msg_dur(MSG_DONE_LEFT)) + STATE_TRANS_DELAY))
        return;

    right = tug_clear_is_right();
    square_side = MAX(4 * bp_ls.tug->veh.wheelbase, 1.5 * bp.veh.wheelbase);

    dir = hdg2dir(bp.cur_pos.hdg);
    norm_dir = vect2_norm(dir, right);

    /*
     * turn_p is offset 3x tug wheelbase forward and
     * half square_side to the direction of the turn.
     */
    turn_p = vect2_add(bp_ls.tug->pos.pos, vect2_scmul(dir,
                                                       3 * bp_ls.tug->veh.wheelbase));
    turn_p = vect2_add(turn_p, vect2_scmul(norm_dir,
                                           square_side / 2));
    turn_hdg = normalize_hdg(bp.cur_pos.hdg + (right ? 90 : -90));

    /*
     * abeam point is displaced from turn_p back 2x tug wheelbase,
     * 4x tug wheelbase in the direction of the turn and going the
     * opposite way to the aircraft at a 45 degree angle.
     */
    abeam_p = vect2_add(turn_p, vect2_scmul(vect2_neg(dir),
                                            2 * bp_ls.tug->veh.wheelbase));
    abeam_p = vect2_add(abeam_p, vect2_scmul(norm_dir,
                                             4 * bp_ls.tug->veh.wheelbase));
    back_hdg = normalize_hdg(turn_hdg + (right ? 45 : -45));

/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        if (!tug_drive2point(bp_ls.tug, turn_p, turn_hdg) ||
            !tug_drive2point(bp_ls.tug, abeam_p, back_hdg)) {
            XPLMSpeakString(_("Towbar tug cannot plan a clear path"));
            bp_complete();
            return;
        }
    } else {
/* BP_TOWBAR_END */
    VERIFY(tug_drive2point(bp_ls.tug, turn_p, turn_hdg));
    VERIFY(tug_drive2point(bp_ls.tug, abeam_p, back_hdg));
/* BP_TOWBAR_BEGIN */
    }
/* BP_TOWBAR_END */

    bp.step++;
    bp.step_start_t = bp.cur_t;
}

static void
drive_away_fallback(void) {
    /*
     * If all else fails, reset the tug's position to get rid of an
     * intermediate turn segment and just send the tug straight for
     * a fixed distance.
     */
    vect2_t end_p = vect2_add(bp_ls.tug->pos.pos,
                              vect2_scmul(hdg2dir(bp_ls.tug->pos.hdg), TUG_DRIVE_AWAY_DIST));

    tug_set_pos(bp_ls.tug, bp_ls.tug->pos.pos, bp_ls.tug->pos.hdg, 0);
    VERIFY(tug_drive2point(bp_ls.tug, end_p, bp_ls.tug->pos.hdg));
}

static void
pb_step_clear_signal(void) {
    double acf2start_lat_displ, acf2start_long_displ;
    vect2_t acf2start, acfdir;
    bool_t first_display = !bp.clear_signal_gate.displayed;

    tug_set_clear_signal(B_TRUE, tug_clear_is_right());
    bp.clear_signal_gate.displayed = true;

    if (bp_interface_mode_uses_legacy_magic_squares(
        bp_get_interface_mode())) {
        /* The original interface displayed the pin/clear signal for the
         * minimum delay and then departed without a separate acknowledgement. */
        (void)bp_clear_signal_acknowledge(&bp.clear_signal_gate, true);
    } else if (bp_post_push_auto_acknowledge_clear(&bp.clear_signal_gate,
        cfg_disco_when_done != B_FALSE, slave_mode != B_FALSE)) {
        logMsg(BP_INFO_LOG "Automatic post-push pin and clear signal acknowledged");
    }

    /* Fast shortens display time, not the upstream acknowledgement policy. */
    if ((bp_fast_ground_handling() && first_display) ||
        !bp_clear_signal_can_depart_after(&bp.clear_signal_gate,
        bp.cur_t - bp.step_start_t,
        bp_fast_ground_handling() ? 0 : BP_CLEAR_SIGNAL_MIN_SECONDS))
        return;

    /*
     * In order to determine if we should be even attempting to reach
     * our starting point, we make sure that start_pos isn't within a
     * box as follows:
     *                 -4 x wheelbase
     *                   |<----->|
     *                   |       |
     *           ------- +-------+------------------>>> (to infinity)
     *  1.5x     ^       |
     * wheelbase |       |       |
     *           v______ |   |___|__
     *                   |   |   |
     *                   |       |
     *                   |
     *                   +-------------------------->>>
     */
    acf2start = vect2_sub(bp.start_pos, bp.cur_pos.pos);
    acfdir = hdg2dir(bp.cur_pos.hdg);
    acf2start_lat_displ = fabs(vect2_dotprod(vect2_norm(acfdir, B_TRUE),
                                             acf2start));
    acf2start_long_displ = vect2_dotprod(acfdir, acf2start);

    if (acf2start_lat_displ < 1.5 * bp.veh.wheelbase &&
        acf2start_long_displ > -4 * bp.veh.wheelbase) {
        drive_away_fallback();
    } else {
        double rhdg = fabs(rel_hdg(bp_ls.tug->pos.hdg,
                                   dir2hdg(vect2_sub(bp.start_pos, bp_ls.tug->pos.pos))));
        /*
         * start_pos seems far enough away from the aircraft that
         * it won't be a problem if we drive to it. Just make sure
         * we're not trying to back into it.
         */
        if (rhdg >= 90 || !tug_drive2point(bp_ls.tug, bp.start_pos,
                                           bp.start_hdg)) {
            /*
             * It's possible the start_pos is beyond a 90 degree
             * turn, so we'd attempt to back into it. Try to stick
             * in an intermediate 90-degree turn in its direction.
             */
            bool_t right = (rel_hdg(bp_ls.tug->pos.hdg, dir2hdg(
                    vect2_sub(bp.start_pos, bp_ls.tug->pos.pos))) >= 0);
            vect2_t dir = hdg2dir(bp_ls.tug->pos.hdg);
            vect2_t turn_p = vect2_add(bp_ls.tug->pos.pos,
                                       vect2_scmul(dir, 2 * bp_ls.tug->veh.wheelbase));
            turn_p = vect2_add(turn_p, vect2_scmul(vect2_norm(dir,
                                                              right), 2 * bp_ls.tug->veh.wheelbase));
            if (!tug_drive2point(bp_ls.tug, turn_p, normalize_hdg(
                    bp_ls.tug->pos.hdg + (right ? 90 : -90))) ||
                !tug_drive2point(bp_ls.tug, bp.start_pos,
                                 bp.start_hdg)) {
                drive_away_fallback();
            }
        }
    }
    tug_set_clear_signal(B_FALSE, B_FALSE);
    bp.step++;
    bp.step_start_t = bp.cur_t;
    wing_walker_depart(&bp_ls.wing_walker, bp_ls.tug, tug_clear_is_right());
}

/*
 * Updates the tug's position with respect to where we are and its orientation
 * based on the tug's current steering input. When `pos_only' is true, only
 * the tug's position is update to match our nose gear position, but we leave
 * its heading untouched. This is because this can be called from the draw
 * function as well, which might update more frequently than the flight loop,
 * so we want to keep the tug firmly attached to our nosewheel, but not
 * actually change any params that might affect our steering.
 */
static void
tug_pos_update(vect2_t my_pos, double my_hdg, bool_t pos_only) {
/* BP_TOWBAR_BEGIN */
    if (is_towbar()) {
        towbar_update(my_pos, my_hdg, pos_only);
        return;
    }
/* BP_TOWBAR_END */
    double tug_hdg, tug_spd, steer, radius;
    vect2_t dir, tug_pos;

    dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1);

    tug_spd = tug_speed();

    radius = tan(DEG2RAD(90 - bp_ls.tug->cur_steer)) *
             bp_ls.tug->veh.wheelbase;
    if (pos_only) {
        tug_hdg = bp_ls.tug->pos.hdg;
    } else if (slave_mode) {
        /*
         * In slave mode, the tug tracks our nosewheel and doesn't
         * actually do any steering of its own.
         */
        tug_hdg = normalize_hdg(my_hdg + steer);
    } else if (fabs(radius) < 1e3) {
        double d_hdg = RAD2DEG(tug_spd / radius) * bp.d_t;
        double r_hdg;

        tug_hdg = normalize_hdg(bp_ls.tug->pos.hdg + d_hdg);
        r_hdg = rel_hdg(my_hdg, tug_hdg);
        /* check if we hit the hard steering stop */
        if (r_hdg > bp.veh.max_steer)
            tug_hdg = normalize_hdg(my_hdg + bp.veh.max_steer);
        else if (r_hdg < -bp.veh.max_steer)
            tug_hdg = normalize_hdg(my_hdg - bp.veh.max_steer);
    } else {
        tug_hdg = bp_ls.tug->pos.hdg;
    }

    dir = hdg2dir(my_hdg);
    if (bp.step == PB_STEP_GRABBING &&
        bp_ls.tug->info->lift_type == LIFT_WINCH) {
        /*
         * When winching the aircraft forward, we keep the tug in a
         * fixed position relative to where the aircraft was when the
         * winching operation started.
         */
        tug_set_pos(bp_ls.tug, vect2_add(bp.winching.start_acf_pos,
                                         vect2_scmul(dir, (-bp.acf.nw_z) +
                                                          (-bp_ls.tug->info->plat_z))), my_hdg, 0);
    } else {
        vect2_t off_v = vect2_scmul(hdg2dir(tug_hdg),
                                    (-bp_ls.tug->info->lift_wall_z) +
                                    tug_lift_wall_off(bp_ls.tug));
        tug_pos = vect2_add(vect2_add(my_pos, vect2_scmul(dir,
                                                          -bp.acf.nw_z)), off_v);
        tug_set_pos(bp_ls.tug, tug_pos, tug_hdg, tug_spd);
        if (!pos_only && motion_factor() > 1)
            motion.previous_tug_speed = tug_spd;
    }
}

static bool_t
motion_observation_valid(void)
{
    const tug_t *tug = bp_ls.tug;
    double steer;
    double mass = dr_getf(&drs.acf_mass);
    return isfinite(bp.cur_t) && isfinite(bp.cur_pos.pos.x) &&
        isfinite(bp.cur_pos.pos.y) && isfinite(bp.cur_pos.hdg) &&
        isfinite(bp.cur_pos.spd) && isfinite(tug->pos.hdg) &&
        isfinite(tug->cur_steer) && fabs(tug->cur_steer) < 90 &&
        isfinite(tug->veh.wheelbase) && tug->veh.wheelbase > 0 &&
        isfinite(bp.veh.wheelbase) && bp.veh.wheelbase > 0 &&
        isfinite(bp.acf.nw_z) && isfinite(bp.acf.nw_len) &&
        isfinite(bp.acf.main_z) && isfinite(tug_rear2acf_nw()) &&
        isfinite(dr_getf(&drs.pitch)) && isfinite(dr_getf(&drs.roll)) &&
        isfinite(dr_getf(&drs.axial_force)) && isfinite(dr_getf(&drs.rot_force_N)) &&
        isfinite(dr_getf(&drs.rot_force_M)) && isfinite(dr_getf(&drs.lbrake)) &&
        isfinite(dr_getf(&drs.rbrake)) && isfinite(mass) && mass > 0 &&
        isfinite(dr_getf(&drs.tire_steer_cmd)) &&
        dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1) == 1 &&
        isfinite(steer);
}

static void
motion_discontinuity(void)
{
/* BP_BAR_FINISH_BEGIN */
    motion.finish.observed = false;
/* BP_BAR_FINISH_END */
/* BP_TOWBAR_BEGIN */
    if (is_towbar())
        bp_ls.tug->bar.hold = (bp_bar_hold_t){0};
/* BP_TOWBAR_END */
    motion.reanchor = B_TRUE;
    motion.previous_tug_speed = NAN;
    bp.motion_integral = bp.last_force = bp.last_mis_hdg = 0;
    bp.tug_weight_force = 0;
    motion_disarm_watch();
}

static bool_t
motion_prepare_frame(void)
{
    if (dr_geti(&drs.sim_paused)) {
        if (!isfinite(bp.cur_t) || bp.cur_t < bp.last_t)
            motion_fault("Fast pushback stopped: simulator clock reset");
        motion_discontinuity();
        return B_FALSE;
    }
    if (!motion_observation_valid())
        goto invalid;
    vehicle_pos_t corrected = corr_acf_pos();
    if (!isfinite(corrected.pos.x) || !isfinite(corrected.pos.y) ||
        !isfinite(corrected.hdg))
        goto invalid;
    if (motion.reanchor) {
        bp.last_t = bp.cur_t;
        bp.last_pos = bp.cur_pos;
        motion.reanchor = B_FALSE;
        return B_FALSE;
    }
    double dt = bp.cur_t - bp.last_t;
    if (!isfinite(dt) || dt <= 0 || dt > 0.1 ||
        !isfinite(bp.last_pos.hdg) || !isfinite(bp.last_pos.spd) ||
        !isfinite(bp.last_pos.pos.x) || !isfinite(bp.last_pos.pos.y))
        goto invalid;
    return B_TRUE;

invalid:
    motion_discontinuity();
    motion_fault("Fast pushback stopped: invalid motion sample or time gap");
    return B_FALSE;
}

static void
motion_fault_hold(void)
{
    bp_hint_status_str = _(motion.fault);
    if (motion.stop_requested && fabs(bp.cur_pos.spd) < SPEED_COMPLETE_THRESH) {
        /* Explicit Stop is the only release. The stationary STOPPING
         * latch owns any deferred completion, not this moving controller. */
        bp_delete_all_segs();
        bp.stop_from_pause_hold = B_TRUE;
        bp.pause_requested = bp.pause_hold = B_FALSE;
        late_plan_requested = tug_pending_mode = B_FALSE;
        motion.fault_handoff = B_TRUE;
        bp.step = PB_STEP_STOPPING;
        bp.step_start_t = bp.cur_t;
    }
    push_at_speed(0, bp.veh.max_accel, B_TRUE, B_TRUE);
}

static float
bp_run(float elapsed, float elapsed2, int counter, void *refcon) {
    UNUSED(elapsed);
    UNUSED(elapsed2);
    UNUSED(counter);
    UNUSED(refcon);

    bp_gather();
    if (bp.cur_t < bp.last_t)
        nw_fault(BP_NW_TIME_RESET);
    if (slave_mode)
        nw_fault(BP_NW_UNSUPPORTED_SLAVE);
    else if (bp_ls.tug != NULL && (bp_ls.tug->info->anim_debug ||
        bp_ls.tug->info->quick_debug))
        nw_fault(BP_NW_DEBUG_MODE);
    /*
     * This used to draw the tug from a drawing phase, but since
     * we've switched to the XPLMInstance API, this instead updates
     * the tug's position.
     */
    if (slave_mode && (motion.armed || motion.fault || motion.alignment_done)) {
        motion_reset();
    } else if (motion.armed && !motion.fault && bp_coupling_active()) {
        /* Keep the physical zero-target controller until stationary, not
         * a discontinuous return to the legacy controller at Fast speed. */
        motion_fault("Fast pushback stopped: shared cockpit connected");
    }
    double factor = motion_factor();
/* BP_TOWBAR_BEGIN */
    if (factor == 1 && is_towbar() && bp_ls.tug->bar.attached &&
        bp.step >= PB_STEP_STARTING && bp.step <= PB_STEP_STOPPED &&
        !motion_prepare_frame()) {
        nw_publish();
        return (-1);
    }
/* BP_TOWBAR_END */
    if (factor > 1) {
        if (!motion_prepare_frame()) {
            nw_publish();
            return (-1);
        }
    } else {
        draw_tugs();
    }

    if (bp.cur_t - bp.last_t < MIN_STEP_TIME) {
        nw_publish();
        return (-1);
    }

    bp.d_pos.pos = vect2_sub(bp.cur_pos.pos, bp.last_pos.pos);
    bp.d_pos.hdg = rel_hdg(bp.last_pos.hdg, bp.cur_pos.hdg);
    bp.d_pos.spd = bp.cur_pos.spd - bp.last_pos.spd;
    bp.d_t = bp.cur_t - bp.last_t;
    telemetry_begin_frame();
/* BP_TRACE_BEGIN */
    trace_begin_frame();
/* BP_TRACE_END */
    if (factor > 1) {
        if (!isfinite(bp.d_pos.pos.x) || !isfinite(bp.d_pos.pos.y) ||
            !isfinite(bp.d_pos.spd) || !isfinite(bp.d_pos.hdg) ||
            !isfinite(tug_speed())) {
            motion_discontinuity();
            motion_fault("Fast pushback stopped: invalid measured motion");
            nw_publish();
/* BP_TRACE_BEGIN */
            trace_record_frame();
/* BP_TRACE_END */
            return (-1);
        }
        bp.motion_brake_force = NAN;
        if (!isfinite(motion.previous_tug_speed))
            motion.previous_tug_speed = tug_speed();
        draw_tugs();
    }

    ASSERT(bp_ls.tug != NULL || bp.step <= PB_STEP_TUG_LOAD);
    if (bp_ls.tug != NULL) {
        /* drive slowly while approaching & moving away from acf */
/* BP_TOWBAR_BEGIN */
        if (is_towbar() && bp.step >= PB_STEP_GRABBING &&
            bp.step <= PB_STEP_UNGRABBING) {
            tug_pos_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_FALSE);
        } else
/* BP_TOWBAR_END */
        if (factor > 1)
            tug_run_attached(bp_ls.tug, bp.d_t, factor, motion.previous_tug_speed);
        else
            tug_run(bp_ls.tug, bp.d_t,
                bp.step == PB_STEP_DRIVING_UP_CONNECT ||
                bp.step == PB_STEP_MOVING_AWAY);
/* BP_TRACE_BEGIN */
        if (bp_trace_enabled()) {
            bp_trace_observation()->tug_hdg_after_run = bp_ls.tug->pos.hdg;
            bp_trace_observation()->tug_speed_after_run = bp_ls.tug->pos.spd;
        }
/* BP_TRACE_END */
        tug_anim(bp_ls.tug, bp.d_t, bp.cur_t);

        if (list_head(&bp_ls.tug->segs) == NULL &&
            bp.step >= PB_STEP_GRABBING &&
            bp.step <= PB_STEP_UNGRABBING)
/* BP_TOWBAR_BEGIN */
            if (!is_towbar())
/* BP_TOWBAR_END */
            tug_pos_update(bp.cur_pos.pos, bp.cur_pos.hdg, B_FALSE);
/* BP_TRACE_BEGIN */
        if (bp_trace_enabled()) {
            bp_trace_observation()->tug_hdg_after_anchor = bp_ls.tug->pos.hdg;
            bp_trace_observation()->tug_speed_after_anchor = bp_ls.tug->pos.spd;
        }
/* BP_TRACE_END */
    }

    if (!slave_mode) {
        /*
         * We persistently try to enable nosewheel steering. If by
         * reaching PB_STEP_START nosewheel steering is still disabled,
         * that means something else is resetting the variable to '0'.
         * Stop the operation, somebody is trying to mess with us.
         */
        if (bp.step > PB_STEP_START && dr_geti(&drs.nw_steer_on) != 1) {
            XPLMSpeakString(_("Pushback failure: your flight "
                              "controls are preventing me from steering the "
                              "aircraft. Unbind any buttons you have set to "
                              "\"toggle nosewheel steering\"."));
            msg_stop();
            nw_fault(BP_NW_CONTROLLER_FAILURE);
            wing_walker_cancel_departure();
            bp_complete();
            return (0);
        }
        dr_seti(&drs.nw_steer_on, 1);
        if (bp.step >= PB_STEP_DRIVING_UP_CONNECT &&
            bp.step <= PB_STEP_MOVING_AWAY)
            dr_seti(&drs.override_steer, 1);
        else
            dr_seti(&drs.override_steer, 0);
    }

    // that's the default, may be fine tuned in pb_step_lift
    bp_connected = (bp.awaiting_plan ||
                    (bp.step >= PB_STEP_CONNECTED &&
                    bp.step <= PB_STEP_MOVING_AWAY));

    /*
     * If we have no segs, means the user stopped the operation.
     * Jump to the appropriate state. If we haven't connected yet,
     * just disappear. If we have, jump to the stopping state.
     */
    if (!motion.fault && !late_plan_requested &&
        ((!slave_mode && ((list_head(&bp.segs) == NULL) && !push_manual.active )) ||
         (slave_mode && op_complete))) {
        nw_end_window();
        if (bp.awaiting_plan) {
            /* End the operation from the pre-lift hold without lifting. */
            bp.awaiting_plan = B_FALSE;
            tug_set_lift_pos(0);
            tug_set_lift_in_transit(B_TRUE);
            pb_enter_ungrabbing(B_FALSE);
/* BP_TOWBAR_BEGIN */
        } else if (is_towbar() && bp.step == PB_STEP_GRABBING &&
            !bp_ls.tug->bar.attached) {
            bp_complete();
            return (0);
/* BP_TOWBAR_END */
        } else if (bp.step < PB_STEP_GRABBING) {
            bp_complete();
            return (0);
        } else if (bp.step < PB_STEP_STOPPING) {
            /*
             * If we're effectively stopped, skip the stopping
             * step to avoid playing MSG_OP_COMPLETE.
             */
            if (ABS(bp.cur_pos.spd) < SPEED_COMPLETE_THRESH &&
                pbrake_is_set()) {
                bp.step = PB_STEP_STOPPED;
                motion_reset();
                bp_fast_brake_handoff_reset(&bp.fast_brake_handoff, B_TRUE);
                bp.stop_from_pause_hold = B_FALSE;
            } else {
                if (factor > 1)
                    bp.step_start_t = bp.cur_t;
                bp.step = PB_STEP_STOPPING;
            }
        }
    }

    /*
     * When performing quick debugging, skip the whole driving-up phase.
     */
    if (!slave_mode && bp_ls.tug != NULL && bp_ls.tug->info->quick_debug) {
        if (bp.step < PB_STEP_CONNECTED) {
            double lift = bp_ls.tug->info->lift_height +
                          bp.acf.nw_len;
            bp.step = PB_STEP_CONNECTED;
            tug_set_lift_pos(1);
            tug_set_lift_arm_pos(bp_ls.tug, 0, B_TRUE);
            dr_setvf(&drs.leg_len, &lift, bp.acf.nw_i, 1);
            /*
             * Just a quick'n'dirty way of removing all tug driving
             * segs. The actual tug position will be updated in
             * draw_tugs.
             */
            tug_set_pos(bp_ls.tug, ZERO_VECT2, bp.cur_pos.hdg, 0);
        } else if (bp.step == PB_STEP_UNGRABBING) {
            dr_setvf(&drs.leg_len, &bp.acf.nw_len, bp.acf.nw_i, 1);
            bp_complete();
            return (0);
        }
    }

    if (bp.step != PB_STEP_WAITING4OK2DISCO) {
        /*
         * If the user requests reconnection, we cannot destroy the
         * window from within the mouse handler, so we destroy it
         * here instead.
         */
        disco_intf_hide();
    }

    bp_hint_status_str = NULL ;

    nw_observe_step();
    switch (bp.step) {
        case PB_STEP_OFF:
            VERIFY_FAIL();
        case PB_STEP_TUG_LOAD:
            ASSERT3P(bp_ls.tug, ==, NULL);
            if (!pb_step_tug_load())
                return (0);
            if (bp_ls.tug != NULL)
                (void)nw_tug_basis();
            tug_pending_mode = (tug_auto_start && tug_starts_next_plane);
            break;
        case PB_STEP_START:
            if (tug_pending_mode) {
                bp_hint_status_str = _("Push-back tug standing by");
            }
          if (!tug_pending_mode || !tug_auto_start || !tug_starts_next_plane) {
            bp_hint_status_str = _("Push-back tug dispatched");
            pb_step_start();
/* BP_TOWBAR_BEGIN */
            if (!bp_started)
                return (0);
/* BP_TOWBAR_END */
          }
            break;
        case PB_STEP_DRIVING_UP_CLOSE:
            bp_hint_status_str = _("Driving to the aircraft");
            pb_step_driving_up_close();
            break;
        case PB_STEP_WAITING_FOR_DOORS:
            bp_hint_status_str = _("Waiting for doors/GPU/ASU closed/disconnected");
            pb_step_waiting_for_doors();
            break;
        case PB_STEP_OPENING_CRADLE: {
            bp_hint_status_str = _("Waiting for doors/GPU/ASU closed/disconnected");
            if (acf_doors_closed(B_TRUE)) {
                disable_replanning();
                bp_hint_status_str = _("Opening the cradle");
/* BP_TOWBAR_BEGIN */
                if (is_towbar())
                    bp_hint_status_str = _("Preparing the towbar");
/* BP_TOWBAR_END */
                double d_t = bp.cur_t - bp.step_start_t;

                tug_set_lift_in_transit(B_TRUE);
                double cradle_fract =
                    handling_fraction(d_t, PB_CRADLE_DELAY);
                tug_set_lift_pos(1 - cradle_fract);
                tug_set_tire_sense_pos(bp_ls.tug, cradle_fract);
                if (d_t >= artificial_delay(PB_CRADLE_DELAY)) {
                    tug_set_lift_in_transit(B_FALSE);
                    tug_set_cradle_beeper_on(bp_ls.tug, B_FALSE);
                    prop_single_adjust();
                }
                if (d_t >= artificial_delay(PB_CRADLE_DELAY +
                    STATE_TRANS_DELAY)) {
                    if (!bp.reconnect && !late_plan_requested) {
                        if (pbrake_is_set())
                            msg_play(MSG_RDY2CONN_NOPARK);
                        else
                            msg_play(MSG_RDY2CONN);
                        bp.last_voice_t = bp.cur_t;
                    }
                    bp.step++;
                    bp.step_start_t = bp.cur_t;
                }
            }
            else {
                enable_replanning();
            }
            break;
        }
        case PB_STEP_WAITING_FOR_PBRAKE:
            bp_hint_status_str = late_plan_requested ?
                _("Ground crew securing the aircraft") :
                _("Waiting for the parking brakes set");
            pb_step_waiting_for_pbrake();
/* BP_TOWBAR_BEGIN */
            if (!bp_started)
                return (0);
/* BP_TOWBAR_END */
            break;
        case PB_STEP_DRIVING_UP_CONNECT:
            bp_hint_status_str = _("Connecting to the aircraft");
            pb_step_driving_up_connect();
            break;
        case PB_STEP_GRABBING:
            bp_hint_status_str = _("Grabbing the aircraft");
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                bp_hint_status_str = _("Connecting the towbar");
/* BP_TOWBAR_END */
            pb_step_grab();
/* BP_TOWBAR_BEGIN */
            if (!bp_started)
                return (0);
/* BP_TOWBAR_END */
            break;
        case PB_STEP_LIFTING:
            bp_hint_status_str = bp.awaiting_plan ?
                _("Tug connected, waiting for pushback plan") :
                _("Lifting the aircraft");
/* BP_TOWBAR_BEGIN */
            if (is_towbar() && !bp.awaiting_plan)
                bp_hint_status_str = _("Securing the towbar");
/* BP_TOWBAR_END */
            pb_step_lift();
            break;
        case PB_STEP_CONNECTED:
            bp_hint_status_str = _("Connected to the aircraft");
            pb_step_connected();
            break;
        case PB_STEP_STARTING:
            bp_hint_status_str = _("Push-back started");
/* BP_TOWBAR_BEGIN */
            if (!slave_mode && push_manual.active)
                towbar_manual_begin();
            if (is_towbar() && bp_ls.tug->bar.manual && motion.fault) {
                motion_fault_hold();
                break;
            }
/* BP_TOWBAR_END */
            acf_plg_debut();
            if (!slave_mode) {
                dr_seti(&drs.override_steer, 1);
                brakes_set(B_FALSE);
                if (!push_manual.active) {
                    seg_t *seg = list_tail(&bp.segs);
                    ASSERT(seg != NULL);
                    bp.last_seg_is_back = seg->backward;
                    /*
                    * Try to straighten out if we don't end
                    * in a straight segment.
                    */
                    if (seg->type == SEG_TYPE_TURN)
                        bp.last_hdg = seg->end_hdg;
                    else
                        bp.last_hdg = NAN;
                } else {
                    push_manual.angle = 0;
                    push_manual.pause = false;
                }
                turn_nosewheel(0);
                push_at_speed(0, bp.veh.max_accel, B_FALSE, B_FALSE);
            }
            if (bp.cur_t - bp.step_start_t >=
                artificial_delay(PB_START_DELAY)) {
                motion.armed = bp.automatic_push_speed_factor > 1 &&
                    !slave_mode && !push_manual.active && !push_manual.requested &&
                    !bp_coupling_active() && list_head(&bp.segs) != NULL &&
                    list_head(&bp_ls.tug->segs) == NULL &&
                    !bp_ls.tug->info->quick_debug && !bp_ls.tug->info->anim_debug &&
                    !bp_ls.tug->info->drive_debug;
                bp.step++;
                bp.step_start_t = bp.cur_t;
            }
            break;
        case PB_STEP_PUSHING:
            bp_hint_status_str = _("Push-back in progress");
            if (motion.fault)
                motion_fault_hold();
            else
                pb_step_pushing();
            break;
        case PB_STEP_STOPPING:
            bp_hint_status_str = _("Push-back stopping");
            if (motion.fault && !motion.fault_handoff)
                motion_fault_hold();
            else
                pb_step_stopping();
            break;
        case PB_STEP_STOPPED:
            acf_plg_fini();
            bp_hint_status_str = _("Push-back stopped");
            pb_step_stopped();
            break;
        case PB_STEP_LOWERING:
            bp_hint_status_str = _("Lowering the nose");
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                bp_hint_status_str = _("Preparing to disconnect the towbar");
/* BP_TOWBAR_END */
            pb_step_lowering();
            break;
        case PB_STEP_UNGRABBING:
            bp_hint_status_str = _("Ungrabbing the nose");
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                bp_hint_status_str = _("Disconnecting the towbar");
/* BP_TOWBAR_END */
            pb_step_ungrabbing();
            break;
        case PB_STEP_WAITING4OK2DISCO:
            bp_hint_status_str = _("Disconnecting the tug");
            pb_step_waiting4ok2disco();
/* BP_TOWBAR_BEGIN */
            if (!bp_started)
                return (0);
/* BP_TOWBAR_END */
            break;
        case PB_STEP_MOVING_AWAY:
            bp_hint_status_str = _("Disconnecting the tug away from the aircraft");
            if (bp_ls.tug->info->lift_type == LIFT_WINCH && !slave_mode) {
                /*
                 * When moving the tug away from the aircraft, the
                 * aircraft will have been positioned on the platform.
                 * Slowly lower the nosewheel the rest of the way.
                 */
                double dist = vect2_dist(bp.cur_pos.pos,
                                         bp_ls.tug->pos.pos);
                const tug_info_t *ti = bp_ls.tug->info;
                double plat_len = ti->lift_wall_z - ti->plat_z;
                double x, lift, tirrad;

                dist -= (-bp.acf.nw_z);
                dist -= (-ti->lift_wall_z);
                x = 1 - (dist / plat_len);
                x = MIN(MAX(x, 0), 1);
                lift = ti->plat_h * x + bp.acf.nw_len;
                dr_setvf(&drs.leg_len, &lift, bp.acf.nw_i, 1);
                /*
                 * Roll the nosewheel slowly backwards to symbolize
                 * that the tug is slipping out from underneath.
                 */
                dr_getvf(&drs.tirrad, &tirrad, bp.acf.nw_i, 1);
                ASSERT(bp_ls.tug != NULL);
                if (dist / plat_len < 1) {
                    bp.anim.nosewheel_rot_spd =
                            -bp_ls.tug->veh_slow.max_fwd_spd /
                            MAX(tirrad, 1e-3);
                    if (nw_winch_geometry(plat_len, dist, plat_len)) {
                        if (!isfinite(tirrad) || tirrad <= 0)
                            nw_fault(BP_NW_INVALID_GEOMETRY);
                        else
                            nw_rate_written(NW_WINCH_ROLL_OFF);
                    }
                } else {
                    bp.anim.nosewheel_rot_spd = 0;
                    if (nw_winch_geometry(plat_len, dist, plat_len))
                        nw_released();
                }
            }
            if (tug_is_stopped(bp_ls.tug)) {
                tug_set_cradle_beeper_on(bp_ls.tug, B_TRUE);
                bp.step++;
                bp.step_start_t = bp.cur_t;
                bp.anim.nosewheel_rot_spd = 0;
                if (nw_status.custody)
                    nw_fault(BP_NW_INVALID_GEOMETRY);
            }
            break;
        case PB_STEP_CLOSING_CRADLE:
            bp_hint_status_str = _("Closing the cradle");
/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                bp_hint_status_str = _("Stowing the towbar");
/* BP_TOWBAR_END */
            pb_step_closing_cradle();
            break;
        case PB_STEP_STARTING2CLEAR:
            bp_hint_status_str = _("Moving to the side of the aircraft");
            pb_step_starting2clear();
/* BP_TOWBAR_BEGIN */
            if (!bp_started)
                return (0);
/* BP_TOWBAR_END */
            break;
        case PB_STEP_MOVING2CLEAR:
            bp_hint_status_str = _("Moving to the side of the aircraft");
            if (tug_is_stopped(bp_ls.tug)) {
                bp_clear_signal_reset(&bp.clear_signal_gate);
                bp.step++;
                bp.step_start_t = bp.cur_t;
            }
            break;
        case PB_STEP_CLEAR_SIGNAL:
            bp_hint_status_str = _("Showing the pin and the clear signal");
            pb_step_clear_signal();
            break;
        case PB_STEP_DRIVING_AWAY:
            bp_hint_status_str = _("Driving the tug away back to his station");
            const bool_t returned = tug_is_stopped(bp_ls.tug);
            if (returned ||
                bp.cur_t - bp.step_start_t > MAX_DRIVING_AWAY_DELAY) {
                if (!returned)
                    wing_walker_cancel_departure();
                bp_complete();
                bp_hint_status_str = NULL;

                /*
                 * Can't unregister floop from within, so just tell
                 * X-Plane to not call us anymore. bp_fini will take
                 * care of the rest.
                 */
                return (0);
            }
            break;
    }

    telemetry_record(B_FALSE);
/* BP_TRACE_BEGIN */
    trace_record_frame();
/* BP_TRACE_END */
    bp.last_pos = bp.cur_pos;
    bp.last_t = bp.cur_t;
    dr_getvf(&drs.tire_steer_cmd, &bp.last_steer, bp.acf.nw_i, 1);

    nw_publish();
    return (-1);
}

unsigned
bp_num_segs(void) {
    if (!bp_init())
        return (0);
    return (list_count(&bp.segs));
}



void acf_plg_debut(void)
{
    if (!acf_tracker_plg_exclude.exclusion_started) {
        const char *plg_to_exclude = NULL;

        acf_tracker_plg_exclude.exclusion_started = 1;
        acf_tracker_plg_exclude.plg_id = -1;
        if (conf_get_str_per_acf((char *)"plg_acf_to_exclude",
            (char **)&plg_to_exclude)) {
            if (bp_plugin_exclusion_protected(plg_to_exclude)) {
                logMsg(BP_INFO_LOG "Ignoring saved xPilot aircraft exclusion");
                return;
            }
            acf_tracker_plg_exclude.plg_id =
                XPLMFindPluginBySignature(plg_to_exclude);
        } else {
            logMsg(BP_INFO_LOG "Acf XPLMDisablePlugin not done, no Acf "
                "plugin to exclude selected");
            return;
        }

        if (acf_tracker_plg_exclude.plg_id != -1) {
            acf_tracker_plg_exclude.plg_status = XPLMIsPluginEnabled(
                acf_tracker_plg_exclude.plg_id);
            if (acf_tracker_plg_exclude.plg_status) {
                XPLMDisablePlugin(acf_tracker_plg_exclude.plg_id);
                logMsg(BP_INFO_LOG "Acf XPLMDisablePlugin on %s",
                    plg_to_exclude);
            } else {
                logMsg(BP_INFO_LOG "Acf XPLMDisablePlugin not done, was "
                    "already disabled");
            }
        } else {
            logMsg(BP_INFO_LOG "Acf XPLMDisablePlugin not done, plugin %s "
                "not found", plg_to_exclude);
        }
    }
}

void acf_plg_fini(void)
{
    if (!acf_tracker_plg_exclude.exclusion_started)
        return;

    if (acf_tracker_plg_exclude.plg_id != -1) {
        acf_tracker_plg_exclude.plg_status = XPLMIsPluginEnabled(
            acf_tracker_plg_exclude.plg_id);
        if (!acf_tracker_plg_exclude.plg_status) {
            int r = XPLMEnablePlugin(acf_tracker_plg_exclude.plg_id);
            logMsg(BP_INFO_LOG "Acf XPLMEnablePlugin %d", r);
        } else {
            logMsg(BP_INFO_LOG "Acf XPLMEnablePlugin not done, was already "
                "enabled");
        }
    }
    acf_tracker_plg_exclude.exclusion_started = 0;
}
