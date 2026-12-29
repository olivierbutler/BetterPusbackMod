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

lib="$repo_dir/../libacfutils"
sdk="$lib/SDK/CHeaders/XPLM"
platform="-DAPL=0 -DIBM=0 -DLIN=1"
link="-Wl,--gc-sections"
if [ "$(uname)" = Darwin ]; then
    platform="-DAPL=1 -DIBM=0 -DLIN=0"
    link="-Wl,-dead_strip"
fi
cc -std=c11 -ffunction-sections -fdata-sections -D_GNU_SOURCE -DDEBUG \
    -DXPLM200 -DXPLM210 -DXPLM300 -DXPLM400 \
    $platform -I"$sdk" -I"$repo_dir/src" -I"$lib/src" -I"$lib/OpenAL/include" \
    "$test_dir/wing_walker_lifecycle_test.c" "$repo_dir/src/wing_walker_logic.c" \
    "$lib/src/list.c" "$lib/src/geom.c" "$lib/src/math.c" "$lib/src/helpers.c" \
    "$link" -lm -o "$build_dir/wing_walker_lifecycle_test"
"$build_dir/wing_walker_lifecycle_test"
