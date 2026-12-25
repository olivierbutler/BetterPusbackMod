#!/bin/sh
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_dir=$(CDPATH= cd -- "$test_dir/.." && pwd)
deps_dir=${BPB_DEPS_ROOT:-"$repo_dir/.bpb-deps"}
platform="-DAPL=0 -DIBM=0 -DLIN=1"
if [ "$(uname)" = Darwin ]; then
    platform="-DAPL=1 -DIBM=0 -DLIN=0"
fi
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT HUP INT TERM

cc -std=c99 -Wall -Wextra -Werror \
    -D_GNU_SOURCE $platform \
    -DXPLM200=1 -DXPLM300=1 -DXPLM400=1 \
    -I"$repo_dir/src" \
    -I"$deps_dir/sdk/4.1.1/CHeaders/XPLM" \
    "$test_dir/translation_catalog_test.c" \
    "$repo_dir/src/support/translate.c" "$repo_dir/src/support/avl.c" \
    "$repo_dir/src/support/strings.c" \
    -o "$test_root/translation_catalog_test"

"$test_root/translation_catalog_test" "$repo_dir"
