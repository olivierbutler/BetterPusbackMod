# BetterPushback User Guide

BetterPushback provides a pilot-guided pushback and towing workflow for
X-Plane 11 and 12. The Ground Operations window follows the tug from dispatch
through connection, pushback, disconnect, and final clearance while preserving
BetterPushback's established route planning and steering behavior.

This guide describes the owner-review release candidate. Availability on a
specific operating system or X-Plane version depends on the final release
package and its published compatibility notes.

## 1. Install and open

1. Close X-Plane before replacing an existing plugin installation.
2. Back up the current `BetterPushback` plugin folder and any saved route data.
3. Copy the complete release `BetterPushback` folder into
   `X-Plane/Resources/plugins`.
4. Start X-Plane and load the aircraft at a stand. Ground Operations opens
   automatically when BetterPushback connects to the simulator.

Do not copy only the `.xpl` binary. Tug objects, sounds, configuration files,
the wing walker, and supporting resources are part of the plugin.

## 2. Read the progress rail

Ground Operations uses five stages:

| Stage | Meaning |
| --- | --- |
| Tug | Tug selection, dispatch, approach, and service-area checks |
| Connect | Final approach, nose-gear capture, and lift |
| Comms | Route planning and brake-release coordination |
| Push | Pushback or tow movement, Pause, Resume, and stopping |
| Clear | Lowering, disconnect, tug clearance, and the final hand signal |

The node colors are operational cues:

| Appearance | Meaning | Pilot response |
| --- | --- | --- |
| Bright green with a strong ring | The current stage is progressing normally | Monitor the operation |
| Amber/orange | Progress is blocked on a required pilot action | Expand the panel and follow the PILOT ACTION card |
| Green | The stage is complete | No action required |
| Cyan outline | The stage is still in the future | No action required |

Red is not used for normal operation. It is reserved for a future explicit
fault or safety-stop condition. A destructive alternative such as **End
operation** does not make the stage red.

Color is never the only status indicator. The stage name, status, CURRENT TASK
or PILOT ACTION heading, task wording, and button label describe what is
happening.

## 3. Window modes

- **Compact rail:** Shows only the five stages. Click the rail to expand it.
  Dragging moves it without expanding. Compact mode intentionally has no
  tooltips.
- **Expanded panel:** Shows airport and weather context, current status, task,
  speed, remaining distance, captions, and available controls.
- **Collapsed:** Click the minus control, hold the pointer over it for about one
  second, or click the expanded stage rail.
- **Pop-out:** Use the pop-out control to move Ground Operations into a native
  operating-system window, including another display.
- **Hidden:** Use the X control or the show/hide command. Hiding the window does
  not cancel the operation. The window remains hidden for the current session
  until the pilot shows it again, but opens automatically at the next simulator
  start.

At simulator start, Ground Operations is visible for eligible airliners while
the aircraft is stopped on the ground. Outside an active operation, it
automatically hides once the aircraft begins taxiing and restores when the
aircraft stops. General-aviation aircraft do not display either operational
interface. For an eligible airliner, using the show command while moving is a
manual override that keeps the window visible until the pilot hides it again.

Positions are remembered by window mode, monitor, and side. If a saved display
is removed or resized, the window is recovered into a visible area. Ground
Operations always opens in the compact presentation at simulator start,
regardless of its last presentation.

BetterPushback protects xPilot (`org.vatsim.xpilot`) from both **Eye Tracker
Plugin Exclusion** and **ACF Plugin Exclusion (Experimental)**. It is not
listed, and older saved exclusions for xPilot are ignored.

The Preferences window provides **Standard**, **Large**, and **Extra large**
Ground Operations sizes. The selected size scales the complete compact rail or
expanded panel, including its text, controls, spacing, and click targets, so
larger text is not forced back into the original fixed-size layout.

The global **Pushback interface** preference selects either **Ground
Operations** or the original **Legacy magic squares**. The selection changes
immediately while BetterPushback is idle and is retained after **Save
preferences**. Only one operational interface runs at a time. Changing this
preference does not change the planner, tug physics, route cache, or pushback
controller. Ground Operations size and auto-expand settings are preserved while
legacy mode is selected and return unchanged when Ground Operations is selected
again.

In Legacy magic squares mode, use **Magic squares position** in Preferences to
move the complete stack vertically. This is the original legacy placement
control; the squares themselves are buttons and are not dragged directly.

