#!/usr/bin/env python3
"""Dry-run P4 against the selected reference codec and SDK."""
import argparse
import contextlib
import os
from pathlib import Path
import platform
import shlex
import subprocess
import tempfile

from run_support_differential_tests import ROOT, PIN, run, verify_reference


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--oracle", type=Path, default=ROOT.parent / "libacfutils")
    p.add_argument("--arch", choices=["arm64", "x86_64"])
    p.add_argument("--deps", type=Path, help="independent P4 dependency prefix")
    p.add_argument("--windows-cross", action="store_true")
    p.add_argument("--codec-fixtures", type=Path, required=True)
    p.add_argument("--keep-build", type=Path,
                   help="retain test executables for execution on the target OS")
    args = p.parse_args()
    verify_reference(args.oracle)
    ref = args.oracle
    win = args.windows_cross
    mac = platform.system() == "Darwin" and not win
    plat = "win-64" if win else "mac-64" if mac else "linux-64"
    sdk = (args.deps / "sdk/4.1.1/CHeaders" if args.deps else ref / "SDK/CHeaders")
    support = ROOT / "src/support"
    cc = shlex.split(os.environ.get("CC", "x86_64-w64-mingw32-gcc" if win else "cc"))
    common = cc + ["-std=gnu11", "-O2", "-fwrapv", "-ffunction-sections",
                   "-fdata-sections", "-D_GNU_SOURCE", "-DAL_LIBTYPE_STATIC",
                   "-DDEBUG", "-D_FILE_OFFSET_BITS=64", "-DAL_ALEXT_PROTOTYPES",
                   "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1", "-DXPLM301=1",
                   "-DXPLM303=1", "-DXPLM400=1", "-DXPLM411=1", "-DXPLM420=1",
                   f"-DAPL={int(mac)}", f"-DLIN={int(not mac and not win)}",
                   f"-DIBM={int(win)}", "-I", sdk / "XPLM", "-I", sdk / "Widgets"]
    if args.arch:
        common += ["-arch", args.arch]
    openal = ref / f"openal-soft/openal-soft-1.21.0-{plat}/build/install"
    opusfile = ref / f"opus/opusfile-{plat}"
    opus = ref / f"opus/opus-{plat}"
    ogg = ref / f"opus/libogg-{plat}/install"
    glew = ref / f"glew/glew-1.13.0-{plat}/install"
    if args.deps:
        prefix = args.deps / plat
        openal, opusfile, opus, ogg, glew = (
            prefix / name for name in ("openal", "opusfile", "opus", "ogg", "glew"))
    common += ["-I", openal / "include/AL", "-I", opusfile / "include/opus",
               "-I", opus / "include/opus", "-I", ogg / "include", "-I", glew / "include"]
    if win:
        common += ["-DUNICODE", "-D_UNICODE", "-D__USE_MINGW_ANSI_STDIO=1",
                   "-DXPLM=1", "-DXPWIDGETS=1", "-D_WIN32_WINNT=0x0602"]
    link = ["-Wl,-dead_strip" if mac else "-Wl,--gc-sections", "-lm"]
    if win:
        link += ["-static-libgcc", "-static-libstdc++", "-ldbghelp", "-lpsapi", "-lws2_32"]
    libs = [opusfile / "lib/libopusfile.a", opus / "lib/libopus.a", ogg / "lib/libogg.a"]
    modules = ["audio", "riff", "list", "log", "mp3_pcm", "minimp3", "widget"]
    if args.keep_build:
        args.keep_build.mkdir(parents=True, exist_ok=True)
    build = (contextlib.nullcontext(args.keep_build) if args.keep_build else
             tempfile.TemporaryDirectory(prefix="bpb-p4-"))
    with build as directory:
        work = Path(directory)
        old, new = work / "oracle", work / "support"
        fixture = ROOT / "tests/support_audio_graphics.c"
        # Extract the two exact SDK-only widget functions from the pinned
        # source; no Cairo/renderer dependencies participate in the oracle.
        original_widget = (ref / "src/widget.c").read_text()
        start = original_widget.index("XPWidgetID\ncreate_widget_rel(")
        end = original_widget.index("static void\nfind_first_monitor", start)
        widget = work / "widget.c"
        widget.write_text('#include <acfutils/types.h>\n#include <XPWidgets.h>\n'
                          '#include <XPLMDisplay.h>\n'
                          'XPWidgetID create_widget_rel2(int,int,bool_t,int,int,int,'
                          'const char*,int,XPWidgetID,XPWidgetID,XPWidgetClass);\n'
                          + original_widget[start:end])
        run(common + [fixture, *[support / f"{m}.c" for m in modules],
                      *libs, *link, "-o", new])
        gltest = work / "glew-test"
        run(common + [ROOT / "tests/support_glew.c", support / "glew.c",
                      support / "log.c", *link, "-o", gltest])
        reference_modules = ["wav", "riff", "list", "log", "core", "helpers", "minimp3"]
        if win:
            reference_modules += ["time", "geom", "math"]
        run(common + ["-DBP_SUPPORT_ORACLE=1", "-DACFUTILS_BUILD",
                      f'-DLIBACFUTILS_VERSION="{PIN}"', "-I", ref / "src",
                      fixture, widget] +
            [ref / "src" / f"{m}.c" for m in reference_modules] +
            libs + ["-lz", *link, "-o", old])
        if not win:
            run([gltest])
            assets = sorted((ROOT / "data").rglob("*.opus"))
            assets += sorted((ROOT / "objects/tugs").rglob("*.wav"))
            assert len(assets) == 356, len(assets)
            a = run([old, *assets], capture_output=True).stdout
            b = run([new, *assets], capture_output=True).stdout
            assert a == b, "Audio or widget trace differs"
            print(f"{plat}: {len(assets)} assets, {len(a.splitlines())} matching lines")
            for asset in (assets[0], assets[-1],
                          args.codec_fixtures / "mono.mp3"):
                run([new, "--failure-path", asset], capture_output=True)
            run([new, "--incompatible-links",
                 args.codec_fixtures / "mixed-links.opus"], capture_output=True)
            print("Private context, switch/restore/upload failures and mixed Opus links passed")
        else:
            print("Windows: reference and support audio/RIFF/widget and GLEW test executables linked")
        mp3 = work / "mp3-test"
        sanitize = [] if win else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        riff = work / "riff-test"
        run(common + sanitize + [ROOT / "tests/support_riff.c", support / "riff.c",
                                 support / "list.c", support / "log.c", *link,
                                 "-o", riff])
        if not win:
            run([riff])
        run(common + sanitize + [ROOT / "tests/support_mp3.c", support / "minimp3.c",
                                 support / "mp3_pcm.c", *link, "-o", mp3])
        mp3_ref = work / "mp3-oracle"
        run(common + ["-I", ref / "src", ROOT / "tests/support_mp3_reference.c",
                      ref / "src/minimp3.c", *link, "-o", mp3_ref])
        if not win:
            for name, size, channels, rate in (
                ("mono.mp3", 92160, 1, 44100), ("stereo.mp3", 2695680, 2, 48000),
                ("lsf.mp3", 47232, 1, 22050), ("lsf8.mp3", 18432, 1, 8000)):
                fixture_args = [args.codec_fixtures / name, size, channels, rate]
                a = run([mp3_ref, *fixture_args], capture_output=True).stdout
                b = run([mp3, *fixture_args], capture_output=True).stdout
                assert a == b, f"{name}: decoded PCM differs from frame decoder"
                print(b.decode().strip())


if __name__ == "__main__":
    main()
