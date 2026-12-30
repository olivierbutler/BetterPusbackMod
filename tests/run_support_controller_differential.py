#!/usr/bin/env python3
"""P5 controller fragments, with pinned old and shipped new support owners.

No product build or source rewrite. The temporary translation unit contains
literal controller bodies from the selected snapshot; only the outer fixture
supplies simulator state, peripheral services and the SDK boundary.
"""
import argparse
import difflib
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import signal
import subprocess
import tempfile
from p5_product_projection import PIN as BASELINE, reverse_p5

ROOT = Path(__file__).resolve().parents[1]
PIN = "2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413"

BP = """artificial_delay handling_fraction nw_boot_identity nw_close_rate
    nw_fault nw_advance nw_word nw_publish nw_clear_authority
    bp_nosewheel_status_invalidate bp_nosewheel_status_enable nw_reset_basis
    nw_basis_ready nw_new_operation nw_completed nw_phase nw_tug_basis
    nw_captured nw_support_written nw_rate_written nw_released
    motion_factor motion_disarm_watch motion_reset bp_motion_fault_held
    motion_fault motion_discontinuity motion_invalid_sample motion_pilot_interrupt
    motion_observation_valid max_steer_angle pbrake_is_set brakes_set
    fast_pbrake_is_set fast_pedal_release_observable
    fast_brake_handoff_active fast_brake_handoff_ready pb_enter_ungrabbing
    bp_gather reorient_aircraft tug_rear2acf_nw is_towbar towbar_limit_speed
    turn_nosewheel_fast turn_nosewheel tug_speed trace_read_gear_contact
    push_at_speed_fast push_at_speed
    read_gear_info bp_state_init bp_boot_init bp_shut_fini bp_delete_all_segs
    bp_complete pb_step_stopped pb_step_lowering pb_step_ungrabbing_grab
    pb_step_ungrabbing_winch pb_step_ungrabbing recon_handler nearing_end""".split()
TUG = """tug_glob_init tug_glob_fini tug_set_TE_override tug_set_TE_snd
    tug_set_cradle_air_on tug_set_cradle_beeper_on tug_set_steering
    tug_is_stopped tug_plat_h tug_set_lift_pos tug_set_lift_arm_pos
    tug_set_winch_on tug_set_lift_in_transit""".split()
XPLANE = "cache_command_dispatch bp_cache_register_command bp_cache_unregister_command".split()
HEADERS = """bp.h tug.h driving.h acf_outline.h wing_walker.h telemetry.h
    msg.h cfg.h fast_brake_handoff.h pushback_step.h clear_signal_gate.h
    motion_envelope.h pushback_speed.h handling_timing.h pushback_motion_force.h
    towbar_kinematics.h towbar_speed.h towbar_finish.h trace.h""".split()


def run(cmd, **kwargs):
    return subprocess.run([str(s) for s in cmd], check=True, **kwargs)


def source(name, old=False):
    if old:
        return run(["git", "show", f"{BASELINE}:src/{name}"], cwd=ROOT,
                   capture_output=True, text=True).stdout
    return (ROOT / "src" / name).read_text()


def body(src, name):
    m = re.search(r"^(?:static[ \t]+)?(?:inline[ \t]+)?[A-Za-z_]\w*(?:[ \t]+[\w*]+)*[ \t]*\*?[ \t]*\n" +
                  re.escape(name) + r"\([^;{}]*\)\s*\{", src, re.M)
    if not m:
        raise RuntimeError(f"Missing product function {name}")
    depth = 1
    for t in re.finditer(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|[{}]',
                         src[m.end():], re.S):
        depth += (t.group() == "{") - (t.group() == "}")
        if not depth:
            return src[m.start():m.end() + t.end()]
    raise RuntimeError(f"Unterminated product function {name}")


def between(src, start, end):
    a = src.index(start)
    return src[a:src.index(end, a)]


def constants(src, names):
    return "\n".join(re.search(r"^#define\s+" + n + r"\s+[^\n]+", src, re.M).group()
                     for n in names.split())


