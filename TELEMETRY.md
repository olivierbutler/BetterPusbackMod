# Pushback telemetry

Normal builds contain runtime tracing, but it is off by default. Ordinary use
does not create trace files.

## Runtime Trace (Normal Builds)

Write the integer dataref `bp/diagnostics/trace_enabled`:

- `1`: arm tracing, including during an already running pushback; recording
  starts at the next processed BPB flightloop, without a plugin reload.
- `0`: stop accepting samples and asynchronously drain/close the current file.

The switch is not persisted. Plugin disable/reload resets it to zero. Ending
an operation closes its file but leaves tracing armed for the next operation.
Rapid off/on creates a separate stream and never overwrites an earlier file.
Stop and start again to recover from a size limit or retry an IO failure.

Read-only diagnostics:

- `bp/diagnostics/trace_status`: 0 off, 1 armed, 2 recording/draining,
  3 size limit, 4 filesystem/write error, 5 worker startup error.
- `bp/diagnostics/trace_dropped_samples`: cumulative dropped snapshots since
  plugin load, including queue overflow or oversized identity strings.

Files are exclusively created under
`<X-Plane>/Output/BetterPushback/telemetry/trace_YYYYMMDD_HHMMSS_N.csv`.
There is a fixed 256-snapshot queue, a 64 MiB per-file limit and a 256 MiB budget
per enable period across operations. Limits reserve space for bounded rows, so
recording can stop shortly before the nominal limit. No old files are deleted.
IO errors and limits stop the affected file rather than affecting pushback.
File creation uses an atomic exclusive descriptor open on all platforms;
Windows does not depend on the unsupported `fopen("wx")` mode in msvcrt.dll.

Schema 2 captures one row per processed BPB controller frame, not every X-Plane
flight-model substep. Frame IDs identify dropped samples. All SDK reads and
producer observations occur on the simulator main thread; copied, bounded
snapshots cross a single-producer queue. A background thread exclusively owns
directory creation, CSV formatting, writes, flushes and closes. Disable drains
asynchronously; plugin unload joins the writer before unloading code.

The trace includes raw route steering and the off-path branch, fixed-axle/line
geometry, tug heading/speed before and after each attached-pose stage, tug
steering target and dt, nosewheel command/actual angle, measured heading delta,
physical P/Q/R, quaternion before the step and the actual BPB quaternion write,
speed targets, movement factor and BPB's own axial/yaw contributions.
`force_writes` counts additive contribution pairs; `force_replacements` counts
explicit force/yaw clears. These are BPB observations, not the aggregate of all
plugins. `route_owner` is 1 for aircraft guidance, 0 for other/tug guidance,
and -1 when no line-guidance producer ran. Empty numeric fields mean unavailable;
the write counters distinguish absent orientation/force writes from zero writes.
Local trace Z uses BPB's convention, the negative of X-Plane local Z.

Schema 2 appends gear diagnostics to the schema 1 columns for every aircraft,
tug and movement factor. At frame start, `gear_on_ground_0` through
`gear_on_ground_9` snapshot the simulator array. `nose_gear_index` identifies
BPB's selected slot. `nose_gear_leg_m`, `nose_gear_deflection_m` and
`nose_gear_vertical_force_n` report its leg length, tire deflection and load.
Unavailable slots and datarefs remain empty.

The actual controller checks are recorded separately: `guard` (push step),
`towbar` (towbar speed check) and `force` (force calculation). Each has
`_contact_reads` (attempts), `_contact_missing` (failed reads) and `_contact`
(first valid value other than 1, otherwise 1 if any read succeeded). A blank
contact means no valid read. This preserves a brief loss even if contact
returns in the same frame. `own_pitch_moment_nm` and `tug_weight_force_n`
describe the last BPB pitch write, not the total simulator moment.

Tracing does not alter steering, brakes, physics writes, route selection or RNG.
SDK dataref writing tools can toggle the switch; adding its name to a read-only
DRM profile only observes the switch and does not enable recording.

