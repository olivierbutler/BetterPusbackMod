#!/usr/bin/env python3
"""Generate an X-Plane 737NG Maintenance Toolkit manifest from an official ZIP."""

import argparse
import hashlib
import json
import re
import stat
import struct
import zipfile
from pathlib import Path

ROOT = "BetterPushback"
VERSION_MARKER = "skunkcrafts_updater.cfg"
XPLS = {f"{platform}_x64/BetterPushback.xpl" for platform in ("win", "lin", "mac")}
# GitHubToolPackageReleaseSource limits, including explicit directory entries.
MAX_ENTRIES = 4096
MAX_ARCHIVE = 256 * 1024**2
MAX_EXPANDED = 512 * 1024**2
MAX_MANIFEST = 2 * 1024**2
RESERVED = re.compile(r"(?:CON|PRN|AUX|NUL|COM[1-9\u00b9\u00b2\u00b3]|LPT[1-9¹²³])", re.IGNORECASE)


def sha256(stream):
    digest = hashlib.sha256()
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(chunk)
    return digest.hexdigest()


def member_path(info):
    # zipfile can normalize backslashes on Windows and truncate at NUL.
    raw = info.orig_filename
    parts = raw.removesuffix("/").split("/")
    if parts[0] != ROOT or (len(parts) == 1 and not info.is_dir()):
        raise ValueError(f"Expected {ROOT}/ root: {raw!r}")
    for part in parts:
        if (not part or part.endswith((" ", "."))
                or re.search(r'[\x00-\x1f<>:"\\|?*]', part)
                or RESERVED.fullmatch(part.split(".")[0].rstrip())):
            raise ValueError(f"Unsafe ZIP member: {raw!r}")
    kind = stat.S_IFMT(info.external_attr >> 16)
    if (kind not in (0, stat.S_IFDIR if info.is_dir() else stat.S_IFREG)
            or info.flag_bits & 1 or info.external_attr & 0x400  # Windows reparse point
            or info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)
            or (info.is_dir() and info.file_size)):
        raise ValueError(f"Unsupported ZIP member: {raw!r}")
    return "/".join(parts[1:])


def check_xpl(path, stream, size):
    """Check executable headers and bounds, not runtime loadability."""
    header = stream.read(64)
    if len(header) != 64:
        raise ValueError(f"Truncated platform binary: {path}")
    if path.startswith("win_"):
        offset = struct.unpack_from("<I", header, 60)[0]
        if header[:2] == b"MZ" and 64 <= offset <= size - 26:
            stream.seek(offset)
            pe = stream.read(26)
            sections = struct.unpack_from("<H", pe, 6)[0]
            optional_size = struct.unpack_from("<H", pe, 20)[0]
            if (pe.startswith(b"PE\0\0\x64\x86") and pe[24:] == b"\x0b\x02"
                    and sections and optional_size >= 112
                    and offset + 24 + optional_size + sections * 40 <= size):
                return
    elif path.startswith("lin_"):
        if header[:6] == b"\x7fELF\x02\x01" and header[16:20] == b"\x03\0\x3e\0":
            offset = struct.unpack_from("<Q", header, 32)[0]
            stride, count = struct.unpack_from("<HH", header, 54)
            if stride == 56 and count and 64 <= offset <= size - stride * count:
                return
    elif header[:8] == b"\xca\xfe\xba\xbe\0\0\0\x02":
        # Official macOS XPLs are universal Mach-O bundles (x86_64 + arm64).
        cpus = set()
        end = 48
        slices = sorted((struct.unpack_from(">IIIII", header, pos) for pos in (8, 28)),
                        key=lambda item: item[2])
        for cpu, _, offset, length, _ in slices:
            if offset < end or length < 32 or offset + length > size:
                break
            stream.seek(offset)
            magic, actual, _, kind, count, commands = struct.unpack("<6I", stream.read(24))
            if (magic != 0xfeedfacf or actual != cpu or kind != 8 or not count
                    or not 8 * count <= commands <= length - 32):
                break
            cpus.add(cpu)
            end = offset + length
        if cpus == {0x01000007, 0x0100000c}:
            return
    raise ValueError(f"Invalid platform binary: {path}")


