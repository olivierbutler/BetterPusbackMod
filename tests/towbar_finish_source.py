"""Remove only the separately exercised final-arc controller from older fixtures."""
import re


def without_towbar_finish(source):
    begin = '/* BP_BAR_FINISH_BEGIN */'
    end = '/* BP_BAR_FINISH_END */'
    blocks = re.findall(r'(?ms)^/\* BP_BAR_FINISH_BEGIN \*/\n(.*?)'
                        r'^/\* BP_BAR_FINISH_END \*/\n', source)
    assert len(blocks) == source.count(begin) == source.count(end)
    for block in blocks:
        assert 'finish' in block
        assert not any(token in block for token in (
            'brakes_set(', 'pbrake_is_set(', 'trace_read_gear_contact(', 'dr_set'))
        source = source.replace(begin + '\n' + block + end + '\n', '', 1)
    return source
