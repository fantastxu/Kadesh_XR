# Controller controls, second edition: mapping changes, radial menu, controller versions of the tutorial and settings

> Version: 2026-12-10 · Status: **in progress** (R-0 to R-7, T-1 to T-5, S-1 to S-4 done, 2026-12-11; only L (open-source preparation, can be postponed) is left; T-3 waits for the maintainer to listen to it; at the end of the phase the maintainer reviews the tutorial once more) · Basis: `Docs/controller-mapping.md` (first-edition mapping), `Docs/input-controls.md` (list of mouse/keyboard actions), source code and the local game data (looked at read-only)

This document covers three things:
1. Remove the left stick left/right flick for switching formations (too easy to trigger by accident).
2. Add a radial menu for rare commands (groups 0–9, select all, tactical overlay, tactics, formations, quick save/load, etc.).
3. Assess whether the tutorial and the settings screens can be changed to controller instructions, and how to do it given that the project **may be open-sourced later but must never distribute the original assets**.

---

## 1. Current state

### 1.1 Current mapping (`engine/src/SDL/xr.c`'s `updateInput`, about lines 1870–2010)

Assigned by role: by default the right hand is the pointer hand and the left hand the modifier hand; swapped when the data directory contains `xr-left-handed`.

| Hand | Input | Action | Implementation |
|---|---|---|---|
| Pointer hand | Ray | Cursor / 3D picking | `updatePointer` |
| Pointer hand | Trigger | Left button (click, box select, double click) | `pushMouseButton(LEFT)` |
| Pointer hand | Grip | Right button (right-click menu; build −1) | `pushMouseButton(RIGHT)` |
| Pointer hand | Stick | Camera orbits the focus point | `camJoyRightAscension/Declination` |
| Pointer hand | Stick press | `M` move | `holdGameKey(K_M)` |
| Pointer hand | A | `F` focus | `holdGameKey(K_F)` |
| Pointer hand | B | `Esc` | `holdGameKey(K_ESC)` |
| Modifier hand | Grip (hold) | `Shift` | `holdGameKey(K_SHIFT)` |
| Modifier hand | Trigger (hold) | `Ctrl` | `holdGameKey(K_CTRL)` |
| Modifier hand | X (hold) | `Alt` | `holdGameKey(K_ALT)` |
| Modifier hand | Y (hold) | `Z` special ability | `holdGameKey(K_Z)` |
| Modifier hand | Stick up/down | Zoom | `camJoyZoom` |
| Modifier hand | **Stick left/right flick** | **`Tab` / `Shift+Tab` next/previous formation** | See 1.2 |
| Modifier hand | X + stick left/right flick | `Alt+←/→` focus back/forward | See 1.2 |
| Modifier hand | Stick press | `Space` sensors manager | `holdGameKey(K_SPACE)` |
| Left hand | Menu button ☰ | Short press `P` pause; long press 600 ms toggles the XR menu | `MENU_LONG_PRESS_MS` |

Unused physical inputs: on the pointer hand nothing is free apart from the stick's left/right; the modifier hand's stick left/right becomes free (after removing formations); none of the buttons' capacitive touch (A/B/X/Y, trigger, stick, thumb rest) is bound; **there is no haptic output** (`xr.c` has no haptic action). The interaction profile is `/interaction_profiles/oculus/touch_controller`, which supports `output/haptic` and the touch inputs above.

### 1.2 Left stick left/right flick switches formation

End of `xr.c` `updateInput` (about lines 1984–2010): fires once when `|m.stick.x| > 0.8` and it has been re-armed by returning to the centre (`flickArmed`, armed at `< 0.3`). With X (Alt) held it sends `Alt+←/→`; otherwise right sends `Tab`, left sends `Shift` (tap) + `Tab`. The trigger condition looks only at the horizontal magnitude, not the vertical: when pushing the stick to zoom, a slight thumb drift crosses 0.8, which is the cause of the accidental triggers.

### 1.3 Commands the first edition did not map

From the "not mapped in the first edition" section of `Docs/controller-mapping.md`, checked against section 6 of `Docs/input-controls.md`:

