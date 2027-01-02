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

### Recommended: GitHub Actions 3-OS CI & Unified CMake (Official Releases)

Official release bundles are built and packaged automatically via **GitHub Actions** (`.github/workflows/build.yml`), which compiles universal macOS (`x86_64` + `arm64`), Linux (`x86_64`), and Windows (`x86_64`) binaries using unified CMake, generates and verifies the companion PDF User Guide, and uploads a ready-to-install `BetterPushback_V<version>.zip` artifact.

For local CMake builds (macOS, Linux, or Windows cross-compile):

```bash
git clone --recursive https://github.com/olivierbutler/BetterPusbackMod.git
cmake -S BetterPusbackMod/src -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

*(CMake automatically initializes the `src/ImgWindow` and nested `ImGee` submodules if a checkout was cloned without `--recursive`. A matching sibling checkout of `libacfutils` is required; see [libacfutils Library Required](#libacfutils-library-required) below.)*

### Versioning & Releases

Plugin versions (`BP_PLUGIN_VERSION`), PDF headers, and release `.zip` filenames are stamped automatically at build time from the latest git tag via `git describe --abbrev=0 --tags`.

- **Branch / PR pushes** produce test `.zip` artifacts stamped with the most recent existing tag.
- **Official releases & hotfixes:** Create and push a new git tag on the tested commit (for example `git tag v1.19 && git push origin v1.19`, or draft a new release tag in the GitHub UI). Pushing the tag automatically triggers the 3-OS GitHub Actions workflow to build and package `BetterPushback_V1.19.zip` cleanly.

### Legacy Local Scripts & Docker (Deprecated for Official Releases)

> **Deprecated for official releases:** The legacy shell scripts (`build_release`, `build_xpl.sh`, `install_xplane.sh`) and Docker workflow (`Dockerfile.win-lin` / `README-docker.md`) are retained for local development, debugging, and quick testing only. Always use GitHub Actions CI (or unified CMake) for official release builds so all submodules, Panel Graphics flags, and generated PDF/Markdown documentation assets stay in sync.

For reference on the legacy scripts:
- `./build_release [-f]` -- legacy local multi-platform packaging script (`-f` invokes Docker on macOS; see `README-docker.md`).
- `./build_xpl.sh [-f]` -- builds only the `.xpl` binaries locally (`-m` emulates enlarged macOS Ground Operations layout on Windows/Linux).
- `./install_xplane.sh` -- copies local `.xpl` outputs to `XPLANE_PLUGIN_DIR`.

For details on how to add tug liveries, see `objects/tugs/LIVERIES_HOWTO.txt`.
To add a voice set, see `data/msgs/README.txt`.

### Modernized Preferences UI & Operational Interface Selection

BetterPushback uses **ImgWindow v2** + **ImGee** (`ImGui v1.92.8`) with native **X-Plane 12 Panel Graphics** rendering (automatically falling back to OpenGL on X-Plane 11 and earlier XP12 runtimes via `DynaXPLM`):

- **3-tab Preferences window:** Organized into **Interface & Audio** (UI language, ground crew language & volume slider with live multi-accent audio preview, OpenAL output devices, and monitor selection), a dedicated **per-aircraft tab** (titled with the loaded aircraft's name on XP12 or `.acf` filename on XP11), and **Miscellaneous** (marshaller, route recall, Fast Ground Handling, tug staging, pushback speed, and eye-tracker exclusion).
- **Window controls:** Supports live font zoom (`Cmd`/`Ctrl` + mouse wheel or toolbar), light/dark themes, Glass transparency/tint, dynamic cursors, OS pop-out windows, VR placement with Follow-on-Teleport, and a searchable **in-sim User Guide** (**Plugins > Better Pushback > View Documentation > User Guide** or the **User Guide** button in Preferences).
- **Unified Pushback Interface selector:** Located in the lower panel across all tabs, switching cleanly between **Ground Operations** (interface size, button click volume with live preview, auto-expand) and **Magic Squares** (global override, per-aircraft vertical position 20%-80%, and per-aircraft visibility). Both interfaces share the same planner, commands, tug controller, physics, route cache, and auto-disconnect behavior.

### Optional legacy routes and Fast Ground Handling

**Legacy route recall** is a separate, default-off preference for both
interfaces. It recalls and saves routes using the original position/heading
cache without the newer gate-slot dialogs. Existing in-session plans are
retained when calling the tug. Emergency Tow remains session-only, and the
newer gate-route slots are not changed by this option.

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
are migrated once to Magic Squares, automatic completion, marshaller
off and Legacy route recall on; existing explicit values of the new settings
are retained. The Fast setting is retained independently. Fast and Legacy route
recall remain global and are saved through Preferences. Auto disconnect follows
the upstream per-aircraft setting, falling back to the previous global value
when no aircraft-specific value exists.

## Running the regression tests

The focused regression matrix requires a POSIX shell, a C compiler, Python 3,
and the same sibling `libacfutils` dependency tree used by the plugin build.
Run all current suites with:

```
$ ./tests/run_all_tests.sh
```

## User guide

See [Documentation/md/USER_GUIDE.md](Documentation/md/USER_GUIDE.md) (and the companion PDF in [Documentation/BetterPushback_User_Guide.pdf](Documentation/BetterPushback_User_Guide.pdf)) for installation, the Ground Operations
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
- `BetterPushback/user_guide`: Open or close the searchable in-sim User Guide window.
- `BetterPushback/reload`: Reload BetterPushback (disabled if pushback is running,
  the planner is open, or the preferences window is active).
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

### libacfutils Library Required

I removed from the project. It need to by downloaded separatly. To make sure you have a matched version, take the fork in my repository.
To connect with the library setup the Library in the "CMakeLists.txt" File in the "src" directory.

file(GLOB LIBACFUTILS "../../../libs/libacfutils")

As I found out in the last view days the relation to this library are very hard and many issues come from here ... it is not possible to splitup the library.

The library can be found here:
https://github.com/olivierbutler/libacfutils

### Credits & Modernization

- **Original Author:** Sašo Kiselkov (`@skiselkov`) -- https://github.com/skiselkov/BetterPushbackC
- **X-Plane 12 Maintainer:** Olivier Butler (`@olivierbutler`) -- https://github.com/olivierbutler/BetterPusbackMod
- **UI Modernization, Panel Graphics & Build Infrastructure:** Steven L. Goldberg (`@slgoldberg`) -- X-Plane 12 Panel Graphics migration via [ImgWindow v2](https://github.com/slgoldberg/ImgWindow), [ImGee](https://github.com/slgoldberg/ImGee), and [DynaXPLM](https://github.com/slgoldberg/DynaXPLM) (`ImGui v1.92.8`), redesigned Preferences & live multi-accent audio preview UI, searchable in-sim User Guide & dual-target PDF pipeline, and unified CMake + 3-OS GitHub Actions CI.
- **Additional Contributors:** Robwell, `@EZSIMULATIONS` (Ground Operations panel), `@wahltho` (Fast Ground Handling, pushback speed, and community fixes).

### DISCLAIMER

BetterPushback is *NOT* meant for flight training or use in real avionics. Its
performance can seriously deviate from the real world system, so *DO NOT*
rely on it for anything critical. It was created solely for entertainment
use. This project has *no* ties to Honeywell or Laminar Research.
