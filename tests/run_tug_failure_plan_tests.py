#!/usr/bin/env python3
# Copyright 2026 xpxop. Supplied under the CDDL 1.0 (see COPYING).
"""Run bp_tug_failed() from bp.c: an accepted plan survives a tug failure."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/bp.c").read_text()
start = re.search(r"^static void\nbp_tug_failed\(const char \*msg\)\n\{",
                  source, re.M).start()
end = source.index("\n}\n", start) + 3
assert source.count("bp_tug_failed(") >= 8

with tempfile.TemporaryDirectory(prefix="bpb-tug-failure-") as temp:
    test_dir = Path(temp)
    (test_dir / "tug_failure.inc").write_text(source[start:end])
    binary = test_dir / "tug-failure-test"
    subprocess.run([
        os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror",
        f"-I{test_dir}", str(repo / "tests/tug_failure_plan_test.c"),
        "-o", str(binary)
    ], check=True)
    subprocess.run([str(binary)], check=True)
print("Tug failure: accepted plan kept before connection, cleared otherwise")
