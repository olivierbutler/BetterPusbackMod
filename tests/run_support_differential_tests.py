#!/usr/bin/env python3
"""Compare the isolated BPB support modules with the pinned CDDL sources."""
import argparse
import ast
import os
from pathlib import Path
import contextlib
import platform
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PIN = "2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413"
REFERENCE = [
    "geom", "math", "helpers", "avl", "list", "conf", "base64",
    "acf_file", "icao2cc", "intl", "crc64", "log", "core", "dr", "dr_cmd_reg",
]
REPLACEMENT = [
    "geom", "math_support", "strings", "fs", "avl", "list", "config",
    "base64", "aircraft_file", "icao_locale", "translate", "rng", "log",
    "dataref", "dataref_registry",
]


def run(cmd, **kwargs):
    return subprocess.run([str(x) for x in cmd], check=True, **kwargs)


def verify_reference(path):
    got = run(["git", "-C", path, "rev-parse", "HEAD"],
              capture_output=True, text=True).stdout.strip()
    if got != PIN:
        raise RuntimeError(f"Oracle is {got}, expected {PIN}")
    git_status = run(["git", "-C", path, "status", "--porcelain", "--",
                      "src"], capture_output=True, text=True).stdout
    if any(not entry.startswith("??") for entry in git_status.splitlines()):
        raise RuntimeError(f"Oracle source modifications:\n{git_status}")


def msgids(path):
    words = []
    current = None
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if line == "msgid" or line.startswith("msgid "):
            if current is not None:
                words.append(current)
            value = line[len("msgid"):].strip()
            current = ast.literal_eval(value) if value else ""
        elif line.startswith('"') and current is not None:
            current += ast.literal_eval(line)
        elif current is not None:
            words.append(current)
            current = None
    if current is not None:
        words.append(current)
    return sorted(set(words + ["BPB missing translation fixture"]))


def compare(old, new, args, label):
    a = run([old, *args], stdout=subprocess.PIPE).stdout
    b = run([new, *args], stdout=subprocess.PIPE).stdout
    if a != b:
        al, bl = a.splitlines(), b.splitlines()
        for i, (x, y) in enumerate(zip(al, bl)):
            if x != y:
                raise RuntimeError(f"{label}:{i+1}: oracle={x!r}, support={y!r}")
        raise RuntimeError(f"{label}: different output sizes {len(a)}, {len(b)}")
    print(f"{label}: {len(a.splitlines())} equal trace lines", flush=True)


