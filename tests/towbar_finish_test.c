/* Closed-loop EFIV 7 replay. Only emitted forces move the simulated aircraft. */
#include "finish_fixture.inc"

static int count;
static double worst_distance, worst_heading, worst_rear, worst_gate;
static FILE *record;
enum probe { NORMAL, CONTACT, BAD_POSE, ROLLBACK, DRIFT, STOP, PAUSE, PILOT };
static enum probe probe;

/* Optional replay stream: the release fixture consumes measured pin
 * intervals, never a commanded angle substituted for a measurement. */
static void
observe(bool first, vect2_t main, double v)
{
    vehicle_pos_t p = bp.cur_pos, q = bp.last_pos;
    double prior = tug.bar.a;
    towbar_update(p.pos, p.hdg, false);
    if (!record)
        return;
    vect2_t pin = vect2_add(vect2_sub(p.pos, q.pos), vect2_scmul(
        vect2_sub(hdg2dir(p.hdg), hdg2dir(q.hdg)), -bp.acf.nw_z));
    vect2_t dir = hdg2dir(normalize_hdg(q.hdg + BP_BAR_DEG(prior)));
    double row[] = {first, main.x, main.y, BP_BAR_RAD(p.hdg), tug.bar.a,
        tug.bar.b, tug.bar.steer, v, tug.bar.request,
        vect2_dotprod(pin, dir) / bp.d_t,
        vect2_dotprod(pin, vect2_norm(dir, true)) / bp.d_t,
        BP_BAR_RAD(bp.d_pos.hdg), bp.d_t};
    assert(fwrite(row, sizeof(row), 1, record) == 1);
}

