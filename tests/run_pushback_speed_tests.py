#!/usr/bin/env python3
"""Run production movement, lifecycle and 45 immutable route regression cases."""
import hashlib
import os
import re
import subprocess
import tempfile
from pathlib import Path
from towbar_source import without_towbar
from route_feasibility_source import without_route_feasibility
from manual_towbar_source import without_manual_towbar
from trace_source import without_trace
from wing_walker_source import without_wing_walker

repo = Path(__file__).resolve().parents[1]
lib = repo.parent / "libacfutils"
controller_ref = "b5a58659c0e21c1dd9156f6dd5f3b850fa27d4e8"
driving_ref = controller_ref


def steering_reference_bp(src):
    """Apply only the four approved steering corrections to a frozen oracle."""
    changes = {
        "turn_nosewheel": [("if (speed < bp_ls.tug->pos.spd)",
                            "if (fabs(speed) < fabs(bp_ls.tug->pos.spd))")],
        "tug_speed": [("vect2_t u = hdg2dir(dr_getf(&drs.tire_steer_cmd));",
                       "double steer;\n"
                       "    VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1), ==, 1);\n"
                       "    vect2_t u = hdg2dir(steer);")],
        "nearing_end": [("nearing_end(void)",
                        "nearing_end(const vehicle_pos_t *pos)"),
                       ("end2acf = vect2_sub(bp.cur_pos.pos, seg->end_pos);",
                        "/* Match the fixed-axle position used for route segment completion. */\n"
                        "    vect2_t fixed_pos = bp.veh.use_rear_pos ? vect2_add(pos->pos,\n"
                        "        vect2_scmul(hdg2dir(pos->hdg), bp.veh.fixed_z_off)) : pos->pos;\n"
                        "    end2acf = vect2_sub(fixed_pos, seg->end_pos);")],
        "bp_run_push": [("nearing_end()", "nearing_end(&corr_pos)")],
    }
    for name, replacements in changes.items():
        old = body = function(src, name)
        for before, after in replacements:
            assert body.count(before) == 1, (name, before)
            body = body.replace(before, after)
        src = src.replace(old, body)
    return src


def steering_reference_driving(src):
    old = "rel_hdg(next->start_hdg, next->end_hdg),"
    assert src.count(old) == 1
    return src.replace(old, "fabs(rel_hdg(next->start_hdg, next->end_hdg)),")


def source(file, ref=None):
    if ref is None:
        projected = without_route_feasibility(file,
            without_manual_towbar(file, (repo / "src" / file).read_text()))
        return without_trace(without_towbar(projected))
    return subprocess.check_output(["git", "show", f"{ref}:src/{file}"],
                                   cwd=repo, text=True)


def function(src, name):
    match = re.search(r"^(?:static\s+)?(?:inline\s+)?\w+\s+" +
                      re.escape(name) + r"\([^;{}]*\)\s*\{", src, re.M)
    assert match, name
    depth = 1
    for t in re.finditer(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|[{}]',
                         src[match.end():], re.S):
        depth += (t.group() == "{") - (t.group() == "}")
        if not depth:
            return src[match.start():match.end() + t.end()]
    raise AssertionError(name)


def definitions(src, names):
    bodies = [function(src, n) for n in names]
    return "\n".join([s[:s.index("{")].strip() + ";" for s in bodies] + bodies)


def struct(src, name):
    return re.search(r"^static struct \{[^{}]*\} " + name +
                     r"(?: = \{0\})?;", src, re.M).group()


def constants(src, names):
    return "\n".join(re.search(r"^#define\s+" + n + r"\s+[^\n]+", src,
                               re.M).group() for n in names.split())


