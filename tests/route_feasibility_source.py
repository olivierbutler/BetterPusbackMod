"""Remove only the reviewed route-admission and idle-init fixes for source guards."""
import json
from pathlib import Path

DELTA = json.loads(Path(__file__).with_name('route_feasibility_delta.json').read_text())


def without_route_feasibility(name, source):
    for before, after in reversed(DELTA.get(Path(name).name, [])):
        assert source.count(after) == 1, (name, after[:120])
        source = source.replace(after, before, 1)
    return source
