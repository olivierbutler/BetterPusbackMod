"""Exact reversal of the plan-retention patch (#90) for frozen source oracles."""
import json
from pathlib import Path

DELTA = json.loads(Path(__file__).with_name("plan_retention_delta.json").read_text())


def without_plan_retention(path, source):
    for before, after in reversed(DELTA.get(Path(path).name, [])):
        assert source.count(after) == 1, (path, after[:120])
        source = source.replace(after, before, 1)
    return source
