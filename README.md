# About BetterPushback Mod X-Plane 11/12

This is a pushback plugin for the X-Plane 11/12 flight simulator.
It provides an overhead view to plan a pushback route and
accomplishes a fully automated "hands-off" pushback, letting the user
focus on aircraft startup and other pilot duties during pushback. It can
of course also tow you forward, or perform any arbitrarily complicated
pushback operation. To increase immersion, it speaks to you in a variety
of languages and accents, simulating ground staff at various places
around the world.

In this fork, the planner and live tug use BetterPushback's original route
construction, segment steering, turn tracking, stopping, and approach
geometry. The planner's blue line therefore describes the legacy planned path.
A smooth, uniformly shaded magenta band marks a wingspan-wide visual-clearance
area around it, but does not perform automatic collision detection.

Development of the compact ground-operations experience is governed by the
tracked [UI design](GROUND_OPS_UI_DESIGN.md) and the fork's complete
[implementation roadmap](ROADMAP.md). These documents define the approved
five-stage compact rail, live workflow panel, performance guardrails,
phased delivery, and acceptance gates. Active crew audio prompts are mirrored
as panel captions. Build and simulator evidence for every phase is retained in the
[verification record](PHASE_TESTING.md).

The Ground Operations workflow first displays the parsed departure-airport
identifier and an amber **Call tug** action. There is no artificial timer or
automatic dispatch: connection begins only when the pilot presses the button.
The ground crew then performs approach and nose-gear capture automatically.
Capture ends at an amber **Plan push** gate with no lift performed; lift starts
only after the pilot opens the planner and accepts the push route.

The planner opens for manual route placement and does not generate a route from
wind or runway data. When the live nosewheel uniquely matches a published
`apt.dat` start within 1 metre and 1 degree, an accepted route can be stored by
airport, gate or stand, and compatible aircraft profile. Each matching profile
has two independent saved-route slots with explicit selection and replacement.
Saved-situation, arbitrary-position, off-anchor, and Emergency Tow routes remain
session-only and cannot load, replace, or save persistent routes.
BetterPushback validates its derived airport database against the active scenery
order and every contributing `apt.dat` file at startup. Adding, removing, or
updating custom scenery automatically rebuilds that airport database without
deleting the separately stored push-route slots.

Ground Operations can be shown as a compact five-orb stage rail, expanded into
the complete status and action panel, or popped out as a native X-Plane window
and moved to another monitor. It opens automatically in the compact
presentation when BetterPushback connects to the simulator, regardless of its
last presentation. The pilot can expand, show, or hide it normally. Outside an
active operation it automatically hides while the aircraft is taxiing and
returns when the aircraft stops on the ground. An explicit pilot Show command
can keep it visible while moving. During an automatic push,
**Pause/Resume** retains
the accepted route and steering state, while **End operation** stops safely and
continues through the normal disconnect sequence at the current position.
The Preferences window offers Standard, Large, and Extra-large interface sizes;
each selection scales the full layout and its controls together with the text.
The global **Auto-expand for pilot actions** preference lets the pilot leave
Ground Operations compact: a newly required action expands the panel, except
for **Call tug** and **Call tow back**. An automatic one-second delay collapses
only that automatically opened panel after the action is complete. While this
preference is enabled, completing a pilot action collapses an expanded panel
regardless of whether the plugin or the pilot expanded it. Hidden windows are
not changed.
The checkbox takes effect immediately; Save preferences keeps it for later
simulator starts.
The per-aircraft **Auto disconnect when done** preference can complete the
post-push disconnect and final clear-signal acknowledgement without another
pilot input after the requested parking brake has been set. The normal tug
lowering, separation, side-clear movement, audio, and signal timing are retained.

After a completed normal operation, **Call tow back** starts a guarded one-time
Emergency Tow. The tug returns and connects, the manual planner opens at the live aircraft
position, and the plugin returns to its normal start state after towing and
disconnect are complete. Emergency Tow does not use the saved-route cache or
render the wing walker. Normal pushbacks retain the accepted STOP, STANDBY, and
CLEAR wing-walker sequence when the global **Display marshaller** preference is
enabled. The marshaller faces the aircraft and is anchored to his initial world
position so early aircraft movement cannot make him follow the aircraft.

