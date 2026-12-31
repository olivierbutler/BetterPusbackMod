#!/usr/bin/env python3
"""Exercise the actual towbar route, pin, force and stopping owners on the host."""
import os
import sys
from pathlib import Path
import subprocess
import tempfile

import run_pushback_speed_tests as fixture
from trace_source import without_trace

repo = fixture.repo
tests = repo / 'tests'
src = repo / 'src'


def tug_types(text):
    return text[text.index("typedef enum"):text.index("} tug_t;") + len("} tug_t;")]


with tempfile.TemporaryDirectory(prefix='bpb-finish-') as name:
    tmp = Path(name)
    fixture.prepare(tmp)
    bp = without_trace((src / 'bp.c').read_text(), keep_crawl=True)
    old = fixture.without_towbar(bp)
    # Reuse the speed harness's SDK doubles but restore the towbar types
    # and all motion owners from today's source, not a frozen comparison.
    data = tmp / 'speed_fixture.inc'
    types = data.read_text().replace(tug_types(fixture.source('tug.h')),
                                     tug_types((src / 'tug.h').read_text()))
    projected = fixture.struct(old, 'motion')
    assert types.count(projected) == 1
    types = types.replace(projected, fixture.struct(bp, 'motion'))
    data.write_text('#include "towbar_finish.h"\n#include "towbar_speed.h"\n'
                    '#include "towbar_route.h"\n' + types)
    names = """motion_factor motion_disarm_watch motion_reset bp_motion_fault_held
        motion_fault motion_invalid_sample motion_discontinuity motion_observation_valid
        motion_pilot_interrupt motion_progress motion_envelope motion_end_course_steer
        motion_terminal_steer motion_terminal_crawl_entry motion_fault_hold
        is_towbar towbar_manual_begin towbar_origin towbar_connection_pitch towbar_update
        towbar_limit_speed towbar_main_pos towbar_finish_aligned towbar_finish
        towbar_finish_pair towbar_finish_lead towbar_finish_approach
        tug_speed tug_rear2acf_nw turn_nosewheel turn_nosewheel_fast reorient_aircraft
        push_at_speed push_at_speed_fast bp_run_push corr_acf_pos nearing_end
        pb_step_pushing pb_step_stopping stopping_alignment bp_stop bp_delete_all_segs""".split()
    harness = (tests / 'pushback_speed_test.c').read_text()
    preamble = (harness[:harness.index("static float bp_run(")] +
                harness[harness.index('void XPLMSpeakString'):harness.index('static void *XPLMCreateFlightLoop')] +
                harness[harness.index('static bool_t bp_legacy_routes'):harness.index('#include "speed_controller.inc"')])
    setup = (tests / 'motion_lifecycle_test.h').read_text()

    def run(test, source, functions, tug_functions, extra=''):
        (tmp / 'finish_fixture.inc').write_text(
            preamble + extra + '\nint bp_xp_ver = 12450;\n' +
            fixture.definitions((src / 'tug.c').read_text(), tug_functions) +
            '\n' + fixture.definitions(source, functions) + '\n' +
            setup[:setup.index('static void tick(')])
        exe = tmp / 'finish'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-Wall', '-Wextra',
            '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable',
            '-DDEBUG', '-D_GNU_SOURCE', f"-DAPL={int(sys.platform == 'darwin')}",
            '-DIBM=0', f"-DLIN={int(sys.platform != 'darwin')}", '-DXPLM200=1',
            '-DXPLM300=1', '-DXPLM400=1', '-DSTEERING_FIXED=1', '-DFROZEN=0',
            '-DBP_ENABLE_RUNTIME_TELEMETRY=1', f'-I{tmp}', f'-I{src}', f'-I{tests}',
            f"-I{fixture.lib / 'src'}", f"-I{fixture.lib / 'SDK/CHeaders/XPLM'}",
            str(tests / test), str(fixture.lib / 'src/list.c'),
            '-lm', '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

    tug_functions = ('tug_set_pos', 'tug_set_steering')
    run('towbar_finish_test.c', bp, names, tug_functions)

    # Keep the actual frame owner and pin updates; there is no walker scene.
    draw = fixture.function(bp, 'draw_tugs')
    source = bp.replace(draw, draw[:draw.index('    if (bp_ls.wing_walker')] + '}\n')
    functions = names + """bp_run bp_gather draw_tugs motion_prepare_frame
        telemetry_begin_frame tug_pos_update pb_step_stopped
        fast_brake_handoff_active fast_brake_handoff_ready""".split()
    geom = (fixture.lib / 'src/geom.c').read_text()
    extra = '\n#define wing_walker_cancel_departure() ((void)0)\n'
    start = geom.index('const ellip_t wgs84 =')
    extra += geom[start:geom.index('};', start) + 2]
    extra += '\n' + fixture.definitions(geom, ('geo2ecef_mtr', 'vect3_sub',
                                                'vect3_abs', 'vect3_dist'))
    run('towbar_finish_pair_test.c', source, functions, tug_functions +
        ('tug_run', 'tug_run_impl', 'tug_run_attached', 'tug_is_stopped',
         'tug_lift_wall_off'), extra)
