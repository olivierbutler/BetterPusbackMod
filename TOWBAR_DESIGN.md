# Articulated towbar tug

## Model and geometry

The TEVY Aircraft Pushback Tug v1 LOD0 asset is licensed CC0 1.0, as
recorded on the [asset page](https://tevy.dev/models/pushback-tug) and in
the original GLB metadata. Original SHA-256:
`ca034992e2af9fdf42e79cc40c11f4796b338cb52b8b53337ce0ecc17ea28d09`.
The converted OBJ8 and texture are in `objects/tugs/TEVY-Towbar.tug/`.
The model reuses existing BPB diesel engine and warning audio.

Wheel recesses and axle/knuckle geometry were corrected, with a 26.1 mm
ground datum correction. The wheelbase is 3.40 m and wheel radius 0.5961 m.
The towbar is 4.485331 m pin-to-pin. Its pivot is 3.30 m behind the tractor
origin at 0.58610 m above level ground; the aft pin vector is
`(0, -0.220037629, 4.479930830)` in OBJ8 coordinates.
The yaw range is +/-60 degrees, pitch -1 to +12 degrees, carry +6 degrees.
At a pin height of 0.30 m the bar clears a level surface by only 7.8 mm;
at carry pitch the clearance is about 160 mm. No terrain sweep or actual
aircraft tow-fitting collision check is implied.

## Integration boundary

- `lift_type towbar` models participate in the ordinary tug selection using
  the aircraft, airport and model compatibility filters, plus the towbar
  pitch and articulation limits. The aircraft-specific Tug model preference
  can request any installed model by name. Automatic is the default for
  each ACF filename, and the previous global selection is not inherited.
  Shared cockpit and Emergency Tow use Automatic and exclude towbar models.
- The tractor follows the two pin closures in the existing flight loop.
  The aircraft remains on its own nose gear without taking custody of its
  rotation animation or writing its leg extension.
- The model reuses wheel, Ackermann steering, lighting and engine animation
  interfaces. Two appended instance channels, `bp/anim/towbar_yaw_deg` and
  `bp/anim/towbar_pitch_deg`, drive the new bar animation.
- The seated driver, left/right clearance poses and their pin, flag and
  illuminated night baton reuse the original AST-3F artwork and the existing
  `bp/anim/driver_orientation` and `bp/anim/clear_signal` channels. The TEVY
  seat swivels with the seated driver; its cabin glazing is translucent.
  The cab camera is positioned inside the cabin beside the exterior HVAC
  unit. See `objects/src/TEVY Towbar/README.md` for the asset generation
  and offline verification procedure. No controller changes are needed.
- Reverse travel follows the existing aircraft route guidance via bounded
  inverse kinematics. Forward travel previews the route projected to the
  tractor rear axle. The inverse solver enforces both joints and tractor
  steering bounds using measured nose-pin motion.
- At 1.5x and 2x, automatic route following also limits the aircraft speed
  using the attained nosewheel angle and the configured tractor towing
  speed. The tractor/aircraft travel ratio uses the same flight-loop pose
  interval at the two axles, not two differently timed speed samples.
  The cap tightens immediately and releases at the existing acceleration
  rate, including sub-millimetre crawl samples accumulated across frames.
  Automatic stopping alignment uses the same cap when requesting movement;
  its stop criteria, the 1x controller, manual operation and the articulation
  fault limits are unchanged.
- The upstream parking-brake detectors, Fast handoff controller and standard
  tug brake paths are unchanged. The new towbar type uses those gates; its
  reattachment must successfully close both pins before restarting its handoff.

## Verification

`tests/run_towbar_tests.py` verifies standard-source parity, asset references,
24 automatic and 15 explicit model selection cases with the production selector,
360 individual articulation cases plus transition cases and 96 integrated
route-guidance cases on an ideal bicycle aircraft plant at 1x, 1.5x and 2x,
including direction changes. An additional 64 trace-shaped dynamic first-arc
cases cover 21.81 m and 29.11 m radii, 1.5x and 2x, mirrored turns, initial
offsets and irregular sample intervals; the uncapped comparison has 14
failures in the model. A relative-pose replay checks the cap across the
cadence discontinuity. The brake, preference and nosewheel test fixtures
also cover the new type, including failed reconnect without extra brake-release
or leg writes and guarded preference persistence.

These are host-side tests, not a full X-Plane physics acceptance matrix.
Before distribution, check actual fitting height, full-lock clearance, nonlevel
terrain, attachment/reconnect and abort, pilot brake priority, both interfaces,
Fast handling, movement speed settings and day/night visuals on representative
aircraft. The generic model is not certified for real aircraft towing.
