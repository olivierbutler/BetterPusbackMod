#!/usr/bin/env python3
"""Relink the original BPB objects with user-rebuilt LGPL components."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for data in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(data)
    return digest.hexdigest()


def verify(root):
    entries = json.loads((root / "SHA256.json").read_text())
    for relative, expected in entries.items():
        path = root / relative
        if not path.is_file() or path.resolve() != path or sha(path) != expected:
            raise RuntimeError(f"Missing or altered input: {path}")


def command(args, work):
    print(subprocess.list2cmdline([str(x) for x in args]), flush=True)
    subprocess.run([str(x) for x in args], cwd=work, check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--platform", required=True, choices=("mac-64", "linux-64", "win-64"))
    p.add_argument("--output", type=Path, required=True, help="new output directory")
    p.add_argument("--openal", type=Path, help="replacement static OpenAL archive")
    p.add_argument("--mp3-source", type=Path, help="modified source directory with minimp3.c and headers")
    a = p.parse_args()
    kit = Path(__file__).resolve().parent
    verify(kit)
    plan = json.loads((kit / a.platform / "link.json").read_text())
    work = a.output.resolve()
    if work == kit or kit in work.parents:
        p.error("Output must be outside the immutable relink kit")
    work.mkdir(parents=True, exist_ok=False)
    platform = kit / a.platform
    compiler_prefix = "x86_64-w64-mingw32-" if a.platform == "win-64" else ""
    cc = os.environ.get("CC", compiler_prefix + "cc" if not compiler_prefix else compiler_prefix + "gcc")
    cxx = os.environ.get("CXX", compiler_prefix + "g++" if compiler_prefix else "c++")
    ar = os.environ.get("AR", compiler_prefix + "ar")
    ranlib = os.environ.get("RANLIB", compiler_prefix + "ranlib")
    objects = [platform / name for name in plan["support_objects"]]
    if a.mp3_source:
        source = a.mp3_source.resolve(strict=True)
        replacement = work / Path(plan["decoder_object"]).name
        flags = plan["decoder_flags"]
        command([cc, *flags, "-I", source, "-c", source / "minimp3.c", "-o", replacement], work)
        objects = [replacement if x == platform / plan["decoder_object"] else x for x in objects]
    support = work / "libbpb_support.a"
    command([ar, "qc", support, *objects], work)
    command([ranlib, support], work)
    openal = a.openal.resolve(strict=True) if a.openal else kit / plan["openal"]
    artifact = work / "BetterPushback.xpl"
    replacements = {"@KIT@": str(kit), "@SUPPORT@": str(support),
                    "@OPENAL@": str(openal), "@OUTPUT@": str(artifact),
                    "@WORK@": str(work)}
    args = []
    for token in plan["link_args"]:
        for marker, value in replacements.items():
            token = token.replace(marker, value)
        args.append(token)
    command([cxx, *args], work)
    command([os.environ.get("PYTHON", "python3"), kit / "check_link_contract.py",
             "--platform", a.platform, "--artifact", artifact], work)
    print(f"Relinked {a.platform}: {sha(artifact)} {artifact}")


if __name__ == "__main__":
    main()
