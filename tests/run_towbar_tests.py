#!/usr/bin/env python3
"""Frozen standard-tug source, packaged asset and articulated host tests."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from towbar_source import without_towbar
from towbar_finish_source import without_towbar_finish
from trace_source import without_trace
from route_feasibility_source import without_route_feasibility
from manual_towbar_source import without_manual_towbar
from plugin_exclusion_source import without_plugin_exclusion
import run_pushback_speed_tests as fixture

repo = Path(__file__).resolve().parents[1]
platform_flags = [f"-DAPL={int(sys.platform == 'darwin')}", "-DIBM=0",
                  f"-DLIN={int(sys.platform != 'darwin')}"]
# Keep the integrated upstream projection, tracing and brake paths frozen.
base = "b107c3cfcc9a55fdb80e71dd40b97222a0412a0d"
for path in ("src/bp.c", "src/bp_cam.c", "src/tug.c", "src/tug.h", "src/cfg.cpp", "src/cfg.h",
             "src/fast_brake_handoff.h", "src/driving.c", "src/xplane.c"):
    original = subprocess.check_output(["git", "show", f"{base}:{path}"],
                                       cwd=repo, text=True)
    current = without_route_feasibility(path,
        without_manual_towbar(path, without_plugin_exclusion(path, (repo / path).read_text())))
    assert without_towbar(current) == without_towbar(original), path
    # cfg.cpp's marked tug-selection blocks are covered by the preferences
    # tests; its unmarked contents must still match the frozen source above.
    if path not in ("src/bp.c", "src/cfg.cpp"):
        assert current == original, path

for path in ("src/cfg.cpp", "src/cfg.h", "src/tug.c", "data/po/strings.pot"):
    text = (repo / path).read_text()
    assert "prefer_towbar" not in text and "Prefer towbar tug" not in text, path
assert "TEVY-Towbar.tug" not in (repo / "src/tug.c").read_text()

tug = repo / "objects/tugs/TEVY-Towbar.tug"
cfg = {line.split()[0]: line.split()[1:] for raw in (tug / "info.cfg").read_text().splitlines()
       if (line := raw.split('#')[0].strip())}
assert cfg["lift_type"] == ["towbar"] and cfg["lift_height"] == ["0"]
for name in ("tug_obj", "engine_snd", "engine_snd_inside", "beeper_snd", "beeper_snd_inside"):
    assert (tug / cfg[name][0]).is_file(), name
obj = (tug / cfg["tug_obj"][0]).read_text()
texture = next(line.split()[1] for line in obj.splitlines() if line.startswith("TEXTURE\t"))
assert (tug / "liveries/generic.livery" / texture).is_file()
assert all("bp/anim/" + dr in obj for dr in ("towbar_yaw_deg", "towbar_pitch_deg",
    "front_drive", "rear_drive", "front_steer", "vehicle_lights", "reverse_lights",
    "hazard_lights", "beacon_flash", "cradle_lights"))

with tempfile.TemporaryDirectory(prefix="bpb-towbar-") as temp:
    tmp = Path(temp)
    common = [os.environ.get("CC", "cc"), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
              f"-I{repo / 'src'}", f"-I{tmp}"]
    exe = tmp / "kinematics"
    subprocess.run([*common, str(repo / "tests/towbar_kinematics_test.c"),
                    "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    exe = tmp / "towbar_speed"
    subprocess.run([*common, str(repo / "tests/towbar_speed_test.c"),
                    "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    fixture.prepare(tmp)
    # The route plant does not own the observation-only runtime trace sink.
    route_fixture = tmp / "speed_driving.inc"
    route_fixture.write_text(without_trace(route_fixture.read_text()))
    lib = repo.parent / "libacfutils"
    controller = without_towbar_finish((repo / "src/bp.c").read_text())
    driving = (repo / "src/driving.c").read_text()
    (tmp / "towbar_speed_integration.inc").write_text(
        fixture.struct(controller, "motion") + "\n" +
        fixture.constants(controller, "SPEED_COMPLETE_THRESH") + "\n" +
        fixture.definitions(driving, ("ang_vel_speed_limit",)) + "\n" +
        fixture.definitions(controller, ("motion_disarm_watch", "motion_reset",
            "motion_discontinuity", "is_towbar", "towbar_limit_speed",
            "motion_terminal_crawl_entry")))
    force_owner = fixture.function(controller, "push_at_speed")
    assert force_owner.index("targ_speed = towbar_limit_speed") < force_owner.index("if (!push_at_speed_fast")
    assert "push_at_speed(speed, bp.veh.max_accel" in fixture.function(controller, "stopping_alignment")
    assert "motion_disarm_watch()" in fixture.function(controller, "pb_step_pushing")
    exe = tmp / "towbar_speed_integration"
    subprocess.run([*common, "-DDEBUG", "-D_GNU_SOURCE", *platform_flags,
        "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1",
        f"-I{lib / 'src'}", f"-I{lib / 'SDK/CHeaders/XPLM'}",
        str(repo / "tests/towbar_speed_integration_test.c"),
        "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    source = (repo / "src/tug.c").read_text()
    types = (repo / "src/tug.h").read_text()
    start = types.index("typedef enum {\n    /* grab the nose wheel")
    end = types.index("} tug_info_t;", start) + len("} tug_info_t;")
    (tmp / "towbar_selection_types.inc").write_text(types[start:end] + "\n")
    start = source.index("static const char *\ntug_requested_model(")
    end = source.index("\nstatic int\nreload_tug_handler(", start)
    (tmp / "towbar_selection.inc").write_text(fixture.definitions(source,
        ("tug_info_compar", "tug_towbar_compatible")) + "\n" + source[start:end])
    exe = tmp / "selection"
    subprocess.run([*common, "-DDEBUG", "-D_GNU_SOURCE", *platform_flags,
        "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1",
        f"-I{lib / 'src'}", f"-I{lib / 'SDK/CHeaders/XPLM'}",
        str(repo / "tests/towbar_selection_test.c"), str(lib / "src/avl.c"),
        "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    exe = tmp / "routes"
    subprocess.run([*common, "-DDEBUG", "-D_GNU_SOURCE", *platform_flags,
        "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1",
        f"-I{lib / 'src'}", f"-I{lib / 'SDK/CHeaders/XPLM'}",
        str(repo / "tests/towbar_route_test.c"), str(lib / "src/list.c"),
        "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Standard tug sources frozen; towbar asset and motion tests passed")