def snapshot(old):
    bp, tug, driving, xp = (source(n, old) for n in
                            ("bp.c", "tug.c", "driving.c", "xplane.c"))
    declarations = [
        constants(bp, """MIN_XPLANE_VERSION MIN_XPLANE_VERSION_STR MAX_FWD_SPEED
            MAX_REV_SPEED NORMAL_ACCEL NORMAL_DECEL MAX_SPEED_MED_FRICTION
            MAX_SPEED_POOR_FRICTION BRAKE_PEDAL_THRESH FORCE_PER_TON
            BREAKAWAY_THRESH MIN_STEER_ANGLE MAX_FWD_ANG_VEL MAX_REV_ANG_VEL
            MAX_CENTR_ACCEL PB_CRADLE_DELAY PB_CONN_LIFT_DURATION
            STATE_TRANS_DELAY NEARING_END_THRESHOLD"""),
        constants(tug, "TUG_FAST_STEER_RATE TUG_TE_RAMP_UP_DELAY TUG_TE_FAST_RAMP_UP_DELAY"),
        between(bp, "enum {\n    RWY_FRICTION_GOOD", "typedef struct {"),
        between(bp, "static struct {\n    dr_t lbrake", "#define MAX_DOOR"),
        between(bp, "/* Stable semantic values", "static bool_t\nnw_boot_identity"),
        between(bp, "static struct {\n    bool_t armed", "static double\nmotion_factor"),
        between(bp, "static struct {\n    bp_telemetry_t writer", "bool_t tug_starts_next_plane"),
        between(tug, "typedef enum {\n    ANIM_FRONT_DRIVE", "/*\n * Livery name"),
        between(tug, "static anim_info_t anim[", "static const char *tug_dr_list"),
        between(xp, "typedef struct {\n    XPLMCommandRef *command", "static cache_command_t cache_commands"),
        between(xp, "static struct {\n    XPLMCommandRef command;\n    cache_command_t gate", "void\nbp_cache_register_command"),
    ]
    functions = [body(bp, n) for n in BP] + [body(tug, n) for n in TUG]
    functions += [body(driving, "ang_vel_speed_limit")] + [body(xp, n) for n in XPLANE]
    # Actual bp_init lookup/command registration block, not a list of test dr_t
    # assignments. The remaining full plugin startup is outside this harness.
    lookup = between(body(bp, "bp_init"), "    memset(&drs, 0, sizeof(drs));",
                     "    /*\n     * We do this check before attempting")
    return ("\n\n".join(declarations), "\n\n".join(
        [f[:f.index("{")].strip() + ";" for f in functions] + functions +
        ["static void bind_controller_refs(void) {\n" + lookup + "}\n"]))


def verify_reference(path):
    head = run(["git", "-C", path, "rev-parse", "HEAD"], capture_output=True,
               text=True).stdout.strip()
    status = run(["git", "-C", path, "status", "--porcelain", "--", "src"],
                 capture_output=True, text=True).stdout
    if head != PIN or any(not s.startswith("??") for s in status.splitlines()):
        raise RuntimeError(f"Reference must be clean pinned {PIN}: {head}\n{status}")


