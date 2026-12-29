"""Exact reversal of the manual-only patch for older frozen source oracles."""
import json
from pathlib import Path
from standstill_source import without_standstill
from towbar_approach_source import without_long_approach
from trace_source import without_gear_trace
from terminal_crawl_source import without_terminal_crawl

DELTA = json.loads(Path(__file__).with_name("manual_towbar_delta.json").read_text())


def without_manual_towbar(path, source):
    source = without_terminal_crawl(path, source)
    source = without_gear_trace(path, source)
    source = without_long_approach(path, source)
    key = "src/" + Path(path).name
    source = without_standstill(path, source)
    for before, after in reversed(DELTA.get(key, [])):
        assert source.count(after) == 1, (key, after[:120])
        source = source.replace(after, before, 1)
    return source
