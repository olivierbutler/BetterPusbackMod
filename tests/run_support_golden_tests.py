#!/usr/bin/env python3
"""P1-P4 golden tests; only explicit capture mode may read the pinned oracle."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import platform
import shlex
import subprocess
import tempfile

from run_support_differential_tests import (
    ROOT, PIN, REFERENCE, REPLACEMENT, msgids, run, verify_reference,
)

TESTS = ROOT / "tests"
SUPPORT = ROOT / "src/support"
CODECS = TESTS / "support_p4/fixtures"
GOLDEN = TESTS / "support_golden.json"
MP3_CASES = (
    ("mono.mp3", 92160, 1, 44100),
    ("stereo.mp3", 2695680, 2, 48000),
    ("lsf.mp3", 47232, 1, 22050),
    ("lsf8.mp3", 18432, 1, 8000),
)
FAILURES = ("required-missing", "read-only", "invalid-type", "nan", "inf")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def source_identity():
    files = sorted(p for p in SUPPORT.rglob("*") if p.is_file())
    files.append(Path(__file__).resolve())
    return sha(json.dumps({p.relative_to(ROOT).as_posix(): sha(p.read_bytes())
                           for p in files}, sort_keys=True).encode())


def inputs():
    assets = sorted((ROOT / "data").rglob("*.opus"),
                    key=lambda p: p.relative_to(ROOT).as_posix())
    assets += sorted((ROOT / "objects/tugs").rglob("*.wav"),
                     key=lambda p: p.relative_to(ROOT).as_posix())
    assert len(assets) == 356, len(assets)
    po = sorted((ROOT / "data/po").glob("*/strings.po"),
                key=lambda p: p.relative_to(ROOT).as_posix())
    codecs = [CODECS / case[0] for case in MP3_CASES] + [CODECS / "mixed-links.opus"]
    # Pin input identity as well as output, including the asset ordering.
    fixture_sources = [TESTS / (name + ".c") for name in (
        "support_abi", "support_differential", "support_dataref_differential",
        "support_clock_log", "support_audio_graphics", "support_mp3_reference",
        "support_mp3", "support_riff", "support_glew")]
    # Keep the original oracle inputs without changing upstream catalogs.
    frozen = CODECS / "locale"
    translations = [frozen / p.relative_to(ROOT)
                    if (frozen / p.relative_to(ROOT)).is_file() else p for p in po]
    inventory = {p.relative_to(ROOT).as_posix(): sha(p.read_bytes())
                 for p in assets + codecs + fixture_sources}
    inventory.update({p.relative_to(ROOT).as_posix(): sha(actual.read_bytes())
                      for p, actual in zip(po, translations)})
    return assets, translations, sha(json.dumps(inventory, sort_keys=True).encode())


def build(work, deps, system, arch, reference):
    mac, win = system == "mac", system == "win"
    dep = deps / ({"mac": "mac-64", "linux": "linux-64", "win": "win-64"}[system])
    sdk = deps / "sdk/4.1.1/CHeaders"
    cc = shlex.split(os.environ.get("CC", "cc"))
    cxx = shlex.split(os.environ.get("CXX", "c++"))
    flags = ["-O2", "-DDEBUG", "-D_GNU_SOURCE", "-ffunction-sections",
             "-fdata-sections", "-Wno-deprecated-declarations",
             "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
             f"-DAPL={int(mac)}", f"-DLIN={int(not mac and not win)}",
             f"-DIBM={int(win)}", "-I", sdk / "XPLM"]
    if mac:
        flags += ["-arch", arch]
    if win:
        flags += ["-DUNICODE", "-D_UNICODE", "-D__USE_MINGW_ANSI_STDIO=1"]
    # Use the independent archives for both sides, not system curl/zlib.
    p123 = flags + ["-DCURL_STATICLIB", "-I", dep / "curl/include",
                    "-I", dep / "zlib/include", "-fvisibility=hidden"]
    if win:
        p123 += ["-DXPLM=1"]  # SDK functions are provided by the test mocks.
    link = ["-Wl,-dead_strip" if mac else "-Wl,--gc-sections", "-lm"]
    if win:
        link += ["-static-libgcc", "-static-libstdc++", "-ldbghelp", "-lpsapi", "-lws2_32"]
    curl = [dep / owner / "lib" / archive for owner, archive in (
        ("curl", "libcurl.a"), ("openssl", "libssl.a"),
        ("openssl", "libcrypto.a"), ("zlib", "libz.a"))]
    if mac:
        curl += ["-framework", "SystemConfiguration", "-framework", "CoreFoundation",
                 "-framework", "CoreServices"]
    elif win:
        curl += ["-lbcrypt", "-ladvapi32", "-lcrypt32", "-liphlpapi", "-lsecur32", "-lwldap32"]
    else:
        curl += ["-ldl", "-pthread"]
    original_flags = (["-DBP_SUPPORT_ORACLE", "-DACFUTILS_BUILD",
                       f'-DLIBACFUTILS_VERSION="{PIN}"', "-I", reference / "src"]
                      if reference else [])
    module_dir = reference / "src" if reference else SUPPORT
    binaries = {}

    def compile_case(label, source, modules, build_flags, libraries=(),
                     *, tool=cc, std="-std=gnu11", extra=()):
        exe = work / (label + (".exe" if win else ""))
        run(tool + [std, *build_flags, *extra, source,
                    *[module_dir / (m + ".c") for m in modules],
                    *libraries, "-o", exe])
        binaries[label] = exe

    abi_flag = original_flags if reference else ["-DBP_SUPPORT_EMIT_ABI"]
    compile_case("abi-c", TESTS / "support_abi.c", [], p123, extra=abi_flag)
    compile_case("abi-cxx", TESTS / "support_abi.c", [], p123,
                 tool=cxx, std="-std=gnu++11", extra=[*abi_flag, "-x", "c++"])
    for label, old, new in (
        ("support_differential", [m for m in REFERENCE if m not in ("dr", "dr_cmd_reg")],
         [m for m in REPLACEMENT if m not in ("dataref", "dataref_registry")]),
        ("support_dataref_differential", ["dr", "dr_cmd_reg", "avl", "log", "helpers", "core"],
         ["dataref", "dataref_registry", "avl", "log"]),
        ("support_clock_log", ["log", "helpers", "core"], ["log"]),
    ):
        modules = old if reference else new
        if reference and win:
            modules = modules + ["time"]
        compile_case(label, TESTS / (label + ".c"), modules, p123,
                     [*curl, *link], extra=original_flags)

    p4 = flags + ["-fwrapv", "-D_FILE_OFFSET_BITS=64", "-DAL_LIBTYPE_STATIC",
                  "-DAL_ALEXT_PROTOTYPES", "-DXPLM301=1", "-DXPLM303=1",
                  "-DXPLM400=1", "-DXPLM411=1", "-DXPLM420=1",
                  "-I", sdk / "Widgets"]
    for owner, header in (("openal", "include/AL"), ("opusfile", "include/opus"),
                          ("opus", "include/opus"), ("ogg", "include"),
                          ("glew", "include")):
        p4 += ["-I", dep / owner / header]
    if win:
        p4 += ["-DXPLM=1", "-DXPWIDGETS=1", "-D_WIN32_WINNT=0x0602"]
    codecs = [dep / owner / "lib" / ("lib" + owner + ".a")
              for owner in ("opusfile", "opus", "ogg")]
    if reference:
        widget = work / "widget.c"
        source = (module_dir / "widget.c").read_text()
        start = source.index("XPWidgetID\ncreate_widget_rel(")
        end = source.index("static void\nfind_first_monitor", start)
        widget.write_text('#include <acfutils/types.h>\n#include <XPWidgets.h>\n'
                          '#include <XPLMDisplay.h>\n'
                          'XPWidgetID create_widget_rel2(int,int,bool_t,int,int,int,'
                          'const char*,int,XPWidgetID,XPWidgetID,XPWidgetClass);\n'
                          + source[start:end])
        modules = ["wav", "riff", "list", "log", "core", "helpers", "minimp3"]
        if win:
            modules += ["time", "geom", "math"]
        compile_case("audio", TESTS / "support_audio_graphics.c", modules, p4,
                     [widget, *codecs, dep / "zlib/lib/libz.a", *link],
                     extra=original_flags)
        compile_case("mp3", TESTS / "support_mp3_reference.c", ["minimp3"], p4,
                     link, extra=["-I", module_dir])
    else:
        compile_case("audio", TESTS / "support_audio_graphics.c",
                     ["audio", "riff", "list", "log", "mp3_pcm", "minimp3", "widget"],
                     p4, [*codecs, *link])
        compile_case("glew", TESTS / "support_glew.c", ["glew", "log"], p4, link)
        sanitize = [] if win else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        compile_case("riff", TESTS / "support_riff.c", ["riff", "list", "log"],
                     p4 + sanitize, link)
        compile_case("mp3", TESTS / "support_mp3.c", ["minimp3", "mp3_pcm"],
                     p4 + sanitize, link)
    return binaries


def archived_windows(build_dir):
    """Use only the previously qualified pinned Windows oracle executables."""
    side = "oracle"
    binaries = {"abi-c": build_dir / "p1-p3" / f"abi-{side}.exe",
                "abi-cxx": build_dir / "p1-p3" / f"abi-{side}-cxx.exe"}
    for name in ("support_differential", "support_dataref_differential", "support_clock_log"):
        binaries[name] = build_dir / "p1-p3" / f"{name}-{side}.exe"
    binaries["audio"] = build_dir / "p4" / f"{side}.exe"
    binaries["mp3"] = build_dir / "p4/mp3-oracle.exe"
    return binaries


def bound_windows(build_dir, input_hash):
    manifest = json.loads((build_dir / "support-build.json").read_text())
    if manifest["source_sha256"] != source_identity() or manifest["inputs_sha256"] != input_hash:
        raise RuntimeError("Windows support executables do not match current source/fixture identity")
    binaries = {label: build_dir / (label + ".exe") for label in manifest["executables"]}
    if {label: sha(path.read_bytes()) for label, path in binaries.items()} != manifest["executables"]:
        raise RuntimeError("Windows support executable hashes do not match the fresh build")
    return binaries


def windows_path(arg):
    if isinstance(arg, Path):
        return str(PureWindowsPath(r"\\Mac\Home") / arg.resolve().relative_to(Path.home()))
    return str(arg)


def exercise(work, binaries, assets, translations, reference, vm):
    def command(label, args):
        return [str(binaries[label]), *map(str, args)]

    def output(label, args=()):
        # CRLF is stream framing on Windows. Do not normalize values, NaNs,
        # floating point formatting, ordering or whitespace within records.
        return run(command(label, args), stdout=subprocess.PIPE,
                   timeout=180).stdout.replace(b"\r\n", b"\n")

    records = {}
    failures = {}
    cases = []

    def trace(label, binary, args=()):
        cases.append((label, binary, args, False))

    trace("abi-c", "abi-c")
    trace("abi-cxx", "abi-cxx")
    trace("support", "support_differential", [work / "fixture.acf"])
    trace("dataref", "support_dataref_differential")
    trace("clock-log", "support_clock_log")
    for po in translations:
        keys = work / (po.parent.name + ".keys")
        keys.write_text("".join(k.encode("utf-8").hex() + "\n" for k in msgids(po)),
                        encoding="ascii")
        trace("translation/" + po.parent.name, "support_differential", [po, keys])
    for index in range(0, len(assets), 20):
        trace(f"audio/{index // 20:02d}", "audio", assets[index:index + 20])
    for name, size, channels, rate in MP3_CASES:
        trace("mp3/" + name, "mp3", [CODECS / name, size, channels, rate])
    if not reference:
        for label in ("glew", "riff"):
            cases.append((None, label, [], False))
        for asset in (assets[0], assets[-1], CODECS / "mono.mp3"):
            cases.append((None, "audio", ["--failure-path", asset], False))
        cases.append((None, "audio", ["--incompatible-links", CODECS / "mixed-links.opus"], False))
    for case in FAILURES:
        cases.append((case, "support_dataref_differential", [case], True))
    if vm:
        # A single VM job writes raw stdout to scratch, avoiding the
        # intermittent Parallels stdout/return-code transport on large traces.
        plan = work / "plan.json"
        plan.write_text(json.dumps([
            {"exe": windows_path(binaries[binary]), "args": list(map(windows_path, args)),
             "output": windows_path(work / f"{i}.stdout"),
             "status": windows_path(work / f"{i}.status"), "negative": negative}
            for i, (_, binary, args, negative) in enumerate(cases)]))
        run(["prlctl", "exec", vm, "powershell.exe", "-NoProfile", "-ExecutionPolicy",
             "Bypass", "-File", windows_path(TESTS / "support_golden_windows_capture.ps1"),
             "-Plan", windows_path(plan)], timeout=240)
    for i, (label, binary, args, negative) in enumerate(cases):
        if negative:
            status = (int((work / f"{i}.status").read_text()) if vm else
                      subprocess.run(command(binary, args), stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL, timeout=30).returncode)
            if status == 0:
                raise RuntimeError(f"Dataref failure unexpectedly returned success: {label}")
            failures[label] = status
            continue
        data = ((work / f"{i}.stdout").read_bytes().replace(b"\r\n", b"\n")
                if vm else output(binary, args))
        if label is not None:
            assert data, label
            records[label] = {"sha256": sha(data), "lines": len(data.splitlines())}
    return records, failures


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--deps", type=Path,
                   default=Path(os.environ.get("BPB_DEPS_ROOT", ROOT / ".bpb-deps")).expanduser())
    p.add_argument("--arch", choices=("arm64", "x86_64"), help="macOS target architecture")
    p.add_argument("--capture-reference", type=Path,
                   help="explicitly emit JSON captured only from the verified old owner")
    p.add_argument("--windows-executables", type=Path,
                   help="execute pinned oracle or freshly source-bound support executables in the VM")
    p.add_argument("--emit-windows-support", type=Path,
                   help="cross-build current support executables with source/fixture/binary identities")
    p.add_argument("--vm", default="Windows 11")
    a = p.parse_args()
    if os.name == "posix":
        import resource
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    reference = a.capture_reference.resolve() if a.capture_reference else None
    if reference:
        verify_reference(reference)
    if a.emit_windows_support and (reference or a.windows_executables or a.arch):
        p.error("--emit-windows-support is a standalone candidate cross-build")
    system = ("win" if a.windows_executables or a.emit_windows_support else
              {"Darwin": "mac", "Linux": "linux", "Windows": "win"}[platform.system()])
    if a.arch and system != "mac":
        p.error("--arch is macOS only")
    arch = ("x86_64" if a.windows_executables or a.emit_windows_support else
            a.arch or platform.machine().lower().replace("amd64", "x86_64"))
    profile = system + "-" + arch
    assets, translations, input_hash = inputs()
    if a.emit_windows_support:
        out = a.emit_windows_support.resolve()
        out.mkdir(parents=True, exist_ok=True)
        if any(out.iterdir()):
            raise RuntimeError("Use a new empty Windows support build directory")
        before = source_identity()
        binaries = build(out, a.deps.resolve(), system, arch, None)
        assert before == source_identity(), "Support source changed during compilation"
        (out / "support-build.json").write_text(json.dumps({
            "source_sha256": before, "inputs_sha256": input_hash,
            "executables": {label: sha(path.read_bytes()) for label, path in binaries.items()},
        }, indent=2, sort_keys=True) + "\n")
        print("Current Windows support executables built and source-bound")
        return
    if not reference:
        golden = json.loads(GOLDEN.read_text())
        assert golden["reference_commit"] == PIN
        assert golden["inputs_sha256"] == input_hash, "Golden fixture inputs changed"
        if profile not in golden["profiles"]:
            raise RuntimeError(f"No pinned-reference golden for {profile}")
    scratch = a.windows_executables.resolve().parent if a.windows_executables else None
    with tempfile.TemporaryDirectory(prefix="bpb-golden-", dir=scratch) as tmp:
        work = Path(tmp)
        if a.windows_executables:
            binaries = (archived_windows(a.windows_executables.resolve()) if reference else
                        bound_windows(a.windows_executables.resolve(), input_hash))
        else:
            binaries = build(work, a.deps.resolve(), system, arch, reference)
        records, failures = exercise(work, binaries, assets, translations, reference,
                                     a.vm if a.windows_executables else None)
        if reference:
            result = {"reference_commit": PIN, "inputs_sha256": input_hash,
                      "profile": profile, "traces": records, "failure_exit_codes": failures}
            if a.windows_executables:
                result["reference_executables_sha256"] = {
                    label: sha(path.read_bytes()) for label, path in binaries.items()}
            print(json.dumps(result, indent=2, sort_keys=True))
            return
        expected = golden["profiles"][profile]["traces"]
        expected_failures = golden["profiles"][profile]["failure_exit_codes"]
        if failures != expected_failures:
            raise RuntimeError(f"{profile}: failure exits expected {expected_failures}, got {failures}")
        if records.keys() != expected.keys():
            raise RuntimeError("Golden trace inventory changed")
        for label, actual in records.items():
            if actual != expected[label]:
                raise RuntimeError(f"{profile}/{label}: expected {expected[label]}, got {actual}")
        print(f"{profile}: {len(records)} pinned-reference traces matched "
              f"({sum(r['lines'] for r in records.values())} lines); "
              f"exact failure exits {failures}; RIFF, GLEW, audio failure paths and MP3 safety fixtures passed")


if __name__ == "__main__":
    main()
