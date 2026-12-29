/* LLBG D6, AST-3F, frame 8548. Planar plant only: contact is held true.
 * The application of the first brake write ends the measured interval. */
static void llbg_alignment(double roll, int hz, bool_t reverse)
{
    /* Frame durations 8549..8613 in units of 1/32768 s. */
    static const unsigned samples[] = {
        952, 944, 964, 975, 978, 969, 927, 1004, 953, 947,
        986, 950, 953, 1022, 991, 923, 957, 928, 927, 933,
        923, 967, 924, 936, 908, 952, 929, 915, 946, 924,
        972, 936, 937, 934, 920, 986, 943, 921, 951, 933,
        972, 927, 935, 937, 915, 982, 926, 919, 945, 924,
        940, 920, 965, 935, 939, 915, 942, 941, 919, 966,
        948, 934, 935, 911, 962,
    };
    const double sign = reverse ? 1 : -1;
    reset_controller(2, reverse, 100);
    bp.cur_pos.spd = sign * -0.190041956193;
    motion.terminal_crawl = motion_terminal_crawl_entry(list_tail(&bp.segs), 2);
    assert(motion.terminal_crawl);
    bp_delete_all_segs();
    bp.step = PB_STEP_STOPPING;
    bp.step_start_t = bp.cur_t;
    motion.armed = op_complete = B_TRUE;
    bp.veh.wheelbase = 17.98;
    bp.acf.nw_z = -17.55;
    bp.acf.main_z = .43;
    bp.veh.fixed_z_off = -.43;
    bp.veh.use_rear_pos = B_TRUE;
    bp.acf.tirrad = .4;
    info.mass = 13000;
    info.max_TE = 480000;
    info.front_z = .09;
    info.rear_z = -2.9;
    info.lift_wall_z = -.96;
    info.lift_wall_loc = LIFT_WALL_FRONT;
    info.max_fwd_speed = info.max_tow_fwd_speed = tug.veh.max_fwd_spd = 6;
    info.max_rev_speed = info.max_tow_rev_speed = tug.veh.max_rev_spd = 3;
    tug.veh.wheelbase = 5;
    tug.veh.fixed_z_off = info.rear_z;
    tug.veh.max_fwd_ang_vel = tug.veh.max_rev_ang_vel = 20;
    tug.veh.max_centr_accel = tug.veh.max_decel = .5;
    tug.veh.max_accel = 1;
    drs.acf_mass = 184063.234375;
    drs.hdg = bp.last_pos.hdg = 115.934425354;
    tug.pos.hdg = 119.83015108;
    tug.cur_steer = sign * 17.6472015983;
    drs.tire_steer_cmd = 3.90287661552;
    bp.last_pos.spd = sign * -0.190041956193;
    double u = sign * -0.1819;
    vect2_t dir = hdg2dir(drs.hdg);
    drs.local_vx = u * dir.x;
    drs.local_vz = -u * dir.y;
    motion.previous_tug_speed = tug.pos.spd = sign * -0.193471945785;
    bp.last_force = sign * -54741.07251;
    bp.motion_integral = sign * -0.25580984424682707;
    double start = bp.cur_t, peak = 0, brake = 0;
    for (unsigned j = 0; bp.cur_t - start < 7; j++) {
        const double dt = hz ? 1.0 / hz :
            samples[j % (sizeof(samples) / sizeof(samples[0]))] / 32768.0;
        tick(dt);
        assert(!motion.fault && bp.step == PB_STEP_STOPPING);
        peak = fmax(peak, fabs(bp.cur_pos.spd));
        brake = fmax(brake, sign * bp.last_force);
        if (brake_writes)
            break;
        integrate(dt);
        const double v = hypot(drs.local_vx, drs.local_vz);
        if (v > 0) {
            const double k = fmax(0, v - roll * dt) / v;
            drs.local_vx *= k;
            drs.local_vz *= k;
        }
    }
    assert(brake_writes && !motion.terminal_crawl && motion.alignment_done);
    assert(peak < 0.30 && brake < 120000 && bp.cur_t - start < 7);
    if (!hz) {
        close_to(peak, .2555, .001);
        close_to(brake, 91268, 500);
    }
    /* Continue through the real STOPPED owner, including passive handoff. */
    fast_handling = B_TRUE;
    integrate(.025);
    for (int i = 0; i < 100 && bp.step == PB_STEP_STOPPING; i++)
        tick(.025);
    assert(bp.step == PB_STEP_STOPPED && complete_messages == 1);
    tick(.025);
    assert(bp.step == PB_STEP_STOPPED && !bp.fast_brakes_relinquished);
    const unsigned held_writes = brake_writes;
    parking_brake = B_TRUE;
    tick(.025);
    assert(bp.step == PB_STEP_STOPPED && bp.fast_brakes_relinquished);
    assert(brake_writes == held_writes);
    drs.lbrake = drs.rbrake = 0;
    tick(.025);
    assert(bp.step == PB_STEP_LOWERING);
    assert(bp.fast_brake_handoff.phase == BP_FAST_BRAKE_VERIFIED);
    assert(brake_writes == held_writes);
    bp.step = PB_STEP_WAITING4OK2DISCO;
    assert(recon_handler(NULL, 0, NULL) && bp.step == PB_STEP_GRABBING);
    assert(!motion.terminal_crawl && !motion.armed);
    finish_fixture();
}

enum crawl_event {
    NORMAL, EXPLICIT_STOP, PAUSE_EXIT, CONTACT_LOSS, PEDAL_INPUT,
    SIM_PAUSE, PEDAL_DURING_ALIGNMENT, CONTACT_DURING_ALIGNMENT,
    DIRECTION_MISMATCH, XP10, STOP_DURING_ALIGNMENT, NEW_OPERATION
};