static void
run(double f, int fps, double lag, double resistance, bool mirror,
    bool jitter, double offset)
{
    reset_controller(f, true, 1);
    bp.step = PB_STEP_PUSHING;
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
    info.bar = (bp_bar_geometry_t){-3.3, .586100002, 4.479930830,
        -.220037629, -1, 12, 6, 60};
    tug.veh.wheelbase = 3.4;
    tug.veh.max_steer = 35;
    tug.bar.attached = true;
    assert(towbar_connection_pitch(&tug.bar.pitch));
    const double sign = mirror ? -1 : 1;
    const double h0 = normalize_hdg(sign * 42.6), h1 = normalize_hdg(sign * 317.6);
    bp.cur_pos.hdg = h0;
    bp.last_hdg = h1;
    vect2_t main = towbar_main_pos();
    vect2_t arc = {-6.6441722759127115 * sign, -7.2338195738255475};
    vect2_t end = {-6.771649061183108 * sign, -79.25698970235729};
    seg_t route[] = {
        {.type = SEG_TYPE_STRAIGHT, .start_pos = main, .end_pos = arc,
         .start_hdg = h0, .end_hdg = h0, .backward = true, .len = vect2_dist(main, arc)},
        {.type = SEG_TYPE_TURN, .start_pos = arc, .end_pos = end,
         .start_hdg = h0, .end_hdg = h1, .backward = true,
         .turn = {.r = 53.26, .right = !mirror}}
    };
    clear_route(&bp.segs);
    copy_route(&bp.segs, route, 2);
    bp.last_pos = bp.cur_pos;
    double v = 0, yaw = 0, brake_at = 0, peak = 0;
    bool shifted = false;
    for (int frame = 0; frame < 180 * fps; frame++) {
        const double dt = (jitter ? (frame % 7 ? .9 : 1.6) : 1.) / fps;
        bp.d_t = jitter && frame ? ((frame - 1) % 7 ? .9 : 1.6) / fps : 1. / fps;
        bp.cur_t += bp.d_t;
        drs.axial_force = drs.rot_force_N = drs.rot_force_M = 0;
        double rem = vect2_dotprod(vect2_sub(main, end), hdg2dir(h1));
        if (!shifted && offset && rem < 27.895) {
            vect2_t shift = vect2_scmul(vect2_norm(hdg2dir(h1), true), -offset);
            bp.last_pos.pos = vect2_add(bp.last_pos.pos, shift);
            bp.cur_pos.pos = vect2_add(bp.cur_pos.pos, shift);
            main = vect2_add(main, shift);
            shifted = true;
        }
        bp.d_pos.hdg = rel_hdg(bp.last_pos.hdg, bp.cur_pos.hdg);
        bp.d_pos.spd = bp.cur_pos.spd - bp.last_pos.spd;
        bp.d_pos.pos = vect2_sub(bp.cur_pos.pos, bp.last_pos.pos);
        observe(frame == 0, main, v);
        if (motion.finish.braking && v < .01 &&
            (probe == CONTACT || probe == BAD_POSE || probe == ROLLBACK)) {
            if (probe == CONTACT)
                drs.gear_on_ground = 0;
            if (probe == BAD_POSE)
                tug.bar.b = BP_BAR_RAD(3);
            if (probe == ROLLBACK)
                bp.cur_pos.spd = .03;
            pb_step_pushing();
            assert(motion.fault && bp.step == PB_STEP_PUSHING && !op_complete);
            assert(!brake_writes && drs.axial_force == 0 && list_head(&bp.segs));
            assert(bp_stop());
            motion_fault_hold();
            assert(motion.fault_handoff && bp.step == PB_STEP_STOPPING);
            finish_fixture();
            return;
        }
        if (motion.finish.braking && (probe == STOP || probe == PAUSE || probe == PILOT)) {
            if (probe == STOP) {
                assert(bp_stop() && !motion.finish.active && !list_head(&bp.segs));
                pb_step_pushing();
                assert(bp.step == PB_STEP_STOPPING);
                pb_step_stopping();
                assert(bp_telem.target_speed_raw_mps == 0 && !brake_writes);
            } else {
                if (probe == PAUSE)
                    bp.pause_requested = true;
                else
                    drs.lbrake = .6;
                pb_step_pushing();
                assert(!motion.fault && bp.step == PB_STEP_PUSHING &&
                    list_count(&bp.segs) == 1 && !brake_writes);
                if (probe == PILOT)
                    assert(!drs.axial_force && !bp.last_force);
                bp.pause_requested = false;
                drs.lbrake = 0;
                pb_step_pushing();
                assert(!motion.fault && motion.finish.braking &&
                    bp_telem.target_speed_raw_mps == 0);
            }
            finish_fixture();
            return;
        }
        if (!motion.fault)
            pb_step_pushing();
        peak = fmax(peak, fabs(tug.bar.speed) / (1.11 * f));
        assert(peak <= 1 && rem >= 0);
        assert(fabs(tug.cur_steer) <= 35.000001 && fabs(tug.bar.b) < BP_BAR_RAD(60));
        assert(fabs(tug.bar.request) <= BP_BAR_RAD(75));
        if (motion.fault || (motion.finish.tried && !motion.finish.active &&
            !motion.finish.finished)) {
            fprintf(stderr, "offset %.2f lag %.2f roll %.2f jitter %d: ", offset, lag, resistance, jitter);
            fprintf(stderr, "f=%.1f fps=%d t=%.2f rem=%.3f side=%.4f h=%.4f a=%.4f "
                "b=%.4f steer=%.4f v=%.4f brake=%.4f %s\n", f, fps,
                bp.cur_t - 100, rem, -vect2_dotprod(vect2_sub(main, end),
                vect2_norm(hdg2dir(h1), true)), BP_BAR_RAD(rel_hdg(h1, bp.cur_pos.hdg)),
                tug.bar.a, tug.bar.b, tug.cur_steer, v, brake_at,
                motion.fault ? motion.fault : "rejected");
            abort();
        }
        if (motion.finish.braking) {
            if (!brake_at)
                brake_at = rem;
            assert(bp_telem.target_speed_raw_mps == 0);
            if (v < SPEED_COMPLETE_THRESH) {
                assert(towbar_finish_aligned());
                worst_gate = fmax(worst_gate, vect2_dist(main, end));
            }
        }
        if (bp.step != PB_STEP_PUSHING) {
            assert(bp.step == PB_STEP_STOPPING && motion.finish.finished && op_complete);
            assert(list_head(&bp.segs) == NULL && brake_at > 0 && towbar_finish_aligned());
            assert(!brake_writes && !quaternion_writes);
            if (probe == DRIFT) {
                tug.bar.b = BP_BAR_RAD(3);
                pb_step_stopping();
                assert(motion.fault && bp.step == PB_STEP_STOPPING && !brake_writes);
                assert(bp_telem.target_speed_raw_mps == 0);
                finish_fixture();
                return;
            }
            assert(probe == NORMAL);
            double distance = vect2_dist(main, end);
            worst_distance = fmax(worst_distance, distance);
            worst_heading = fmax(worst_heading, fabs(rel_hdg(h1, bp.cur_pos.hdg)));
            worst_rear = fmax(worst_rear, peak);
            count++;
            if (!mirror && fps == 60 && lag && resistance == .08 && !offset)
                printf("EFIV %.1fx brake %.3f m, stop %.3f m, heading %.3f deg, "
                    "nose %.3f deg, joint %.3f deg\n", f, brake_at, distance,
                    rel_hdg(h1, bp.cur_pos.hdg), BP_BAR_DEG(tug.bar.a), BP_BAR_DEG(tug.bar.b));
            assert(bp.last_force == 0 && drs.axial_force == 0);
            /* Keep integrating the actual final speed and force. The
             * wheels can be held only after BPB applies the brakes. */
            for (int i = 0; i <= 3 * fps && bp.step == PB_STEP_STOPPING; i++) {
                bp.last_pos = bp.cur_pos;
                bp.d_t = 1. / fps;
                bp.cur_t += bp.d_t;
                double u = v + drs.axial_force / drs.acf_mass * bp.d_t;
                double next = brake_writes ? 0 : copysign(fmax(0, fabs(u) -
                    resistance * bp.d_t), u);
                assert(next >= 0);
                double travel = (next + v) * bp.d_t / 2;
                yaw += (-travel / bp.d_t * tan(tug.bar.a) / bp.veh.wheelbase - yaw) *
                    fmin(1, bp.d_t / fmax(.001, lag));
                bp.d_pos.hdg = BP_BAR_DEG(yaw * bp.d_t);
                main = vect2_sub(main, vect2_scmul(hdg2dir(bp.last_pos.hdg +
                    bp.d_pos.hdg / 2), travel));
                bp.cur_pos.hdg = normalize_hdg(bp.cur_pos.hdg + bp.d_pos.hdg);
                bp.cur_pos.pos = vect2_add(main, vect2_scmul(hdg2dir(bp.cur_pos.hdg),
                    bp.acf.main_z));
                bp.d_pos.pos = vect2_sub(bp.cur_pos.pos, bp.last_pos.pos);
                bp.cur_pos.spd = -(v = next);
                bp.d_pos.spd = bp.cur_pos.spd - bp.last_pos.spd;
                drs.axial_force = drs.rot_force_N = drs.rot_force_M = 0;
                observe(false, main, v);
                assert(towbar_finish_aligned());
                pb_step_stopping();
                assert(!motion.fault && bp_telem.target_speed_raw_mps == 0);
                assert(bp.last_force == 0 && drs.axial_force == 0);
            }
            assert(bp.step == PB_STEP_STOPPED && complete_messages == 1 && brake_writes);
            assert(!motion.finish.active && !motion.finish.finished && !motion.finish.braking);
            finish_fixture();
            return;
        }
        bp.last_pos = bp.cur_pos;
        double acc = drs.axial_force / drs.acf_mass - resistance;
        double u = v + drs.axial_force / drs.acf_mass * dt;
        double next = copysign(fmax(0, fabs(u) - resistance * dt), u);
        assert(next >= 0);
        double ds = (v + next) * (next == 0 && acc < 0 ? v / -acc : dt) / 2;
        yaw += (-ds / dt * tan(tug.bar.a) / bp.veh.wheelbase - yaw) *
            fmin(1, dt / fmax(.001, lag));
        double dh = BP_BAR_DEG(yaw * dt);
        main = vect2_sub(main, vect2_scmul(hdg2dir(normalize_hdg(bp.cur_pos.hdg + dh/2)), ds));
        bp.cur_pos.hdg = normalize_hdg(bp.cur_pos.hdg + dh);
        bp.cur_pos.pos = vect2_add(main, vect2_scmul(hdg2dir(bp.cur_pos.hdg), bp.acf.main_z));
        bp.cur_pos.spd = -(v = next);
    }
    assert(!"No stop");
}

