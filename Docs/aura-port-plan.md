# XREAL Aura (Android XR) port plan

> Version: 2026-12-28 · Status: **AU-0 done, AU-1, AU-3 and AU-4 partly done (2026-12-28: 72 fps, HUD fits the view, bare hands with a mapping of their own, played through tutorial lessons 1-11). Next: Quest check of these changes, then AU-6 (tutorial wording)** · Resume at the first unchecked task; tick it with date + commit.

Evidence tags: **[device]** read from the Aura over adb · **[code]** read in this repo · **[doc]** vendor documentation · **[assumed]** inference, to be checked at the stage named.

## 1. Goal and scope

**Goal**: Kadesh XR playable on the XREAL Aura from start to finish of a campaign mission and the tutorial, with bare hands only, at a steady 72 fps in normal play. Quest 3 behaviour stays unchanged.

**Principles**
- One code base and one APK. Differences are decided at run time from what the OpenXR runtime reports (extensions, blend modes, view FOV, input), not from the device name. This also serves later Android XR and other OpenXR headsets.
- Core OpenXR and `EXT` extensions first; vendor extensions are optional extras.
- Every stage ends with a Quest regression check (section 6).

**Out of scope**: gamepads and any other controller without 6DoF tracking, head-gaze aiming (AU-Q3), OpenGL replacement, Jetpack XR UI, spatial anchors / mixed-reality gameplay, the Android XR emulator (Google: not supported for OpenXR apps), Play Store submission, our own thumb-swipe recognizer (experiment only, section 5).

## 2. The device compared with Quest 3

