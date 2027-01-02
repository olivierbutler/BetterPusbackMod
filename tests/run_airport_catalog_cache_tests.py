#!/usr/bin/env python3
"""Standalone B2 disk/input-plan regression runner; all fixture writes are temporary."""
import argparse
from contextlib import contextmanager
import errno
import os
from pathlib import Path
import re
import shlex
import stat
import struct
import subprocess
import tempfile
import threading
import queue

REPO = Path(__file__).resolve().parents[1]
SRC = REPO / "src/airport_catalog"


def build(directory, cxx):
    flags = ["-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror"]
    flags += shlex.split(os.environ.get("CACHE_TEST_CXXFLAGS", ""))
    objects = []
    for name in ("apt_parser", "cifp_facts"):
        obj = directory / (name + ".o")
        symbol = "parse_apt" if name == "apt_parser" else "parse_cifp"
        subprocess.run(cxx + flags + [f"-D{symbol}=test_real_{symbol}", "-c",
                       str(SRC / (name + ".cpp")), "-o", str(obj)], check=True)
        objects.append(str(obj))
    exe = directory / "cache_driver.exe"
    subprocess.run(cxx + flags + [str(SRC / (name + ".cpp"))
                   for name in ("cache_store", "source_io", "input_plan")] +
                   [str(REPO / "tests/airport_catalog_cache_driver.cpp")] +
                   objects + ["-o", str(exe)] +
                   shlex.split(os.environ.get("CACHE_TEST_LDFLAGS", "")), check=True)
    return exe


def put(path, content):
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(content, str):
        content = content.encode()
    path.write_bytes(content)


def apt(*entries):
    return "I\n1200 test\n" + "".join(
        f"1 100 0 0 {ident} Test\n"
        "100 45 1 0 0 0 0 0 09 40 -100 0 0 0 0 0 0 27 40 -99.99 0 0\n"
        f"1300 40 -100 90 gate all {name}\n"
        for ident, name in entries) + "99\n"


def checksum(data):
    h = 14695981039346656037
    for c in b"BPBAPT01 envelope\0" + data:
        h = ((h ^ c) * 1099511628211) & ((1 << 64) - 1)
    return struct.pack("<Q", h)


def windows_cache_access_tests(exe, base):
    def transaction(root, operation, target=""):
        proc = subprocess.run([str(exe), "cache-files", operation, target],
                              input=root.as_posix() + "\n", text=True, encoding="utf-8",
                              capture_output=True, timeout=30)
        assert proc.returncode == 0, (operation, target, proc.returncode, proc.stdout, proc.stderr)

    # A user SID deny alone cannot override the owner's implicit READ_CONTROL.
    # Keep WRITE_DAC available for /restore, without inheriting either ACE.
    @contextmanager
    def deny_read_control(path):
        owner = "*S-1-3-4"
        saved = base / (path.name + ".acl")

        def acl(*args):
            subprocess.run(["icacls", *args], cwd=path.parent, check=True,
                           stdout=subprocess.DEVNULL, timeout=30)

        acl(path.name, "/save", str(saved))
        try:
            acl(path.name, "/grant", f"{owner}:(WDAC)")
            acl(path.name, "/deny", f"{owner}:(RC)")
            yield
        finally:
            acl(".", "/restore", str(saved))

    for shared in ("Output", "Output/caches"):
        root = base / ("XP shared " + Path(shared).name)
        (root / shared).mkdir(parents=True)
        with deny_read_control(root / shared):
            transaction(root, "seed", shared)
            transaction(root, "reload", shared)
        transaction(root, "reload")

    root = base / "XP private"
    root.mkdir()
    transaction(root, "stale-root")
    assert not (root / "Output").exists()
    transaction(root, "seed")
    private = root / "Output/caches/BetterPushbackAirports.v2.cache"
    for path in (private, private / "writer.lock", private / "catalog.bpb"):
        with deny_read_control(path):
            transaction(root, "reload", path.relative_to(root).as_posix())
        transaction(root, "reload")
    root = base / "XP junction"
    output = root / "Output"
    output.mkdir(parents=True)
    destination = output / "destination"
    destination.mkdir()
    subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", "caches", "destination"],
                   cwd=output, check=True, stdout=subprocess.DEVNULL, timeout=30)
    try:
        transaction(root, "reparse", "Output/caches")
        assert not any(destination.iterdir())
    finally:
        (output / "caches").rmdir()
    print("Windows cache root identity, denied READ_CONTROL and junction fixtures passed")


