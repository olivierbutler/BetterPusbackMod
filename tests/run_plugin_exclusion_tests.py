#!/usr/bin/env python3
"""Exercise the actual dropdowns and exclusion lifecycle with a stub XPLM."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

from run_pushback_speed_tests import function

root = Path(__file__).resolve().parents[1]
src = root / "src"
cfg, camera, bp, cab = ((src / name).read_text() for name in
                       ("cfg.cpp", "bp_cam.c", "bp.c", "cab_view.c"))
for owner in (camera, cab):
    assert owner.count("eye_track_debut();") == owner.count("eye_track_fini();") == 1
assert bp.count("acf_plg_debut();") == bp.count("acf_plg_fini();") == 1
assert "plugin_exclusion.h" in cfg and "plugin_exclusion.h" in camera and "plugin_exclusion.h" in bp


def state(source, name):
    return re.search(r"static struct\s*\{[^{}]*\} " + name + r" = \{[^{}]*\};", source).group()


types = cfg[cfg.index("typedef struct {\n  const char *string;\n  bool use_chinese;"):
            cfg.index("} comboList_t;") + len("} comboList_t;")]
load = cfg[cfg.index("  plg_to_exclude = NULL;"):cfg.index("  doorscheck_comboList_init(",
    cfg.index("  plg_to_exclude = NULL;"))]
with tempfile.TemporaryDirectory(prefix="bpb-exclusion-") as directory:
    tmp = Path(directory)
    (tmp / "exclusion.inc").write_text("\n".join((
        types, "struct SettingsWindow { void plugin_comboList_init(comboList_t *, bool_t); void load(); };",
        "static comboList_t plg_list, plg_acf_list;",
        '#define BP_INFO_LOG ""',
        state(camera, "eye_tracker_plg"), state(bp, "acf_tracker_plg_exclude"),
        function(cfg, "SettingsWindow::plugin_comboList_init"),
        "void SettingsWindow::load() {",
        "  const char *plg_to_exclude, *plg_acf_to_exclude;", load, "}",
        function(camera, "eye_track_debut"), function(camera, "eye_track_fini"),
        function(bp, "acf_plg_debut"), function(bp, "acf_plg_fini"))))
    exe = tmp / "exclusion"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    f"-I{src}", f"-I{tmp}", str(root / "tests/plugin_exclusion_test.cpp"),
                    "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("xPilot protection: both lists, saved settings, camera and aircraft lifecycle passed")
