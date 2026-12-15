# Homeworld XR implementation plan

> Version: 2026-11-13 · Target platform: Meta Quest 3 (standalone) · Dev machine: MacBook Pro M3

## 1. Goals and scope

**Final goal**: a playable Homeworld 1 VR prototype on Quest 3. The player is inside a 3D space battlefield (or looks down on a "sand table") and selects and commands the fleet directly with the controllers.

**Nature of this plan**: technical research + prototype, not aimed at release.

**Out of scope**:
- Apple Vision Pro port (see section 9, a later evaluation item)
- Online multiplayer
- Cutscene movies (Bink video, already turned off at build time with `-Dmovies=false`)
- Public distribution of any APK containing game data

## 2. Current state (as of 2026-11-13)

| Item | Status |
|---|---|
| Source baseline | TenhauserGate (continuation of Gardens of Kadesh), as a git subtree in this repo's `engine/` |
| Android arm64 build | ✅ Links completely, commit `7e15044` |
| Debug APK | ✅ Runs on Quest 3, shows the main menu (2026-11-13) |
| Rendering | Old fixed-function OpenGL, runs on Quest through the GLES 1.1 compatibility layer in `glinc.h`; the tutorial's image and lighting are correct |
| Game data | ✅ From the maintainer's legal Steam copy, in place on both the Mac and the Quest |
| VR / OpenXR | ❌ None at all |

**Core technical constraint**: OpenXR on Quest only accepts an OpenGL ES 3.x (or Vulkan) context, while the game renderer depends on the fixed-function pipeline that only GLES 1.x has. **So "renderer modernization" is an unavoidable step before VR**, and the whole plan's critical path revolves around it.

## 3. Phase overview

```
Phase 0 Mac desktop baseline ──► Phase 1 Quest flat first frame ──► Phase 2 flat version playable
                                    │
                                    ▼
                         Phase 3 renderer modernization (GLES3)  ◄── critical path
                                    │
                                    ▼
          Phase 4a VR virtual cinema ──► Phase 4b stereo 3D scene ──► Phase 5 VR interaction design
                                                              │
                                                              ▼
                                                    Phase 6 performance and polish
```

| Phase | Content | Estimate (1 person) | Milestone |
|---|---|---|---|
| 0 | Mac desktop build running | 0.5–1 day | M0: in game on the Mac ✅ 2026-11-13 |
| 1 | First frame of the flat Quest version | 1–3 days | M1: main menu visible on Quest ✅ 2026-11-13 |
| 2 | Flat version playable | 1–2 weeks | M2: finish mission 1 on Quest |
| 3 | Renderer moved to GLES3 | 2–4 weeks | M3: GLES3 version looks like the original |
| 4a | VR virtual cinema mode | about 1 week | M4a: play on a big screen in VR ✅ 2026-11-13 |
| 4b | Stereo 3D scene | 2–3 weeks | M4b: stereo fleet visible in the headset |
| 5 | VR interaction prototype | 2–4 weeks | M5: finish a mission with VR controllers only |
| 6 | Performance and polish | 1–2 weeks | M6: stable 72 Hz |

**Total**: flat version about 2–3 weeks; full VR prototype about 2.5–4 months. Phases 2 and 3 can run in parallel.

### Route change (2026-11-13)

The panel mode input measurements (`Docs/input-controls.md` section 12) showed:
- A 2D panel app only receives a cursor, main-button clicks, thumbstick scrolling and the back key.
- Grip, thumbstick press and the menu button never arrive, and the hands can't be told apart.

So a controller mapping built in panel mode can only be a stopgap, and almost all of it would be redone for OpenXR. Changed to:

