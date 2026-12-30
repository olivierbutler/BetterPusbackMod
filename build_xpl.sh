#!/bin/bash

# CDDL HEADER START
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#
# CDDL HEADER END

# Copyright 2022 Saso Kiselkov. All rights reserved.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
HOST_OS="$(uname)"
CROSS_IMAGE="${LINUX_BUILD_IMAGE:-bpb-cross}"
full=0
notarize=0
ui_scale=OFF
telemetry=OFF
original_args=("$@")

while getopts "nfmth" o; do
	case "$o" in
	f) full=1 ;;
	n) notarize=1 ;;
	m) ui_scale=ON ;;
	t) telemetry=ON ;;
	h) cat << EOF
Usage: $0 [-fmtnh]
    -f : (macOS-only) also cross-compile Linux and Windows via pinned Docker
    -m : development build using the macOS Ground Operations scale
    -t : development build recording per-pushback telemetry CSV files
    -n : (macOS-only) codesign and notarize the resulting XPL (user.make required)
    -h : show help
Environment: BPB_DEPS_ROOT (default .bpb-deps beside the source), BPB_DRY_RUN=1 (plan only).
LINUX_BUILD_IMAGE selects the reviewed image from deps/README.md.
EOF
		exit 0 ;;
	*) exit 1 ;;
	esac
done
shift $((OPTIND - 1))
if [[ $# -ne 0 ]]; then
	echo "Unexpected arguments: $*" >&2; exit 1
fi
if [[ "$notarize" = 1 && ( "$HOST_OS" != Darwin || "${BPB_CROSS_ONLY:-0}" = 1 ) ]]; then
	echo "Codesigning and notarization require a native macOS build" >&2; exit 1
fi
if [[ "${BPB_PACKAGE_ONLY:-0}" = 1 && "$notarize" = 1 ]]; then
	echo 'Package validation cannot notarize prebuilt inputs' >&2; exit 1
fi

PLUGIN_ROOT="$SCRIPT_DIR"
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 9) else "Python 3.9 or later is required")'
: "${BPB_DEPS_ROOT:=$PLUGIN_ROOT/.bpb-deps}"
: "${BPB_BUILD_VERSION:=$(git -C "$PLUGIN_ROOT" describe --abbrev=0 --tags)}"
[[ -n "$BPB_BUILD_VERSION" ]] || { echo 'Missing source version tag' >&2; exit 1; }
: "${BPB_PACKAGE_DIR:=BetterPushback}"
# Only allow an output directory relative to the build checkout, including the
# fresh release staging directory. The same spelling is valid inside Docker.
if [[ "$BPB_PACKAGE_DIR" = /* || "/$BPB_PACKAGE_DIR/" = */../* || "/$BPB_PACKAGE_DIR/" = */./* ]]; then
	echo "Invalid BPB_PACKAGE_DIR: $BPB_PACKAGE_DIR" >&2; exit 1
fi
if [[ "$BPB_DEPS_ROOT" != /* || ! -d "$BPB_DEPS_ROOT" ]]; then
	echo "Missing independent dependency prefix: $BPB_DEPS_ROOT (see deps/README.md)" >&2; exit 1
fi
if [[ "${BPB_PACKAGE_ONLY:-0}" = 1 && ( "$BPB_PACKAGE_DIR" != .bpb-build/release.*/BetterPushback ||
    ! -f "$PLUGIN_ROOT/${BPB_PACKAGE_DIR%/BetterPushback}/package-inputs.sha256" ) ]]; then
	echo 'Package-only mode requires a seeded fresh release validation stage' >&2; exit 1
fi
if [[ "${BPB_DRY_RUN:-0}" != 1 && ! -f "$SCRIPT_DIR/deps/check_link_contract.py" ]]; then
	echo 'Missing mandatory deps/check_link_contract.py; no build or packaging allowed' >&2; exit 1
fi

run() {
	if [[ "${BPB_DRY_RUN:-0}" = 1 ]]; then
		printf '+ '; printf '%q ' "$@"; printf '\n'
	else
		"$@"
	fi
}

verify_deps() {
	"$SCRIPT_DIR/deps/build_deps.sh" verify --prefix "$BPB_DEPS_ROOT" --platform "$1"
}

if [[ "$HOST_OS" = Darwin ]]; then
	if [[ -z "${DEVELOPER_DIR:-}" && -d /Applications/Xcode.app/Contents/Developer ]]; then
		export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
	fi
	NCPU_COUNT=$(sysctl -n hw.ncpu 2>/dev/null || echo 1)
elif [[ "$HOST_OS" = Linux ]]; then
	NCPU_COUNT=$(getconf _NPROCESSORS_ONLN)
else
	echo "Unsupported platform: $HOST_OS" >&2; exit 1
