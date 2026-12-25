#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
arch=${1:?architecture required}
side=${2:?oracle or candidate required}
case "$arch" in
    mac-arm64) depplat=mac-64; cc=cc; flags=(-arch arm64); oslibs=(-framework SystemConfiguration -framework CoreFoundation -framework CoreServices) ;;
    mac-x64) depplat=mac-64; cc=cc; flags=(-arch x86_64); oslibs=(-framework SystemConfiguration -framework CoreFoundation -framework CoreServices) ;;
    linux-x64) depplat=linux-64; cc=cc; flags=(); oslibs=(-pthread -ldl -lm) ;;
    win-x64) depplat=win-64; cc=x86_64-w64-mingw32-gcc; flags=(-DCURL_STATICLIB -static-libgcc); oslibs=(-lws2_32 -lcrypt32 -ladvapi32 -lbcrypt) ;;
    *) exit 2 ;;
esac
deps="$root/rollback-p4/$depplat"
case "$side" in
    oracle) ssl="$deps/openssl" ;;
    candidate) ssl="$root/stage/$arch/__bpb_static_tls__" ;;
    *) exit 2 ;;
esac
exe="$root/probe/$arch/$side"
mkdir -p "$(dirname "$exe")"
if [[ "$arch" == win-x64 ]]; then exe="$exe.exe"; fi
test ! -e "$exe"
"$cc" -std=c11 -O2 -Wall -Wextra -Werror ${flags[@]+"${flags[@]}"} \
    -I"$deps/curl/include" -I"$ssl/include" \
    "$root/probe/tls_probe.c" "$deps/curl/lib/libcurl.a" \
    "$ssl/lib/libssl.a" "$ssl/lib/libcrypto.a" "$deps/zlib/lib/libz.a" \
    "${oslibs[@]}" -o "$exe"
