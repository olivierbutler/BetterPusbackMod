# Manual towbar steering acceptance

Run `python3 tests/run_manual_towbar_tests.py`. The tests compile only
standalone host executables; neither X-Plane nor a plugin build is required.
The production changes are confined to `src/bp.c` and
`src/towbar_kinematics.h`. The source comparison uses `c06e2e5`, the
upstream baseline after the airport-cache merge and before PR #91.

## Trace reproduction

`manual_towbar_trace.csv` is the derived relative-motion subset of the
TEVY v1.18 manual pushback trace from 2026-12-23 (frames 5401-5544).
Columns, without header: frame, previous steering request (rad), measured
longitudinal and lateral nose-pin displacement divided by frame duration
(m/s, in the previous bar basis), frame duration (s), measured aircraft
heading increment (rad). No airport positions are included. Initial joint
angles are from frame 5400. The aircraft wheelbase is 15.7368704081 m;
the kernel uses the nominal 4.48 m span and 1.6 m hitch offset.

The actual old C solver faults at frame 5544 with ideal yaw feedback.
The new C solver completes all 144 input samples with both ideal feedback
and fixed observed heading increments. Peak joint articulation is 32.85
degrees and peak tractor rear-axle speed is 1.046 m/s for these two runs.
Neither run predicts the resulting X-Plane trajectory after intervention.

Across 838 valid moving trace samples (abs(pin speed) > 0.25 m/s,
abs(nose angle) > 15 degrees, abs(ideal yaw rate) > 0.008 rad/s), measured
yaw / ideal yaw ranges from 0.9822 to 1.0410 (median 1.0106), with maximum
absolute lateral pin speed 0.0220 m/s. In the incident subset the gain
ranges from 1.0129 to 1.0410. The combined tests therefore include +/-5%
yaw response variation and lateral disturbances up to 0.025 m/s, as well
as ideal motion. This characterizes this recorded case, not every aircraft.

## Standalone acceptance

- 384 varied full-lock, opposite lock, hold, direction switch and center
  cases at wheelbases 10, 15.7369 and 25 m, nose limits 35-75 degrees,
  both ends of the TEVY pitch range, mixed frame intervals and measured-yaw
  envelope perturbations; 150 deterministic mixed-command cases and 12
  cases just inside the original compatibility boundary.
- Moving substeps retain strict articulation and steering bounds, signed
  rear axle speed, approximate integrated no-slip closure and atomic
  failure. Invalid geometry, invalid samples, both soft-envelope endpoint
  fallbacks, very-low speed and actual empty hard intervals pass. A
  sustained deliberately 75%-ideal yaw response outside the trace envelope
  still triggers the existing fault; the protection is not bypassed.
- Extracted production owner tests cover yoke and step demand, invalid
  joystick count/value, raw speed calculation, pedal priority, CONNECTED
  ownership before the first STARTING sample, Stop during STARTING with
  a motion fault, confirmed Stop followed by a residual-motion fault,
  immediate Stop-Start followed by a new fault, manual STOPPING alignment,
  stationary manual pause, reconnect and new automatic dispatch. Existing release, completion/reload and brake
  handoff suites protect the remaining lifecycle and brake writers.
- Existing 360 kinematics, 96 automatic articulated routes, 64 dynamic
  arc cases and brake, nosewheel, route admission and preferences
  regressions passed on the upstream integration. The manual-only source
  delta is reversed exactly for the historical source oracles; the
  manual controller tests use the live product functions.

The new manual suite, brake, nosewheel, route admission and preferences
tests ran successfully on macOS and Linux (amd64 Docker). The complete
existing towbar suite also passed on Linux. On macOS, its existing
Linux-specific compile flags cause a libacfutils `strlcpy` macro conflict;
the existing standard-tug speed suite fails its historical `doors_refs_init`
source guard. Both failures also occur on unmodified upstream `d3a5ece`.
No Windows runtime or X-Plane session has been tested with this change.
The speed controller and aircraft forces
were not modified: synthetic prescribed-pin-speed stress tests produce
tractor rear-axle samples above the nominal rating (maximum 4.656 m/s in
the mixed-command grid, 2.272 m/s near the compatibility boundary). These
are not measurements of actual vehicle
speed under the existing manual command/force controller. Any separate
manual speed-control change requires its own analysis and validation.

## Independent review

An independent reviewer ran 936 compatible manual geometry/reversal cases
and the original kinematics cases, reproduced the original trace failure,
and checked the signed controller and hard-interval projection. Findings
about early manual ownership, fault handling in STARTING, Stop authorization
through residual motion, non-finite curvature intermediates, and stale
Stop authorization after an accepted immediate restart were corrected and
regression-tested. Final independent command-level review: GO, no outstanding
source-review blockers. The upstream integration has identical added and
removed product lines to that reviewed patch. Its exact reverse projection
reproduces both upstream product files byte-for-byte, including the upstream
parking-brake implementation. Simulator acceptance remains separate.
