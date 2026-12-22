"""Extract production callback definitions for the SDK-free cache fixtures."""
import re
import hashlib
import subprocess


_BASE = "7e72c1254d5e1eebf651f40a3b341f489d06a1e4"
_PROJECTED = {
    "src/bp.c": "e8d2a9b931665b6412f3535d71e527bc5913c66b653351a04dac7d180a302794",
    "src/tug.c": "65f8fc6d06c756f4ee1692da9d0b2748e306b746ac768d26dde9b7773051740e",
    "src/xplane.c": "7a8201df8ed6e1e4caeb20da83a9826e0d9a8235122ea33314b59fddf7c7bd27",
    "src/bp_cam.c": "4683f59d8c9b9d8fa480ffedba8beb72b94ad807828e0b87b966d9cb91eb989a",
}


def without_airport_cache(repo, path, source):
    """Project only the exact reviewed cache integration out of old guards."""
    if path not in _PROJECTED:
        return source
    assert hashlib.sha256(source.encode()).hexdigest() == _PROJECTED[path], path
    return subprocess.check_output(["git", "show", f"{_BASE}:{path}"],
                                   cwd=repo, text=True)


def function(source, name):
    match = re.search(r'^(?:static\s+)?\w+\s*\*?\s+' + re.escape(name) +
                      r'\([^;{}]*\)\s*\{', source, re.M)
    assert match, name
    depth = 1
    for token in re.finditer(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|[{}]',
                            source[match.end():], re.S):
        depth += (token.group() == '{') - (token.group() == '}')
        if not depth:
            return source[match.start():match.end() + token.end()]
    raise AssertionError(name)
