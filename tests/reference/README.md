# Pushback curve acceptance bounds

`pushback_curve_bounds.txt` contains the 45 hexadecimal-double endpoint-error
limits from the unchanged, pre-steering-fix movement controller at
`wahltho/BetterPusbackMod` commit `6f6e14ebe22d870282fe81e837f642b8abf4b03f`.
They were not regenerated from this pull request or relaxed during rebasing.

Ordering is KSEA N16, BGTL Military Ramp 1, KBNA C4; within each route,
20/30/60/120 FPS and variable cadence; within each cadence, 1x/1.5x/2x.
Each value is the maximum corresponding planar endpoint error in metres.
The original additional accelerated-run bound of old 1x + 0.5 m remains.

Run `python3 tests/run_pushback_speed_tests.py` with the usual sibling
`libacfutils` source tree and X-Plane SDK available. The runner extracts
the proposed production functions, runs the controller/lifecycle tests,
all 45 route cases, 212 focused steering cases and 5,040 frozen driving
comparisons. The driving reference and preservation checks use public upstream
ancestor `b5a58659c0e21c1dd9156f6dd5f3b850fa27d4e8`, not private fork history.
A full clone containing that ancestor is required.

The test plant integrates axial force, an algebraic no-slip bicycle yaw and
the emitted orientation correction. It does not model X-Plane's complete
ground-contact, slip or yaw/pitch-moment dynamics. Passing these tests is
regression evidence, not proof of simulator acceptance or exact endpoints.