The global **Auto-expand for pilot actions** preference is off by default. When
enabled, a compact visible rail expands when a new pilot action is required,
except for **Call tug** and **Call tow back**, and collapses one second after
that action is completed. The completed action collapses the expanded panel
whether it was opened automatically or manually. It never reopens a hidden
window. A second required action during the delay keeps the panel expanded.
With the preference disabled, expand and collapse are entirely manual.
Toggling the option takes effect immediately; select **Save preferences** to
retain it across simulator starts.

The per-aircraft **Auto disconnect when done** preference controls the final
post-push interaction and is remembered across simulator starts. It is off by
default, preserving the manual disconnect and clear-signal acknowledgements
described below. Existing global values remain the fallback until an
aircraft-specific choice is saved.

## 4. Normal pushback

### Call the tug

The operation begins at an amber/orange **Tug** node and a **Call tug** PILOT
ACTION. Nothing is dispatched automatically. Press **Call tug** when the
aircraft and ramp are ready.

After the call is accepted, the Tug node changes to bright green. Tug selection,
dispatch, approach, and connection preparation proceed automatically. The panel
explains any door, GPU, ASU, or parking-brake condition that prevents progress.

### Plan the push

After the tug captures the nose gear, it stops before lifting. The **Comms** node
turns amber/orange and the panel presents **Plan push**. Open the overhead
planner, place the route manually, and accept it.

The blue line is the planned nosewheel trajectory. The translucent magenta band
is a wingspan-wide visual-clearance aid. It is not automatic collision
detection; the pilot remains responsible for verifying the route and clearance.

### Release the parking brake

When the tug is connected and the route is ready, the panel displays the next
required brake action. The Comms node remains amber/orange until the required
condition is satisfied. A **Change plan** control may be available while the
aircraft is connected and held by the parking brake; it is an optional control,
not the required action itself.

### Monitor, pause, or end

During a normal push the **Push** node is bright green. **Pause push** requests a
controlled deceleration and retains the accepted route and steering state.
After the tug reaches a stationary pause, **Resume push** becomes a required
pilot action and the Push node is amber/orange.

**End operation** is different from Pause. It discards the remaining route and
continues through a safe stop and disconnect sequence at the current position.
The confirmation step prevents accidental activation.

### Disconnect and clear

At the route end, set the parking brake when requested. The tug lowers and
releases the nose gear. At **Ready to disconnect**, choose **Disconnect tug** to
continue or **Reconnect** if the connection must be restored.

The global **Display marshaller** preference controls whether the wing walker
is used during normal operations and is enabled by default. When displayed, he
can walk in from the side and look towards the aircraft before it stops.
The early entrance requires a suitable automatic reverse route and space
around the predicted signal position. If the aircraft stops slightly beyond
the planned position, the worker stays on the same spot when it remains
clear. If no approach is possible, he can appear at the established 30-yard
nose clearance. He presents animated STOP, STANDBY, and CLEAR signals. When
the clear signal is visible, **Acknowledge** it in the panel.
Acknowledgement does not shorten the established minimum signal-display time.
Once the tug starts its return, the marshaller finishes the signal, lowers
the wands and walks up to 30 m towards the side announced by the crew.
If the tug path or terrain blocks the walk, he takes a shorter path, uses
the other side or stays in place. At the end of the walk he can remain
visible until you look away or taxi past him.
The animation does not delay the tug or operation completion. The same
departure applies in Classic and with Fast Ground Handling enabled.

With **Auto disconnect when done** enabled, the workflow is unchanged through
the request to set the parking brake. After the brake is set, BetterPushback
automatically approves **Disconnect tug** and acknowledges the final pin/clear
signal. No further pilot action is required, but the tug still lowers, releases,
moves to the selected side, presents its signals, and observes the same 15-second
minimum clear-signal display before departure.

### Fast Ground Handling

The separate **Fast Ground Handling** preference removes artificial pauses,
voice-message waits and timed handling animations, including lowering and
disconnect after the parking-brake handoff. Tug travel and aircraft towing
remain normal. Fast does not approve Disconnect or Acknowledge on the pilot's
behalf; that remains the upstream interface/automatic-completion policy.

On aircraft with a hydraulic parking-brake valve, BPB stops writing its own
pedal request after the valve is closed and asks you to release any remaining
pedal input. Lowering remains paused until the pedal readbacks are below the
existing threshold and the parking brake remains secured. Aircraft with a
mechanically locked/common brake keep the normal BPB hold through the immediate
lowering animation because their parking-brake pressure is also reported as
pedal pressure. Parking-brake loss restores BPB's hold. There is no
timeout-based disconnect; use **Abort pushback** if an input never clears.

### Pushback speed

