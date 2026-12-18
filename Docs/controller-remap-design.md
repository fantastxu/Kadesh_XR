# Controller button remapping, with one binding editor for controllers and hands

> Version: 2026-12-17 · Status: **design only, waiting for the maintainer's review** (nothing implemented) · Basis: `Docs/controller-mapping.md` (the current, hard-coded controller mapping), `Docs/hand-gesture-design.md` sections 8 and 13 (the hands' binding layer, `xr-hands.cfg`) and its step H7 (the hands' binding page), which this document now covers together with the controllers.

Today a player can't change what a controller button does: every control is wired in `engine/src/SDL/xr.c` `updateInput` (e.g. pointer A = `keyHold(XRK_FOCUS, p.primary)`). Bare hands already go through a binding table (`engine/src/SDL/xrhands.c`: named inputs -> `<data>/xr-hands.cfg` -> actions), but it has no in-game editor (H7). This document gives the controllers the same kind of table, with the same action vocabulary, and one editor page in the XR settings menu for both.

## 1. Goal and scope

**Goal**: a player can move any game function to another controller button (or gesture) from inside the headset, without a rebuild or a file edit, and can always get back to a working mapping.

**Not a goal**: rebinding the keyboard (`KeyBindings.c`; the options' key bindings page was replaced by the read-only CONTROLLER page in S-2, decision 7 of `Docs/controller-ui-plan.md`, because rebinding needs a physical keyboard). Keyboard bindings still apply underneath: rebindable commands are sent as the key the player bound (`xrcmd.c` `keyScancode` -> `kbKeyBoundToCommand`), so the two layers stay independent.

### 1.1 Fixed vs remappable

| Control | Today (`updateInput` unless noted) | Remappable? | Why |
|---|---|---|---|
| Aim ray (pointer controller) | cursor, 3D pick camera, panels, radial menu hit | **Fixed** | It is the pointer; hands also refuse `*.ray` / `*.aim` (`xrhands.c` `parseLine`) |
| Menu button ☰ (left controller only) | short = `P`, 600 ms = XR menu (`MENU_LONG_PRESS_MS`) | **Fixed** | The way back into the editor and to RESET must never be lost. Only the left controller has it, whatever the handedness |
| Pointer trigger | left mouse button: click, box drag, double click, panel drag, pick camera freeze (`pointerTrigger` -> `leftButtonDown`) | **Fixed** | Every menu, the HUD, the XR menu (`updateMenuInput` reads `p->trigger`) and the radial menu's ray pick depend on it. A remapped left button would leave a player unable to click RESET |
| Pointer grip | right mouse button (`rightButtonDown`, freezes the cursor while held) | Remappable (`button:right` may go on any hold input) | Nothing outside the game needs it |
| Pointer A/X, B/Y, stick, stick press | focus `F`, Esc, orbit, move `M` | Remappable | |
| Modifier trigger, grip, X/Y | Ctrl, Shift, Alt, `Z` (held) | Remappable | |
| Modifier stick | zoom (y), flicks (Tab / Shift+Tab; with X: Alt+arrows), short press Space, held 300 ms radial menu | Remappable | |
| Haptic output | `xrHaptic` | n/a | Follows the input that caused it (section 5.4) |
| Meta button (right controller) | system | Not visible to the app | |

The hands keep their own fixed inputs (`xrhands.c`): the ray, the system menu gesture (left palm facing the head + pinch). **New for hands (section 3.3):** `pointer.index.hold` stays bindable in the file, but menus no longer depend on its binding: they read the raw pinch.

### 1.2 Input kinds and what they can take

Controller inputs are named like the hands' inputs (`<role>.<part>.<kind>`), so the compatibility rules are the same ones (`xrhands.c` `compatible`), extended by one kind (axis):

| Kind | Controller inputs | Takes | Fires |
|---|---|---|---|
| Hold | `trigger.hold`, `grip.hold`, `primary.hold` (A/X), `secondary.hold` (B/Y), `stick.hold` (stick pressed) | held key (`key:`), mouse button (`button:`), command (`cmd:`, on the press), `disc:commands` (only `stick.hold`, section 2.4) | while held / at the press |
| Tap | `trigger.tap`, `grip.tap`, `primary.tap`, `secondary.tap`, `stick.tap` (pressed and released within `tap_ms`), `stick.flick_left/right/up/down` | `cmd:` only | at the release / at the flick |
| Axis | `stick` (2D), `stick.x`, `stick.y` (1D) | `camera:orbit` (2D only), `camera:zoom` (1D only) | every frame, speed from the deflection |
| Chord | `<tap input>+<hold input of the same controller>`, e.g. `stick.flick_left+primary` | `cmd:` only | as the tap, only while the hold input is down; replaces the tap's own binding then |

Rules carried over from the hands: a held modifier needs a hold input (a tap can't hold Ctrl); a one-shot command on a hold input fires once at the press; a tap and a hold on one part may both be bound, and then the hold starts only after `tap_ms` (today's modifier stick: short press = Space, held 300 ms = radial menu, `XRR_HOLD_MS`). Analog trigger and grip are digitized with today's hysteresis (`analogPressed`: on > 0.55, off < 0.45).

## 2. Data model

### 2.1 One action vocabulary for hands and controllers

The actions are exactly the hands' actions (`xrhands.c` `parseAction`), moved into a shared module so both files use one parser:

| Action | Meaning | New? |
|---|---|---|
| `key:<k>[+<k>...]` | held keys (`shift ctrl alt esc space p left right 0-9 f2-f11 i j comma period`, and the game commands by their default key `tab f m z e capslock home s k backquote rbracket lbracket`, sent as the player's bound key) | as hands |
| `button:left`, `button:right` | mouse buttons | as hands |
| `cmd:<xrcmd name>` | any of the 45 `XrCmd` commands (`xrcmd.h`; 44 from R-2 plus `esc` from H1) | as hands |
| `disc:commands` | the radial menu | as hands |
| `disc:modifiers` | the hands' modifier disc (drag inputs only; not offered for controllers) | as hands |
| `camera:orbit` | orbit the focus point; on a stick a rate (`ROTATE_MAX_RAD_S`), on a fist drag 1:1 | **new name**: `camera:grab` stays accepted as an alias, so `xr-hands.cfg` needs no new format |
| `camera:zoom` | zoom; on a stick a rate (`ZOOM_MAX_PER_S`), on a fist depth x2 per 10 cm | as hands |
| `none` | explicitly unbound (written by the editor, section 2.3) | **new** |

### 2.2 Controller inputs by role

Roles, not sides, as everywhere else (`pointerHand` / `modifierHand` in `xr.c`): left-handed mode swaps the physical controllers and the table needs no second copy. `primary` = the lower face button (A on the right controller, X on the left), `secondary` = the upper one (B / Y); `tutXrResolveText` and `xrctlpage.c` (`#`, `$`) already think in these terms.

Defaults (identical to today's behaviour, `Docs/controller-mapping.md`):

```
version = 1
# pointer controller (right by default); pointer.trigger.hold = button:left is fixed
pointer.grip.hold                   = button:right       # orders menu
pointer.stick                       = camera:orbit
pointer.stick.hold                  = key:m              # move
pointer.primary.hold                = key:f              # A: focus
pointer.secondary.hold              = key:esc            # B: back / cancel / game menu
# modifier controller (left by default)
modifier.trigger.hold               = key:ctrl           # attack
modifier.grip.hold                  = key:shift
modifier.primary.hold               = key:alt            # X: focus on click
modifier.secondary.hold             = key:z              # Y: special ability
modifier.stick.y                    = camera:zoom
modifier.stick.flick_right          = cmd:formation_next
modifier.stick.flick_left           = cmd:formation_previous
modifier.stick.flick_right+primary  = cmd:focus_forward  # X + flick: Alt+Right
modifier.stick.flick_left+primary   = cmd:focus_back
modifier.stick.tap                  = cmd:sensors        # short press, sent on release
modifier.stick.hold                 = disc:commands      # held 300 ms: radial menu
# tuning
param.tap_ms                        = 300                # XRR_HOLD_MS
param.flick_hold_ms                 = 300                # FLICK_HOLD_MS (unchorded flicks)
param.flick_after_zoom_ms           = 300                # FLICK_AFTER_ZOOM_MS
```

Why the defaults use `key:f` / `key:esc` / `key:m` and not `cmd:focus` etc.: today these keys are *held* while the button is held (`keyHold(XRK_FOCUS, p.primary)`), and K1 must not change behaviour. Combinations stay emergent, as today: trigger + grip = Ctrl+Shift (force attack), trigger + X = Ctrl+Alt (guard), because held keys are OR-ed (`keyHold`). Equivalence of the flicks: today flick right taps `XRK_NEXT_FORMATION` (Tab), left taps Shift + Tab, and with Alt held taps Left/Right (`updateInput`, flick block); `formation_next` / `formation_previous` / `focus_forward` / `focus_back` send the same keys (`xrcmd.h`). One behavioural nuance moves: the Alt flick today checks "Alt is down from any source" (`xrcmdKeyDown(XRK_ALT)`, so a hand's Alt counts too); the chord checks "the modifier controller's primary is down". Identical with controllers in both hands; a mixed hand+controller player loses "hand disc FOCUS ON + controller flick" (rare; accepted, open question 4).

### 2.3 Config file: `<data>/xr-controllers.cfg`

**Recommended: a separate file next to `xr-hands.cfg`, same syntax and same parser.** Not a section of `xr-hands.cfg` (that file carries ~25 recognizer tuning parameters and its own format history 1-6; resetting one device must not touch the other), and not `xr-settings.cfg` (`saveSettings` rewrites it as fixed `name=number` lines).

| Topic | Rule |
|---|---|
| Missing file | Written with the defaults (as `xr-hands.cfg`, `loadBindings`); if it can't be written, built-in defaults in memory |
| Semantics | **Overrides on top of the built-in defaults**: a missing line = the default, `= none` = unbound. (The hands' file is "missing = unbound". For controllers "overrides" is safer: a later version that adds a default doesn't silently leave it unbound in an edited old file. Align the hands' file at its next format change, open question 3.) |
| Versioning | `version = 1`. A future format with changed defaults uses the hands' rule: an unmodified older default file is replaced; an edited one is kept, with a warning line |
| Reload | Re-read within 0.5 s when size or time changes (as `xr-hands.cfg`), so `adb push` works during tests; every control held at the reload counts only after release (`heldSinceSwitch`, section 3.2) |
| Invalid lines | Logged (`controllers: xr-controllers.cfg line N: <reason>, line ignored`) and ignored: unknown input/action/key/command, wrong kind, fixed input (`pointer.trigger.hold`, `*.menu`, `*.aim`, `*.ray`) |
| One input -> one action | A second line for the same input is a conflict: logged, ignored (as hands) |
| One action on several inputs | Allowed (e.g. focus on A and on stick press): held keys are OR-ed; commands fire from each. Exceptions: `disc:commands` at most once per device kind; a stick's `stick` (2D) excludes `stick.x`, `stick.y` and its flicks; `stick.x` excludes `flick_left/right`, `stick.y` excludes `flick_up/down` (logged, the later line ignored) |
| Tap + hold on one part | Allowed; the hold waits `tap_ms`. Logged at load as for hands (`... the hold starts only after 300 ms`), since it delays e.g. Ctrl |
| Editor writes | The whole table in the canonical order of the defaults, every input written (bound or `none`), current parameters, the default comments; a hand-written comment is lost on the first editor save (the previous file is kept as `xr-controllers.cfg.bak`) |
| Reset | Delete the file (adb), or RESET CONTROLLERS in the editor: rewrites the defaults |

The editor writes `xr-hands.cfg` the same way (bindings + `disc.modifiers.*` + all `param.*` with their current values, `version = 6`), keeping a `.bak`.

### 2.4 Restrictions for the first version

- `disc:commands` only on `stick.hold` (either role). The radial menu picks with the stick of the controller that opened it (`ri.stickX/Y`), opens with its press (`ri.stickClick`, `XRR_HOLD_MS`) and runs on its release; on another button the menu would need a separate "pick by ray only" mode. Its fallback rule stays tied to it: if the stick was pushed > 0.4 at the press (`XRR_PRESS_CENTRE_MAX`) or the menu can't open, the release runs the part's tap binding (today: Space) however long it was held.
- `disc:modifiers` and the hands' drag/depth inputs are hands-only.
- No per-axis invert or speed parameters in the editor (CAMERA SENSITIVITY already scales both; open question 5).

## 3. Runtime

### 3.1 Shape

```
 readHand (xr.c, physical) -> role mapping, bare-hand zeroing, heldSinceSwitch masks   (unchanged)
   -> contexts that own the input first (fixed code): hand test, XR menu, radial menu
   -> controller recognizers per role (xrbind.c): hysteresis, tap/hold timing, flick detector, chords
   -> binding table (xr-controllers.cfg)
   -> one output struct, the same one the hands fill: held keys, buttons, commands, orbit/zoom, disc open
 xr.c merges controller output and hands output exactly where it already merges handsOut today
```

New module `engine/src/SDL/xrbind.c/.h`, built on every platform (like `xrcmd.c`) so the parser, the defaults and the help rows are testable on the Mac: action vocabulary (`parseAction`, `keyNames`, `actionLabel`, `actionHelp` moved out of `xrhands.c`), the controller input table, the controller recognizers (pure functions of a per-role `{trigger, grip, stick, stickClick, primary, secondary}` sample + time), file load / write / reload, and the editor's API (list inputs, list compatible actions, set, reset, undo). `xrhands.c` keeps its recognizers and its file, but calls the shared parser and writer.

### 3.2 Changing `updateInput` with minimal risk

| Today (`xr.c` `updateInput`) | After K1 |
|---|---|
| `keyHold(XRK_FOCUS, p.primary)`, `keyHold(XRK_ESC, p.secondary)`, `keyHold(XRK_MOVE, p.stickClick)`, `keyHoldBlocked(XRK_SHIFT/CTRL, ...)`, `keyHold(XRK_ALT, m.primary)`, `keyHold(XRK_SHIP_SPECIAL, m.secondary)` | one loop over `XRK_COUNT`: `xrcmdKeyHold(k, ctlOut.key[k] \|\| handsOut.key[k])`, with the radial menu's block applied to whatever holds Ctrl / Shift (today only the modifier trigger / grip, `radialMods`) |
| `pointerTrigger` from `p.trigger`; `pointerGrip` from `p.grip`; `handsOut.buttonLeft/Right` forced into `p.trigger/grip` | left button = fixed pointer trigger OR `button:left` bindings; right button = `button:right` bindings of either device. The click / drag / double-click / panel / pick-camera code below stays as it is |
| Orbit from `p.stick`, zoom from `m.stick.y` | rates from `camera:orbit` / `camera:zoom` bindings (summed if several), then the existing `camJoy*` code |
| Flick block (`flickArmed`, `flickHolding`, `flickZoomTicks`) on `m.stick` | the same detector per stick in `xrbind.c` (constants unchanged), producing tap events; chords choose the binding |
| Radial: `ri.stickClick/stickX/stickY` from `m`, `ri.back = p.secondary \|\| handBack`, `ri.ctrl/shift` from modifier trigger / grip | `ri.stick*` from the stick whose `stick.hold` = `disc:commands`; `ri.back` = any input bound to `key:esc` / `cmd:esc` (as the hands' `handBack`); `ri.ctrl/shift` = Ctrl / Shift held by any binding |
| `swallowTrigger/Secondary/Grip` after the XR menu or a radial pick | replaced by the existing `heldSinceSwitch` mask: when the XR menu closes or the radial menu takes a press, every control held then counts after release (one mechanism instead of three flags) |

Order of work keeps the old code reachable: K1 ships with a switch `debug.hw.ctlbind 0` (`HW_CTL_BIND=0` on the Mac) that runs the old hard-coded block, so a regression can be bisected in the headset without a rebuild. The old block is deleted in K2 once the default table was played for a while.

### 3.3 Contexts that never use the table (the safe way back)

| Context | Inputs | Not affected by bindings |
|---|---|---|
| XR settings menu (incl. the editor) | select = pointer trigger, or pointer index pinch (raw, not its binding); back = pointer B/Y (physical), or the pointer thumb swipe back; close = menu button short / long, or the menu gesture | `updateMenuInput` today reads `p->trigger` / `p->secondary`, which for hands come from bindings (`handsOut.buttonLeft`, `cmd:esc`). K1 makes it read the raw controls, so a hand rebinding can no longer lock the player out of the menu either |
| Radial menu open | the opening stick picks; pointer left button picks by ray; centre press; Esc-bound inputs = back; bare hands as today | Its own internals (`xrradial.c`) are unchanged |
| Hand test (`handTestControllers`) | trigger / A / X next, B / Y back | unchanged |
| Menu button | always pause / XR menu | not in the table |

Left-handed switch (`setLeftHanded`) and MIX HANDS AND CONTROLLERS (`setMixHands`) need no change: the table is by role, and both already release everything and mask held controls. Mixing: each role uses the controller table while that hand holds a controller and the hands' table while it is bare (`handsOut.device[]`), as today.

## 4. The editor (one page for controllers and hands; replaces H7's separate HANDS page)

### 4.1 Where

XR settings menu > CONTROLS > new item **EDIT BINDINGS >** (below MIX HANDS AND CONTROLLERS), a sub-page `MENU_PAGE_BINDINGS` of `xr.c`'s menu (B / back returns to CONTROLS). The page is one content item drawn and hit-tested by a new `engine/src/SDL/xrbindpage.c` (the CONTROLS page already shows `xrctlpage.c` content this way), because a two-column table with a picker doesn't fit the menu's name + description items (`MAX_ITEMS` 24 in `xrmenu.c`). It is the opaque panel in front of the head (`PANEL_WIDTH` 760 px), so it stays in the middle of the view, clear of the edges, and is read at the menu's distance; text uses the menu font (`ghDefaultFont`), no parentheses (they render as a bar in the options font; keep the habit).

### 4.2 Layout

```
 +---------------------------------------------------------------------------+
 |  BINDINGS        [ CONTROLLERS ]  [ HANDS ]  [ MODIFIER DISC ]   UNDO  BACK |
 |---------------------------------------------------------------------------|
 |  RIGHT = POINTER  [glyph]          |  LEFT = MODIFIER  [glyph]             |
 |  TRIGGER      CLICK          lock  |  TRIGGER      HOLD CTRL: ATTACK       |
 |  GRIP         RIGHT CLICK          |  GRIP         HOLD SHIFT              |
 |  STICK        ROTATE CAMERA        |  STICK UP/DN  ZOOM                    |
 |  STICK PRESS  MOVE                 |  STICK L / R  PREV / NEXT FORMATION   |
 |  A            FOCUS                |  X + STICK L/R FOCUS BACK / FORWARD   |
 |  B            BACK / CANCEL        |  STICK TAP    SENSORS MANAGER         |
 |  ...          ...                  |  STICK HOLD   RADIAL MENU             |
 |---------------------------------------------------------------------------|
 |  picker / status line: "Point at a control to change it."                 |
 |                   RESET CONTROLLERS        RESET HANDS                    |
 +---------------------------------------------------------------------------+
```

- Columns by role with the side in the header, like the CONTROLLER help page (`xrctlpage.c` `drawController`); the header glyph is the controller drawing (`xrGlyphDrawSized`). Under each column a short "+ ADD" row offers the unbound inputs (tap variants, chords, flicks up / down), so the default view shows only the bound ones and fits.
- **Live test**: a control the player presses now (or a gesture recognized now) lights its row, the H0 readout idea of H7. Pressing a control is the fastest way to find its row.
- Fixed rows (pointer trigger, ray, menu button / menu gesture) are drawn grey with "FIXED".
- HANDS tab: the same two columns from `xr-hands.cfg` (the 14 inputs of `xrhands.c` `inputInfo` per role), text only for now (there are no hand drawings in `xrglyph.c` yet). MODIFIER DISC tab: the 8 `disc.modifiers.*` sectors on a disc diagram (the drawing code of `xrctlpage.c` `drawRingDiagram`). The page opens on the tab of what the pointer hand holds now (as CONTROLS > HELP does).

### 4.3 Flow

1. Point at a row, pull the trigger (or pinch): the row is selected and the lower area becomes the **picker**: the actions this input can take (section 1.2), grouped as in the radial menu: MOUSE BUTTONS, MODIFIERS (Shift, Ctrl, Alt, Ctrl+Alt, Ctrl+Shift, special ability), COMMANDS by group (selection and groups, camera and focus, formations, tactics, orders, game: pause, quick save / load, music), CAMERA, RADIAL MENU, NONE. Names are the menu labels (`xrcmdLabel`), plus "HOLD" for held keys. At most 12 entries a page; the category row and PREV / NEXT page buttons are ray targets, and the pointer stick up / down also scrolls (menu context, fixed).
2. Pick an action: it applies at once (written, re-read, held controls masked: the trigger that picked can't act in its new role). The status line says what changed: `A: FOCUS -> QUICK SAVE`.
3. **Conflicts and swaps**: if the action the input had (e.g. FOCUS) now has no input left on this device, the status line offers **SWAP**: "FOCUS has no button now. SWAP: put FOCUS on STICK PRESS?" (the input that held the newly picked action before, if any), and **UNDO**. Exclusive rules (section 2.3: `disc:commands` once, stick axis vs flicks) are resolved by the same prompt: picking an axis action on a stick with flicks asks "This replaces the flicks on this stick" with OK / CANCEL.
4. **Warnings, not blocks**: the page lists actions the tutorial and normal play need that are unbound on the device in use (Esc / back, focus, move, sensors manager, radial menu, Shift, Ctrl, Alt, special ability): "NOT BOUND: SENSORS MANAGER". The player may still leave it so.
5. RESET CONTROLLERS / RESET HANDS: two clicks within 3 s (as SKIP MISSION, `skipConfirmTicks`), rewrite that file's defaults; parameters of `xr-hands.cfg` are reset too.

### 4.4 A player who broke their mapping

- The menu button (or the left-hand menu gesture) always opens the XR menu, and the menu always picks with the trigger / index pinch and goes back with B/Y / thumb swipe back (section 3.3), so RESET is always three clicks away: CONTROLS > EDIT BINDINGS > RESET (x2).
- UNDO reverts the last change (one level per page visit is enough).
- Outside the headset: delete `xr-controllers.cfg` / `xr-hands.cfg` in `/sdcard/Android/data/me.bowie.kadeshxr/files/` (INSTALL.md gets one line).
- A file that can't be parsed at all (e.g. truncated) keeps the defaults for every line that failed, so the game stays playable.

## 5. Effects elsewhere

### 5.1 Help pages (`xrctlpage.c`)

The controller rows (`pointerRows`, `modifierRows`, static strings) become rows from the live table, as the HANDS page already is (`handRows` -> `xrHandsHelpRow`): `xrBindHelpRow(device, role, i, part, action)`, same upper-case texts, no parentheses. Combination rows are generated: two hold inputs on one controller whose keys combine to a named order (Ctrl+Shift FORCE ATTACK, Ctrl+Alt GUARD) give a "TRIGGER + GRIP" style row. The radial menu page's usage rows ("OPEN: HOLD > STICK PRESSED", "BACK: !") are built from where `disc:commands` and Esc are bound. The menu rows stay fixed. The XR menu's hint line (`xrMenuHint`) names only fixed controls, so it doesn't change.

### 5.2 Radial menu hints (`xrradial.c`)

"B: BACK / Y: CLOSE" (`xrradial.c`, hint at the centre) names the pointer's B / Y; it becomes the first input bound to Esc on the pointer device ("A: BACK" if the player moved Esc to A; "CENTRE: BACK" if nothing is bound). Its haptics go to `XR_HAND_MODIFIER` today; with `disc:commands` on the pointer stick they go to the hand that opened the menu.

### 5.3 Tutorial text, glyphs and voice

The tutorial's controller text (`Tutorial1.kas` under `HW_ENABLE_XR`) mixes tokens (`{A}{B}{X}{Y}{left}{right}`, `Tutor.c` `tutXrResolveText`) with plain words ("pull the trigger", "push the stick", "hold the grip"); the glyphs (`tutXrGlyphMap`) are by action but drawn as a highlighted part of a fixed controller (XRG_FOCUS = pointer A); 28 mouse/key voice lines are muted, the rest still talk about the default actions.

| Option | Effort | Result |
|---|---|---|
| **A. The tutorial uses the default bindings** while the tutorial mission runs (`tutorial` in `Globals.h`), with a one-time notice when it starts if the player has remapped ("The tutorial uses the default controls. Your bindings are back after it.") | small: `xrbind.c` selects the built-in default table while `tutorial` is set; the help pages show the defaults then too | Texts, glyphs and the remaining voice lines always match. The tutorial keeps teaching the layout the help pages and `Docs/controller-mapping.md` describe |
| B. Text and glyphs follow the bindings | large: every control word in `Tutorial1.kas` becomes an action token (`{focus}` -> "press A"), new per-part glyphs for any part / role (today there is no glyph for e.g. modifier Y), voice can't follow | Correct for remapped players; the lesson's wording gets generic |
| C. Nothing changes | none | A remapped player reads wrong instructions |

**Recommendation: A** (hands too: the tutorial would use the default `xr-hands.cfg` table, which is the only one its future hand wording, open in hand-gesture-design section 12, would describe). B can come later if players ask. Lesson 12 (radial menu practice) also needs the default `stick.hold`.

### 5.4 Haptics

Each controller event's pulse goes to the controller of the input that fired it, not to a fixed role: flicks (`FLICK_HAPTIC_MS/AMP`) to the stick's controller; radial pulses (`XRR_*`) to the hand that opened the menu. A command fired from a remapped button gets no new pulse (buttons have none today). Bare hands keep their sounds (`UI_Click` / `UI_ClickCancel`), already per binding.

## 6. Stages

Stages are numbered K0-K5 (K for key bindings), so they don't clash with stage C of the 3B render layer (`Docs/phase3b-plan.md`) or the H stages of the hands.

| Step | Content | Verification |
|---|---|---|
| K0 | Shared vocabulary: move `parseAction`, `keyNames`, `actionLabel`, `actionHelp` from `xrhands.c` into `xrbind.c`; `camera:orbit` as the canonical name, `camera:grab` alias; `none` | Mac + Android build; `xr-hands.cfg` loads with identical `hands: binding ...` log lines before / after (diff the logcat) |
| K1 | Table-driven controllers with built-in defaults identical to today (section 2.2), no file yet; contexts read raw controls (section 3.3, also fixing the hands' menu lock-out); `swallow*` -> `heldSinceSwitch`; `debug.hw.ctlbind 0` runs the old block | A Mac test program (`scripts/test-xrbind.sh`, compiles `xrbind.c` with stubs) feeds recorded control sequences (press, release, tap vs hold at 299 / 301 ms, flicks with and without X, zoom then flick within 300 ms) and checks keys / commands against the old block's output. Headset with XR Operator (`openxr_set_controller_input` per control, both handednesses): `HWInput` key and mouse events identical with `ctlbind` 0 and 1; the radial menu opens / runs / backs out; the tutorial lessons 1, 7, 9, 12 replayed |
| K2 | `xr-controllers.cfg`: write defaults, overrides, `none`, reload, logs, conflicts, `.bak`; old block removed | Mac: edited files (each invalid case of section 2.3) give the expected log lines. Headset: `adb push` a file with A = `cmd:quick_save`, B = `key:f`, grip = `key:esc`: the effects appear without a restart; a control held during the reload acts only after release |
| K3 | Editor page shared with hands (H7): `xrbindpage.c`, tabs, picker, swap, warnings, UNDO, RESET, live test; writer for both files | Mac preview of the page (as `HW_XR_FEPATCH=1` previews front-end patches: e.g. `HW_XR_BINDPAGE=1` draws it in a menu screen with mouse picking) for layout and text fit; headset: XR Operator ray + trigger through rebind / swap / reset / undo, `openxr_capture_composited_image` for readability, logcat `bindpage: ...` lines; with injected hands the same for the HANDS tab |
| K4 | Help pages and radial hints from the live tables; tutorial uses the defaults with the notice (5.3 A); haptics by source | Mac preview of the CONTROLLER page with an edited file; headset: tutorial started with a remapped file shows the notice and plays with the defaults (`debug.hw.autostart tutorial`, `tut_goto`), bindings back after leaving; options CONTROLLER page shows the remapped rows |
| K5 | Docs: `controller-mapping.md` (defaults + pointer to the file), `hand-gesture-design.md` H7 done, `INSTALL.md` reset line, CLAUDE.md | — |

K1 is the risky one (it touches every control) and brings nothing visible; it is worth doing alone and playing a session on it before K2.

## 7. Decisions (2026-12-17)

The maintainer accepted every recommendation below on 2026-12-17 (question 3 was presented as part of the design: the controller file holds overrides on the defaults). They are now the design; the alternatives are kept for reference.

1. **Pointer trigger fixed as the left button?** Recommendation: yes, for controllers; and for hands the menus read the raw index pinch (section 3.3). Otherwise a player can lose the ability to click RESET.
2. **Tutorial with a remapped player**: recommendation A (defaults during the tutorial, with a notice). B (text follows bindings) is a large rewrite of `Tutorial1.kas` and the glyphs, and the voice can't follow.
3. **File semantics**: recommendation: `xr-controllers.cfg` = overrides on defaults (`none` = unbound); move `xr-hands.cfg` to the same semantics at its next format bump. Alternative: keep the hands' "missing = unbound" for both, for one rule.
4. **Chords** (`stick.flick_left+primary`): recommendation: keep them, but only tap + one hold input of the same controller. They are needed to express today's X + flick, and they let a player keep that combination when moving Alt. Alternative: no chords; X + flick becomes "a flick while Alt is down from any source" (today's code), not editable.
5. **Invert / speed per axis** (camera orbit and zoom): recommendation: not in this round; if wanted, two toggles (INVERT ORBIT Y, INVERT ZOOM) on the CONTROLS page, not per binding.
6. **`disc:commands` only on a stick press** (section 2.4): recommendation: yes for now. Putting the radial menu on a button (e.g. Y) would need a ray-only pick mode.
7. **Where the editor lives**: recommendation: XR settings menu > CONTROLS > EDIT BINDINGS, one page with CONTROLLERS / HANDS / MODIFIER DISC tabs (this replaces H7's "HANDS page next to CONTROLS"). The options' CONTROLLER page stays read-only help (decision 7 of `controller-ui-plan.md` stands); it could get an "edit in the XR menu: hold MENU" hint line.
8. **Hand recognizer parameters in the editor** (`param.*` of `xr-hands.cfg`): recommendation: no; they stay file-only tuning. RESET HANDS resets them too.
9. **Per-profile sets** (several saved mappings, e.g. per player): recommendation: no; one table per device, the files can be copied by hand.
