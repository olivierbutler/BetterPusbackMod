#!/usr/bin/env python3
"""Test production steering at 1x, including four executable negative controls.

Requires a C99 compiler and the sibling libacfutils sources, not built libraries,
the Speed feature, a simulator, or any Git history. All generated files and
deliberately regressed extracts stay in a temporary directory.
"""

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def function(source, name):
    match = re.search(
        r"^(?:static\s+)?(?:inline\s+)?\w+\s+" + re.escape(name)
        + r"\([^;{}]*\)\s*\{", source, re.MULTILINE)
    assert match is not None, f"Missing production function: {name}"
    depth = 1
    for token in re.finditer(
            r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'.*?\'|[{}]',
            source[match.end():], re.DOTALL):
        depth += (token.group() == "{") - (token.group() == "}")
        if depth == 0:
            return source[match.start():match.end() + token.end()]
    raise AssertionError(f"Unterminated production function: {name}")


def definitions(source, names):
    bodies = [function(source, name) for name in names.split()]
    return "\n".join([body[:body.index("{")].strip() + ";" for body in bodies]
                     + bodies)


def constants(source, names):
    lines = []
    for name in names.split():
        match = re.search(r"^#define\s+" + re.escape(name)
                          + r"(?:\([^\n]*?\))?[^\n]*", source, re.MULTILINE)
        assert match is not None, f"Missing production constant: {name}"
        lines.append(match.group())
    return "\n".join(lines)


def replace_once(source, before, after):
    assert source.count(before) == 1, f"Unexpected mutation site: {before}"
    return source.replace(before, after)


def main():
    repo = Path(__file__).resolve().parents[1]
    # The optional speed controller has its own complete extraction closure
    # and exercises the same four fixes at all three movement factors.
    if (repo / "src/pushback_motion_force.h").exists():
        subprocess.run([sys.executable, str(repo / "tests/run_pushback_speed_tests.py")],
                       check=True)
        return
    lib = repo.parent / "libacfutils"
    bp = (repo / "src/bp.c").read_text()
    driving = (repo / "src/driving.c").read_text()
    tug = (repo / "src/tug.c").read_text()
    # The endpoint unit must receive the corrected pose at its real call site.
    push = function(bp, "bp_run_push")
    assert re.findall(r"\bnearing_end\(([^)]*)\)", push) == ["&corr_pos"]

    geometry = "\n".join((
        constants((lib / "src/math.c").read_text(), "ROUND_ERROR"),
        definitions((lib / "src/geom.c").read_text(),
            "is_on_arc vect2_abs vect2_dist vect2_set_abs vect2_add vect2_sub "
            "vect2_scmul vect2_dotprod vect2_norm vect2_rot vect2_neg hdg2dir dir2hdg"),
        definitions((lib / "src/math.c").read_text(), "quadratic_solve fx_lin"),
        definitions((lib / "src/helpers.c").read_text(), "rel_hdg_impl"),
    ))
    constant_source = "\n".join((
        constants(driving, "MIN_STEERING_ARM_LEN MAX_OFF_PATH_ANGLE "
                  "OFF_PATH_CORR_ANGLE STEER_GATE"),
        constants(bp, "NEARING_END_THRESHOLD"),
        constants(tug, "TUG_FAST_STEER_RATE"),
    ))
    drive_source = definitions(driving,
        "veh_pos2fixed_pos drive_on_line next_seg_speed straight_run_speed "
        "turn_run_speed turn_run drive_segs ang_vel_speed_limit")
    control_source = "\n".join((
        definitions(tug, "tug_set_steering"),
        definitions(bp, "reorient_aircraft tug_rear2acf_nw turn_nosewheel "
                    "tug_speed nearing_end corr_acf_pos"),
    ))
    endpoint = (
        "    /* Match the fixed-axle position used for route segment completion. */\n"
        "    vect2_t fixed_pos = bp.veh.use_rear_pos ? vect2_add(pos->pos,\n"
        "        vect2_scmul(hdg2dir(pos->hdg), bp.veh.fixed_z_off)) : pos->pos;\n"
        "    end2acf = vect2_sub(fixed_pos, seg->end_pos);")
    mutations = {
        "damping": (
            "control", "if (fabs(speed) < fabs(bp_ls.tug->pos.spd))",
            "if (speed < bp_ls.tug->pos.spd)"),
        "lookahead": (
            "driving", "fabs(rel_hdg(next->start_hdg, next->end_hdg)),",
            "rel_hdg(next->start_hdg, next->end_hdg),"),
        # Retain the callable signature; restore the original CG-reference bug.
        "endpoint": (
            "control", endpoint,
            "    (void)pos;\n    end2acf = vect2_sub(bp.cur_pos.pos, seg->end_pos);"),
        "gear-index": (
            "control", "    double steer;\n"
            "    VERIFY3S(dr_getvf(&drs.tire_steer_cmd, &steer, bp.acf.nw_i, 1), ==, 1);\n"
            "    vect2_t u = hdg2dir(steer);",
            "    vect2_t u = hdg2dir(dr_getf(&drs.tire_steer_cmd));"),
    }
    compiler = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="bpb-steering-") as temporary:
        temp = Path(temporary)
        for variant in ("production", *mutations):
            out = temp / variant
            out.mkdir()
            sources = {"control": control_source, "driving": drive_source}
            if variant != "production":
                target, before, after = mutations[variant]
                sources[target] = replace_once(sources[target], before, after)
            (out / "steering_constants.inc").write_text(constant_source)
            (out / "steering_geometry.inc").write_text(geometry)
            (out / "steering_driving.inc").write_text(sources["driving"])
            (out / "steering_control.inc").write_text(sources["control"])
            binary = out / "steering-test"
            subprocess.run(compiler + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-DDEBUG",
                "-D_GNU_SOURCE", "-DAPL=0", "-DIBM=0", "-DLIN=1",
                "-DXPLM200=1", "-DXPLM300=1", "-DXPLM400=1",
                f"-I{out}", f"-I{repo / 'src'}", f"-I{lib / 'src'}",
                f"-I{lib / 'SDK/CHeaders/XPLM'}",
                str(repo / "tests/steering_regression_test.c"),
                str(lib / "src/list.c"), "-lm", "-o", str(binary),
            ], check=True)
            if variant == "production":
                subprocess.run([str(binary), "all"], check=True)
            else:
                result = subprocess.run([str(binary), variant],
                                        capture_output=True, text=True)
                # Compilation errors, signals and unrelated failures do not count.
                assert result.returncode == 1 and f"FAIL {variant}:" in result.stderr, (
                    f"Negative control {variant} did not fail its actual test: "
                    f"exit={result.returncode}\n{result.stdout}{result.stderr}")
                print(f"Negative control {variant}: rejected by corresponding test",
                      flush=True)
    print("156 standalone production steering cases and 4 negative controls passed")


if __name__ == "__main__":
    main()