fi
NCPUS="${BPB_JOBS:-$((NCPU_COUNT + 1))}"
CMAKE_OPTIONS=(
	-DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
	"-DBPB_DEPS_ROOT=$BPB_DEPS_ROOT"
	"-DBPB_BUILD_VERSION=$BPB_BUILD_VERSION"
	"-DBP_EMULATE_MAC_UI_SCALE=$ui_scale"
	"-DBP_ENABLE_RUNTIME_TELEMETRY=$telemetry"
)

# The Docker child contributes candidates to its parent's transaction, but
# cannot promote them. A direct Linux invocation owns its own transaction.
transaction_owner=1
if [[ -n "${BPB_XPL_TRANSACTION:-}" ]]; then
	if [[ "$HOST_OS" != Linux || "$BPB_XPL_TRANSACTION" != .bpb-build/xpl.* ||
	    "${BPB_XPL_TRANSACTION#.bpb-build/}" = */* || ! -f "$PLUGIN_ROOT/$BPB_XPL_TRANSACTION/in-progress" ]]; then
		echo 'Invalid parent XPL transaction' >&2; exit 1
	fi
	transaction_owner=0
	transaction="$BPB_XPL_TRANSACTION"
elif [[ "${BPB_DRY_RUN:-0}" = 1 ]]; then
	transaction=.bpb-build/xpl.DRY_RUN
else
	mkdir -p "$PLUGIN_ROOT/.bpb-build"
	lock="$PLUGIN_ROOT/.bpb-build/xpl.lock"
	if ! mkdir "$lock"; then
		echo "Another XPL build is active (or inspect stale lock $lock)" >&2; exit 1
	fi
	trap 'rmdir "$lock"' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	transaction=$(mktemp -d "$PLUGIN_ROOT/.bpb-build/xpl.XXXXXX")
	transaction="${transaction#"$PLUGIN_ROOT/"}"
	printf '%s\n' "$$" > "$PLUGIN_ROOT/$transaction/in-progress"
	printf 'XPL transaction: %s/%s\n' "$PLUGIN_ROOT" "$transaction"
fi
stage="$PLUGIN_ROOT/$transaction"

build_platform() {
	local platform="$1" outdir="$2" strip_tool="$3"
	shift 3
	local binary_dir="$PLUGIN_ROOT/.bpb-build/$platform"
	local artifact="$stage/$outdir/BetterPushback.xpl"
	if [[ "${BPB_PACKAGE_ONLY:-0}" != 1 ]]; then
		# A fresh output root prevents a failing compile or audit from replacing
		# the previously qualified output, even during clean-first.
		run cmake -S "$PLUGIN_ROOT/src" -B "$binary_dir" "${CMAKE_OPTIONS[@]}" \
			"-DBPB_PLUGIN_OUTPUT_ROOT=$stage" "$@"
		run cmake --build "$binary_dir" --clean-first --parallel "$NCPUS"
	else
		printf 'Packaging seeded XPL (no configure/build): %s\n' "$artifact"
		run mkdir -p "$stage/$outdir"
		run cp "$PLUGIN_ROOT/${BPB_PACKAGE_DIR%/BetterPushback}/inputs/$outdir/BetterPushback.xpl" "$artifact"
	fi
	if [[ "${BPB_DRY_RUN:-0}" != 1 && ! -s "$artifact" ]]; then
		echo "Build did not create $artifact" >&2; exit 1
	fi
	# Check the linked binary before strip or staging. A failed gate must not
	# reach the package even when the shared-library link itself succeeded.
	run python3 "$PLUGIN_ROOT/deps/check_link_contract.py" --platform "$platform" --artifact "$artifact"
	if [[ "$platform" = mac-64 ]]; then
		run "$strip_tool" -x "$artifact"
		if [[ "$notarize" = 1 ]]; then
			run make -C "$PLUGIN_ROOT" -f notarize/notarize.make "XP_PLUGIN=$transaction/$outdir/BetterPushback.xpl" notarize
		fi
	else
		run "$strip_tool" "$artifact"
	fi
	# Audit the exact bytes that will be promoted, including after stripping.
	run python3 "$PLUGIN_ROOT/deps/check_link_contract.py" --platform "$platform" --artifact "$artifact"
	run mkdir -p "$stage/package/$outdir"
	run cp "$artifact" "$stage/package/$outdir/"
}

check_cross_image() {
	local image_info
	image_info=$(docker image inspect "$CROSS_IMAGE" \
		--format '{{.Id}} {{.Architecture}} {{.Os}}')
	if [[ "$image_info" != "sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84 amd64 linux" ]]; then
		echo "Wrong cross-build image: $image_info; expected the reviewed amd64 Linux image in deps/README.md" >&2; exit 1
	fi
	CROSS_IMAGE="${image_info%% *}"
}

cross_build() {
	local args=()
	[[ "$ui_scale" = ON ]] && args+=(-m)
	[[ "$telemetry" = ON ]] && args+=(-t)
	# Resolve the image to a fixed ID. Mount only the BPB checkout and
	# read-only dependency prefix, never their common parent directories.
	run docker run --rm --platform linux/amd64 --pull never --network none \
		-e "BPB_BUILD_VERSION=$BPB_BUILD_VERSION" \
		-e BPB_DEPS_ROOT=/deps -e "BPB_PACKAGE_DIR=$BPB_PACKAGE_DIR" -e "BPB_JOBS=$NCPUS" \
		-e "BPB_PACKAGE_ONLY=${BPB_PACKAGE_ONLY:-0}" \
		-e "BPB_XPL_TRANSACTION=$transaction" \
		-v "$PLUGIN_ROOT:/work/BetterPusbackMod-main" -v "$BPB_DEPS_ROOT:/deps:ro" \
		-w /work/BetterPusbackMod-main "$CROSS_IMAGE" \
		bash ./build_xpl.sh ${args[@]+"${args[@]}"}
}

publish_xpls() {
	if [[ "${BPB_DRY_RUN:-0}" = 1 ]]; then
		printf '+ transactionally promote all qualified XPLs (%s) and package copies from %s\n' "$*" "$stage"
		return
	fi
	python3 - "$PLUGIN_ROOT" "$stage" "$BPB_PACKAGE_DIR" "$@" <<'PY'
import filecmp
import os
from pathlib import Path
import signal
import sys

root, stage, package = map(Path, sys.argv[1:4])
root = root.resolve()
ops = []
for platform in sys.argv[4:]:
    artifact = stage / platform / "BetterPushback.xpl"
    copy = stage / "package" / platform / artifact.name
    if not artifact.is_file() or not artifact.stat().st_size or not copy.is_file() or not filecmp.cmp(artifact, copy, shallow=False):
        raise SystemExit(f"Missing or inconsistent qualified candidate: {platform}")
    helper = "bpb-airport-cache.exe" if platform == "win_x64" else "bpb-airport-cache"
    for candidate, dest in ((artifact, root / platform), (copy, root / package / platform)):
        if not dest.resolve().is_relative_to(root):
            raise SystemExit(f"XPL publication destination escapes checkout: {dest}")
        dest.mkdir(parents=True, exist_ok=True)
        ops.append((candidate, dest / artifact.name))
        ops.append((None, dest / helper))
if len({dest for _, dest in ops}) != len(ops) or any(dest.is_dir() for _, dest in ops):
    raise SystemExit("Invalid or duplicate XPL publication destination")

previous = stage / "previous"
previous.mkdir()
backups, promoted = [], []
interrupted = []

def interrupt(signum, frame):
    interrupted.append(signum)

signal.signal(signal.SIGINT, interrupt)
signal.signal(signal.SIGTERM, interrupt)
try:
    for candidate, dest in ops:
        if os.path.lexists(dest):
            backup = previous / dest.relative_to(root)
            backup.parent.mkdir(parents=True, exist_ok=True)
            os.replace(dest, backup)
            backups.append((backup, dest))
        if candidate is not None:
            os.replace(candidate, dest)
            promoted.append((dest, candidate))
        if interrupted:
            raise InterruptedError(f"XPL promotion interrupted by signal {interrupted[0]}")
except BaseException as error:
    # Avoid a second interrupt while restoring the previous qualified set.
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    failures = []
    for source, dest in list(reversed(promoted)) + list(reversed(backups)):
        try:
            os.replace(source, dest)
        except OSError as rollback_error:
            failures.append(str(rollback_error))
    if failures:
        raise SystemExit(f"XPL rollback incomplete; inspect {stage}: {failures}") from error
    raise SystemExit(f"XPL promotion rolled back: {error}") from error
print(f"Promoted all qualified XPLs together; previous outputs retained at {previous}")
PY
}

if [[ "${BPB_CROSS_ONLY:-0}" = 1 || ( "$HOST_OS" = Darwin && "$full" = 1 ) ]]; then
	check_cross_image
	verify_deps all
fi
if [[ "${BPB_CROSS_ONLY:-0}" = 1 ]]; then
	cross_build
	requested=(win_x64 lin_x64)
elif [[ "$HOST_OS" = Darwin ]]; then
	if [[ "$full" != 1 ]]; then verify_deps mac-64; fi
	# Preserve the existing native compiler/SDK deployment policy. Explicit
	# universal architectures are required by the P4 dependency owner.
	build_platform mac-64 mac_x64 strip '-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64'
	requested=(mac_x64)
	if [[ "$full" = 1 ]]; then cross_build; requested+=(win_x64 lin_x64); fi
else
	if [[ "$full" = 1 ]]; then printf '%s\n' 'Option -f ignored on Linux (both targets are built)'; fi
	verify_deps win-64
	verify_deps linux-64
	build_platform win-64 win_x64 x86_64-w64-mingw32-strip \
		"-DCMAKE_TOOLCHAIN_FILE=$PLUGIN_ROOT/deps/mingw-x64.cmake"
	build_platform linux-64 lin_x64 strip
	requested=(win_x64 lin_x64)
fi
if [[ "$transaction_owner" = 1 ]]; then
	publish_xpls "${requested[@]}"
fi