1. **Phase 3A**: move the game to a GLES 2/3 context with gl4es, first checking in panel mode that the image matches the current one (1–2 days).
2. **Phase 4a**: immersive OpenXR + virtual cinema big screen + **full controller input**. Input no longer builds on phase 2; the full version is done here directly with the OpenXR action system.
3. **Phase 3B + 4b**: our own shader layer, then stereo 3D. Whether gl4es can last until the first version of 4b (each eye rendered once) depends on how it goes.
   > 2026-11-21: gl4es held up through 4b (including drawing both eyes in one pass). 3B becomes replacing gl4es in stages: B hot paths on our own shaders (still through gl4es) → C hot paths straight to the driver, multiview → D move the other modules → E drop gl4es (ANGLE on the Mac), AppSW possible. Plan in `Docs/phase3b-plan.md`.
   > 2026-12-09: stage C complete (ship meshes, billboard/mesh/untextured particles, line particles, trails, engine glow sprites all go straight to the driver, batched, both eyes in one pass; the mission 16 battle incl. the `noLOD` worst case is basically 72 fps). The remaining scattered effects move into stage D. Next is stage D.
   > 2026-12-09: stage D item 1 complete (`e89c2ba8`): capital ship engine glows, point particles, untextured particles with texturing on go into the queue; the queue now uploads with several buffers and `SubData`; of the main view's effects only lit billboards (under 1 a frame) still go through gl4es.
   > 2026-12-10: stage D complete (D-2 to D-8; in every reachable state gl4es draws 0 times a frame). D-9 survey: state calls (115 GL entry points: matrices, enables, textures, answers to `glGet`, etc.) still go through gl4es; removing it needs our own state layer first. Stage E is re-split into E-1 to E-9, about 3-3.5 weeks, see `Docs/phase3b-plan.md` section 8 and `Docs/gl4es-removal-survey.md`.
4. **Phase 2**: drop the panel mode controller mapping; do the rest as planned (audio, saves, lifecycle, performance baseline, small rendering issues).

The gl4es integration work will be replaced in 3B, but 4a's OpenXR platform layer, frame loop, cinema layer and input mapping can all be used directly in 4b.

---

## 4. Phase 0: Mac desktop baseline

**Purpose**: a fast, trustworthy reference version. From then on, every "does the image look right" or "is the logic right" question is compared on the Mac first, without going into the headset every time.