static void crawl_transition(int dir, double factor, double speed, enum crawl_event event)
{
    reset_controller(factor, dir < 0, 40);
    arm_push();
    const unsigned initial_brake_writes = brake_writes;
    drs.local_z = -dir * 40.01;
    drs.local_vz = -dir * speed;
    tug.cur_steer = 17.65;
    drs.tire_steer_cmd = 3.9;
    if (event == EXPLICIT_STOP) assert(bp_stop());
    if (event == PAUSE_EXIT) bp.pause_requested = B_TRUE;
    if (event == CONTACT_LOSS) drs.gear_on_ground = 0;
    if (event == PEDAL_INPUT) drs.lbrake = .5;
    if (event == DIRECTION_MISMATCH) bp.last_seg_is_back = !bp.last_seg_is_back;
    if (event == XP10) bp_xp_ver = 10500;
    tick(.025);
    if (event == CONTACT_LOSS || event == PEDAL_INPUT) {
        assert(!motion.terminal_crawl && !op_complete);
        assert(!isfinite(bp_telem.target_speed_limited_mps) ||
            bp_telem.target_speed_limited_mps == 0);
        if (event == CONTACT_LOSS) assert(motion.fault);
        finish_fixture();
        return;
    }
    const bool_t expected = factor == 2 && speed >= .08 && speed <= .2 &&
        event != EXPLICIT_STOP && event != PAUSE_EXIT &&
        event != DIRECTION_MISMATCH && event != XP10;
    assert(bp.step == PB_STEP_STOPPING && motion.terminal_crawl == expected);
    if (event == SIM_PAUSE) {
        drs.sim_paused = 1;
        tick(.025);
        drs.sim_paused = 0;
        tick(.025);
    }
    if (event == STOP_DURING_ALIGNMENT || event == NEW_OPERATION) {
        if (event == STOP_DURING_ALIGNMENT) assert(bp_stop());
        else motion_reset();
        assert(!motion.terminal_crawl);
        finish_fixture();
        return;
    }
    if (event == PEDAL_DURING_ALIGNMENT) drs.lbrake = .5;
    if (event == CONTACT_DURING_ALIGNMENT) {
        drs.gear_on_ground = 0;
        bp.last_force = dir * 30000;
    }
    tick(.025);
    if (event == CONTACT_DURING_ALIGNMENT) {
        /* G4 ramps the previous force, not the current request. */
        assert(motion.fault && !motion.terminal_crawl && !bp.motion_integral);
        close_to(bp.last_force, dir * (30000 - bp_telem.force_limit_n * .05), 1e-6);
        drs.gear_on_ground = 1;
        tick(.025);
        assert(motion.fault && !motion.terminal_crawl);
        assert(!isfinite(bp_telem.target_speed_limited_mps) ||
            bp_telem.target_speed_limited_mps == 0);
        assert(!bp_request_resume());
        drs.local_vz = 0;
        tick(.025);
        assert(motion.fault && !motion.fault_handoff && brake_writes == initial_brake_writes);
        assert(bp_stop());
        tick(.025);
        assert(motion.fault_handoff && bp.stop_from_pause_hold);
        for (int i = 0; i < 100 && bp.step == PB_STEP_STOPPING; i++)
            tick(.025);
        assert(bp.step == PB_STEP_STOPPED && brake_writes > initial_brake_writes && !parking_brake);
    }
    if (event == CONTACT_DURING_ALIGNMENT || event == PEDAL_DURING_ALIGNMENT) {
        assert(!isfinite(bp_telem.target_speed_limited_mps) ||
            bp_telem.target_speed_limited_mps == 0);
        if (event == PEDAL_DURING_ALIGNMENT) {
            drs.lbrake = 0;
            tick(.025);
            assert(motion.terminal_crawl);
            close_to(bp_telem.target_speed_limited_mps, dir * .25, 1e-8);
        }
    } else if (expected) {
        close_to(bp_telem.target_speed_limited_mps, dir * .25, 1e-8);
    } else if (event == NORMAL) {
        close_to(bp_telem.target_speed_limited_mps, dir * .6 * factor, 1e-8);
    }
    if (event == XP10) bp_xp_ver = 12020;
    finish_fixture();
}

static void terminal_crawl_tests(void)
{
    llbg_alignment(.28, 0, B_TRUE);
    for (int hz = 20; hz <= 60; hz += 20)
        for (int n = 1; n <= 3; n++)
            for (int back = 0; back <= 1; back++)
                llbg_alignment(.14 * n, hz, back);

    for (int dir = -1; dir <= 1; dir += 2) {
        for (int event = NORMAL; event <= NEW_OPERATION; event++)
            crawl_transition(dir, 2, .19, event);
        const double speeds[] = {-.19, 0, .079, .08, .2, .201, .45};
        for (unsigned i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++)
            crawl_transition(dir, 2, speeds[i], NORMAL);
        crawl_transition(dir, 1.5, .14, NORMAL);
        crawl_transition(dir, 1, .1, NORMAL);
    }
    reset_controller(2, B_TRUE, 40);
    bp.cur_pos.spd = -.19;
    assert(!motion_terminal_crawl_entry(NULL, 2));
    seg_t *last = list_tail(&bp.segs);
    assert(motion_terminal_crawl_entry(last, 2));
    last->type = SEG_TYPE_TURN;
    assert(!motion_terminal_crawl_entry(last, 2));
    /* A reconnect must discard even a stale eligibility flag. */
    bp.step = PB_STEP_WAITING4OK2DISCO;
    motion.terminal_crawl = B_TRUE;
    assert(recon_handler(NULL, 0, NULL) && !motion.terminal_crawl);
    finish_fixture();
    puts("LLBG: 19 planar alignment runs and 42 transition cases passed");
}
