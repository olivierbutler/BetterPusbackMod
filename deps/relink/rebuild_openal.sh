#!/usr/bin/env bash
# SPDX-License-Identifier: CDDL-1.0
# Rebuild the LGPL component from the source supplement, never the deployed XPL.
set -euo pipefail
if [[ $# != 3 ]]; then
    echo "Usage: bash rebuild_openal.sh {mac-64|linux-64|win-64} SOURCE_ROOT NEW_WORK_DIR" >&2
    exit 2
fi
platform=$1
input=$(cd "$2" && pwd -P)
mkdir "$3"
work=$(cd "$3" && pwd -P)
source_dir="$work/openal-soft-1.21.0"
files="$input/sources/openal-soft"
tar -xjf "$files/openal-soft-1.21.0.tar.bz2" -C "$work"
common=(-DLIBTYPE=STATIC -DALSOFT_EMBED_HRTF_DATA=ON -DALSOFT_UTILS=OFF
    -DALSOFT_EXAMPLES=OFF -DALSOFT_BACKEND_SNDIO=OFF -DALSOFT_BACKEND_JACK=OFF
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX="$work/install")
case "$platform" in
    mac-64)
        [[ $(uname) == Darwin ]]
        extra=(-DCMAKE_OSX_ARCHITECTURES='x86_64;arm64' -DCMAKE_OSX_DEPLOYMENT_TARGET=10.13
               -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
        archive=libopenal.a
        ;;
    linux-64)
        [[ $(uname) == Linux && $(uname -m) == x86_64 ]]
        (cd "$source_dir" && patch -p1 < "$files/cxx_standard.patch")
        extra=(-DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_C_FLAGS=-fno-gnu-unique
               -DCMAKE_CXX_FLAGS=-fno-gnu-unique -DALSOFT_REQUIRE_ALSA=ON
               -DALSOFT_REQUIRE_PULSEAUDIO=ON)
        archive=libopenal.a
        ;;
    win-64)
        [[ $(uname) == Linux && $(uname -m) == x86_64 ]]
        cp -R "$input/headers/mingw-std-threads" "$source_dir/mingw_stdthreads"
        (cd "$source_dir" && patch -p1 < "$files/mingw_stdthreads.patch")
        # Match the original static MinGW build transformations, not a DLL.
        sed -i '/CMAKE_INSTALL_PREFIX/d' "$source_dir/XCompile.txt"
        sed -i '/dllexport/d' "$source_dir/CMakeLists.txt"
        extra=(-DHOST=x86_64-w64-mingw32 -DCMAKE_TOOLCHAIN_FILE="$source_dir/XCompile.txt"
               -DCMAKE_C_FLAGS=-fvisibility=hidden -DCMAKE_CXX_FLAGS=-fvisibility=hidden
               -DALSOFT_INSTALL=OFF)
        archive=libOpenAL32.a
        ;;
    *) echo "Unsupported platform: $platform" >&2; exit 2 ;;
esac
if [[ -n ${BPB_OPENAL_EXTRA_PATCH:-} ]]; then
    # Optional recipient modification, after the original release patches.
    extra_patch=$(cd "$(dirname "$BPB_OPENAL_EXTRA_PATCH")" && pwd -P)/$(basename "$BPB_OPENAL_EXTRA_PATCH")
    (cd "$source_dir" && patch -p1 < "$extra_patch")
fi
cmake -S "$source_dir" -B "$work/build" "${common[@]}" "${extra[@]}"
cmake --build "$work/build" --parallel "${BPB_RELINK_JOBS:-4}"
test -s "$work/build/$archive"
printf 'Replacement OpenAL archive: %s\n' "$work/build/$archive"
