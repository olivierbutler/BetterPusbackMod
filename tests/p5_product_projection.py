"""Revert only the enumerated P5 include/diagnostic deltas for frozen tests."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PIN = "4f5b06b8b798541c6d73b691bf64936b5d2df59d"
PROJECTIONS = json.loads(
    (Path(__file__).with_suffix(".json")).read_text(encoding="utf-8"))
CONTRIBUTOR_NOTICE = "\n/* P5 include/diagnostic adaptation by wahltho (2026). */\n"


def reverse_p5(relative_path, source):
    path = Path(relative_path)
    if path.is_absolute():
        path = path.relative_to(ROOT)
    key = path.as_posix()
    if key not in PROJECTIONS and not key.startswith("src/"):
        key = "src/" + key
    if key in PROJECTIONS and source.endswith(CONTRIBUTOR_NOTICE):
        source = source[:-len(CONTRIBUTOR_NOTICE)]
    for edit in PROJECTIONS.get(key, []):
        if source.count(edit["after"]) != 1:
            raise AssertionError(f"{key}: P5 projection is not an exact unique match")
        source = source.replace(edit["after"], edit["before"], 1)
    return source


def verify():
    import subprocess
    for path in sorted(PROJECTIONS):
        current = (ROOT / path).read_text(encoding="utf-8")
        assert current.endswith(CONTRIBUTOR_NOTICE), path
        original = subprocess.check_output(
            ["git", "-C", str(ROOT), "show", f"{PIN}:{path}"]
        ).decode("utf-8")
        assert reverse_p5(path, current) == original, path
    print(f"P5 mechanical product projection: {len(PROJECTIONS)} files byte-identical")


if __name__ == "__main__":
    verify()
