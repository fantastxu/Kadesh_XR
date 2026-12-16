# Hand gesture design: both hands replace both controllers

> Version: 2026-12-15 · Status: **design draft, implementation not started** · Target platform: Meta Quest 3 (standalone)

Split out of `Docs/controller-free-input-design.md` (2026-12-05), whose section 5 had only a candidate table. That document keeps head gaze and voice, which are postponed; this one replaces its section 5. The mapping below was worked out with the maintainer on 2026-12-15.

## 1. Goal and principles

**Goal**: every function of the two controllers (`Docs/controller-mapping.md`, second edition) can be done with bare hands, so the whole tutorial and a campaign mission can be played without controllers. Controllers stay; the player switches by picking them up or putting them down.

**Principles**:
1. **Same structure as the controllers.** Pointer hand (right by default) = mouse: ray, clicks, camera. Modifier hand (left by default) = keyboard: held modifiers, menus. Code is written by role (`pointerHand` / `modifierHand` in `xr.c`), so left-handed mode swaps them as with controllers (with the exceptions of section 6).
2. **Held modifiers stay held.** A modifier is active exactly while the left hand holds its gesture, and the right hand can click/box-select at the same time, as with the controller grip + trigger. No "pick a mode in a menu, then click" sequences for frequent actions (rejected by the maintainer: too many steps).
3. **Few, robust gestures.** Only hand shapes Quest tracks well carry frequent actions: index pinch, fist, palm orientation, whole-hand movement. Direction of a hand movement is preferred over finger shape, since the whole-hand position is tracked well even when fingers are occluded.
4. **No haptics, so every action gets visible or audible feedback** (section 7).
5. **Avoid system gestures.** Palm facing the head + pinch is the system menu gesture: on the left hand the app receives it as the menu button; on the right hand it belongs to the system (Meta home) and must never be needed.

## 2. Mapping

| | Left hand (modifier hand) | Right hand (pointer hand) |
|---|---|---|
| Ray | — | System hand aim ray = cursor |
| Index pinch | **Hold** = Shift. **Quick pinch** (released within ~370 ms, measured in H0; no right-hand click meanwhile) = move command `M` | Left button: click, drag box select, double click |
| Middle pinch | Quick pinch = focus `F` (again = zoom in, as pressing A twice) | `Esc` / back |
| Fist + drag | **Modifier disc** (section 3): Ctrl, Ctrl+Shift, Alt, Ctrl+Alt, Z, right button | **Grab the world** (section 4): orbit and zoom, one hand |
| Palm up | **Command disc** = the existing radial menu, picked with the right hand (section 5) | — |
| Palm facing head + pinch | Menu button ☰ (system gesture): short = pause, long = XR settings menu | System, not used |

Controller-to-hand table (every row of `Docs/controller-mapping.md`):