def run_tests(exe, base):
    root = base / "XP test"
    scenery = root / "Custom Scenery"
    ini = scenery / "scenery_packs.ini"
    custom = scenery / "Custom Test/Earth nav data/apt.dat"
    second = scenery / "Second/Earth nav data/apt.dat"
    default = root / "Global Scenery/Global Airports/Earth nav data/apt.dat"
    xp11 = root / "Resources/default scenery/default apt dat/Earth nav data/apt.dat"
    nav = root / "Resources/default data"
    cifp = nav / "CIFP"
    override = root / "Custom Data/CIFP/KAAA.dat"
    legacy = root / "Output/caches/BetterPushbackAirports.cache"
    own = root / "Output/caches/BetterPushbackAirports.v2.cache"
    catalog = own / "catalog.bpb"
    guard = nav / "earth_nav.dat"
    put(default, apt(("KAAA", "Default"), ("KBBB", "B"), ("KCCC", "C")))
    put(custom, apt(("KAAA", "Custom")))
    put(second, apt(("KAAA", "Second")))
    put(cifp / "KAAA.dat", "APPCH:\n")
    put(cifp / "KBBB.dat", "APPCH:\n")
    put(guard, "I\n1200 Version - data cycle 2612, build 1\n")
    put(legacy / "settings.conf", "ifr_only = true\nnormalize_gate_names = false\n")
    put(legacy / "unchanged", b"legacy contents")
    (scenery / "Mesh").mkdir()
    (scenery / "Disabled").mkdir()
    custom_line = "SCENERY_PACK Custom Scenery/Custom Test/\n"
    mesh_line = "SCENERY_PACK Custom Scenery/Mesh/\n"
    disabled_line = "SCENERY_PACK_DISABLED Custom Scenery/Disabled/\n"
    marker = "SCENERY_PACK *GLOBAL_AIRPORTS*\n"
    put(ini, "I\r\n1000 Version\r\n" + marker + custom_line + mesh_line + disabled_line)
    original_legacy = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in legacy.iterdir()}

    def invoke(mode="normal", force=False, at=root, result=0, cwd=None):
        proc = subprocess.run([str(exe), mode, "force" if force else "normal"],
                              cwd=cwd, input=str(at) + "\n", text=True, capture_output=True,
                              encoding="utf-8", timeout=30)
        assert proc.returncode == result, (proc.returncode, proc.stdout, proc.stderr)
        return proc.stdout

    def expect(out, outcome, reads, air=None):
        result = next(line.split() for line in out.splitlines()
                      if line.startswith(("MISS ", "HIT ")))
        assert result[0] == outcome and tuple(map(int, result[3:5])) == reads, out
        if air is not None:
            assert int(result[5]) == air, out
        return result[1:3]

    def snapshot():
        s = catalog.stat()
        return catalog.read_bytes(), s.st_mtime_ns, s.st_ino

    def paused(mode, force=False, at=root):
        p = subprocess.Popen([str(exe), mode, "force" if force else "normal"],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, text=True, encoding="utf-8")
        p.stdin.write(str(at) + "\n")
        p.stdin.flush()
        output = queue.Queue()
        def wait_marker():
            lines = []
            for line in p.stdout:
                lines.append(line)
                if line.startswith("PAUSED "):
                    output.put(("".join(lines), True))
                    return
            output.put(("".join(lines), False))
        thread = threading.Thread(target=wait_marker, daemon=True)
        thread.start()
        try:
            lines, found = output.get(timeout=30)
            assert found, lines
        except Exception:
            p.kill()
            p.wait(timeout=30)
            raise
        thread.join(timeout=1)
        return p, lines

    def resume(p, code, command="continue"):
        out, err = p.communicate(command + "\n", timeout=30)
        assert p.returncode == code, (out, err, p.returncode)
        return out

    # Test differing UIDs on a disposable filesystem when privileged.
    # The driver also exercises the policy without chown on unprivileged hosts.
    if os.name == "posix" and os.geteuid() == 0:
        for parent in (root / "Output", own.parent):
            parent.chmod(0o755)
            os.chown(parent, 12345, -1)
            assert parent.stat().st_uid != os.geteuid()
    if os.name == "posix":
        parents = (root / "Output", own.parent)
        original_modes = [stat.S_IMODE(path.stat().st_mode) for path in parents]
        try:
            parents[0].chmod(0o775)
            parents[1].chmod(0o777)
            out = invoke()
        finally:
            for path, mode in zip(parents, original_modes):
                path.chmod(mode)
    else:
        out = invoke()
    first = expect(out, "MISS", (2, 2), 2)
    assert "AIRPORT KAAA:Custom;" in out and "PUBLISHED" in out
    committed = snapshot()
    warm = invoke()
    assert expect(warm, "HIT", (0, 0), 2) == first and snapshot() == committed
    assert warm.count("CIFP: inspecting default candidates") == 1
    assert "P2: revalidate" not in warm
    assert out.count("P2: revalidate") == 1
    if os.name == "posix":
        if os.geteuid() == 0:
            expect(invoke(force=True), "MISS", (2, 2), 2)
            committed = snapshot()
            for path in (own, own / "writer.lock", catalog):
                os.chown(path, 12345, -1)
                try:
                    assert expect(invoke(), "HIT", (0, 0), 2) == first
                finally:
                    os.chown(path, os.geteuid(), -1)
                assert snapshot() == committed
            p, _ = paused("grant", force=True)
            os.chown(own, 12345, -1)
            try:
                assert "PUBLISHED" in resume(p, 0)
                assert expect(invoke(), "HIT", (0, 0), 2) == first
            finally:
                os.chown(own, os.geteuid(), -1)
            committed = snapshot()
            print("POSIX foreign UID cold, warm, forced rebuild and publication passed")
        for path, mode in ((root / "Output", 0o775), (own.parent, 0o777), (own, 0o775)):
            original = stat.S_IMODE(path.stat().st_mode)
            path.chmod(mode)
            try:
                assert expect(invoke(), "HIT", (0, 0), 2) == first
                assert snapshot() == committed
                if path == own:
                    rebuilt = invoke(force=True)
                    assert expect(rebuilt, "MISS", (2, 2), 2) == first
                    assert "PUBLISHED" in rebuilt
                    committed = snapshot()
            finally:
                path.chmod(original)
        p, _ = paused("grant", force=True)
        previous = stat.S_IMODE(own.parent.stat().st_mode)
        own.parent.chmod(0o775)
        try:
            assert "PUBLISHED" in resume(p, 0)
            assert expect(invoke(), "HIT", (0, 0), 2) == first
        finally:
            own.parent.chmod(previous)
        committed = snapshot()
        if os.geteuid() != 0:
            previous = stat.S_IMODE(own.stat().st_mode)
            denied = str(own.resolve())
            own.chmod(0o000)
            try:
                assert "open cache directory: " + denied + ": " + os.strerror(errno.EACCES) in invoke(result=2)
            finally:
                own.chmod(previous)
            assert snapshot() == committed
        assert not list(own.glob("catalog.tmp.*"))
        link = base / "hardlink"
        os.link(catalog, link)
        try:
            assert "unsafe cache hardlink: " + str(catalog.resolve()) in invoke(result=2)
            assert snapshot() == committed
        finally:
            link.unlink()
        shared = own.parent
        moved = shared.with_name("moved-caches")
        shared.rename(moved)
        try:
            shared.symlink_to(moved, target_is_directory=True)
            assert "open cache directory: " + str(moved.parent.resolve() / "caches") in invoke(result=2)
            assert snapshot() == committed
        finally:
            if shared.is_symlink():
                shared.unlink()
            moved.rename(shared)
        expect(invoke(), "HIT", (0, 0), 2)
        print("POSIX shared directory access, symlink and hardlink checks passed")
    # Model the Windows SMB ChangeTime-only event using actual file metadata.
    # The checked cache must not be rewritten or parse any source again.
    changed_metadata = [custom, guard, cifp / "KAAA.dat", cifp / "KBBB.dat"]
    old_modes = {p: stat.S_IMODE(p.stat().st_mode) for p in changed_metadata}
    old_content = {p: (p.stat().st_size, p.stat().st_mtime_ns) for p in changed_metadata}
    def change_token(path):
        return subprocess.check_output([str(exe), "change-token"],
            input=path.as_posix() + "\n", text=True, encoding="utf-8", timeout=30)
    old_tokens = {p: change_token(p) for p in changed_metadata}
    try:
        for path, mode in old_modes.items():
            path.chmod(mode & ~stat.S_IWUSR)
        assert all(change_token(p) != old_tokens[p] for p in changed_metadata)
        assert all((p.stat().st_size, p.stat().st_mtime_ns) == old_content[p]
                   for p in changed_metadata)
        assert expect(invoke(), "HIT", (0, 0), 2) == first
        assert snapshot() == committed
    finally:
        for path, mode in old_modes.items():
            path.chmod(mode)
    assert expect(invoke(), "HIT", (0, 0), 2) == first
    assert snapshot() == committed
    if os.name != "nt":
        # A cache reuse comparison must not weaken the MISS transaction's
        # strict source validation immediately before publication.
        p, _ = paused("p2", force=True)
        mode = stat.S_IMODE(custom.stat().st_mode)
        try:
            custom.chmod(mode & ~stat.S_IWUSR)
            assert "RETRY: APT source plan changed" in resume(p, 3)
            assert snapshot() == committed
        finally:
            custom.chmod(mode)
        assert expect(invoke(), "HIT", (0, 0), 2) == first
        assert snapshot() == committed
    print("ChangeTime-only reuse and strict MISS validation passed")
    p, out = paused("done")
    expect(out, "HIT", (0, 0), 2)
    assert "BUSY:" in invoke(result=2)
    resume(p, 0)
    assert snapshot() == committed
    assert "authorization lost" in invoke("deny-auth", result=3)
    assert "missing publication authorization" in invoke("no-auth", result=3)
    assert snapshot() == committed
    put(ini, mesh_line + disabled_line + custom_line + marker)
    put(scenery / "Disabled/Earth nav data/apt.dat", apt(("KDDD", "Disabled")))
    put(cifp / "UNRELATED.dat", "APPCH:\n")
    assert expect(invoke(), "HIT", (0, 0)) == first and snapshot() == committed
    if os.name != "nt":
        alias = base / "root-alias"
        alias.symlink_to(root, target_is_directory=True)
        assert expect(invoke(at=alias), "HIT", (0, 0)) == first
        (scenery / "Alias").symlink_to(custom.parent.parent, target_is_directory=True)
        put(ini, custom_line + "SCENERY_PACK Custom Scenery/Alias/\n" + marker)
        assert expect(invoke(), "HIT", (0, 0)) == first
    absolute = base / "outside scenery"
    put(absolute / "Earth nav data/apt.dat", apt(("KAAA", "Outside")))
    put(ini, f"SCENERY_PACK {absolute.as_posix()}/\n" + custom_line + marker)
    out = invoke()
    assert "absolute-airport-source-unsupported" in out and expect(out, "HIT", (0, 0)) == first
    if os.name == "nt":
        put(ini, f"SCENERY_PACK //?/{absolute.as_posix()}/\n" + custom_line + marker)
        out = invoke()
        assert "absolute-airport-source-unsupported" in out and expect(out, "HIT", (0, 0)) == first
        # Windows normalizes the entire legacy path before opening it. The
        # intermediate folder need not be listable to reach the actual pack.
        rooted = absolute.as_posix()[2:]
        parent = root / rooted.lstrip("/").rsplit("/", 1)[0]
        legacy_apt = parent / absolute.name / "Earth nav data/apt.dat"
        put(legacy_apt, apt(("KAAA", "Legacy")))
        put(ini, f"SCENERY_PACK {rooted.rsplit('/', 1)[0]}/missing/../{absolute.name}/\n" +
            custom_line + marker)
        sid = re.search(rb"S-1-[0-9-]+", subprocess.check_output(
            ["whoami", "/user", "/fo", "csv", "/nh"])).group().decode("ascii")
        try:
            subprocess.run(["icacls", str(parent), "/deny", f"*{sid}:(RD)"],
                           check=True, stdout=subprocess.DEVNULL)
            assert "AIRPORT KAAA:Legacy;" in invoke(cwd=base)
        finally:
            subprocess.run(["icacls", str(parent), "/remove:d", f"*{sid}"],
                           check=True, stdout=subprocess.DEVNULL)
        target = parent.with_name("Legacy target")
        parent.rename(target)
        subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", parent.name, target.name],
                       cwd=parent.parent, check=True, stdout=subprocess.DEVNULL)
        try:
            subprocess.run(["icacls", str(parent), "/L", "/deny", f"*{sid}:(RD)"],
                           check=True, stdout=subprocess.DEVNULL)
            assert "AIRPORT KAAA:Legacy;" in invoke(cwd=base, force=True)
        finally:
            subprocess.run(["icacls", str(parent), "/L", "/remove:d", f"*{sid}"],
                           check=True, stdout=subprocess.DEVNULL)
            parent.rmdir()
        put(ini, custom_line + marker)
        first = expect(invoke(), "MISS", (2, 0))
        committed = snapshot()
    (base / "absolute mesh").mkdir()
    put(ini, f"SCENERY_PACK {(base / 'absolute mesh').as_posix()}/\n" + custom_line + marker)
    assert expect(invoke(), "HIT", (0, 0)) == first
    explicit_global = "SCENERY_PACK Global Scenery/Global Airports/\n"
    put(ini, custom_line + explicit_global)
    assert expect(invoke(), "HIT", (0, 0)) == first
    put(ini, explicit_global + custom_line)
    assert "priority unsupported" in invoke(result=2)
    unicode_pack = scenery / "Pack \u00e4\u6d77"
    unicode_pack.mkdir()
    put(ini, custom_line + "  SCENERY_PACK Custom Scenery/Pack \u00e4\u6d77/  \r\n" + marker)
    assert expect(invoke(), "HIT", (0, 0)) == first
    put(ini, custom_line + marker)

    # Startup can briefly expose the previous scenery list. Missing enabled
    # packs must request a retry, never allow an incomplete publication.
    before_missing = snapshot()
    put(ini, custom_line + "SCENERY_PACK Custom Scenery/Not yet present/\n" + marker)
    assert "RETRY: enabled scenery pack unavailable" in invoke(result=2)
    assert snapshot() == before_missing
    (scenery / "Not yet present").mkdir()
    assert expect(invoke(), "HIT", (0, 0)) == first
    put(ini, custom_line + f"SCENERY_PACK {(base / 'abs not yet present').as_posix()}/\n" + marker)
    assert "RETRY: absolute scenery pack unavailable" in invoke(result=2)
    assert snapshot() == before_missing
    # A missing child is not the same as a missing or unusable active package.
    pack = scenery / "Overlay"
    earth = pack / "Earth nav data"
    apt_file = earth / "apt.dat"
    line = "SCENERY_PACK Custom Scenery/Overlay/\n"
    put(ini, custom_line + line + marker)
    pack.mkdir()
    assert expect(invoke(), "HIT", (0, 0)) == first
    put(earth, "wrong type")
    invoke(result=2)
    earth.unlink()
    earth.mkdir()
    assert expect(invoke(), "HIT", (0, 0)) == first
    apt_file.mkdir()
    invoke(result=2)
    apt_file.rmdir()
    if os.name != "nt":
        apt_file.symlink_to(base / "missing apt")
        invoke(result=2)
        apt_file.unlink()
        earth.rmdir()
        earth.symlink_to(base / "missing earth", target_is_directory=True)
        invoke(result=2)
        earth.unlink()
        earth.mkdir()
        if os.geteuid() != 0:
            for directory in (pack, earth):
                directory.chmod(0)
                try:
                    invoke(result=2)
                finally:
                    directory.chmod(0o700)
    assert snapshot() == before_missing
    p, _ = paused("p2", force=True)
    pack.rename(scenery / "Moved")
    assert "unavailable" in resume(p, 3)
    assert snapshot() == before_missing and not list(own.glob("catalog.tmp.*"))
    put(ini, custom_line + line.replace("SCENERY_PACK ", "SCENERY_PACK_DISABLED ") + marker)
    assert expect(invoke(), "HIT", (0, 0)) == first
    put(ini, custom_line + marker)

    # Guard and unaffected CIFP ChangeTime differ from the committed snapshot;
    # changing the selected provider must parse only that one new source.
    put(override, "NO APPROACH\n")
    expect(invoke(), "MISS", (0, 1), 1)
    shadowed = snapshot()
    put(cifp / "KAAA.dat", "APPCH:\nshadowed by custom\n")
    expect(invoke(), "HIT", (0, 0), 1)
    assert snapshot() == shadowed
    override.unlink()
    expect(invoke(), "MISS", (0, 1), 2)
    put(cifp / "KCCC.dat", "APPCH:\n")
    expect(invoke(), "MISS", (0, 1), 3)
    put(custom, apt(("KAAA", "Changed")))
    out = invoke()
    expect(out, "MISS", (2, 0), 3)
    assert "AIRPORT KAAA:Changed;" in out
    put(ini, "SCENERY_PACK Custom Scenery/Second/\n" + custom_line + marker)
    out = invoke()
    expect(out, "MISS", (3, 0), 3)
    assert "AIRPORT KAAA:Second;" in out
    put(ini, custom_line + "SCENERY_PACK Custom Scenery/Second/\n" + marker)
    out = invoke()
    expect(out, "MISS", (3, 0), 3)
    assert "AIRPORT KAAA:Changed;" in out
    put(xp11, apt(("KAAA", "XP11"), ("KBBB", "XP11-B")))
    expect(invoke(), "MISS", (3, 0), 2)
    xp11.unlink()
    expect(invoke(), "MISS", (3, 1), 3)
    put(guard, "I\n1200 Version - data cycle 2701, build 2\n")
    expect(invoke(), "MISS", (0, 3), 3)
    put(guard, "I\nunknown\n")
    expect(invoke(), "MISS", (0, 3), 3)
    expect(invoke(), "MISS", (0, 3), 3)
    put(guard, "I\n1200 Version - data cycle 2701, build 2\n")
    expect(invoke(), "MISS", (0, 3), 3)
    expect(invoke(force=True), "MISS", (3, 3), 3)
    p, out = paused("done", force=True)
    expect(out, "MISS", (3, 3), 3)
    assert "PUBLISHED" in out and "BUSY:" in invoke(result=2)
    resume(p, 0)
    committed = snapshot()
    expect(invoke("cancel", force=True), "MISS", (3, 3), 3)
    assert snapshot() == committed and not list(own.glob("catalog.tmp.*"))

    # Real process contention, cancellation and before/after GRANT changes.
    p, out = paused("grant", force=True)
    expect(out, "MISS", (3, 3))
    assert "BUSY:" in invoke(result=2)
    assert snapshot() == committed
    resume(p, 0, "cancel")
    assert snapshot() == committed and not list(own.glob("catalog.tmp.*"))
    p, _ = paused("p0", force=True)
    put(custom, apt(("KAAA", "P0 changed")))
    assert "changed" in resume(p, 2)
    assert snapshot() == committed
    p, _ = paused("p2", force=True)
    put(cifp / "KBBB.dat", "APPCH:\nnew metadata\n")
    assert "RETRY:" in resume(p, 3)
    assert snapshot() == committed and not list(own.glob("catalog.tmp.*"))
    p, _ = paused("grant", force=True)
    put(cifp / "KAAA.dat", "APPCH:\nbefore grant\n")
    assert "RETRY:" in resume(p, 3)
    assert snapshot() == committed
    p, _ = paused("p2", force=True)
    put(custom, apt(("KAAA", "After grant")))
    assert "RETRY:" in resume(p, 3)
    assert snapshot() == committed
    p, _ = paused("mid-p2", force=True)
    put(custom, apt(("KAAA", "Mid P2 change")))
    assert "RETRY: APT source plan changed" in resume(p, 3)
    assert snapshot() == committed
    if os.name != "nt":
        other_root = base / "other-installation"
        other_root.mkdir()
        p, _ = paused("mid-p2", force=True, at=alias)
        alias.unlink()
        alias.symlink_to(other_root, target_is_directory=True)
        assert "RETRY: simulator root identity changed" in resume(p, 3)
        alias.unlink()
        alias.symlink_to(root, target_is_directory=True)
        assert snapshot() == committed
    p, _ = paused("before-commit", force=True)
    assert "authorization lost" in resume(p, 3, "cancel")
    assert snapshot() == committed
    p, _ = paused("grant", force=True)
    p.kill()
    p.communicate(timeout=30)
    assert snapshot() == committed and list(own.glob("catalog.tmp.*"))
    p, _ = paused("before-commit", force=True)
    p.kill()
    p.communicate(timeout=30)
    assert snapshot() == committed and list(own.glob("catalog.tmp.*"))
    expect(invoke(), "MISS", (3, 2), 3)
    assert not list(own.glob("catalog.tmp.*"))
    committed = snapshot()
    p, _ = paused("grant")
    put(cifp / "KCCC.dat", "APPCH:\nmutation on HIT\n")
    # A HIT accepts the checked snapshot; a following start detects the edit.
    assert "PUBLISHED" in resume(p, 0)
    assert snapshot() == committed
    expect(invoke(), "MISS", (0, 1), 3)

    # Case-sensitive suffix and per-directory enumeration order. The
    # competing variant may not be representable on case-insensitive hosts.
    variant = cifp / "kaaa.dat"
    if not variant.exists():
        put(variant, "NO APPROACH\n")
        first_candidate = next(name for name in os.listdir(cifp)
                               if name.lower() == "kaaa.dat")
        outcome = "MISS" if first_candidate == "kaaa.dat" else "HIT"
        expect(invoke(), outcome, (0, int(first_candidate == "kaaa.dat")),
               2 if first_candidate == "kaaa.dat" else 3)
        variant.unlink()
        expect(invoke(), outcome, (0, int(first_candidate == "kaaa.dat")), 3)
        put(cifp / "KCCC.DAT", "NO APPROACH\n")
    put(cifp / "KDDD.DAT", "APPCH:\n")
    expect(invoke(), "HIT", (0, 0), 3)

    # Inject a valid checksum over invalid framing/count/key, not just bit rot.
    for offset, value in ((8, 999), (24, 0), (32, 0xffffffff), (40, 0xffffffff),
                          (76, 0xffffffff)):
        good = catalog.read_bytes()
        broken = bytearray(good[:-8])
        struct.pack_into("<I", broken, offset, value)
        put(catalog, broken + checksum(broken))
        expect(invoke(), "MISS", (3, 3), 3)
    good = catalog.read_bytes()
    for broken in (good[:20], good + b"x", good[:-1] + bytes([good[-1] ^ 1])):
        put(catalog, broken)
        expect(invoke(), "MISS", (3, 3), 3)
    # Query references and completeness must be validated even if the
    # envelope checksum is correctly recomputed.
    good = catalog.read_bytes()
    query_at = 80 + sum(struct.unpack_from("<Q", good, i)[0] for i in (32, 44, 56))
    for offset in (query_at + 8, query_at + 36):  # airport ordinal / first ramp
        bad = bytearray(good[:-8])
        struct.pack_into("<I", bad, offset, 0xffffffff)
        put(catalog, bad + checksum(bad))
        expect(invoke(), "MISS", (3, 3), 3)
    bad = bytearray(good[:query_at])
    struct.pack_into("<Q", bad, 68, 4)
    struct.pack_into("<I", bad, 76, 0)
    bad += bytes(4)
    put(catalog, bad + checksum(bad))
    expect(invoke(), "MISS", (3, 3), 3)
    committed = snapshot()
    put(ini, custom_line + "SCENERY_PACK Custom Scenery/Offline/\n" + marker)
    assert "unavailable" in invoke(result=2) and snapshot() == committed
    put(ini, custom_line + "SCENERY_PACK Custom Scenery/Second/\n" + marker)
    if os.name != "nt":
        import resource
        import signal
        def limited_write():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (128, 128))
        limited = subprocess.run([str(exe), "normal", "force"],
                                 input=str(root) + "\n", text=True, capture_output=True,
                                 timeout=30, preexec_fn=limited_write)
        assert limited.returncode == 2 and "write cache candidate" in limited.stdout, limited.stdout
        assert snapshot() == committed and not list(own.glob("catalog.tmp.*"))
        bad = scenery / "Offline"
        bad.symlink_to(base / "does not exist")
        put(ini, custom_line + "SCENERY_PACK Custom Scenery/Offline/\n" + marker)
        assert "unresolved" in invoke(result=2)
        put(ini, custom_line + "SCENERY_PACK Custom Scenery/Second/\n" + marker)
        override.parent.mkdir(parents=True, exist_ok=True)
        override.symlink_to(base / "missing cifp")
        assert "unresolved" in invoke(result=2)
        override.unlink()
        unrelated = base / "protected"
        put(unrelated, b"do not touch")
        catalog.unlink()
        catalog.symlink_to(unrelated)
        invoke(result=2)
        assert unrelated.read_bytes() == b"do not touch"
        catalog.unlink()
        put(catalog, committed[0])
        if os.geteuid() != 0:
            custom.chmod(0)
            try:
                invoke(result=2)
                assert catalog.read_bytes() == committed[0]
            finally:
                custom.chmod(0o600)
            # A candidate has been validated, but its final rename is denied.
            committed = snapshot()
            p, _ = paused("p2", force=True)
            own.chmod(0o500)
            try:
                assert "atomic cache replacement" in resume(p, 3)
                assert snapshot() == committed
            finally:
                own.chmod(0o700)
            expect(invoke(force=True), "MISS", (3, 3), 3)
            assert not list(own.glob("catalog.tmp.*"))
    assert {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in legacy.iterdir()} == original_legacy
    # A legitimate zero-eligible image, not a corrupt or empty pre-IFR set.
    for ident in ("KAAA", "KBBB", "KCCC"):
        put(cifp / (ident + ".dat"), "NO APPROACH\n")
    expect(invoke(), "MISS", (0, 3), 0)
    expect(invoke(), "HIT", (0, 0), 0)

    # B1 exceptional pre-CIFP facts: recoverable missing TELEV, float
    # underflow to a zero GPA, and VGSI raw GPA=10 (not final eligibility).
    def approach(gpa):
        fields = [""] * 38
        fields[4], fields[28] = "RW09", gpa
        return "APPCH:" + ",".join(fields) + "\n"
    nan_entry = ("1 100 0 0 NANFIELD Test\n"
                 "100 45 1 0 0 0 0 0 09 40 -100 0 0 0 0 0 0 27 40 -99.99 0 0 "
                 "GPA1:0 GPA2:0 TCH1:50 TCH2:50 TELEV1:nan TELEV2:100\n")
    vgsi_entry = ("1 100 0 0 VGSI Test\n"
                  "100 45 1 0 0 0 0 0 09 0 0 0 0 0 0 0 0 27 0 0.025 0 0\n"
                  "1302 datum_lat 0\n1302 datum_lon 0\n21 0 0.0007 1 90 10 09\n")
    put(default, apt(("KAAA", "Default"), ("KBBB", "B"), ("KCCC", "C"),
                     ("KSHRT", "Short"))[:-3] + nan_entry + vgsi_entry + "99\n")
    nan_cifp = cifp / "NANFIEL.dat"
    vgsi_cifp = cifp / "VGSI.dat"
    repair = approach("-1e-44") + "RWY:RW09,0,0,100,0,0,0,50\n"
    put(nan_cifp, repair)
    put(vgsi_cifp, "APPCH:\n")
    out = invoke()
    expect(out, "MISS", (3, 2), 1)
    assert "AIRPORT NANFIEL:" in out and "AIRPORT VGSI:" not in out
    expect(invoke(), "HIT", (0, 0), 1)
    nan_cifp.unlink()
    expect(invoke(), "MISS", (0, 0), 0)
    expect(invoke(), "HIT", (0, 0), 0)
    put(nan_cifp, repair)
    put(vgsi_cifp, approach("-300"))
    out = invoke()
    expect(out, "MISS", (0, 2), 2)
    assert "AIRPORT NANFIEL:" in out and "AIRPORT VGSI:" in out
    expect(invoke(), "HIT", (0, 0), 2)
    committed = snapshot()
    put(nan_cifp, approach("-1e-44"))  # no elevation repair; fail closed
    assert "projection failed" in invoke(result=2)
    assert snapshot() == committed
    put(nan_cifp, repair)
    expect(invoke(), "MISS", (0, 1), 2)

    def runway_end_coordinates(data, ident):
        pos = 80 + sum(struct.unpack_from("<Q", data, i)[0] for i in (32, 44))
        count = struct.unpack_from("<I", data, 64)[0]
        for _ in range(count):
            length = struct.unpack_from("<I", data, pos)[0]
            rec = pos + 4
            n = struct.unpack_from("<I", data, rec)[0]
            if data[rec + 4:rec + 4 + n] == ident.encode():
                rec += 4 + n
                n = struct.unpack_from("<I", data, rec)[0]
                rec += 4 + n + 24 + 4 + 12  # ICAO, refpoint, runway count, width/surface
                first = rec + 4 + struct.unpack_from("<I", data, rec)[0]
                rec = first + 56
                second = rec + 4 + struct.unpack_from("<I", data, rec)[0]
                return first, second
            pos += 4 + length
        raise AssertionError(f"raw airport missing: {ident}")

    good = catalog.read_bytes()
    left, right = runway_end_coordinates(good, "KSHRT")
    # KSHRT has no CIFP facts and never appears in the query, so projection
    # equality alone cannot catch an invalid pre-CIFP pair.
    bad = bytearray(good[:-8])
    bad[right:right + 24] = bad[left:left + 24]
    put(catalog, bad + checksum(bad))
    out = invoke()
    assert "invalid pre-CIFP runway endpoint distance" in out
    expect(out, "MISS", (3, 5), 2)
    bad = bytearray(good[:-8])
    struct.pack_into("<d", bad, left + 40, 10.1)
    put(catalog, bad + checksum(bad))
    out = invoke()
    assert "invalid pre-CIFP runway end" in out
    expect(out, "MISS", (3, 5), 2)
    # Only the canonical unset-TELEV bit representation is permitted, and
    # only in that pre-CIFP field.
    left, _ = runway_end_coordinates(good, "NANFIEL")
    assert struct.unpack_from("<Q", good, left + 16)[0] == 0x7ff8000000000000
    bad = bytearray(good[:-8])
    struct.pack_into("<Q", bad, left + 16, 0x7ff8000000000001)
    put(catalog, bad + checksum(bad))
    out = invoke()
    assert "invalid threshold elevation token" in out
    expect(out, "MISS", (3, 5), 2)
    expect(invoke(), "HIT", (0, 0), 2)

    # A newly generated snapshot rechecks its selected sources before
    # publishing; the directory bracket detects membership races.
    put(override, "NO APPROACH\n")
    expect(invoke(), "MISS", (0, 1), 2)
    committed = snapshot()
    p, _ = paused("p2-custom-enum", force=True)
    put(override, "NO APPROACH\nchanged during custom scan\n")
    assert "RETRY: CIFP candidate changed during combined enumeration" in resume(p, 3)
    assert snapshot() == committed
    expect(invoke(), "MISS", (0, 1), 2)
    committed = snapshot()
    p, _ = paused("p2-default-enum", force=True)
    put(override, "NO APPROACH\nchanged during default scan\n")
    assert "RETRY: CIFP candidate changed during combined enumeration" in resume(p, 3)
    assert snapshot() == committed
    expect(invoke(), "MISS", (0, 1), 2)
    committed = snapshot()
    p, _ = paused("p2-custom-enum", force=True)
    unrelated_default = cifp / "IRRELEVANT_NEW.dat"
    put(unrelated_default, "unrelated\n")
    assert "RETRY: CIFP directory changed during combined enumeration" in resume(p, 3)
    assert snapshot() == committed
    unrelated_default.unlink()
    expect(invoke(), "HIT", (0, 0), 2)
    p, _ = paused("p2-default-enum", force=True)
    put(guard, "I\n1200 Version - data cycle 2702, build 3\n")
    assert "RETRY: CIFP/AIRAC source plan changed" in resume(p, 3)
    assert snapshot() == committed
    expect(invoke(), "MISS", (0, 5), 2)
    override.unlink()
    override.parent.rmdir()
    expect(invoke(), "MISS", (0, 1), 2)
    committed = snapshot()
    p, _ = paused("p2-default-enum", force=True)
    override.parent.mkdir()
    assert "RETRY: CIFP directory changed during combined enumeration" in resume(p, 3)
    assert snapshot() == committed
    expect(invoke(), "HIT", (0, 0), 2)
    assert not list(own.glob("catalog.tmp.*"))

    # These valid source facts target absent RW08, so altering their values
    # leaves eligibility and every query record unchanged.
    unmatched = [""] * 38
    unmatched[4], unmatched[28] = "RW08", "-300"
    put(vgsi_cifp, approach("-300") + "APPCH:" + ",".join(unmatched) +
        "\nRWY:RW08,0,0,100,0,0,0,50\n")
    expect(invoke(), "MISS", (0, 1), 2)
    expect(invoke(), "HIT", (0, 0), 2)

    def facts_at(data, airport, runway):
        def u32(at):
            return struct.unpack_from("<I", data, at)[0]
        def skip_records(at, count):
            for _ in range(count):
                at += 4 + u32(at)
            return at
        at = 80 + struct.unpack_from("<Q", data, 32)[0]
        at = skip_records(at + 8, u32(at + 4))
        groups = u32(at)
        at += 4
        for _ in range(groups):
            end = at + 4 + u32(at)
            p = at + 4
            n = u32(p)
            if data[p + 4:p + 4 + n] == airport.encode():
                p += 4 + n
                p = skip_records(p + 4, u32(p))
                count = u32(p + 1)
                p += 5
                for _ in range(count):
                    n = u32(p)
                    ident = data[p + 4:p + 4 + n].decode()
                    p += 4 + n
                    flags = data[p]
                    p += 1
                    if ident == runway:
                        assert flags == 7
                        return p  # GPA, TCH, elevation (binary64)
                    p += 8 * sum(bool(flags & bit) for bit in (1, 2, 4))
            at = end
        raise AssertionError("unmatched-runway fact missing")

    good = catalog.read_bytes()
    offset = facts_at(good, "VGSI", "08")
    assert struct.unpack_from("<ddd", good, offset) == (3.0, 50.0, 100.0)
    query_at = 80 + sum(struct.unpack_from("<Q", good, i)[0] for i in (32, 44, 56))
    for delta, value, reason in ((0, 3.0000000001, "invalid GPA fact"),
                                 (8, 50.25, "invalid TCH fact"),
                                 (16, 100.25, "invalid elevation fact")):
        bad = bytearray(good[:-8])
        struct.pack_into("<d", bad, offset + delta, value)
        assert bytes(bad[query_at:]) == good[query_at:-8]
        put(catalog, bad + checksum(bad))
        out = invoke()
        assert reason in out
        expect(out, "MISS", (3, 5), 2)
        assert catalog.read_bytes()[query_at:-8] == good[query_at:-8]
    expect(invoke(), "HIT", (0, 0), 2)
    put(legacy / "settings.conf", "ifr_only = false\n")
    assert "nonstandard legacy" in invoke(result=2)
    put(legacy / "settings.conf", original_legacy["settings.conf"][0])
    os.utime(legacy / "settings.conf", ns=(original_legacy["settings.conf"][1],) * 2)
    assert {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in legacy.iterdir()} == original_legacy
    print("B2 actual-parser cache tests passed (reuse, plan parity, mutations, lock, persistence)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    parser.add_argument("--compile-only", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="bpb-cache-test-") as temp:
        directory = Path(temp)
        binary = build(directory, shlex.split(args.cxx))
        if args.compile_only:
            print("B2 standalone driver compiled and linked")
        else:
            subprocess.run([str(binary), "path-tests"], check=True, timeout=30)
            if os.name == "nt":
                probe = directory / "metadata \u00e4\u6d77.dat"
                put(probe, "sample contents\n")
                out = subprocess.check_output([str(binary), "metadata-probe"],
                    input=probe.as_posix() + "\n", text=True, encoding="utf-8", timeout=30).strip()
                assert out == "METADATA", out
                print("Windows metadata/handle parity:", out)
                # Deny read access only on a temporary fixture; always remove
                # the deny ACE before TemporaryDirectory cleanup.
                sid = re.search(rb"S-1-[0-9-]+", subprocess.check_output(
                    ["whoami", "/user", "/fo", "csv", "/nh"])).group().decode("ascii")
                try:
                    subprocess.run(["icacls", str(probe), "/deny", f"*{sid}:(R)"],
                                   check=True, stdout=subprocess.DEVNULL)
                    denied = subprocess.run([str(binary), "metadata-probe-denied"],
                        input=probe.as_posix() + "\n", text=True, encoding="utf-8",
                        capture_output=True, timeout=30)
                    assert denied.returncode == 2 and "ERROR " in denied.stdout, denied
                finally:
                    subprocess.run(["icacls", str(probe), "/remove:d", f"*{sid}"],
                                   check=True, stdout=subprocess.DEVNULL)
                print("Windows denied-read fixture rejected")
                windows_cache_access_tests(binary, directory)
            run_tests(binary, directory)
