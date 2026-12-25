#!/usr/bin/env python3
"""Exercise the actual asynchronous writer and its lifecycle and ownership."""
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile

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


with tempfile.TemporaryDirectory(prefix="bpb-trace-", dir=os.environ.get("TMPDIR")) as tmp:
    tmp = Path(tmp)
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
            *includes,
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
            rows = list(csv.DictReader(line for line in data if not line.startswith("#")))
            assert rows and all(None not in row for row in rows), path
            assert len({row["stream"] for row in rows}) == 1
            all_rows.extend(rows)
        initial = [r for r in all_rows if r["step_name"] == "pushing"]
        assert len([r for r in all_rows if r["step_name"] == "close_race"]) == 100
        assert initial and all(r["motion_fault_reason"] == 'quoted,"fault"' for r in initial)
        assert all(r["own_axial_force"] == "-10" and r["own_yaw_moment"] == "20" for r in initial)
        assert all(r["orientation_writes"] == "1" and r["route_overcorrecting"] == "1" for r in initial)
        assert any("# trace_stopped,size_limit" in p.read_text() for p in files)
        assert all("XXXXXXXX" not in p.read_text() for p in files)
        assert all("must-not-repeat" not in p.read_text() for p in files)
        print(f"Runtime tracing {mode}: lifecycle, owned snapshots, quota, overflow and IO failure passed")
