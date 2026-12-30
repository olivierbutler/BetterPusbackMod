#!/usr/bin/env python3
"""Assemble a fresh dependency prefix from a verified P4 seed and new TLS builds."""

import hashlib
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent
OLD = ROOT / "rollback-p4"
NEW = ROOT / "prefix"
LOCK = ROOT / "lock/candidate"
LOGICAL = "__bpb_static_tls__"
ARCHES = {"linux-64": ["linux-x64"], "win-64": ["win-x64"],
          "mac-64": ["mac-x64", "mac-arm64"]}


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def copy(source, target):
    if not source.is_file() or source.is_symlink():
        raise RuntimeError(f"Not a regular input: {source}")
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("xb") as out, source.open("rb") as inp:
        shutil.copyfileobj(inp, out)
    target.chmod(source.stat().st_mode & 0o777)


def stage(arch):
    return ROOT / "stage" / arch / LOGICAL


def main():
    original = LOCK / "manifest.p4"
    new_lock = LOCK / "manifest"
    if NEW.exists() or new_lock.exists():
        raise RuntimeError("Refusing to overwrite an existing candidate")
    if original.read_bytes() != (ROOT / "lock/manifest").read_bytes():
        raise RuntimeError("P4 lock snapshot differs")
    rows = {}
    for line in original.read_text().splitlines():
        if line and not line.startswith("#"):
            digest, source, dest = line.split("\t")
            if sha256(OLD / dest) != digest:
                raise RuntimeError(f"P4 rollback seed mismatch: {dest}")
            rows[dest] = (digest, source)

    # Preflight all four builds before constructing any new prefix. No header
    # changes are expected from replacing the installation directory alone.
    replacements = {}
    for platform, arches in ARCHES.items():
        prefix = f"{platform}/openssl/"
        old_headers = {p[len(prefix):] for p in rows if p.startswith(prefix + "include/")}
        for arch in arches:
            root = stage(arch)
            headers = {p.relative_to(root).as_posix() for p in (root / "include").rglob("*") if p.is_file()}
            if headers != old_headers:
                raise RuntimeError(f"Header inventory mismatch: {arch}: {headers ^ old_headers}")
            for h in headers:
                if sha256(root / h) != rows[prefix + h][0]:
                    raise RuntimeError(f"Header content drift: {arch}/{h}")
            for lib in ("lib/libssl.a", "lib/libcrypto.a"):
                data = (root / lib).read_bytes()
                if b"libacfutils/" in data or b"libacfutils\\" in data:
                    raise RuntimeError(f"Legacy path in {arch}/{lib}")
                if lib.endswith("libcrypto.a") and b"/__bpb_static_tls__/ssl" not in data:
                    raise RuntimeError(f"New logical path missing in {arch}/{lib}")
        for h in old_headers:
            replacements[prefix + h] = (arches, h)
        for lib in ("lib/libssl.a", "lib/libcrypto.a"):
            replacements[prefix + lib] = (arches, lib)

    NEW.mkdir()
    generated = {}
    for dest, (digest, source) in sorted(rows.items()):
        if dest not in replacements:
            copy(OLD / dest, NEW / dest)
            if sha256(NEW / dest) != digest:
                raise RuntimeError(f"Unchanged dependency drift: {dest}")
            generated[dest] = (digest, source)
            continue
        arches, subpath = replacements[dest]
        if len(arches) == 2 and subpath.endswith(".a"):
            target = NEW / dest
            target.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(["lipo", "-create", *(str(stage(a) / subpath) for a in arches),
                            "-output", str(target)], check=True)
        else:
            copy(stage(arches[0]) / subpath, NEW / dest)
        platform = dest.split("/")[0]
        generated[dest] = (sha256(NEW / dest),
                           f"rebuild/openssl-3.5.0/{platform}/{subpath}")

    with new_lock.open("x") as stream:
        stream.write("# BPB P5 TLS candidate: OpenSSL 3.5.0 independently rebuilt; P4 unchanged elsewhere\n")
        stream.write(f"# P4 manifest SHA-256: {sha256(original)}\n")
        stream.write(f"# build-one.sh SHA-256: {sha256(ROOT / 'build-one.sh')}\n")
        stream.write("# logical prefix: /__bpb_static_tls__; original atexit.patch; no shared or DSO\n")
        stream.write("# SHA-256\tprovenance path (P4 reference or independent rebuild output)\tindependent-prefix-relative path\n")
        for dest, (digest, source) in sorted(generated.items()):
            stream.write(f"{digest}\t{source}\t{dest}\n")
    changed = [p for p in rows if generated[p][0] != rows[p][0]]
    print(f"Candidate: {len(generated)} locked files; {len(replacements)} independent rebuild entries")
    print(f"Changed content: {len(changed)} files")
    print("\n".join(changed))
    print(f"Manifest: {new_lock}")
    print(f"Prefix: {NEW}")


if __name__ == "__main__":
    main()
