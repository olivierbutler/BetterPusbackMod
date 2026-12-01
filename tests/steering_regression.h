/* Exercise the extracted production owners, not copies of their formulas. */
static void steering_damping_tests(void)
{
    unsigned cases = 0;
    for (double factor = 1; factor <= 2; factor += 0.5)
    for (int asymmetric = 0; asymmetric < 2; asymmetric++)
    for (int direction = -1; direction <= 1; direction += 2)
    for (int side = -1; side <= 1; side += 2) {
        reset_controller(factor, direction < 0, 1000);
        arm_push();
        bp.d_t = 0.09;
        bp.cur_pos.hdg = tug.pos.hdg = bp.d_pos.hdg = 0;
        bp.cur_pos.spd = tug.pos.spd = direction * 3 * factor;
        tug.cur_steer = 0;
        tug.veh.max_fwd_ang_vel = asymmetric ? 5 : 4;
        tug.veh.max_rev_ang_vel = asymmetric ? 3 : 4;
        const double limit = ang_vel_speed_limit(&tug.veh, 60, direction * 3);
        const double expected = direction * side * 60 * fabs(limit) / 3;
        assert(fabs(limit) > 0 && fabs(limit) < 0.25);
        turn_nosewheel(side * 60);
        close_to(tug.cur_steer, expected, 1e-9);
        finish_fixture();
        cases++;
    }
    close_to(bp_motion_limited_steer(30, 0, 0), 30, 0);
    close_to(bp_motion_limited_steer(-30, -1, -1), -30, 0);
    close_to(bp_motion_limited_steer(30, 1, 1), 30, 0);
    printf("%u mirrored production steering-damping cases passed\n", cases);
}

static void steering_lookahead_tests(void)
{
    const vehicle_t veh = vehicle();
    const double headings[] = {0, 10, 180, 350};
    const int angles[] = {30, 90, 150, 180};
    unsigned cases = 0;
    for (int back = 0; back < 2; back++)
    for (size_t h = 0; h < sizeof(headings) / sizeof(*headings); h++)
    for (size_t a = 0; a < sizeof(angles) / sizeof(*angles); a++) {
        double mirrored_speed = 0;
        for (int side = -1; side <= 1; side += 2) {
            seg_t segs[2] = {straight(back, 10), {0}};
            const double heading = headings[h];
            segs[0].start_hdg = segs[0].end_hdg = heading;
            segs[0].end_pos = vect2_scmul(hdg2dir(heading), back ? -10 : 10);
            segs[1] = (seg_t){.type = SEG_TYPE_TURN,
                .start_pos = segs[0].end_pos, .start_hdg = heading,
                .end_hdg = normalize_hdg(heading + side * angles[a]), .backward = back,
                .turn = {.r = 40, .right = (side > 0) != back}};
            list_t route;
            copy_route(&route, segs, 2);
            const seg_t *next = list_next(&route, list_head(&route));
            const double speed = next_seg_speed(&veh, &route, next, back, NULL);
            assert(speed > CRAWL_SPEED(bp_xp_ver, &veh));
            if (side < 0)
                mirrored_speed = speed;
            else
                close_to(speed, mirrored_speed, 1e-12);
            vehicle_pos_t pos = {.pos = vect2_scmul(hdg2dir(heading),
                back ? -9.95 : 9.95), .hdg = heading, .spd = back ? -0.1 : 0.1};
            double mis = 0, steer = NAN, target = NAN;
            bool_t decel = B_FALSE;
            assert(drive_segs(&pos, &veh, &route, &mis, 0.02,
                &steer, &target, &decel));
            close_to(fabs(target), speed, 1e-12);
            close_to(steer, 0, 1e-9);
            clear_route(&route);
            cases++;
        }
    }
    printf("%u mirrored curve-lookahead cases passed\n", cases);
}

static void steering_endpoint_tests(void)
{
    unsigned cases = 0;
    const double headings[] = {0, 45, 179, 359};
    const double main_offsets[] = {-3, 0, 1.271016, 5};
    for (int back = 0; back < 2; back++)
    for (size_t h = 0; h < sizeof(headings) / sizeof(*headings); h++)
    for (size_t m = 0; m < sizeof(main_offsets) / sizeof(*main_offsets); m++)
    for (int near = 0; near < 2; near++) {
        reset_controller(1, back, 100);
        const double hdg = headings[h];
        const vect2_t dir = hdg2dir(hdg), end = VECT2(20, -40);
        const double remaining = near ? 0.99 : 1.01;
        const vect2_t main = vect2_add(end,
            vect2_scmul(dir, (back ? 1 : -1) * remaining));
        bp.acf.main_z = main_offsets[m];
        bp.acf.nw_z = bp.acf.main_z - bp.veh.wheelbase;
        bp.veh.use_rear_pos = B_TRUE;
        bp.veh.fixed_z_off = -bp.acf.main_z;
        bp.cur_pos.pos = vect2_add(main, vect2_scmul(dir, bp.acf.main_z));
        bp.cur_pos.hdg = hdg;
        /* Articulation must not move the fixed-axle reference point. */
        drs.tire_steer_cmd = 25;
        seg_t *seg = list_head(&bp.segs);
        seg->end_pos = end; seg->start_hdg = seg->end_hdg = hdg;
        const vehicle_pos_t corrected = corr_acf_pos();
        close_to(vect2_dist(veh_pos2fixed_pos(&corrected, &bp.veh), main), 0, 1e-10);
        assert(nearing_end(&corrected) == (bool_t)near);
        bp.veh.use_rear_pos = B_FALSE;
        const vehicle_pos_t fixed_pose = {main, hdg, 0};
        assert(nearing_end(&fixed_pose) == (bool_t)near);
        seg->type = SEG_TYPE_TURN;
        assert(!nearing_end(&fixed_pose));
        seg->type = SEG_TYPE_STRAIGHT;
        seg_t *extra = calloc(1, sizeof(*extra)); assert(extra);
        *extra = straight(back, 10);
        list_insert_tail(&bp.segs, extra);
        assert(!nearing_end(&fixed_pose));
        finish_fixture();
        cases++;
    }
    printf("%u main-gear endpoint-reference cases passed\n", cases);
}

static void steering_gear_index_tests(void)
{
    unsigned cases = 0;
    for (double factor = 1; factor <= 2; factor += 0.5)
    for (int index = 0; index < 10; index++)
    for (int direction = -1; direction <= 1; direction += 2) {
        reset_controller(factor, direction < 0, 100);
        indexed_steering = B_TRUE;
        bp.acf.nw_i = index;
        gear_steering[0] = 70;
        gear_steering[index] = -30;
        bp.cur_pos.spd = direction * 1.5 * factor;
        bp.d_pos.hdg = direction * 0.04 * factor;
        bp.d_t = 0.02;
        const double expected = DEG2RAD(bp.d_pos.hdg / bp.d_t) *
            bp.veh.wheelbase * sin(DEG2RAD(-30)) +
            bp.cur_pos.spd * cos(DEG2RAD(-30));
        close_to(tug_speed(), expected, 1e-12);
        assert(gear_steering[index] == -30);
        if (index != 0)
            assert(gear_steering[0] == 70);
        finish_fixture();
        cases++;
    }
    indexed_steering = B_FALSE;
    printf("%u selected-nosegear speed-projection cases passed\n", cases);
}

static void steering_regression_tests(void)
{
    steering_damping_tests();
    steering_lookahead_tests();
    steering_endpoint_tests();
    steering_gear_index_tests();
}
