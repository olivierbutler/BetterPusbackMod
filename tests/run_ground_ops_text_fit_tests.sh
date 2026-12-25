#!/bin/sh
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_dir=$(CDPATH= cd -- "$test_dir/.." && pwd)
platform="-DAPL=0 -DIBM=0 -DLIN=1"
if [ "$(uname)" = Darwin ]; then
    platform="-DAPL=1 -DIBM=0 -DLIN=0"
fi
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT HUP INT TERM
cc -std=c99 -Wall -Wextra -Werror $platform -I"$repo_dir/src" \
    -c \
    "$repo_dir/src/ground_ops_state.c" -o "$test_root/state.o"
cc -std=c99 -Wall -Wextra -Werror $platform \
    -I"$repo_dir/src" -c \
    "$test_dir/intl_test_stub.c" -o "$test_root/intl_test_stub.o"
# Apple Clang warns about the vendored ImGui memcpy implementation.
cxxflags=""
if [ "$(uname)" = Darwin ]; then
    cxxflags="-Wno-nontrivial-memcall -Wno-uninitialized-const-pointer"
fi
c++ -std=c++11 -O1 -Wall -Wextra -Werror $cxxflags -I"$repo_dir/src" -I"$repo_dir/src/imgui" \
    "$test_dir/ground_ops_text_fit_test.cpp" "$test_root/state.o" \
    "$test_root/intl_test_stub.o" \
    "$repo_dir/src/imgui/imgui.cpp" "$repo_dir/src/imgui/imgui_draw.cpp" \
    "$repo_dir/src/imgui/imgui_widgets.cpp" "$repo_dir/src/imgui/imgui_tables.cpp" \
    -o "$test_root/text_fit"
"$test_root/text_fit" "$@"
