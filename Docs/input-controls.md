# Homeworld input list (keyboard + mouse)

First step of the controller mapping: every input action and key combination in the game, collected from the source. Facts only; the mapping is written up separately.

Main sources (paths relative to `engine/src/`):
- `SDL/mainrgn.c`: mouse handling of the main view (`mrRegionProcess`), keys (`mrKeyPress` / `mrKeyRelease`), clicking an object (`mrObjectClick`).
- `Game/KeyBindings.c`: the 19 rebindable command keys.
- `Game/Camera.c`: camera control (`cameraControl`).
- `Game/PiePlate.c`: move command.
- `Game/Sensors.c`: the sensors manager, i.e. the global map.
- `Game/ConsMgr.c`: the build manager.
- `SDL/mouse.c`: double-click.
- `Game/Key.h`: guard key combination.

Notation:
- Drag = hold a mouse button and move; box select = drag a rectangle with the left button.
- "Selected" means the player's currently selected ships (`selSelected`).
- ★ marks actions the tutorial teaches; they have the highest priority.

---

## 1. Camera

| Action | Input | Notes / source |
|---|---|---|
| ★ Rotate around the focus point | Right-button drag | Horizontal changes azimuth, vertical changes declination. While the right button is down the cursor is hidden and locked to the screen centre, `mrCameraMotion` → `cameraRotAngle/RotDeclination` |
| ★ Zoom | Mouse wheel | `wheel_up/wheel_down` |
| ★ Zoom | Hold left and right buttons, drag up/down | `Camera.c` takes `cameraZoom` when it sees `RMOUSE && LMOUSE` |
| Zoom | `+` / `-` (incl. keypad) | Hold to zoom continuously, `zoomInNow/zoomOutNow` |
| ★ Focus on the selected ships | `F` or middle mouse button | `ccFocus`, moves the camera focus to the centre of the selection |
| ★ Focus on the mothership | `Home` or `Alt+M` | Pressing again switches to the next mothership (multiplayer) |
| Focus on any single ship (incl. enemy) | `Alt+left click` | the alt branch of `mrObjectClick` |
| Focus on the ships in a box | `Alt+box select` | `ccFocusClose`, close focus |
| Cancel focus (back to the previous focus) | `C` or `Alt+←` | `ccCancelFocus` |
| Forward to the next focus | `V` or `Alt+→` | `ccForwardFocus` |
| Focus on the ship / group that just spoke | `Enter` | Jump there quickly after a voice report |
| Fleet view (overview of the mission area) | `F1` | `ccViewToggleMissionSphere` |
| Joystick / SpaceNavigator axes | `SDL_JOYAXISMOTION` | Existing code: axis 2 zoom, axis 3 declination, axis 5 azimuth. Hard-coded for the SpaceNavigator, of no use for Quest controllers, but the `camJoy*` variables can be reused directly |

## 2. Selection

