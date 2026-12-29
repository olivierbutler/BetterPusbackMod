#!/usr/bin/env python3
"""Exercise the startup classifier and both UI paths without starting BPB."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

from run_pushback_speed_tests import function
from wing_walker_source import without_wing_walker

repo = Path(__file__).resolve().parents[1]
lib = repo.parent / 'libacfutils'
source = without_wing_walker("bp.c", (repo / 'src/bp.c').read_text())
header = (repo / 'src/bp.h').read_text()
helpers = (lib / 'src/helpers.c').read_text()
parser = (lib / 'src/acfutils/parser_funcs.h').read_text()
acf = header[header.index('typedef struct {'):header.index('} acf_t;') + len('} acf_t;')]
cache = re.search(r'static struct \{\n    char path\[512\];\n    acf_t info;\n\} idle_aircraft;', source).group()
split = function(helpers.replace('char **\nstrsplit(', 'string_list\nstrsplit('), 'strsplit').replace('string_list', 'char **', 1)
idle = function(source.replace('static const acf_t *\nidle_aircraft_info(',
    'static acf_info_ptr\nidle_aircraft_info('), 'idle_aircraft_info').replace('acf_info_ptr', 'const acf_t *', 1)
fini = function(source, 'bp_fini')
end = fini.index('    if (!inited)\n        return;') + len('    if (!inited)\n        return;')
fini_idle = fini[:end].replace('void\nbp_fini', 'static void\nfini_idle', 1) + '\n}'
assert fini_idle.index('idle_aircraft.path[0]') < fini_idle.index('if (!inited)')

with tempfile.TemporaryDirectory(prefix='bpb-aircraft-visibility-') as tmp:
    tmp = Path(tmp)
    (tmp / 'aircraft_visibility_types.inc').write_text(acf + '\n' + cache)
    (tmp / 'aircraft_visibility.inc').write_text('\n\n'.join((
        function(parser.replace('UNUSED_ATTR static void', 'static void'), 'strip_space'),
        split, function(helpers, 'free_strlist'),
        function(source, 'read_acf_model_flags'), function(source, 'read_acf_file_info'),
        idle, function(source, 'acf_is_airliner'), fini_idle, function(source, 'main_intf'))))
    exe = tmp / 'aircraft_visibility_test'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-D_GNU_SOURCE',
        '-Wall', '-Wextra', '-Werror', f'-I{tmp}',
        str(repo / 'tests/aircraft_visibility_test.c'), '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe), str(tmp / 'airliner.acf'), str(tmp / 'other.acf')], check=True)
