#!/usr/bin/env python3
"""Assemble LGPL source and portable relink companions from qualified build objects."""
import argparse
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import zipfile

from relink import sha

PLATFORMS = ("mac-64", "linux-64", "win-64")
XPL_DIRS = dict(zip(PLATFORMS, ("mac_x64", "lin_x64", "win_x64")))
NOTICE_SUFFIXES = tuple(("\n" + s + "\n").encode() for s in (
    "/* P5 include/diagnostic adaptation by wahltho (2026). */",
    "/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */",
    "/* Modified for BPB by wahltho (2026); LGPL-2.1-or-later. */",
    "/* BPB libc-shim adaptation by wahltho (2026); original public-domain shim. */",
    "/* BPB MP3 frame-loader implementation by wahltho (2026); CDDL-1.0. */",
))


def copy(src, dest):
    if not src.is_file():
        raise RuntimeError(f"Missing input: {src}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dest)
    if sha(src) != sha(dest):
        raise RuntimeError(f"Copy differs: {dest}")


def json_file(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")


def manifest(directory):
    return {p.relative_to(directory).as_posix(): sha(p) for p in sorted(directory.rglob("*")) if p.is_file()}


def package(directory, archive):
    json_file(directory / "SHA256.json", manifest(directory))
    with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=5) as z:
        for path in sorted(directory.rglob("*")):
            if path.is_file():
                z.write(path, path.relative_to(directory.parent).as_posix())
    with zipfile.ZipFile(archive) as z:
        if z.testzip() is not None:
            raise RuntimeError(f"Corrupt archive: {archive}")
    print(f"{archive}: {sha(archive)}", flush=True)


def product_sources(repo, compiled, target):
    files = subprocess.check_output(["git", "-C", str(repo), "ls-files", "-co", "--exclude-standard", "-z"])
    files = set(x.decode() for x in files.split(b"\0") if x)
    root_files = {"COPYING", "README.md", "README-docker.md", "build_xpl.sh",
                  "build_release", "Dockerfile.win-lin", "cleanup_release", "plg_exclude.cfg"}
    sources = {}
    for relative in sorted(files):
        if "__pycache__" in Path(relative).parts or Path(relative).suffix == ".pyc":
            continue
        if relative not in root_files and not relative.startswith(("src/", "deps/")):
            continue
        path = repo / relative
        if not path.is_file() or path.is_symlink():
            raise RuntimeError(f"Invalid source input: {path}")
        if relative.startswith("src/") and (path.name == "CMakeLists.txt" or
                                            path.suffix.lower() not in (".md", ".txt")):
            original = compiled / relative
            data = path.read_bytes()
            for suffix in NOTICE_SUFFIXES:
                if data.endswith(suffix):
                    data = data[:-len(suffix)]
                    break
            if not original.is_file() or (original.read_bytes() != path.read_bytes() and
                                         original.read_bytes() != data):
                raise RuntimeError(f"Source differs from qualified build (not notice-only): {relative}")
            sources[relative] = {"compiled": sha(original), "provided": sha(path)}
        copy(path, target / relative)
    # Ignore only legacy in-source CMake output; current builds use .bpb-build.
    # Do not silently omit a real source from the source supplement.
    compiled_files = {p.relative_to(compiled).as_posix() for p in (compiled / "src").rglob("*")
                      if p.is_file() and p.suffix.lower() in (".c", ".cpp", ".h", ".hpp", ".inc", ".cmake")
                      and not p.relative_to(compiled).as_posix().startswith("src/CMakeFiles/")
                      and p.relative_to(compiled).as_posix() != "src/cmake_install.cmake"}
    if not compiled_files <= sources.keys():
        raise RuntimeError(f"Missing compiled source files: {compiled_files - sources.keys()}")
    json_file(target.parent / "compiled-source.json", sources)


def read_link(build, platform):
    lines = (build / "CMakeFiles/bp.dir/link.txt").read_text().splitlines()
    command = shlex.split(lines[-1])
    if not command or not command[0].endswith(("c++", "g++")):
        raise RuntimeError(f"Unexpected link driver: {command[:1]}")
    result = []
    for token in command[1:]:
        if token.startswith("@"):
            result.extend(shlex.split((build / token[1:]).read_text()))
        else:
            result.append(token)
    return result


def build_plan(build, platform, prefix, kit):
    destination = kit / platform
    support_dir = build / "support"
    support_command = shlex.split((support_dir / "CMakeFiles/bpb_support.dir/link.txt").read_text().splitlines()[0])
    support = support_command[3:]
    if support_command[1:3] != ["qc", "libbpb_support.a"]:
        raise RuntimeError("Unexpected support archive command")
    copies = []
    for item in support:
        relative = "support/" + item
        copy(support_dir / item, destination / relative)
        copies.append(relative)
    decoder = [name for name in copies if Path(name).name in ("minimp3.c.o", "minimp3.c.obj")]
    if len(decoder) != 1:
        raise RuntimeError("No unique original decoder object")
    openal = f"deps/{platform}/openal/lib/" + ("libOpenAL32.a" if platform == "win-64" else "libopenal.a")
    args = []
    output_next = False
    for token in read_link(build, platform):
        if output_next:
            args.append("@OUTPUT@")
            output_next = False
            continue
        if token == "-o":
            args.append(token)
            output_next = True
        elif token.startswith(("-Wl,-Map,", "-Wl,-map,")):
            args.append(token.rsplit(",", 1)[0] + ",@WORK@/BetterPushback.map")
        elif token == "support/libbpb_support.a":
            args.append("@SUPPORT@")
        elif token.startswith("CMakeFiles/bp.dir/"):
            copy(build / token, destination / token)
            args.append(f"@KIT@/{platform}/{token}")
        else:
            normalized = token.replace(str(prefix) + "/", "@KIT@/deps/")
            # Docker records the independent dependency mount as /deps.
            if normalized.startswith("/deps/"):
                normalized = "@KIT@" + normalized
            if normalized == "@KIT@/" + openal:
                normalized = "@OPENAL@"
            if normalized.startswith("/") or normalized.startswith("-F/"):
                raise RuntimeError(f"Unresolved absolute link input: {token}")
            args.append(normalized)
    if args.count("@SUPPORT@") != 1 or args.count("@OPENAL@") != 1 or args.count("@OUTPUT@") != 1:
        raise RuntimeError("Unexpected link plan component inventory")
    arch = {"mac-64": ["-arch", "x86_64", "-arch", "arm64"], "linux-64": ["-fPIC"],
            "win-64": []}[platform]
    flags = ["-O3", "-DNDEBUG", "-DDEBUG", "-std=gnu11", "-fvisibility=hidden", "-fwrapv",
             "-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64", *arch]
    json_file(destination / "link.json", {"support_objects": copies, "decoder_object": decoder[0],
              "decoder_flags": flags, "openal": openal, "link_args": args})


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--repo", type=Path, required=True)
    p.add_argument("--compiled-checkout", type=Path, required=True, help="checkout holding qualified .bpb-build")
    p.add_argument("--prefix", type=Path, required=True)
    p.add_argument("--notices", type=Path, required=True, help="qualified runtime package directory")
    p.add_argument("--output", type=Path, required=True, help="new external output directory")
    a = p.parse_args()
    repo, compiled, prefix, notices, output = (x.resolve() for x in
        (a.repo, a.compiled_checkout, a.prefix, a.notices, a.output))
    subprocess.run(["python3", str(repo / "deps/bootstrap.py"), "verify", "--prefix", str(prefix)], check=True)
    if output == repo or repo in output.parents:
        p.error("Output must be outside source checkout")
    output.mkdir(parents=True, exist_ok=False)
    versions = set()
    for platform in PLATFORMS:
        cache = (compiled / ".bpb-build" / platform / "CMakeCache.txt").read_text()
        entries = [line.split("=", 1)[1] for line in cache.splitlines()
                   if line.startswith("BPB_BUILD_VERSION:STRING=")]
        if len(entries) != 1 or not entries[0]:
            raise RuntimeError(f"Missing qualified build version: {platform}")
        versions.add(entries[0].removeprefix("v"))
    if len(versions) != 1:
        raise RuntimeError(f"Qualified build versions differ: {versions}")
    version = versions.pop()
    source, kit = output / "BetterPushback-source", output / "BetterPushback-relink"
    source.mkdir()
    kit.mkdir()
    product_sources(repo, compiled, source / "product")
    for line in (repo / "deps/manifest").read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        expected, _, relative = line.split("\t")
        if relative.startswith("headers/FF_A320/"):
            continue  # Unlicensed external ABI header; not needed by object relinking.
        item = prefix / relative
        if sha(item) != expected:
            raise RuntimeError(f"Dependency differs: {relative}")
        if relative.startswith(("sources/", "headers/mingw-std-threads/")):
            copy(item, source / "dependency-inputs" / relative)
        if not relative.startswith("sources/"):
            copy(item, kit / "deps" / relative)
    links = {}
    for platform in PLATFORMS:
        build_plan(compiled / ".bpb-build" / platform, platform, prefix, kit)
        artifact = compiled / XPL_DIRS[platform] / "BetterPushback.xpl"
        subprocess.run(["python3", str(repo / "deps/check_link_contract.py"), "--platform", platform,
                        "--artifact", str(artifact)], check=True)
        links[platform] = sha(artifact)
    for directory in (source, kit):
        for item in sorted((notices / "licenses").iterdir()):
            copy(item, directory / "licenses" / item.name)
        copy(notices / "THIRD_PARTY_NOTICES.md", directory / "THIRD_PARTY_NOTICES.md")
        copy(repo / "COPYING", directory / "COPYING")
        copy(repo / "deps/relink/README.md", directory / "README.md")
        json_file(directory / "release.json", {"version": version, "qualified_xpl_sha256": links,
                   "dependency_manifest_sha256": sha(repo / "deps/manifest")})
    copy(repo / "deps/manifest", kit / "dependency-manifest")
    copy(repo / "deps/relink/relink.py", kit / "relink.py")
    copy(repo / "deps/check_link_contract.py", kit / "check_link_contract.py")
    copy(repo / "deps/relink/rebuild_openal.sh", source / "rebuild_openal.sh")
    package(source, output / f"BetterPushback_V{version}_source.zip")
    package(kit, output / f"BetterPushback_V{version}_relink.zip")


if __name__ == "__main__":
    main()
