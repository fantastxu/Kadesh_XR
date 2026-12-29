# XREAL Aura (Android XR) port plan

> Version: 2026-12-28 · Status: **AU-0 done (2026-12-28), next AU-1; the game has never run on the Aura** · Resume at the first unchecked task; tick it with date + commit.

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
| View (calculated) | wide: the 60 x 75 deg HUD fits | about 61 x 41 deg | Our HUD is 60 deg high and 75 deg wide: **it does not fit** |
| Tracked controllers | Touch | none documented for the Aura; the platform supports them in general [doc] | Hands only |
| Hands | joints, pinch, Meta aim data and microgestures | joints, pinch / aim / grasp; no microgestures; tracking about 30 Hz [device, doc] | 8 bindings are lost |
| Other input | - | puck touchpad; Bluetooth gamepads (Xbox, DualSense, XREAL's own) [doc] | Not used (AU-Q3) |

The view size is calculated from 70 deg diagonal at 16:10; the real per-eye FOV comes from `xrLocateViews` in AU-1.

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

- [ ] Install the debug APK, push the game data (`push-gamedata.sh`), start.
- [ ] Read from the log: extensions, blend modes, eye size, FOV, formats, `GL_EXT_clip_cull_distance`, `GL_EXT_sRGB_write_control`.
- [ ] Reach the main menu, then a mission. Check both eyes, colours, HUD and ray alignment, sound, pause / resume, taking the glasses off and on, recentering (X button on the glasses, 1 s).
- [ ] See whether system Back and the puck's touchpad reach the game (log tag `HWInput`), and in what form.
- [ ] Hand test (`debug.hw.handtest`, modes 1-3; steps advance over adb). New steps: ring and little pinch, palm-facing pinch per hand, the same pinch at chest, lap and view edges.
- [ ] Frame rate in the tutorial and the mission 16 battle (`Warp.script`), after 1 and 15 minutes (heat).
- [ ] Tools: does the glasses screenshot contain the immersive picture? Does `xr_inject_input_cli` reach an OpenXR app? Does rendering continue off the face?

**Done when**: a table of measured values replaces every [assumed] in this document, AU-2 to AU-4 are confirmed or changed, and the maintainer decides whether hand tracking is good enough to go on.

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
- [ ] Only if needed: brighter ambient light on ships and brighter dark text on see-through displays. Do not add a grey background: it would only veil the room.

**Done when**: ships and text are readable in normal room light. **Fallback** without dimming: brighter ships and text, and advice to play in a dim room.

### AU-3: narrow field of view

The HUD's 60 deg comes from one constant, `UI_FIELD_OF_VIEW`, already used by the UI pass projection, the ray picking and the HUD quad [code]. It can become a value computed from the eyes' FOV.

- [ ] HUD angle = the smaller of 60 deg and what fits the view with a margin. On the calculated Aura view that is about 40 deg high and 52 deg wide at 4:3. The value must be the same in all three places, or health bars and picking drift off the ships.
- [ ] Check text size: 960 lines over 40 deg is about 24 pixels per degree, against about 30 on the panel, so text gets smaller to the eye but stays sharp.
- [ ] XR menu > **HUD SIZE**: FIT / LARGE. LARGE keeps 60 deg and is read by turning the head.
- [ ] Refit the flat menus (quad 2.4 x 1.8 m at 2.2 m, about 57 x 44 deg), the XR settings menu, the radial menu, and captions (18 deg below the gaze, close to the lower edge). XREAL recommends the central 50 deg for main content.
- [ ] Keep important cues off the view edges; check that the edge cut of large ships is acceptable.

**Done when**: all HUD elements and menus are visible without turning the head, or by a deliberate choice of LARGE.

### AU-4: bare hands without microgestures

| Function | Quest | Aura default | Work |
|---|---|---|---|
| Point, click, box select, right-click, orbit, zoom, Shift, palm menu | as today | same | tuning |
| Sensors manager | modifier thumb tap | modifier quick middle pinch | config |
| Move | pointer thumb tap | modifier disc, right (also right-click menu) | config |
| Focus | pointer swipe forward | modifier disc, left | config |
| Next formation | modifier swipe right | modifier disc, down-right | config |
| Previous formation | modifier swipe left | none; pick the formation in the palm menu | - |
| Focus back / forward | modifier swipe back / forward | palm menu, MORE ring | small code |
| Esc / back | pointer swipe back | system Back if it arrives as `KEYCODE_BACK` (already mapped to Escape); else quick ring pinch | test, then small code |
| Pause, XR menu | left palm + pinch (Meta flag) | same shape, recognized from joints | small code |

- [ ] Second default table, chosen by `htSourceHasMicro()`; a player's own `xr-hands.cfg` still wins.
- [ ] Hide thumb swipe rows on the HANDS help page when there are no microgestures.
- [ ] System gesture guard: palm facing the head + index pinch on the primary hand belongs to Android XR (Launcher / Back / Recents). Ignore our pointer pinches while that palm faces the head.
- [ ] Tune for 30 Hz tracking: pinch thresholds, tap length, disc travel (try 5-6 cm instead of 8), disc drawn nearer the view centre.
- [ ] Ten minutes of free play: count missed and false gestures.

**Done when**: a mission can be played with hands only, every command is reachable, and false commands are rare enough for the maintainer to accept.

**Note**: Move and Focus change hands. This departs from the "strict per-hand mapping" of `hand-gesture-design.md` and needs the maintainer's approval (decision AU-Q2).

### AU-5: gamepad (dropped)

Dropped by the maintainer on 2026-12-28 (AU-Q3). A gamepad has no pose, so aiming would have to follow the head, and constant head aiming makes players motion sick. Controllers come back only if a 6DoF tracked one is released for the Aura; the existing Touch bindings are the starting point then.

### AU-6: tutorial, help and text

- [ ] Lesson text for hands without microgestures.
- [ ] Help pages: the HANDS page opens first when there are no controllers.
- [ ] Hint on first start on a device without controllers.
- [ ] XR menu > CONTROLS without controllers: LEFT-HANDED still talks about controllers, and MIX HANDS AND CONTROLLERS is shown.
- [ ] Complete tutorial run with hands only.

### AU-7: performance, polish, release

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
| AU-Q2 | May Move and Focus go to the modifier hand on devices without microgestures? | Yes; final answer after the AU-1 hand test |
| AU-Q3 | Which input for Aura players? | **Decided 2026-12-28 (maintainer): bare hands.** No support for controllers without 6DoF tracking; no head-gaze aiming (motion sickness) |
| AU-Q4 | HUD: shrink to fit, or keep the size and turn the head? | Fit by default, LARGE as an option |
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
