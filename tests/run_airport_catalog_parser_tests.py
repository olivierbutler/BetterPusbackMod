#!/usr/bin/env python3
"""B1 standalone tests; legacy cache and all fixture files are temporary."""
import argparse
import hashlib
import math
import os
from pathlib import Path
from p5_product_projection import reverse_p5
import platform
import re
import shutil
import struct
import subprocess
import tempfile

REPO = Path(__file__).resolve().parents[1]
PIN = "2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413"
BPB_PIN = "7e72c12"
HEADER = b"I\n1200 B1 fixture\n\n"


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def approach(id="09", gpa="-300"):
    fields = [""] * 38
    fields[4], fields[28] = "RW" + id, gpa
    return ("APPCH:" + ",".join(fields) + "\n").encode()


def rwy(lat, lon, *, id1="09", id2="27", surf=1, delta=.025, displ=0, extra=""):
    return (f"100 45 {surf} 0 0 0 0 0 {id1} {lat:.10f} {lon:.10f} {displ} 0 0 0 0 0 "
            f"{id2} {lat:.10f} {lon+delta:.10f} 0 0 {extra}\n").encode()


def airport(id, lat, lon, body=b"", *, row=None, elev="100.5"):
    return (f"1 {elev} 0 0 {id} Test\n".encode() +
            (row if row is not None else rwy(lat, lon)) +
            f"1302 datum_lat {lat}\n1302 datum_lon {lon}\n".encode() + body)


def setup(root, custom, default):
    custom_apt = write(root / "Custom Scenery/Custom/Earth nav data/apt.dat", custom)
    default_apt = write(root / "Global Scenery/Global Airports/Earth nav data/apt.dat", default)
    write(root / "Custom Scenery/scenery_packs.ini", b"I\n1000 Version\nSCENERY\nSCENERY_PACK Custom Scenery/Custom/\n")
    write(root / "Resources/default data/earth_nav.dat", b"I\n1200 Version - data cycle 2601, synthetic\n")
    custom_cifp = root / "Custom Data/CIFP"
    default_cifp = root / "Resources/default data/CIFP"
    custom_cifp.mkdir(parents=True)
    default_cifp.mkdir(parents=True)
    return [custom_apt, default_apt], custom_cifp, default_cifp


