#include "towbar_speed.h"
#include "towbar_kinematics.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    bp_bar_speed_t cap = {0};
    assert(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02) == -2.22);
    assert(bp_bar_speed_limit(&cap, -2.22, 2.22, 1.37, 1, .02) == -1.37);
    cap.observed = true;
    cap.aircraft_m = -.01;
    cap.rear_m = -.02;
    assert(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02) == -1.11);
    cap.observed = true;
    cap.rear_m = -.01;
    assert(fabs(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02) + 1.13) < 1e-12);
    cap.aircraft_m = cap.rear_m = 0;
    cap.observed = true;
    assert(fabs(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02) + 1.13) < 1e-12);
    assert(bp_bar_speed_limit(&cap, 0, 2.22, 2.22, 1, .02) == 0);
    assert(bp_bar_speed_limit(&cap, 4, 4, 4, 1, .02) == 4);
    cap = (bp_bar_speed_t){0};
    assert(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02) == -2.22);

    /* A large transient gain can leave a sub-millimetre crawl per frame.
     * The same travelled distance must release the cap at 60 and 120 fps. */
    for (int fps = 60; fps <= 120; fps *= 2) {
        cap = (bp_bar_speed_t){.aircraft_m = -.001, .rear_m = -.04, .observed = true};
        double result = bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, 1.0 / fps);
        assert(fabs(result + .0555) < 1e-12);
        for (int i = 0; i < fps; i++) {
            cap.aircraft_m = cap.rear_m = -.0555 / fps;
            cap.observed = true;
            result = bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, 1.0 / fps);
        }
        assert(result < -1.03 && result > -1.06);
    }
    for (int phase = 0; phase <= 1; phase++) {
        cap = (bp_bar_speed_t){.aircraft_m = -.001, .rear_m = -.04, .observed = true};
        double result = bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, 1.0 / 120);
        for (int i = 0; i < 120; i++) {
            cap.aircraft_m = cap.rear_m = ((i + phase) % 2) ? .000045 : -.000970;
            cap.observed = true;
            result = bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, 1.0 / 120);
        }
        assert(result < -1.03 && result > -1.06);
        cap.aircraft_m = cap.rear_m = .01;
        cap.observed = true;
        assert(bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .01) == result);
        assert(cap.pending_aircraft_m == 0 && cap.pending_rear_m == 0);
    }
    cap = (bp_bar_speed_t){0};

    /* Relative poses from the failing trace. The short/long pose sample
     * pair around the cadence discontinuity must not spike the speed cap. */
    const double pose[][5] = {
        {0, 0, 88.882225, -57.936447, 8.397707},
        {-.0281938, -.0052725, 89.070847, -58.035965, 7.637488},
        {-.0568279, -.0105709, 89.263535, -58.126972, 6.849324},
        {-.1443565, -.0261637, 89.861115, -58.347000, 4.340802},
        {-.1707201, -.0307959, 90.042450, -58.394119, 3.556005}
    };
    const double expected[] = {1.103, 1.095, 1.077, 1.061};
    for (unsigned i = 1; i < sizeof pose / sizeof pose[0]; i++) {
        bp_bar_speed_pose_t old = {pose[i-1][0], pose[i-1][1], BP_BAR_RAD(pose[i-1][2])};
        bp_bar_speed_pose_t now = {pose[i][0], pose[i][1], BP_BAR_RAD(pose[i][2])};
        bp_bar_speed_observe(&cap, old, now,
            bp_bar_rear_pose(old, BP_BAR_RAD(pose[i-1][3]), BP_BAR_RAD(pose[i-1][4]),
                14.304264, 4.479, 1.6),
            bp_bar_rear_pose(now, BP_BAR_RAD(pose[i][3]), BP_BAR_RAD(pose[i][4]),
                14.304264, 4.479, 1.6));
        double result = bp_bar_speed_limit(&cap, -2.22, 2.22, 2.22, 1, .02);
        assert(fabs(result + expected[i-1]) < .02);
    }
    bp_bar_speed_pose_t old = {0, 0, BP_BAR_RAD(359)}, now = {0, 1, BP_BAR_RAD(1)};
    assert(fabs(bp_bar_longitudinal_travel(old, now) - 1) < 1e-12);
    puts("Towbar speed cap: direction, zero, release, actual-angle and trace cadence cases passed");
}
