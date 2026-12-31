#!/usr/bin/env python3
"""Exercise the actual Stage B shell/core lifecycle against a strict fake SDK."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from airport_cache_source import function

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/xplane.c").read_text().replace("PLUGIN_API ", "")
functions = (
    "bp_get_lang", "xlate_init", "set_xp11_tug_hidden", "init_core_state", "get_pref_widget_status",
    "enable_menu_items", "set_pref_widget_status", "coupled_state_change",
    "cache_slave_write", "cache_operation_write", "XPluginReceiveMessage",
    "cache_menu_show", "cache_menu_hide", "cache_report", "cache_hide_native_tug",
    "cache_spawn", "cache_retire_active", "cache_finish_retirement",
    "airport_cache_poll", "bp_priv_enable", "bp_priv_activate", "bp_priv_disable",
    "bp_do_reload", "bp_sched_reload", "XPluginEnable", "XPluginDisable",
)
cases = (
    "early-hit", "early-built",
    "pending-disable", "ready-disable", "ready-then-pending-disable", "ready-reload",
    "known-master", "known-slave", "busy-retry",
    "latest-explicit-role", "classic", "ui-fallback", "tug-failure-retry",
    "aircraft-unload-reload", "retiring-disable", "ready-retirement",
    "xp11-owned", "xp11-unowned", "config-failure-retry",
    "shell-menu-failure", "core-menu-failure",
    "active-session-disable",
)

camera = (repo / "src/bp_cam.c").read_text()
assert "if (accept && !slave_mode" in function(camera, "bp_cam_close")
assert "bp_cam_close(B_TRUE)" in function(camera, "bp_cam_stop")
assert "bp_cam_close(B_FALSE)" in function(camera, "bp_cam_cancel_for_disable")

with tempfile.TemporaryDirectory(prefix="bpb-activation-") as directory:
    work = Path(directory)
    blocks = []
    for name in functions:
        if name == "bp_get_lang":
            # The shared extractor accepts one-word return types.
            body = "const " + function(source.replace("const char *\nbp_get_lang(",
                "char *\nbp_get_lang("), name)
        else:
            body = function(source, name)
        line = source[:source.index(body)].count("\n") + 1
        blocks.append(f'#line {line} "src/xplane.c"\n{body}\n')
    (work / "airport_cache_activation.inc").write_text("\n".join(blocks))
    binary = work / "activation-test"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra",
        "-Werror", "-UNDEBUG", f"-I{work}", f"-I{repo / 'src'}",
        str(repo / "tests/airport_cache_activation_test.c"),
        str(repo / "src/interface_mode.c"), "-o", str(binary)], check=True)
    failed = []
    for case in cases:
        scratch = work / case
        scratch.mkdir()
        result = subprocess.run([str(binary), case, str(scratch)], cwd=scratch,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        print(result.stdout, end="", flush=True)
        if result.returncode:
            failed.append(case)
    if failed:
        raise SystemExit("Activation fixture failed: " + ", ".join(failed))
    print(f"Airport cache activation: {len(cases)} cases passed")