The separate **Pushback speed** selection, directly below Fast Ground
Handling, offers **Normal (1x)**, **1.5x** and **2x**. Normal is the default.
Choose **Save preferences** to keep the value across restarts. It applies to
the next operation, not an operation already underway, and works independently
of Fast Ground Handling, interface choice and saved-route preferences.
Known active shared-cockpit connections retain normal speed. A movement fault
stops automatic driving; use Stop to end from a stationary hold, or Abort.

The selection speeds up movement along an automatic route, including turns,
acceleration and deceleration. X-Plane's simulation rate does not change.
It also applies to automatic Emergency Tow, but not manual towing, tug
approach/departure, lifting or disconnect. Parking-brake checks and the
handoff are unchanged. The factor applies to driving, not waiting for
clearance or the pilot. Grip and braking distance can limit the time saved.
Normal (1x) uses the original driving path.

Saving/reloading preferences is blocked until the operation has fully ended,
including after Stop while the tug is still disconnecting. A reload request
that becomes unsafe before execution is discarded, not deferred until later.

In **Preferences > Miscellaneous**, **Automatic Update Check** defaults to on.
BPB checks GitHub when the plugin starts or reloads. Turn it off and select
**Save preferences** to clear the planner's update notice immediately and
stop future checks. Turning it back on resumes checks at the next start or
reload. This setting does not control SkunkCrafts Updater.

Diagnostic telemetry's existing `effective_max_*_speed_mps` values describe
longitudinal cruising limits before dynamic limits, not guaranteed actual or
tug speeds. Slave-side values are local and do not synchronize the master's
factor. Distribution builds keep runtime telemetry disabled by default.
When diagnostic recording is enabled, a changed movement profile starts a new
CSV segment so its metadata stays correct across automatic/manual switches.

### Tug model and articulated towbar (experimental)

In **Preferences > Settings related to the current aircraft > Tug model**,
choose **Automatic** (the default for each aircraft) to select a compatible
tug at random, or select an installed model such as `TEVY-Towbar.tug` and Save.
The choice is remembered by ACF filename, like the other aircraft preferences.
The old global tug selection is not inherited: choose the desired model
separately for each aircraft after upgrading. All aircraft, airport and model
compatibility checks remain active. If the requested model is missing or incompatible, BPB
reports the problem instead of silently substituting another model. Choose
Automatic to return to the ordinary selection. Emergency Tow and shared cockpit
always use automatic selection and do not support towbar models.

The articulated towbar tractor keeps the aircraft on its own nose gear and
uses the existing pushback controls, Fast Ground Handling and speed settings.
It does not lift the gear or take ownership of nosewheel rotation. This is an
experimental generic towbar model, not an aircraft-specific towing certification.
See [Towbar design](TOWBAR_DESIGN.md) for geometry, credit and test coverage.

During manual towbar movement, both the nose-wheel and towbar joints are
regulated together in either direction. A rapid steering reversal can be
moderated to keep the articulation within its geometry limits. The existing
hard movement limits, automatic pushback and parking-brake behavior are
unchanged.

## 5. Saved routes

The default-off **Legacy route recall** preference selects the original
position/heading route cache in either interface. The empty planner recalls
the nearest compatible route within 30 metres and 10 degrees automatically,
without a gate-slot selection/replacement dialog. It does not replace an
already prepared in-session plan. Routes are saved at pre-planned pushback
start or once a late plan is accepted. Emergency Tow, slave and manual-push
save exclusions remain. Calling the tug retains a completed pre-plan when
this option is enabled. The original cache and the newer gate slots are
separate: Legacy route recall never writes the newer slots.

With Legacy route recall disabled, the upstream slot workflow below is
unchanged.

At a published airport start, BetterPushback can identify a gate or stand only
when the live nosewheel position and heading uniquely match it within the
plugin's strict tolerance. A matching airport, stand, and compatible aircraft
profile can have two independent route slots.

- Select an existing slot to reuse a route.
- Select an explicit slot when replacing a saved route.
- Accepting an unchanged recalled route does not rewrite it.
- Arbitrary-position, off-anchor, saved-situation, and Emergency Tow routes are
  session-only and cannot list, load, replace, or save persistent slots.

If no unique published start is recognized, plan the route normally for the
current operation. The panel and log explain why persistent saving is disabled.

BetterPushback prepares its airport and ramp catalog within the plugin during
initialization on Windows, Linux and macOS. It checks the effective scenery
order, active `apt.dat` and selected navigation inputs using file metadata.
An unchanged compact cache is reused without reading APT or CIFP contents
again. Cache reuse compares selected sources, file identities, sizes and
modification times, not metadata-only change timestamps. Changed inputs are
parsed and verified before the replacement cache is published. No separate
cache executable is required. Pushback commands remain unavailable until the
catalog is ready.