| | Quest 3 (today) | XREAL Aura | Consequence |
|---|---|---|---|
| System | Horizon OS | Android XR, Android 14 / API 34, arm64, 4 KB pages [device] | The APK's ABI and API level fit |
| GPU | Adreno, GLES 3.2 | Adreno 831, GLES 3.2 [device] | Same driver family; the native render paths should work [assumed, AU-1] |
| Runtime | Meta | Google's, reports OpenXR 1.2; registered in `/system/etc/openxr/1` [device] | We request 1.0 |
| Display | opaque, 1680x1760 per eye, 72 Hz | **optical see-through**, 1920x1200 per eye, 72 Hz, 70 deg diagonal [device, doc] | Black is transparent; narrow view |
| View (measured in AU-1) | 94 x 99 deg per eye: the 60 x 75 deg HUD fits | 59.4 x 36.5 deg per eye (30 left / right, 18 down, 19 up) | Our HUD is 60 deg high and 75 deg wide: **it does not fit** |
| Tracked controllers | Touch | none documented for the Aura; the platform supports them in general [doc] | Hands only |
| Hands | joints, pinch, Meta aim data and microgestures | joints, pinch / aim / grasp; no microgestures; tracking about 30 Hz [device, doc] | 8 bindings are lost |
| Other input | - | puck touchpad; Bluetooth gamepads (Xbox, DualSense, XREAL's own) [doc] | Not used (AU-Q3) |


## 3. What has to change

| # | Problem | Where | Fix | Severity |
|---|---|---|---|---|
| AU-P1 | Only Meta's VR category; no Android XR start mode or runtime library entry. Google: without `uses-native-library libopenxr.google.so` "the runtime fails to load" | `AndroidManifest.xml` | Add the Khronos and Android XR entries (AU-0) | blocks |
| AU-P2 | Hand joints need `android.permission.HAND_TRACKING`, declared **and** requested at run time; without it all our bare-hand input is dead | manifest, `HomeworldActivity` | Declare and request (AU-0) | blocks |
| AU-P3 | `xrEndFrame` always says `OPAQUE`; the supported modes are never queried | `xr.c` `endFrame` | Query and choose (AU-0) | may block |
| AU-P4 | Any failed Touch binding call aborts XR startup | `xr.c` `createActions` | Make it non-fatal: hands can take over (AU-0) | may block |
| AU-P5 | Space is black, so the room shows through | - | Ask for lens dimming (AU-2) | high |
| AU-P6 | HUD, menus, captions laid out for a wide view | `xr.c`, `xrmenu.c`, `xrradial.c` | FOV-dependent layout (AU-3) | high |
| AU-P7 | 8 microgesture bindings lost, menu gesture at risk | `xrhands.c`, `xrhand_openxr.c` | Replacement mapping (AU-4) | high |
| AU-P8 | No tracked controller to fall back on: if hand tracking is poor, there is no other input | - | Hand quality is a go / no-go check in AU-1; tune in AU-4 | high |
| AU-P9 | Tutorial, help pages and glyphs describe Touch controllers or thumb swipes | `Tutor.c`, `xrctlpage.c`, `xrglyph.c` | Text and glyphs for hands without microgestures (AU-6) | medium |
| AU-P10 | Install scripts and the missing-data panel say "Quest"; no keep-awake or device choice for the Aura | `scripts/`, `MissingDataActivity.java` | Neutral wording, device selection (AU-0, AU-7) | low |

## 4. Stages

Order: AU-0 → AU-1 → AU-2 and AU-3 → AU-4 → AU-6 → AU-7 (AU-5 was dropped, its number stays unused). **AU-1 is a decision point**: its measurements can change AU-2 to AU-4, and hands too unreliable to play with stop the port there.

### AU-0: start on the Aura (code and build only; no visible change on Quest)

One commit per task, in this order.

- [x] (2026-12-28, eb7be2b6) **AU-0.1 Capability module** (`xrcaps.h/.c`, new; design in `xr-device-caps-design.md`). Facts filled from `xr.c` and `xrhand_openxr.c`; policy gives today's Quest values. Users in AU-0: blend mode and the controller / microgesture help flags. `uiFovDeg` is computed and logged but stays 60. `scripts/test-xrcaps.sh`, `debug.hw.xrcaps`.
- [x] (2026-12-28, eb7be2b6) **AU-0.2 Blend mode** (`xr.c`): load `xrEnumerateEnvironmentBlendModes`, pass the list to `xrcaps`, use the policy's mode in `endFrame` instead of the fixed `OPAQUE`.
- [x] (2026-12-28, eb7be2b6) **AU-0.3 Startup that doesn't give up** (`xr.c`): `createActions` goes on when the Touch binding suggestion is refused (`trackedControllers = NO`); it stops only if there is neither a controller nor a hand input. Read the swapchain image count first instead of assuming at most 8. Log runtime name and version, recommended size, per-eye FOV (first valid frame), blend modes, swapchain formats and the two GL extensions we rely on.
- [x] (2026-12-28, 76f98c2f) **AU-0.4 Manifest** (`AndroidManifest.xml`):
  - `org.khronos.openxr.intent.category.IMMERSIVE_HMD` next to `com.oculus.intent.category.VR`
  - activity property `android.window.PROPERTY_XR_ACTIVITY_START_MODE` = `XR_ACTIVITY_START_MODE_FULL_SPACE_UNMANAGED`
  - `<uses-native-library android:name="libopenxr.google.so" android:required="false" />`
  - `uses-feature` `android.software.xr.api.openxr` and `android.hardware.xr.input.hand_tracking`, `required="false"`. `android.hardware.vr.headtracking` stays `required="true"`: Meta demands it for immersive apps, `false` allows 3DoF, and sideloading does not check it; revisit only for a Play release
  - `<uses-permission android:name="android.permission.HAND_TRACKING" />`
  - checked in the built APK with `aapt2 dump`
- [x] (2026-12-28, 76f98c2f, eb7be2b6) **AU-0.5 Hand permission** (`HomeworldActivity.java`, `xrhand_openxr.c`): ask once in `onCreate` when the device has `android.hardware.xr.input.hand_tracking`, the permission is missing and the game data is present. Never ask on Quest. The trackers are created at first use, but a failed creation is remembered for good (`trackersTried`): try again once the permission is granted. If refused: a hint in the headset saying that hands are needed and where to allow them.
- [x] (2026-12-28, b63f1972) **AU-0.6 Pinch fallback per finger** (`xrhands.c` `pinch()`): today the runtime's strengths are used for every finger as soon as the aim data is valid. If a finger's strength stays at 0 while its tip clearly touches the thumb, switch that finger to joint distance and log it. Without this, right-click and the modifier disc could fail silently.
- [x] (2026-12-28, 21d13b0f) **AU-0.7 Scripts**: `build-android.sh --install` and `push-gamedata.sh` take `--device <serial>` or `ANDROID_SERIAL`; with several devices and no choice they stop and list them. `--xr-operator` is refused on a non-Meta device. Text says "headset" instead of "Quest" where it applies to both.
- [x] (2026-12-28, Quest 3, maintainer) **AU-0.8 Checks**: Mac build, Android debug build, `test-xrcaps.sh`. On Quest: starts immersive, same `xrcaps` policy as the old constants, controllers, hands with microgestures, switching between them, frame rate, missing-data panel. On Quest with `debug.hw.xrcaps micro=0`: thumb swipe rows gone from the help page.

**Not in AU-0**: dimming (AU-2), HUD size (AU-3), new hand mapping and joint-based menu gesture (AU-4), installing on the Aura (AU-1). AU-0 therefore ends with an APK that should start on the Aura; only AU-1 can show that it does.

**Done when**: AU-0.8 passes. The Quest part needs a Quest connected; everything else is done without a headset.

### AU-1: first run and measurements (needs the maintainer to wear it)

- [x] (2026-12-28) Install the debug APK, push the game data (`push-gamedata.sh`), start.
- [x] (2026-12-28, results below) Read from the log: extensions, blend modes, eye size, FOV, formats, `GL_EXT_clip_cull_distance`, `GL_EXT_sRGB_write_control`.
- [ ] Reach the main menu, then a mission. Check both eyes, colours, HUD and ray alignment, sound, pause / resume, taking the glasses off and on, recentering (X button on the glasses, 1 s).
- [ ] See whether system Back and the puck's touchpad reach the game (log tag `HWInput`), and in what form.
- [ ] Hand test (`debug.hw.handtest`, modes 1-3; steps advance over adb). New steps: ring and little pinch, palm-facing pinch per hand, the same pinch at chest, lap and view edges.
- [ ] Frame rate in the tutorial and the mission 16 battle (`Warp.script`), after 1 and 15 minutes (heat).
- [ ] Tools: does the glasses screenshot contain the immersive picture? Does `xr_inject_input_cli` reach an OpenXR app? Does rendering continue off the face?

**Done when**: a table of measured values replaces every [assumed] in this document, AU-2 to AU-4 are confirmed or changed, and the maintainer decides whether hand tracking is good enough to go on.

Measured so far (2026-12-28, debug build):

| | Result |
|---|---|
| Start | immersive at the first try; hands usable about 1 s after the permission is allowed |
| Install | Google Play Protect blocks it as built "for an older version of Android" (`targetSdk` 32); More details > Install anyway. Task in AU-7 |
| Display | opaque, additive and alpha blend offered, opaque used; the room is barely visible behind space, no dimming requested yet |
| Eyes | 1920x1200, sRGB8_ALPHA8 swapchain, sRGB write control and clip distance available |
| Frame rate | 72 fps in the menu and the tutorial (41 ships); no battle yet |
| Hands | index and middle pinch, palm-up menu, menu gesture (short and held) work; lost when the hands rest on the lap |
| Fist | **unusable**: back of the hand up it measures the same finger curl (0.69-0.72) as an idle hand (0.70-0.74); thumb side up about 0.87. Quest's rule needs 0.88. The runtime's own grasp value (`grasp_ext/value`) was tried the same evening and dropped too, see the dev log |
| Idle hand | low in the view it may read as an index + middle pinch when tracking finds it again |
| Joint flags | always "tracked", also for hidden fingers |
| Touch bindings | accepted although there is no such controller: the controllers' help page still shows |
| Screenshot | `screencap -d <glasses display>` contains the immersive picture, without the room |

Left over from AU-0, to look at here:
- the permission dialog over the starting app, and hands working right after it is allowed
- a runtime may accept the Touch bindings although no such controller exists; the controllers' help page then still shows
- the pinch fallback needs the joints' "position tracked" flags; does the Aura set them?
- `systemMenuGesture` is assumed whenever `XR_FB_hand_tracking_aim` is offered; does the menu flag really arrive?

### AU-2: see-through display

Preferred: `XR_ANDROID_global_passthrough_dimming`. Check `supportsGlobalDimming`, then chain `XrGlobalDimmingFrameEndInfoANDROID` to `xrEndFrame`. Level 1.0 is opaque; -1.0 leaves the current level alone. The runtime may ignore the request for safety, and Google asks apps to respect the user's own setting.

- [ ] Enable when offered; follow the change event.
- [ ] XR menu > **LENS DIMMING**: SYSTEM / DARK (default) / CLEAR, saved in `xr-settings.cfg`; hidden where unsupported.
- [ ] Judge in a dark, normal and bright room, dimmed and not: stars, dark hulls, nebulae, red / dark-blue text, opaque menu panels.
- [ ] Colour banding in the dark blue background, more visible than on Quest (maintainer, 2026-12-28). It is in our picture, not only the panel: same 8-bit sRGB format on both, the sky uses about 27 of 256 blue levels in steps 10-30 pixels wide (Aura screenshot). Idea: dither in the background shader (`rlbg.c`) behind a live switch, on the Aura first, then judge on Quest.
- [ ] Only if needed: brighter ambient light on ships and brighter dark text on see-through displays. Do not add a grey background: it would only veil the room.

**Done when**: ships and text are readable in normal room light. **Fallback** without dimming: brighter ships and text, and advice to play in a dim room.

### AU-3: narrow field of view

The HUD's 60 deg comes from one constant, `UI_FIELD_OF_VIEW`, already used by the UI pass projection, the ray picking and the HUD quad [code]. It can become a value computed from the eyes' FOV.

Rule (maintainer, 2026-12-28): what the player may not know of must be inside the view (HUD, tutorial text, subtitles, screens the game opens itself). What the player opens keeps its standard size and is read by turning the head.

- [x] (2026-12-28) HUD angle from the eyes' view with 1.5 deg free at each edge: 32.2 deg high, 42 wide on the Aura, 60 on Quest. One value per frame (`uiFovUpdate` in `xr.c`) for the UI projection, picking and the HUD quad.
- [x] (2026-12-28) Per screen (`feXrScreenOpened` in `FEFlow.c`): front end, game menu, build, research, launch and sensors manager at the standard size; in the tutorial the last four fit the view, because its text is drawn over them. Fleet intel, objectives and the hyperspace roll call fit.
- [x] (2026-12-28) Captions always whole inside the view; on flat screens the subtitles move clear of its edges. XR and right-click menus at the standard size.
- [x] (2026-12-28) The modifier disc is drawn about 70 cm away and wholly inside the view (at the hand it was 39 deg high); picking still follows the hand's own movement.
- [x] (2026-12-28) XR menu > **HUD SIZE**: FIT / LARGE (HUD only), shown only in a narrow view. `debug.hw.uifov <deg>` tunes the HUD live.
- [ ] Text size: HUD text is about half as large as on Quest. Maintainer's verdict still open.
- [ ] Radial menu above the palm: 20 cm, taller than the view when closer than about 32 cm.
- [ ] Keep important cues off the view edges; check that the edge cut of large ships is acceptable.

**Done when**: everything the rule above names is visible without turning the head, or by a deliberate choice of LARGE.

### AU-4: bare hands without microgestures

Settled with the maintainer on the Aura (2026-12-28), as the default table for runtimes that offer no microgestures (`defaultCfgNoMicro` in `xrhands.c`; Quest keeps its own): middle pinch = camera on both hands, index pinch = actions, no fist.

| | Pointer hand | Modifier hand |
|---|---|---|
| Middle pinch | opened without moving: right click; moved: orbit | pushed / pulled: zoom; opened within 900 ms without moving: sensors manager |
| Index pinch | left button | held: Shift; dragged 8 cm: modifier disc (shows after 300 ms; a pointer click first keeps it Shift) |

Disc sectors: up focus on, up-right special, right **move**, down-right **next formation**, down force attack, down-left attack, left **focus**, up-left guard. Palm up (within 30 deg of level, 45 on Quest) opens the radial menu; palm facing the head + pinch is pause, held 600 ms the XR menu.

Pinch strengths measured with a guided recording: a relaxed hand reaches 0.95 (index) and 0.73 (middle), a real pinch 1.00. Thresholds on/off: index 0.97 / 0.85, middle 0.95 / 0.80. The tip distance does not separate them (1.1-1.3 cm relaxed).

All functions:

| Function | Quest | Aura default | Work |
|---|---|---|---|
| Point, click, box select, right-click, orbit, zoom, Shift, palm menu | as today | same | tuning |
| Sensors manager | modifier thumb tap | modifier quick middle pinch | done |
| Move | pointer thumb tap | modifier disc, right (also right-click menu) | done |
| Focus | pointer swipe forward | modifier disc, left | done |
| Next formation | modifier swipe right | modifier disc, down-right | done |
| Previous formation | modifier swipe left | none; pick the formation in the palm menu | - |
| Focus back / forward | modifier swipe back / forward | palm menu, MORE ring | small code |
| Game menu | pointer swipe back | palm menu, SAVE / LOAD, GAME MENU (on every device) | done |
| Esc / back | pointer swipe back | system Back if it arrives as `KEYCODE_BACK` (already mapped to Escape); else quick ring pinch | test, then small code |
| Pause, XR menu | left palm + pinch (Meta flag) | same; the runtime sets the flag here too | none |

- [x] (2026-12-28) Second default table, chosen by what the runtime offers (`htSourceMicroOffered()`); a player's own `xr-hands.cfg` still wins.
- [x] (2026-12-29) Thumb swipe rows hidden on the HANDS help page when there are no microgestures.
- [ ] System gesture guard: palm facing the head + index pinch on the primary hand belongs to Android XR (Launcher / Back / Recents). Ignore our pointer pinches while that palm faces the head.
- [x] (2026-12-28) Pinch thresholds, tap length, palm angle, disc drawn inside the view.
- [ ] Index margin is small (0.95 relaxed, 0.97 on): watch for false discs. The pointer hand uses the same thresholds but was not recorded.
- [ ] Ten minutes of free play: count missed and false gestures.

**Done when**: a mission can be played with hands only, every command is reachable, and false commands are rare enough for the maintainer to accept.

**Note**: Move and Focus change hands. This departs from the "strict per-hand mapping" of `hand-gesture-design.md`; approved by the maintainer on 2026-12-28 for devices without microgestures (AU-Q2).

### AU-5: gamepad (dropped)

Dropped by the maintainer on 2026-12-28 (AU-Q3). A gamepad has no pose, so aiming would have to follow the head, and constant head aiming makes players motion sick. Controllers come back only if a 6DoF tracked one is released for the Aura; the existing Touch bindings are the starting point then.

### AU-6: tutorial, help and text

- [x] (2026-12-29) Lesson text for bare hands, with and without microgestures, one text at a time, chosen by what the player uses at that moment (`xrhelp.c`). Either hand on a controller = controller text; a hand lost by tracking changes nothing; 0.3 s to controllers, 1 s to hands. Checked on the Quest.
- [x] (2026-12-29) Photorealistic gesture pictures (`engine/src/SDL/handpics/`, `xrhandpic.c`, import: `scripts/import-hand-pictures.py`): white arrows and a trail of the hand = the whole hand moves, orange arrow and a trail of the thumb = only the thumb moves. Checked on the Quest.
- [x] (2026-12-29) Help pages: only the hands' pages when there are no controllers; else the page of what is in use opens first. To check on the Aura.
- [x] (2026-12-29) Hint on first start on a device without controllers (`handshint=` in `xr-settings.cfg`). To check on the Aura.
- [x] (2026-12-29) XR menu > CONTROLS without controllers: LEFT-HANDED reworded, MIX HANDS AND CONTROLLERS hidden. To check on the Aura.
- [ ] Complete tutorial run with hands only on the Aura. There: the runtime accepts the Touch bindings although it has no controllers, so "no controllers" now comes from the device's feature list (`controllerHardware`); logcat should show `hands only 1`.

### AU-7: performance, polish, release

- [ ] Raise `targetSdk` from 32 to 34, so that Play Protect stops blocking the install; full Quest regression after it.
- [ ] CPU first: Quest is CPU-bound, and the Aura also tracks hands. Compare `perf` lines on both, then simpleperf and xtrace.
- [ ] GPU: `xtrace --gpu1` / `--gpu2 --counters` (two temporary device settings, restored after each measurement). Optional: `XR_ANDROID_performance_metrics`.
- [ ] Eye resolution default; follow `XR_ANDROID_recommended_resolution` if it fires.
- [ ] One-hour session: heat, battery, memory, suspend / resume.
- [ ] `INSTALL.md`, `README.md`, player scripts and the missing-data panel: Aura steps and neutral wording. XREAL: use the puck's left port for the computer.
- [ ] Release build on both devices. Announce Aura support as experimental in the first release.

**Done when**: 72 fps in the tutorial and normal missions; the mission 16 battle no worse than on Quest 3 (42-52 fps).

## 5. Later or optional

- Own thumb-swipe recognizer from joints: judge offline with the AU-1 recordings. Keep only with at least 90% detection and at most 1 false trigger in 10 minutes. Published results are 73-89% on cleaner data.
- Puck touchpad as a pointer, if AU-1 shows its events arrive.
- Tracked controllers, if XREAL or Google release some for the Aura: the Touch bindings may already work.
- Injected hand and head poses for automatic tests: a debug source behind `xrhandsrc.h`. Bring it forward if `xr_inject_input_cli` does not work, because the Aura has no equivalent of Meta's XR Operator.

## 6. Testing

- **Without wearing**: build, install, logcat, `debug.hw.xrcmd`, `debug.hw.headyaw`, screenshots, Perfetto. Screenshots can include the camera's view of the room: check before publishing any.
- **With the maintainer wearing it**: AU-1 (hand test and first look), AU-2 (rooms), AU-4 (free play), AU-6 (tutorial). Batch these into as few sessions as possible.
- **Quest regression after every stage**: starts immersive; Touch controllers, hands with microgestures and hand/controller switching; HUD at 60 deg; unchanged frame rate; missing-data panel.

## 7. Risks

| Risk | Likelihood | Response |
|---|---|---|
| Dimming is missing, weak or refused | medium | AU-2 fallback; decide after AU-1 whether the game is worth playing there |
| Hand tracking too unreliable for an RTS (30 Hz, mixed reviews) | medium | No other input to fall back on: go / no-go after the AU-1 hand test; then tuning, larger targets and the palm menu (AU-4) |
| HUD text too small at 40 deg | medium | LARGE option; larger fonts for key values |
| gl4es or the native paths misbehave on the new driver | low-medium | Existing switches (`debug.hw.rlnative` etc.) isolate the path |
| CPU too slow with tracking running | medium | Profile in AU-7; existing LOD and eye resolution settings |
| New manifest entries change behaviour on Quest | low | Quest check in AU-0; separate build flavours as fallback |
| System gestures or Back interrupt play | medium | AU-4 guard; autosave on pause as a later option |

## 8. Decisions

| # | Question | Recommendation / decision |
|---|---|---|
| AU-Q1 | One APK for Quest and Aura, or two? | **Decided 2026-12-28 (maintainer): one**, with a device capability module (`xr-device-caps-design.md`) that also has to fit a later AVP port. Split into flavours only if a store or system demands it |
| AU-Q2 | May Move and Focus go to the modifier hand on devices without microgestures? | **Decided 2026-12-28 (maintainer): yes**, on the modifier disc |
| AU-Q3 | Which input for Aura players? | **Decided 2026-12-28 (maintainer): bare hands.** No support for controllers without 6DoF tracking; no head-gaze aiming (motion sickness) |
| AU-Q4 | HUD: shrink to fit, or keep the size and turn the head? | **Decided 2026-12-28 (maintainer)**: the HUD fits by default, LARGE as an option; menus the player opens keep their size (AU-3) |
| AU-Q5 | Before or after the controller remapping (K0 / K1)? | **Decided 2026-12-28 (maintainer): the Aura port first** |

## 9. Sources

- Android XR OpenXR setup and manifest: https://developer.android.com/develop/xr/openxr/get-started
- Extensions: https://developer.android.com/develop/xr/openxr/extensions
- Dimming: https://developer.android.com/develop/xr/openxr/extensions/XR_ANDROID_global_passthrough_dimming
- Permissions: https://developer.android.com/develop/xr/permissions
- Quality guidelines: https://developer.android.com/docs/quality-guidelines/android-xr/immersive
- System gestures: https://support.google.com/android-xr/answer/16639048
- XREAL Aura FAQ and design guidelines: https://tutorials.xreal.com/docs/aura/troubleshooting/faq/ , https://tutorials.xreal.com/docs/aura/developers/app-design-guidelines
- xtrace: https://github.com/google/xtrace
- Related docs here: `xr-device-caps-design.md`, `hand-gesture-design.md`, `controller-remap-design.md`, `controller-mapping.md`