static void
exclusions(void)
{
    reset_controller(2, true, 20);
    bp.step = PB_STEP_PUSHING;
    seg_t *seg = list_head(&bp.segs);
    assert(!is_towbar());
    assert(bp_run_push(false) && !motion.finish.tried);
    info.lift_type = LIFT_TOWBAR;
    info.bar = (bp_bar_geometry_t){-3.3, .586100002, 4.479930830,
        -.220037629, -1, 12, 6, 60};
    info.rear_z = -1.7;
    tug.bar.attached = tug.bar.sample_valid = true;
    assert(!towbar_finish_lead(seg));
    seg->type = SEG_TYPE_TURN;
    seg->turn.r = 53.26;
    seg->turn.right = true;
    seg->start_hdg = 85;
    assert(towbar_finish_lead(seg) > 0);
    seg->backward = false;
    assert(!towbar_finish_lead(seg));
    seg->backward = true;
    seg->turn.r = 20;
    assert(!towbar_finish_lead(seg));
    seg->turn.r = 53.26;
    seg->start_hdg = 5;
    assert(!towbar_finish_lead(seg));
    seg->start_hdg = 85;
    drs.rwy_friction = RWY_FRICTION_MED;
    assert(!towbar_finish_lead(seg));
    drs.rwy_friction = RWY_FRICTION_GOOD;
    push_manual.requested = true;
    assert(!towbar_finish_lead(seg));
    push_manual.requested = false;
    tug.bar.attached = false;
    assert(!towbar_finish_lead(seg));
    motion.finish_watch.overspeed_samples = 1;
    motion.envelope_watch.overspeed_samples = 1;
    motion.finish.braking = true;
    motion_discontinuity();
    assert(motion.finish.braking && !motion.finish_watch.overspeed_samples &&
        !motion.envelope_watch.overspeed_samples);
    motion_reset();
    assert(!motion.finish.braking);
    finish_fixture();
}

