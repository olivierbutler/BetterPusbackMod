"""Extract production callback definitions for the SDK-free cache fixtures."""
import re
import hashlib
import subprocess


_BASE = "d3a5ece0a92391c2993eabb326abad68eaee2054"
_PROJECTED = {
    "src/bp.c": "c801517321b48d6c9458483135a6f0fdd03ffb021936b01e4276a999910ba9b2",
    "src/tug.c": "65f8fc6d06c756f4ee1692da9d0b2748e306b746ac768d26dde9b7773051740e",
    "src/xplane.c": "09936f26fcab5829873e43fb9cf19226050ca60021e61f3bdfd24a8abc8db4e9",
    "src/bp_cam.c": "e5a55059be0373a6913e9e132ba0cf10d7b2640839327e742a62dc0a5e775f2f",
    "src/bp_cam.h": "97577cbe2912ea87f537e4465b05da05679a54fce053de3ddecefac1d9970fa0",
    "src/xplane.h": "e3d447f67b3ac77358bc735b970d3d15411a6a44577234adaa51f015a31392d5",
}


def without_airport_cache(repo, path, source):
    """Project only the exact reviewed cache integration out of old guards."""
    if path not in _PROJECTED:
        return source
    if path == "src/xplane.c" and "bp_airport_cache_prepared_message(" in source:
        # Reverse only the early logging change before checking the frozen #89 hash.
        start = """    cache_report(_("Checking airport cache"));
    cache_service = bp_airport_cache_start(bp_xpdir, plugin_binary, cache_force);
    if (cache_service != NULL) {
        // The first flight loop can arrive much later than synchronous loading.
        const char *prepared = bp_airport_cache_prepared_message(cache_service);
        if (prepared != NULL)
            logMsg(BP_INFO_LOG "Airport cache: %s", prepared);
"""
        poll = "    if (state != BP_CACHE_READY && message != NULL && message[0] != '\\0')"
        assert source.count(start) == source.count(poll) == 1
        source = source.replace(start, """    cache_service = bp_airport_cache_start(bp_xpdir, plugin_binary, cache_force);
    if (cache_service != NULL) {
        cache_report(_("Checking airport cache"));
""")
        source = source.replace(poll, "    if (message != NULL && message[0] != '\\0')")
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