| Action | Input | Notes |
|---|---|---|
| ★ Select a single ship | Left-click an own ship | Clicking the mothership has its own voice line |
| ★ Box select | Left-button drag | Selects the own ships in the box |
| ★ Add / remove from selection | `Shift+left click` | Toggles whether that ship is in the selection |
| Box select, add | `Shift+box select` | |
| Deselect | Left-click empty space | Not while Shift is held |
| Deselect | `Esc` | Esc priority chain in section 9 |
| Select none | `` Shift+` `` | |
| Select all own ships on screen | `E` | Pressing again with an unchanged selection = select none |
| Pick in the info panel list | Left / `Shift+left` | The selected ships list on the right (`InfoOverlay.c`) |

## 3. Commands: click and box select (depend on modifier keys)

All assume "there are selected ships".

| Action | Input | Notes |
|---|---|---|
| ★ Attack | Left-click an enemy ship | `regularEnemyCase` → `clWrapAttack` |
| Attack the enemy ships in a box | `Ctrl+box select` | |
| Force attack (incl. friendlies, derelicts, resources) | `Ctrl+Shift+left click` / `Ctrl+Shift+box select` | |
| ★ Harvest resources | Left-click an asteroid or dust cloud (when the selection has a resource collector) | `clWrapCollectResource` |
| Guard | `Ctrl+Alt+click/box select` or hold `G` and click/box select | `guardKeyIsHit()`, the target is friendly |
| Special ability with a target | Hold `Z` and click/box select | e.g. salvage corvette salvages, repair corvette repairs |
| Special ability (no target) | Press and release `Z` | e.g. cloak, gravity well, minesweeping |
| Click special ability | Left-click a target | Ships that are "special on click", like the salvage corvette, take this branch automatically |
| Dock at a given ship | Double-click the target ship | `mouseLDoubleClick`: for repair ship / support frigate it's a special action; carriers take fighters and corvettes |
| Trade with the trader | Click the trader ship (FloatingCity) | Used in story missions |
| Dock at the junkyard | Click JunkYardHQ | Used in story missions |

## 4. Move command (two steps: plane first, then height)

| Step | Input | Notes |
|---|---|---|
| ★ Enter move mode | `M`, or right-click menu → Move | The move disc (PiePlate) appears under the selected ships |
| ★ Pick a position on the plane | Move the mouse | `PSM_XY` |
| ★ Adjust height | Hold `Shift` and move the mouse up/down | `piePointModeToggle(TRUE)` → `PSM_Z`; releasing Shift returns to plane mode |
| Reset height to zero | `Ctrl+Shift` | Back to the plane's height |
| ★ Confirm move | Left click | `clWrapMove` |
| Cancel move | `Esc` | |
| Temporary box select in move mode | `Alt+left drag` | Suspends move mode for selecting |
| Rotate camera in move mode | Right-button drag | Suspends position picking, resumes on release |

## 5. Right-click menu

- **Opening**: right single click (the mouse barely moves between press and release, `mrMouseHasMoved <= MR_MouseMovementClickLimit`). A right-button drag rotates the camera instead. The same button tells these two apart by "was there a drag"; the mapping must be careful about this.
- **Menu contents**: depend on the selected ship types (`mrMenuActionsByShipType`).
  - Info, formation (submenu), tactics (submenu), move, scuttle, retire.
  - Dock, hyperspace jump, launch, harvest, build, research, trade.
  - Every entry has a hotkey (see section 6).
- **In the menu**: pick with the left button.

## 6. Keyboard commands

### 6.1 The 19 rebindable commands (`kbKeyTableEnglish`, rebindable in the options menu)

| Command | Default key | Needs a selection? | Notes |
|---|---|---|---|
| ★ Move | `M` | Yes | See section 4 |
| ★ Build manager | `B` | No | Opens the build screen |
| ★ Research manager | `R` | No | |
| ★ Launch manager | `L` | No | Releases docked ships from the mothership/carrier |
| ★ Dock | `D` | Yes | Back to the nearest mothership/carrier |
| ★ Harvest | `H` | Yes | Resource collectors harvest automatically |
| ★ Focus | `F` | Yes | Same as the middle mouse button |
| Focus back | `C` | No | |
| Focus forward | `V` | No | |
| ★ Select all on screen | `E` | No | |
| ★ Next formation | `Tab` (`Shift+Tab` for the previous) | Yes | With a mothership/carrier in the selection it's the parade formation |
| Next / previous tactics | `]` / `[` | Yes | Cycles evasive → neutral → aggressive |
| Scuttle | `S` | Yes | Asks for confirmation |
| Special ability | `Z` | Yes | See section 3 |
| ★ Tactical overlay | `CapsLock` | No | Toggles ship icons, health bars and other overlays |
| Focus on the mothership | `Home` | No | |
| Kamikaze | `K` | Yes | Fighters/corvettes only, and only while attacking |
| Undo / cancel command | `` ` `` | Yes | `udLatestThingUndo` |
| Sensors manager | `Space` | No | Used to be bindable, commented out; now fixed to `Space` |

### 6.2 Fixed keys

| Action | Input | Notes |
|---|---|---|
| ★ Sensors manager (global map) | `Space` | See section 7 |
| ★ Groups: select group n | `0`–`9` | |
| ★ Groups: make the selection group n | `Ctrl+0`–`9` | |
| Groups: select and focus group n | `Alt+0`–`9`, or press `n` twice quickly | |
| Groups: add group n to the selection | `Shift+0`–`9` | |
| Groups: delete | `` Ctrl+` `` | Deletes the group when the selection is exactly one group |
| Tactics: evasive / neutral / aggressive | `F2` / `F3` / `F4` | |
| Formation: Delta / Broad / X / Claw / Wall / Sphere / Picket | `F5` / `F6` / `F7` / `F8` / `F9` / `F10` / `F11` | Needs at least `MIN_SHIPS_IN_FORMATION` selected ships |
| Quick save / quick load | `Shift+F6` / `Shift+F7` | With ships selected this also triggers the F6/F7 formation |
| Retire | `I` | The ship returns to the mothership to be dismantled, refunding resources |
| Hyperspace jump | `J` | Single player: when the mission allows the jump; multiplayer: needs the option on |
| ★ Pause | `P` | Single player only |
| Speed up (Turbo) | `\` | Single player or replay only |
| ★ Game menu / cancel | `Esc` | Priority chain in section 9 |
| Skip cutscene (NIS) | `Esc` / `Space` / `Enter` | |
| Previous / next music track | `<` / `>` | |
| Brightness (gamma) | `Shift+[` / `Shift+]` | |
| Screenshot | `ScrollLock` (on the Mac also `PrintScreen`, keypad ±) | |
| Chat | `T` (`Ctrl+T` to allies only) | Multiplayer only |
| Scroll chat history | `PageUp` / `PageDown` | Multiplayer only |

## 7. Sensors manager (global map, entered with `Space`)

| Action | Input | Notes |
|---|---|---|
| Rotate | Right-button drag | Same as the main view |
| Zoom | Mouse wheel | |
| Pan | Arrow keys | Only on this screen |
| Box select | Left-button drag | |
| Move command | Left click in move mode; `Shift` for height | Same as the main view |
| Groups | `0`–`9`, `Alt+n`, double n | |
| Focus on the selection and exit | `F` or middle mouse button | The camera moves back to the selected ships |
| Exit | The "Close" button on screen (`SM_Close`) | |

## 8. Build manager (`B`) and other screens

| Action | Input | Notes |
|---|---|---|
| ★ Build queue +1 | Left-click a ship type | |
| Build queue +5 | `Ctrl+left` | `CM_FIVEKEY` = `CONTROLKEY` |
| Build queue −1 / −5 | Right / `Ctrl+right` | |
| Multi-select ship types | `Shift+left` | |
| Research, launch, trade, game menu, options | Only left clicks on buttons and lists | |
| Bottom task bar | Pops up when the cursor reaches the bottom edge of the screen | `TaskBar.c`; needs rethinking for VR |
| Text input | Keyboard | Save names, multiplayer chat, player name; VR needs a virtual keyboard |

## 9. Esc priority chain (`ESCKEY` in `mrKeyPress`)

One Esc press runs only the first action whose condition holds:
1. Close a single-player mission's popup text
2. Close the multiplayer chat history
3. Skip the cutscene that is playing
4. Leave move mode
5. Cancel the selection box being dragged
6. Clear the current selection
7. If none applies, pause and open the game menu

## 10. Debug / cheat keys (off in release builds, no mapping needed)

- `W+key`: single-player debug keys (`SP_DEBUGKEYS`).
- `Shift+key`: cheat codes (`MR_KEYBOARD_CHEATS`).
- `N+digit`: play a cutscene.
- `Ctrl+X`: switch player.
- `Ctrl+F1`, `Ctrl+Alt+F1`: reload tactics.
- `Ctrl+L`, `Ctrl+Shift+L`: LOD debugging.
- `Ctrl+R`: reload effects.
- `Alt+A`: test animation.
- `T`, `Y`, `O`: test toggles.

All of these are controlled by compile switches. Whether our `debugoptimized` + `debug_asserts=false` build (`HW_BUILD_FOR_DISTRIBUTION`) compiles some of them in is to be checked in step two.

---

## 11. What each of the tutorial's 12 lessons teaches (`src/Missions/Tutorials/Tutorial1.kas`)

| Lesson | Title | Actions taught |
|---|---|---|
| 1 | Camera | Right-button drag to rotate (turn 180°, turn to the top), left+right buttons dragged up/down or the wheel to zoom |
| 2 | Building | Move the cursor to the bottom edge to pop up the task bar, open the build manager, left-click to queue (two clicks = 2 ships), click "Close" or press Esc to leave; right-click menu → Harvest |
| 3 | Selection and focus | Click, click empty space to deselect, box select; middle button or `F` to focus, press again to zoom in |
| 4 | Research | Open the research manager from the task bar, pick in the list |
| 5 | Movement | Right-click menu → Move, or `M`; hold `Shift` and drag up/down for height, left click to confirm |
| 6 | Sensors manager | Enter through the task bar or `Space`; inside, `M` to move, `F` to focus |
| 7 | Formations | Right-click menu → Formation, `Tab` to cycle |
| 8 | Combat | Click an enemy ship to attack, `Ctrl+box select` to attack a group |
| 9 | Alt focus | `Alt+click`, `Alt+box select`; `P` to pause / resume |
| 10 | Docking | Right-click menu → Dock |
| 11 | Cancel command | Right-click menu → Cancel command, then give the dock command again |
| 12 | Free practice | Everything combined |

Conclusion: finishing the tutorial needs only these actions:
- Mouse: left click and drag, right click and drag, left+right together (or the wheel), middle button.
- Modifier keys: Shift, Ctrl, Alt.
- Single keys: `F`, `M`, `Space`, `Tab`, `P`, `Esc`. `M` and `Tab` can also be replaced by the right-click menu, `Space` by the task bar.
- The cursor touching the bottom edge to pop up the task bar.

## 12. Measured: which inputs the app receives in Quest 2D panel mode (2026-11-13)

**Method**:
- In the Java layer, `HomeworldActivity` logs the raw Android events before SDL; in the native layer, an SDL event watcher in `android_glue.c` logs them. Both go to logcat with tag `HWInput`.
- The maintainer pressed each button a different number of times, one button at a time, and the event counts were matched to the buttons.
- Device: Quest 3, Horizon OS (Android 14); the app is a plain 2D panel.

| Input | Events the app receives | What SDL makes of it |
|---|---|---|
| Ray pointing at the panel | `ACTION_HOVER_*`, source `0x1002` (touchscreen) | Mouse motion |
| Trigger (either hand) | Touch `ACTION_DOWN/UP`, `buttons=0x1` | Left mouse button + finger touch |
| A, X | Exactly the same as the trigger | Left mouse button |
| Hand pinch / pinch and drag | Exactly the same as the trigger | Left mouse button |
| B, Y | `KEYCODE_BACK` (virtual device) | SDL produces no key event |
| Thumbstick (either hand) pushed in a direction | `ACTION_SCROLL`, source `0x2`, `AXIS_VSCROLL` (up positive) / `AXIS_HSCROLL` (right positive), analogue | **Dropped by SDL**: no wheel event |
| Grip, thumbstick press, menu button ☰ | None | None |
| Both hands pressing at once | Second pointer `ACTION_POINTER_DOWN`, both pointers present at once | Touch events for a second finger |
| Controller device | None. SDL only enumerates "Android Accelerometer" | None |

**Conclusions**:
- In panel mode the system offers only: one cursor, one "main button" per hand (trigger, A/X, pinch all equivalent), at most two simultaneous touch points, scrolling in two directions, and the back key.
- **No way to tell the hands apart**: pointer IDs are assigned dynamically. The same right-hand trigger was 0 once and 1 another time. The device field is empty too.
- Modifier keys and the right button have no physical input.
- A full controller mapping needs OpenXR (phase 4) to read the controllers directly. Panel mode can only be a stopgap; the means available are:
  - two-pointer gestures;
  - thumbstick scrolling for zoom and rotation;
  - the back key as Esc;
  - on-screen buttons for modifier keys and common keys.

## 13. Summary: input capabilities the controllers must provide

| Category | Needed capability | Use |
|---|---|---|
| Pointer | One screen cursor + left button (click, drag, double-click) | Selection, commands, confirming moves, every screen |
| Pointer | Right single click | Right-click menu, build −1 |
| Continuous axis | Camera azimuth, declination | Originally a right-button drag |
| Continuous axis | Zoom | Originally the wheel / left+right drag |
| Continuous axis | Height in the move command | Originally Shift + vertical mouse |
| Modifier (held) | Shift (add to selection, height, Shift+Tab), Ctrl (attack box select, assign group, build ×5), Alt (focus click, group focus) | Combined with the pointer |
| Modifier (held) | Z (special ability), G (guard) | Combined with the pointer |
| Frequent single keys | Focus F, cancel Esc, sensors Space, move M, tactical overlay CapsLock, pause P | Map to physical buttons |
| Medium-frequency single keys | Build B, research R, launch L, dock D, harvest H, select all on screen E, formation Tab, undo `, focus mothership Home, focus back/forward C/V | Can go into a radial menu |
| Groups | 0–9 × {select, assign, add, focus} | Needs its own design, e.g. radial menu + modifier |
| Rare | Tactics F2–F4, formations F5–F11, scuttle, retire, kamikaze, jump, quick save/load, music, brightness | Mostly already in the right-click menu; no separate mapping needed |
| Text | Keyboard input | System virtual keyboard |

The tutorial uses about 25 actions (marked ★); this is the minimum requirement for the step-two mapping.