| Command | Key | In the right-click menu? |
|---|---|---|
| Groups: select / assign / add / focus | `0`–`9` / `Ctrl+n` / `Shift+n` / `Alt+n` (or n pressed twice) | No |
| Delete group | `` Ctrl+` `` | No |
| Select everything on screen | `E` | No |
| Focus on the mothership | `Home` | No |
| Tactical overlay | `CapsLock` | No |
| Tactics next/previous; evasive/neutral/aggressive | `]` `[`; `F2` `F3` `F4` | **Yes** (tactics submenu) |
| Formations Delta…Picket | `F5`–`F11` | **Yes** (formation submenu, see 2.2) |
| Quick save / load | `Shift+F6` / `Shift+F7` | No |
| Undo/cancel orders | `` ` `` | Yes (cancel orders) |
| Retire / scuttle / kamikaze / hyperspace jump | `I` / `S` / `K` / `J` | Retire, scuttle and jump yes; kamikaze no |
| Music previous / next track | `<` / `>` | No |
| Brightness | `Shift+[` / `Shift+]` | No (low value, not doing it) |
| Turbo | `\` | No |
| Dock `D`, harvest `H`, build `B`, research `R`, launch `L` | | Yes (right-click menu or taskbar) |

---

## 2. Controller mapping changes

### 2.1 Concrete changes

> **2026-12-10 the maintainer's decision: don't remove it for now, change the trigger conditions** (see 2.3). The "remove" plan below is kept as an alternative: if it still misfires or goes unused after playtesting, remove it when the radial menu goes live.

- Remove "modifier hand stick left/right flick → `Tab` / `Shift+Tab`".
- **Keep** "X + stick left/right flick → focus back/forward": X has to be held first, so no accidental triggers.
- Leave the modifier hand's stick left/right itself **empty** (recommended). Reasons:
  - This is exactly where the accidental triggers come from; putting any immediate command there repeats the same problem.
  - Once the radial menu is open, all stick directions are used by the menu to pick sectors (see 3.2), so there is no need to bind the horizontal axis separately.
  - If it's really wanted later, bind an action that is "side-effect free and undoable" (e.g. panning the focus horizontally), but only after playtesting.
- Also tighten zoom: while the radial menu is open, the modifier hand's stick no longer zooms.

**Dependency**: the last three steps of tutorial lesson 7 (`FormationXClaw`, `FormationClawWall`, `FormationWallSphere`, `Tutorial1.kas` lines 5171–5245) turn off the right-click menu (`TutDisableFlags("ContextFormX,ContextMenus")`) and leave only the `Formation` flag on. The script waits for the `Game_Formation_CLAW/WALL/SPHERE_FORMATION` messages (sent by `mainrgn.c`'s `mrSetTheFormation`), **with no restriction on the source**: `Tab` and `F8`–`F10` both work, the right-click menu doesn't. So removing Tab must go live **together with** the radial menu's formation items (tasks R-3/R-5), otherwise lesson 7 gets stuck.

### 2.3 Approach taken: tighten the left/right flick's trigger conditions (confirmed by the maintainer 2026-12-10)

Current state (end of `xr.c` `updateInput`, about line 1987): only `|stick.x| > 0.8` is checked, not the vertical; re-armed at `|x| < 0.3`. When pushing the stick diagonally to zoom, the horizontal component easily passes 0.8 and the formation switches by mistake. Change to requiring all of:
1. **Direction horizontal enough**: the push direction within ±25° of straight left/right (`|y| <= |x| * tan 25°`); diagonal pushes don't count.
2. **Pushed nearly to the end**: `|x| > 0.9`.
3. **Held 300 ms** before firing; a quick swipe doesn't count.
4. **Not right after zooming**: no horizontal response within 300 ms after the vertical axis left the dead zone (the thumb springing back at the end of a zoom).
5. One haptic pulse on firing (depends on R-1).
`X` (Alt) + left/right flick for focus back/forward uses the same direction and magnitude conditions, but without the 300 ms hold.

Benefits: small change (about 0.5 d), can go live on its own first; the last three steps of tutorial lesson 7 can still be done with it, so removing Tab no longer depends on the radial menu. New task **R-0** (see section 5).

### 2.2 Formations stay in the right-click menu: verified

- `mainrgn.c` `mrMenuItemByFormation[]` (about line 2828): the right-click menu's formation submenu has seven items, Delta, Broad, X, Claw, Wall, Sphere, Picket, with callbacks `mrDeltaFormation` … `mrCustomFormation` (lines 562–668), all going through `mrSetTheFormation`. The tactics submenu (evasive/neutral/aggressive) is there too.
- The first three steps of lesson 7 teach formations via the right-click menu anyway, which already works on the controller (right grip).

---

## 3. Radial menu design

### 3.1 Constraints

- The physical buttons are almost all taken, so the summoning method can only come from: the freed left stick left/right, a "long press" of some button, a combination, or capacitive touch.
- The modifier hand's trigger (Ctrl) and grip (Shift) can still be held while the thumb works the stick: the group "assign/add" can reuse them, exactly like the keyboard.
- Not too many immediate actions should move to "takes effect on release": that adds latency.
- No conflict with the controller-free design (`Docs/controller-free-input-design.md`): it plans a "unified command structure → game command entry point"; the radial menu's command layer (3.5) should be exactly that, and voice later reuses the same command table.

### 3.2 Summoning and operation: three options

| | Option A: long-press the left stick, pick with the left stick | Option B: open with a button, pick with the right hand's ray | Option C: long-press A, swipe the ray towards the item (marking menu) |
|---|---|---|---|
| Summon | Modifier hand stick pressed ≥ 300 ms | Menu button ☰ short press (pause moved into the menu) or long press of the left stick | Pointer hand A held ≥ 250 ms |
| Select | Push the modifier hand's stick towards a sector (8 sectors, dead zone 0.5, ±5° hysteresis at sector boundaries); ray hover can also highlight | Point the ray at a sector | The direction the ray moves from the press point picks the item (looking or not) |
| Confirm | Releasing the stick button runs the highlighted item (hold-release); if the stick is centred on release → the menu stays, use ray + trigger or push the stick again + press once more (toggle style) | Trigger | Release A |
| Cancel | Release at the centre (press B when the menu stays) | B / press ☰ again | Release at the centre |
| Where it appears | About 8 cm above the modifier hand's controller, following the hand, facing the head | In front of the head (like the XR menu) or at the ray's hit point | At the cursor (on the HUD plane) |
| One hand | Yes (left hand) | No (left opens, right picks) | Yes (right hand) |
| Existing function sacrificed | `Space` (sensors manager) becomes "sent on release of a short press", up to 300 ms more delay opening the map | If ☰ is used: pause moves into the menu, lesson 9's "press P to continue" needs new instructions | `F` focus becomes "sent on release of a short press", focusing gets slower; A is already a high-frequency button |
| Accidental triggers | Low: must press and hold; does not open if the stick is off centre at the moment of pressing (zooming) | Low | Medium: a brief pause of the hand while focusing opens the menu |
| Blind use / speed once practised | Good: builds "hold-push-release" muscle memory, about 0.5 s | Average: must look and move the ray | Good |
| Does the cursor leave the target | No: the right hand's ray stays on the ship | Yes | Yes (the ray swipes) |
| Works with group modifiers | Good: left index finger (Ctrl) / middle finger (Shift) can still press | Good | Poor: modifiers are on the left hand, needs both hands |
| Implementation effort | Medium | Small (the XR menu already exists) | Medium, and the A button's timing must be redone |

**Option A recommended**, with option B's ray selection as a fallback (two ways to pick in the same menu):
- One hand, eyes don't need to leave the battlefield, the right hand's ray keeps pointing at the target.
- Maps one to one onto keyboard group habits: the left hand pushes to "groups → 3" while holding the left trigger = `Ctrl+3` (assign), left grip = `Shift+3` (add).
- A 300 ms delay for the sensors manager is acceptable (opening/closing the map is not a time-critical action). Lesson 6's "press Space" only looks at the `KB_Sensors` message and is not affected.
- Risk: holding the stick pressed while pushing a direction feels different to different people (it's a common "sprint" posture in games, generally fine). If it feels awkward in playtesting, the fallback is "after the long press opens it you can let go, push the stick to pick, press the stick once more to confirm" (toggle style, already part of option A).

### 3.3 Menu contents

Main ring of 8 sectors (the stick's eight directions, fixed positions to help build memory). Items with ▸ are sub-rings: picking one replaces the main ring with the sub-ring, the centre shows the path, and B or one centre press of the stick goes back one level.

| Direction | Main ring item | Sub-ring / notes | Injection |
|---|---|---|---|
| Up | ▸ Groups | Ten sectors 0–9 (36°). No modifier = select; hold left trigger = assign (`Ctrl+n`); hold left grip = add (`Shift+n`); centre item "focus this group" = `Alt+n`. Sectors whose group exists are lit and show the ship count | Number key + the modifiers already held |
| Up right | Tactical overlay | Toggle, shows the current state | `CapsLock` (or the bound key, see 3.5) |
| Right | Select everything on screen | Selecting again = select none (the game's original behaviour) | `E` |
| Down right | ▸ Formations | 7 formations + "next formation" (= `Tab`, for lesson 7); current formation highlighted | `F5`–`F11` / `Tab` |
| Down | ▸ Tactics | Evasive / neutral / aggressive, the current one highlighted | `F2`–`F4` |
| Down left | ▸ Save | Game menu (added 2026-12-28), quick save / quick load (loading needs a second confirmation: pick again) | Direct calls to `gpQuickSave` / `gpQuickLoad` (see 3.5) |
| Left | Focus on the mothership | | `Home` |
| Up left | ▸ More | Cancel orders `` ` ``, retire `I`, scuttle `S` (the game has its own confirmation), kamikaze `K`, hyperspace jump `J`, next / previous music track, delete group | Keys |

- Unavailable items are greyed out but keep their position (e.g. with no ships selected, formations, tactics and scuttle are greyed out; in multiplayer, saving is greyed out). Availability is judged in the menu code from the game state; what can't be judged is sent anyway and the game ignores it itself (the tutorial's `tutEnable` flags are also checked by the game itself).
- A sub-ring has at most 10 items; anything beyond goes into "more".

### 3.4 Look and feedback

- **Drawing**: no art assets needed. Drawn in the UI pass with the game's own 2D primitives and font (like `xrmenu.c`: `primRectSolid2`, `fontPrint`; sectors with a `primCircleSolid2`-style sector or a triangle fan; `rlpart.c`'s `rlPartUIQuad` / immediate-mode recorder can already take the new render path): a translucent dark disc, orange border (the XR menu's colour scheme), sector text (English, the game font has no Chinese glyphs), highlighted sector filled blue, the centre shows the current path and a hint ("Release: select  B: back").
- **Where it goes**: the same way as subtitles (`subXrCaptionRects` → own quad layer, `xr.c` about line 1300): the UI pass draws the menu into a reserved rectangle of the window, `xr.c` copies that rectangle into its own swapchain and places it as a quad layer above the modifier hand's controller, following the controller position each frame and facing the head; those pixels on the HUD are cleared to transparent. Size about 18 cm in diameter. Option B's fallback picking uses the same layer: intersect the ray with this quad and convert to a sector.
- **Haptics**: add an OpenXR vibration output action (`XR_ACTION_TYPE_VIBRATION_OUTPUT`, bound to `/user/hand/{left,right}/output/haptic`, `xrApplyHapticFeedback`). Sector change: short pulse (about 10 ms, amplitude 0.25); run: about 30 ms, 0.6; release on a greyed item: two short pulses. XR Operator cannot verify haptics; the maintainer has to wear it and feel them.
- **Sound**: on running a command the game's existing UI sound `soundEvent(NULL, UI_Click)` can be used (played at runtime from the user's data, no distribution involved).

### 3.5 How commands get into the game

Two ways, chosen per command:

1. **Synthesized keys** (default): extend `xr.c`'s `GameKey` table (12 keys now): add `0`–`9`, `E`, `CapsLock`, `` ` ``, `[` `]`, `F2`–`F11`, `Home`, `I` `S` `K` `J`, `<` `>`, `Tab`. Benefits:
   - All the game's own rules apply as they are: tutorial flags, whether orders can be given while paused (`opPauseOrders`), multiplayer restrictions, `KB_*` tutorial messages.
   - Modifiers work naturally: group `Ctrl+n` is just the number key while the left trigger is held.
   - Note: the 19 rebindable commands (`KeyBindings.c`) must look up the currently bound key with `kbKeyBoundToCommand(kbXXX)` before sending, otherwise they break once the player rebinds keys in "key bindings". **The first edition's hard-coded `M` `F` `Z` `Space` `Tab` already have this problem** (see 4.3); fix them at the same time.
2. **Direct calls** (a few): with `Shift+F6/F7` for quick save/load, selected ships would also trigger the F6/F7 formations (`Docs/input-controls.md` 6.2), so `gpQuickSave()` / `gpQuickLoad()` are called directly. The call can't be made directly where `xr.c` reads the controllers (that's inside the render/frame loop); an `SDL_USEREVENT` queues it into the game's own event handling, so it runs on the main thread at the normal point.

Both go through a small command layer (`xrcmd`: command ID → injection method + availability check). Voice (section 3 "command structure" of `controller-free-input-design.md`) later reuses this table directly.

### 3.6 Relation to existing states

| State | Radial menu |
|---|---|
| XR menu open | Can't open |
| Game right-click menu / submenu open (`panelActive`) | Can't open (press B to close the menu first) |
| NIS cutscene, loading screen | Can't open (prevents synthesized keys from skipping cutscenes) |
| Build / research / launch / trading screens (full-screen screens without 3D) | Can't open |
| Text input (save name, chat) | Can't open |
| Sensors manager | Can; groups, select all, overlay, formations, tactics available (the game handles these keys in the map too) |
| Move mode (move disc) | Can; the left grip is then the height-adjusting Shift, so while the menu is open the modifier hand's grip/trigger act as modifiers only for the group sub-ring |
| Paused (P or XR menu pause) | Can; whether orders can be given is decided by the game's `opPauseOrders` |
| System menu takes focus (`sessionState != FOCUSED`) | Menu closes, `releaseAll` as before |

