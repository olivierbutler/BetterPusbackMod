"""Reverse only the xPilot guard for historical byte-for-byte comparisons."""
from pathlib import Path


def without_plugin_exclusion(path, source):
    include = '#include "plugin_exclusion.h"\n'
    if include not in source:
        return source
    edits = {
        "cfg.cpp": (
            '    if (bp_plugin_exclusion_protected(plg_signature) ||\n'
            '        (strstr(plg_signature, "pluginadmin") != NULL) ||\n',
            '    // excluding pluginadmin and Navigraph and BpB !!!!!\n'
            '    if ((strstr(plg_signature, "pluginadmin") != NULL) ||\n'),
        "bp_cam.c": (
            '        if (bp_plugin_exclusion_protected(plg_to_exclude)) {\n'
            '            logMsg(BP_INFO_LOG "Ignoring saved xPilot camera exclusion");\n'
            '            return;\n'
            '        }\n', ''),
        "bp.c": (
            '            if (bp_plugin_exclusion_protected(plg_to_exclude)) {\n'
            '                logMsg(BP_INFO_LOG "Ignoring saved xPilot aircraft exclusion");\n'
            '                return;\n'
            '            }\n', ''),
    }
    guard, original = edits[Path(path).name]
    assert source.count(include) == source.count(guard) == 1, path
    return source.replace(include, "").replace(guard, original)
