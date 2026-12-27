"""Remove explicitly delimited observation-only additions for frozen oracles."""
import json
import re
from pathlib import Path


def without_gear_trace(path, source):
    """Undo only the reviewed schema-2 additions for the older exact oracles."""
    changes = json.loads(Path(__file__).with_name("gear_trace_delta.json").read_text())
    for before, after in reversed(changes.get(Path(path).name, [])):
        assert source.count(after) == 1, (path, after[:90])
        source = source.replace(after, before, 1)
    return source


def without_trace(source):
    if "trace_read_gear_contact(" in source:
        source = without_gear_trace("bp.c", source)
    return re.sub(r"/\* BP_TRACE_BEGIN \*/\n.*?/\* BP_TRACE_END \*/\n", "", source,
                  flags=re.S)
