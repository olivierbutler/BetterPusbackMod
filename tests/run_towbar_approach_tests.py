#!/usr/bin/env python3
"""Exercise the production free-driving and coupling paths without X-Plane."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import run_pushback_speed_tests as fixture
from towbar_approach_source import without_long_approach
from trace_source import without_trace
from wing_walker_source import without_wing_walker

repo = fixture.repo
bp = without_wing_walker("bp.c", (repo / "src/bp.c").read_text())
tug = (repo / "src/tug.c").read_text()
driving = without_trace((repo / "src/driving.c").read_text())
cfg = (repo / "objects/tugs/TEVY-Towbar.tug/info.cfg").read_text()
values = {line.split()[0]: line.split()[1:] for raw in cfg.splitlines()
          if (line := raw.split("#")[0].strip())}
keys = ("front_z rear_z max_steer max_fwd_speed max_rev_speed apch_dist "
        "height towbar_hitch towbar_pin towbar_pitch_range").split()


def spawn(source, name):
    block = fixture.function(source, "pb_step_tug_load")
    start = block.index("if (!bp_ls.tug->info->drive_debug)", block.index("telemetry_start();"))
    return f"static void {name}(bool_t tug_starts_next_plane) {{\n" + block[start:block.index(
        "    bp.step++;", start)] + "}\n"


def towbar_step(name):
    body = fixture.function(bp, name)
    return body[:body.index("/* BP_TOWBAR_END */")].rstrip().removesuffix("else") + "}\n"


# Reconstruct only the old approach, keeping unrelated upstream changes intact.
old = without_long_approach("bp.c", bp)
# PR #90 changes failure cleanup independently of the approach geometry.
retention = "static void\nbp_tug_failed(" in bp

with tempfile.TemporaryDirectory(prefix="bpb-approach-") as temp:
    tmp = Path(temp)
    geometry = fixture.lib / "src"
    parts = [
        "\n".join("#define MODEL_" + key.upper() + " " + ", ".join(values[key]) for key in keys),
        fixture.constants(bp, "TUG_APPCH_LONG_DIST TUG_APPCH_SHORT_DIST STATE_TRANS_DELAY PB_CONN_LIFT_DELAY"),
        fixture.constants(tug, "TUG_MAX_ACCEL TUG_MAX_DECEL TUG_STEER_RATE TUG_MAX_ANG_VEL TUG_MAX_CENTR_ACCEL"),
        fixture.constants(driving, "SEG_TURN_MULT MIN_TURN_RADIUS MIN_SEG_LEN OBLIQUE_RADIUS_FACT "
                          "STRAIGHT_SEG_ANGLE_LIM MIN_STEERING_ARM_LEN MAX_OFF_PATH_ANGLE OFF_PATH_CORR_ANGLE"),
        next(line for line in driving.splitlines() if line.startswith("#define    STEER_GATE(")),
        driving[driving.index("static int compute_segs_impl"):driving.index("/*\n * Computes the absolute position")],
        fixture.definitions(driving, "veh_pos2fixed_pos drive_on_line next_seg_speed straight_run_speed "
                            "turn_run_speed turn_run drive_segs ang_vel_speed_limit drive_segs_impl".split()),
        fixture.function(tug, "tug_run_impl").split("if (!tug->TE_override)")[0] + "}",
        fixture.definitions(tug, ("tug_set_pos", "tug_drive2point", "tug_is_stopped")),
        fixture.definitions(bp, ("is_towbar", "towbar_short_approach", "towbar_long_approach",
                                  "towbar_origin", "towbar_connection_pitch")),
        fixture.function(bp, "bp_tug_failed") if retention else "",
        spawn(old, "old_spawn"), spawn(bp, "spawn"),
        fixture.function(old, "pb_step_start").replace("pb_step_start(", "old_start(", 1),
        fixture.function(bp, "pb_step_start"),
        fixture.function(bp, "pb_step_waiting_for_pbrake"), fixture.function(bp, "pb_step_driving_up_connect"),
        towbar_step("pb_step_grab"),
    ]
    # Use the same libacfutils geometry as the existing route tests.
    helpers = ["#define ROUND_ERROR 1e-10"]
    for file, functions in (
        ("geom", "is_on_arc vect2_abs vect2_dist vect2_set_abs vect2_add vect2_sub "
                 "vect2_scmul vect2_dotprod vect2_norm vect2_rot vect2_neg hdg2dir "
                 "dir2hdg vect2_mean vect2vect_isect"),
        ("math", "quadratic_solve fx_lin"), ("helpers", "rel_hdg_impl"),
    ):
        helpers.append(fixture.definitions((geometry / (file + ".c")).read_text(), functions.split()))
    (tmp / "approach.inc").write_text("\n".join(helpers + parts))
    binary = tmp / "approach"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-DDEBUG", "-D_GNU_SOURCE", f"-DHAVE_PLAN_RETENTION={int(retention)}",
                    f"-DAPL={int(sys.platform == 'darwin')}", "-DIBM=0",
                    f"-DLIN={int(sys.platform != 'darwin')}", "-DXPLM200=1", "-DXPLM300=1",
                    "-DXPLM400=1", f"-I{tmp}", f"-I{repo / 'src'}", f"-I{geometry}",
                    f"-I{fixture.lib / 'SDK/CHeaders/XPLM'}",
                    str(repo / "tests/towbar_approach_test.c"),
                    str(geometry / "list.c"),
                    "-lm", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
