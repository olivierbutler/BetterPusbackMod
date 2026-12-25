# P5 OpenSSL 3.5.0 rebuild and qualification

This is the executed source-only TLS rebuild, not a rebuild of the entire
dependency stack. The OpenSSL build uses the two inputs below from the
verified P4 prefix, and only the pinned toolchains. Curl and all other
dependency bytes are unchanged. No reference checkout is needed. No product
source, CA bundle, cipher policy or TLS verification policy is changed.

| Input or recipe | SHA-256 |
| --- | --- |
| `../manifest.p4` | `4d6e066b95c4a9f4ca334e022207edf814d922459101827be505babfb4e7545b` |
| `sources/ssl/openssl-3.5.0.tar.bz2` in P4 seed | `6475b3a08e7b79632b88a93e5a5401c0ab8b376ea10d4797925598f2bd316ba4` |
| `sources/ssl/atexit.patch` in P4 seed | `4426a2bdfe95649bcebaa63133f84eb25c9bb52f0b97df507336a13b372f4a27` |
| `build-one.sh` (exact executed recipe) | `33fb340ac978d81b37c65e8efb4ed4a8f7d202f48f0fc6eb9401ded97c493be0` |
| `make-candidate.py` (assembly) | `a9c8a0db21a89c48ed11a56fa5fd0555b86de3bb99f2567a33202d5163ad3154` |
| `../manifest` (qualified new lock) | `29d876badcf4587288dc8b9dcebd84da54142c706204501a54e939c00b5ad72d` |

## Offline build

From the plugin checkout on macOS, with a pre-existing pinned Docker image,
Xcode, Rosetta, Python 3.11+ (assembly uses `hashlib.file_digest`), LLVM and
a verified P4 seed, choose a **fresh** workspace. Keep the P4 seed separate;
never rebuild into it. `prepare.sh` stages the exact preserved P4 bootstrap
and lock and verifies/copies all 1062 files from that seed. The build script
rechecks the two TLS input hashes before extracting or compiling anything.

```bash
R="$PWD/.bpb-deps/tls-rebuild"
P4="$PWD/.bpb-deps/tls/rollback-p4"
IMG=sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84
./deps/tls/prepare.sh "$R" "$P4"
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
pids=()
for a in mac-arm64 mac-x64; do
    bash "$R/build-one.sh" "$a" > "$R/logs/$a.log" 2>&1 &
    pids+=("$!")
done
for a in linux-x64 win-x64; do
    docker run --rm --platform linux/amd64 --pull never --network none \
        -v "$R:/tls" -w /tls "$IMG" bash /tls/build-one.sh "$a" \
        > "$R/logs/$a.log" 2>&1 &
    pids+=("$!")
done
failed=0
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
test "$failed" -eq 0 || exit 1
python3 -B "$R/make-candidate.py"
python3 -B "$R/lock/candidate/bootstrap.py" verify --prefix "$R/prefix" \
    --architectures --llvm-readobj /opt/homebrew/opt/llvm/bin/llvm-readobj
```

The recipe defaults to four jobs per architecture (`TLS_JOBS` can override
it on the host/container). The original parallel run took about 3m40s for
each Mac slice, 8m36s for Linux and 10m for Windows. Configuration uses
`no-shared no-dso no-tests no-docs`, `--prefix=/__bpb_static_tls__`,
`--openssldir=/__bpb_static_tls__/ssl`, `--libdir=lib`, hidden visibility,
the original lifecycle patch and platform flags. Installation uses `DESTDIR`
only. Never create `/__bpb_static_tls__` on the runtime host. The generated
Mac archives are merged from both independently built slices with `lipo`.
The assembler verifies the P4 seed, header inventory/content, and runtime
path strings before generating a separate prefix and provenance-aware lock.

Byte-identical replay uses the qualified binary prefix and `../bootstrap.py`,
not a promise that a later source build produces the same archive hashes.
Compiler/SDK differences, archive metadata and build dates can change them;
compare a newly generated lock and qualify any differences before approval.

## Offline differential tests