**Tasks**
1. Prepare legal game data (the Steam/GOG Homeworld Remastered Collection contains the Classic version's data). Confirm the needed files following TenhauserGate's `documentation/` (`Homeworld.big`, `Update.big`, music and speech, etc.).
2. Build TenhauserGate natively on the M3 following `Mac/BUILD.md` (`main` branch, not `android-port`).
3. ~~Capture reference images~~: postponed to the start of phase 3. The Mac desktop version will stay around and can be compared live at any time; by then it will also be clearer which scenes to capture.

**Acceptance**: on the Mac, a mission can be entered and played normally.

**Status**: ✅ done 2026-11-13. Built natively with meson (`scripts/build-mac.sh --run`); the tutorial is playable; lesson saves, loading and quitting all work. Fixed 5 problems along the way, details in `Docs/devlog/2026-11-13.md`.

**Risk**: data file version doesn't match the engine (Remastered has a different directory layout). Countermeasure: check the GoK docs on data versions.

## 5. Phase 1: first frame of the flat Quest version

**Purpose**: verify that the GLES 1.1 compatibility layer actually works on real hardware, and solve the basic Android runtime problems once.

**Tasks**
1. **One-step build and deploy script**: chain meson build → copy `libmain.so` → gradle packaging → `adb install` → `adb logcat` into one script. The Mac has no Quest Link, so iteration speed depends entirely on it.
2. **Log redirection**: the game logs with `printf`, which is invisible on Android. In the Android build, redirect stdout/stderr to `__android_log_print` (or a pipe plus a forwarding thread). This is the prerequisite for all later debugging.
3. **Data path**: on Android, use `SDL_AndroidGetExternalStoragePath()` pointing at `/sdcard/Android/data/<package name>/files/`, and push game data with `adb push`. Don't put the data into the APK (large, and a copyright matter).
4. **Quest dev environment**: turn on developer mode on the Quest, install Meta Quest Developer Hub (has a Mac version).
5. **Fix runtime problems**: expected to be concentrated in the compatibility layer, including:
   - the compatibility layer's state is one copy per `.c` file (`static`), so state may be inconsistent when `glBegin/glEnd` are called across files
   - the vertex buffer is a fixed 16K floats; complex scenes may overflow
   - whether `glGenerateMipmapOES` is available on the Quest driver
   - screen resolution and aspect ratio (the game UI is designed for 640×480)

**Acceptance**: Quest shows the main menu as a 2D panel app, and `logcat` shows the game log.

**Status**: ✅ done 2026-11-13. Logging and data path are in `engine/src/SDL/android_glue.c`; data is pushed with `scripts/push-gamedata.sh`; the package name became `org.homeworldxr.homeworld` (`me.bowie.kadeshxr` since 2026-12-14). On the device, fixed buffer swapping (on Android SDL manages EGL) and the portrait panel. Meta Quest Developer Hub was not installed; adb is enough. Input, in-mission rendering and the compatibility layer's other hidden problems are left to phase 2.

## 6. Phase 2: flat version playable

**Purpose**: make the game fully playable on Quest as a flat app, proving that every subsystem except rendering (audio, input, saves, timing) works on Android.

**Tasks**
1. **Input**: in a flat Quest app the system turns the controller ray into touch or mouse events (which one needs measuring). Homeworld relies on the right mouse button, middle button, wheel and many keyboard shortcuts, so:
   - first connect a Bluetooth keyboard and mouse, to confirm the game logic itself is fine
   - then map Quest controller buttons to right button, wheel and common shortcuts (groups, move, attack, sensors view)
2. **Audio**: check SDL audio's sample rate and buffer configuration on Android; check for crackling or latency.
3. **Saves and config**: write paths move to the app's private directory.
4. **Lifecycle**: when an Android app goes to the background, pauses or resumes, the GL context may be lost; handle it or at least don't crash.
5. **Performance baseline**: frame rate and CPU usage with OVR Metrics Tool, as the baseline for later phases.

**Acceptance**: finish mission 1 (Kharak system) on Quest.

**Note**: this phase's result has value in itself: "a Homeworld you can play in a Quest". But it isn't VR, and later phases don't depend on its input mapping part.

**Change (2026-11-13)**: task 1's controller mapping is cancelled and moved to phase 4a with OpenXR (see section 3, "Route change"). Task 4, lifecycle, is handled: fixed a missing `break` in `main.c`; after sleep and wake-up image and sound come back, and the GL context is not lost.

## 7. Phase 3: renderer modernization (critical path)

**Purpose**: replace the fixed-function pipeline with GLES 3 + shaders. This is a hard prerequisite for OpenXR.

### 3.1 Choosing the approach (1–2 days of technical validation first)

| Approach | How | Pros | Cons |
|---|---|---|---|
| **A. gl4es** | Bring in an open-source translation library that translates old GL calls to GLES 2/3 | Smallest change, could run within days | Black box, performance overhead; unclear whether it works with OpenXR's ES3 context and multiview; limits later stereo rendering work |
| **B. Our own fixed-function emulation layer** | Building on the existing compatibility layer in `glinc.h`, reimplement with shaders the matrix stack, lighting, fog, texture blending etc. that the game actually uses | Fully under control, easy to add stereo rendering and multiview later; only the subset the game really uses needs implementing | Lots of work; every fixed-function state has to be checked one by one |
| **C. Rewrite the render layer** | Change `render.c`, `prim2d.c`, `prim3d.c`, `Mesh.c` etc. to a modern VBO + shader architecture | Best performance, cleanest code | Most work, widest change, easy to introduce visual differences |

**Decision (2026-11-13)**: use approach A as a stopgap, starting validation now; approach B is postponed until before phase 4b.

**Recommendation**: spend 1–2 days validating approach A first. If it works with an ES3 context, use it as a stopgap and get to phase 4 as soon as possible, with approach B as the long-term direction. If A doesn't work, go straight to B. Consider approach C only if the performance bottleneck really is in the renderer.

### 3.2 Task breakdown for approach B

1. **Inventory of fixed-function use**: grep for all `glEnable/glDisable`, `glLight*`, `glMaterial*`, `glFog*`, `glTexEnv*`, `glMatrixMode`, `glPushMatrix/glPopMatrix`, `glAlphaFunc` etc. calls, and collect the set of state the game actually depends on.
2. **Matrix stack**: implement the modelview/projection/texture matrix stacks on the CPU, passed to the shader as uniforms at each draw. This is also where phase 4b plugs in to replace the camera matrices.
3. **Uber-shader**: one vertex shader plus one fragment shader, with uniforms or macros switching lighting, fog, texturing, alpha test, etc.
4. **Vertex data**: change the compatibility layer's client arrays into dynamic VBOs updated every frame (or a ring buffer).
5. **Extension mapping**: point `glinc.h` at the GLES 3.0 headers, replacing ES1-only things like `GL_*_ARRAY`, `glVertexPointer`.

### 3.3 Development and verification

- **Develop on the Mac with ANGLE**: ANGLE provides GLES 3 on top of Metal. Most development and comparison can then be done locally on the Mac, without deploying to the headset every time.
- **Image comparison**: compare one by one against the reference images captured in phase 0 (main menu, combat, effects, sensors view, dust clouds and background).
- Finally confirm on the flat Quest version.

**Acceptance**: on the Mac (ANGLE) and the flat Quest version, GLES3 rendering basically matches the original, with no GLES1 dependency (no longer linking `libGLESv1_CM`).

**Risk**: particles, effects, dust clouds, background starfield and other subsystems may each call GL directly, scattered around `src/Game/` (e.g. `Particle.c` and `HS.c` are known to use the GLES compatibility macros). The inventory must cover all of `src/`, not just `src/SDL/`.

## 8. Phase 4: OpenXR integration

### 4a. Virtual cinema mode (about 1 week)

**Purpose**: see the game in a VR headset with the least work, and set up the OpenXR infrastructure first.

**Tasks**
1. **Platform layer**: keep SDL's audio, input and threads, but the window and GL context are managed by OpenXR:
   - create an ES 3 context with EGL and bind it to the OpenXR session through `XR_KHR_opengl_es_enable`
   - bring in the Khronos OpenXR loader (the standard loader works on Quest)
   - declare the VR-related category and feature in AndroidManifest
2. **Frame loop**: `xrWaitFrame` → `xrBeginFrame` → render → `xrEndFrame`, connected to the game's main loop.
3. **Cinema image**: the game renders as usual into an offscreen texture (FBO), which then becomes an OpenXR swapchain quad layer, shown as a big screen floating in front of the player.
4. **Input**: read every button and thumbstick on both controllers with the OpenXR action system and build a full mapping: the right hand's ray pointing at the big screen becomes mouse coordinates, the left hand handles modifier keys (plan in `Docs/input-controls.md`, mapping design to be written). Hand gestures come after controllers.

**Acceptance**: wearing the Quest 3, the game can be played normally on the virtual big screen.

**Status**: ✅ done 2026-11-13. Platform layer, frame loop, virtual big screen and full controller mapping are in `engine/src/SDL/xr.c`; mapping plan in `Docs/controller-mapping.md`. The maintainer finished all 12 tutorial lessons using controllers only. Left over: radial menu (groups, tactics and other rare actions), an in-game left-handed option, hand gestures, big screen position/size adjustment and recentering.

### 4b. Stereo 3D scene (2–3 weeks)

**Detailed task list and progress: `Docs/phase4b-plan.md`** (4b-1 … 4b-12, done in order, can be interrupted and resumed).

**Status**: ✅ done 2026-12-09 (all tasks in `phase4b-plan.md` done). ✅ M4b reached 2026-11-14: in stereo mode (enabled by putting an `xr-stereo` file in the data directory) the headset shows a stereo fleet, looking around works, thumbstick rotation and zoom work as before, the UI is on a screen in front of the chest.

**Purpose**: really "enter" Homeworld's 3D space.

**Tasks**
1. **Camera replacement**: the game's 3D scene view/projection matrices use each eye's pose and field of view from OpenXR (`xrLocateViews`). The hook is the matrix stack implemented in phase 3.
2. **World scale**: decide how to present it (needs prototype comparison, see phase 5):
   - **Sand table mode**: the whole battlefield shrunk to table size; the player looks down and can walk around it. Closer to RTS habits, low motion sickness risk
   - **In space**: 1:1 or near-real scale, the player floats among the fleet. Very immersive, but hard to get an overview
3. **Two-eye rendering**: start with the simplest approach (render once per eye); once it works, switch to `GL_OVR_multiview2`, one draw outputting both eyes, saving about half the draw call overhead.
4. **2D UI separation**: the game's HUD and menus are drawn in screen coordinates; they need to be split out into their own texture and placed in space as a quad layer (e.g. floating near the hand), not laid directly over the stereo image.
5. **Background**: the starfield and nebula background must be set to "infinitely far", with no parallax between the eyes.

**Acceptance**: in the headset the fleet and battlefield are stereo, and the image is stable when the head moves, without obvious tearing or judder.

## 9. Phase 5: VR interaction design (2–4 weeks, iterative)

This is the most interesting part of the project for research: **how RTS interaction carries over to VR**. The original Homeworld is a real 3D RTS (with its unique "plane + height" move command), a natural fit for 6-DoF VR controllers.

**Interactions to validate with prototypes**

| Action | Original | VR candidates |
|---|---|---|
| Select units | Mouse click, box select | Controller ray click; hold the trigger to drag a 3D selection box or sphere |
| Move command | Move disc: pick the plane position first, hold Shift for height | Point at the target directly in 3D space with the controller (natural 6DoF) |
| Camera control | Mouse drag to rotate, wheel to zoom | Grab the world with both hands to scale, rotate, pan (like Google Earth VR) |
| Formation and command menus | Keyboard shortcuts, right-click menu | Wrist menu or controller radial menu |
| Sensors view | Space to toggle | The whole sand table switches to a tactical view |
| Build and research | Full-screen 2D screens | Floating panels (reusing 4a's quad layer) |

**Method**: for each interaction build the smallest usable version first, test it in the headset ourselves, record usability and comfort, then decide which to keep.

**Comfort rules**: the program never moves the player's viewpoint on its own; the world moves only when driven by the player's hands; offer comfort rotation options (snap turning).

**Optional**: hand tracking (no controllers, grab directly with the hands).

**Extension (designed 2026-12-05, not started)**: head gaze + hand gestures + voice commands, aiming to finish a mission without controllers. Plan in `Docs/controller-free-input-design.md`. **Hand gestures split out (2026-12-15)**: both hands replace both controllers, designed on their own ahead of gaze and voice (postponed), in `Docs/hand-gesture-design.md` (draft; first step H0 = recognition test in the headset).

**Acceptance**: finish mission 1 with VR controllers only, no keyboard or mouse at all.

## 10. Phase 6: performance and polish (1–2 weeks)

- **Frame rate target**: stable 72 Hz, aiming for 90 Hz
- **Tools**: OVR Metrics Tool (performance overlay in the headset), Android GPU Inspector (available on the Mac; its Quest support needs testing), Perfetto
- **Optimizations**:
  - multiview (if phase 4b hasn't done it yet)
  - fixed foveated rendering (OpenXR extension `XR_FB_foveation`)
  - merge draw calls, fewer state changes per frame
  - decouple the game logic rate from the render rate (the original logic runs on a fixed tick; needs confirming)
- **Stability**: long runs, mission changes, pause and resume

## 11. Cross-cutting matters

### 11.1 Development workflow
- **Rule**: anything that can be verified on the Mac never goes to the headset. Game logic on the Mac desktop build, GLES3 rendering on the Mac + ANGLE; only VR-related things on the device.
- **One-step script**: build → package → install → view logs, ideally in one command.
- **Optional later**: if VR interaction debugging iterates too slowly, consider a Windows machine running Quest Link (needs an extra Windows OpenXR build).

### 11.2 Version control
- The `Homeworld_XR/` root is currently not a git repo. Suggest forking TenhauserGate into our own private remote (GitLab or a GitHub private repo) and keeping branches like `android-port` on the fork.
- The APK project, cross file template and build scripts in `android-deps/` should be under version control too (e.g. in the fork's `android/` directory); SDL2 source and build output need not be.
- Push nothing upstream unless we decide to give back to the community.

### 11.3 Legal and copyright
- The Homeworld source is under Relic's REULA (not an open-source licence); TenhauserGate is MIT on top of the REULA. Personal research use is fine; **public release or commercial use must be re-evaluated first**.
- Game data may only come from a legal copy, is pushed only to our own devices, is not packed into the APK, and is not distributed.
- "Homeworld" is a trademark; never use it as this project's name in any public channel.
- 2026-12-14 release preparation (still not public): public project name **Kadesh XR** ("a VR port of Homeworld (1999)"), app ID `me.bowie.kadeshxr`; our code is declared MIT (`engine/COPYING.MIT`), the whole stays under the REULA; done so far: `README.md`/`INSTALL.md`/`THIRD_PARTY_NOTICES.md`, `scripts/check-no-gamedata.sh`, a signed release build (`build-android.sh --release`), the missing-data panel. The first release carries no game data; players bring their own legal Steam copy. When and where to go public is the maintainer's decision.

## 12. Risk register

| Risk | Likelihood | Impact | Countermeasure |
|---|---|---|---|
| The GLES1 compatibility layer has many problems on real hardware | Medium | Medium | Phase 1 only aims for a first frame; if there are too many problems, move to phase 3 early |
| gl4es incompatible with OpenXR / multiview | Medium | Medium | 1–2 days of validation before phase 3; if it fails, take approach B |
| Fixed-function use scattered over the whole code base | High | Medium | Phase 3 starts with a full inventory, then estimates time |
| Game logic coupled with rendering, camera hard to replace | Medium | High | Phase 3's matrix stack takes over all matrices; read and understand the camera module before phase 4b |
| 2D UI mixed with 3D rendering, hard to separate | Medium | Medium | 4a cinema mode as the fallback; UI can be split one screen at a time |
| RTS information overload and fatigue in VR | High | High | This is exactly the research goal; iterate in phase 5 |
| Quest not fast enough | Low | Medium | The original geometry is very simple; multiview and foveated rendering as fallbacks |
| No Quest Link on the Mac, slow iteration | Certain | Low | Scripted deployment; verify locally on the Mac as much as possible |

## 13. Open decisions

| Decision | When | Basis |
|---|---|---|
| Renderer approach (gl4es / own emulation layer / rewrite) | ✅ 2026-11-13: gl4es as a stopgap first, own shader layer before 4b | Panel mode input is limited, get into OpenXR as early as possible |
| World presentation (sand table / in space / switchable) | Phases 4b–5 | Prototype tests in the headset |
| Whether a Windows + Quest Link dev setup is needed | Middle of phase 5 | Whether iteration speed becomes the bottleneck |
| Whether to evaluate Apple Vision Pro | After phase 3 | If the renderer is rewritten into a modern architecture, porting to Metal (or ANGLE on Metal) gets much cheaper |
| Apple Vision Pro and phase 3B-E (2026-12-10) | When AVP is actually done | visionOS has only Metal (no OpenGL / OpenGL ES); immersive images are rendered through Compositor Services into its Metal textures; gl4es only translates desktop GL to GLES and can't run without a GLES driver underneath. So before AVP, stage E must be done first (all of the game's GL calls go through our own state layer), then a Metal backend for the render layer (shaders converted to MSL, buffers/textures/pipeline state as Metal objects), with no change to game code. Could first spend 1-2 days checking whether ANGLE runs on visionOS and connects to Compositor Services: if it does, use ANGLE as a stopgap first. Stage E is currently on hold (the frame rate already meets the target); the plan is in `phase3b-plan.md` section 8. |

## 14. Next steps

1. ~~Prepare legal game data, finish phase 0~~ ✅
2. ~~One-step build and deploy script, Android log redirection~~ ✅
3. ~~Quest 3 developer mode, adb~~ ✅ (Meta Quest Developer Hub not installed, adb is enough)
4. ~~M1: main menu visible on Quest~~ ✅
5. Phase 3A: bring in gl4es, verify the image in panel mode.
6. Phase 4a: OpenXR platform layer + virtual cinema + full controller input.
