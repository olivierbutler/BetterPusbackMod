"""Remove only the reviewed route-admission and idle-init fixes for source guards."""
import ast
import json
import re
from pathlib import Path

from airport_cache_source import without_airport_cache
from plan_retention_source import without_plan_retention
from plugin_exclusion_source import without_plugin_exclusion

DELTA = json.loads(Path(__file__).with_name('route_feasibility_delta.json').read_text())


def without_route_feasibility(name, source):
    source = without_plugin_exclusion(name, source)
    # Older source oracles predate the tighter legacy cache match.
    if Path(name).name == "driving.c":
        current = """    /* Recall and replacement must not cross into a neighboring stand. */
    return (isfinite(route->hdg) && isfinite(anchor->hdg) &&
        vect3_dist(route->pos_ecef, anchor->pos_ecef) <= 1.0 &&
        fabs(rel_hdg(route->hdg, anchor->hdg)) <= 1.0);"""
        previous = """    return (vect3_dist(route->pos_ecef, anchor->pos_ecef) <= 30 &&
        fabs(rel_hdg(route->hdg, anchor->hdg)) <= 10);"""
        comment = "apply the pose limits separately."
        assert source.count(current) == 1 and source.count(comment) == 1
        source = source.replace(current, previous).replace(
            comment, "apply 1.13 tolerances separately.")
    # Undo #90, then the hash-checked #89 cache, before the older route changes.
    source = without_plan_retention(name, source)
    source = without_airport_cache(Path(__file__).resolve().parents[1],
                                   "src/" + Path(name).name, source)
    for before, after in reversed(DELTA.get(Path(name).name, [])):
        assert source.count(after) == 1, (name, after[:120])
        source = source.replace(after, before, 1)
    return source


def catalog_ids(path):
    """Read both single-line and wrapped gettext keys without modifying the catalog."""
    for key in re.findall(r'(?m)^msgid[ \t]+("[^\n]*"(?:\n[ \t]*"[^\n]*")*)',
                          path.read_text(encoding="utf-8-sig")):
        yield "".join(ast.literal_eval(line.strip()) for line in key.splitlines())