From the same workspace, link each probe with frozen P4 Curl and zlib and
either P4 or newly built OpenSSL. Run default configuration and explicit
`OPENSSL_CONF` in separate processes; the fixture is never installed. The
test generates a certificate and performs authenticated TLS 1.2/1.3 and
encrypted application-data exchange using in-memory BIOs, rejecting an
untrusted certificate and a wrong hostname. It does not connect to a server
or launch X-Plane. Curl version, features and configured CA paths are queried
at runtime; the handshake itself tests OpenSSL directly.

```bash
for side in oracle candidate; do
    for a in mac-arm64 mac-x64; do
        bash "$R/probe/build-probe.sh" "$a" "$side"
        bash "$R/probe/run-probe.sh" "$a" "$side" > "$R/logs/$a-$side.trace"
    done
    for a in linux-x64 win-x64; do
        docker run --rm --platform linux/amd64 --pull never --network none \
            -v "$R:/tls" -w /tls "$IMG" bash /tls/probe/build-probe.sh "$a" "$side"
    done
    docker run --rm --platform linux/amd64 --pull never --network none \
        -v "$R:/tls:ro" -w /tls "$IMG" bash /tls/probe/run-probe.sh linux-x64 "$side" \
        > "$R/logs/linux-x64-$side.trace"
done
```

Run `probe/run-win-probe.ps1 oracle` and `probe/run-win-probe.ps1 candidate`
in an independent Windows VM with access to the staged probe directory, and
capture stdout as `logs/win-x64-oracle.trace` and
`logs/win-x64-candidate.trace`. For example, with Parallels shared folders:

```bash
VM_NAME='Windows test VM'
GUEST_PROBE='C:\path\to\tls-rebuild\probe\run-win-probe.ps1'
for side in oracle candidate; do
    prlctl exec "$VM_NAME" powershell.exe -NoProfile -NonInteractive \
        -ExecutionPolicy Bypass -File "$GUEST_PROBE" "$side" \
        > "$R/logs/win-x64-$side.trace"
done
python3 -B "$R/probe/compare.py"
```

The comparison requires two passing traces per architecture, unchanged
non-path output and identical external defined-symbol/type inventories per
archive and slice. It requires the new logical default config path and the
same explicit override path. Linux was executed in the isolated amd64
container, Mac arm64 natively and x86_64 via Rosetta, Windows x64 under
Windows 11 ARM64 x64 emulation in the local VM.

## Qualified result and rollback

- 1062 locked files, 432 independent rebuild provenance entries; exactly four
  changed contents: three `libcrypto.a` archives and universal Mac `libssl.a`.
  All OpenSSL public headers and both Linux/Win `libssl.a` hashes match P4.
- All four runtime comparisons and all eight external-symbol inventories
  passed. Default TLS: security level 2, TLS 1.2/1.3, same cipher list;
  explicit fixture restricts to TLS 1.2 on both P4 and P5. Curl CA defaults
  remain Linux `/etc/ssl/certs/ca-certificates.crt` and `/etc/ssl/certs`,
  macOS `/etc/ssl/cert.pem`, Windows neither compiled path. OpenSSL's own
  compiled config/cert/engine/module paths intentionally use the new prefix.
  A custom file at the old implicit config path is no longer selected; use
  explicit `OPENSSL_CONF` for such a configuration.
- Candidate prefix and fresh seed replay verified all 1062 hashes and every
  archive/SDK architecture. No-seed and reference-only bootstraps failed
  explicitly; the original P4 seed failed the new archive hash preflight.
- Final isolated product links passed the unchanged mandatory link contract
  (integration owner): Mac 579/577 imports, Linux 593 subset/no NEEDED,
  Windows 516 subset. Independent TLS review passed. No simulator test or
  production deploy was performed.

Keep the qualified seed and a separate rollback seed paired with `../manifest.p4`.
The original bootstrap is preserved here as `bootstrap-p4.py` for explicit
rollback/seed preparation only; it is not the active bootstrap. Live external
prefix promotion is a separate operation by the integration owner. The
original production prefix was not overwritten by this rebuild.
