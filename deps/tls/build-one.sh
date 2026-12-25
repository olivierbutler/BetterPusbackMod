#!/bin/bash
set -euo pipefail

root=$(cd "$(dirname "$0")" && pwd -P)
arch=${1:?architecture required}
jobs=${TLS_JOBS:-4}
logical=/__bpb_static_tls__
case "$arch" in
    linux-x64) target=linux-x86_64; extra=(-fPIC) ;;
    win-x64) target=mingw64; extra=(--cross-compile-prefix=x86_64-w64-mingw32-) ;;
    mac-x64) target=darwin64-x86_64-cc; extra=(-mmacosx-version-min=11.0) ;;
    mac-arm64) target=darwin64-arm64-cc; extra=(-mmacosx-version-min=11.0) ;;
    *) echo "Unknown architecture: $arch" >&2; exit 1 ;;
esac

# Only the separately locked OpenSSL tarball and lifecycle patch are inputs.
for file in openssl-3.5.0.tar.bz2 atexit.patch; do
    expected=$(awk -F '\t' -v f="sources/ssl/$file" '$3 == f { print $1 }' "$root/lock/manifest")
    actual=$(shasum -a 256 "$root/inputs/$file" | awk '{ print $1 }')
    test -n "$expected" && test "$expected" = "$actual"
done
work="$root/work/$arch"
stage="$root/stage/$arch"
test ! -e "$work" && test ! -e "$stage"
mkdir "$work" "$stage"
tar -xjf "$root/inputs/openssl-3.5.0.tar.bz2" -C "$work"
cd "$work/openssl-3.5.0"
patch -p1 < "$root/inputs/atexit.patch"

date -u
./Configure no-shared no-dso no-tests no-docs \
    --prefix="$logical" --openssldir="$logical/ssl" --libdir=lib \
    -fvisibility=hidden "${extra[@]}" "$target"
perl configdata.pm --dump > "$root/logs/$arch-configdata.txt"
make -j "$jobs" build_libs
make DESTDIR="$stage" install_dev
test -s "$stage$logical/lib/libssl.a"
test -s "$stage$logical/lib/libcrypto.a"
test -f "$stage$logical/include/openssl/configuration.h"
date -u