def synthetic(root):
    # Boundary relink suppresses the later source tile, including NEIGH.
    ramps = (b"1300 40.9999997 -100.0000005 359.999 gate all Alpha   Beta\n"
             b"1300 40.8 -100 0 gate all Alpha Beta\n"
             b"1300 40.9999997 -100.0000005 -360 misc all alpha Beta\n"
             b"1300 41 -100 -0 hangar all 123456789012345678901234567890\n"
             b"1300 40.9 -100 20 gate all 123456789012345678901234567890 suffix\n"
             b"1300 91 0 0 tie-down all InvalidFirst\n"
             b"1300 41 -100 10 tie-down all InvalidFirst\n"
             b"1300 41 -100 360 gate all Tab\tname\n"
             b"15 41 -100 0 Old Style\n1301 0 0 ignored\n")
    custom = HEADER + airport("boundary", 40.9999997, -100, ramps + b"1302 icao_code KAAA\n")
    custom += airport("NEIGH", 41.0001, -100, b"1302 icao_code KAAA\n")
    custom += airport("DUP", 38, -100, row=rwy(38, -100, surf=3))
    custom += airport("NOIFR", 39, -100)
    custom += airport("VGSI", 0, 0, b"21 0 0.0007 1 90 10 09\n")
    custom += airport("RESTORE", 0, 1, b"21 0 1.0007 1 90 10 09\n")
    custom += airport("TCH", 0, 2, b"21 0 2.01045 1 90 3 09\n")
    custom += airport("MULTI", 0, 3, b"21 0 3.0007 1 90 10 09\n" +
                      rwy(0, 3, id1="08", id2="26"))
    custom += airport("REPARSE", 0, 4, row=rwy(0, 4, extra="GPA1:0 GPA2:0 TCH1:199.6 TCH2:50 TELEV1:100 TELEV2:100"))
    custom += airport("TCHFIX", 0, 4.1, row=rwy(0, 4.1, extra="GPA1:0 GPA2:0 TCH1:199.6 TCH2:50 TELEV1:100 TELEV2:100"))
    custom += airport("SHORT", 0, 5, row=rwy(0, 5, delta=.00008984))
    custom += airport("ELEV", 0, 6, row=rwy(0, 6, delta=.00008, extra="GPA1:0 GPA2:0 TCH1:50 TCH2:50 TELEV1:0 TELEV2:20"))
    custom += airport("FUZZY", 0, 7, b"21 0.0001 7.0007 2 90 10 unknown\n")
    # Second parallel, more negative signed lateral distance wins rather
    # than physically closest. Only the invalidated end is restored by CIFP.
    custom += airport("SIGNED", 0, 8, rwy(-.0003, 8, id1="09L", id2="27R") +
                      b"21 0.0001 8.0007 2 90 10 unknown\n", row=rwy(0, 8,
                      extra="GPA1:0 GPA2:0 TCH1:199.6 TCH2:50 TELEV1:100 TELEV2:100"))
    # A duplicate runway (same or reverse pair) does not replace first.
    custom += airport("RWDUP", 0, 9, rwy(0, 9, id1="27", id2="09",
                      extra="GPA1:0 GPA2:0 TCH1:199.8 TCH2:50 TELEV1:100 TELEV2:100"))
    # APT first load before any runways: later datum changes must not
    # re-center VGSI geometry. A separate displacement fixture.
    custom += (b"1 100 0 0 FREEZE Test\n1302 datum_lat 0\n1302 datum_lon 10\n21 0 10 4 90 3 09\n" +
               rwy(0, 10, displ=100) + b"1302 datum_lon 10.1\n21 0 10.0007 1 90 10 09\n")
    custom += airport("DATUM", -0.0000001, -0.0000005, elev="-0.5")
    custom += b"1 12 0 0 ORDER Test\n1302 datum_lat 50\n" + rwy(10, 10, id1="9", id2="27T") + b"1302 datum_lon 11\n"
    custom += airport("BADLAT", 30, 30, b"1302 datum_lat 91\n")
    custom += airport("BADLON", 30, 31, b"1302 datum_lon 181\n")
    custom += airport("EQUAL1", 31, 31) + airport("EQUAL2", 31, 31)
    custom += airport("DATELN", 70, 179.9999997, row=rwy(70, 179.96))
    custom += airport("POLAR", 89.999, 20, row=rwy(89.98, 20, delta=.5))
    custom += airport("ULPEDGE", 1.0001, 15)
    default = HEADER + airport("DUP", 38.01, -100, b"1300 38.01 -100 0 gate all default\n")
    default += airport("BOUNDARY", 40.8, -100, b"1300 40.8 -100 90 gate all not merged\n")
    default += airport("NOIFR", 39.01, -100)
    paths, c, d = setup(root, custom + b"99\n", default + b"99\n")
    for id in ("BOUNDAR", "NEIGH", "DUP", "NOIFR", "VGSI", "RESTORE", "TCH", "MULTI", "REPARSE", "TCHFIX", "SHORT", "ELEV", "FUZZY", "SIGNED", "RWDUP", "FREEZE", "DATUM", "ORDER", "BADLAT", "BADLON", "EQUAL1", "EQUAL2", "DATELN", "POLAR", "ULPEDGE"):
        # A non-RW fix must still count as APPCH, without overriding VGSI.
        contents = approach("09", "-300") if id == "RESTORE" else approach("99")
        if id == "ELEV": contents += b"RWY:RW27,0,0,0,0,0,0,50\n"
        if id == "TCHFIX": contents += b"RWY:RW09,0,0,100,0,0,0,199\n"
        write(d / (id + ".dat"), contents)
    write(c / "noifr.dat", b"SID:custom without APPCH\n")
    return paths, c, d, [(41, -100), (40.98, -100), (31, 31), (70, 179.999), (70, -179.999), (89.99, 20), (0, 0), (1, 15), (math.nextafter(1., 0.), 15), (12, 12)]


