#!/usr/bin/env python3
"""Exercise the production free-driving and coupling paths without X-Plane."""
import os
from pathlib import Path
import subprocess
import tempfile

import run_pushback_speed_tests as fixture
from towbar_approach_source import without_long_approach
from wing_walker_source import without_wing_walker

repo = fixture.repo
bp = without_wing_walker("bp.c", (repo / "src/bp.c").read_text())
tug = (repo / "src/tug.c").read_text()
driving = fixture.without_trace((repo / "src/driving.c").read_text())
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


# Use the original branches as a negative control and to guard all other tugs.
old = without_long_approach("bp.c", bp)

with tempfile.TemporaryDirectory(prefix="bpb-approach-") as temp:
    tmp = Path(temp)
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
                                  "towbar_origin", "towbar_connection_pitch", "bp_tug_failed")),
        spawn(old, "old_spawn"), spawn(bp, "spawn"),
        fixture.function(old, "pb_step_start").replace("pb_step_start(", "old_start(", 1),
        fixture.function(bp, "pb_step_start"),
        fixture.function(bp, "pb_step_waiting_for_pbrake"), fixture.function(bp, "pb_step_driving_up_connect"),
        towbar_step("pb_step_grab"),
    ]
    (tmp / "approach.inc").write_text("\n".join(parts))
    binary = tmp / "approach"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-DDEBUG", "-D_GNU_SOURCE", *fixture.platform_flags, "-DXPLM200=1", "-DXPLM300=1",
                    "-DXPLM400=1", f"-I{tmp}", f"-I{repo / 'src'}",
                    f"-I{fixture.deps / 'sdk/4.1.1/CHeaders/XPLM'}",
                    str(repo / "tests/towbar_approach_test.c"),
                    *(str(repo / "src/support" / name) for name in ("list.c", "geom.c", "math_support.c")),
                    "-lm", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
