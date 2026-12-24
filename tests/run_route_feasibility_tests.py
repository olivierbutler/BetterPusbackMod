#!/usr/bin/env python3
"""Exercise the actual route admission owners without simulator I/O."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import run_pushback_speed_tests as fixture
from airport_cache_source import without_airport_cache
from route_feasibility_source import DELTA, without_route_feasibility
from manual_towbar_source import without_manual_towbar

repo = Path(__file__).resolve().parents[1]
lib = repo.parent / 'libacfutils'
driving = (repo / 'src/driving.c').read_text()
controller = (repo / 'src/bp.c').read_text()
camera = (repo / 'src/bp_cam.c').read_text()
xplane = (repo / 'src/xplane.c').read_text()
for name in DELTA:
    before = subprocess.check_output(['git', 'show',
        f'543cecd8fc60ba2babdafe6af788e2a20078c535:src/{name}'], cwd=repo, text=True)
    assert without_route_feasibility(name,
        without_manual_towbar(name, (repo / 'src' / name).read_text())) == before, name
message = re.search(r'const char \*\nbp_route_infeasible_message\(void\) \{[^}]+\}', controller).group()
close = fixture.function(camera, 'bp_cam_close')
guard = close[close.index('    /* Reject acceptance'):close.index('    if (bp_floop_nightlamp')]
assert guard.index('bp_delete_all_segs()') < len(guard)
assert close.index(guard) < close.index('gate_route_cache_save(')
assert close.index(guard) < close.index('plan_complete = (accept && list_head')
cancel = fixture.function(camera, 'bp_cam_cancel')
assert 'bp_cam_close(B_FALSE)' in cancel and 'bp_planner_cancel_notify()' in cancel
start = fixture.function(xplane, 'start_pb_handler_')
assert start.index('bp_cam_cancel()') < start.index('manual_bp_start()')
assert start.index('if (bp_cam_is_running())') < start.index('if (!bp_start())')
finish = fixture.function(controller, 'bp_complete')
assert finish.index('bp_cam_cancel()') < finish.index('bp_delete_all_segs()')
assert finish.index('manual_bp_stop()') < finish.index('if (!bp_started)')
assert 'bp_done_notify();' in finish[finish.index('if (!bp_started)'):finish.index('bp_started = B_FALSE')]
abort = fixture.function(xplane, 'abort_push_handler')
assert abort.index('slave_mode = B_FALSE') < abort.index('bp_done_notify()')
assert 'coupled_state_change()' not in abort
notify = fixture.function(xplane, 'bp_planner_cancel_notify')
assert 'start_after_cam = B_FALSE' in notify and 'enable_menu_items()' in notify
assert 'Pushback route is too tight for the current steering limits. Please replan.' in \
    (repo / 'data/po/strings.pot').read_text()

with tempfile.TemporaryDirectory(prefix='bpb-route-feasibility-') as tmp:
    tmp = Path(tmp)
    (tmp / 'route_feasibility.inc').write_text('\n'.join((
        fixture.constants(driving, 'SEG_TURN_MULT MIN_TURN_RADIUS'),
        fixture.definitions(driving, ('planner_min_turn_radius', 'route_geometry_feasible')),
        message,
        fixture.definitions(controller, ('bp_can_start', 'late_plan_end_cond', 'pb_step_connected')),
        fixture.definitions(camera, ('planner_route_select_saved', 'planner_route_accept_and_close')),
        'static bool_t admit_close(bool_t accept) {\n' + guard + '\nreturn B_TRUE;\n}',
    )))
    exe = tmp / 'route_feasibility_test'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
        '-DDEBUG', '-D_GNU_SOURCE', f'-DAPL={int(sys.platform == "darwin")}',
        '-DIBM=0', f'-DLIN={int(sys.platform != "darwin")}',
        '-DXPLM200=1', '-DXPLM300=1', '-DXPLM400=1',
        f'-I{repo / "src"}', f'-I{lib / "src"}', f'-I{lib / "SDK/CHeaders/XPLM"}', f'-I{tmp}',
        str(repo / 'tests/route_feasibility_test.c'), str(lib / 'src/list.c'),
        '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    # The movement fixture handles non-pointer return types.
    parse = fixture.function(driving.replace('static avl_tree_t *\nroutes_load(',
        'static route_table_ptr_t\nroutes_load(', 1), 'routes_load')
    (tmp / 'route_cache_parse.inc').write_text(parse.replace('route_table_ptr_t', 'avl_tree_t *', 1))
    for name in ('route_load', 'route_load_legacy', 'route_save', 'route_save_legacy'):
        owner = fixture.function(driving, name)
        assert re.search(r'(?:table|t) = routes_load\(\);\s*if \((?:table|t) == NULL\)\s*return;', owner), name
    exe = tmp / 'route_cache_parse_test'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-Wall', '-Wextra', '-Werror',
        f'-I{tmp}', str(repo / 'tests/route_cache_parse_test.c'), '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe), str(tmp / 'routes.dat')], check=True)
