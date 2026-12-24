"""Reverse only the three long-approach additions for frozen comparisons."""
from pathlib import Path

ADDITIONS = (
    """static double
towbar_long_approach(void)
{
    const double wheelbase = bp_ls.tug->veh.wheelbase;
    /* The 90-degree reverse turn uses the two-wheelbase lateral offset.
     * Leave three more wheelbases to straighten before the final approach. */
    const double turn_radius = 2 * wheelbase;
    const double alignment_run = 3 * wheelbase;
    return fmax(TUG_APPCH_LONG_DIST,
        bp_ls.tug->info->apch_dist + turn_radius + alignment_run);
}

""",
    """/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                p_start = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_long_approach()));
/* BP_TOWBAR_END */
""",
    """/* BP_TOWBAR_BEGIN */
            if (is_towbar())
                left_off = vect2_add(bp.cur_pos.pos, vect2_scmul(dir,
                    -bp.acf.nw_z + towbar_long_approach()));
/* BP_TOWBAR_END */
""",
)


def without_long_approach(path, source):
    if Path(path).name == "bp.c":
        for block in ADDITIONS:
            assert source.count(block) == 1, (path, block[:80])
            source = source.replace(block, "", 1)
    return source
