#!/bin/sh
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_dir=$(CDPATH= cd -- "$test_dir/.." && pwd)
build_dir=$(mktemp -d)
trap 'rm -rf "$build_dir"' EXIT HUP INT TERM

cc -std=c11 -Wall -Wextra -Werror -I"$repo_dir/src" \
    "$repo_dir/src/wing_walker_logic.c" \
    "$test_dir/wing_walker_logic_test.c" \
    -lm \
    -o "$build_dir/wing_walker_logic_test"

"$build_dir/wing_walker_logic_test"

deps="${BPB_DEPS_ROOT:-$repo_dir/.bpb-deps}"
sdk="$deps/sdk/4.1.1/CHeaders/XPLM"
dep="$deps/linux-64"
platform="-DAPL=0 -DIBM=0 -DLIN=1"
link="-Wl,--gc-sections"
if [ "$(uname)" = Darwin ]; then
    dep="$deps/mac-64"
    platform="-DAPL=1 -DIBM=0 -DLIN=0"
    link="-Wl,-dead_strip"
fi
cc -std=c11 -ffunction-sections -fdata-sections -D_GNU_SOURCE -DDEBUG \
    -DXPLM200 -DXPLM210 -DXPLM300 -DXPLM400 \
    $platform -I"$sdk" -I"$repo_dir/src" -I"$dep/openal/include/AL" \
    -I"$dep/zlib/include" -I"$dep/png/include" \
    "$test_dir/wing_walker_lifecycle_test.c" "$repo_dir/src/wing_walker_logic.c" \
    "$repo_dir/src/support/geom.c" "$repo_dir/src/support/list.c" \
    "$repo_dir/src/support/math_support.c" "$repo_dir/src/support/strings.c" \
    "$link" -lm -o "$build_dir/wing_walker_lifecycle_test"
"$build_dir/wing_walker_lifecycle_test"
