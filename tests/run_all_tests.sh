#!/bin/sh
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_dir=$(CDPATH= cd -- "$test_dir/.." && pwd)
export BPB_DEPS_ROOT="${BPB_DEPS_ROOT:-$repo_dir/.bpb-deps}"
if [ "${BPB_TEST_MIGRATION:-0}" = 1 ]; then
    python3 "$test_dir/p5_product_projection.py"
fi

python3 "$test_dir/run_towbar_approach_tests.py"
python3 "$test_dir/run_reload_safety_tests.py"
python3 "$test_dir/run_plugin_exclusion_tests.py"
python3 "$test_dir/run_aircraft_visibility_tests.py"
python3 "$test_dir/run_route_feasibility_tests.py"
python3 "$test_dir/run_runtime_trace_tests.py"
python3 "$test_dir/run_pushback_speed_tests.py"
python3 "$test_dir/run_attached_motion_tests.py"
python3 "$test_dir/run_towbar_tests.py"
python3 "$test_dir/run_towbar_finish_tests.py"
python3 "$test_dir/run_manual_towbar_tests.py"
python3 "$test_dir/run_tug_failure_plan_tests.py"

for runner in \
    run_airport_cache_manifest_tests.sh \
    run_emergency_tow_tests.sh \
    run_gate_route_math_tests.sh \
    run_gate_route_slots_tests.sh \
    run_ground_ops_data_tests.sh \
    run_ground_ops_state_tests.sh \
    run_ground_ops_text_fit_tests.sh \
    run_interface_mode_tests.sh \
    run_translation_catalog_tests.sh \
    run_ui_click_sound_tests.sh \
    run_ground_ops_window_state_tests.sh \
    run_planner_cache_tests.sh \
    run_vehicle_physics_tests.sh \
    run_wing_walker_logic_tests.sh
do
    printf 'Running %s\n' "$runner"
    sh "$test_dir/$runner"
done

printf 'Running wing_walker_asset_test.py\n'
python3 "$test_dir/wing_walker_asset_test.py"

printf 'Running Fast parking-brake controller integration tests\n'
python3 "$test_dir/run_fast_brake_controller_tests.py"

printf 'Running nosewheel animation producer contract tests\n'
python3 "$test_dir/run_nosewheel_status_tests.py"

printf 'Running optional legacy route recall/save regression tests\n'
python3 "$test_dir/run_classic_route_tests.py"
python3 "$test_dir/run_route_projection_tests.py"

printf 'Running feature integration and preference migration tests\n'
python3 "$test_dir/run_feature_integration_tests.py"

printf 'Running in-plugin airport catalog tests\n'
python3 "$test_dir/run_airport_catalog_parser_tests.py"
python3 "$test_dir/run_airport_catalog_cache_tests.py"
python3 "$test_dir/run_airport_cache_shell_tests.py"
python3 "$test_dir/run_airport_cache_activation_tests.py"
python3 "$test_dir/run_airport_catalog_inprocess_tests.py"

printf 'Running runtime telemetry disabled test\n'
repo_dir=$(CDPATH= cd -- "$test_dir/.." && pwd)
telemetry_test_dir=$(mktemp -d)
trap 'rm -rf "$telemetry_test_dir"' EXIT HUP INT TERM
for test in motion_force_test motion_envelope_test; do
    printf 'Running %s\n' "$test"
    "${CC:-cc}" -std=c99 -Wall -Wextra -Werror -I"$repo_dir/src" \
        "$test_dir/$test.c" -lm -o "$telemetry_test_dir/$test"
    "$telemetry_test_dir/$test"
done
platform="-DAPL=0 -DIBM=0 -DLIN=1"
if [ "$(uname)" = Darwin ]; then
    platform="-DAPL=1 -DIBM=0 -DLIN=0"
fi
cc -std=c99 -Wall -Wextra -Werror $platform \
    -I"$repo_dir/src" \
    "$repo_dir/src/telemetry.c" "$test_dir/telemetry_disabled_test.c" \
    -lm -o "$telemetry_test_dir/telemetry_disabled_test"
"$telemetry_test_dir/telemetry_disabled_test" \
    "$telemetry_test_dir/must_not_exist.csv"

python3 "$test_dir/run_support_golden_tests.py"
if [ "${BPB_TEST_MIGRATION:-0}" = 1 ]; then
    python3 "$test_dir/run_support_controller_differential.py" --support-only --migration-parity
else
    python3 "$test_dir/run_support_controller_differential.py" --support-only
fi
printf 'All BetterPushback regression tests passed.\n'