### 3.7 Left and right hands

The menu follows the "modifier hand": in left-handed mode it is on the right hand, using the right stick. In the implementation all inputs are taken by role (`modifierHand`), never hard-coded left/right.

---

## 4. Controller versions of the tutorial and settings

### 4.1 Where everything lives: summary table

| Content | Location | Nature | How to change |
|---|---|---|---|
| Tutorial text (129 display texts, 5 languages) | `LOCALIZATION` block of `engine/src/Missions/Tutorials/Tutorial1.kas`, compiled into the program by `kas2c` (`LSTRING_X[strCurLanguage]`) | **Source code** (part of Relic's source release, REULA) | Change the source: add controller English text we write ourselves |
| Tutorial flow, highlight pointers, which game message it waits for | Same `.kas` (`TutSetPointerTarget*`, `TutGameSentMessage`, `TutEnableFlags`) | Source code | Change the source (hardly needed, see 4.2) |
| Tutorial images (mouse/keyboard illustrations) | `feman/texdecorative/tut_*.lif` in `Homeworld.big`, 64×64 RGBA (`.LiF` header "Willy 7", version 0x104, 16432 bytes each); loaded by `Tutor.c` `tutInitialize` from `tutImageList[]` | **Original art assets** (user data) | Don't change the files: the XR build draws controller illustrations in code instead (4.4) |
| Tutorial voice | `HW_Comp.vce`, `SpeechEvent(TUT_xxx)`; the transcript of each line is in the comments of `engine/src/Game/SpeechEvent.h` (129 `TUT_` entries) | **Original recordings** (user data) | Can't be changed; we can only decide whether to play them (4.5) |
| General game strings (ship names, key names, key binding command names…) | `English.script` in `Homeworld.big` (`StringSupport.c` `strLoadLanguage`) | Original data | Basically no change needed; replace single entries at runtime if needed |
| Front-end screen layouts and static text (options, key bindings page, etc.) | `feman/*.fib` in `Homeworld.big` (e.g. `front_end.fib`, `in_game_esc_menu.fib`); static text is the atoms' `pData`, laid out by language in sequence | Original data | Change atoms at runtime (4.6), don't change the files |
| Fonts | `.hff`, in the `.big` | Original data | Used as is at runtime |
| Hints in campaign missions | Each `Mission*.kas` | Source code | Checked: no display text mentions mouse/keyboard (mission 1's tutorial hints are commented out), no change needed |

**File lookup order** (`File.c` `fileOpen`, about lines 1185–1210): first a loose file in the override path, then the `.big` files; among `.big` files `Update.big` takes precedence over `Homeworld.big` (`BigFile.c` `bigFilePrecedence[]`). In non-`_MACOSX` builds (including our Mac meson build and Android) the override path is the data directory itself (`utility.c` about line 3566), with file name case corrected by `fileNameCorrectCase`. In other words, **putting a loose file at the same path in the data directory replaces any file in the `.big`**, and so does `Update.big`. But both routes require us to distribute "replacement files"; this plan uses them only as a last resort, and only with things we made ourselves (4.7).

### 4.2 Tutorial item by item

Counts (script scan of `Tutorial1.kas`, only calls not commented out): 129 display texts, 52 of which mention specific mouse/keyboard actions; `TutShowImages` uses 31 image combinations and 23 mouse/keyboard images; 129 voice lines, of which, going by the transcripts in `SpeechEvent.h`, about 30 mention specific mouse/keyboard actions (and about 50 others only say things like "click Next").

Only a few words of the text are quoted for identification. "How to change": **text** = replace with controller text (source), **image** = replace with a controller illustration (drawn in code), **voice** = voice handled per the policy in 4.5, **flow** = the script logic has to change.

| Lesson | Step (`STATE` / text `LSTRING_`) | Original instruction (for identification) | Controller action | How to change |
|---|---|---|---|---|
| Intro | `IntroStart` / `Intro` | "left click on Next" | Trigger on Next | text ("click" can stay, "left button" becomes "trigger") |
| 1 Camera | `CameraMoveDescription` | Hold right button and drag to rotate | Right stick | text image voice |
| 1 | `CameraMove`, `CameraMoveUp/Down`, `CameraBackToMiddle` | Image only (right-drag direction) | Right stick direction | image |
| 1 | `CameraZoomDescription` | Drag with both buttons / mouse wheel | Left stick up/down | text image voice |
| 1 | `CameraZoomIn/Out`, `CameraPractice` | Image only | Left stick | image |
| 2 Building | `TaskbarBuildManagerButton`, `BuildManager*` (8 steps) | "left click" | Trigger | text (light edit) image |
| 2 | `BuildManagerClose` | Press [ESCAPE] or click close | B | text voice |
| 3 Selection | `SelectIntro`, `DeselectMothership`, `SelectOverlayClick` | Left click to select | Trigger | text (light edit) image |
| 3 | `BandboxMothership`, `SelectBandboxAll`, `SelectScouts` | Hold the mouse and drag a box | Hold trigger and sweep | text image voice |
| 3 | `FocusResCollect`, `CameraFocusAgain`, `SelectFocusScouts`, `ScoutsCenteredFocusIn` | Middle button or [F] | A | text image voice |
| 3 | `SelectResCollContextMenu`, `SelectResCollDescribeContextMenu` | Right-click menu | Right grip | text image voice |
| 4 Research | `TaskbarResearchManagerButton`, `ResearchManager*` | "left click" | Trigger | text (light edit) |
| 5 Moving | `MoveContextMenu`, `MoveSelectMove` | Right-click menu → move | Right grip | text image voice |
| 5 | `MoveHitM`, `MoveHitM2`, `MovePractice` | Press [M] | Right stick press | text image voice |
| 5 | `MoveUp`, `MoveUpRelease` | Hold [SHIFT] and drag the mouse | Hold left grip, ray up/down | text image voice |
| 6 Sensors | `SMPressSensors`, `SMExit` | Click the button / press [SPACE] | Left stick short press | text image voice |
| 6 | `SMMoveButton`, `SMFocus` | [M], middle button / [F] | Right stick press, A | text image voice |
| 7 Formations | `FormationIntro`, `FormationDelta`, `FormationDeltaBroad` | Right-click menu | Right grip | text image voice |
| 7 | `FormationXClaw`, `FormationClawWall`, `FormationWallSphere` | Press [TAB] | Radial menu → formations → next | text image voice; **flow**: verified that the script needs no change (it only waits for formation messages), but it depends on the radial menu |
| 7 | `FormationPractice` | Right-click menu / Tab | Right grip / radial menu | text image |
| 8 Combat | `AttackingMouseOver` | Left click an enemy ship | Trigger | text image voice |
| 8 | `BandboxAttack` / `AttackingBandbox` | Hold [CTRL] and drag a box | Hold left trigger + sweep with right trigger | text image voice |
| 9 Alt focus | `LessonTitleAltFocus`, `AltFocus`, `AltFocusBandbox` | [ALT] + click / drag a box | Hold X + trigger | text image voice |
| 9 | `PracticeAndUnPause` | Press [P] | Menu button short press | text voice |
| 10 Docking | `Docking`, `SelectDock` | Right-click menu | Right grip | text image voice |
| 11 Cancel | `CancelCommandContextMenu`, `CancelCommand`, `CancelCommandDescription` | Right-click menu | Right grip | text image voice |
| 12 Start of the practice (added for XR) | `LessonTitlePractice`, `QuickMenuOpen` … `QuickMenuNotes` (after `PracticeStart`, before `TutorialPractice`, while the enemies are still hidden) | Not in the original | Hold the modifier hand's stick to open, push to a sector and release or ray + trigger, B / centre press to go back and close | New steps (T-5) |

- The tutorial's **flow checks are all based on game messages** (`Game_ClickFocus,KB_Focus`, `CSM_Move,Game_Move`, etc., about 30 kinds), not on specific keys, so the key/mouse events the controllers synthesize already pass (in the first edition the maintainer finished it with controllers). The only one affected by the mapping change is lesson 7's Tab (2.1).
- The pointers (`TutSetPointerTargetXYBottomRight("ThePointer", ...)` etc.) point at the bottom-right image area and UI elements; after replacing the images their positions are unchanged, no change needed.

### 4.3 Settings screens

| Screen | Current state | Problem | Suggestion |
|---|---|---|---|
| Options → key bindings (Keyboard page of `front_end.fib`, `in_game_esc_menu.fib`: binding list, "LIST KEY POOL", "PRESS THE KEY", restore defaults; code `KeyBindings.c` `kbListWindowCB` etc.) | Can be opened in the headset, but rebinding needs a physical keyboard | Rebinding breaks the fixed keys the controllers synthesize (`M` `F` `Z` `Space` `Tab` are hard-coded now) | 1) inject using the current binding (3.5), 2) in the XR build turn this page into a read-only "CONTROLLER" page: draw the controller mapping table (incl. the radial menu) with our own code, and rename the entry button's text at runtime |
| Options → gameplay → MOUSE SENSITIVITY (`opMouseSens` → `cameraSensitivitySet`) | Affects the sensitivity of mouse-drag camera turning, the wheel and `+`/`-` zoom | Controller camera turning goes through `camJoy*` and was originally **not affected by it** (found in S-3) | S-3 first hid it in the XR build; 2026-12-11 changed to show it, renamed CAMERA SENSITIVITY, stick camera turn / zoom speed multiplied by it (`ff1f0c15`) |
| Options → video (resolution etc.) | On Android the resolution is forced to 1280x960 | Unrelated to controllers, but the options have no effect | Out of scope for this plan; noted for later |
| XR menu (`xrmenu.c`) | World scale, eye resolution, cheats, etc. | No instructions; left-handed only via a file | Add a CONTROLS page (mapping quick reference) and a LEFT-HANDED switch (the in-game left-handed option from the "Not yet" list) |