def protection():
    now = source("bp.c")
    base = source("bp.c", controller_ref)
    # These three functions also contain previously merged upstream fixes.
    # Freeze their exact post-fix bodies instead of exempting them.
    for ref, names in (
        ("b80cdb8c22fc3113006feefe2aa8e5bacf60582e", ("doors_refs_init", "read_acf_file_info")),
        ("946186fcf157e2ac568f5572306c641f9eb950c6", ("acf_on_gnd_stopped",)),
    ):
        for name in names:
            base = base.replace(function(base, name), function(source("bp.c", ref), name))
    changed = set("""bp_gather bp_start bp_run bp_fini bp_stop bp_complete
        bp_state_init recon_handler bp_run_push bp_request_pause bp_request_resume
        pb_step_pushing pb_step_stopping turn_nosewheel push_at_speed
        tug_pos_update draw_tugs telemetry_record telemetry_begin_frame
        telemetry_start telemetry_start_impl telemetry_refresh_speed_limits nearing_end tug_speed""".split())
    pattern = r"^(?:static\s+)?(?:void|bool_t|double|float|int|vect2_t|vehicle_pos_t)\s+(\w+)\([^;{}]*\)\s*\{"
    for name in re.findall(pattern, base, re.M):
        if name not in changed:
            assert function(now, name) == function(base, name), name
    for path in ("fast_brake_handoff.h", "bp_cam.c"):
        assert source(path) == source(path, controller_ref), path
    corrected = steering_reference_bp(base)
    for name in ("nearing_end", "tug_speed"):
        assert function(now, name) == function(corrected, name), name
    writer = r"\b(?:brakes_set|bp_fast_brake_handoff_reset|dr_set\w*)\s*\([^;]*;"
    for name in ("bp_run", "pb_step_stopping", "recon_handler", "bp_complete"):
        def protected(text):
            return [x for x in re.findall(writer, function(text, name))
                    if re.search(r"brakes_set|brake_handoff|drs\.(?:lbrake|rbrake|pbrake)", x)]
        assert protected(now) == protected(base), name
    for name in ("BRAKE_PEDAL_THRESH", "STATE_TRANS_DELAY", "SPEED_COMPLETE_THRESH",
                 "TOW_COMPLETE_TUG_STEER_THRESH", "TOW_COMPLETE_ACF_STEER_THRESH"):
        assert constants(now, name) == constants(base, name), name
    for name in ("bp_run_push", "motion_factor"):
        assert not re.search(r"bp_(?:fast_ground_handling|interface_mode)", function(now, name))
    vehicle = r"typedef struct \{\s+double wheelbase;.*?\} vehicle_t;"
    assert re.search(vehicle, source("driving.h"), re.S).group() == re.search(
        vehicle, source("driving.h", controller_ref), re.S).group()
    # The rejected one-owner experiment is not part of this proposal.
    assert "tug_pos_update_mode_t" not in now
    assert "bool_t attached" not in source("tug.c")