The recorder regression runner is `python3 tests/run_runtime_trace_tests.py`.
For Windows executable coverage under Wine, run it with `--windows`, set `CXX`
to the MinGW compiler and optionally set `WINE` to the Wine executable. Wine
coverage does not replace checking an actual capture in the running simulator.

## Legacy Compile-Time CSV

The older 10 Hz CSV recorder remains available for controlled diagnostic sessions while
tug behavior is being investigated. Build with `./build_xpl.sh -t`, or pass
`-DBP_ENABLE_RUNTIME_TELEMETRY=ON` to CMake, to enable it. Do not use a
telemetry-enabled binary as a normal distribution build.

## Output

When explicitly enabled, one CSV file is created per pushback in:

```text
<X-Plane folder>\Output\BetterPushback\telemetry
```

The filename contains the start time and selected tug, for example:

```text
push_20260801_143205_AST-3F_tug.csv
```

The beginning of the file contains metadata for the plugin, aircraft, loaded
weight, wheelbase, steering limits, startup acceleration ramp, and the exact
tug specification. Samples are then written at 10 Hz and whenever
BetterPushback changes state.

The samples include:

Schema 8 appends the active BPB movement factor (not X-Plane speed),
the longitudinal braking envelope's speed limit, distance, deceleration
and reaction time, requested tractive force before limiting, and the reason
for a latched movement fault. Unavailable
numeric values are blank. Diagnostic CSV recording remains off by default.

- aircraft and tug position, heading, and speed;
- aircraft acceleration, jerk, and yaw rate;
- tug steering angle and calculated turn radius;
- route steering command and nosewheel steering request;
- turn-profile progress and total distance, the continuous profile target,
  the combined controller target, and the rate-limited steering command
  actually applied;
- the closest point on the active planner segment, signed path cross-track
  and route-heading errors, bounded path-steering correction, and terminal
  handoff weight;
- the planned endpoint, live main-gear and tail positions, target tail
  position, tail cross-track and along-track errors, final heading error,
  and the bounded tail-feedback steering contribution;
- raw and limited target speed;
- applied force, force limit, and force fraction;
- active route segment, remaining distance, planned radius, and heading error;
- brake inputs, parking brake, surface friction, and frame time.

Schema 5 added tail-aware endpoint tracking. The controller retains the smooth
turn profile as feed-forward steering, then adds at most 8 degrees of
rate-limited correction from tail cross-track and final-heading error. On
straight segments the tail tracks the segment centerline. During a turn the
feedback weight rises smoothly toward the next user-placed aircraft pose.
The measured aircraft tail arm, transition distance, and steering-rate limit
are written in the metadata at the top of every CSV.

Schema 6 adds continuous planner-route fidelity. The original route
controller is retained as an error sensor, but it cannot directly command the
nosewheel: only the difference from the smooth feed-forward profile is used,
with a 1-degree deadband and a hard 12-degree correction limit. During the
last 8 meters, that correction fades smoothly to zero so tail-aware endpoint
capture has sole authority at the stop. The final command remains limited to
6 degrees per second. Direct route-reference, cross-track, heading-error,
correction, and handoff-weight fields make intermediate path accuracy
measurable without reconstructing the route from the endpoint.

Schema 7 adds `pause_requested` and `pause_held`. A row is emitted immediately
when either value changes, so a simulator test can measure controlled
deceleration, the stationary hold, and the resumed original route without
inferring those events from speed alone.

The CSV is flushed at least once per second and closed when the pushback is
cancelled or the tug completes its departure. The X-Plane log also prints the
full output path when recording begins.

## First controlled test

1. Load the aircraft and airport normally and leave weather and aircraft
   loading unchanged for the test.
2. Plan a reverse push containing at least two opposing turns followed by a
   short straight segment. For a controlled comparison, reuse the compound
   route from the previous test.
3. Complete the entire push through tug disconnect and departure. Avoid brake,
   steering, or manual-push input unless needed for safety.
4. Send the newest CSV from the telemetry folder for analysis.

For useful comparisons after a tuning change, repeat the same route with the
same aircraft loading, airport surface, and weather.