### 4.4 Tutorial images: controller illustrations drawn in code

> **2026-12-10 final direction (the maintainer approved the v4 preview)**: not a simplified controller made of geometric primitives (the v1 preview was too crude), but **vector drawings (SVG) we draw ourselves**, shaped after the real proportions of the Quest 3 Touch Plus (photos used only as a proportion reference, no tracing, no official Meta material): a front view for the stick and A/B/X/Y, an inner side view for the trigger (the hook below the head's outer ring) and the grip (the wide panel on the inside of the controller); the part to press in orange `#FF9A1F` with a glow, arrows orange with a dark outline, L/R corner labels. At game load nanosvg (zlib licence, `nanosvg.h` + `nanosvgrast.h`) rasterizes them into textures, drawn through the existing 2D path; base and highlight in two layers, the highlight blinking with `tutPulse`; the glow is a small blur of the highlight layer's alpha in C (nanosvg doesn't support filters); labels drawn with the game font. The image area grows from 64×64 to **128×128** (the UI layer is about 16 pixels/degree, 128 px about 8°).
> Licensing research: Meta's "Meta Quest Hardware Art" (Art Attribution License 1.0) only allows referring to the product in a work; modification and redistribution in a public source repository are not licensed; the controller models shipped with the SDK (Meta Platform Technologies SDK License) forbid modification and open-source release; fetching the model at runtime via `XR_FB_render_model` is the cleanest licence-wise but needs glTF/KTX2 loading and offscreen rendering, and only Meta's runtime has it. So self-drawn vector images were chosen.
> Previews and SVG drafts (backup outside the repo): `~/.local/share/homeworld-xr-glyph-drafts/` (`contact-sheet-v4.png`, `svg3/`, generator `gen3.py`), to be tidied into the repo during implementation. To do: make the front-view controller the same slim shape as the side view. Effort about 3–5 days (bringing in nanosvg and textures 0.5–1 d, wiring into the tutorial 1–2 d, completing the other tutorial images 1–2 d), replacing the T-2 estimate below.

- `Tutor.c` `tutDrawImageFunction` (about line 1775) draws a 64×64 cell for each image with `trRGBTextureMakeCurrent` + `primRectSolidTextured2`. The XR build adds a table "original image name → controller illustration description"; matching cells are drawn in code instead: a simplified controller outline (rounded rectangle + round stick + button dots), the part to press highlighted orange, direction arrows, a left/right hand marker, plus a letter label ("A", "GRIP", "TRIG", "L-STICK"). Matching images then don't need to be loaded in `tutInitialize` either.
- Mapping (with the pointer hand = right hand):

| Original image | Illustration |
|---|---|
| `Tut_Mouse_ButtonR_Move*` | Right stick + matching direction arrow |
| `Tut_Mouse_ButtonLR_Move*`, `Tut_Mouse_Middle_Roll*` | Left stick up/down |
| `Tut_Mouse_ButtonL` | Right trigger |
| `Tut_Mouse_Lbandbox` | Right trigger + sweep arrow |
| `Tut_Mouse_ButtonM`, `Tut_Key_F` | A (drawn once when both appear together) |
| `Tut_Rightclick` | Right grip |
| `Tut_Key_M` | Right stick press |
| `Tut_Key_Shift` / `Tut_Key_Ctrl` / `Tut_Key_Alt` / `Tut_Key_Space` | Left grip / left trigger / X / left stick press |
| `Tut_Key_Tab` | Radial menu icon (left stick held + down-right direction) |
| `Tut_Mouse_ButtonR` | Depends on the step it appears in (in `MoveUpRelease` it actually means "release the left grip") |

- Left-handed mirroring (refined 2026-12-11): not a left/right flip of the image, but drawing the other controller by role: the pointer hand's A/B become X/Y, the L/R corner labels swap, the side view's orientation swaps. The menu button is a physical position (left controller only) and doesn't change with handedness. Tutorial images, S-2's CONTROLLER page and S-4's CONTROLS page use the same drawing and the same rules. S-4's switch can be flipped in the game at any time, so both sets of textures are rasterized at load and picked by the current setting when drawing, no restart needed. `Tut_Next_*`, `Tut_previous_*` and similar button images are language-dependent "NEXT" text images and keep using the originals from the user's data.
- **Illustration position (2026-12-11, the maintainer's request)**: the original layout has the text box at the top left and the image strip at the bottom right; in the headset the two can't both be seen clearly at once. The XR build (and the Mac `HW_XR_GLYPHS` preview) puts the image strip right below the text box (below the Restart Lesson / Next button row, 6 px gap), left-aligned with the text box; repositioned every frame from the text box's actual height and whether the buttons are shown (`Tutor.c` `tutImageStripPlace`). Exceptions: when the build (research, launch) manager is open, below the text box are the ship list and the totals bar, so the image strip goes into the empty margin left of the 640×480 manager, aligned with the top of the text box; when the sensors manager is open, the text box is above the middle of the map, so the image strip goes to the right of the text box (the middle of the map usually holds the fleet; keep it clear). The two pointer lines in the script that point at the bottom-right image area (lesson 1 `CameraMoveDescription`, `CameraZoomDescription`, `TutSetPointerTargetXYBottomRight`) are removed in illustration mode (pointing from the text to the image right next to it is just noise); pointer lines to real UI (taskbar buttons, manager buttons, info panel, ships) stay; when the image strip is below the text box, pointer lines start from the outer frame of "text box + image strip" and don't cross the illustrations. The flat version stays as it was (bottom right).
- **Connecting words (2026-12-11, the maintainer's decision, replacing the earlier "+"/"/" symbols)**: English connecting words are drawn between illustrations, bold vector letters (orange `#FF9A1F`, dark outline, the same colours as the earlier symbols and arrows, letter height about 25 px, larger than and a different colour from the white labels under the images, vertically centred between the two images, `xrglyph.c` `xrGlyphDrawSeparator`): **AND** both controls used together (hold left trigger AND drag a box with the right trigger; hold X AND click), **OR** either one (press the right stick OR Move in the grip menu; click Close OR press B), **THEN** in sequence (`SelectFocusPractice`: CLICK OR HOLD+DRAG THEN PRESS); a single image, or independent controls listed side by side (rotate and zoom each practised separately), get no word, just the normal gap. The gap width follows the word (`xrGlyphSeparatorWidth`: OR 59 px, AND 79 px, THEN 94 px, no word 10 px). Specified as data: the `tutXrSeparators` table in `Tutor.c`, keyed by the image list exactly as given to `TutShowImages` in the script (case-insensitive), the value one character per gap (`&` AND, `|` OR, `>` THEN, space none); lists not in the table get no words. Order: the image strip is normally sorted by controller (the left controller's images on the left), so a list without THEN that has both controllers can only use one kind of connecting word throughout (swapping the order doesn't change the meaning of AND/OR); lists with THEN are drawn in script order, not re-sorted by controller, so in left-handed mode the sequence doesn't get reversed either. When the empty margin left of the build manager can't fit "images + gaps" (less than 12 px too wide), the strip is placed against the left edge of the screen, not moved back below the text box where it would cover the ship list.
- Why not make `.lif` images: drawing in code needs no asset files, no asset licence decisions, and follows handedness and future mapping changes automatically. A 64×64 cell is small in the headset anyway (this is a chance to enlarge the image area to 96×96; just change the `tutImageAtom` size in code).

### 4.5 Voice

The recordings can't be changed, and lines contain things like "hold the right mouse button" (the comments in `SpeechEvent.h` can be checked line by line). Options:

| Option | How | Pros | Cons |
|---|---|---|---|
| a. Play everything | No change; the screen shows controller text | Zero effort, keeps the original voice acting's atmosphere | About 30 lines contradict the screen text; new players get confused |
| b. Mute lines with mouse/keyboard instructions | A table of `TUT_` numbers in the XR build (about 30 entries); when `SpeechEvent` hits one it isn't played | No contradiction; flow unaffected (the tutorial doesn't wait for speech to finish, only for "Next" or game messages; the script has no condition waiting on speech) | Those steps have no voice |
| c. b + system TTS reading our text | Android `TextToSpeech` (the device's own engine, reading English we wrote) | Every step has sound, no recordings distributed | Machine voice differs a lot from the original voice acting; needs JNI; offline voice packs depend on the device |
| d. Record our own | Get someone to record about 30 lines | Best | Costs money, needs a licence agreement |

**Suggestion: b**, do it first; c as an optional follow-up, decided after the maintainer listens. Decide "which lines to mute" by filtering the `SpeechEvent.h` comments: lines that only say "click Next" stay (the trigger is the "click"); lines mentioning the right/middle button, wheel, dragging the mouse or specific keys are muted.

### 4.6 Front-end screen text: replaced at runtime

- After a `.fib` is read in (`FEFlow.c` `feScreensLoad`, about line 1865), a static text atom's `pData` points at strings laid out by language (`FEFlow.c` about line 695 skips ahead by `strCurLanguage`). After loading, the XR build finds the atom by "screen name + atom name / original English text" and points `pData` at our own string (all 5 language slots filled with our English); callbacks and layout are untouched.
- Where needed an atom can be hidden or a button's callback replaced with ours (key bindings page → CONTROLLER page).
- Only data in memory is changed; no `.fib` is generated or distributed.
- **Implementation (S-1, 2026-12-11)**: `engine/src/SDL/xrfepatch.c` (table `xrfePatches[]`: file name + screen name + atom name or original English text + operation `XRFE_Text` / `XRFE_Hide` / `XRFE_Function`). Static text atoms have no names in the `.fib`, so they can only be matched by the original English text (case-insensitive, leading/trailing spaces stripped, `&` counted as is: it marks the hotkey letter, and the font code draws the next letter highlighted); buttons, sliders and lists have names. A button's text is another static text atom laid over the button; the two are not linked in the data. Hide = `FAF_Hidden | FAF_Disabled` (a button with only Hidden set is not drawn but can still be clicked). Callback replacement: `feButtonProcess` checks the override table at its start (`xrfePatchButton`), the name stays, `xrfeFollowLink` can follow the original link; `feScreensDelete` clears the overrides that point into that file. Every hit and every miss is logged (`xrfepatch: ...`, a miss is `NOT FOUND`). Only active in the XR build; the Mac previews it with `HW_XR_FEPATCH=1`. Debugging: `HW_FE_DUMP=1` / `debug.hw.fedump 1` logs every loaded screen, link and atom (type, name, flags, position, English text); xrcmd `fe_click <atom name>` clicks a button on the current screen through the mouse click path.
- **Screens and atom names found** (current data, `HW_FE_DUMP`):
  - Key bindings entries: the options tab buttons `Audio_Options-TO-Keyboard`, `Video_Options-TO-Keyboard`, `Gameplay_Options-TO-Keyboard` in `Front_end.fib` (linking to screen `Keyboard`), with the static text `&KEY BINDINGS` (one each on the four screens `Audio_Options`, `Video_Options`, `Gameplay_Options`, `Keyboard`; the `Keyboard` screen's own tab button has no name). `In_game_ESC_menu.fib`'s `Game_options` screen: button `Game_options-TO-Keys` (linking to screen `Keys`), text `&KEY BINDINGS`.
  - The key bindings page itself: `Keyboard` (main menu) / `Keys` (in game): title static text `KEY BINDINGS`, list `OP_KeyBindingsList`, button `OP_KeyResetToDefault`, `Keyboard-TO-List_Mappable_Keys` / `Keys-TO-In_Game_Key_Pool` (text `&LIST KEY POOL`), OK/cancel `OP_Options_Accept`/`OP_Options_Cancel` (in game `OP_InGameOptions_Accept`/`_Cancel`); secondary screens `Press_Key`, `List_Mappable_Keys`/`In_Game_Key_Pool`, `Invalid_Key`/`In_Game_Invalid_Key`.
  - Mouse sensitivity: slider `OP_Mouse_Sensitivity` (HorizSlider) in `Gameplay_Options` (main menu) and `Gameplay` (in game), texts `MOUSE SENSITIVITY`, `LO`, `HI`; `Gameplay_Options` also has an unnamed frame (a decorative atom at the same position below the slider).
  - Entering options: `OP_Options_Start` on the main menu `Main_game_screen`; `OP_InGameOptions_Start` in the in-game Esc menu (in the tutorial `In_game_esc_menu_tutorial`).
- S-2 (2026-12-11): `Keyboard`/`Keys`'s title `KEY BINDINGS` → `CONTROLLER`, `OP_KeyBindingsList` → user region `XR_ControllerPage` (`XRFE_Region`, coordinates are the original 640×480 layout's), `&RESET TO DEFAULT`/`&LIST KEY POOL` → `CONTROLLERS`/`RADIAL MENU`, the matching buttons' callbacks replaced by page switching.
- Existing patches (S-1): the 5 `&KEY BINDINGS` above → `CONTROLLER` (without `&`, hotkey K unchanged), the 4 entry buttons' callbacks replaced by `xrfeControllerEntry` (for now still opening the key bindings page via the original link). S-2 changes `xrfeControllerEntry` to open our drawn page (the page title `KEY BINDINGS` is not changed yet); S-3 adds a rename of `MOUSE SENSITIVITY` to the table, or `XRFE_Hide` on `OP_Mouse_Sensitivity` + the three texts.

### 4.7 Asset policy given open-sourcing

**First, what "open source" can mean here** (not legal advice; have someone knowledgeable look before publishing):
- `engine/COPYING`: the whole project is bound by the REULA. Section 2 of `COPYING.REULA`: use, modification and distribution only for non-commercial purposes; distribution is to "registered members of the Relic Developers Network" (that network disappeared long ago); rights to modified software belong to Relic. The community (GoK, TenhauserGate on GitLab) publishes its source openly, but strictly speaking this is not open source in the OSI sense; it is "publicly viewable, non-commercial" source, with some uncertainty.
- The **files we wrote ourselves** (`xr.c`, `xrmenu.c`, `rlayer.c`, etc., and in future the radial menu and illustration code) can be separately declared MIT (as TenhauserGate does with its list in `COPYING.MIT`), but distributed together with the REULA code the whole is still bound by the REULA.
- The tutorial text was always in the `.kas` source, part of the source Relic released; the new text we write is our own work and goes with the source.
- "Homeworld" is a trademark (`implementation-plan.md` 11.3); don't use it in the project's public name. The controller illustrations must not copy Meta's official controller images or logos; draw generic illustrations.

**What we distribute**:
1. Source code (incl. the modified `.kas` and new code).
2. Things we made ourselves: text and illustrations in code (this plan uses only this kind). If bitmaps/audio are really needed later, put them in `android/apk/app/src/main/assets/xr/`, packaged with the APK, with their own `LICENSE` (CC0 or CC-BY-4.0 suggested), and a file header saying "original work, no original assets used as reference".

**Never distributed**: `.big`, `.vce`, `.wxd`, and anything taken from them, modified from them or traced from them (including `.lif` with changed pixels, `.fib`/`.script` with changed text, recording snippets). Add a check script to the repo: before committing, scan for `*.big *.lif *.fib *.vce *.wxd *.script` and the `Willy 7`/`RBF1.23` file headers.

**How it combines at runtime**:
- The user's own game data (pushed by `scripts/push-gamedata.sh` to `/sdcard/Android/data/<APP_ID>/files`) provides the original fonts, screens, voice and images.
- All our changes are in the program: controller tutorial text (compiled in), illustrations (drawn in code), screen text patches (atoms changed at runtime), the voice mute table (code). When the APK carries assets they are read from the APK's assets (`SDL_RWFromFile` can read Android assets); **no files are written into the user's data directory**, and no `Update.big` or loose file overrides are needed.
- Someone with only their own copy of the game: build the APK from source (or take our APK), push their own data, and it works; no extra asset pack needed.

### 4.8 Risks

- Changing the tutorial text in the source conflicts with upstream (TenhauserGate)'s `Tutorial1.kas`; wrapping new text in `#ifdef HW_ENABLE_XR` without deleting the original keeps the conflict surface smallest. Note that the `.kas` preprocessing command (`tutorial_pp_command` in `engine/src/Missions/Tutorials/meson.build`) currently has no project macros; `-DHW_ENABLE_XR` must be added for the XR build.
- The controller text is English only. Other languages keep the original text (mouse/keyboard instructions) when selected; this has to be accepted. The game font has no Chinese glyphs; a Chinese tutorial would need its own font, not in this plan.
- Selecting voice lines to mute relies on the transcripts in the `SpeechEvent.h` comments; comments and actual recordings may differ (not checked by listening line by line).
- "Publishing" under the REULA itself carries legal uncertainty (see above).

---

## 5. Implementation plan

Same approach as `phase4b-plan.md`: do the items in numbered order; when done, tick it, write the date and commit hash, and record it in the dev log. After each item the game must still be able to complete the tutorial.

"Code" = code changes only; "assets" = new original assets have to be made (none by default in this plan). Verification tools: XR Operator can inject `ThumbstickClick`, `Thumbstick` X/Y, trigger, grip, A/B/X/Y, the menu button and ray poses; `openxr_capture_composited_image` to see the image; the `HWXR`/`HWInput` logs show the injected events. Haptics and feel can only be verified by the maintainer wearing the headset.

### R: mapping changes + radial menu

- [x] **R-0 Tighten the left stick left/right flick's trigger conditions** (code, 0.5 d, can go live on its own first): change `xr.c` per items 1–4 of 2.3, with the parameters as constants; hook up haptics after R-1. Verification: XR Operator injects diagonal pushes (e.g. x 0.85, y 0.6) and quick swipes that don't fire, and a horizontal push to the end held 300 ms fires once; no horizontal firing within 300 ms after a vertical push; check `Tab` in the `HWInput` log; the maintainer wears it and tries whether zooming still misfires. **Needs the maintainer to try the feel**. ✅ 2026-12-10 `1c87cea1`: verified with XR Operator and a host simulation (XR Operator can only inject one stick axis at a time, so diagonals were verified with the host simulation). The maintainer tried it 2026-12-10: the feel is fine, keep it like this for now, parameters may be tuned later as needed.
- [x] **R-1 Haptic output** (code, 2 h): add an `XR_ACTION_TYPE_VIBRATION_OUTPUT` action with bindings on both hands and a small `xrHaptic(hand, ms, amplitude)` function. Verification: `xrApplyHapticFeedback` returns success in the log; the maintainer wears it and tries once. ✅ 2026-12-10 `b85a7573`: when the left stick left/right flick (Tab / Shift+Tab / Alt+arrow) fires, the modifier hand pulses 15 ms, amplitude 0.3 (`FLICK_HAPTIC_*`); headset log `haptic: left hand 15 ms 0.30 -> 0` (XR_SUCCESS). The maintainer tried it 2026-12-10: the haptics feel fine.
- [x] **R-2 Command layer `xrcmd`** (code, 0.5 d): command table (ID, injection method, availability check), extend `GameKey` (numbers, F2–F11, `E`, `CapsLock`, etc.), rebindable commands sent per `kbKeyBoundToCommand` (also fixing the first edition's hard-coded `M` `F` `Z` `Space`), quick save/load into the main thread via `SDL_USEREVENT`. Verification: on the Mac each command can be fired with a debug switch to see its effect (the Mac also builds `xrcmd`, no OpenXR dependency); in the headset check the `HWInput` log. ✅ 2026-12-10 `b85a7573`: `engine/src/SDL/xrcmd.c/.h`, 44 commands; key injection moved from `xr.c` into `xrcmd`, rebindable commands sent with the current binding; quick save/load called directly; debug trigger via the `<HW_Data>/xrcmd` file / `debug.hw.xrcmd`. Verified command by command on the Mac and in the headset (mission 16); rebinding verified on both (see the 2026-12-10 dev log).
- [x] **R-3 Radial menu input state machine** (code, 1 d, depends on R-2): long-press the left stick 300 ms to open (not opening if the stick is off centre at the moment of pressing), `Space` becomes sent on release of a short press; 8/10-sector selection + hysteresis; hold-release runs / release at the centre switches to toggle style; sub-rings, B back; the modifier hand's stick doesn't zoom while the menu is open; the disabled states of 3.6; (the left stick left/right flick's Tab stays per 2.3; decide after playtesting whether to remove it). Verification: XR Operator injects `ThumbstickClick` held + `Thumbstick` direction + release, check the injected keys in the log; lesson 6's "press Space" still passes. ✅ 2026-12-11 `0077aaff`: state machine in `engine/src/SDL/xrradial.c/.h`, hold 300 ms to open, short press sends Space on release, hold-push-release / toggle style / ray fallback, B and centre to go back. Verified in the headset with XR Operator + `debug.hw.xrstick` (see the 2026-12-11 dev log). Also opens in the sensors manager. The maintainer's feel test pending. Fix (2026-12-11, the maintainer's playtest feedback): the stick still pushed when the menu closed leaked into zoom; now after closing there is no zoom/left-right flick until the stick returns to the centre dead zone (`xrradial.c` `stickLatched`).
- [x] **R-4 Radial menu drawing and layer** (code, 1–1.5 d, depends on R-3): drawn in the UI pass (primitives + font, on the new render path), the reserved rectangle copied to its own quad layer, hung above the modifier hand's controller facing the head; ray–quad intersection for fallback selection; haptic feedback hooked to R-1. Verification: `openxr_capture_composited_image` screenshots; `perf gl4es` still 0; no frame rate drop (around 72 fps with the menu open in mission 16). ✅ 2026-12-11 `bd6542e9`: after the UI pass is copied to the HUD, drawn in the window's top-left 400×400 (2D primitives + font, through the render layer queue), copied into its own swapchain, a 20 cm quad hung 11 cm above the modifier hand facing the head; ray intersection hover + trigger. 72 fps with the menu open in the mission 16 battle, `perf gl4es` 0. Verified by screenshot. The maintainer's feel test pending. Fix (2026-12-11, the maintainer's playtest feedback): the ray went through the menu; now when the ray hits the disc the laser stops at the hit point (`xrPointerMenuHit` → `render.c` `rndXrPointerDraw`), and the hit point is drawn as a cyan dot with a white core (replacing the old white dot). Fixed again (2026-12-11 `bd909f54`, the maintainer reported the ray still logically went through): while the ray is on the disc the game gets no pointer at all (`xrPointerBlocked`) — no hover (target boxes, ship names, the sensors manager's blobs/points), the grip is not a right button, the move destination doesn't follow, the cursor stays at the 3D parking point; a trigger/grip drag that was already the game's at the press stays the game's until release. While the XR settings menu is open the game gets no hover either (it used to leak).
- [x] **R-5 Menu contents** (code, 1 d, depends on R-4): the main ring and sub-rings of 3.3, greying rules, used group sectors lit + ship count, current formation/tactics items, second confirmation for loading. Verification: complete the last three steps of tutorial lesson 7 with "formations → next"; in mission 16 (`Warp.script`) try group assign/select/add/focus, select all, overlay, quick save/load once each. ✅ 2026-12-11 `d48d5b6b`: the main ring and sub-rings of 3.3 all wired to `xrcmd`, greying, groups lit + ship count, current formation/tactics, overlay ON/OFF, loading picked twice. Verified item by item in mission 16; tutorial lesson 7 not run in the headset (the Tab that "NEXT" sends is exactly the same as the left/right flick, so it is inferred to pass). The maintainer's feel test pending.
- [x] **R-6 Handedness and docs** (code, 0.5 d): in left-handed mode the menu follows to the right hand; update `Docs/controller-mapping.md` (second-edition mapping table) and the `CLAUDE.md` status. ✅ 2026-12-11 `04ed8e58`: the menu following to the right hand in left-handed mode was already implemented by role (`modifierHand`) in R-3 and verified in the headset (`xr-left-handed`: menu on the right hand, opened with the right stick, picked with the left ray). `controller-mapping.md` rewritten from the code as the second edition (mapping tables for both hands by role, menu button, the radial menu's opening/selecting/back and each sector's contents, greying rules, haptics overview, changes from the first edition, tutorial coverage, history of decisions); `CLAUDE.md` status changed to tried by the maintainer, parameters unchanged.
- [x] **R-7 The maintainer playtests** (tried by the maintainer 2026-12-11: the feel is fine, parameters unchanged) (maintainer about 1 h): feel (holding the stick pressed while pushing), sector size, menu position, haptic strength; tune parameters from the feedback. **Needs the maintainer**.

Subtotal about 4.5–5 days + the maintainer's playtest.

### T: controller version of the tutorial

- [x] **T-1 Controller tutorial text** (code, 1 d): `tutorial_pp_command` gets `-DHW_ENABLE_XR` for the XR build; for the about 52 entries marked "text" in the 4.2 table, write our own English (wrapped in `#ifdef`, replacing only the English entry, other languages keep the original). The text is written by role and the code swaps "right"/"left" in left-handed mode (or the text says only "pointer hand"/"other hand", **to be decided**). Verification: the Mac build unchanged (`/debugScreenshots`); look at the text lesson by lesson in the headset (XR Operator screenshots). ✅ 2026-12-11 `3cff59f6`: 56 English texts changed to controller wording, the `{right}{left}{A}{B}{X}{Y}` tokens resolved by `tutXrResolveText`, swapped for left-handed. Headset verification: every step with changed text in lessons 1–11 screenshotted one by one (lessons 1, 2, 4 played for real, the rest jumped to with the debug command `tut_goto`); all text boxes fit, nothing truncated, in the build/research managers the text box doesn't cover the list and buttons; in left-handed mode hands and face buttons swap correctly (incl. "press Y"). Only the `DeselectMothership` step wasn't captured in the headset (the script skips it immediately when the mothership isn't selected; checked on the Mac).
- [x] **T-2 Controller illustrations** (code, 1–1.5 d, can run in parallel with T-1): the mapping table and drawing of 4.4; enlarge the image area to 96×96 (**to be decided**); left-handed mirroring. Verification: check the screenshots image by image; `tutInitialize` no longer loads the replaced images. ✅ 2026-12-11 `44429590`, headset fixes `c913f3cf`, `b99ccf25`: 128 px illustrations at the HUD's bottom right, within view in the wide-view screenshot, labels clear; face button letters about 7 px, readable but small (the button to press is itself highlighted orange and the text names the button, so not changed). Found in the headset and fixed: labels of two adjacent cells ran together into one sentence (now centred in their own cell); when the right controller's image came before the left one, the two L/R corner labels crowded in the middle (now the left controller's images are always on the left); in left-handed mode the formation double arrow covered the B button (arrow made smaller on the right controller); the sensors manager's "press the right stick" step had no image (the XR build shows the move image). Left-handed images and the radial menu centre's "Y: CLOSE" verified in the headset.
- [x] **T-3 Voice policy** (code, 0.5 d; decided by the maintainer 2026-12-11: all 28 lines that mention mouse/keyboard actions muted; cloning the original voice not done because of licensing; new voice-over maybe later. Precondition: every muted step must have controller text and an illustration, checked one by one): build the mute table per 4.5 b, each entry with a comment giving the reason. Verification: the log prints the skipped `TUT_` numbers; the maintainer listens to the first three lessons. ✅ 2026-12-11 `fa1ec5ff` (**the maintainer listening to the first three lessons is still pending**): all 28 lines printed `tutorial voice muted` in the headset log (202, 207, 228, 233, 240, 242, 244–246, 251, 270, 274, 277, 278, 290, 293, 296, 298, 300–302, 309, 311–314, 320, 325), other voice lines play as usual; lesson 1 played for real through two muted steps (202, 207), the flow doesn't get stuck; the muted steps of lessons 3 and 7 display correctly and advance on their conditions. Muted steps without illustrations: `BuildManagerClose` (a pointer line points at Close, the text says B), `PracticeAndUnPause` (menu button); the illustrations have no B button or menu button, later. (Added 2026-12-11: the illustrations gained the B button `XRG_BACK` and the menu button `XRG_MENU`; these two steps and `LessonTitleAltFocus` show illustrations in the XR build; all 28 muted lines have text + an illustration; the check table is in that day's devlog.)
- [x] **T-5 Quick menu (radial menu) lesson** (requested by the maintainer 2026-12-11): after winning the practice battle and before "tutorial complete", the XR build adds lesson 13 Quick Menu (with its own lesson save; "restart lesson" works): title → hold the stick to open → pick OVERLAY → open again and enter the FORMATION sub-ring → B / centre press to go back and close → notes (it can also be opened in the sensors manager, greyed items are unavailable). The wait conditions look at the menu's own events (`xrradial.c` → `tutRadialMenuEvent`, KAS `TutRadialMenuOpen` / `TutRadialMenuEvent` / `TutResetRadialMenuEvents`); every step can be done with the stick or the ray. New illustration `XRG_RADIAL_PICK` (HOLD + PUSH). ✅ 2026-12-11 `1fd632da`: played through once right-handed (stick + ray) and once left-handed (stick + Y) in the headset; afterwards `TutorialFinish` returns to the main menu normally.
  - **Moved to the start of lesson 12** (requested by the maintainer 2026-12-11: the practice battle takes a long time, and many players may never reach lesson 13): no longer a lesson of its own, no lesson save of its own. In the XR build, after `PracticeStart` (saves "Lesson 12 - Practice") the title `LessonTitlePractice` ("Lesson 12: Practice") is shown first, then the same quick menu steps (the first page changed to "Before the battle, a look at the Quick Menu. ...", the notes page's Next changed to continue), and only then the original `TutorialPractice` (releases the enemies, enables the whole UI, battle starts); after winning, straight to `TutorialFinish` as in the original. These steps keep lesson 11's UI restrictions and don't call `TutEnableEverything` (the menu only needs the game running; the OVERLAY key and sub-rings aren't restricted by the tutorial switches). "Restart lesson" reloads the lesson 12 save. The Mac flat-version script is unchanged (`unifdef -UHW_ENABLE_XR` differs from the original only in blank lines). ✅ 2026-12-11 `dd7a69e4`: played right-handed (real lesson 12 save; stick opens / push to pick OVERLAY / enter FORMATION, B back, centre press closes, ray + trigger clicks Next) and left-handed (right stick, Y) through to `TutorialPractice` in the headset; clicking "Restart Lesson" during the quick menu steps returns to the lesson 12 title.
  - **Old save fix** (the maintainer's headset test 2026-12-11: after the steps, HOLD + PUSH / CLICK illustrations remained at the bottom right, and the enemies of the practice battle never came): saves store init/watch functions by index into the KAS function table, and the XR build's 6 extra states made the enemy teams in old saves (flat version, builds before `1fd632da`) get the tutorial states' functions (running the tutorial script; `Hidden` never ran, nobody picked up `UnhideBuddy`). Changed so the XR-only state functions (`Tutorial1_XrOnlyFunctions` in `SinglePlayer.c`) are numbered last and the other functions keep the same numbers as the flat version. New XR tutorial states added in future must be listed there too. ✅ 2026-12-11 `e3a39292` (a temporary Mac build loaded an old lesson 12 save and went through each step, the enemies attacked as usual, nothing left over; headset test pending).
  - **Ships couldn't be selected, stuck at the sub-ring step** (the maintainer's headset test 2026-12-11): lesson 11's `Docking` turns off all switches and then enables only `GameRunning,PauseGame,ContextMenus,Focus,Formation,ContextForm*` (later `Dock` added), without `ClickSelect/BandSelect/CancelSelect`; in the original `TutorialPractice` (everything on) comes right after, so this never showed; with the quick menu steps in between, clicking / box selection didn't work and every menu item that needs selected ships was grey. Also `QuickMenuSubRing` only accepted `ring_formation`, and the maintainer entered MORE, so it stayed on that step. Changed: `LessonTitlePractice` calls `TutEnableEverything` on entry (the enemy teams only wait for `UnhideBuddy`, these steps only wait for menu events / Next, so enabling everything early doesn't change the flow; `BuilderRestrictNone` stays in `TutorialPractice`); the sub-ring step accepts any sub-ring (`ring_formation,ring_groups,ring_tactics,ring_save,ring_more`; entering the ring itself records an event, and running a command in the sub-ring afterwards counts too), text changed to "pick FORMATION (or any other item marked >)". `QuickMenuClose` still needs the player to close with B / centre; `QuickMenuOverlay` doesn't get stuck if another item is picked (open the menu again and pick OVERLAY). (Verified with a temporary Mac build; headset test pending.)
- [x] **T-4 Whole-tutorial regression** (agent 0.5 d + maintainer about 1.5 h): the agent walks the key steps of lessons 1, 3, 6, 7 with XR Operator; the maintainer wears it and plays all 12 lessons through. **Needs the maintainer**. ✅ 2026-12-11: the maintainer played from lesson 1 through to graduation at lesson 12 in the headset; basically fine (after the fix of the quick menu steps at the start of lesson 12, `cb30bd8c`). **Reminder**: once this controller UI phase (S, L, etc.) is all wrapped up, ask the maintainer to review the whole tutorial once more.

Subtotal about 3–3.5 days + the maintainer's playtest.

### S: settings screens

- [x] **S-1 Front-end text patch mechanism** (code, 0.5 d): after `feScreensLoad`, change atom text / hide / replace callbacks per a table (4.6). Verification: not enabled on the Mac; headset screenshots. **Done 2026-12-11, `d4f24562`**: `xrfepatch.c` (mechanism and atom names in 4.6); the KEY BINDINGS tab/button in the options renamed CONTROLLER (main menu options and in-game Esc menu options), the entry buttons' callbacks replaced by `xrfeControllerEntry` (following the original link for now). The Mac default is unchanged, the `HW_XR_FEPATCH=1` preview screenshot is correct; headset screenshots of the main menu and the tutorial's Esc menu are correct, the override callback log hits.
- [x] **S-2 Key bindings page → CONTROLLER page** (code, 0.5–1 d, depends on S-1, R-5): rename the entry, replace the page with a read-only mapping table (drawn by us), including a radial menu diagram. Both the main menu's options and the in-game Esc menu's options need changing. **Done 2026-12-11, `7b3bc2e2`**: keeps the `Keyboard`/`Keys` screens' frame, tabs and OK/cancel; `xrfepatch.c`'s `XRFE_Region` replaces the binding list with a self-drawn region (`xrctlpage.c`), the two buttons become CONTROLLERS / RADIAL MENU tabs, the title becomes CONTROLLER; page 1 is both controllers' mapping by role (with unhighlighted controller images), page 2 the main ring diagram + usage + sub-ring contents (read from `xrradial.c`'s table); follows the left-handed setting. The key pool / key input screens can no longer be reached. Verified in the Mac preview and the headset (main menu, tutorial Esc menu, both hands).
- [x] **S-3 Mouse sensitivity** (code, 2 h): check whether `cameraSensitivitySet` affects `camJoy*`, rename or hide accordingly. **Done 2026-12-11, `303ce886`**: it doesn't, hidden in the XR build. `cameraSensitivitySet` (`Camera.c:432`) only changes `CAMERA_MOUSE_SENS`, which is used only on `cameraControl`'s mouse path: the wheel (`Camera.c:345/352`), the `+`/`-` keys (359/365), right-drag camera turn and left+right-drag zoom (403-415); the sticks write `camJoy*` (`xr.c:2163-2184`), and `cameraControl` uses its own constants `CAMERA_JOYSTICK_*_SENS` for them (`Camera.c:369-391`), not multiplied by the sensitivity; the grip = right button, but while it is held `xr.c:2053` doesn't update the cursor, so `mrCameraMotion` (`mainrgn.c:1302`) sees no movement and dragging with the grip doesn't turn the camera either (confirmed in the headset); the controllers send no wheel and no `+`/`-`. Patch: four `XRFE_Hide` entries for `OP_Mouse_Sensitivity` + `MOUSE SENSITIVITY`/`LO`/`HI` (two screens); when `XRFE_Hide` hides a named control it also hides the unnamed rectangle atom at the same corner (the slider's frame). Layout: the remaining USER INTERFACE / INFO OVERLAY group stays where it was, leaving a gap above (the original already has empty space below; acceptable, no move operation added). The Mac default unchanged; the `HW_XR_FEPATCH=1` preview and headset screenshots of the main menu / tutorial Esc menu are correct. Optional follow-up: multiply the stick turn speed / zoom by a sensitivity (`xr.c`'s `ROTATE_MAX_RAD_S`, `ZOOM_MAX_PER_S`), and then show the slider renamed CAMERA SENSITIVITY. **Follow-up 2026-12-11, `ff1f0c15` (the maintainer's decision)**: the slider is shown again, the text `MOUSE SENSITIVITY` on both screens renamed `CAMERA SENSITIVITY` (the slider, LO/HI and frame no longer hidden); `xr.c` stick turn speed = `ROTATE_MAX_RAD_S × CAMERA_MOUSE_SENS`, zoom = `ZOOM_MAX_PER_S ^ CAMERA_MOUSE_SENS` ×/s (speed in log space scales linearly with the sensitivity), sensitivity = 2^(-1..+1), default 50 = 1, exactly as before. Dragging the slider takes effect immediately, CANCEL restores the old value (the game's own `opMouseSensitivityProcess` / cancel logic). Headset test at full push: 100.3°/s at 50, 179.5°/s at slider about 92 (sensitivity 1.79); back to 100.3°/s after CANCEL, 179.5°/s kept in the game after ACCEPT.
- [x] **S-4 XR menu CONTROLS page + left-handed switch** (code, 0.5–1 d): the left-handed switch saved in `xr-settings.cfg`, replacing the `xr-left-handed` file (file kept for compatibility). **Done 2026-12-11, `6ba0ce0f`**: the XR menu main page's GAME group gains CONTROLS > (its description shows the current handedness); the subpage = LEFT-HANDED switch + the two CONTROLLER pages stacked below it (`xrctlpage.c`'s new `xrCtlPageDrawArea`, a content item in `xrmenu.c`, height from what was actually drawn the previous frame); after switching the whole page redraws for the new handedness immediately; B / BACK back to the main page. Saved as `lefthanded=`; compatibility rule: while the cfg has no such line, the `xr-left-handed` file is checked; once it has, the cfg wins (the file isn't deleted, the log says `file xr-left-handed ignored`); `loadSettings` moved before the roles are decided. Takes effect immediately: `setLeftHanded` first calls `releaseAll`, then masks every control held on either hand at that moment until released (`heldSinceSwitch`), stick flicks re-arm, the new pointer hand pulses 40 ms. The other handedness consumers already ask `xrLeftHanded()` every time, no caching. Headset verification: started left-handed from the old file; switching in the XR menu (trigger held throughout) turned the page right-handed immediately, the cfg got `lefthanded=0`, the held trigger gave no Ctrl after closing the menu, the log shows the mask lifted after release; after a restart the cfg beats the file; switching to left-handed in the tutorial immediately changes the text to "pull the left trigger", and holding the right stick opens the radial menu.

Subtotal about 1.5–2.5 days.

### L: open-source preparation (can be postponed, must be done before publishing)

- [x] **L-1 Asset check script** (code, 2 h): scan for original data extensions and file headers, put it in `scripts/`, run before committing. **Done 2026-12-14, `e04b75cc`**: `scripts/check-no-gamedata.sh` (checks all tracked files by default, `--staged` only the index, `--install-hook` installs an optional pre-commit hook): the extensions `.big .vce .wxd .lif .fib` are always refused; file headers are checked for the signatures of the original formats (`RBF1.`, `VCE0`, `WXD1`, `Willy 7`, `Bananna`, `Orannge`, `rrasberry`, `Event13`, `Mellonn`, `RMF97ba`, `Crannnberry`, `mannngo`); binary files over 1 MiB must be listed in `scripts/check-no-gamedata.allow` with a reason. The first run found upstream sample ship meshes in `engine/tools` (`.mex` and converted `.x`) and the map editor's sample backgrounds (`.btg` + `.hsf`), now deleted; upstream's old Windows modding tool binaries (incl. Microsoft's `shell32.dll` etc.) are allowlisted for now, the maintainer decides before publishing whether they stay. The whole tree of 1778 files passes. `.script` is not in the extension list (our own `scripts/warp/Warp.script` uses that extension too).
- [x] **L-2 Licence notes** (docs, 2 h): README/`Docs` describe the policy of 4.7; new file headers carry a licence statement (MIT or keep REULA, **to be decided**). Have a professional look at the REULA questions before publishing. **Needs the maintainer**. **Done 2026-12-14, `3d9d0684`**: the maintainer decided our code is declared MIT and the whole stays bound by the REULA (GoK convention: `engine/COPYING.MIT` gained Bowie (fantastxu), no email); English `README.md` (origin, non-commercial, REULA summary, MIT, trademark notice, no game data included) and `THIRD_PARTY_NOTICES.md` + `LICENSES/` (the third-party libraries packaged in the APK). No per-file licence headers added (following GoK: the `COPYING.MIT` list + git authorship decide). Having a professional look at the REULA is still up to the maintainer.

Subtotal about 0.5 days.

**Total**: about 10–11.5 working days (agent), plus about 3–4 hours of the maintainer's playtesting (R-7, T-3, T-4). No new art or audio assets needed (unless c/d is chosen in 4.5).

**Suggested order**: R-1 → R-2 → R-3 → R-4 → R-5 (Tab stays on the modifier hand's stick left/right flick per 2.3; the removal plan of 2.1 wasn't adopted) → R-7 → T-1/T-2 → T-3 → T-4 → S → L.

---

## 6. Questions for the maintainer to decide

> **2026-12-10 the maintainer settled all of them as recommended**: 1 option A (long-press the left stick, ray fallback); 2 left stick left/right flick kept with tighter trigger conditions (R-0, see 2.3); 3 main ring per the 3.3 table for now, tuned after playtesting; 4 voice per b, about 30 lines muted, the screen shows the new text (TTS maybe later); 5 the controller tutorial is English only, naming specific hands, swapped by code in left-handed mode; 6 image area enlarged to 128×128 (vector drawing approach, see 4.4); 7 the key bindings page replaced by a read-only CONTROLLER page; 8 no separate licence on new code for now, decided before going public. Also: the front-view controller is changed to the same slim shape as the side view when T-2 is implemented.

1. **How to summon the radial menu**: option A recommended (long-press the left stick, push the left stick in a direction, release to run, ray fallback). The cost is that the sensors manager (left stick short press) opens only on release, up to 0.3 s more delay. Agreed? Or B (open with a button + ray click) or C (long-press A)?
2. ~~**Modifier hand stick left/right**~~: settled (2026-12-10): formation switching kept, trigger conditions tightened per 2.3; decide after playtesting whether to remove it.
3. **Main ring layout**: are the 8 items and positions of 3.3 OK? Anything to add/remove (e.g. add "focus back/forward", "turbo", move "music" out of "more")?
4. **Tutorial voice**: b mute the about 30 lines with mouse/keyboard instructions (recommended), a play everything, or c mute and read the new text with the system TTS?
5. **Tutorial text**: is an English-only controller version OK? Should the text name a specific hand like "right trigger", or say "pointer hand/other hand" (more accurate for left-handed, but abstract to read)?
6. **Tutorial image area**: enlarge it from 64×64 to 96×96 while at it?
7. **Key bindings page**: in the XR build replace it with a read-only "CONTROLLER" page (recommended), or just hide it?
8. **Licence of our new code when open-sourcing**: mark new files MIT (like TenhauserGate), or no separate marking, the whole under the REULA? This needs deciding before going public, and it's advisable to have a professional confirm the questions around publishing under the REULA.