def extract(path, idents):
    """Copy only the requested source blocks; no real source in the repo."""
    result = bytearray()
    active = False
    with path.open("rb") as file:
        before = os.fstat(file.fileno())
        for i, line in enumerate(file):
            if i < 2:
                result.extend(line)
                continue
            stripped = line.strip()
            if stripped.startswith((b"1 ", b"16 ", b"17 ")):
                fields = stripped.split()
                active = len(fields) >= 5 and fields[0] == b"1" and fields[4].upper() in idents
            if active:
                result.extend(line)
        after = os.fstat(file.fileno())
    assert metadata(before) == metadata(after) == metadata(path.stat()), f"source changed during fixture extraction: {path}"
    return bytes(result) + b"\n99\n"


def metadata(st):
    return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns


def actual(root, xp):
    default = xp / "Global Scenery/Global Airports/Earth nav data/apt.dat"
    ids = {x.encode() for x in ("BGTL", "BGGH", "CYLW", "PHLI", "KSEA", "EFOU")}
    local_custom = xp / "Custom Scenery/a_EFOU - Oulu/Earth nav data/apt.dat"
    custom = extract(local_custom, ids) if local_custom.is_file() else HEADER
    paths, c, d = setup(root, custom, extract(default, ids))
    for target, source in ((c, xp / "Custom Data/CIFP"), (d, xp / "Resources/default data/CIFP")):
        for file in source.iterdir():
            if file.suffix == ".dat" and file.stem.upper().encode() in ids:
                before = metadata(file.stat())
                shutil.copyfile(file, target / file.name)
                assert before == metadata(file.stat()), f"source changed during fixture extraction: {file}"
    return paths, c, d, [(67, -50.7), (76.53, -68.7), (64.19, -51.68), (49.96, -119.38), (21.97, -159.34), (47.44, -122.3), (64.93, 25.35)]


def selected(c, d):
    files = {}
    for directory in (c, d):
        for file in directory.iterdir():
            if file.suffix == ".dat":
                files.setdefault(file.stem.upper(), file)
    return files


def records(data):
    result = {}
    tile = None
    for line in data.split(b"\n"):
        if line.startswith(b"T\t"):
            tile = tuple(map(int, line.split(b"\t")[1:]))
        elif line.startswith(b"A\t"):
            _, ident, icao, x, y, z = line.split(b"\t")
            assert ident not in result, ident
            result[ident] = [tile, icao, tuple(float.fromhex(v.decode()) for v in (x, y, z)), []]
        elif line.startswith(b"R\t"):
            name, x, y, h, gate_hash = line[2:].rsplit(b"\t", 4)
            result[ident][3].append((name, tuple(float.fromhex(v.decode()) for v in (x, y, h)), int(gate_hash, 16)))
    return result


def exact(record):
    tile, icao, geo, ramps = record
    return tile, icao, struct.pack("ddd", *geo), [(name, struct.pack("ddd", *pose), gate_hash) for name, pose, gate_hash in ramps]


def differential(binary, oracle, root, fixture):
    paths, c, d, queries = fixture
    files = selected(c, d)
    args = [str(binary), *map(str, paths), "--facts"]
    for ident, file in sorted(files.items()):
        args += [ident, str(file)]
    query_input = "".join(f"Q {a!r} {b!r}\n" for a, b in queries).encode()
    new_output = subprocess.check_output(args, input=query_input).split(b"Q\t")
    new = records(new_output[0])
    cache = root / "oracle-cache"
    oracle_args = [str(oracle), str(root), str(cache)]
    subprocess.run(oracle_args, input=b"", check=True)
    tiles = sorted((int(p.name[:3]), int(p.name[3:])) for p in cache.rglob("*") if re.fullmatch(r"[+-]\d{2}[+-]\d{3}", p.name) and p.is_file())
    data = subprocess.check_output(oracle_args, input="".join(f"T {a} {b}\n" for a, b in tiles).encode())
    old = records(data)
    assert new.keys() == old.keys(), ("eligibility", sorted(new.keys() - old.keys()), sorted(old.keys() - new.keys()))
    for ident in new:
        assert exact(new[ident]) == exact(old[ident]), (ident, new[ident], old[ident])
    old_output = subprocess.check_output(oracle_args, input=query_input).split(b"Q\t")
    assert len(new_output) == len(old_output) == len(queries) + 1
    hits = []
    mismatches = []
    for pos, actual, expected in zip(queries, new_output[1:], old_output[1:]):
        current, legacy = records(actual), records(expected)
        if list(current) != list(legacy):
            mismatches.append(("production query order", pos, list(current), list(legacy)))
            continue
        for ident in current:
            assert exact(current[ident]) == exact(legacy[ident]), ("production query payload", pos, ident)
        hits.append(list(current))
    print(f"{root.name}: {len(new)} eligible airports, {sum(len(a[3]) for a in new.values())} ramps, {len(hits)}/{len(queries)} production queries equal; inventory binary doubles and gate hashes equal", flush=True)
    print("  inventory:", ", ".join(f"{id.decode()} ({len(a[3])} ramps)" for id, a in sorted(new.items())))
    for file in [*paths, *sorted(c.iterdir()), *sorted(d.iterdir())]:
        print(f"  SHA256 {sha(file)} {file.relative_to(root)}")
    assert not mismatches, mismatches
    return new, hits


