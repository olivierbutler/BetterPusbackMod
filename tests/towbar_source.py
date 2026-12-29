"""Project the towbar and model-selection additions out of frozen fixtures.

The actual towbar branches are exercised separately, including the complete
brake and nosewheel publisher functions. Never update historical references
to the new implementation.
"""
import re
from towbar_finish_source import without_towbar_finish


def without_towbar(source):
    source = without_towbar_finish(source)
    # Keep the older motion and controller oracles pinned to their original
    # automatic selector; manual selection has its own integration cases.
    begin = '/* BP_TUG_SELECTION_BEGIN */'
    end = '/* BP_TUG_SELECTION_END */'
    assert source.count(begin) == source.count(end)
    source = re.sub(r'(?ms)^/\* BP_TUG_SELECTION_BEGIN \*/\n.*?'
                    r'^/\* BP_TUG_SELECTION_END \*/\n', '', source)
    assert begin not in source and end not in source
    source = source.replace(
        'if (requested == NULL && ti != NULL &&\n'
        '            (ti->anim_debug || ti->drive_debug ||',
        'if (ti != NULL && (ti->anim_debug || ti->drive_debug ||')
    if 'tug_info_select(' in source:
        source = source.replace('XPLMSpeakString(tug_unavailable_message());',
            'XPLMSpeakString("Pushback failure: no suitable tug for "\n'
            '                        "your aircraft.");')
    else:
        source = source.replace('XPLMSpeakString(tug_unavailable_message());',
            'XPLMSpeakString(_("Pushback failure: no suitable tug for your "\n'
            '                          "aircraft."));')
    begin = '/* BP_TOWBAR_BEGIN */'
    end = '/* BP_TOWBAR_END */'
    assert source.count(begin) == source.count(end)
    stripped = re.sub(r'(?ms)^/\* BP_TOWBAR_BEGIN \*/\n.*?'
                      r'^/\* BP_TOWBAR_END \*/\n', '', source)
    assert begin not in stripped and end not in stripped
    return stripped
