# Hand gesture design: both hands replace both controllers

> Version: 2026-12-28 · Status: **H0 done, H1 to H5 implemented** (H1: binding layer, pointer ray + index/middle pinch, modifier index pinch, automatic per-hand switch, MIX HANDS AND CONTROLLERS switch, section 13; H2: microgestures on both hands and quick-pinch taps, section 14; H3/H4: the fist: modifier disc, zoom, orbit, section 15; H5: command disc on the palm, menu gesture, help pages, left-handed, tutorial, section 16) · Target platform: Meta Quest 3 (standalone)

Split out of `Docs/controller-free-input-design.md` (2026-12-05), whose section 5 had only a candidate table. That document keeps head gaze and voice, which are postponed; this one replaces its section 5. The mapping below was worked out with the maintainer on 2026-12-15. The first version moved functions across hands (the right button in the left hand's modifier disc, move and focus on left quick pinches, zoom on the right fist); it was replaced the same day by a strict per-hand mapping, because the Quest runtime lets each hand be a controller or a bare hand on its own, and with any mix the player should only have to remember "left hand = left controller, right hand = right controller".

Devices without microgestures (XREAL Aura) use a second default table since 2026-12-28: middle pinch = camera, index pinch = actions, move and focus on the modifier disc, no fist. It is described in `aura-port-plan.md`, AU-4; everything below is the table with microgestures, unless it says otherwise.

## 1. Goal and principles

**Goal**: every function of the two controllers (`Docs/controller-mapping.md`, second edition) can be done with bare hands, so the whole tutorial and a campaign mission can be played without controllers. Controllers stay; the player switches by picking them up or putting them down.

**Principles**:
1. **Each hand replaces its own controller.** The pointer hand (right by default) does exactly what the pointer controller does (ray, clicks, orbit, move, focus, back); the modifier hand (left by default) exactly what the modifier controller does (held modifiers, zoom, formations, sensors manager, radial menu). No function moves to the other hand, so any mix of hands and controllers works with no extra rules. Code is written by role (`pointerHand` / `modifierHand` in `xr.c`), so left-handed mode swaps them as with controllers (with the exceptions of section 6).
2. **Held modifiers stay held.** A modifier is active exactly while the left hand holds its gesture, and the right hand can click/box-select at the same time, as with the controller grip + trigger. No "pick a mode in a menu, then click" sequences for frequent actions (rejected by the maintainer: too many steps).
3. **Few, robust gestures.** Only hand shapes Quest tracks well carry frequent actions: index pinch, fist, palm orientation, whole-hand movement. Direction of a hand movement is preferred over finger shape, since the whole-hand position is tracked well even when fingers are occluded.
4. **No haptics, so every action gets visible or audible feedback** (section 7).
5. **Avoid system gestures.** Palm facing the head + pinch is the system menu gesture: on the left hand the app receives it as the menu button; on the right hand it belongs to the system (Meta home) and must never be needed.

## 2. Mapping

**Pointer hand (right by default) = pointer controller**

| Controller | Hand input | Action |
|---|---|---|
| Ray | aim ray (fixed) | Cursor |
| Trigger | `pointer.index.hold` (index pinch) | `button:left`: click, drag box select, double click |
| Grip | `pointer.middle.hold` (middle pinch; the middle finger rests on the grip) | `button:right`: the game's right-click menu (H0: middle strength on > 0.61) |
| Stick (orbit) | `pointer.fist.drag` | `camera:grab`: orbit only (azimuth / elevation), section 4 |
| Stick press | `pointer.micro.tap` | `cmd:move` (`M`) |
| A | `pointer.micro.swipe_forward` | `cmd:focus` (`F`; again = zoom in) |
| B | `pointer.micro.swipe_back` | `cmd:esc` (back / cancel) |
| — | `pointer.micro.swipe_left/right`, `pointer.index.tap`, `pointer.middle.tap` | Unbound (free slots) |

**Modifier hand (left by default) = modifier controller**

| Controller | Hand input | Action |
|---|---|---|
| Grip (Shift) | `modifier.index.hold` (index pinch held) | `key:shift` |
| Trigger / X / Y and their combinations | `modifier.middle.drag`: middle pinch held and dragged in the plane facing the head | `disc:modifiers` (section 3): Ctrl, Ctrl+Shift, Alt, Ctrl+Alt, Z |
| Stick up / down (zoom) | `modifier.fist.depth`: fist pushed forward / pulled back (in-plane motion does nothing) | `camera:zoom` |
| Stick flick left / right | `modifier.micro.swipe_left/right` | Previous / next formation (`Shift+Tab` / `Tab`) |
| X + flick | `modifier.micro.swipe_back/forward` | Focus back / forward (`Alt+←` / `Alt+→`) |
| Stick short press | `modifier.micro.tap` | Sensors manager (`Space`) |
| Stick held | `modifier.palm_up` | `disc:commands` (the radial menu, section 5) |
| ☰ short / long | Palm facing the head + pinch (system gesture, fixed) | Pause / XR settings menu |
| — | `modifier.middle.hold/tap`, `modifier.index.tap`, `modifier.fist.drag` | Unbound (free slots) |

**Modifier fist = zoom only; the disc is on the middle pinch** (changed 2026-12-15 after the maintainer's tutorial run with real hands). Until then the modifier fist did both: its first clear movement picked the disc (in the plane facing the head) or zoom (toward / away from the head). In play a push away drifts up and sideways about as much as it goes forward (logged: 2.6 cm in the plane vs 1.4 cm away, 3.2 vs 2.4, 3.4 vs 1.6), so zoom attempts were taken as the disc and even picked Z (up-right); an idle fist drifting 3 cm also opened the disc. The two are now separate gestures: `modifier.fist.depth = camera:zoom` with `modifier.fist.drag` unbound (the fist then counts only its depth component: 3 cm toward / away starts zoom, in-plane motion does nothing), and `modifier.middle.drag = disc:modifiers` (section 3). The direction decision is kept for a hand with both `fist.drag` and `fist.depth` bound.

**Index and middle pinch from one thumb.** A thumb touching both fingers must not give Shift (index) and the disc (middle) at once: the pinch that closed first keeps counting and the other is masked until released; if both close in the same frame, the one further above its on threshold wins (strength minus threshold; with the joint-distance fallback, the closer fingertip). Logged `index and middle pinch both closed ...`. It applies to both hands (on the pointer hand: left vs right button). Limitation: if the index strength crosses 0.83 a frame before the middle crosses 0.61, Shift wins and the disc doesn't start.

**Microgestures** are ignored on a hand while it is open and for 500 ms after (`param.micro_after_fist_ms`; H0: closing a fist gave false taps 306-376 ms after the hand was open; a held fist can't be told from the microgesture pose, section 14). During a fist drag (orbit, zoom) one counts only if the palm moved less than `micro_still_cm` (1.2) in the last 300 ms, and it ends the drag (2026-12-29): the thumb gestures' pose, all fingers curled, reads as a fist, so before this every swipe was ignored once the hand had moved 2 cm.

**Pointer ray during microgestures: not frozen** (decision 2026-12-15). Microgesture events arrive only at the end of the thumb motion, so there is no start to freeze from without a thumb-motion detector of our own, and the default pointer microgestures (move, focus, Esc) don't use the cursor position. Revisit if a cursor-dependent command is bound to them, or if the ray visibly jumps during thumb swipes in play.

Move command flow with hands: select ships → pointer microgesture tap (move mode) → aim the plane position with the pointer ray → hold the modifier index pinch (Shift) and move the ray up/down for height → pointer index pinch to confirm. The same split as the controllers: stick press, ray, left grip, trigger.

Shift keeps its own direct gesture because its three held uses are all frequent: add/remove a ship from the selection (Shift+click), add a box to the selection (Shift+box), and height in the move command (Shift + vertical pointer motion), which every non-planar move needs and lesson 5 of the tutorial requires. Its other uses (Shift+number, Shift+Tab, Shift+F6/F7) are not held modifiers in the controller mapping either.

## 3. Modifier disc (left middle pinch + drag)

A marking menu for the held modifiers other than Shift. Since 2026-12-15 (after the tutorial run, section 2) it is the modifier hand's middle pinch (`modifier.middle.drag`); it was the fist dragged in the plane facing the head (`modifier.fist.drag`, still bindable).

- **Open**: close the left middle pinch (thumb on the middle fingertip; H0: 100% held, 10/10 quick, never on idle hands). The disc's centre is the palm at that moment, its plane faces the head as it was then, fixed in space (moving the hand is the selection). It shows after the pinch was held `disc_show_ms` (300 ms) or once the hand moved 3 cm in the plane.
- **Select**: drag the hand from that point in a direction. Past a threshold (8 cm, maintainer 2026-12-15; in H0 the maintainer naturally moved 20-27 cm) the sector in that direction becomes the active modifier, and its key(s) go down.
- **Lock**: once selected, the choice is locked; drifting hand movement while the right hand works does not switch it. To pick another, open the pinch and start again.
- **Release**: opening the pinch releases the modifier keys. So do tracking loss, a controller in that hand, a system gesture, a fist (it masks the pinches) and `xrHandsMaskHeld` (XR menu, bindings re-read, ...). A pinch without a drag sends nothing. It doesn't start while the XR or radial menu has the input.
- **Pinch hysteresis during the drag**: the hand moves while the fingers hold the pinch, so while a pinch drives the disc it is released only below `param.middle_pinch_off_drag` (0.45; normal off 0.58) or `param.index_pinch_off_drag` (0.60; normal 0.75), and with the joint-distance fallback 1 cm further than its normal off distance. There is no real-hand data of the middle strength during a drag yet: every disc logs `lowest strength while held N` at its end to tune it. (Injected pinch drags with XR Operator dipped to 0.62 on the index while moving, below the normal 0.75.)
- After a selection the disc fades out; a label next to the cursor shows the active modifier (section 7).
- Experts can flick without looking; the disc is the reminder for everyone else.

Layout (sketch, related modifiers next to each other; Ctrl column on the left, Alt on top; move, focus and next formation filled the three free sectors on 2026-12-29, the same places as on the Aura; on Quest the microgestures for them stay):

```
                 Alt (focus on click)
   Ctrl+Alt (guard)            Z (special ability)
   Ctrl (attack)               Tab (next formation)
                 Ctrl+Shift (force attack)
   left: F (focus)             right: M (move)
```

Implementation: the sector logic, hysteresis and drawing of `xrradial.c` can be reused; the key output goes through `xrcmd.c` like every synthesized key.

## 4. Grab the world (pointer fist): orbit

- **One hand, orbit only**: a pointer-hand fist grabs the world. Moving the fist left/right turns the camera azimuth, up/down the elevation, as the pointer stick does. Hand and world move 1:1 (the angle the hand moves around the head is the angle the world turns), which follows the plan's comfort rule that the world moves only when driven by the player's hands. Output goes into the game's `camJoy*` path or an equivalent direct camera update; CAMERA SENSITIVITY scales the gain.
- **Zoom is on the modifier hand** (`modifier.fist.depth`, section 2), as the modifier stick zooms with controllers. Two-hand grab (pull apart to zoom, turn to rotate) was dropped on 2026-12-15.
- The game's camera only orbits its focus point and changes distance; there is no free panning. Moving the focus is done with focus commands, as before.
- While the pointer hand is a fist its ray is frozen and the cursor does not move; it cannot click while grabbing (as the pointer controller's stick and trigger are rarely used together).

## 5. Command disc (modifier palm up)

- **Open**: turn the modifier palm up (toward the face) and hold briefly (~200 ms), the hand form of holding the modifier stick. The existing radial menu (`xrradial.c`, groups, tactics, rarer commands, two levels) appears above the palm.
- **Select**: with the pointer hand: ray + index pinch (the controller radial menu's "point right ray, pull trigger"), or poke the sector with the pointer index fingertip. Same rules as the controller radial menu: sub-rings, centre = back/close, pointer microgesture swipe back (= B) = back.
- The modifier hand only carries the disc. A left pinch while the palm faces the head is the system menu gesture (☰), so selection is never done with the left hand.
- Same opening conditions as now (`ri.canOpen`): stereo HUD showing, game in progress, no NIS, etc.

## 6. Left-handed mode

Roles swap as with controllers, but the system gestures don't:
- The menu gesture (palm facing head + pinch) stays on the left hand.
- With the roles swapped, the command disc sits on the right palm. A right pinch while the right palm faces the head goes to the system (Meta home), so in left-handed mode the command disc must be picked by ray or poke from the left hand only, never by pinching the right hand while its palm is up. Palm-up detection on the right hand should require "palm up" rather than "palm facing the head" to stay clear of the system gesture.

## 7. Feedback (no haptics)

| Event | Feedback |
|---|---|
| Shift held | `SHIFT` label next to the cursor |
| Modifier disc selection | Disc sector highlight, short sound, label next to the cursor (`ATTACK`, `GUARD`, `FOCUS ON`, `SPECIAL`) until released |
| Move mode | The game's move plane + short sound |
| Focus | The camera motion itself |
| Esc | Short sound |
| Grab start / end, zoom | Small grab indicator at the fist, soft sound |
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
| Tap | `index.tap`, `middle.tap`, microgesture `micro.tap`, `micro.swipe_left/right/forward/back` | Fires once (quick pinch: released within the threshold, no click on the other hand meanwhile) |
| Drag | `fist.drag`, `index.drag`, `middle.drag` | Fist, or pinch held, moved in the plane facing the head: a start point and a 2D offset while held (the pinch drags take only `disc:modifiers`) |
| Depth | `fist.depth` | Fist pushed forward / pulled back: a 1D offset while held. With `fist.drag` and `fist.depth` both bound on one hand, the fist's first clear movement picks one, locked until the fist opens; with only `fist.depth` bound, only the depth component counts |

**Actions**:

| Kind | Examples | Source |
|---|---|---|
| Held key | `key:shift`, `key:ctrl`, `key:ctrl+alt`, `key:z`, `button:left`, `button:right` | Down while the input is held |
| Command | `cmd:move`, `cmd:focus`, `cmd:esc`, `cmd:sensors`, `cmd:formation_next`, any `xrcmd` command | Runs once; the same command names as `xrcmd.c` and the radial menu |
| Disc | `disc:modifiers`, `disc:commands` | Opens a disc; the modifier disc's sectors are themselves bindings (`held key` actions) |
| Continuous | `camera:grab` (orbit), `camera:zoom` | Uses a drag (grab) or depth (zoom) input's offset |

**Compatibility rules** (checked when loading, invalid lines logged and ignored): a hold input takes a held key, a command (fires on press) or a disc; a tap input takes only a command; `fist.drag` takes `camera:grab` or a disc that is picked by direction (`disc:modifiers`), `index.drag` / `middle.drag` only `disc:modifiers` (with that finger's hold also bound, the hold is ignored and logged as a conflict); a depth input takes `camera:zoom`. Fixed, not bindable: the pointer aim ray, the system menu gesture (palm facing head + pinch on the left hand) and anything on the system's right-hand gesture. Two bindings on one input are reported as conflicts. A tap and a hold on the same finger can both be bound: the hold then starts only after `quick_pinch_ms` (section 14).

**Config file** `<data>/xr-hands.cfg` (plain text, the defaults of section 2 written out on first run, re-read when changed, like `xrcmd`; `version = 2` since the per-hand defaults, `3` since H2, `4` since H3/H4, `5` since the disc moved to the middle pinch, 2026-12-15; an unmodified older default file is replaced, an edited one kept with a warning). Defaults:

```
version = 5
# pointer hand = pointer controller
pointer.index.hold           = button:left       # trigger
pointer.middle.hold          = button:right      # grip
pointer.fist.drag            = camera:grab       # stick: orbit
pointer.micro.tap            = cmd:move          # stick press
pointer.micro.swipe_forward  = cmd:focus         # A
pointer.micro.swipe_back     = cmd:esc           # B
# modifier hand = modifier controller
modifier.index.hold          = key:shift         # grip
modifier.middle.drag         = disc:modifiers    # trigger, X, Y and their combinations
modifier.fist.depth          = camera:zoom       # stick up / down
modifier.micro.swipe_left    = cmd:formation_previous
modifier.micro.swipe_right   = cmd:formation_next
modifier.micro.swipe_back    = cmd:focus_back
modifier.micro.swipe_forward = cmd:focus_forward
modifier.micro.tap           = cmd:sensors       # stick short press
modifier.palm_up             = disc:commands     # stick held: radial menu
disc.modifiers.up            = key:alt
disc.modifiers.up_right      = key:z
disc.modifiers.down          = key:ctrl+shift
disc.modifiers.down_left     = key:ctrl
disc.modifiers.up_left       = key:ctrl+alt
disc.modifiers.left          = key:f
disc.modifiers.right         = key:m
disc.modifiers.down_right    = key:tab
# tuning (and the pinch thresholds, section 13)
param.quick_pinch_ms         = 370
param.disc_drag_cm           = 8
param.palm_up_ms             = 200
param.micro_after_fist_ms    = 500
param.micro_repeat_ms        = 350     # same microgesture again within this: one (was 150)
param.index_pinch_off_drag   = 0.60    # off thresholds while that pinch drives the disc
param.middle_pinch_off_drag  = 0.45
param.fist_decide_cm         = 3       # H3/H4, section 15
param.grab_deadzone_cm       = 2
param.zoom_cm_per_double     = 10
param.disc_show_ms           = 300
```

Whether hands and controllers may be mixed is not in this file: it is the XR settings menu's MIX HANDS AND CONTROLLERS (section 13).

**Binding menu (later)**: a HANDS page in the XR settings menu (`xrmenu.c`), next to CONTROLS: lists each input with its action; pick an action from a list filtered by the compatibility rules; "test" mode that shows the live recognized gesture (the H0 readout reused); reset to defaults. The options' CONTROLLER page (`xrctlpage.c`) shows the current hand bindings from the same table, so the help text never goes stale (done in H5: its HANDS page, section 16).

Option for later: give the controllers the same input/action table, so controller buttons become rebindable through the same menu. Not planned now; the action vocabulary is shared from the start so this stays possible.

**Update 2026-12-17**: the binding menu (H7) and controller remapping are now designed together in `Docs/controller-remap-design.md`: the controllers get the same kind of table (`<data>/xr-controllers.cfg`), and one page, XR settings menu > CONTROLS > EDIT BINDINGS, edits both (tabs CONTROLLERS / HANDS / MODIFIER DISC). That design also proposes that menus read the raw pointer index pinch instead of its binding, so a rebinding can't lock a player out of the menu.

## 9. Microgestures (used, decided 2026-12-15 after H0)

Meta's `XR_META_hand_tracking_microgestures` (Quest 2/Pro/3, runtime v74+) adds five boolean paths per hand to the `XR_EXT_hand_interaction` profile: thumb tap on the middle segment of the index finger, and thumb swipes left / right / forward / backward along it. They fire once at the end of the motion, like a D-pad. The hand pose they need (thumb raised above the index finger, other fingers slightly curled, not a fist) is close to the loose fist, so they may conflict with the fist detection of sections 3 and 4.

H0 measured 5/5 on every microgesture, both hands, and no pinch fired during them; but a closing fist produced occasional false taps (3 and 1 in 10 fist cycles). The maintainer decided to use them, on both hands, as the controllers' buttons and stick clicks of that hand (section 2): pointer tap = move (stick press), swipe forward = focus (A), swipe back = Esc (B), swipe left / right free; modifier swipe left / right = previous / next formation (stick flick), swipe back / forward = focus back / forward (X + flick), tap = sensors manager (stick short press). Microgestures are ignored while that hand is open and for 500 ms after (`param.micro_after_fist_ms`; the rule as first written, "while a fist and ~300 ms after it opens", turned out not to fit the H0 data, section 14). The pointer ray is not frozen during them (section 2).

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

*Step flow.* (1) **Card**: a picture with a hand diagram, a coloured hand tag and the prompt, and the prompt read as a voice line; it waits with no time limit. (2) The **trigger or A/X of either controller** (or `handtest_next`) starts (3) **10 s preparation** (voice "put the controller down and get ready", yellow countdown bar), then (4) **10 s recording** (voice cue, red bar, remaining seconds, a live line per hand: tracked or not, shapes, palm, pinch strengths; counters for count/drag/microgesture steps), then (5) the step's **result** for 3 s (tracked fraction, how often the expected shape fired, counts or drag vector) and the next card. **B/Y** at any time goes back: on a card to the previous step's card, later in a step (preparation, recording, result) to this step's card to redo it; on the end screen to the last step. Controller presses that are not B/Y are ignored during preparation and recording (a trigger brushed while putting the controller down must not cut a step short). While a round runs, the controllers only steer the test (`handTestControllers` in `xr.c`: everything the game held is released when the test takes over, and controls still held when it hands back are masked until released); the end screen's trigger closes the test and gives the controllers back. Mode 1 doesn't take the controllers.

*Assets* (generated, never committed; `scripts/handtest/out/` is gitignored):
- `scripts/handtest/steps.txt`: the step list (id, round, hand, kind, expected shape, diagram, prompt). The game reads `<data>/handtest/steps.txt`; without it, a built-in copy (`builtinSteps` in `xrhand.c`, keep the two in step).
- `python3 -I scripts/handtest/gen-assets.py` (needs Pillow; on the dev Mac `/opt/anaconda3/bin/python3` has it): cards `cards/<id>.png` (1024x512: the prompt in a macOS system font (Helvetica) under a hand tag coloured by the step's hand field, an original schematic hand drawing per gesture, mirrored for the left hand, arrows for drags and swipes), voice lines `audio/<id>.m4a` and `_prep/_rec/_stop/_done.m4a` (English, `say -v Samantha`, AAC via `afconvert`), `preview.png` contact sheet. `--no-audio`, `--only <ids>`, `--push`. Supported on macOS only for now; elsewhere generate the assets yourself (they are not in the repo): the font falls back to Windows Arial/Segoe UI or Linux DejaVu Sans (else pass `--font`), and without `say`/`afconvert` the voice lines are skipped with a notice (the game logs `voice ...: no file` and runs without them).
- `scripts/handtest/push-assets.sh`: copies steps, cards and voice lines to `/sdcard/Android/data/me.bowie.kadeshxr/files/handtest/`. It is bash (on Windows use Git Bash); alternatively `adb push` `steps.txt`, `cards/` and `audio/` there by hand, or push nothing: the game then shows its built-in English prompt as text on the HUD. The game loads the card with `stb_image` into a texture drawn on the HUD (`xrHandTestDraw` in `xrmenu.c`); voice lines play through an Android `MediaPlayer` in `HomeworldActivity.playHandtestAudio` (JNI), beside the game's audio, a new line stopping the previous one.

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
| H1 | Binding layer (section 8: recognizers → named inputs → `xr-hands.cfg` → actions) with the defaults; hand interaction profile: right aim ray + index pinch as left button, automatic switch between controllers and hands, release on tracking loss | Menus and tutorial clicks work with hands. **Implemented 2026-12-15** (section 13); checked with injected hands, feel to be judged with real hands |
| H2 | Microgestures on both hands (move, focus, Esc; formations, focus back/forward, sensors manager), ignored around a fist; quick pinches (`index.tap`, `middle.tap`, unbound by default). Shift and the right button already work since H1 | Tutorial lessons on selection, focus and movement with hands. **Implemented 2026-12-15** (section 14); dispatch and gating checked with injected events, recognition and feel need real hands |
| H3 | Modifier fist: disc (in-plane) or zoom (depth), decided by the first movement | Attack, guard, force attack, special ability, zoom with hands. **Implemented 2026-12-15** (section 15); checked with injected hands, feel and the thresholds need real hands |
| H4 | Pointer fist: orbit | Camera lessons with hands. **Implemented 2026-12-15** (section 15); tutorial lesson 1's rotation steps passed with injected fist sweeps |
| H5 | Command disc on the palm, feedback sounds and labels, left-handed mode | Whole tutorial without controllers. **Implemented 2026-12-15** (section 16); every lesson's actions have a hand path, lessons 1, 6 and 12 driven with injected hands; feel, the real menu gesture and the middle pinch need real hands |
| H6 | (merged into H2: microgestures are part of the per-hand mapping) | — |
| H7 | HANDS binding page in the XR settings menu (section 8) (the help pages already read the table since H5). **Since 2026-12-17 designed together with controller remapping** in `Docs/controller-remap-design.md`: one EDIT BINDINGS page for controllers and hands (its step K3), shared action vocabulary | Rebinding a gesture in the headset works without a rebuild |

## 12. Open questions

- Middle pinch reliability on the pointer hand (the right button depends on it; H0: right middle strength sat at 0.68 when held, so the 0.61 threshold has little margin), and whether a relaxed or index-pinching hand ever reaches it.
- Whether a long press of the system menu gesture reaches the app as a held button. H5 doesn't depend on it (the pinch that made the gesture counts as held, section 16), but the log line `menu gesture up after N ms (runtime bit on K frame(s) of it)` will tell on real hands.
- Fingertip poke on the palm disc: the 1.5 cm arm / 0.3 cm press distances and the 4 cm "behind the disc" tolerance were set with injected hands only.
- Fist on the modifier hand: is the first movement direction a clear enough split between the disc and zoom, and what distance decides it.
- Fatigue in long sessions: can all frequent gestures be done with the hands low?
- Hand ray jitter on small ships: target snapping (shared with the head gaze design); whether pointer microgestures move the ray enough to need freezing.
- How often the runtime falsely says "controller not in hand" in mixed mode.
- Postponed (maintainer, 2026-12-15, from the real-hand tutorial run):
  - "Hold the left grip" (Shift, e.g. tutorial lesson 3, move height) makes players close the left fist: "grip" reads as a fist, while Shift is the left index pinch. Either reword the tutorial for hands or reconsider which gesture is Shift.
  - The modifier disc's right sector is unbound, but drags went right several times: consider putting a common modifier there.
  - ~~Tutorial texts and glyphs still use controller wording~~ Done 2026-12-29 (AU-6 in `aura-port-plan.md`).

## 13. H1 as implemented (2026-12-15)

**Code.** `src/SDL/xrhands.c/.h` (new, platform-neutral, no OpenXR types): binding file, recognizers, per-hand device state, ray steadying. It reads the same data source as the H0 test (`xrhandsrc.h`, `xrhand_openxr.c`): the source now hands every frame to both `htFrame` (the test, only while `debug.hw.handtest` is on) and `xrHandsFrame` (the game). Source additions: the hand profile's `aim/pose` as a fallback ray (`HtHand.extAimPose`), the time of each hand's last profile change, and `XR_META_simultaneous_hands_and_controllers` (`htSourceSimultaneous`, `htSourceSimultaneousState`). The hand action set is synced every frame (it was only synced during the test); joints are located only while a hand is bare or the test runs. `xr.c` merges the output with the controller mapping; `xrcmd.c` got the command `esc`.

**Device per hand.** Each hand is served by whatever it holds: the runtime's current interaction profile of `/user/hand/left|right` (`ext/hand_interaction_ext` = bare hand, anything else = controller), read on `XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED`. So the pointer role is the pointer hand's controller or bare hand, the modifier role likewise, each with its own mapping (`Docs/controller-mapping.md` for a controller, section 2 for a hand; the hand's mapping is that controller's, so a mix needs no extra rules). A hand around a controller produces no gestures: recognition is gated on the profile, not on tracking. Override for tests: `debug.hw.handinput` 0 = bare hands never drive the game, 1 = automatic (default), 2 = both hands treated as bare.

**Mixing hands and controllers: XR settings menu > CONTROLS > MIX HANDS AND CONTROLLERS** (default ON, saved as `mixhands=` in `<data>/xr-settings.cfg`, switched live). ON resumes `XR_META_simultaneous_hands_and_controllers` (`xrResumeSimultaneousHandsAndControllersTrackingMETA`): each hand's profile changes on its own and the switch is immediate (in-hand detection), so one controller + one bare hand works. OFF pauses it (`xrPauseSimultaneousHandsAndControllersTrackingMETA`): the runtime's default, where an app "can use either hands or controllers at a given time", i.e. both hands switch together (putting down one controller doesn't free that hand); per Meta's page the tracking system "may take a few seconds" to settle on hands or controllers after a pause. `updateInput` (`xr.c`) passes the setting to the source every frame and the source calls the runtime only on a change, logging `simultaneous hands and controllers resume|pause: <XrResult>` (Quest 3, 2026-12-15: both return 0, and the system logs `SimultaneousHandsAndControllersModeEnabled = true|false`). With the setting OFF at startup no call is made (the runtime starts in that mode). On a toggle everything held is released and every control and pinch held at that moment counts only after release, as on a handedness switch (`setMixHands`, log `mix hands and controllers: on|off (XR menu; held left 0x.. right 0x.. ignored until released)`); the profile changes the runtime then sends go through the switching rules below. If the runtime doesn't offer the extension (or a call fails), the item is greyed out with "Not offered by this headset". Known limitation from Meta's page: the "in hand" signal can briefly say "not in hand" when a controller is held still for a while or tracking is poor; a false switch releases what that controller held (cleanly, see below); if it bothers a player, the switch turns mixing off. `param.simultaneous` (H1) is no longer read: a line with it is logged and ignored. Not verified per hand yet: XR Operator's injection switches both hands at once (conformance automation), so one-controller-one-hand needs real hands.

**Switching rules** (no restart, menu or recenter; game state stays: selection, move mode, camera, open menus):
- Only what the switching hand held is released, through the normal path (its controller's controls read as released, its gestures stop): mouse button up, keys up, camera stick zero. A release after a press is a normal release (a drag ends with its selection), never an extra click.
- A controller picked up with a control pressed: that control counts only after release (as after the handedness switch). A bare hand tracked with a pinch closed, or closing it within `track_settle_ms` (150) of tracking starting: ignored until released.
- The controller's actions go inactive one sync before the runtime reports the new profile (measured: the profile event arrives ~12 ms later). Releases that *do* something are therefore suppressed as soon as a controller's actions go inactive: the radial menu's stick released on a sector (would run it; seen in the first test: `select_all` ran) or after a short press (Space), and the menu button (pause).
- Radial menu: closed without running anything if the put-down controller held its stick (pressed or pushed); otherwise it stays open where it was and the pointer (ray + pinch or trigger) picks or closes it. It keeps its last place while the modifier hand has no pose.
- XR menu: stays open; a trigger/pinch held at the switch counts after release.
- Latency (XR Operator switches, profile event to the device switch in the game): 11-12 ms; controller usable (aim pose located) in the same frame. A bare hand is usable at its first tracked frame (with the hand in view).
- Logcat `HWXR`: `hands: left hand (modifier) controller -> hands`, `hands: right -> hands (profile ..., N ms after the profile event)`, `hands: left controller inactive (put down?)`, `hands: right hand usable N ms after the profile event`, `hands: radial menu stays open` / `radial menu / stick press dropped without running anything`, `hands: XR menu stays open`, and one line per change of what the hands hold (`hands: left lost right tracked index buttons L-`).

**Pointer (bare hand).** Ray: `XR_FB_hand_tracking_aim`'s aim pose, else the hand profile's `aim/pose`; used everywhere the controller ray is (HUD/panel hit, 3D pick camera, big screen, XR settings menu, radial menu disc, laser). Index pinch: runtime pinch strength on > 0.83, off < 0.75 (thumb-tip distance 2.1 / 2.8 cm only without the FB extension); it is the controller trigger's left button (click, drag box select, double click, XR menu and radial menu picks). **Ray steadying** (`param.pinch_steady_ms`, 100; 0 = off): the hand ray moves as the fingers close, so from the moment the pinch strength passes 0.5 the ray is held at the previous frame's pose, until 100 ms after the pinch closed (or the fingers open again, or 300 ms without a pinch), then it glides to the live ray in 80 ms. The click lands where the open hand pointed; a drag then follows the live ray. With injected hands the cursor didn't move between the press and the release. **Tracking loss** (palm joint location flags, not the FB aim status, which stays valid with a frozen pose): everything that hand held is released, the cursor is parked hidden in the middle over the 3D view (`pointer: hand lost, cursor parked`), no laser, no hover (`xrPointerBlocked`), no click until the hand is tracked and the pinch was open.

**Menu gesture.** The left hand's system menu gesture (`XR_FB_hand_tracking_aim` MENU_PRESSED) is the ☰ button (short = pause, long = XR menu), fixed, not bindable. Not tested yet: whether the runtime reports it as held (long press) or as a pulse.

**Binding file** `<data>/xr-hands.cfg` (on Quest `/sdcard/Android/data/me.bowie.kadeshxr/files/`), written with the defaults when missing (delete it to get them back), re-read within 0.5 s when its size or time changes; a pinch held during a reload counts after release.
- `version = <n>`: format of the file. 3 = H2 (`micro_after_fist_ms` 500); 2 = the per-hand defaults (2026-12-15); a file without the line is format 1 (H1). At load, a file of an older format that is exactly that format's default text (H1's, or format 2's) is replaced by the current defaults (H2: if the app can write it; an adb-pushed file owned by `shell` can't be rewritten and is then used as the current defaults in memory only) (`hands: ... held the unmodified format 1 defaults: replaced with the per-hand defaults (format 2)`); an edited one is kept and used as it is, with `hands: WARNING: ... predates the per-hand defaults ...` (delete it to get the new defaults, or add `version = 2` to silence the warning).
- `<role>.<input> = <action>`; roles `pointer`, `modifier`. Inputs: hold `index.hold`, `middle.hold`, `palm_up`; tap `index.tap`, `middle.tap`, `micro.tap`, `micro.swipe_left`, `micro.swipe_right`, `micro.swipe_forward`, `micro.swipe_back`; drag `fist.drag`; depth `fist.depth`.
- Actions: `key:<k>[+<k>...]` (held; `shift ctrl alt esc space p left right 0-9 f2-f11 i j comma period`, and the game commands by their default key `tab f m z e capslock home s k backquote rbracket lbracket`, sent as the key the player bound them to), `button:left|right` (held), `cmd:<xrcmd name>` (once; on the press for a hold input), `disc:modifiers|commands`, `camera:grab` (orbit), `camera:zoom`.
- `disc.modifiers.<up|up_right|right|down_right|down|down_left|left|up_left> = <key or button>`.
- `param.<name> = <number>`: `quick_pinch_ms` 370, `disc_drag_cm` 8, `palm_up_ms` 200, `micro_after_fist_ms` 500 (H2), `fist_decide_cm` 3, `grab_deadzone_cm` 2, `zoom_cm_per_double` 10, `disc_show_ms` 300 (H3/H4), `index_pinch_on/off` 0.83/0.75, `middle_pinch_on/off` 0.61/0.58, `index_pinch_on_cm/off_cm` 2.1/2.8 and `middle_pinch_on_cm/off_cm` 2.5/3.2 (fallback), `pinch_steady_ms` 100, `track_settle_ms` 150.
- Checked at load, logged and ignored: unknown input/action/key/command/parameter, a missing `=`, an action the input's kind can't take (a tap takes only `cmd:`; a drag `camera:grab` or `disc:modifiers`; a depth only `camera:zoom`; a disc sector only a key or button), fixed inputs (`*.ray`, `*.aim`, `*.menu`, `*.system`), and a second binding on one input. (H1 also refused a tap whose hold on the same finger fires at the press; since H2 the hold waits instead, section 14.)
- Implemented in H1: `index.hold` and `middle.hold` with `key:`, `button:`, `cmd:`; in H2 all tap inputs (microgestures, `index.tap`, `middle.tap`). Everything else is parsed, listed and logged as `not implemented yet (Hn)` and does nothing (disc and zoom H3, grab H4, palm up H5). So with the defaults, bare hands do: pointer index pinch = left button, pointer middle pinch held = right button, modifier index pinch held = Shift.
- Logcat: `hands: binding pointer.index.hold = button:left`, `hands: bindings from <file>: N active, M for later steps, K line(s) ignored; ...`, `hands: xr-hands.cfg line N: <reason>, line ignored`.

**Checked (XR Operator, 2026-12-15).** Injected right-hand aim moves the cursor; a pinch clicked OPTIONS and then CANCEL on the main menu, and the XR menu's CLOSE (the closing pinch did not reach the game); pinch held then hand removed: `hand lost by tracking`, mouse up; hand appearing with a pinch: ignored until released; pinch held then controllers: mouse up, and the controller trigger already pressed at pick-up ignored (`0x1 held at pick-up`); controller trigger click after switching back; trigger held then hands: mouse up; radial menu open (toggle mode) then hands: stays open and visible, closed by a hand-ray pinch at its centre with no click to the game; radial stick held on a sector then hands: dropped, nothing run; a binding edited on the device taken live (`pointer.index.hold = key:esc`: the pinch sent Escape), six invalid lines logged and ignored; `debug.hw.handtest 1` still shows its readout and the hands don't drive the game meanwhile.

**Checked after the per-hand change (XR Operator, 2026-12-15).** The device's unmodified H1 `xr-hands.cfg` was replaced by the format-2 defaults (3 active bindings, 17 for later steps; its `param.simultaneous` line was logged as no longer read). Right index pinch: mouse button 1 down/up on the main menu; left index pinch held: Left Shift down, up on release; the right-button path with the pointer index pinch temporarily bound to `button:right` (XR Operator can't inject a middle pinch: its `grab` gives middle strength 0.14): mouse button 3 down/up. XR menu > CONTROLS > MIX HANDS AND CONTROLLERS OFF: `pause: 0`, `mixhands=0` saved, the trigger that clicked it masked until release; after an app restart the setting read back as 0 (no runtime call); ON again: `resume: 0`, `mixhands=1`.

**Needs real hands.** The middle pinch as the right button (threshold margin, false right clicks), ray jitter and the steadying's feel (100 ms hold, 80 ms glide), the pinch thresholds in play, one controller + one bare hand (simultaneous mode), how often the runtime falsely says "not in hand", the menu gesture (held or pulse), left-handed mode with bare hands (same role code as the controllers, not run).

## 14. H2 as implemented (2026-12-15)

**Code.** `src/SDL/xrhands.c` (`microgestures`, the pinch part of the binding loop in `xrHandsUpdate`, `pollDebugMicro`), `xrhand_openxr.c` (microgesture bits), `xr.c` (dispatch and sounds). All tap inputs go out as `cmd:` actions through the same `xrcmdRun` the controller buttons, stick flicks and radial menu use; no new xrcmd commands were needed (`move`, `focus`, `esc`, `sensors`, `formation_next`, `formation_previous` = Shift+Tab, `focus_back` / `focus_forward` = Alt+Left / Alt+Right already existed).

**Microgesture events.** The five `*_meta/click` paths are true "for a very short duration" at the end of the motion (Meta's page). The source takes the rising edge (`changedSinceLastSync && currentState`) once per `xrSyncActions`, so one gesture can't fire twice, and keeps a bit per microgesture (`HtHand.microMask`), so two in one sync aren't lost; xrhands.c collects them until a fresh frame handles them. A sub-sync pulse the runtime never reports at a sync would be lost, but H0 counted 5/5 for every gesture with this read. A guard ignores the same microgesture within 150 ms (`MICRO_REPEAT_MS`, logged `repeat`); raised to 350 ms on 2026-12-15 (`param.micro_repeat_ms`, format 5) after one modifier tap fired twice 188 ms apart in the tutorial run (the sensors manager opened and closed at once).

**Gating** (a hand's microgestures are ignored, logged `hands: micro <role>.micro.<name> ignored (<reason>)`):
- `tracking lost`, `system gesture`, `tracking started N ms ago` (within `track_settle_ms`);
- `pinch held: index|middle` (that hand's index or middle pinch closed, masked or not);
- `fist: hand open` / `fist: hand open N ms ago`: the hand is open, or was open less than `micro_after_fist_ms` (500) ago. Open = mean curl of middle, ring and little fingers below 0.5 (`OPEN_CURL`, curl as the H0 test computes it).

Why "open" and not "fist" (decided from the H0 runs, `scripts/handtest` data): the microgesture pose itself reads as the test's fist in 79-100% of its frames (index..little curls 0.57-0.96), and even a "tight" fist (thumb wrapped: thumb curl > 0.45, thumb tip < 3.5 cm from the middle finger) shows up in up to 6.5 s runs during real forward / back swipes, so no curl rule separates a held fist from the pose. What does separate them is timing: all false taps of the fist open/close steps came 306-376 ms after the hand was last open, while the fingers closed; every real microgesture came at least 1 s after the hand was open (the maintainer formed the pose first). Middle/ring/little stay at 0.66-0.96 in the pose and 0.1-0.45 in a relaxed or pinching hand. So the rule "while a fist and 300 ms after it opens" became "while open and 500 ms after": it covers both a fist closing and a fist opening. A player who curls the hand and taps within half a second is ignored (logged); tune `micro_after_fist_ms` if that bothers in play. The pointer ray is not frozen during microgestures (section 2) and microgestures never click or move the cursor.

**Dispatch** (`xr.c`). Like the controller buttons, commands are sent whatever `xrcmdAvailable` says (the game has the last word); the log says `command <name> (available | not available now)`. Not while the XR menu is open, except Esc = the menu's back (B: sub-page back, else close). While the radial menu is open, Esc is its back (B), as with the controller, and no Escape goes to the game. Other commands while the radial menu is open run as usual.

**Feedback sounds** (no haptics on bare hands): every executed tap input plays `UI_Click` when the command can do something now and `UI_ClickCancel` when it can't (e.g. focus with nothing selected, move on a front-end screen), so a recognized but useless gesture is still heard. Ignored (gated) microgestures play nothing: they are mostly false detections the player didn't mean, and a sound for them would be noise. The game's own sounds (sensors manager intro, move plane) come on top.

**Quick pinches** (`index.tap`, `middle.tap`; unbound by default). A pinch released by the fingers (not by tracking loss, a system gesture or a mask) within `quick_pinch_ms` (370) of closing, with no pinch press on the other hand meanwhile (any of its two pinches; logged `other hand clicked meanwhile, not a tap`), fires the tap's command (`hands: modifier.index.tap: quick pinch 194 ms -> cmd:...`); a slower release logs `not quick`. **Tap and hold on one finger**: allowed (the H1 conflict rule is gone); with a tap bound, that finger's hold action (key, button, command) starts only once the pinch has been held for `quick_pinch_ms`, so a quick pinch is only the tap and a long one only the hold (logged at load: `... the hold starts only after 370 ms`). Cost: 370 ms more latency for that hold. For the pointer index pinch the ray steadying is stretched by the same delay, so the delayed press still lands where the open hand pointed.

**Config.** Format 3: `micro_after_fist_ms` default 500 (was 300). Unmodified format-1 and format-2 default files are replaced; an edited one is kept with the warning (its own 300 then applies).

**Debug.** `adb shell "setprop debug.hw.handmicro '<left|right|pointer|modifier> <tap|swipe_left|swipe_right|swipe_forward|swipe_back>'"` injects a microgesture for that hand into the same path (gating, dispatch, sound); runs when the value changes, append `#n` to repeat (`'modifier tap#2'`); a value left from before launch doesn't run. Logged `hands: debug: microgesture ... injected`. Kept as a test tool: **XR Operator can't inject microgestures** (its hand tools only shape the joints into open / neutral / pinch / poke / grab / fist / aim; the microgesture paths aren't reachable).

**Checked (XR Operator hands + `debug.hw.handmicro`, Quest 3, 2026-12-15).** Front end: pointer swipe back sent Escape and closed the training screen back to the main menu; focus, move, sensors, formation keys sent with `not available now`. Gating: open synthetic hand: `fist: hand open`; open -> fist with taps every ~200 ms: `hand open`, `pinch held: index` (the synthetic fist passes through a pinch), `hand open 236 ms ago`, `444 ms ago`, then taken from ~650 ms; index pinch held: `pinch held: index`; synthetic hands released: `tracking lost`. Quick pinch with `modifier.index.tap` bound next to `modifier.index.hold = key:shift`: a 194 ms pinch ran the tap with no Shift; a 0.9 s pinch put Shift down at ~375 ms and ran no tap. Mission 16 (`Warp.script`), 178 ships selected: modifier swipe right / left sent Tab / Shift+Tab (`available`), modifier tap opened and closed the sensors manager (seen in the composited capture), pointer swipe forward focus, modifier swipe back / forward Alt+Left / Alt+Right, pointer tap M, pointer swipe back Escape. Not checked: the other-hand cancel of a quick pinch (couldn't time two injected hands), Esc as the XR menu's and the radial menu's back (neither menu can be opened with injected hands; same code path as B), the sounds themselves (logged, not listened to). During the first two mission runs the game left the mission for a panel and a later Space hit its quit button; not reproduced with the same keys afterwards, cause unknown (not specific to the hands: plain keys).

**Needs real hands.** Whether the 500 ms window misses false taps of real fists or eats real microgestures (watch `ignored (fist: ...)` in logcat), whether any microgesture fires while pinching or pointing in play, the quick-pinch rule with a binding, how the sounds feel as the only confirmation.

## 15. H3/H4 as implemented (2026-12-15)

**Code.** `src/SDL/xrhands.c` (fist recognizer `fistShape`, per-role state machine `fistUpdate`, ray freeze in `handRay`, labels `actionLabel`), `xr.c` (camera through `camJoy*`, pointer freeze, disc placement on the radial menu's quad, label position, sounds), `xrradial.c` (disc drawing `modDiscDraw`, label `xrHandLabelDraw`), `render.c` (calls the label in the full pass). Config format 4 (the four fist parameters; an unmodified format-3 file is replaced, an edited one keeps working with the defaults for the missing parameters).

**Fist recognizer** (per physical hand, curls as in H0): on when the mean curl of the four fingers > `fist_on_mean` (0.88) and every finger > `fist_on_min` (0.80); off when the middle drops below `fist_off_middle` (0.80) or the mean of index, ring and little below `fist_off_others` (0.70). Parameters in `xr-hands.cfg` since format 6 (an unmodified format-5 file is replaced; an edited one keeps working, missing lines take the defaults).

*Changed 2026-12-15 (real hands, `debug.hw.fistlog 1`).* The first rule (H0 data: middle > 0.92 and index, ring and little each > 0.85) recognized all ~20 real fists, but by tiny margins: back of the hand up, middle 0.93-0.97 against 0.92; fist raised (knuckles up, back toward the face), little 0.85-0.89 against 0.85; one left fist took 1.3 s at 0.91/0.92/0.92/0.94 (middle stuck on 0.92), and a left fist at 0.80/0.96/1.00/0.93 (mean 0.92) was missed. The lowest recognized fists had a mean of about 0.91, while opening hands pass through 0.70-0.79 per finger (mean below 0.80), so a mean bar of 0.88 with a per-finger floor of 0.80 keeps both a margin over open hands and room for one weak finger. The runtime reports every fingertip as tracked even when hidden, so tracking bits can't help. **Fist and pinch never both act**: while a fist is on, every pinch of that hand is masked until released (a Shift pinch held into a fist goes up; the synthetic fist passes through a pinch and produced no click). A fist already closed when tracking starts or within `track_settle_ms` is ignored until it opens, as a pinch.

**Diagnostics** (logging only, added 2026-12-15): `debug.hw.fistlog 1` (`HW_FIST_LOG=1` on the Mac, default off) logs `hands: <left|right> fist closed|opened|near miss: curl i/m/r/l = ..., palm <back up|palm up|thumb up/vertical|thumb down|knuckles up|knuckles down|tilted>[, palm to head|, palm away from head] (up/head/thumb/knuckles dots), tips tracked i/m/r/l, joints tracked N/26, thumb tip-index cm` plus the four-finger mean; near misses end with `short: mean 0.861 < 0.88, i 0.785 < 0.80` (what failed in the frame closest to the on rule). A near miss is an approach (mean > `fist_on_mean` - 0.10 and every finger > `fist_on_min` - 0.20) that ended by opening or tracking loss, or that lasted 300 ms before the fist closed (one line at its end, at most one per 300 ms per hand). No approach starts within 300 ms after a fist opened: the opening hand passes through the zone, which logged a false "near miss, ended by opening" after every fist. Checked with XR Operator hands (2026-12-15): fist close/open logged with the new rule (mean 0.94 closed, 0.76 at the opening frame, no near-miss line after it); a 30 s open-to-fist ramp logged `short: mean 0.88 < 0.88; 764 ms near, ended by the fist closing` (the installed build printed two decimals; the values now have three).

**Nothing happens on a fist alone** (H0: idle hands read as a fist). What a fist does is decided by its movement and then locked until it opens:

| Hand (binding) | Rule | Then |
|---|---|---|
| Pointer (`fist.drag = camera:grab`, no `fist.depth`) | moved `grab_deadzone_cm` (2) from where it closed | **grab**: orbit until the fist opens |
| Modifier (`fist.drag = disc:modifiers`, `fist.depth = camera:zoom`) | moved `fist_decide_cm` (3): toward / away from the head more than in the plane facing the head = **zoom**, else **disc** | zoom or disc until the fist opens |
| Disc | the fist `disc_drag_cm` (8) from the centre, in the plane | the sector in that direction is locked and its keys go down; an unbound sector (down-right) picks nothing, moving on to a bound one picks that |

The plane is fixed when the fist closes: its normal points from the fist to the head position at that moment (`HtFrame.head`), right = up x normal. Every decision is logged: `hands: fist modifier -> disc (moved 3.0 cm: 2.7 cm in the plane, 1.4 cm away, ...)`, `-> disc key:ctrl (ATTACK, sector down_left, 8.1 cm, ...)`, `-> zoom (moved 3.0 cm: 2.7 cm toward the head, ...)`, `fist pointer -> grab (moved 2.1 cm, ...): orbit`, and the ends: `fist grab ended (fist opened): turned 29 deg, -3 deg up`, `fist zoom ended (tracking lost), x0.89`, `fist disc ATTACK released (fist opened)`, `disc closed without a pick`.

**Ends** (keys up, no further camera motion, never inertia): the fist opens; tracking is lost; a controller in that hand; a system gesture; `xrHandsMaskHeld` (XR menu opening, focus lost, handedness or mix switch, bindings re-read, hand test): the fist then counts again only after it opened (`fist disc ended (bindings re-read): counts again after the fist opens`). No fist action starts while the XR menu or the radial menu is open (`fistAllowed`); one going on continues. Microgestures are ignored while a grab, zoom or disc is going on (`ignored (fist grab)`); an undecided fist doesn't block them, since the microgesture pose can read as a fist.

**Orbit (H4).** The fist's angle around the pivot (the head position when the fist closed, so head motion doesn't drive the camera): yaw about LOCAL +Y and pitch. Each frame's change goes 1:1 times CAMERA SENSITIVITY (`CAMERA_MOUSE_SENS`, x0.5..x2) into `camJoyRightAscension` / `camJoyDeclination`, the same hooks the pointer stick drives, so it works wherever the stick works (main view, sensors manager). Directions match the stick: fist right = stick right, fist up = stick up; in the headset the world follows the fist (the near side of the scene moves with the hand). Measured from the point where the dead zone was passed, so the camera doesn't jump. `camJoy*` takes at most 0.15 rad a frame; the rest of a fast hand goes in the next frames (`handOrbitPending`), so the total stays 1:1. While grabbing, the pointer ray is frozen at its pose when the grab started (it glides back in 80 ms afterwards), the cursor stays, nothing hovers (`xrPointerBlocked`), and the masked pinches can't click.

**Zoom (H3).** Measured from where the zoom was decided, along the plane's normal: pulled toward the head = closer. Camera distance multiplier = 2^(-cm toward the head / `zoom_cm_per_double`) (10 cm = x2), the exponent times CAMERA SENSITIVITY (as the stick's log-space speed). Position-based, not a speed: moving the fist back restores the distance (unless the game's zoom limits clipped it), no inertia. Sent through `camJoyZoom` (x0.8..1.2 a frame; the rest in the next frames). Why exponential and not "1:1": with the focus presets (TABLE 5 M) the focus point always stays 5 m ahead and zooming scales the model, so a literal 1:1 world grab has no meaning; a hand's reach (about 30 cm forward and back) covers x8 either way.

**Modifier disc (H3).** Drawing: on the radial menu's swapchain and quad layer (`xrRadialBegin/End`, `xrRadialDraw` draws the disc when the radial menu is closed), so no new swapchain or layer; the two never show together. The quad is fixed where the fist closed, facing the head as it was then, `2 x (disc_drag_cm + 6 cm)` wide (28 cm at the default): the inner circle is the selection distance, the sectors around it carry what they do and their keys (`ATTACK / CTRL`, `FORCE ATTACK / CTRL+SHIFT`, `FOCUS ON / ALT`, `GUARD / CTRL+ALT`, `SPECIAL / Z`), a yellow dot is the fist, the sector it heads for is dark blue, the picked one blue. It fades in (150 ms) after the fist was held `disc_show_ms` (300 ms) or once the in-plane decision is made, and fades out (250 ms) after a pick, on zoom and on opening (`primAlphaScale` scales the 2D primitives and text). Set `disc_show_ms = 0` if the disc showing for idle fists bothers: then it shows only once the fist moved in the plane. Keys: the sector's action goes through the same held-key path as the controller's modifiers (`handsOut.key`, OR-ed with the controller's in `keyHold`), so it combines with a controller on the other hand; the modifier hand's own Shift pinch is masked during its fist.

**Labels and sounds** (section 7). The held modifier of the hands is shown next to the cursor (the ray's spot on the HUD in 3D, else the cursor) on a dark box: the disc pick (`ATTACK`, `FORCE ATTACK`, `FOCUS ON`, `GUARD`, `SPECIAL`) or a held key binding such as the Shift pinch (`SHIFT`); drawn in the UI pass (`xrHandLabelDraw`). Sounds: `UI_Click` at grab / zoom start and end and a disc release, `UI_ClickAccept` at a disc pick (the game's sound events have no volume control, so "soft" means its quietest UI clicks).

**Checked (XR Operator hands with `debug.hw.handinput 2`, Quest 3, 2026-12-15).** Mission 16 (`Warp.script`): right fist held still: nothing (`pinch 0 while a fist: ignored`); dragged right, left, up: `-> grab (moved 2.1 cm)`, `pointer: grabbing the world: ray frozen`, the camera orbited the way the fist moved (captures), the laser stayed still; open: `grab ended`, ray live; tracking lost mid-grab: `grab ended (tracking lost)`. Left fist held: disc shown (capture: FOCUS ON, GUARD, SPECIAL, the fist dot); dragged down-left: `-> disc key:ctrl (ATTACK ...)`, Left Ctrl down (`HWInput`), the disc faded, `ATTACK` next to the cursor (capture); open: Ctrl up. Up = Alt, up-right = Z, down = Ctrl+Shift, up-left = Ctrl+Alt, each down and up in `HWInput`; down-right: `sector down_right is unbound, nothing picked`. Left fist pulled 15 cm toward the head: `-> zoom (2.7 cm toward the head ...)`, the view zoomed in (captures), pushed back 10 cm: out again; tracking lost: `zoom ended (tracking lost), x0.89`. Ctrl held through the disc, then the binding file touched (re-read = `xrHandsMaskHeld`): `fist disc ended (bindings re-read)`, Ctrl up. Tutorial (`debug.hw.autostart tutorial`): lesson 1's "rotate 180 degrees" step advanced after five right-fist sweeps (about 50 degrees each), "view from above" after one downward sweep, and the view went below after upward sweeps. Main menu: a 25 cm sweep logged `turned 29 deg`. Mac build compiles (the hand code is XR-only).

**Changed 2026-12-15 after the tutorial run** (format 5, section 2): the modifier fist only zooms (depth component past `fist_decide_cm`, in-plane motion ignored), and the modifier disc is the middle pinch dragged (section 3), because pushes away drifted in the plane and were taken as the disc. Checked with XR Operator hands in the main menu (`debug.hw.handinput 2`): left fist dragged 16 cm exactly in the plane: no zoom, disc or key; pulled toward the head: `-> zoom (3.0 cm toward the head, 0.2 cm in the plane (ignored: depth only))`, x0.52 at ~10 cm. The disc path with the device file temporarily set to `modifier.index.drag = disc:modifiers` (XR Operator can't make a middle pinch; the conflict rule dropped `index.hold` with a log line): drag down-left 8.1 cm = Left Ctrl down, pinch opened = up; drag up = Left Alt down / up. The disc picture is drawn only in the stereo UI pass (not on the front end), as before. `debug.hw.handmicro`: a repeat after 223 ms ignored, the next after 736 ms taken. Not checked: a real middle pinch's strength while dragging, the index / middle exclusivity (needs both pinches at once).

**Needs real hands.** Whether real fists pass the mean 0.88 / each 0.80 curl rule (first rule replaced after the real-hand run above) and idle hands stay below it (`hands: fist ... ->` lines show what happened); whether the 3 cm decision splits disc and zoom cleanly (a forward push drifts sideways; logged with both components) and the 2 cm grab dead zone keeps idle fists from nudging the camera; the orbit and zoom gains (1:1, x2 per 10 cm) and the 300 ms disc reminder in play; the sounds as the only confirmation; left-handed mode with fists (same role code, not run).

## 16. H5 as implemented (2026-12-15)

**Code.** `src/SDL/xrhands.c` (`palmUpdate`, `menuGesture`, `pollDebugMenu`, help rows `xrHandsHelpRow`), `xr.c` (palm disc placement in `placeRadial`, fingertip poke, sounds, XR menu hint, CONTROLS page HELP selector), `xrradial.c` (`handOpen` / `handClose` / `pokePress` inputs, group mode cycling, sounds), `xrctlpage.c` (HANDS help page), `xrfepatch.c` (options tab). `IMPLEMENTED_STEP` is 5, so `modifier.palm_up` now acts; the config format and defaults are unchanged (4).

**Command disc on the palm** (`modifier.palm_up = disc:commands`).
- Palm up: the palm joint's normal (palm joint orientation times -Y) has a world up component > 0.70 (off below 0.59, hysteresis), the hand tracked and not a fist, no index or middle pinch, no fist action going on. Held `palm_up_ms` (200) it opens the radial menu (`xrradial.c`, the same rings, items and `canOpen` rule as the stick: stereo HUD showing, game running, no NIS). It doesn't open while the XR menu is open or a fist is decided. Log: `hands: modifier palm up 208 ms -> disc:commands`, `radial: open (palm up)`; when the menu can't open: `radial: palm up can't open the menu now`.
- It opens once per turn of the palm: while the palm stays up after a close (a command ran, B, centre) it does not open again; the palm has to go down first (`PALM_WAIT`). `xrHandsMaskHeld` (XR menu, handedness or mix switch, bindings re-read) also needs the palm down before the next open.
- Placement: 15 cm above the modifier palm (`RADIAL_ABOVE_PALM_M`), facing the head, following the palm; while the hand is not tracked the disc stays where it was.
- Close: the palm turned down (normal below 0.59) for 300 ms while tracked (`hands: modifier palm turned down (306 ms)`, `radial: closed (palm turned down)`). Losing tracking does not close it (the palm often drops out of view when the player looks at the disc). The other closes are the controller menu's: a command ran, back on the main ring.
- Picking, with the pointer hand only (the modifier hand's pinch while its palm faces the head is the system gesture): the ray + index pinch (as the controller's ray + trigger), or a poke with the pointer index fingertip. Poke: the fingertip's distance in front of the disc plane; armed once it is 1.5 cm in front (`POKE_ARM_M`); within 6 cm in front to 4 cm behind and over the disc it replaces the ray's hit (the sector highlights); it presses when it gets to 0.3 cm in front (`POKE_PRESS_M`) after being armed, once per arming. The 4 cm behind tolerance (`POKE_BEHIND_M`) catches a fingertip that comes in over the rim or moves fast. Logs `radial: poked at x,y`; a tip that leaves the disc without a press logs `radial: fingertip left the disc without a poke (closest ...)`. Not while the pointer hand grabs.
- Back: pointer thumb swipe back (= B), or a pick on the centre. On the main ring the centre closes (hint `CENTRE: CLOSE`), on a sub-ring it goes back (`CENTRE: BACK`).
- GROUPS ring with a bare modifier hand: the modifier hand can't hold a trigger or grip for assign / add, so the centre cycles the mode SELECT -> ASSIGN -> ADD -> FOCUS (hint `CENTRE: <next mode>`); with a controller it stays SELECT <-> FOCUS with the trigger / grip for the others.
- Sounds (no haptics on bare hands): open `UI_ClickAccept`, close without a command `UI_ClickCancel`, ring change / back / centre `UI_Click`, a greyed item `UI_ClickCancel`. Only while a hand is bare, so controller play sounds as before.

**Menu button ☰ (system menu gesture).** How it arrives: `XR_FB_hand_tracking_aim`'s `XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB` on the left hand (the hand interaction profile has no menu path; the right hand's gesture is Meta home and never reaches the app). Whether the bit stays on while the pinch is held or is a short pulse is not documented and XR Operator can't produce the gesture, so the code works either way: the menu counts as held while the runtime bit is on, or while the index pinch that started during the system gesture (`systemGesture` bit, palm facing the head) stays closed, with 150 ms holdover to bridge a pulse. It feeds the same `menu` path as the controller's button (short = pause / resume, held 600 ms = XR settings menu), stays on the left hand in left-handed mode, and is released (with a log line) when the hand loses tracking, takes a controller, or frames stop. Logs: `hands: menu gesture down (runtime bit|pinch in the system gesture|runtime bit + pinch)`, `menu gesture up after N ms (runtime bit on K frame(s) of it)`. Debug: `debug.hw.handmenu "<ms>"` simulates the bit for that long (runs when the value changes; append `#n` to repeat): 40 = pause, 900 = XR menu.

**XR settings menu with hands.** Pointer ray + index pinch picks; pointer thumb swipe back = back on a subpage, close on the main page; the menu gesture held again closes it. The hint line under the panel says so when the pointer hand is bare.

**Help pages.** A third page, HANDS (`XRCTL_PAGE_HANDS`), built from the live binding table (`xrHandsHelpRow`: each bound input with its action in words, in the order of section 2; the Mac draws the defaults): one column per hand (role and side in the bar), the menu gesture under the left hand, the radial menu by hand under the shorter column. Options: the CONTROLLER tab's first button is now CONTROLLERS / HANDS and toggles the two pages; the XR menu's CONTROLS page has a HELP item that cycles CONTROLLERS / RADIAL MENU / HANDS (it opens on HANDS when a hand is bare).

**Left-handed.** Checked with injected hands: the XR menu's LEFT-HANDED picked by the right ray + pinch; the HANDS page swapped at once; the right palm up opened the radial menu over the right hand; left fingertip pokes ran SELECT ALL, TACTICAL OVERLAY and opened FORMATION; the right palm down closed it. First attempts missed because the fingertip arrived behind the disc plane over the rim: fixed by the 4 cm behind tolerance. The menu gesture stays on the left hand by code (`menuGesture` runs for the physical left hand only).

**Tutorial with hands** (`Tutorial1.kas`, lesson list in `Docs/input-controls.md`). Clicks on Next, Restart Lesson and the taskbar are pointer ray + index pinch everywhere.

| Lesson | Needs | Hand path | Checked |
|---|---|---|---|
| 1 Camera | rotate, zoom | pointer fist orbit; modifier fist push / pull | injected: rotation steps (H4), zoom out and in (H5) |
| 2 Building | taskbar, build manager clicks, Esc | ray + pinch; pointer swipe back | by mapping |
| 3 Selecting / focusing | click, box, focus | pinch, pinch drag, pointer swipe forward | by mapping (H1/H2 dispatch checks) |
| 4 Research | clicks | ray + pinch | by mapping |
| 5 Moving | right-click menu or M, Shift height | middle pinch or pointer thumb tap; modifier index pinch held | by mapping; middle pinch can't be injected |
| 6 Sensors manager | Space, box, M, F | modifier thumb tap; pinch drag; pointer tap / swipe forward | injected: modifier tap opened the sensors manager and the step advanced |
| 7 Formations | Tab | modifier swipe right / left | by mapping (H2 dispatch check) |
| 8 Combat | Ctrl + click / box | modifier middle pinch disc ATTACK (fist disc until format 5) + pointer pinch | by mapping (H3 Ctrl down / up check) |
| 9 Alt-focus, pause | Alt + click, P | disc FOCUS ON + pinch; menu gesture short | by mapping; menu via `debug.hw.handmenu` only |
| 10 Docking, 11 Cancelling | right-click menu | middle pinch | by mapping; middle pinch can't be injected |
| 12 Practice (XR radial menu) | open, overlay, sub-ring, close | palm up; poke or ray + pinch; palm down or swipe back | injected, left-handed: open, TACTICAL OVERLAY, FORMATION ring, close each advanced the lesson |

Lesson texts that will need hand wording (not changed in H5): every text with controller tokens or glyphs, i.e. the "pull the trigger / push the stick / press A, B, X, Y / hold the grip" instructions of lessons 1-3, 5-9 and 12, and the "Point at the Next button and pull the trigger" line. The glyphs (`xrglyph.c`) have no hand drawings yet.

**Checked** (XR Operator hands, `debug.hw.handinput 2`, Quest 3, 2026-12-15): menu gesture via `debug.hw.handmenu` (900 ms: XR menu opened at 600 ms; 40 ms: pause; 30 ms with the XR menu open: closed); XR menu CONTROLS by ray + pinch, HELP = HANDS, swipe back closed; the palm disc right-handed (open, poke SELECT ALL, GROUPS ring, centre mode cycle, swipe back twice, palm-down close, no reopen while the palm stayed up) and left-handed (above); options CONTROLLER page HANDS fits the region (capture). Mac build compiles.

**Needs real hands.** The runtime's menu bit (held or pulse, log line above); the palm-up threshold against a relaxed hand and the left palm-up vs the system gesture (palm toward the face) on the left hand; the 15 cm disc height; poke distances; whether the right palm up in left-handed mode triggers Meta's home gesture icon.