def main():
    if os.name == "posix":
        import resource
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    p = argparse.ArgumentParser()
    p.add_argument("--oracle", type=Path,
                   default=Path(os.environ.get("BPB_TEST_LIBACFUTILS",
                                               ROOT.parent / "libacfutils")).expanduser())
    p.add_argument("--sdk", type=Path)
    p.add_argument("--arch", choices=["arm64", "x86_64"])
    p.add_argument("--release", action="store_true")
    p.add_argument("--emit-windows", type=Path,
                   help="cross-build target executables and fixtures for the Windows runtime runner")
    args = p.parse_args()
    verify_reference(args.oracle)
    sdk = args.sdk or args.oracle / "SDK"
    cross = args.emit_windows is not None
    mac = platform.system() == "Darwin" and not cross
    linux = platform.system() == "Linux" and not cross
    windows = platform.system() == "Windows" or cross
    if not (mac or linux or windows):
        raise RuntimeError("Unsupported test host")
    common = shlex.split(os.environ.get("CC", "cc")) + [
        "-std=gnu11", "-O2", "-fvisibility=hidden", "-ffunction-sections",
        "-fdata-sections", "-D_GNU_SOURCE", "-DXPLM200=1", "-DXPLM210=1",
        "-DXPLM300=1", f"-DAPL={int(mac)}", f"-DLIN={int(linux)}", f"-DIBM={int(windows)}",
        "-I", sdk / "CHeaders/XPLM", "-Wno-deprecated-declarations",
    ]
    if windows:
        # The old Qt archive uses UTF-16 Win32 file APIs. The replacement
        # selects W entrypoints explicitly.
        common += ["-DUNICODE", "-D_UNICODE", "-D__USE_MINGW_ANSI_STDIO=1"]
    if not args.release:
        common += ["-DDEBUG"]
    if args.arch:
        if not mac:
            raise RuntimeError("--arch is a macOS option")
        common += ["-arch", args.arch]
    common += shlex.split(os.environ.get("BPB_TEST_CFLAGS", ""))
    link = ["-Wl,-dead_strip" if mac else "-Wl,--gc-sections"]
    link += shlex.split(os.environ.get("BPB_TEST_LDLIBS", "-lcurl -lz -lm"))
    if windows:
        link += ["-static-libgcc", "-static-libstdc++", "-ldbghelp", "-lpsapi", "-lws2_32"]
    exe = ".exe" if windows else ""
    if cross:
        args.emit_windows.mkdir(parents=True, exist_ok=True)
    build = (contextlib.nullcontext(args.emit_windows) if cross else
             tempfile.TemporaryDirectory(prefix="bpb-support-"))
    with build as directory:
        work = Path(directory)
        abi = ROOT / "tests/support_abi.c"
        original_abi = work / ("abi-oracle" + exe)
        run(common + ["-DBP_SUPPORT_ORACLE", "-I", args.oracle / "src", abi,
                      "-o", original_abi])
        cxx = shlex.split(os.environ.get("CXX", "c++"))
        cxx_common = cxx + [x for x in common[len(shlex.split(os.environ.get("CC", "cc"))):]
                            if x != "-std=gnu11"] + ["-std=gnu++11", "-x", "c++"]
        if cross:
            run(common + ["-DBP_SUPPORT_EMIT_ABI", abi, "-o", work / "abi-support.exe"])
            run(cxx_common + ["-DBP_SUPPORT_ORACLE", "-I", args.oracle / "src", abi,
                              "-o", work / "abi-oracle-cxx.exe"])
            run(cxx_common + ["-DBP_SUPPORT_EMIT_ABI", abi, "-o", work / "abi-support-cxx.exe"])
        else:
            (work / "support_abi_expected.h").write_bytes(
                run([original_abi], capture_output=True).stdout)
            run(common + ["-fsyntax-only", "-I", work, abi])
            run(cxx_common + ["-fsyntax-only", "-I", work, abi])
            print("C and C++ ABI: pinned sizes, alignment and offsets match", flush=True)
        for name in ("support_differential", "support_dataref_differential",
                     "support_clock_log"):
            fixture = ROOT / "tests" / f"{name}.c"
            original = work / (name + "-oracle" + exe)
            support = work / (name + "-support" + exe)
            # Use pinned C sources, not a possibly differently configured prebuilt archive.
            ref_modules = REFERENCE if name == "support_differential" else [
                "dr", "dr_cmd_reg", "avl", "log", "helpers", "core"]
            new_modules = REPLACEMENT if name == "support_differential" else [
                "dataref", "dataref_registry", "avl", "log"]
            if name == "support_differential":
                ref_modules = [m for m in ref_modules if m not in ("dr", "dr_cmd_reg")]
                new_modules = [m for m in new_modules if m not in ("dataref", "dataref_registry")]
            if name == "support_clock_log":
                ref_modules = ["log", "helpers", "core"]
                new_modules = ["log"]
            if windows:
                # MinGW retains marked export sections in the original helpers.
                ref_modules = ref_modules + ["time"]
            run(common + ["-DACFUTILS_BUILD", "-DBP_SUPPORT_ORACLE",
                          f'-DLIBACFUTILS_VERSION="{PIN}"',
                          "-I", args.oracle / "src", fixture] +
                [args.oracle / "src" / f"{m}.c" for m in ref_modules] +
                link + ["-o", original])
            run(common + [fixture] +
                [ROOT / "src/support" / f"{m}.c" for m in new_modules] +
                link + ["-o", support])
            if cross:
                if name == "support_differential":
                    for po in sorted((ROOT / "data/po").glob("*/strings.po")):
                        keys = work / (po.parent.name + ".keys")
                        keys.write_text("".join(k.encode("utf-8").hex() + "\n" for k in msgids(po)),
                                        encoding="ascii")
                continue
            compare(original, support,
                    [work / "fixture.acf"] if name == "support_differential" else [], name)
            if name == "support_dataref_differential":
                for case in ("required-missing", "read-only", "invalid-type", "nan", "inf"):
                    results = [subprocess.run([str(binary), case],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                               for binary in (original, support)]
                    expected_fail = not args.release or case not in ("nan", "inf")
                    if (results[0].returncode != results[1].returncode or
                            (results[0].returncode != 0) != expected_fail):
                        raise RuntimeError(f"Dataref failure semantics differ: {case}")
                    print(f"dataref {case}: matching exit behavior", flush=True)
            if name == "support_differential":
                for po in sorted((ROOT / "data/po").glob("*/strings.po")):
                    keys = work / "keys.txt"
                    keys.write_text("".join(k.encode("utf-8").hex() + "\n" for k in msgids(po)),
                                    encoding="ascii")
                    compare(original, support, [po, keys], po.parent.name)
        if cross:
            print("Windows executables emitted; execute run_support_windows_runtime.ps1 on Windows")


if __name__ == "__main__":
    main()