### About this Fork and Copyright

Better Pushback is developed by "Saso Kiselkov". So if you see this project or else, just contact me.
I just did it, to "keep it a life on X-Plane 12". I will always respect that this is your code,
and you are the father of this application. Hope you accept this as there was no answer from your side.

There is no idea to steal it from you. If you don't like this effort. Just say and I will stop it, no question.

Thanks

## Downloading BetterPushback

You can get the last binary release from here:

https://forums.x-plane.org/files/file/90556-better-pushback-for-x-plane-1112

Some Beta / Pre-Releases can be found here:

https://github.com/olivierbutler/BetterPusbackMod/releases

(Please be aware that pre-releases maybe still has some issues inside and maybe is not final tested.)


## Building BetterPushback

BetterPushback uses independent, hash-locked static dependencies and its own
support modules. See [deps/README.md](deps/README.md) for seed preparation
and toolchain requirements.

>Note: __on macOS only__ , by using the option ```-f```, the script will build also the linux and windows versions. see ```README-docker.md```. Use ```-m``` on a development build to emulate the enlarged macOS Ground Operations layout on Windows or Linux.

For the Linux and Mac build pre-requisites, see ```build_xpl.sh```

### Operational interface selection

The global **Pushback interface** preference selects either the Ground
Operations panel or the original BetterPushback **Legacy magic squares**.
The choice is remembered across simulator starts and the two interfaces are
mutually exclusive. Both use the same planner, commands, tug controller,
physics, route cache, and automatic-completion option.
When legacy mode is selected, the original per-aircraft **Magic squares
position** slider is available in Preferences and moves the complete stack
vertically between 20% and 80% of the selected monitor.

Ground Operations presents disconnect/reconnect and clear-signal actions in
the panel. Legacy mode restores the original shortcut windows and its original
disconnect/reconnect buttons. Enabling **Auto disconnect when done** for the aircraft
preference completes the post-push actions automatically in either mode.

### Optional legacy routes and Fast Ground Handling

**Legacy route recall** is a separate, default-off preference for both
interfaces. It recalls and saves routes using the original position/heading
cache without the newer gate-slot dialogs. Recall and replacement require a
start within 1 m and 1 degree of the saved position and heading, inclusive.
Saving a new route at the same start still replaces the previous route.
Existing in-session plans are retained when calling the tug. Emergency Tow
remains session-only, and the newer gate-route slots are not changed by this
option.

**Fast Ground Handling** independently skips artificial waits and timed handling
animations, not tug travel, towing or required pilot acknowledgements. On
aircraft with a hydraulic parking-brake valve, its brake handoff stops BPB's
pedal-brake writes after confirmation, then waits for both pedal readbacks to
fall below the existing threshold while the valve remains closed. Aircraft
with a mechanically locked/common brake retain the normal BPB hold through the
immediate lowering animation because their selected parking brake legitimately
retains master-cylinder pressure. Losing the parking brake restores BPB's hold.

**Pushback speed** is an independent global preference below Fast Ground
Handling: Normal (1x), 1.5x or 2x, with Normal as the default. Save preferences
to retain the selection; it is captured when the next operation starts.
It speeds up automatic towing and pushback, including curves, acceleration
and deceleration. X-Plane's simulation speed and parking-brake checks do
not change. Manual towing, tug approach/departure and handling animations
are not sped up. Grip and braking distance can limit the time saved.

The old **Classic Mode** preset is retired. Existing enabled Classic settings
are migrated once to Legacy magic squares, automatic completion, marshaller
off and Legacy route recall on; existing explicit values of the new settings
are retained. The Fast setting is retained independently. Fast and Legacy route
recall remain global and are saved through Preferences. Auto disconnect follows
the upstream per-aircraft setting, falling back to the previous global value
when no aircraft-specific value exists.

