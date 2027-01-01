/* KGRR: reverse arc followed by a 5.18 m tangent. This is a host plant,
 * not a simulator capture. Replay the cached WGS84 points in a local
 * tangent plane with a fixed, approximate grid rotation. */
#include "finish_fixture.inc"

enum probe {
    NORMAL, CHANGE, WET, LOSS, REJECT, LATE, PREP_CHANGE, PREP_WET,
    PREP_PAUSE, ACTIVE_PAUSE, PREP_STOP, ACTIVE_STOP, PAUSE_AT_JOINT
};

static vect2_t
project(vect3_t point, bool mirror)
{
    const double lat = DEG2RAD(42.88119677861795);
    const double lon = DEG2RAD(-85.52796278436918);
    double x = -sin(lon) * point.x + cos(lon) * point.y;
    double y = -sin(lat) * (cos(lon) * point.x + sin(lon) * point.y) +
        cos(lat) * point.z;
    vect2_t pos = vect2_rot(VECT2(x, y), -.32);
    if (mirror)
        pos.x = -pos.x;
    return pos;
}

static void
run(double f, int fps, double resistance, bool mirror, bool jitter,
    double offset, enum probe probe)
{
    reset_controller(f, true, 1);
    bp.step = PB_STEP_PUSHING;
    drs.acf_mass = 51649.0;
    motion.armed = f > 1;
    bp.acf.main_z = 1.43260658;
    bp.acf.nw_z = -14.3042641;
    bp.acf.tirrad = .347472012;
    bp.veh.wheelbase = bp.acf.main_z - bp.acf.nw_z;
    bp.veh.max_steer = 75;
    bp.veh.use_rear_pos = true;
    bp.veh.fixed_z_off = -bp.acf.main_z;
    info.lift_type = LIFT_TOWBAR;
    info.rear_z = -1.7;
    info.max_TE = 130000;
    info.mass = 13000;
    info.max_tow_fwd_speed = 2;
    info.max_steer = 35;
    info.max_fwd_speed = 6;
    info.max_rev_speed = 3;
    tug.veh.fixed_z_off = -1.7;
    bp.veh.max_fwd_spd = 2;
    tug.veh.max_fwd_spd = 6;
    tug.veh.max_rev_spd = 3;
    info.bar = (bp_bar_geometry_t){-3.3, .586100002, 4.479930830,
        -.220037629, -1, 12, 6, 60};
    tug.veh.wheelbase = 3.4;
    tug.veh.max_steer = 35;
    tug.bar.attached = true;
    assert(towbar_connection_pitch(&tug.bar.pitch));
    const double h0 = mirror ? 45.034546 : 314.965454;
    const double h1 = mirror ? 281 : 79;
    const double start_h = mirror ? 45 : 315;
    const vect3_t g0 = geo2ecef_mtr(GEO_POS3(42.88119677861795, -85.52796278436918, 0), &wgs84);
    const vect3_t g1 = geo2ecef_mtr(GEO_POS3(42.88060579696715, -85.52821286494553, 0), &wgs84);
    const vect3_t g2 = geo2ecef_mtr(GEO_POS3(42.88059713050179, -85.52827513581624, 0), &wgs84);
    const double length = vect3_dist(g1, g2);
    bp.cur_pos.hdg = h0;
    vect2_t main = towbar_main_pos();
    vect2_t p0 = VECT2(mirror ? -offset : offset, offset < 0 ? .18 : 0);
    vect2_t arc = vect2_add(p0, project(vect3_sub(g1, g0), mirror));
    vect2_t end = vect2_add(p0, project(vect3_sub(g2, g0), mirror));
    seg_t route[] = {
        {.type = SEG_TYPE_TURN, .backward = true, .start_pos = p0,
         .end_pos = arc, .start_hdg = start_h, .end_hdg = h1,
         .turn = {.r = 38.937, .right = mirror}},
        {.type = SEG_TYPE_STRAIGHT, .backward = true, .start_pos = arc,
         .end_pos = end, .start_hdg = h1, .end_hdg = h1, .len = length}
    };
    clear_route(&bp.segs);
    copy_route(&bp.segs, route, 2);
    seg_t *turn = list_head(&bp.segs), *line = list_tail(&bp.segs);
    tug.bar.sample_valid = true;
    double lead = towbar_finish_lead(turn);
    assert(lead > 0);
    line->backward = false;
    assert(!towbar_finish_lead(turn));
    line->backward = true;
    line->len = .5 * bp.veh.wheelbase;
    assert(!towbar_finish_lead(turn));
    line->len = length;
    line->start_hdg += 1;
    assert(!towbar_finish_lead(turn));
    line->start_hdg = h1;
    line->end_pos.x += .1;
    assert(!towbar_finish_lead(turn));
    line->end_pos = end;
    assert(towbar_finish_lead(turn) == lead);
    /* A short tail does not make an otherwise impossible entry feasible. */
    const double r = 33;
    turn->turn.r = r;
    turn->end_pos = vect2_add(p0, vect2_scmul(vect2_sub(
        vect2_norm(hdg2dir(start_h), mirror), vect2_norm(hdg2dir(h1), mirror)), r));
    line->start_pos = turn->end_pos;
    line->len = 1;
    line->end_pos = vect2_sub(line->start_pos, hdg2dir(h1));
    assert(towbar_finish_pair(turn, line));
    assert(!towbar_finish_lead(turn));
    turn->turn.r = 38.937;
    turn->end_pos = line->start_pos = arc;
    line->len = length;
    line->end_pos = end;
    bp.last_pos = bp.cur_pos;
    double v = 0, yaw = 0, brake_at = 0;
    bool crossed = false, injected = false, resumed = false;
    vect2_t normal = vect2_norm(hdg2dir(h1), mirror);
    vect2_t center = vect2_add(arc, vect2_scmul(normal, 38.937));
    for (int frame = 0; frame < 180 * fps; frame++) {
        const double dt = (jitter ? (frame % 7 ? .9 : 1.6) : 1.) / fps;
        bp.d_t = jitter && frame ? ((frame - 1) % 7 ? .9 : 1.6) / fps : 1. / fps;
        bp.cur_t += bp.d_t;
        drs.axial_force = drs.rot_force_N = drs.rot_force_M = 0;
        double rem = vect2_dotprod(vect2_sub(main, end), hdg2dir(h1));
        bp.d_pos.hdg = rel_hdg(bp.last_pos.hdg, bp.cur_pos.hdg);
        bp.d_pos.spd = bp.cur_pos.spd - bp.last_pos.spd;
        bp.d_pos.pos = vect2_sub(bp.cur_pos.pos, bp.last_pos.pos);
        drs.sim_time = bp.cur_t;
        drs.local_x = bp.cur_pos.pos.x;
        drs.local_z = -bp.cur_pos.pos.y;
        drs.hdg = bp.cur_pos.hdg;
        drs.local_vx = bp.cur_pos.spd * hdg2dir(drs.hdg).x;
        drs.local_vz = -bp.cur_pos.spd * hdg2dir(drs.hdg).y;
        bp.last_t = bp.cur_t - bp.d_t;
        if (!injected && (probe == PREP_CHANGE || probe == PREP_WET) &&
            motion.finish.tail > 0 && !motion.finish.active && rem < lead + 4) {
            injected = true;
            if (probe == PREP_CHANGE)
                line->start_hdg += .002;
            else
                drs.rwy_friction = RWY_FRICTION_POOR;
        }
        if (probe == PAUSE_AT_JOINT && motion.finish.tail > 0 && !injected) {
            /* Exercise the prepared controller at the segment boundary without
             * teleporting the physical plant across the contact guard. */
            assert(!motion.finish.active);
            vehicle_pos_t saved = bp.cur_pos;
            bp.cur_pos.pos = vect2_add(arc, vect2_scmul(hdg2dir(h1), bp.acf.main_z));
            bp.cur_pos.hdg = h1;
            bp.cur_pos.spd = -.2;
            assert(towbar_finish(turn, true, f, NULL));
            assert(list_count(&bp.segs) == 2 && !motion.finish.active);
            assert(!motion.fault && !op_complete && !brake_writes);
            bp.cur_pos = saved;
            finish_fixture();
            return;
        }
        if (!injected && probe >= PREP_PAUSE && motion.finish.tail > 0 &&
            (motion.finish.active ? rem < 16 && (probe == ACTIVE_PAUSE ||
                probe == ACTIVE_STOP) : rem < lead + 12 && (probe == PREP_PAUSE ||
                probe == PREP_STOP))) {
            injected = true;
            if (probe == PREP_STOP || probe == ACTIVE_STOP) {
                assert(bp_stop());
                assert(!motion.finish.tail && !motion.finish.active);
                assert(!list_head(&bp.segs) && !brake_writes && !motion.fault);
                pb_step_pushing();
                assert(bp.step == PB_STEP_STOPPING && !brake_writes);
                finish_fixture();
                return;
            }
            bp.pause_requested = true;
        }
        if (!injected && probe != NORMAL && motion.finish.active && rem < 16) {
            injected = true;
            if (probe == CHANGE)
                line->start_hdg += .002;
            if (probe == LOSS)
                drs.gear_on_ground = 0;
            if (probe == WET)
                drs.rwy_friction = RWY_FRICTION_POOR;
        }
        if (!injected && (probe == REJECT || probe == LATE) && rem <= lead) {
            /* Force a bad starting pose or a missed takeover, without
             * overriding the solver or injecting a controller result. */
            injected = true;
            double shift = probe == REJECT ? 3 : 2;
            vect2_t dir = probe == REJECT ? normal : hdg2dir(h1);
            main = vect2_sub(main, vect2_scmul(dir, shift));
            bp.cur_pos.pos = vect2_add(main, vect2_scmul(hdg2dir(drs.hdg), bp.acf.main_z));
            drs.local_x = bp.cur_pos.pos.x;
            drs.local_z = -bp.cur_pos.pos.y;
        }
        bp_run(0, 0, 0, NULL);
        if (bp.pause_requested) {
            assert(!motion.fault && bp.step == PB_STEP_PUSHING && !op_complete);
            assert(list_count(&bp.segs) == 2 && !brake_writes && !complete_messages);
            if (bp.pause_hold) {
                assert(motion.finish.tail == length && fabs(v) < SPEED_COMPLETE_THRESH);
                bp.pause_requested = false;
                resumed = true;
            }
        }
        if (motion.fault) {
            if (resumed)
                fprintf(stderr, "resume: %.1fx probe %d at %.3f m: %s\n", f, probe, rem, motion.fault);
            assert(!resumed && injected && bp.step == PB_STEP_PUSHING);
            assert(list_count(&bp.segs) == 2 && !op_complete && !brake_writes);
            assert(!complete_messages && !motion.finish.finished);
            if (probe == LOSS || fabs(v) < .005) {
                finish_fixture();
                return;
            }
        } else if (motion.finish.active) {
            assert(motion.finish.tail == length && bp.step == PB_STEP_PUSHING);
            assert(list_count(&bp.segs) == 2 && !op_complete && !brake_writes);
            assert(fabs(tug.cur_steer) <= 35.000001 && fabs(tug.bar.b) < BP_BAR_RAD(60));
            assert(fabs(tug.bar.request) <= BP_BAR_RAD(75));
            assert(fabs(tug.bar.speed) <= 1.11 * f + .001);
            double gap = rem > length ? fabs(vect2_dist(main, center) - 38.937) :
                fabs(vect2_dotprod(vect2_sub(main, arc), normal));
            assert(gap < .95);
            crossed |= rem < length;
            if (motion.finish.braking && !brake_at)
                brake_at = rem;
        }
        if (bp.step != PB_STEP_PUSHING) {
            assert((probe == NORMAL || resumed) && crossed && brake_at > 0);
            assert(!motion.fault && op_complete);
            assert(!list_head(&bp.segs) && vect2_dist(main, end) <= .25);
            assert(fabs(rel_hdg(bp.cur_pos.hdg, h1)) <= 1);
            assert(fabs(v) < .01 && bp.last_force == 0);
            if (bp.step == PB_STEP_STOPPED) {
                assert(complete_messages == 1 && brake_writes);
                finish_fixture();
                return;
            }
            assert(bp.step == PB_STEP_STOPPING && motion.finish.finished);
            assert(towbar_finish_aligned());
        }
        bp.last_pos = bp.cur_pos;
        double acc = drs.axial_force / drs.acf_mass - resistance;
        double u = v + drs.axial_force / drs.acf_mass * dt;
        double next = brake_writes ? 0 : copysign(fmax(0, fabs(u) - resistance * dt), u);
        /* The fault hold can cross zero within a single plant tick.
         * A successful approach must never reverse direction. */
        assert(next >= 0 || (motion.fault && fabs(next) < .005));
        double ds = (v + next) * (next == 0 && v > 0 && acc < 0 ? v / -acc : dt) / 2;
        yaw += (-ds / dt * tan(tug.bar.a) / bp.veh.wheelbase - yaw) *
            fmin(1, dt / .15);
        double dh = BP_BAR_DEG(yaw * dt);
        main = vect2_sub(main, vect2_scmul(hdg2dir(normalize_hdg(bp.cur_pos.hdg + dh / 2)), ds));
        bp.cur_pos.hdg = normalize_hdg(bp.cur_pos.hdg + dh);
        bp.cur_pos.pos = vect2_add(main, vect2_scmul(hdg2dir(bp.cur_pos.hdg), bp.acf.main_z));
        bp.cur_pos.spd = -(v = next);
    }
    assert(!"KGRR did not stop");
}

int
main(void)
{
    const int rates[] = {20, 30, 60, 120};
    const double resistance[] = {0, .08, .14};
    for (double f = 1; f <= 2; f += .5) {
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 3; j++)
                for (int m = 0; m < 2; m++)
                    for (int o = 0; o < 2; o++)
                        for (int k = 0; k < 2; k++)
                            run(f, rates[i], resistance[j], m, k, o ? -.09 : 0, NORMAL);
        for (enum probe p = CHANGE; p <= PAUSE_AT_JOINT; p++)
            run(f, 60, .08, false, false, 0, p);
        printf("KGRR %.1fx: 96 joint stops, 7 fault and 5 interruption cases passed\n", f);
    }
    return 0;
}