def build_manifest(archive_path, release_tag, channel):
    if not re.fullmatch(r"v[0-9]+\.[0-9]+(?:\.[0-9]+)?", release_tag):
        raise ValueError(f"Unsupported release tag: {release_tag!r}")
    if channel not in ("stable", "beta"):
        raise ValueError("Expected stable or beta")
    version = release_tag[1:]
    if archive_path.name != f"BetterPushback_V{version}.zip":
        raise ValueError("Archive name does not match the release tag")

    files = {}
    paths = {}
    explicit = set()
    with archive_path.open("rb") as source:
        if source.seek(0, 2) > MAX_ARCHIVE:
            raise ValueError("Archive exceeds the Toolkit size limit")
        source.seek(0)
        archive_hash = sha256(source)
        size = source.tell()
        with zipfile.ZipFile(source) as archive:
            if (len(archive.infolist()) > MAX_ENTRIES
                    or sum(info.file_size for info in archive.infolist()) > MAX_EXPANDED):
                raise ValueError("Archive exceeds the Toolkit entry or expanded size limit")
            for info in archive.infolist():
                path = member_path(info)
                if path in explicit:
                    raise ValueError(f"Duplicate ZIP member: {path}")
                explicit.add(path)
                # Include implicit parents to catch file/directory and case collisions.
                parts = path.split("/")
                for index in range(1, len(parts) + 1):
                    prefix = "/".join(parts[:index])
                    entry = (prefix, index < len(parts) or info.is_dir())
                    if paths.setdefault(prefix.casefold(), entry) != entry:
                        raise ValueError(f"Conflicting ZIP member: {path}")
                if info.is_dir():
                    continue

                with archive.open(info) as stream:
                    if path in XPLS:
                        check_xpl(path, stream, info.file_size)
                    if path == VERSION_MARKER:
                        if info.file_size > 65536:
                            raise ValueError("Oversized version marker")
                        lines = stream.read().decode("utf-8-sig").splitlines()
                        versions = [line.partition("|")[2] for line in lines if line.startswith("version|")]
                        if versions != [version]:
                            raise ValueError(f"Version marker does not match {release_tag}")
                    stream.seek(0)
                    files[path] = {"path": path, "size": info.file_size, "sha256": sha256(stream)}

    missing = (XPLS | {VERSION_MARKER}) - files.keys()
    if missing:
        raise ValueError(f"Missing required files: {', '.join(sorted(missing))}")

    return {
        "schemaVersion": 1,
        "packageId": "olivierbutler.betterpushback",
        "packageVersion": version,
        "releaseTag": release_tag,
        "channel": channel,
        "repository": "https://github.com/olivierbutler/BetterPusbackMod",
        "installScope": "xPlaneInstallation",
        "targetPath": f"Resources/plugins/{ROOT}",
        "supportedProducts": ["zibo-737ng", "levelup-737ng"],
        "restartRequired": True,
        "archive": {
            "fileName": archive_path.name,
            "rootPath": ROOT,
            "size": size,
            "sha256": archive_hash,
        },
        # BPB keeps user preferences and saved routes outside the plugin directory.
        "protectedPaths": [],
        "files": [files[path] for path in sorted(files)],
    }


def encode_manifest(manifest):
    encoded = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    if len(encoded) > MAX_MANIFEST:
        raise ValueError("Manifest exceeds the Toolkit size limit")
    return encoded


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--release-tag", required=True)
    parser.add_argument("--channel", choices=("stable", "beta"), required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if args.output.exists() and args.output.samefile(args.archive):
        parser.error("Output must not overwrite the release ZIP")
    manifest = build_manifest(args.archive, args.release_tag, args.channel)
    encoded = encode_manifest(manifest)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(encoded)
    print(f"Wrote {args.output} with {len(manifest['files'])} verified file entries.")


if __name__ == "__main__":
    main()
