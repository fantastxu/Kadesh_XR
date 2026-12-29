# Quest controller mapping (second edition, 2026-12-11)

Basis: `Docs/input-controls.md` (every mouse/keyboard action in the game, and the actions each of the tutorial's 12 lessons requires). Design and task breakdown: `Docs/controller-ui-plan.md` (R-0..R-7). This document describes only **the mapping currently in the code**; the code is authoritative:

- `engine/src/SDL/xr.c` `updateInput` (buttons, sticks, ray, menu button), `createActions` (OpenXR bindings, left-handed), `updateMenuInput` (XR settings menu)
- `engine/src/SDL/xrradial.c` (radial menu: state machine, `rings[]` menu contents, drawing)
- `engine/src/SDL/xrcmd.c` (command layer: which key each command sends, when it is available)

Remapping (planned, not implemented): `Docs/controller-remap-design.md` designs a binding table for the controllers (`<data>/xr-controllers.cfg`, defaults = this document) and one in-game binding editor shared with the hands (H7).

Status: R-0..R-5 implemented and verified in the headset; **the maintainer has tried the feel (2026-12-11), parameters unchanged** (R-7).

Premise: immersive OpenXR app, stereo 3D main view + HUD layer (full-screen screens without 3D fall back to the 2.2 m big screen). The Meta button on the right controller belongs to the system; only the left controller has the menu button ☰.

Visible in the game: Options → CONTROLLER (S-2, `engine/src/SDL/xrctlpage.c`, follows the left-handed setting), two pages: the mapping of both controllers, and the radial menu. A third page, HANDS (H5), shows the bare-hand mapping from the live binding table; the options' first page button reads CONTROLLERS / HANDS and toggles the two. The XR settings menu's CONTROLS page (S-4) has the LEFT-HANDED and MIX HANDS AND CONTROLLERS switches on top and a HELP item that picks which of the three pages is shown below them (CONTROLLERS, RADIAL MENU, HANDS; HANDS when a hand is bare). When changing the mapping, update the rows there too.

## Hands

Each bare hand replaces its own controller: the pointer hand does what the pointer controller does, the modifier hand what the modifier controller does (strict per-hand mapping, 2026-12-15), so the player only has to remember "left hand = left controller, right hand = right controller". Any combination works (two controllers, two hands, one of each): put a controller down and that hand's gestures take over its functions, pick it up and the controller mapping below applies again. Mixing one hand with one controller needs the XR settings menu's CONTROLS > MIX HANDS AND CONTROLLERS (default on, `mixhands=` in `xr-settings.cfg`; off = the runtime switches both hands together). Mapping, binding file `<data>/xr-hands.cfg`, switching rules and status: `Docs/hand-gesture-design.md` (sections 2, 8 and 13; code `engine/src/SDL/xrhands.c`). Working now: pointer hand ray + index pinch (trigger, left button) + middle pinch held (grip, right button) + microgestures (thumb tap = move, swipe forward = focus, swipe back = Esc / back); modifier hand index pinch held (grip, Shift) + microgestures (swipe left / right = previous / next formation, swipe back / forward = focus back / forward, tap = sensors manager). The fist (H3/H4, section 15): pointer fist dragged = camera orbit (the stick; the world follows the fist 1:1 times CAMERA SENSITIVITY, ray frozen meanwhile); modifier fist pulled toward / pushed away = zoom (the stick up / down; x2 per 10 cm; moving it sideways or up / down does nothing). The modifier disc (trigger / X / Y and their combinations: Ctrl, Ctrl+Shift, Alt, Ctrl+Alt, Z) is the modifier hand's middle pinch held and dragged 8 cm in the plane facing the head, held until the pinch opens (since 2026-12-15 after the tutorial run; it was the fist dragged in the plane, which kept being mistaken for zoom). A fist alone, or a middle pinch without a drag, does nothing. Microgestures give a short UI sound instead of a haptic pulse (section 14 of the design document). Since H5 (section 16): the modifier palm turned up and held 200 ms = the radial menu (the stick held), 15 cm above the palm, picked with the pointer ray + index pinch or by touching a sector with the pointer index fingertip, back with the pointer thumb swipe back or the centre, closed by turning the palm down; in the GROUPS ring the centre cycles SELECT / ASSIGN / ADD / FOCUS (a bare hand has no trigger or grip to hold). The menu button ☰ is the system menu gesture (left palm toward the face + index pinch, left hand also when left-handed): short = pause, held 600 ms = XR settings menu, where the pointer ray + pinch picks and the pointer thumb swipe back goes back / closes. Left-handed mode swaps the roles for hands as for controllers.

## Design principles

1. **Pointer hand + modifier hand**: the same split as mouse and keyboard. The pointer hand is the mouse (ray, clicks, camera); the modifier hand is the hand on the keyboard (holding modifier keys, zoom, radial menu).
2. **Code is written by role, not by left/right**: `pointerHand` / `modifierHand` in `xr.c`. Default pointer hand = right, modifier hand = left; left-handed mode swaps them as a whole. The switch is in the XR settings menu (long-press the menu button) → CONTROLS → LEFT-HANDED, can be changed at any time, takes effect immediately, and is saved as `lefthanded=` in `xr-settings.cfg` (S-4). Legacy compatibility: while the cfg has no `lefthanded=` line yet, an `xr-left-handed` file in the data directory means left-handed; once the cfg has the line (any settings save writes it), the cfg wins and the file is ignored (not deleted). On switching, everything held in the game is released first (keys, mouse buttons, radial menu); then every control held on either hand at that moment is ignored until released (a key pressed in the old role does not act in the new role, e.g. the trigger that clicked the switch becoming the modifier hand's Ctrl); the new pointer hand gives one haptic pulse.
3. **All modifiers are "hold"**: release to revert, same as the keyboard.
4. **Continuous quantities go to the sticks**: camera turn and zoom use the sticks; the further you push, the faster it turns/zooms.
5. **The most common actions get physical buttons**; rare commands go through the game's own right-click menu (pointer hand grip) and the **radial menu** (hold the modifier hand's stick).
6. **Every action the tutorial's 12 lessons require must be possible** (see the coverage check at the end).
7. **Rebindable commands send the player's currently bound key** (`xrcmd.c`, `kbKeyBoundToCommand`, looked up on press, the same key sent on release): `M` move, `F` focus, `Z` special ability, `Tab` next formation, `E` select all, `CapsLock` overlay, `Home` mothership, `S` scuttle, `K` kamikaze, `` ` `` cancel orders. The tables below list the default keys. `Space`, `Esc`, `P`, `Alt+←/→`, number keys, `F2`–`F11`, `I`, `J`, `,` `.` cannot be rebound.

## Pointer hand (right by default; left when left-handed)

| Input | Function | Mouse/keyboard equivalent | Notes |
|---|---|---|---|
| Ray | Cursor | Mouse movement | Pointing at a HUD panel = normal mouse; pointing into the 3D view = cursor hidden, picking follows the ray direction (picking camera). In big-screen mode, a ray up to 25% past the edge snaps to the edge; a band 6% below the HUD's bottom edge = the screen's bottom row (pops up the taskbar) |
| Trigger | Left button: click, drag box select, double click | Left button | Hysteresis 0.55 press / 0.45 release |
| Grip | Right button | Right button | Single click = right-click menu (−1 in the build manager). While held, the ray does not move the cursor (the game pulls the cursor back to the centre to measure drag distance), so holding the grip and waving the controller does **not** turn the camera (2026-12-11 S-3 headset test: grip held 6 s, ray swept 60°, camera did not move; only the stick turns the camera) |
| Stick left/right / up/down | Camera orbits the focus point (azimuth / elevation) | Right-button drag | Stick right = like right-dragging to the right. Dead zone 0.15, full push about 100°/s (`ROTATE_MAX_RAD_S`, times Options → Gameplay → CAMERA SENSITIVITY: slider 0..100 = ×0.5..×2, default 50 = ×1), written into the game's `camJoy*` |
| Stick press (hold) | Move order | `M` | |
| A (left-handed: X) | Focus on selected ships | `F` | Press again to zoom in |
| B (left-handed: Y) | Cancel / back | `Esc` | Follows the game's Esc priority chain; the last level is the game menu. While the radial menu is open it belongs to the menu (back, see below) and sends no Esc |

## Modifier hand (left by default; right when left-handed)

| Input | Function | Mouse/keyboard equivalent | Notes |
|---|---|---|---|
| Grip (hold) | Shift | `Shift` | Add to / remove from selection; in move mode hold + pointer hand ray up/down = adjust height |
| Trigger (hold) | Ctrl | `Ctrl` | Box-select attack; build ×5 |
| Grip + trigger | Ctrl+Shift | | Force attack |
| X (left-handed: A) (hold) | Alt | `Alt` | Focus wherever you click (including enemy ships), box-select focus |
| Trigger + X | Ctrl+Alt | | Guard |
| Y (left-handed: B) (hold) | Special ability | `Z` | Hold and click or box-select the target; a single press and release = special ability without a target |
| Stick up/down | Zoom | Mouse wheel | Push forward to zoom in. Dead zone 0.15, full push 3×/s (`ZOOM_MAX_PER_S`; CAMERA SENSITIVITY as the exponent: 3^sensitivity ×/s, about 1.7..9×/s) |
| Stick flick right / flick left | Next / previous formation | `Tab` / `Shift+Tab` | Fires only when all R-0 conditions hold: direction within ±25° of straight left/right (`FLICK_TAN_MAX`), `|x| > 0.9` (`FLICK_MIN_X`), held 300 ms (`FLICK_HOLD_MS`), no response within 300 ms after vertical zooming (`FLICK_AFTER_ZOOM_MS`). One push fires once; re-armed after returning to centre at `|x| < 0.3`. On firing, the modifier hand pulses 15 ms, 0.3 |
| Hold X + stick flick left / flick right | Focus back / forward | `Alt+←` / `Alt+→` (same as `C` / `V`) | Same direction, magnitude and 300-ms-after-zoom conditions as above, but no hold: fires as soon as pushed; same pulse |
| Stick press short (released within 300 ms) | Sensors manager (global map) | `Space` | Sent **on release** (since R-3; previously on press). If at the moment of pressing the stick is more than 0.4 off centre (zooming), or the radial menu cannot open right now: `Space` is sent on release however long it was held |
| Stick press held ≥ 300 ms | **Radial menu** | | See the next section |

## Menu button ☰ (left controller only, physical position, not swapped for left-handed)

| Input | Function | Notes |
|---|---|---|
| Short press (released within 600 ms) | Pause / resume (`P`) | Sent on release. While the XR settings menu is open, a short press = close it |
| Long press ≥ 600 ms (`MENU_LONG_PRESS_MS`) | XR settings menu open / close | Toggles at 600 ms, without waiting for release |

**While the XR settings menu is open** (`src/SDL/xrmenu.c`, an opaque panel in front of the head): all the game's keys are released (`releaseAll`), the game is paused if running and resumed on close; pointer hand ray + trigger pick items, pointer hand B (left-handed Y) goes from a subpage (CONTROLS, CHEATS) back to the main page and closes on the main page; no other input goes to the game. The trigger / B / grip press that closes the menu is not passed to the game until released.

## Radial menu (second edition, R-3/R-4/R-5)

Code: `engine/src/SDL/xrradial.c/.h` (state machine, menu contents, drawing), `xr.c` (input, layer position, ray intersection); commands go out through `xrcmd.c`. The menu follows roles: by default on the left hand with the left stick; when left-handed on the right hand with the right stick, and the ray and back button are on the left hand.

**Opening**: press the modifier hand's stick from the centre and hold 300 ms (`XRR_HOLD_MS`); the modifier hand gives a light pulse (12 ms, 0.35). The menu is a 20 cm disc (`RADIAL_SIZE_M`), 11 cm above the modifier hand's controller (`RADIAL_ABOVE_M`), facing the head, following the hand. It does not open if the stick was more than 0.4 off centre when pressed (`XRR_PRESS_CENTRE_MAX`).

**When it can open** (`ri.canOpen` = HUD showing, no game right-click menu panel, `xrRadialGameReady`): the stereo HUD is showing (there is a 3D main view), a game is in progress, no NIS cutscene, the main region is not disabled, not a replay, no front-end screen (in-game menu, options, saves, etc.) — except the sensors manager (it can open there; not on the fleet intel briefing). While the XR settings menu is open the stick does not belong to the game, so it doesn't open either. When the conditions don't hold, holding does not open it and `Space` is sent on release; if the conditions stop holding while the menu is open (a cutscene starts, the script switches to the map, etc.), it closes automatically. It can open while paused; whether commands can be given is up to the game. Full-screen screens such as build / research / launch have no 3D main view, so it cannot open there.

**Selecting** (two ways, same menu):
- **Stick**: push beyond 0.5 (`XRR_SELECT_IN`) to highlight a sector (blue), back below 0.4 (`XRR_SELECT_OUT`) to cancel; sector boundaries have ±5° hysteresis (`XRR_HYSTERESIS_DEG`); moving to a non-empty sector gives a light pulse (10 ms, 0.25). **Releasing the stick button runs the highlighted item** (hold-push-release, about half a second); a sector left within the last 120 ms before release also counts (`XRR_RELEASE_GRACE_MS`, the spring-back when the thumb lifts).
- **Releasing at the centre** on the press that opened the menu: the menu stays (toggle style); then push the stick + one press and release, or use the ray.
- **Ray fallback**: point the pointer hand's ray at the disc; the hovered sector turns dark blue, a cyan dot with a white core is drawn at the hit point, and the laser stops at the disc; pull the pointer hand's trigger to run it (this trigger press is not passed to the game). A ray pointing at the transparent corners outside the disc doesn't count and passes through as usual.
- **While the ray is on the disc the game gets no pointer** (`xrPointerBlocked`): no hover (target boxes, ship names, the sensors manager's blobs/points), the trigger belongs to the menu, the grip is swallowed (no right-click menu, no camera turn), the move destination stays where it was; a trigger/grip pressed on the disc and released after dragging off the disc is not passed to the game either. Conversely, a trigger/grip already pressed outside the disc (box select, camera turn) and dragged onto the disc still belongs to the game and ends normally on release. Leaving the disc restores it immediately, with no catch-up clicks.
- After a command runs the menu closes, the modifier hand pulses 30 ms, 0.6, and the UI click sound plays. Greyed-out items don't run: two pulses (12 ms, 0.4, 90 ms apart), and the menu stays open.

**Back / close**:
- Pointer hand B (left-handed Y): sub-ring → main ring; main ring → close. B is not sent to the game as `Esc` here.
- One press of the stick at the centre (not the press that opened the menu): main ring = close; group sub-ring = toggle FOCUS mode; other sub-rings = back to the main ring. Ray at the centre + trigger does the same.
- After closing (by running a command, B, centre press or automatic close), until the modifier hand's stick returns to the centre dead zone (|x|, |y| < 0.15, `XRR_LATCH_CENTRE`) there is no zoom and no flick, to avoid accidental zoom from the stick still being pushed on release (`stickLatched`).

**While the menu is open**: the modifier hand's stick belongs to the menu (no zoom, no flick); the modifier hand's trigger / grip are not sent to the game as Ctrl / Shift and act as modifiers only in the group sub-ring; the modifier hand's X (Alt), Y (Z) and the pointer hand's A, stick, grip and ray go to the game as usual (except when the ray is on the disc, see above).

**Contents** (`xrradial.c` `rings[]`; sector 0 is straight up, clockwise. The main ring and all sub-rings except groups have 8 sectors; the group sub-ring has 10):

Main ring:

| Direction | Item | Command | Status shown |
|---|---|---|---|
| Up | GROUPS ▸ | Group sub-ring | |
| Up right | OVERLAY | Tactical overlay (`CapsLock`) | ON / OFF |
| Right | SELECT ALL | Select everything in view (`E`; press again = select none, the game's own behaviour) | |
| Down right | FORMATION ▸ | Formation sub-ring | Current formation of the selected ships |
| Down | TACTICS ▸ | Tactics sub-ring | Current tactics |
| Down left | SAVE / LOAD ▸ | Save/load sub-ring | |
| Left | MOTHERSHIP | Focus on the mothership (`Home`) | |
| Up left | MORE ▸ | More sub-ring | |

Sub-rings:

| Sub-ring | Sectors (direction → item, command) |
|---|---|
| GROUPS (10 sectors, 36° each) | `0` straight up, clockwise `1`…`9`. No modifier = select (`n`); holding the modifier hand's trigger = assign (`Ctrl+n`); holding the modifier hand's grip = add (`Shift+n`); FOCUS mode (toggled by one centre press) = select and focus (`Alt+n`); with a bare modifier hand the centre cycles SELECT / ASSIGN / ADD / FOCUS instead (H5). Groups with ships have a bright background and show the ship count (`x12`); empty groups are greyed out (while holding the trigger to assign, empty groups can be picked too, but there must be selected ships). The centre shows the current mode SELECT / ASSIGN / ADD / FOCUS and the hint PRESS: FOCUS / PRESS: SELECT |
| FORMATION | Up NEXT (`Tab`, usable in tutorial lesson 7), up right DELTA (`F5`), right BROAD (`F6`), down right X (`F7`), down CLAW (`F8`), down left WALL (`F9`), left SPHERE (`F10`), up left PICKET (`F11`). The current formation is marked CURRENT |
| TACTICS | Left EVASIVE (`F2`), up NEUTRAL (`F3`), right AGGRESSIVE (`F4`); other sectors empty. The current tactics are marked CURRENT |
| SAVE / LOAD | Up GAME MENU (since 2026-12-28: the game's own menu, without clearing the selection as Esc does; not while a screen or the sensors manager is open), left QUICK SAVE, right QUICK LOAD (direct calls to `gpQuickSave` / `gpQuickLoad`, run on the main thread via `SDL_USEREVENT`); other sectors empty. Loading must be picked twice: the first time the sector turns red and shows AGAIN TO LOAD |
| MORE | Up CANCEL ORDERS (`` ` ``), up right RETIRE (`I`), right SCUTTLE (`S`), down right KAMIKAZE (`K`), down HYPERSPACE (`J`), down left DELETE GROUP (`Ctrl+` `` ` ``), left PREVIOUS TRACK (`,`), up left NEXT TRACK (`.`) |

**Greyed out** (`xrcmdAvailable`): every command requires a game in progress with the main view accepting commands (no cutscene, main region not disabled, not a replay); formations need at least `MIN_SHIPS_IN_FORMATION` selected ships; tactics, retire, scuttle, kamikaze and delete group need selected ships; save/load is unavailable in multiplayer, and loading also needs a quick save file. Greyed-out items have grey text and keep their position; when no item in a sub-ring is available, the sub-ring's name is greyed out too (it can still be entered to look).

**Debugging**: `adb shell setprop debug.hw.xrstick "x,y"` overrides the modifier hand's stick (XR Operator can only inject one axis at a time; use this for diagonal sectors; re-read every 0.5 s, set empty to restore). Logs `HWXR` `radial: ...`, `pointer: on/off the radial menu`, `flick: ...`, `haptic: ...`. Commands can also be fired directly with `debug.hw.xrcmd` / `<data>/xrcmd` (see `CLAUDE.md`).

## Haptics overview (`xrHaptic`, all on the modifier hand)

| Event | Duration, amplitude | Constant |
|---|---|---|
| Stick left/right flick fires (Tab / Shift+Tab / Alt+arrow) | 15 ms, 0.3 | `FLICK_HAPTIC_MS/AMP` (`xr.c`) |
| Radial menu opens, enters a sub-ring, load awaiting confirmation | 12 ms, 0.35 | `XRR_OPEN_*` |
| Moving to a non-empty sector, back to the main ring, toggling FOCUS mode | 10 ms, 0.25 | `XRR_TICK_*` |
| Command runs | 30 ms, 0.6 | `XRR_RUN_*` |
| Greyed-out item | 12 ms, 0.4, two pulses, 90 ms apart | `XRR_DENY_*` |

## No longer mapped / moved (compared with the first edition)

- `Space` (sensors manager): still the modifier hand's stick press, but now sent **on release of a short press**; holding 300 ms opens the radial menu instead.
- Groups 0–9, `E` select all, `Home` mothership, `CapsLock` overlay, `F2`–`F4` tactics, `F5`–`F11` formations, quick save/load, music previous/next track, retire, scuttle, kamikaze, hyperspace, cancel orders, delete group: not mapped in the first edition, now all in the radial menu (most of them are also in the right-click menu).
- `Tab` / `Shift+Tab`: **still** on the modifier hand's stick left/right flick (decided 2026-12-10 to keep it with tighter trigger conditions, R-0); the radial menu's FORMATION → NEXT also sends `Tab`. Plan item 2.1's "remove the left/right flick" is only an alternative: remove it if, after playtesting, it still misfires or goes unused.
- Pointer hand B is no longer `Esc` while the radial menu is open, but menu back.
- The modifier hand's trigger / grip are no longer Ctrl / Shift while the radial menu is open, but the group sub-ring's modifiers.
- The first edition's stopgap "the cursor follows whichever hand pulls the trigger" was dropped long ago: the cursor follows only the pointer hand.
- Still not mapped: the other rarely used keys in `input-controls.md` (brightness, etc.); there is no controller method for text input (in the headset the save name is prefilled with the current time).

## Tutorial coverage check (right hand as pointer hand by default)

| Lesson | Actions needed | Mapping |
|---|---|---|
| 1 Camera | Rotate, zoom | Right stick, left stick up/down |
| 2 Building | Taskbar, click buttons, Esc | Ray moved below the HUD's bottom edge, right trigger, B |
| 3 Selecting and focusing | Click select, box select, focus | Right trigger, A |
| 4 Research | Click buttons | Right trigger |
| 5 Moving | Right-click menu or M, Shift to adjust height | Right grip / right stick press, left grip |
| 6 Sensors manager | Space, M, F | Left stick short press (on release), right stick press, A |
| 7 Formations | Right-click menu, **Tab** (the last three steps turn off the right-click menu; the script only accepts formation messages) | Right grip; left stick flick right, or radial menu FORMATION → NEXT / CLAW / WALL / SPHERE |
| 8 Combat | Click enemy ships, Ctrl+box select | Right trigger, left trigger + right trigger drag |
| 9 Alt focus | Alt+click/box, P | Left X + right trigger, ☰ short press |
| 10–11 Docking / cancel | Right-click menu | Right grip |
| 12 Start of the practice (added for XR, T-5) | Radial menu: open, pick an item, sub-ring, back / close (before the battle starts) | Hold left stick; push to a sector and release, or right ray + right trigger; B or left stick centre press |

Everything is covered. Lesson 7 done with the radial menu has not been run lesson by lesson in the headset (the `Tab` that NEXT sends is exactly the same as the left/right flick, so it is inferred to pass). The tutorial's text, illustrations and voice are still the mouse/keyboard version; adapting them to controllers is the plan's T stage.

## Implementation notes

- Keys are pushed to the game as SDL keyboard / mouse events; key injection is in `xrcmd.c` (`xrcmdKeyHold` / `xrcmdKeyTap`); `xr.c` only decides which key is held / tapped. Camera and zoom are written into the game's existing joystick variables `camJoy*`, scaled by frame time.
- "Tap" keys (Tab, arrow keys, the Shift in Shift+Tab, radial menu commands and their modifiers) stay pressed for 3 frames before release (`TAP_FRAMES`): the game processes the whole event queue before checking `keyIsHit()`, so a modifier released in the same batch would be missed.
- The synthesized `CapsLock` flips `utyCapsLockToggleState` itself (the overlay follows it).
- Quick save/load don't send `Shift+F6/F7` (those are also formation keys); they are called directly on the main thread.
- When the system menu takes focus (`sessionState != FOCUSED`), everything is released and the radial menu closes (`releaseAll` → `xrRadialReset`).
- Haptics: OpenXR haptic output action `haptic` bound to both hands' `output/haptic`, `xrHaptic(hand, ms, amplitude)`; hand can be `XR_HAND_POINTER` / `XR_HAND_MODIFIER`.

## History and decisions

- 2026-11-13 (first edition): right grip as right button (the grip is near the trigger, suits the frequent right-click menu; B is kept for back / Esc). The left stick's left/right was first meant for focus back/forward; after finding that lesson 7 needs Tab it was changed to: flick = Tab / Shift+Tab, hold X and flick = focus back/forward. Right stick pushed right = like right-dragging to the right. Left-handed: the code assigns by role, the `xr-left-handed` file swaps them (verified in the headset 2026-12-10); 2026-12-11 S-4 changed it to an XR menu switch saved in the cfg, the file kept only for compatibility.
- 2026-12-10: the radial menu is summoned with option A (long-press the modifier hand's stick, ray fallback); left/right flick kept with tighter trigger conditions (R-0, the maintainer tried the feel and found it fine); haptics (R-1, the maintainer tried it and found it fine); command layer `xrcmd`, rebindable commands sent with the current binding (R-2). Details in the decision block at the start of section 6 of `controller-ui-plan.md`.
- 2026-12-11: radial menu R-3 (state machine, `0077aaff`), R-4 (drawing and layer, `bd6542e9`), R-5 (menu contents, `d48d5b6b`). Fixes from playtest feedback: the stick still pushed when the menu closed leaked into zoom (`stickLatched`); the ray went through the menu (laser stops at the disc, the game gets no pointer on the disc, `bd909f54`); UI layer premultiplied alpha (`e55277f2`). The maintainer has tried the feel, parameters unchanged (R-7).
- The first edition's four "to be decided" items (grip as right button, left stick left/right, camera rotation direction, left-handed) have all been settled as above.