int main(void)
{
    const char *path = getenv("BPB_FINISH_REPLAY");
    if (path) {
        record = fopen(path, "wb");
        assert(record);
    }
    for (double f = 1; f <= 2; f += .5) {
        for (int i = 0; i < 2; i++) {
            run(f, 20, .15, .08, i, false, 0);
            for (int fps = 30; fps <= 120; fps *= 2)
                for (int j = 0; j < 2; j++)
                    for (int k = 0; k < 3; k++)
                        run(f, fps, j * .15, (double[]){0, .08, .14}[k], i, false, 0);
            run(f, 30, .15, .08, i, true, 0);
            for (int j = -2; j <= 2; j++)
                if (j)
                    run(f, 60, .15, .08, i, false, j * .25);
        }
    }
    printf("%d stops, max %.4f m, %.4f deg, rear %.4f, gate %.4f m\n",
        count, worst_distance, worst_heading, worst_rear, worst_gate);
    assert(count == 144 && worst_gate < .25);
    if (record) {
        assert(fclose(record) == 0);
        record = NULL;
    }
    for (double f = 1; f <= 2; f += .5)
        for (probe = CONTACT; probe <= PILOT; probe++)
            run(f, 60, .15, .08, false, false, 0);
    puts("21 contact, pose, rollback, drift, stop, pause and pilot cases passed");
    exclusions();
    return 0;
}