The global build script is located here and is called '```build_release```'.
Once you have the pre-requisite build packages installed, simply run:
***
```
$ ./build_release [-f]
```
This verifies the supplied dependency prefix and builds BetterPushback for the appropriate target platforms. Please note that this builds a
stand-alone version of the plugin that is to be installed into the global
Resources/plugins directory in X-Plane.
***
```
$ ./build_xpl.sh [-f]
```
This builds only the `.xpl` files. The option described above can also be used.
***
```
$ ./install_xplane.sh
```
Copy the .xpl files to the x-plane and change the quarantine attribute of the ```mac.xpl``` file.
In the script, just set ```XPLANE_PLUGIN_DIR``` accordingly.
***

For details on how to add tug liveries, see
`objects/tugs/LIVERIES_HOWTO.txt`.

To add a voice set, see `data/msgs/README.txt` for the information.

## Running the regression tests

The focused regression matrix requires a POSIX shell, C and C++ compilers,
Python 3, the independent dependency prefix used by the plugin build, and a
Git checkout with the historical reference commits and tags (not a source zip).
For the P5 migration, include the exact product projection and controller
source checks. These checks are skipped by the regular regression run:

```
$ BPB_TEST_MIGRATION=1 ./tests/run_all_tests.sh
```

The optional runtime comparison with the old library is a separate test.
See [support golden tests](tests/support_golden_notes.md) for details.

## User guide

See [USER_GUIDE.md](USER_GUIDE.md) for installation, the Ground Operations
color language, the normal pushback workflow, saved routes, Pause/Resume,
Emergency Tow, recovery controls, and the current/future roadmap.

## Commands

BetterPushback registers these X-Plane commands:

- `BetterPushback/start`: Start pushback (or reopen the planner as **Change
  plan** during the connected parking-brake hold).
- `BetterPushback/pause_resume`: Pause or resume automatic pushback
  without discarding the accepted route.
- `BetterPushback/stop`: End pushback and disconnect. This retains the legacy
  command path for compatibility but is presented distinctly from Pause.
- `BetterPushback/start_planner`: Open the pushback planner.
- `BetterPushback/stop_planner`: Close the pushback planner.
- `BetterPushback/connect_first`: Connect the tug before planning/pushback.
- `BetterPushback/call_emergency_tow`: Call the tug back after a completed
  operation for a one-time Emergency Tow.
- `BetterPushback/ground_ops_show_hide`: Show or hide Ground Operations.
- `BetterPushback/ground_ops_expand_collapse`: Expand or collapse Ground
  Operations.
- `BetterPushback/disconnect`: Internal compatibility command used by the
  automatic physical-disconnect sequence.
- `BetterPushback/cab_camera`: View from the tug cab.
- `BetterPushback/recreate_scenery_routes`: Recreate scenery routes from WED files.
- `BetterPushback/preference`: Open the preference window.
- `BetterPushback/reload`: Reload BetterPushback (disabled if pushback is running,
  the planner is open, or the preferences window is active).
- `BetterPushback/rebuild_airport_cache`: Force a fresh airport catalog while
  the plugin is idle. Readiness is available through `bp/airport_cache_ready`.
- `BetterPushback/abort_push`: Abort pushback during coupled push.
- `BetterPushback/manual_push_left`: Turn the tug left (manual push).
- `BetterPushback/manual_push_right`: Turn the tug right (manual push).
- `BetterPushback/manual_push_toggle`: Toggle manual push direction.
- `BetterPushback/manual_push_start`: Start/pause manual push (yoke used).
- `BetterPushback/manual_push_start_no_yoke`: Start/pause manual push (no yoke).

Note: For coupling add-ons, only `BetterPushback/start` is intended to be
mirrored to the slave. Other commands remain local.

The Ground Operations **Call tug** button dispatches
`BetterPushback/connect_first` through the normal command handler.

### Dependency and support ownership

The plugin no longer links libacfutils. The support modules and their
provenance are documented in [src/support/README.md](src/support/README.md).
A matching verified third-party dependency seed must be supplied separately;
see [deps/README.md](deps/README.md).

### CREDIT

Original version by skiselkov: https://github.com/skiselkov/BetterPushbackC

### DISCLAIMER

BetterPushback is *NOT* meant for flight training or use in real avionics. Its
performance can seriously deviate from the real world system, so *DO NOT*
rely on it for anything critical. It was created solely for entertainment
use. This project has *no* ties to Honeywell or Laminar Research.