def hash_source(source):
    start = source.index("static uint32_t\nhash_string(")
    end = source.index("static uint32_t\naircraft_identity_hash(", start)
    return source[start:end]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--legacy-dir", type=Path, default=os.environ.get("BPB_TEST_LIBACFUTILS"))
    ap.add_argument("--real-root", type=Path, help="optional local XP12 source fixture, read only")
    ap.add_argument("--sanitize", action="store_true")
    options = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="bpb-b1-parser-") as temp:
        work = Path(temp)
        binary = work / "parser"
        cxx = os.environ.get("CXX", "c++")
        print(platform.platform(), platform.machine(), flush=True)
        subprocess.run([cxx, "--version"], check=True)
        src = REPO / "src/airport_catalog"
        tests = REPO / "tests"
        flags = ["-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror", "-ffp-contract=off"]
        if options.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([cxx, *flags, str(tests / "airport_catalog_parser_test.cpp"), str(src / "apt_parser.cpp"), str(src / "cifp_facts.cpp"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        assert subprocess.run([str(binary), str(work), "--facts"], capture_output=True).returncode != 0
        mac = platform.system() == "Darwin"
        cc = os.environ.get("CC", "cc")
        common = ["-D_GNU_SOURCE", f"-DAPL={int(mac)}", "-DIBM=0", f"-DLIN={int(not mac)}", f"-I{REPO / 'src'}", f"-I{work}"]
        # Compile the exact production gate hash, not a Python transcription,
        # and verify it remains byte-identical to the reviewed BPB baseline.
        gate_source = (REPO / "src/gate_route_cache.c").read_text()
        gate = hash_source(gate_source)
        baseline = subprocess.check_output(["git", "-C", str(REPO), "show", f"{BPB_PIN}:src/gate_route_cache.c"], text=True)
        assert hash_source(reverse_p5("gate_route_cache.c", gate_source)) == hash_source(baseline), "production gate identity hash changed"
        (work / "airport_catalog_parser_hash.inc").write_text(gate)
        print(f"Production adapter SHA256 {sha(REPO / 'src/airport_catalog.cpp')}; gate hash source SHA256 {sha(work / 'airport_catalog_parser_hash.inc')}", flush=True)
        hash_obj = work / "hash.o"
        cflags = [f for f in flags if f != "-std=c++11"]
        subprocess.run([cc, "-std=gnu11", *cflags, *common, "-c", str(tests / "airport_catalog_parser_hash.c"), "-o", str(hash_obj)], check=True)
        support_objs = []
        for module in ("geom", "math_support", "log"):
            obj = work / (module + ".o")
            subprocess.run([cc, "-std=gnu11", *cflags, *common, "-DDEBUG",
                "-Wno-deprecated-declarations",
                "-c", str(REPO / "src/support" / (module + ".c")), "-o", str(obj)], check=True)
            support_objs.append(str(obj))
        adapter = work / "parser-with-adapter"
        subprocess.run([cxx, *flags, *common, "-DBPB_TEST_ADAPTER", str(tests / "airport_catalog_parser_test.cpp"), str(src / "apt_parser.cpp"), str(src / "cifp_facts.cpp"), str(REPO / "src/airport_catalog.cpp"), str(hash_obj), *support_objs, "-lm", "-o", str(adapter)], check=True)
        root = work / "synthetic"
        fixture = synthetic(root)
        if not options.legacy_dir:
            paths, c, d, queries = fixture
            args = [str(adapter), *map(str, paths), "--facts"]
            for ident, file in sorted(selected(c, d).items()):
                args += [ident, str(file)]
            query_input = "".join(f"Q {a!r} {b!r}\n" for a, b in queries).encode()
            output = subprocess.check_output(args, input=query_input).split(b"Q\t")
            new = records(output[0])
            hits = [list(records(part)) for part in output[1:]]
            assert len(hits) == len(queries)
            assert b"VGSI" not in new and b"RESTORE" in new and b"MULTI" in new
            assert b"NOIFR" not in new and b"NEIGH" in new and b"REPARSE" not in new and b"ELEV" not in new
            assert b"TCH" not in new and b"FUZZY" not in new and b"TCHFIX" in new and b"FREEZE" in new and b"RWDUP" in new and b"SIGNED" not in new
            assert b"BOUNDAR" in new and b"DUP" in new and b"BADLAT" not in new
            assert b"NEIGH" not in hits[0] and b"BOUNDAR" in hits[0]
            assert hits[2] == [b"EQUAL1", b"EQUAL2"] and not hits[4] and not hits[-1]
            assert hits[7] == [b"ULPEDGE"] and not hits[8]
            print("Production adapter synthetic inventory and queries passed; legacy differential not requested")
            return
        library = options.legacy_dir.resolve()
        assert subprocess.check_output(["git", "-C", str(library), "rev-parse", "HEAD"], text=True).strip() == PIN
        archive = library / "qmake" / ("mac64" if mac else "lin64") / "libacfutils.a"
        iconv = library / "libiconv" / ("libiconv-mac-64" if mac else "libiconv-linux-64") / "lib/libiconv.a"
        assert archive.is_file() and iconv.is_file()
        print(f"Legacy pin {PIN}; archive SHA256 {sha(archive)}; airportdb.c SHA256 {sha(library / 'src/airportdb.c')}", flush=True)
        oracle = work / "oracle"
        libs = [str(archive), str(iconv), "-lcurl" if mac else "-l:libcurl.so.4", "-lz", "-lm", "-pthread"]
        oracle_flags = [f for f in cflags if f.startswith("-fsanitize=")]
        subprocess.run([cc, "-std=gnu11", *oracle_flags, *common, "-D_LACF_WITHOUT_XPLM",
            f"-I{library / 'src'}", str(tests / "airport_catalog_parser_oracle.c"),
            str(hash_obj), *libs, "-o", str(oracle)], check=True)
        failure = None
        try:
            new, hits = differential(adapter, oracle, root, fixture)
            assert b"VGSI" not in new and b"RESTORE" in new and b"MULTI" in new
            assert b"NOIFR" not in new and b"NEIGH" in new and b"REPARSE" not in new and b"ELEV" not in new
            assert b"TCH" not in new and b"FUZZY" not in new and b"TCHFIX" in new and b"FREEZE" in new and b"RWDUP" in new and b"SIGNED" not in new
            assert b"BOUNDAR" in new and b"DUP" in new and b"BADLAT" not in new
            assert b"NEIGH" not in hits[0] and b"BOUNDAR" in hits[0]
            assert hits[2] == [b"EQUAL1", b"EQUAL2"] and not hits[4] and not hits[-1]
            assert hits[7] == [b"ULPEDGE"] and not hits[8]
        except AssertionError as exc:
            failure = exc
            print(f"Synthetic differential FAILED: {exc}", flush=True)
        if options.real_root:
            root = work / "actual"
            differential(adapter, oracle, root, actual(root, options.real_root.resolve()))
        if failure is not None:
            raise failure


if __name__ == "__main__":
    main()
