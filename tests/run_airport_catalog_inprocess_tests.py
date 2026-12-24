#!/usr/bin/env python3
"""Dry-test the in-plugin provider and catalog on a temporary XP fixture."""
import os
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--real-root", type=Path,
                    help="optional read-only real scenery sources, isolated cache output")
args = parser.parse_args()
src = repo / "src"
cat = src / "airport_catalog"
mac = sys.platform == "darwin"
lib = Path(os.environ.get("BPB_TEST_LIBACFUTILS", repo.parent / "libacfutils"))
archive_name = f"qmake/{'mac64' if mac else 'lin64'}/libacfutils.a"
archive = lib / archive_name
iconv = lib / f"libiconv/libiconv-{'mac' if mac else 'linux'}-64/lib/libiconv.a"
assert archive.is_file() and iconv.is_file(), "Set BPB_TEST_LIBACFUTILS to the pinned built library"

def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(data)

with tempfile.TemporaryDirectory(prefix="bpb-full-cache-inprocess-") as tmp:
    directory = Path(tmp)
    driver = directory / "driver"
    flags = [os.environ.get("CXX", "c++"), "-std=c++11", "-O2",
             "-Wall", "-Wextra", "-Werror", "-pthread",
             f"-I{src}"]
    common = [str(cat / f"{name}.cpp") for name in
              ("cache_store", "source_io", "input_plan", "apt_parser", "cifp_facts")]
    dl = [] if mac else ["-ldl"]
    subprocess.run([*flags, *common, f"-DAPL={int(mac)}", "-DIBM=0",
        f"-DLIN={int(not mac)}", "-D_LACF_WITHOUT_XPLM", f"-I{lib / 'src'}",
        str(src / "airport_cache_service.cpp"), str(src / "airport_catalog.cpp"),
        str(repo / "tests/airport_catalog_inprocess_test.cpp"),
        str(archive), str(iconv), "-lcurl" if mac else "-l:libcurl.so.4",
        "-lz", "-lm", *dl, "-o", str(driver)], check=True)
    root = directory / "XP root"
    apt = root / "Global Scenery/Global Airports/Earth nav data/apt.dat"
    data = ("I\n1200 test\n1 100 0 0 KAAA Test\n"
            "100 45 1 0 0 0 0 0 09 40 -100 0 0 0 0 0 0 27 40 -99.99 0 0\n"
            "1300 40 -100 90 gate all %s\n99\n")
    put(apt, data % "Original")
    put(root / "Resources/default data/CIFP/KAAA.dat", "APPCH:\n")
    put(root / "Resources/default data/earth_nav.dat",
        "I\n1200 Version - data cycle 2612, build 1\n")
    legacy = root / "Output/caches/BetterPushbackAirports.cache/sentinel"
    put(legacy, "Untouched")
    catalog = root / "Output/caches/BetterPushbackAirports.v2.cache/catalog.bpb"
    def run(mode, outcome, ramp):
        output = subprocess.check_output([str(driver), str(root),
            str(directory / "BetterPushback.xpl"), mode], text=True, timeout=40)
        print(output, end="")
        assert outcome in output and output.splitlines()[-1] == ramp
        assert legacy.read_text() == "Untouched"
        return catalog.stat().st_ino, catalog.stat().st_mtime_ns, catalog.read_bytes()
    initial = run("normal", "built", "Original")
    assert run("normal", "HIT", "Original") == initial
    put(apt, data % "Revised")
    revised = run("normal", "built", "Revised")
    assert revised != initial and run("normal", "HIT", "Revised") == revised
    run("force", "built", "Revised")
    print("In-plugin cold/warm reuse, changed source, force and preserved Stage A cache passed")
    if args.real_root:
        real_root = args.real_root.resolve(strict=True)
        isolated = directory / "isolated real simulator"
        isolated.mkdir()
        for name in ("Resources", "Global Scenery", "Custom Data"):
            source = real_root / name
            if source.is_dir():
                (isolated / name).symlink_to(source, target_is_directory=True)
        # Preserve the real INI for the first check. If it contains a stale,
        # physically absent pack, prove fail-closed and then exercise the
        # remaining real sources using only an adjusted copy in our fixture.
        original_scenery = real_root / "Custom Scenery"
        fixture_scenery = isolated / "Custom Scenery"
        fixture_scenery.mkdir()
        for entry in original_scenery.iterdir():
            if entry.name != "scenery_packs.ini":
                (fixture_scenery / entry.name).symlink_to(entry, target_is_directory=entry.is_dir())
        ini = fixture_scenery / "scenery_packs.ini"
        lines = (original_scenery / ini.name).read_text().splitlines(keepends=True)
        ini.write_text("".join(lines))
        stale = []
        for line in lines:
            if line.startswith("SCENERY_PACK Custom Scenery/"):
                pack = real_root / line.removeprefix("SCENERY_PACK ").strip()
                if not pack.exists() and not pack.is_symlink() and pack.parent.is_dir():
                    stale.append(line)
        if stale:
            result = subprocess.run([str(driver), str(isolated),
                str(directory / "BetterPushback.xpl"), "normal", "sample"],
                text=True, stdout=subprocess.PIPE, timeout=330)
            print(result.stdout, end="", flush=True)
            assert result.returncode != 0 and "scenery pack unavailable" in result.stdout
            print("Confirmed stale INI entries omitted only from temporary fixture:",
                  "".join(stale), end="", flush=True)
            ini.write_text("".join(line for line in lines if line not in stale))
        actual = isolated / "Output/caches/BetterPushbackAirports.v2.cache/catalog.bpb"
        for outcome in ("built", "HIT"):
            result = subprocess.run([str(driver), str(isolated),
                str(directory / "BetterPushback.xpl"), "normal", "sample"],
                text=True, stdout=subprocess.PIPE, timeout=330)
            output = result.stdout
            print(output, end="", flush=True)
            result.check_returncode()
            assert outcome in output
            if outcome == "built":
                stamp = (actual.stat().st_ino, actual.stat().st_mtime_ns)
            else:
                assert stamp == (actual.stat().st_ino, actual.stat().st_mtime_ns)
        print("Read-only real scenery sources: isolated cold and warm cache smoke passed")