| Controller | Function | Hands |
|---|---|---|
| Pointer ray | Cursor | Right hand aim ray |
| Pointer trigger | Left button | Right index pinch |
| Pointer grip | Right button (game's right-click menu) | Modifier disc sector RIGHT + right index pinch |
| Pointer stick | Orbit camera | Right fist grab |
| Pointer stick press | Move `M` | Left quick index pinch |
| A | Focus `F` | Left quick middle pinch |
| B | `Esc` / back | Right middle pinch |
| Modifier grip | Shift | Left index pinch held |
| Modifier trigger | Ctrl | Modifier disc |
| Grip + trigger | Ctrl+Shift (force attack) | Modifier disc |
| X | Alt | Modifier disc |
| Trigger + X | Ctrl+Alt (guard) | Modifier disc |
| Y | Special ability `Z` (hold + target; press alone = no target) | Modifier disc (hold + target); no-target use from the command disc |
| Modifier stick up/down | Zoom | Fist grab, pull toward / push away |
| Stick flick left/right | Previous / next formation | Left microgesture swipe left / right (section 9) |
| X + flick | Focus back / forward | Left microgesture swipe back / forward (section 9) |
| Modifier stick short press | Sensors manager `Space` | Left microgesture tap (section 9) |
| Modifier stick held | Radial menu | Left palm up |
| ☰ short / long | Pause / XR settings menu | Left palm facing head + pinch |

Move command flow with hands: select ships → left quick index pinch (move mode) → aim the plane position with the right ray → hold the left index pinch and move the right ray up/down for height → right index pinch to confirm. The left index finger does all of it, as the left grip does with controllers.

Shift keeps its own direct gesture because its three held uses are all frequent: add/remove a ship from the selection (Shift+click), add a box to the selection (Shift+box), and height in the move command (Shift + vertical pointer motion), which every non-planar move needs and lesson 5 of the tutorial requires. Its other uses (Shift+number, Shift+Tab, Shift+F6/F7) are not held modifiers in the controller mapping either.

## 3. Modifier disc (left fist + drag)

A marking menu for the held modifiers other than Shift.

- **Open**: make a fist with the left hand (no extra "wrist forward" condition for now, maintainer 2026-12-15: idle hands often read as a fist in H0, so only the drag threshold guards against false modifiers; add the condition later if false triggers or discomfort show up). The disc appears at the position of the hand at that moment, fixed in space there (not following the hand, since moving the hand is the selection), facing the head.
- **Select**: drag the fist from that point in a direction. Past a threshold (8 cm, maintainer 2026-12-15; in H0 the maintainer naturally moved 20-27 cm) the sector in that direction becomes the active modifier, and its key(s) go down.
- **Lock**: once selected, the choice is locked; drifting hand movement while the right hand works does not switch it. To pick another, release the fist and start again. (Alternative to try: dragging back to the centre cancels.)
- **Release**: opening the fist releases the modifier keys. A fist without a drag sends nothing.
- After a selection the disc fades out; a label next to the cursor shows the active modifier (section 7).
- Experts can flick without looking; the disc is the reminder for everyone else.

Layout (sketch, related modifiers next to each other; Ctrl column on the left, Alt on top):

```
                 Alt (focus on click)
   Ctrl+Alt (guard)            Z (special ability)
   Ctrl (attack)               RIGHT (right button)
                 Ctrl+Shift (force attack)
```

Sector RIGHT turns the next right index pinch into a right-button click (the game's right-click menu; −1 in the build manager). The menu's frequent commands (move, dock, harvest) have other entries, so a slower path is acceptable.

Implementation: the sector logic, hysteresis and drawing of `xrradial.c` can be reused; the key output goes through `xrcmd.c` like every synthesized key.

## 4. Grab the world (fist)

- **One hand**: a right-hand fist grabs the world. Moving the fist left/right turns the camera azimuth, up/down the elevation, toward the body / away from it zooms in / out. Hand and world move 1:1 (the angle the hand moves around the head is the angle the world turns), which follows the plan's comfort rule that the world moves only when driven by the player's hands. Output goes into the game's `camJoy*` path or an equivalent direct camera update; CAMERA SENSITIVITY scales the gain.
- **One hand only.** Two-hand grab (pull apart to zoom, turn to rotate) was dropped by the maintainer on 2026-12-15: the left fist belongs to the modifier disc, so the right fist alone grabs the world. Simpler, and the disc opens without waiting to see whether a second fist follows.
- The game's camera only orbits its focus point and changes distance; there is no free panning. Moving the focus is done with focus commands, as before.
- While the right hand is a fist its ray is frozen and the cursor does not move; the right hand cannot click while grabbing (acceptable: grabbing and clicking are rarely needed together).

## 5. Command disc (left palm up)

- **Open**: turn the left palm up (toward the face) and hold briefly (~200 ms). The existing radial menu (`xrradial.c`, groups, tactics, rarer commands, two levels) appears above the left palm.
- **Select**: with the right hand: ray + index pinch, or poke the sector with the right index fingertip. Same rules as the controller radial menu: sub-rings, centre = back/close, right middle pinch (Esc/B) = back.
- The left hand only carries the disc. A left pinch while the palm faces the head is the system menu gesture (☰), so selection is never done with the left hand.
- Additions to the main ring for functions that have no direct gesture yet: sensors manager, next/previous formation, focus back/forward, special ability without target.
- Same opening conditions as now (`ri.canOpen`): stereo HUD showing, game in progress, no NIS, etc.

## 6. Left-handed mode

Roles swap as with controllers, but the system gestures don't:
- The menu gesture (palm facing head + pinch) stays on the left hand.
- With the roles swapped, the command disc sits on the right palm. A right pinch while the right palm faces the head goes to the system (Meta home), so in left-handed mode the command disc must be picked by ray or poke from the left hand only, never by pinching the right hand while its palm is up. Palm-up detection on the right hand should require "palm up" rather than "palm facing the head" to stay clear of the system gesture.

## 7. Feedback (no haptics)

| Event | Feedback |
|---|---|
| Shift held | `SHIFT` label next to the cursor |
| Modifier disc selection | Disc sector highlight, short sound, label next to the cursor (`ATTACK`, `GUARD`, `FOCUS ON`, `SPECIAL`, `RIGHT`) until released |
| Move mode | The game's move plane + short sound |
| Focus | The camera motion itself |
| Esc | Short sound |
| Grab start / end | Small grab indicator at the fist, soft sound |
| Command disc sector hover / run | Same as the controller radial menu, sounds instead of pulses |
| Hand lost by tracking | Everything that hand held is released, a hint on the HUD |

## 8. Configurable bindings (required from the first step)

Requirement from the maintainer (2026-12-15): any gesture can later be moved to another function without code changes, and once the features exist there will be a binding menu. So the mapping of section 2 is **data, not code**: recognizers and actions are separate layers from H1 on.

```
 hand joints / aim / pinch values ──► gesture recognizers ──► gesture inputs ──► binding table ──► actions
                                          (fixed code)          (named)          (config)        (xrcmd / keys / camera / discs)
```

**Gesture inputs** (named by role, `pointer.` / `modifier.`, so left-handed mode needs no second table), in three kinds:

| Kind | Inputs | Meaning |
|---|---|---|
| Hold | `index.hold`, `middle.hold`, `palm_up` | Active while the gesture is held |
| Tap | `index.tap`, `middle.tap`, microgesture `tap`, `swipe_left/right/forward/back` | Fires once (quick pinch: released within the threshold, no click on the other hand meanwhile) |
| Drag | `fist.drag` | A start point and a 3D offset while held |

**Actions**:

| Kind | Examples | Source |
|---|---|---|
| Held key | `key:shift`, `key:ctrl`, `key:ctrl+alt`, `key:z`, `button:left`, `button:right` | Down while the input is held |
| Command | `cmd:move`, `cmd:focus`, `cmd:esc`, `cmd:sensors`, `cmd:formation_next`, any `xrcmd` command | Runs once; the same command names as `xrcmd.c` and the radial menu |
| Disc | `disc:modifiers`, `disc:commands` | Opens a disc; the modifier disc's sectors are themselves bindings (`held key` actions) |
| Continuous | `camera:grab` | Uses a drag input's offset |

**Compatibility rules** (checked when loading, invalid lines logged and ignored): a hold input takes a held key, a command (fires on press) or a disc; a tap input takes only a command; a drag input takes `camera:grab` or a disc that is picked by direction. Fixed, not bindable: the pointer aim ray, the system menu gesture (palm facing head + pinch on the left hand) and anything on the system's right-hand gesture. Two bindings on one input, or a tap and a hold on the same finger that the recognizer can't tell apart, are reported as conflicts.

**Config file** `<data>/xr-hands.cfg` (plain text, the defaults of section 2 written out on first run, re-read when changed, like `xrcmd`). Sketch:

```
# input                  = action
modifier.index.hold      = key:shift
modifier.index.tap       = cmd:move
modifier.middle.tap      = cmd:focus
pointer.index.hold       = button:left
pointer.middle.tap       = cmd:esc
modifier.fist.drag       = disc:modifiers
pointer.fist.drag        = camera:grab
modifier.palm_up         = disc:commands
disc.modifiers.up        = key:alt
disc.modifiers.up_right  = key:z
disc.modifiers.down_right = button:right
disc.modifiers.down      = key:ctrl+shift
disc.modifiers.down_left = key:ctrl
disc.modifiers.up_left   = key:ctrl+alt
# tuning
param.quick_pinch_ms     = 370
param.disc_drag_cm       = 8
param.palm_up_ms         = 200
```

**Binding menu (later)**: a HANDS page in the XR settings menu (`xrmenu.c`), next to CONTROLS: lists each input with its action; pick an action from a list filtered by the compatibility rules; "test" mode that shows the live recognized gesture (the H0 readout reused); reset to defaults. The options' CONTROLLER page (`xrctlpage.c`) shows the current hand bindings from the same table, so the help text never goes stale.

Option for later: give the controllers the same input/action table, so controller buttons become rebindable through the same menu. Not planned now; the action vocabulary is shared from the start so this stays possible.

## 9. Microgestures (used, decided 2026-12-15 after H0)

Meta's `XR_META_hand_tracking_microgestures` (Quest 2/Pro/3, runtime v74+) adds five boolean paths per hand to the `XR_EXT_hand_interaction` profile: thumb tap on the middle segment of the index finger, and thumb swipes left / right / forward / backward along it. They fire once at the end of the motion, like a D-pad. The hand pose they need (thumb raised above the index finger, other fingers slightly curled, not a fist) is close to the loose fist, so they may conflict with the fist detection of sections 3 and 4.

H0 measured 5/5 on every microgesture, both hands, and no pinch fired during them; but a closing fist produced occasional false taps (3 and 1 in 10 fist cycles). The maintainer decided to use them. Default bindings (modifier hand): swipe left / right = previous / next formation (`Shift+Tab` / `Tab`), swipe back / forward = focus back / forward (`Alt+←` / `Alt+→`), tap = sensors manager (`Space`). Microgestures are ignored while that hand is a fist and for a short time after it opens (to be tuned, start ~300 ms). The pointer hand's microgestures stay unbound (free slots for the binding table). The command disc keeps these commands too.

## 10. Recognition test first (step H0)

Before implementation, a small test mode in the game, worn by the maintainer:

1. **Runtime support**: list the extensions (`XR_EXT_hand_tracking`, `XR_EXT_hand_interaction`, `XR_FB_hand_tracking_aim`, `XR_META_hand_tracking_microgestures`) via XR Operator `get_instance_info` or the game's own log.
2. **Live readout**: per hand, the recognized gesture (index/middle pinch strength, grasp value, palm orientation, fist) drawn in front of the head and logged.
3. **Guided test**: the maintainer holds each candidate gesture for ~10 s with the hands at a resting height, prompted on screen; the test logs jitter and misreads. Must include a **relaxed hand**, which must not read as any gesture; and fist vs pinch separation (a closing fist often brushes thumb and index).
4. **Tuning numbers**: quick-pinch threshold (~250 ms), disc drag threshold (~3 cm), palm-up hold (~200 ms).
5. **Decisions from the data**: middle pinch reliable enough for focus and Esc? Wrist-forward condition for the disc? Microgestures usable?

XR Operator can inject hand poses (`openxr_set_hand_pose`, `openxr_hand_gesture`) for automated checks of the logic, but injected poses are ideal data: recognition rates need a person wearing the headset.

**H0 test tool (implemented; a maintained dev tool, also for future headsets)**. Logcat tag `HWHAND`. Hand input never drives the game.

*Code layout and platform split.* `src/SDL/xrhandsrc.h` is the only interface between the test and the hardware: a per-frame `HtFrame` (head pose, per hand: tracked flag, the 26 joints in `XR_EXT_hand_tracking` order and conventions, system pinch flags and strengths, aim pose, hand-profile values, microgesture events) plus a few `htSource*` functions. `src/SDL/xrhand_openxr.c` is the OpenXR source: at startup it logs the runtime's extension list and enables `XR_EXT_hand_tracking`, `XR_EXT_hand_interaction`, `XR_FB_hand_tracking_aim` and `XR_META_hand_tracking_microgestures` when offered (Quest 3, 2026-12-15: all four); a second action set bound only for `/interaction_profiles/ext/hand_interaction_ext` is attached with the controller set; joints are located at the frame's predicted display time in LOCAL space, like the controllers. `src/SDL/xrhand.c` is platform-neutral: switches, derived features (curls, thumb distances, palm direction, hand position in the head's yaw frame, shapes), the step runner, statistics, CSV/summary output, cards, voice lines and the HUD text. Another OpenXR runtime or ARKit on visionOS replaces only the source file (fill what it has; leave the rest unavailable).

*Switches* (re-read twice a second):
- `debug.hw.handtest 1`: live readout on the HUD (per hand: shapes, pinch strengths, profile values, curls, thumb distances, palm direction, hand position, last microgesture) and a compact `HWHAND` line at 2 Hz. `0` = off (no trackers located).
- `debug.hw.handtest 2`: guided **round 1**, basic shapes held (25 steps): relaxed; per hand, left first: index pinch, middle pinch, fist, fist with the wrist forward, palm up, palm down, palm facing the head (no pinch), three-finger curl, index-only curl, pointing, thumbs up, thumb on the index side.
- `debug.hw.handtest 3`: guided **round 2** (22 steps): 10 quick index / middle pinches per hand, fist open/close x10 per hand (pinch edges there are spurious pinches), left fist drag 5 cm in 6 directions, microgestures tap and 4 swipes x5 per hand.
- `debug.hw.handtest_next next|prev|restart`: steer from the Mac. Every `setprop` counts, also with the same value twice (the property's serial is watched); a `#n` suffix (`prev#3`) is accepted and ignored. Two setprops within half a second count once. (The first run's `prev` did nothing because the property already held `prev`: only value changes were detected.) `next` also skips the rest of the preparation or ends a recording early.

*Step flow.* (1) **Card**: a picture with the Chinese explanation and a hand diagram (English prompt in small type), and the Chinese voice line; it waits with no time limit. (2) The **trigger or A/X of either controller** (or `handtest_next`) starts (3) **10 s preparation** (voice "put the controller down, get ready", yellow countdown bar), then (4) **10 s recording** (voice cue, red bar, remaining seconds, a live line per hand: tracked or not, shapes, palm, pinch strengths; counters for count/drag/microgesture steps), then (5) the step's **result** for 3 s (tracked fraction, how often the expected shape fired, counts or drag vector) and the next card. **B/Y** at any time goes back: on a card to the previous step's card, later in a step (preparation, recording, result) to this step's card to redo it; on the end screen to the last step. Controller presses that are not B/Y are ignored during preparation and recording (a trigger brushed while putting the controller down must not cut a step short). While a round runs, the controllers only steer the test (`handTestControllers` in `xr.c`: everything the game held is released when the test takes over, and controls still held when it hands back are masked until released); the end screen's trigger closes the test and gives the controllers back. Mode 1 doesn't take the controllers.

*Assets* (generated, never committed; `scripts/handtest/out/` is gitignored):
- `scripts/handtest/steps.txt`: the step list (id, round, hand, kind, expected shape, diagram, English, Chinese). The game reads `<data>/handtest/steps.txt`; without it, a built-in English copy (`builtinSteps` in `xrhand.c`, keep ids in step).
- `python3 -I scripts/handtest/gen-assets.py` (needs Pillow; on the dev Mac `/opt/anaconda3/bin/python3` has it): cards `cards/<id>.png` (1024x512: Chinese text in a macOS system font, an original schematic hand drawing per gesture, mirrored for the left hand, arrows for drags and swipes), voice lines `audio/<id>.m4a` and `_prep/_rec/_stop/_done.m4a` (`say -v Tingting`, AAC via `afconvert`), `preview.png` contact sheet. `--no-audio`, `--only <ids>`, `--push`.
- `scripts/handtest/push-assets.sh`: copies steps, cards and voice lines to `/sdcard/Android/data/me.bowie.kadeshxr/files/handtest/`. The game loads the card with `stb_image` into a texture drawn on the HUD (`xrHandTestDraw` in `xrmenu.c`); voice lines play through an Android `MediaPlayer` in `HomeworldActivity.playHandtestAudio` (JNI), beside the game's audio, a new line stopping the previous one.

*Results*: `<data>/handtest/runs/<yyyymmdd-hhmmss>-r<round>.csv` (one row per hand per frame during preparation, recording and result: round, step, attempt, phase, prompted, tracking state, source flags, all raw values, palm direction, shape bits, microgesture events, head/aim/palm poses and all 26 joints) and `<same>-summary.txt` (per step attempt and hand, over the recording: tracking-lost fraction, fraction of frames each shape fired, counted edges per detector, mean/sd/min/max of every raw value, drag vectors; also in logcat). Fetch with `adb pull /sdcard/Android/data/me.bowie.kadeshxr/files/handtest/runs/ <dir>`.

*Analysis*: `python3 -I scripts/handtest/analyze.py <run>.csv [<run2>.csv]` prints per step (last attempt, prompted hand) tracked fraction, expected-shape rate, key values and events, then suggested thresholds from asked-for frames against the other held steps (pinch strength on/off, thumb-tip distances, finger curls, palm up / palm-to-head dots, thumb on the index side), quick-pinch durations (-> `quick_pinch_ms`), spurious pinches while making a fist, drag distances (-> `disc_drag_cm`). Reads the first run's format too.

*Tracking facts (2026-12-15, Quest 3)*: a hand the cameras can't see (in the lap, ~45-60 cm below the head, or holding a controller) keeps `isActive` true with the palm's location flags 0, while `XR_FB_hand_tracking_aim` keeps reporting COMPUTED|VALID (`0x3`, `0x83` with the dominant-hand bit) with a frozen aim pose and stale pinch strengths: only the joint location flags tell tracking. Such frames count as "not tracked".

### H0 results (2026-12-15, maintainer, Quest 3, runs `20261215-154722-r1` and `20261215-163016-r2`)

Every step was done once, hands at chest height; tracking was 100% in all steps but one (hands low = lost, see the first failed run). Numbers from `scripts/handtest/analyze.py`.

| Gesture | Result | Threshold suggested by the data |
|---|---|---|
| Relaxed hand | No shape fired on either hand | — |
| Index pinch held | 100% both hands | `XR_FB_hand_tracking_aim` strength on > 0.83, off < 0.75; joint tip distance on < 2.1 cm, off > 2.8 cm |
| Middle pinch held | Left 100%; right 0% at the first-guess threshold (strength steady at 0.68) | strength on > 0.61, off < 0.58 (right hold would then fire); joint tip distance on < 2.5 cm |
| Quick index pinch | 10/10 both hands, every detector | press length median 237 ms, p90 305 ms, max 334 ms → quick-pinch limit ~370 ms (design guess 250 ms was too short) |
| Quick middle pinch | 10/10 both hands | median 194 ms, max 265 ms |
| Fist / fist forward | 93-100%; no pinch fired while making a fist (system strength) | fist vs relaxed/open separable by middle-finger curl (> 0.95); curls overlap between fist, thumbs up and thumb-on-side (all count as fist) |
| Fist open/close ×10 | 10-11 fists counted, **no spurious pinch**; but 3 (left) and 1 (right) spurious microgesture taps | — |
| Fist drag, 6 directions (left hand) | Direction unambiguous in all six; the maintainer moved 20-27 cm though the prompt said 5 cm | drag threshold: something well above jitter; the data only says ≤ 10 cm is safe |
| Palm up / down / facing head | 100%, cleanly separable | palm-up dot on > 0.70, off < 0.59; palm-to-head dot on > 0.80, off < 0.74 |
| Three-finger curl, index-only curl, pointing, thumbs up, thumb on index side | 70-100% | (not used by the mapping) |
| Microgestures tap and 4 swipes | 5/5 every gesture, both hands | — |

Observations:
- **Idle hands often read as a fist**: in round 1 the hand not being tested was "fist" in about half the steps (a loosely closed resting hand). The modifier disc must not trigger on a fist alone: only a drag past the threshold selects, and the "wrist forward" condition may be needed after all.
- The palm-facing-head reading came up during a left middle pinch (63% of frames): the left modifier hand should stay away from the system menu gesture pose in normal use.
- Our joint-distance index pinch fired twice during a microgesture swipe; the runtime's pinch strength did not. Use the runtime strength (with the joint distance only as a fallback).
- Microgestures work very well, but a fist closing produces occasional false taps: if used, ignore microgestures while a fist is closed or within a short time after one.
- When a hand leaves the cameras' view, `XR_FB_hand_tracking_aim` keeps reporting computed+valid with a frozen pose; only the joint location flags show the loss.

## 11. Implementation steps (draft)

| Step | Content | Acceptance |
|---|---|---|
| H0 | Recognition test (section 10) | Data in hand; open decisions settled |
| H1 | Binding layer (section 8: recognizers → named inputs → `xr-hands.cfg` → actions) with the defaults; hand interaction profile: right aim ray + index pinch as left button, automatic switch between controllers and hands, release on tracking loss | Menus and tutorial clicks work with hands |
| H2 | Left index pinch Shift / quick pinch move, middle pinches focus / Esc | Tutorial lessons on selection, focus and movement with hands |
| H3 | Modifier disc | Attack, guard, force attack, special ability with hands |
| H4 | Grab the world | Camera lessons with hands |
| H5 | Command disc on the palm, feedback sounds and labels, left-handed mode | Whole tutorial without controllers |
| H6 | Optional microgestures | Per H0 data |
| H7 | HANDS binding page in the XR settings menu (section 8); CONTROLLER help page reads the table | Rebinding a gesture in the headset works without a rebuild |

## 12. Open questions

- Middle pinch reliability (focus and Esc depend on it).
- Whether a long press of the system menu gesture reaches the app as a held button (needed for ☰ long = XR settings menu; otherwise put the XR menu in the command disc).
- Fatigue in long sessions: can all frequent gestures be done with the hands low?
- Hand ray jitter on small ships: target snapping (shared with the head gaze design).