def compare(directory, exe, support_only=False):
    labels = ("support",) if support_only else ("oracle", "support")
    outputs = []
    for label in labels:
        binary = directory / ("controller-" + label + exe)
        result = subprocess.run([str(binary)], capture_output=True, timeout=60)
        if result.returncode:
            raise RuntimeError(f"{label} exited {result.returncode}:\n" +
                               result.stdout.decode(errors="replace")[-4000:] +
                               result.stderr.decode(errors="replace"))
        if result.stdout.splitlines()[-1:] != [b"lifecycle clean"]:
            raise RuntimeError(f"{label}: fixture did not complete its lifecycle checks")
        outputs.append(result.stdout)
    if support_only:
        print(f"Controller support-only: {len(outputs[0].splitlines())} trace lines; fixture assertions passed")
    elif outputs[0] != outputs[1]:
        diff = difflib.unified_diff(*(o.decode().splitlines() for o in outputs),
                                    fromfile="oracle", tofile="support")
        raise RuntimeError("Controller trace differs:\n" + "\n".join(list(diff)[:100]))
    else:
        print(f"Controller differential: {len(outputs[0].splitlines())} identical trace lines")
    # Required simulator reference absent: actual fdr_find must fail with its
    # platform-specific assertion code and diagnostic, even without the oracle.
    failure_codes = []
    expected_code = 0x8000 if exe == ".exe" else -signal.SIGABRT
    for label in labels:
        binary = directory / ("controller-" + label + exe)
        result = subprocess.run([str(binary), "--missing-required"], capture_output=True, timeout=60)
        if (result.returncode != expected_code or
                b'dataref "sim/cockpit2/controls/left_brake_ratio" not found' not in result.stderr):
            raise RuntimeError(f"{label}: incorrect required-reference failure: {result.returncode}\n"
                               + result.stderr.decode(errors="replace"))
        failure_codes.append(result.returncode)
    if not support_only and failure_codes[0] != failure_codes[1]:
        raise RuntimeError(f"Required-reference exit statuses differ: {failure_codes}")
    print("Required-reference failure: support rejects" if support_only else
          "Required-reference failure: both reject")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--oracle", type=Path, default=ROOT.parent / "libacfutils")
    p.add_argument("--deps", type=Path, default=Path(os.environ.get("BPB_DEPS_ROOT", ROOT / ".bpb-deps")))
    p.add_argument("--support-only", action="store_true",
                   help="run the shipped adapters without the library oracle")
    p.add_argument("--migration-parity", action="store_true",
                   help="also check exact source parity against the pinned upstream migration base")
    p.add_argument("--arch", choices=["arm64", "x86_64"])
    p.add_argument("--debug", action="store_true", help="use -O2 without NDEBUG instead of product Release flags")
    p.add_argument("--windows-cross", action="store_true")
    p.add_argument("--output-dir", type=Path, help="retain the standalone executable(s)")
    p.add_argument("--compare-exes", type=Path, help="run previously built executables only")
    a = p.parse_args()
    if a.support_only and (a.windows_cross or a.compare_exes):
        p.error("--support-only requires compiling and running the current product source on the host")
    if platform.system() != "Windows":
        import resource
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if a.compare_exes:
        compare(a.compare_exes.resolve(), ".exe" if platform.system() == "Windows" else "")
        return
    if not a.support_only:
        verify_reference(a.oracle)
    win = a.windows_cross or platform.system() == "Windows"
    mac = platform.system() == "Darwin" and not win
    plat = "win-64" if win else "mac-64" if mac else "linux-64"
    exe = ".exe" if win else ""
    dep = a.deps / plat
    sdk = a.deps / "sdk/4.1.1/CHeaders/XPLM"
    cc = shlex.split(os.environ.get("CC", "x86_64-w64-mingw32-gcc" if a.windows_cross else "cc"))
    profile = ["-O2"] if a.debug else ["-O3", "-DNDEBUG"]
    print("Controller compilation profile: " + " ".join(profile) + " -DDEBUG (product compatibility assertions)", flush=True)
    common = cc + profile + ["-std=gnu11", "-DDEBUG", "-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64",
                   "-ffunction-sections", "-fdata-sections", "-DXPLM200=1", "-DXPLM210=1",
                   "-DXPLM300=1", "-DXPLM301=1", "-DXPLM303=1", "-DXPLM400=1", "-DXPLM411=1", "-DXPLM420=1",
                   f"-DAPL={int(mac)}",
                   f"-DLIN={int(not mac and not win)}", f"-DIBM={int(win)}",
                   "-I", sdk, "-I", dep / "openal/include/AL", "-I", dep / "zlib/include",
                   "-I", dep / "curl/include", "-Wno-deprecated-declarations"]
    if a.arch:
        if not mac:
            p.error("--arch is macOS only")
        common += ["-arch", a.arch]
    if win:
        common += ["-DUNICODE", "-D_UNICODE", "-D__USE_MINGW_ANSI_STDIO=1",
                   "-D_WIN32_WINNT=0x0602", "-DAL_LIBTYPE_STATIC", "-DCURL_STATICLIB", "-DXPLM=1"]
    link = ["-Wl,-dead_strip" if mac else "-Wl,--gc-sections", "-lm"]
    if win:
        link += ["-static-libgcc", dep / "curl/lib/libcurl.a", dep / "openssl/lib/libssl.a",
                 dep / "openssl/lib/libcrypto.a", dep / "zlib/lib/libz.a", "-lbcrypt",
                 "-ldbghelp", "-lpsapi", "-lws2_32", "-ladvapi32", "-lcrypt32", "-liphlpapi",
                 "-lsecur32", "-lwldap32"]
    common += shlex.split(os.environ.get("BPB_TEST_CFLAGS", ""))
    link += shlex.split(os.environ.get("BPB_TEST_LDLIBS", ""))
    new = snapshot(False)
    old = None
    if not a.support_only or a.migration_parity:
        old = snapshot(True)
        if old != new:
            raise RuntimeError("Protected controller declarations/bodies changed:\n" + "\n".join(
                difflib.unified_diff("\n".join(old).splitlines(), "\n".join(new).splitlines())))
        # Migration-only guard, not a restriction on future feature work.
        for h in HEADERS + ["bp.c", "tug.c", "driving.c", "xplane.c"]:
            before, after = source(h, True), source(h, False)
            if before != reverse_p5(h, after):
                raise RuntimeError(f"Protected product source changed: {h}")
        print(f"Protected controller source and header logic match {BASELINE}", flush=True)
    with tempfile.TemporaryDirectory(prefix="bpb-controller-") as temp:
        work = Path(temp)
        sides = [("support", new, False)]
        if not a.support_only:
            sides.insert(0, ("oracle", old, True))
        for label, snap, original in sides:
            side = work / label
            side.mkdir()
            for h in HEADERS:
                (side / h).write_text(source(h, original))
            (side / "controller_declarations.inc").write_text(snap[0])
            (side / "controller_functions.inc").write_text(snap[1])
            mods = ("dr dr_cmd_reg geom math list avl log helpers core conf base64 time".split()
                    if original else "dataref dataref_registry geom math_support list avl log config base64 strings fs".split())
            moddir = a.oracle / "src" if original else ROOT / "src/support"
            flags = (["-DBP_SUPPORT_ORACLE=1", "-DACFUTILS_BUILD", f'-DLIBACFUTILS_VERSION="{PIN}"',
                      "-I", moddir] if original else ["-I", ROOT / "src"])
            run(common + flags + ["-I", side, ROOT / "tests/support_controller_differential.c"] +
                [moddir / f"{m}.c" for m in mods] + link + ["-o", work / ("controller-" + label + exe)])
        if a.output_dir:
            a.output_dir.mkdir(parents=True, exist_ok=True)
            for label, _, _ in sides:
                binary = work / ("controller-" + label + exe)
                shutil.copy2(binary, a.output_dir / binary.name)
            print(f"Standalone executables: {a.output_dir}")
        if a.windows_cross:
            print("Windows x64: both executables linked; execution not performed")
        else:
            compare(work, exe, a.support_only)


if __name__ == "__main__":
    main()
