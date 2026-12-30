#!/usr/bin/env python3
"""Exercise the actual asynchronous writer and its lifecycle and ownership."""
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from run_pushback_speed_tests import definitions
from p5_product_projection import reverse_p5
from plugin_exclusion_source import without_plugin_exclusion
from trace_source import without_gear_trace
from terminal_crawl_source import without_terminal_crawl

repo = Path(__file__).resolve().parents[1]
windows = sys.argv[1:] == ["--windows"]
assert not sys.argv[1:] or windows, "Usage: run_runtime_trace_tests.py [--windows]"
runner = [os.environ.get("WINE", "wine")] if windows else []
link_flags = ["-static"] if windows else ["-pthread"]
platform_flags = [f"-DAPL={int(sys.platform == 'darwin' and not windows)}",
                  f"-DIBM={int(windows)}",
                  f"-DLIN={int(sys.platform != 'darwin' and not windows)}"]
deps = Path(os.environ.get("BPB_DEPS_ROOT", repo / ".bpb-deps"))
includes = [f"-I{repo / 'src'}", f"-I{deps / 'headers/mingw-std-threads'}"]


def run_test(binary, *paths, env=None):
    args = ["Z:" + str(p).replace("/", "\\") for p in paths] if windows else list(map(str, paths))
    subprocess.run([*runner, str(binary), *args], check=True, env=env)


for name in ("bp.c", "trace.cpp", "trace.h"):
    projected = reverse_p5(name, (repo / "src" / name).read_text())
    current = without_terminal_crawl(name, without_plugin_exclusion(name, projected))
    baseline = subprocess.check_output(["git", "show", f"4f5b06b:src/{name}"],
                                       cwd=repo, text=True)
    assert without_gear_trace(name, current) == baseline, name

with tempfile.TemporaryDirectory(prefix="bpb-trace-", dir=os.environ.get("TMPDIR")) as tmp:
    tmp = Path(tmp)
    (tmp / "gear_trace.inc").write_text(definitions(
        (repo / "src/bp.c").read_text(), ["trace_gear_snapshot", "trace_read_gear_contact"]))
    modes = [("normal", [])]
    if not windows:
        modes.append(("asan", ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]))
    modes.append(("budget", ["-DBP_TRACE_ARM_BYTES=32768"]))
    for mode, flags in modes:
        root = tmp / mode
        (root / "Output").mkdir(parents=True)
        binary = tmp / (mode + "-test" + (".exe" if windows else ""))
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
            *link_flags, *platform_flags, "-DBP_TRACE_FILE_BYTES=16384", *flags,
            *includes, f"-I{tmp}",
            str(repo / "src/trace.cpp"), str(repo / "tests/runtime_trace_test.cpp"),
            "-o", str(binary)], check=True)
        env = dict(os.environ)
        if mode == "budget": env["BP_TRACE_BUDGET_TEST"] = "1"
        run_test(binary, root, tmp / "missing-parent", env=env)
        if mode == "normal":
            file_test = tmp / ("file-test.exe" if windows else "file-test")
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                *link_flags, *platform_flags, *includes,
                str(repo / "tests/runtime_trace_file_test.cpp"), "-o", str(file_test)], check=True)
            run_test(file_test, tmp)
        files = sorted((root / "Output/BetterPushback/telemetry").glob("trace_*.csv"))
        if mode == "budget":
            assert files and sum(p.stat().st_size for p in files) <= 32768
            print("Runtime tracing: aggregate enable budget across operations passed")
            continue
        assert len(files) == 107, len(files)
        all_rows = []
        for path in files:
            assert path.stat().st_size <= 16384, path
            data = path.read_text().splitlines()
            assert data[0] == "# bpb_trace_schema,2"
            rows = list(csv.DictReader(line for line in data if not line.startswith("#")))
            assert rows and all(None not in row for row in rows), path
            assert len({row["stream"] for row in rows}) == 1
            all_rows.extend(rows)
        initial = [r for r in all_rows if r["step_name"] == "pushing"]
        assert len([r for r in all_rows if r["step_name"] == "close_race"]) == 100
        assert initial and all(r["motion_fault_reason"] == 'quoted,"fault"' for r in initial)
        expected = {"nose_gear_index": "3", "gear_on_ground_0": "1",
                    "gear_on_ground_3": "0", "gear_on_ground_9": "",
                    "gear_on_ground_4": "", "nose_gear_leg_m": "2.5",
                    "nose_gear_deflection_m": "0.015625", "nose_gear_vertical_force_n": "5000",
                    "own_pitch_moment_nm": "-120", "tug_weight_force_n": "200",
                    "guard_contact_reads": "1", "guard_contact_missing": "0", "guard_contact": "1",
                    "towbar_contact_reads": "1", "towbar_contact_missing": "1", "towbar_contact": "",
                    "force_contact_reads": "2", "force_contact_missing": "0", "force_contact": "0"}
        for row in initial:
            assert all(row[k] == v for k, v in expected.items()), row
        for row in all_rows:
            if row["step_name"] != "pushing":
                assert all(row[k] == ("0" if k.endswith(("_reads", "_missing")) else "")
                           for k in expected), row
        assert all(r["own_axial_force"] == "-10" and r["own_yaw_moment"] == "20" for r in initial)
        assert all(r["orientation_writes"] == "1" and r["route_overcorrecting"] == "1" for r in initial)
        assert any("# trace_stopped,size_limit" in p.read_text() for p in files)
        assert all("XXXXXXXX" not in p.read_text() for p in files)
        assert all("must-not-repeat" not in p.read_text() for p in files)
        print(f"Runtime tracing {mode}: lifecycle, owned snapshots, quota, overflow and IO failure passed")
