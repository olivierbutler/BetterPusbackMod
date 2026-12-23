#!/usr/bin/env python3
"""Host-test production route conversion and loading against a terrain model."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from run_pushback_speed_tests import definitions, function


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[1]
    lib = Path(os.environ.get("LIBACFUTILS", repo.parent / "libacfutils"))
    driving = (repo / "src/driving.c").read_text()
    geom = (lib / "src/geom.c").read_text()

    with tempfile.TemporaryDirectory(prefix="bpb-projection-") as tmp:
        out = Path(tmp)
        datum = re.search(r"const ellip_t wgs84 = \{.*?\};", geom, re.S).group()
        (out / "projection_geometry.inc").write_text(
            datum + "\n" + definitions(geom, """geo2ecef_mtr vect2_dist
            vect2_abs vect2_sub vect2_add vect3_dist vect3_abs vect3_sub""".split())
            + "\n" + definitions((lib / "src/helpers.c").read_text(), ["rel_hdg_impl"]))
        start = driving.index("#define ROUTE_PROJECTION_MAX_PASSES ")
        end = driving.index("/* Converts a seg_t from using local to geographic")
        (out / "projection_conversion.inc").write_text(
            driving[start:end] + function(driving, "route_copy_local"))
        (out / "projection_saver.inc").write_text(function(driving, "seg_local2world"))
        # Pointer return types are not handled by the movement extractor.
        signature = "static route_t *\nlegacy_route_find("
        assert driving.count(signature) == 1
        find_body = function(driving.replace(signature,
            "static route_ptr_t\nlegacy_route_find(", 1), "legacy_route_find")
        owners = ["route_free", "route_table_compar", "route_table_create",
                  "route_table_destroy", "routes_free", "legacy_route_matches"]
        (out / "projection_loaders.inc").write_text(
            "\n".join(function(driving, name) for name in owners)
            + "\n" + find_body.replace("route_ptr_t", "route_t *", 1)
            + "\n" + "\n".join(function(driving, name) for name in
                               ("route_load", "route_load_legacy")))
        compat = out / "host_string_compat.h"
        compat.write_text("#include <string.h>\n#undef strlcpy\n")
        binary = out / "route-projection"
        flags = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if args.sanitize else []
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra",
            "-Werror", "-Wno-unused-function", "-DDEBUG", "-D_GNU_SOURCE",
            "-DAPL=0", "-DIBM=0", "-DLIN=1", "-DXPLM200=1", "-DXPLM300=1",
            "-DXPLM400=1", *flags, "-include", str(compat),
            f"-I{out}", f"-I{repo / 'src'}", f"-I{lib / 'src'}",
            f"-I{lib / 'SDK/CHeaders/XPLM'}", str(repo / "tests/route_projection_test.c"),
            str(lib / "src/list.c"), str(lib / "src/avl.c"), "-lm", "-o", str(binary)],
            check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