def prepare(temp):
    # Exercise the live automatic controller, not the frozen comparison.
    bp = without_towbar(without_trace(without_wing_walker("bp.c",
        (repo / "src/bp.c").read_text()), keep_crawl=True))
    bh = without_towbar((repo / "src/bp.h").read_text())
    tug, th, drv = (source(n) for n in ("tug.c", "tug.h", "driving.c"))
    for header in ("driving.h", "pushback_speed.h", "telemetry.h"):
        (temp / header).write_text(source(header))
    (temp / "telemetry.c").write_text(source("telemetry.c"))
    names = """veh_pos2fixed_pos drive_on_line next_seg_speed straight_run_speed
        turn_run_speed turn_run drive_segs ang_vel_speed_limit""".split()
    historical_source = source("driving.c", driving_ref)
    historical_source = steering_reference_driving(historical_source)
    historical = definitions(historical_source, names)
    historical = re.sub(r"\b(" + "|".join(names) + r")\b",
                        lambda m: "reference_" + m.group(), historical)
    # Include the real helper closure, including route lookahead, not a
    # simplified test implementation. Geometry & persistence are separate.
    pattern = r"^(?:static\s+)?(?:inline\s+)?\w+\s+(\w+)\([^;{}]*\)\s*\{"
    available = set(re.findall(pattern, drv, re.M))
    current = set(names)
    current.update(available & {"drive_route_envelope", "drive_segs_with_speed_limits"})
    while True:
        called = set(re.findall(r"\b(\w+)\s*\(", definitions(drv, sorted(current))))
        extra = (called & available) - current
        if not extra:
            break
        current.update(extra)
    (temp / "speed_driving.inc").write_text(definitions(drv, sorted(current)) + "\n" + historical)
    parts = []
    for file, funcs in (("geom", "is_on_arc vect2_abs vect2_dist vect2_set_abs vect2_add vect2_sub vect2_scmul vect2_dotprod vect2_norm vect2_rot vect2_neg hdg2dir dir2hdg"),
                        ("math", "quadratic_solve fx_lin"), ("helpers", "rel_hdg_impl")):
        parts.append(definitions((lib / "src" / (file + ".c")).read_text(), funcs.split()))
    (temp / "speed_geometry.inc").write_text("#define ROUND_ERROR 1e-10\n" + "\n".join(parts))
    fixture = [bh[bh.index("typedef struct"):bh.index("} bp_state_t;") + len("} bp_state_t;")],
               bh[bh.index("typedef struct {", bh.index("} bp_long_state_t;")):bh.index("} push_manual_t;") + len("} push_manual_t;")],
               th[th.index("typedef enum"):th.index("} tug_t;") + len("} tug_t;")],
               struct(bp, "drs").replace("dr_t ", "double "), struct(bp, "bp_telem")]
    fixture += ['#include "pushback_motion_force.h"', '#include "motion_envelope.h"', struct(bp, "motion")]
    (temp / "speed_fixture.inc").write_text("\n".join(fixture))
    (temp / "speed_constants.inc").write_text(constants(bp, """
        BRAKE_PEDAL_THRESH STATE_TRANS_DELAY FORCE_PER_TON BREAKAWAY_THRESH
        MAX_SPEED_MED_FRICTION MAX_SPEED_POOR_FRICTION SPEED_COMPLETE_THRESH
        MIN_STEP_TIME PB_CRADLE_DELAY PB_START_DELAY MAX_DRIVING_AWAY_DELAY
        NEARING_END_THRESHOLD TOW_COMPLETE_TUG_STEER_THRESH TOW_COMPLETE_ACF_STEER_THRESH""")
        + "\n" + constants(tug, "TUG_MAX_ACCEL TUG_STEER_RATE TUG_FAST_STEER_RATE")
        + "\n" + constants((lib / "src/acfutils/perf.h").read_text(),
                           r"EARTH_GRAVITY MASS2GFORCE\(m\)"))
    roots = """bp_run bp_start bp_stop bp_delete_all_segs bp_run_push
        turn_nosewheel push_at_speed tug_speed tug_pos_update tug_rear2acf_nw reorient_aircraft
        bp_gather draw_tugs pb_step_pushing pb_step_stopping bp_request_pause
        bp_request_resume recon_handler corr_acf_pos nearing_end telemetry_begin_frame
        telemetry_start telemetry_start_impl telemetry_sanitize_name telemetry_refresh_speed_limits""".split()
    roots += ["stopping_alignment", "fast_brake_handoff_active", "fast_brake_handoff_ready",
              "pb_step_stopped"]
    roots += [n for n in re.findall(pattern, bp, re.M) if n.startswith(
        ("motion_", "bp_motion_", "turn_nosewheel_fast", "push_at_speed_fast"))]
    tug_names = "tug_run tug_set_pos tug_set_steering tug_lift_wall_off tug_is_stopped".split()
    tug_names += ["tug_run_attached", "tug_run_impl"]
    (temp / "speed_controller.inc").write_text("\n".join((
        function(source("cfg.cpp"), "bp_pushback_speed_factor"),
        definitions(tug, tug_names), definitions(bp, roots))))


def run():
    protection()
    with tempfile.TemporaryDirectory(prefix="bpb-motion-") as tmp:
        temp = Path(tmp)
        prepare(temp)
        binary, trace = temp / "controller", temp / "f1.trace"
        route_test = temp / "route_envelope_cases.c"
        route_test.write_text('#define BP_TEST_ROUTE_ENVELOPE\n'
            '#define main route_envelope_cases\n'
            '#include "motion_envelope_test.c"\n')
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra",
            "-Werror", "-DDEBUG", "-D_GNU_SOURCE", "-DAPL=0", "-DIBM=0", "-DLIN=1",
            "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1", "-DBP_ENABLE_RUNTIME_TELEMETRY=1",
            "-DFROZEN=0", "-DSTEERING_FIXED=1", f"-I{temp}", f"-I{repo / 'src'}",
            f"-I{lib / 'src'}", f"-I{lib / 'SDK/CHeaders/XPLM'}",
            str(repo / "tests/pushback_speed_test.c"), str(lib / "src/list.c"),
            str(temp / "telemetry.c"), f"-I{repo / 'tests'}", str(route_test),
            "-lm", "-o", str(binary)], check=True)
        env = dict(os.environ, BP_STEERING_BASELINE=str(
            repo / "tests/reference/pushback_curve_bounds.txt"))
        subprocess.run([str(binary), str(temp), str(trace), str(temp / "prefix.trace")],
                       check=True, env=env)


if __name__ == "__main__":
    run()
