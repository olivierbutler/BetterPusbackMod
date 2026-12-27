"""Reverse only the reviewed manual standstill changes from PR #95."""
import json
from pathlib import Path

DELTA = json.loads(Path(__file__).with_name("standstill_delta.json").read_text())


def without_standstill(path, source):
    key = "src/" + Path(path).name
    for before, after in reversed(DELTA.get(key, [])):
        assert source.count(after) == 1, (key, after[:120])
        source = source.replace(after, before, 1)
    return source
