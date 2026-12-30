"""Remove only the reviewed 2x terminal alignment changes from frozen comparisons."""
from pathlib import Path
from towbar_finish_source import without_towbar_finish
from wing_walker_source import without_wing_walker


def without_terminal_crawl(path, source):
    source = without_towbar_finish(without_wing_walker(path, source))
    if Path(path).name != "bp.c":
        return source
    for block, count in (
        ("""    bool_t terminal_crawl;
""", 1),
        ("""            motion.terminal_crawl = B_FALSE;
""", 1),
        ("""    motion.terminal_crawl = B_FALSE;
""", 2),
        ("""static bool_t
motion_terminal_crawl_entry(const seg_t *last, double factor)
{
    if (factor != 2 || bp_xp_ver < 11000 || last == NULL ||
        last->type != SEG_TYPE_STRAIGHT || last->backward != bp.last_seg_is_back)
        return B_FALSE;
/* BP_TOWBAR_BEGIN */
    if (is_towbar())
        return B_FALSE;
/* BP_TOWBAR_END */
    const double speed = last->backward ? -bp.cur_pos.spd : bp.cur_pos.spd;
    return speed >= SPEED_COMPLETE_THRESH &&
        speed <= factor * CRAWL_SPEED(bp_xp_ver, &bp.veh);
}

""", 1),
        ("""        /* Route consumption can free the tail. Only keep the decision. */
        const bool_t terminal_crawl = !push_manual.active && !push_manual.requested &&
            motion_terminal_crawl_entry(list_tail(&bp.segs), motion_factor());
""", 1),
        ("""            motion.terminal_crawl = terminal_crawl;
""", 1),
        ("""        /* Do not accelerate back to 1.2 m/s just to center the steering. */
        if (factor == 2 && motion.terminal_crawl && isnan(bp.last_hdg) && steer == 0) {
            const double alignment_speed_mps = 0.25;
            speed = copysign(alignment_speed_mps, speed);
        }
""", 1),
    ):
        assert source.count(block) == count, block
        source = source.replace(block, "")
    return source
