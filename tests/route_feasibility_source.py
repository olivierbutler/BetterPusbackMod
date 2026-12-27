"""Remove only the reviewed route-admission and idle-init fixes for source guards."""
import json
from pathlib import Path

from airport_cache_source import without_airport_cache
from plan_retention_source import without_plan_retention

DELTA = json.loads(Path(__file__).with_name('route_feasibility_delta.json').read_text())


def without_route_feasibility(name, source):
    # Undo #90, then the hash-checked #89 cache, before the older route changes.
    source = without_plan_retention(name, source)
    source = without_airport_cache(Path(__file__).resolve().parents[1],
                                   "src/" + Path(name).name, source)
    for before, after in reversed(DELTA.get(Path(name).name, [])):
        assert source.count(after) == 1, (name, after[:120])
        source = source.replace(after, before, 1)
    return source
