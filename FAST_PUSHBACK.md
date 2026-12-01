# Optional automatic pushback speed

This feature is separate from Fast Ground Handling. The global preference
offers Normal (1x), 1.5x and 2x; Normal is the default and the selected factor
is captured for the next operation. It accelerates automatic route movement,
not X-Plane's clock. Approach/departure, manual movement and handling keep
their existing behavior. Active coupled/slave paths retain normal speed.

## Movement contract

- Cruise and angular-motion limits are scaled together; acceleration and
  deceleration use the corresponding squared time scaling.
- Tug motion uses a local motion clock where required. Measured physical
  speed is not multiplied a second time at the nosewheel anchor.
- Faster movement regulates aircraft longitudinal speed, rather than a
  differently oriented tug-speed projection.
- Route lookahead and a bounded braking envelope account for reaction time,
  force/traction limits, steering projection and wet/poor-grip limits.
- The 2x path anticipates final straightening without increasing completion
  tolerances. Pilot input and movement faults retain stop/abort authority.
- Pause, reverse, stop/resume, reconnect, simulator time discontinuities and
  settings reload have explicit arming/reset guards.

## Preserved upstream behavior

This proposal is based on upstream `fast-ground-handling` at
`b5a58659c0e21c1dd9156f6dd5f3b850fa27d4e8` and the separate steering fixes.
It does not replace upstream parking-brake detection, the brake writer,
Fast brake-handoff state machine, lowering/release sequence or its timers.
Existing handling delays also remain upstream-controlled at direction
changes, STARTING and final STOPPING. No simulator-speed dataref is written.

Both existing tug-heading contributions remain. No single-owner heading
experiment, aircraft-specific workaround or buildchain change is included.

## Validation boundary

The portable dry suite and immutable acceptance bounds are documented in
`tests/reference/README.md`. Source checks protect the upstream brake
functions, handoff header, brake writer sequence and existing thresholds.
The proposal remains a draft pending simulator comparison of the rebased
upstream combination, especially curved routes, stop/resume and end alignment.
Dry-model success is not claimed as flight testing of this exact PR tree.
