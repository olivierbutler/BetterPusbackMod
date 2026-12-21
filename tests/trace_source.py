"""Remove explicitly delimited observation-only additions for frozen oracles."""
import re


def without_trace(source):
    return re.sub(r"/\* BP_TRACE_BEGIN \*/\n.*?/\* BP_TRACE_END \*/\n", "", source,
                  flags=re.S)
