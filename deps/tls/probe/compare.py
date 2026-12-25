#!/usr/bin/env python3
"""Compare only expected runtime path deltas, and compare the static ABI."""

from collections import Counter
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
NM = os.environ.get("LLVM_NM", "llvm-nm")
ARCHES = {"mac-arm64": ("mac-64", "arm64"), "mac-x64": ("mac-64", "x86_64"),
          "linux-x64": ("linux-64", None), "win-x64": ("win-64", None)}


def symbols(path, arch=None):
    cmd = [NM, "--extern-only", "--defined-only", "--format=posix"]
    if arch:
        cmd += [f"--arch={arch}"]
    out = subprocess.check_output(cmd + [str(path)], text=True)
    names = Counter()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 2 and len(parts[1]) == 1:
            names[(parts[0], parts[1])] += 1
    if not names:
        raise RuntimeError(f"Empty external symbol inventory: {path}")
    return names


def trace(arch, side):
    lines = (ROOT / "logs" / f"{arch}-{side}.trace").read_text().splitlines()
    if lines.count("PASS") != 2 or any("FAILED" in line for line in lines):
        raise RuntimeError(f"Probe failed: {arch}/{side}")
    return lines


def main():
    for arch, (plat, mac_slice) in ARCHES.items():
        old, new = trace(arch, "oracle"), trace(arch, "candidate")
        old_config = [line for line in old if line.startswith("PATH config ")]
        new_config = [line for line in new if line.startswith("PATH config ")]
        if len(old_config) != 2 or len(new_config) != 2:
            raise RuntimeError(f"Incomplete configuration trace: {arch}")
        if "libacfutils/" not in old_config[0] or "/__bpb_static_tls__/ssl" not in new_config[0]:
            raise RuntimeError(f"Unexpected default configuration paths: {arch}")
        if new_config[1] != old_config[1] or "override.cnf" not in new_config[1]:
            raise RuntimeError(f"OPENSSL_CONF precedence differs: {arch}")
        if any("libacfutils/" in line for line in new if line.startswith("PATH ")):
            raise RuntimeError(f"Legacy runtime path: {arch}")
        if [line for line in old if not line.startswith("PATH ")] != [
                line for line in new if not line.startswith("PATH ")]:
            raise RuntimeError(f"TLS profile or handshake differential: {arch}")
        print(f"{arch}: 2 config modes; TLS/CA/cipher/verification traces identical")
        for archive in ("libssl.a", "libcrypto.a"):
            baseline = ROOT / "rollback-p4" / plat / "openssl/lib" / archive
            candidate = ROOT / "stage" / arch / "__bpb_static_tls__/lib" / archive
            a, b = symbols(baseline, mac_slice), symbols(candidate)
            if a != b:
                raise RuntimeError(f"Static ABI differs on {arch}/{archive}: "
                                   f"removed={a-b}; added={b-a}")
            print(f"{arch}: {archive}: {sum(a.values())} identical external definitions")


if __name__ == "__main__":
    main()