Saved push-route slots are stored separately and are not removed by a cache
rebuild. The new cache is under `Output/caches/BetterPushbackAirports.v2.cache`;
the previous airport cache is not deleted or rewritten. Launching the same
installation through an alias or its physical path uses the same physical
cache root. If preparation fails, check `Log.txt` and use **Reload
BetterPushback** to retry. **Rebuild airport cache** forces a fresh
preparation while the plugin is idle. Both actions are unavailable during
active pushback or route planning. The read-only dataref
`bp/airport_cache_ready` is 1 only when the catalog and operational plugin
are ready for use.

If source contents are edited while preserving the source file identity
and its size and modification time, use **Rebuild airport cache**.

## 6. Emergency Tow

After a completed normal operation, **Call tow back** starts a guarded one-time
Emergency Tow. The tug returns, reconnects, and opens the manual planner at the
aircraft's live position.

Emergency Tow uses no saved routes and does not display the wing walker. Pause,
Resume, and End operation remain available. After final disconnect and tug
departure, BetterPushback returns to its normal cold-start state.

## 7. Commands and recovery

### Migration from Classic Mode

The old Classic preset is replaced by independent preferences. An enabled
old preset initializes missing settings to **Legacy magic squares**, **Auto
disconnect when done** on, **Display marshaller** off and **Legacy route
recall** on. Existing explicit new settings take precedence; **Fast Ground
Handling** is retained separately. The old preset is then marked inactive so
later preference changes are not overwritten on restart.

The most useful assignable commands are:

| Command | Purpose |
| --- | --- |
| `BetterPushback/ground_ops_show_hide` | Show or hide Ground Operations |
| `BetterPushback/ground_ops_expand_collapse` | Switch between compact and expanded views |
| `BetterPushback/start` | Start pushback or reopen Change plan during the connected hold |
| `BetterPushback/pause_resume` | Pause or resume without discarding the route |
| `BetterPushback/stop` | End pushback and disconnect |
| `BetterPushback/start_planner` | Open the manual planner |
| `BetterPushback/stop_planner` | Close the planner |
| `BetterPushback/acknowledge_clear` | Acknowledge the final clear signal |

Classic menu commands remain available as a recovery path. If the Ground
Operations window cannot initialize, the operational commands still remain
available.

## 8. Offline behavior, privacy, and diagnostics

The normal pushback workflow uses simulator-local aircraft, airport, and weather
context and remains usable offline. Ground Operations shows the source and
freshness of the displayed context.

Runtime telemetry recording is disabled in normal release builds. Diagnostic
builds can enable bounded per-operation CSV telemetry for troubleshooting. Such
files remain local unless the user deliberately shares them.

When reporting a problem, include the X-Plane version, operating system,
aircraft, airport and stand, display arrangement, the exact workflow step, and
the relevant `Log.txt`. Keep a backup of the previous working plugin until the
new release has passed a complete local pushback.

## 9. Current release scope

The current owner-review candidate includes:

- compact and expanded Ground Operations presentations, including pop-out and
  remembered multi-monitor placement;
- explicit Call tug, Plan push, and brake gates, with manual disconnect and
  clear-signal gates unless automatic completion is enabled for the aircraft;
- manual route planning with the legacy route-following behavior;
- two guarded saved-route slots per matching gate/stand and aircraft profile;
- Pause/Resume and safe End operation behavior;
- normal-operation wing-walker signals and one-time Emergency Tow;
- simulator-local flight and weather context;
- default-off runtime telemetry and classic-command recovery paths.

Release acceptance still depends on the owner's final review, supported-platform
builds, packaging checks, and live simulator validation.

## 10. Future roadmap

The following items are candidates for separate owner approval and validation,
not promises for the current release:

- user-selectable display language with an Automatic/X-Plane-language option,
  explicit overrides, English fallback, and locale-specific short rail labels;
- optional SDK 4.4 native ImGui rendering with an earlier-runtime fallback;
- a separately scoped projected-ImGui planner overlay prototype;
- broader Windows, macOS/Metal, Linux, X-Plane 11/12, multi-display, scaling,
  VR, and long-session validation;
- additional accessibility, recovery, and tug-driver presentation refinements
  supported by measurable acceptance criteria.

Operational behavior changes remain separate from renderer modernization so
each change can be reviewed, measured, and rolled back independently.

## 11. Safety notice and credits

BetterPushback is an entertainment add-on. It is not intended for flight
training, real-world aircraft operation, or safety-critical use.

Original Better Pushback by Saso Kiselkov. This maintained fork and its release
materials preserve the repository's existing copyright, license, attribution,
and third-party asset notices.
