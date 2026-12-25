#!/usr/bin/env python3
"""Import the reviewed binary inputs, or replay them from an independent seed."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
PLATFORMS = ("mac-64", "win-64", "linux-64")
PIN = "2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413"
SDK_PIN = "5f0aa29b94ff173e56ca93aec1070f8ab962e268717bbeaaf25360d867682c2a"
DEFAULT_ROOT = HERE.parent.parent

# Source installation roots, not build trees. Installed headers can include
# legitimate aliases; copy bytes, never the alias or a generated .pc/.la file.
LIBRARIES = (
    ("openal", "openal-soft/openal-soft-1.21.0-{p}/build/install", ("libopenal.a",)),
    ("opusfile", "opus/opusfile-{p}", ("libopusfile.a",)),
    ("opus", "opus/opus-{p}", ("libopus.a",)),
    ("ogg", "opus/libogg-{p}/install", ("libogg.a",)),
    ("freetype", "freetype/freetype-{p}", ("libfreetype.a",)),
    ("png", "libpng/libpng-{p}", ("libpng16.a",)),
    ("pcre2", "pcre2/pcre2-{p}", ("libpcre2-8.a",)),
    ("xml2", "libxml2/libxml2-{p}", ("libxml2.a",)),
    ("curl", "curl/libcurl-{p}", ("libcurl.a",)),
    ("openssl", "ssl/openssl-{p}", ("libssl.a", "libcrypto.a")),
    ("zlib", "zlib/zlib-{p}", ("libz.a",)),
    ("glew", "glew/glew-1.13.0-{p}/install", ("libGLEWmx.a",)),
)

SOURCE_INPUTS = (
    "openal-soft/openal-soft-1.21.0.tar.bz2",
    "openal-soft/cxx_standard.patch", "openal-soft/mingw_stdthreads.patch",
    "openal-soft/threads_test.cc",
    "opus/opusfile-0.7.tar.bz2", "opus/opus-1.2.1.tar.bz2",
    "opus/libogg-1.3.2.tar.bz2", "opus/opusfile.patch",
    "freetype/freetype-2.8.1.tar.bz2",
    "libpng/libpng-1.6.40.tar.bz2", "libpng/libpng-mac-math.patch",
    "pcre2/pcre2-10.42.tar.bz2", "libxml2/libxml2-2.9.14.tar.bz2",
    "curl/curl-8.13.0.tar.bz2", "ssl/openssl-3.5.0.tar.bz2", "ssl/atexit.patch",
    "zlib/zlib-1.3.1.tar.gz", "glew/glew-1.13.0.tar.bz2",
    "glew/opengl_4.6.patch", "glew/cmdline_flags.patch", "glew/ld.patch",
    "glew/ctx_funcs_1.patch", "glew/ctx_funcs_2.patch",
    "cglm/cglm-0.7.9.tar.bz2",
)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def inside(path, root):
    return path == root or root in path.parents


def source_file(root, relative):
    path = root / relative
    if not path.is_file() or not inside(path.resolve(strict=True), root):
        raise ValueError(f"missing or escaping source: {path}")
    return path


def target_file(root, relative):
    path = root / relative
    if path.resolve() != path:
        raise ValueError(f"symlink in dependency destination: {path}")
    if path.exists() and (not path.is_file() or path.stat().st_nlink != 1):
        raise ValueError(f"not an independent regular file: {path}")
    return path


def reference_pin(root):
    head = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
    if head != PIN:
        raise ValueError(f"reference commit {head}, expected {PIN}")
    sdk = root / "SDK"
    files = sorted(p for directory in ("CHeaders", "Libraries")
                   for p in (sdk / directory).rglob("*") if p.is_file() and not p.is_symlink())
    # P0 hashes the canonical files only (find -type f, relative to SDK).
    # pathlib.rglob does not follow directory symlinks.
    listing = "".join(f"{sha256(p)}  {p.relative_to(sdk).as_posix()}\n" for p in files)
    if hashlib.sha256(listing.encode()).hexdigest() != SDK_PIN:
        raise ValueError("SDK does not match the P0 canonical-file digest")


def inventory(root):
    entries = {}

    def add(src, dst):
        if dst in entries:
            raise ValueError(f"duplicate destination {dst}")
        entries[dst] = (src, sha256(source_file(root, src)))

    def tree(src, dst, headers=False):
        base = root / src
        if not base.is_dir():
            raise ValueError(f"missing source directory: {base}")
        # Walk internal framework directory aliases too, flattening them.
        def walk(directory, ancestors):
            resolved = directory.resolve(strict=True)
            if not inside(resolved, root) or resolved in ancestors:
                raise ValueError(f"escaping or cyclic directory: {directory}")
            for path in sorted(directory.iterdir()):
                if path.is_dir():
                    walk(path, ancestors | {resolved})
                elif not headers or path.suffix in (".h", ".hpp", ".inl"):
                    rel = path.relative_to(base).as_posix()
                    add(f"{src}/{rel}", f"{dst}/{rel}")
        walk(base, set())

    for platform in PLATFORMS:
        for name, template, archives in LIBRARIES:
            src = template.format(p=platform)
            dst = f"{platform}/{name}"
            inc = "include/libxml2" if name == "xml2" else "include"
            tree(f"{src}/{inc}", f"{dst}/{inc}", headers=True)
            for archive in archives:
                libdir = "lib"
                if name == "glew" and platform == "linux-64":
                    libdir = "lib64"
                if name == "glew" and platform == "win-64":
                    archive = "libglew32mx.a"
                if name == "openal" and platform == "win-64":
                    archive = "libOpenAL32.a"
                add(f"{src}/{libdir}/{archive}", f"{dst}/lib/{archive}")

    for directory in ("CHeaders", "Libraries"):
        tree(f"SDK/{directory}", f"sdk/4.1.1/{directory}")
    for filename in ("README.txt", "license.txt"):
        add(f"SDK/{filename}", f"sdk/4.1.1/{filename}")
    tree("cglm/cglm-0.7.9/include", "headers/cglm/include", headers=True)
    tree("acf_apis/FF_A320", "headers/FF_A320", headers=True)
    for filename in ("LICENSE", "README.md", "CMakeLists.txt", "mingw.condition_variable.h",
                     "mingw.future.h", "mingw.invoke.h", "mingw.mutex.h",
                     "mingw.shared_mutex.h", "mingw.thread.h"):
        add(f"mingw-std-threads/{filename}", f"headers/mingw-std-threads/{filename}")
    tree("mingw-std-threads/cmake_stdheaders_generator",
         "headers/mingw-std-threads/cmake_stdheaders_generator")
    for path in SOURCE_INPUTS:
        add(path, f"sources/{path}")
    tree("glew/auto", "sources/glew/auto")
    return entries


def read_manifest():
    rows = {}
    for line in (HERE / "manifest").read_text().splitlines():
        if line.startswith("#") or not line:
            continue
        digest, src, dst = line.split("\t")
        for relative in (src, dst):
            p = Path(relative)
            if p.is_absolute() or ".." in p.parts or "." in p.parts or not p.parts:
                raise ValueError(f"unsafe manifest path: {relative}")
        if dst in rows or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError(f"bad manifest entry: {line}")
        rows[dst] = (src, digest)
    if not rows:
        raise ValueError("empty manifest")
    return rows


def selections(rows, platform):
    return {dst: entry for dst, entry in rows.items()
            if platform == "all" or dst.split("/", 1)[0] not in PLATFORMS
            or dst.startswith(platform + "/")}


def compare(path, digest):
    if not path.is_file() or sha256(path) != digest:
        raise ValueError(f"missing or SHA-256 mismatch: {path}")


def verify(root, rows):
    for dst, (_, digest) in rows.items():
        compare(target_file(root, dst), digest)
    # Do not silently accept an extra header/library in a managed include tree.
    # Sibling check/build workspaces under the prefix are intentionally ignored.
    for managed in sorted({dst.split("/", 1)[0] for dst in rows}):
        for path in (root / managed).rglob("*"):
            if path.is_symlink() or (not path.is_dir() and path.relative_to(root).as_posix() not in rows):
                raise ValueError(f"unlocked dependency input: {path}")
    print(f"Verified {len(rows)} locked regular files at {root}")


def architecture_check(root, rows, platform, llvm_readobj):
    for p in PLATFORMS:
        if platform not in ("all", p):
            continue
        archives = [dst for dst in rows if dst.startswith(p + "/") and dst.endswith(".a")]
        if len(archives) != 13:
            raise ValueError(f"{p}: expected 13 static archives")
        sdk = "sdk/4.1.1/Libraries"
        if p == "mac-64":
            archives += [f"{sdk}/Mac/{n}.framework/{n}" for n in ("XPLM", "XPWidgets")]
            expected = {"Mach-O 64-bit x86-64", "Mach-O arm64"}
        elif p == "win-64":
            archives += [f"{sdk}/Win/{n}_64.lib" for n in ("XPLM", "XPWidgets")]
            expected = {"COFF-x86-64", "COFF-import-file-x86-64"}
        else:
            archives += [f"{sdk}/Lin/{n}_64.so" for n in ("XPLM", "XPWidgets")]
            expected = {"elf64-x86-64"}
        for relative in archives:
            path = target_file(root, relative)
            output = subprocess.check_output([llvm_readobj, "--file-headers", str(path)], text=True)
            formats = re.findall(r"^Format: (.+)$", output, re.MULTILINE)
            if not formats or not set(formats) <= expected:
                raise ValueError(f"{path}: unexpected object formats {set(formats)}")
            if p == "mac-64":
                if set(formats) != expected:
                    raise ValueError(f"{path}: missing Mach-O architecture: {set(formats)}")
            if p == "win-64" and relative.endswith(".a") and set(formats) != {"COFF-x86-64"}:
                raise ValueError(f"{path}: expected static COFF objects")
            print(f"{p}: {relative} [{', '.join(sorted(set(formats)))}; {len(formats)} records]")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("bootstrap", "verify", "capture-manifest"), nargs="?", default="bootstrap")
    parser.add_argument("--prefix", type=Path, default=DEFAULT_ROOT / ".bpb-deps")
    parser.add_argument("--reference", type=Path, default=DEFAULT_ROOT.parent / "libacfutils")
    parser.add_argument("--seed", type=Path, help="replay an already locked independent prefix, without reference checkout")
    parser.add_argument("--platform", choices=("all", *PLATFORMS), default="all")
    parser.add_argument("--architectures", action="store_true", help="also inspect every library object header")
    parser.add_argument("--llvm-readobj", default="llvm-readobj")
    args = parser.parse_args()
    root = args.prefix.expanduser().absolute()
    if root.resolve() != root:
        raise ValueError(f"prefix must not traverse symlinks: {root}")
    if args.action == "capture-manifest":
        if args.seed or args.platform != "all":
            raise ValueError("capture requires the complete pinned reference")
        path = HERE / "manifest"
        if path.exists():
            raise ValueError(f"refusing to replace existing lock: {path}")
        ref = args.reference.expanduser().resolve(strict=True)
        reference_pin(ref)
        rows = inventory(ref)
        with path.open("x") as stream:
            stream.write(f"# BPB P4 binary/source lock; libacfutils reference {PIN}\n")
            stream.write("# SHA-256\treference-relative path\tindependent-prefix-relative path\n")
            for dst, (src, digest) in sorted(rows.items()):
                stream.write(f"{digest}\t{src}\t{dst}\n")
        print(f"Captured {len(rows)} files in {path}")
        return

    rows = selections(read_manifest(), args.platform)
    if args.action == "bootstrap":
        source = (args.seed or args.reference).expanduser().resolve(strict=True)
        if inside(source, root) or inside(root, source):
            raise ValueError("source and destination prefixes must be disjoint")
        if not args.seed:
            reference_pin(source)
        # Preflight the complete selection before any copy; never overwrite
        # mismatching files or reuse by hardlink/symlink.
        copies = []
        for dst, (src, digest) in rows.items():
            origin = target_file(source, dst) if args.seed else source_file(source, src)
            compare(origin, digest)
            target = target_file(root, dst)
            if target.exists():
                compare(target, digest)
            else:
                copies.append((origin, target))
        for origin, target in copies:
            target.parent.mkdir(parents=True, exist_ok=True)
            with origin.open("rb") as source_stream, target.open("xb") as target_stream:
                shutil.copyfileobj(source_stream, target_stream)
            # Keep executable framework binaries executable, but no source links.
            target.chmod(origin.stat().st_mode & 0o777)
        print(f"Copied {len(copies)} files; {len(rows) - len(copies)} already matched")
    verify(root, rows)
    if args.architectures:
        architecture_check(root, rows, args.platform, args.llvm_readobj)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"P4 dependency error: {error}")
