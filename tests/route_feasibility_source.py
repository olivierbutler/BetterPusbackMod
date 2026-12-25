"""Remove only the reviewed route-admission and idle-init fixes for source guards."""
import ast
import json
import re
from pathlib import Path

from plan_retention_source import without_plan_retention

DELTA = json.loads(Path(__file__).with_name('route_feasibility_delta.json').read_text())


def without_route_feasibility(name, source):
    # #90 was applied on top of these fixes, so it is undone first.
    source = without_plan_retention(name, source)
    for before, after in reversed(DELTA.get(Path(name).name, [])):
        assert source.count(after) == 1, (name, after[:120])
        source = source.replace(after, before, 1)
    return source


def catalog_ids(path):
    """Read both single-line and wrapped gettext keys without modifying the catalog."""
    for key in re.findall(r'(?m)^msgid[ \t]+("[^\n]*"(?:\n[ \t]*"[^\n]*")*)',
                          path.read_text(encoding="utf-8-sig")):
        yield "".join(ast.literal_eval(line.strip()) for line in key.splitlines())
