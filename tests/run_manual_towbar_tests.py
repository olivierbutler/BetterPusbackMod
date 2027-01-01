#!/usr/bin/env python3
"""Exercise the C kinematics and real manual controller owners, without X-Plane."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import run_pushback_speed_tests as fixture
from trace_source import without_trace
from manual_towbar_source import without_manual_towbar
from plan_retention_source import without_plan_retention
from plugin_exclusion_source import without_plugin_exclusion
from wing_walker_source import without_wing_walker
from standstill_source import without_standstill
from towbar_finish_source import without_towbar_finish

repo = Path(__file__).resolve().parents[1]
lib = repo.parent / "libacfutils"
# Upstream immediately before PR #91, including the airport-cache merge.
baseline = "c06e2e53728e3841959f8f3d66907cd9a7b12725"
live = without_towbar_finish((repo / "src/bp.c").read_text())
source = without_trace(live)
pre_hold = without_trace(without_standstill("bp.c", live))
base = subprocess.check_output(["git", "show", f"{baseline}:src/bp.c"], cwd=repo, text=True)
for path in ("src/bp.c", "src/towbar_kinematics.h"):
    # Check the new projection against the exact parent of PR #95.
    before_hold = subprocess.check_output(
        ["git", "show", f"521f3831667febef37a3adff3d4454526e00e2ae:{path}"],
        cwd=repo, text=True)
    # Both historical comparisons predate #107 and #108. Remove only their
    # checked edits, not the manual controller or the brake handling.
    current = without_plugin_exclusion(path, (repo / path).read_text())
    projected = without_wing_walker(path, current)
    assert without_trace(without_standstill(path, without_towbar_finish(projected))) == \
        without_trace(before_hold), path
    original = subprocess.check_output(["git", "show", f"{baseline}:{path}"], cwd=repo, text=True)
    # #90 (plan retention) was applied after #91, so it is undone first.
    current = without_plan_retention(path, current)
    assert without_manual_towbar(path, current) == original, path
for name in ("pbrake_is_set", "brakes_set", "motion_factor",
             "towbar_limit_speed", "pb_step_stopping", "motion_prepare_frame"):
    assert fixture.function(source, name) == fixture.function(without_trace(base), name), name
assert fixture.function(pre_hold, "push_at_speed") == fixture.function(without_trace(base), "push_at_speed")

def owned_prefix(name, stop):
    body = fixture.function(source, name)
    return body[:body.index(stop)]

with tempfile.TemporaryDirectory(prefix="bpb-manual-towbar-") as temp:
    tmp = Path(temp)
    common = [os.environ.get("CC", "cc"), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
              f"-I{repo / 'src'}", f"-I{tmp}"]
    exe = tmp / "kinematics"
    subprocess.run([*common, str(repo / "tests/manual_towbar_kinematics_test.c"),
                    "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe), str(repo / "tests/manual_towbar_trace.csv")], check=True)

    # Non-towbar steering and the automatic route calculation have their own
    # frozen integration suite. Keep the actual shared dispatch/handling code.
    turn = owned_prefix("turn_nosewheel", "    double factor = motion_factor();")
    dispatch = owned_prefix("bp_run_push", "    seg_t *seg = list_head(&bp.segs);")
    dispatch = dispatch.replace("bp_run_push(bool_t hold_requested)", "dispatch_prefix(bool_t hold_requested)")
    dispatch = dispatch.replace("    double factor = motion_factor();\n    bool_t monitor = !hold_requested;\n", "")
    loop = fixture.function(source, "bp_run")
    starting = loop[loop.index("        case PB_STEP_STARTING:"):loop.index("        case PB_STEP_PUSHING:")]
    starting = "static void starting(void) { switch (bp.step) {\n" + starting + "default: assert(false); } }\n"
    (tmp / "manual_towbar_controller.inc").write_text("\n".join((
        fixture.constants(source, "BRAKE_PEDAL_THRESH STATE_TRANS_DELAY SPEED_COMPLETE_THRESH MIN_STEER_ANGLE PB_CONN_LIFT_DELAY PB_START_DELAY TOW_COMPLETE_TUG_STEER_THRESH TOW_COMPLETE_ACF_STEER_THRESH"),
        fixture.definitions(source, ("is_towbar", "towbar_manual_begin", "towbar_origin",
                                      "towbar_connection_pitch", "towbar_update")),
        turn + "    ordinary_steer = req_steer;\n}\n",
        fixture.definitions(source, ("bp_run_push_manual", "manual_bp_start", "manual_bp_stop", "bp_stop",
                                      "stopping_alignment", "pb_step_stopping", "pb_step_grab", "pb_step_connected",
                                      "recon_handler", "motion_fault_hold")),
        dispatch + "    return list_head(&bp.segs) != NULL;\n}\n", starting)))
    exe = tmp / "controller"
    # Use the same libacfutils geometry and helpers as the automatic fixture.
    fixture.prepare(tmp)
    subprocess.run([*common, "-DDEBUG", "-D_GNU_SOURCE",
                    f"-DAPL={int(sys.platform == 'darwin')}", "-DIBM=0",
                    f"-DLIN={int(sys.platform != 'darwin')}",
                    "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1",
                    f"-I{lib / 'src'}", f"-I{lib / 'SDK/CHeaders/XPLM'}",
                    str(repo / "tests/manual_towbar_controller_test.c"),
                    str(lib / "src/list.c"), "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
