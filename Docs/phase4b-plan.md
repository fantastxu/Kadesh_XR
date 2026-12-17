# Phase 4b: stereo 3D — task breakdown

Goal: the fleet appears in stereo in the headset, and turning the head looks around the scene; the UI and pointing still work in 3D mode.

## How to continue

- Do the tasks in numbered order. When a task is done, do three things:
  - tick its checkbox;
  - write the date and commit hash;
  - record findings and decisions in that day's dev log.
- When a new session starts, continue from the **first unticked task**. If work stopped inside a task, write under that task's "Progress" which step was reached and what comes next.
- After each task the game must still be playable: until 3D mode is finished, the virtual cinema mode (4a) must stay available as a fallback.
- No multiview before 4b-11. First get it working with "render once per eye".

## Current state survey (2026-11-13)

- Per-frame rendering: `rndRenderTask` (`SDL/render.c`) clears the screen, then calls `regFunctionsDraw()` to draw all regions in turn. The main view region's draw function is `mrRegionDraw` (`SDL/mainrgn.c`). It first calls `rndMainViewRender(mrCamera)` to draw the 3D scene, then switches to 2D with `primModeSet2()` and overlays health bars, selection boxes, move lines, etc. After that the taskbar, menus and other regions are drawn. **3D and 2D are drawn interleaved in the same pass.**
- Projection and camera: `rndMainViewRenderFunction` sets the matrices with `rgluPerspective(camera->fieldofview, ...)` plus `rgluLookAt(eye, lookat, up)`, then reads them back with `glGetFloatv` into `rndCameraMatrix` / `rndProjectionMatrix`, which other code uses to project 3D coordinates to the screen.
- 12 places set a projection: 6 in `render.c` (background, main view, planets, effects, etc.), 3 in `rglu.c`, 1 each in `ShipView.c`, `Sensors.c`, `KAS.c`.
- 15 files, about 57 places, read back the camera/projection matrices. The heaviest users are `render.c` (19), `PiePlate.c` (11), `Sensors.c` (6), `Clipper.c` (4).
- The camera is an orbit camera around a focus point (`Camera.c`: `angle`, `declination`, `distance`), in game units (roughly metres).

## Render flow (4b-1 survey result)

### Call graph

```
rndRenderTask                                   SDL/render.c, once per frame (task scheduler)
├─ speechEventUpdate / subTitlesUpdate         [side effect]
├─ glClear (cleared to black when lmActive)
├─ regFunctionsDraw()                           calls each region's draw function in reverse registration order
│   ├─ mrRegionDraw                             SDL/mainrgn.c, main view
│   │   ├─ mrFrameCounter++                     [side effect]
│   │   ├─ ccControl(mainCameraCommand)         [side effect] camera movement/joystick input takes effect here
│   │   ├─ rndMainViewRender(mrCamera)          ═══ 3D ═══ rndMainViewRenderFunction
│   │   │   ├─ rgluPerspective(camera->fieldofview, rndAspectRatio) + rgluLookAt(...)
│   │   │   ├─ glGetFloatv → rndCameraMatrix / rndProjectionMatrix
│   │   │   ├─ rndBackgroundRender               its own rgluPerspective (btgFieldOfView)
│   │   │   ├─ stars, planets (rndRenderAHomeworld), world effects (rndRenderAWorldEffect)
│   │   │   ├─ each ship/derelict/resource: lodLevelGet, mesh, trails, ETG effects, cloud lightning
│   │   │   ├─ selCircleCompute(&rndCameraMatrix, &rndProjectionMatrix, ...)
│   │   │   │     → writes each object's selCircleX/Y/Radius/Depth (screen coordinates)
│   │   │   └─ rndPostObjectCallback() (move disc piePointSpecDraw) set to NULL after the call [side effect]
│   │   ├─ mouseCursorTextDraw                  ═══ 2D ═══ everything below is in screen coordinates
│   │   ├─ toAllShipsDraw / toLegendDraw        tactical overlay (reads selCircle)
│   │   ├─ selSelectedDraw / selSelectingDraw   health bars, selection boxes (read selCircle)
│   │   ├─ objectiveDrawStatus / kasfPopupTextDraw / NIS text cards
│   │   ├─ formation name display; formation selection timer expires → clWrapFormation + speech  [side effect: issues an order]
│   │   ├─ big messages, sensor tick text
│   │   ├─ pieLineStippleCounter += ...         [side effect] move line dash animation
│   │   └─ NIS fade to/from black, white flash (full-screen 2D rectangles)
│   ├─ taskbar tbButtonDraw, info panel ioShipListDraw, chat
│   ├─ tutorial region tutRootDrawFunction / tutDraw* (incl. arrows pointing at ships, reads matrices)
│   └─ front-end screens fe*Draw (build/research/launch managers, menus), among them:
│       ├─ ship preview svShipViewRender (ShipView.c, its own viewport and projection)
│       └─ sensors manager smViewportRender (Sensors.c, its own camera smCamera and projection)
├─ soundEventUpdate                             [side effect]
├─ subtitles, tutDrawTextPointers (tutPointersDrawnThisFrame)
├─ mouseSelectCursorSetting / mouseSetCursorSetting / mouseDraw   cursor
├─ version string, screenshot, rndFillCounter--               [side effect]
└─ rndFlush() (controlled by mainReinitRenderer / animaticJustPlayed / feDontFlush)
     └─ xrPresentFrame() (4a)
```

### Side-effect list: must run only once when a frame is drawn in several passes

| Location | Content | Suggested handling (4b-2) |
|---|---|---|
| `rndRenderTask` | `speechEventUpdate`, `subTitlesUpdate`, `soundEventUpdate`, `rndFillCounter--`, screenshot, `rndFlush` counters | Put in the "once per frame" part |
| `mrRegionDraw` | `mrFrameCounter++`, `ccControl()`, formation selection expiry issuing an order, `pieLineStippleCounter`, multiplayer disconnect message timeout | Run only in the first pass (or a designated pass) |
| `rndMainViewRenderFunction` | `rndPostObjectCallback` set to NULL after use; `cloudRenderAndUpdateLightning` countdown decrement; `mouseCursorObjPtr` reset; `renderedLODs` and statistics | Clear the callback only at the end of the frame; update lightning only in the first pass |
| `cmShipInfoDraw` (ConsMgr.c) | `cmRenderEverythingCounter--` | Full-screen screens use cinema mode (4b-9), not drawn in several passes |
| Tutorial | `tutPointersDrawnThisFrame` | Reset at the end of each frame, already the case |
| Trails `trailDraw` / `mistrailDraw` | Whether trail points are updated while drawing: to be confirmed | 4b-2 test: drawing twice must not change trail length or speed |

### Matrix code by category

**A. Main view 3D: must be handled per eye** (4b-4)
- Projection/camera setup: `rndMainViewRenderFunction` (`render.c:2500/2536`), `rndBackgroundRender` (`1379/1416`, the background uses only the eye's rotation), `rndRenderAHomeworld` (`1810`), `rndRenderAWorldEffect` (`1846`). All 4 call `rgluPerspective(fov, rndAspectRatio, ...)`; replacing that with "the current eye's projection" is enough.
- Use of read-back matrices in 3D:
  - `render.c`'s `rndBillboardEnable`, `selCircleCompute`;
  - `Light.c`'s `lightPositionSet`;
  - `Mesh.c`'s `meshSpecObjectRender` / `meshMorphedObjectRender`;
  - `ETG.c`'s `etgEffectDraw`, `Particle.c`'s `partPerformHacking`;
  - `Nebulae.c`'s `nebDrawChunk2` / `nebDrawTendril`, `Clouds.c`'s `ellipsoid_render`;
  - `Clipper.c`'s `clipPointToScreen` / `clipBBoxIsClipped` (culling);
  - `HS.c`'s `hsContinue` (hyperspace);
  - `PiePlate.c` (move disc, called by `rndPostObjectCallback`).

  All of this code reads back the current matrices after the projection is set, so **as long as the matrices in each eye's pass are already that eye's, it is automatically correct**; no need to change them one by one.
- Culling: `Clipper.c` culls with the current eye's projection. The eyes' field of view is larger than the game's, so 4b-4 must confirm no object is wrongly culled.

**B. 2D overlays on the main view: automatically correct when drawn in the eye pass** (4b-7)
- `selSelectedDraw`, `selSelectingDraw`, `toAllShipsDraw`: read the just-computed `selCircle*`.
- `tutDrawTextPointers` (Tutor.c), `pieDistanceReadoutDraw`: read the matrices to project 3D points to the screen.
- The remaining pure screen UI (target status, popup text, formation name, big messages, subtitles, cursor, taskbar, tutorial panel, menus) belongs to the UI layer (4b-6).

**C. Full-screen screens: have their own camera or projection, use the cinema mode fallback** (4b-9)
- `Sensors.c`'s `smViewportRender` (sensors manager), `ShipView.c`'s `svShipViewRender` (ship preview in the build/research managers), `Animatic.c` (cutscene movies), `KAS.c`'s `kasDebugDraw` (debug).

**D. Unrelated to stereo rendering**
- `rndShipVisible` / `rndShipVisibleUsingCoordSys`: used by mission scripts and sensors to decide "is the ship on screen"; each call sets the matrices from the game camera itself and restores them afterwards. Keep them based on the game camera, not per eye.

### Impact on later tasks (key)

1. **Click picking depends on selection circles computed by the last draw**. `Select.c`'s `selSelectionClick` and box selection read `selCircleX/Y/Radius` directly; these values are computed during 3D drawing by `selCircleCompute` with the matrices current at the time. In stereo mode the last pass is the right eye, so picking would be offset. So 4b-8 needs to compute the selection circles once more after all eye passes, with the "middle eye" matrices, compute only, no drawing.
2. **Health bars and selection boxes are in the right place as long as they are drawn in the same pass as the 3D**, because they read the selection circles just computed in that pass. So 4b-7's approach: keep these overlay elements of `mrRegionDraw` in the eye passes, not in the UI layer.
3. **`ccControl()` must run only once per frame**, otherwise the stick camera turn speed doubles. 4b-2 has to move it from `mrRegionDraw` to the once-per-frame part, or run it only in the first pass.
4. **The move disc callback is cleared after its first use**. 4b-2 has to clear it only at the end of the frame, otherwise the second eye doesn't see the move disc.
5. All projection setups are based on `camera->fieldofview` and `rndAspectRatio`, so 4b-4 can use a single common hook: a global "current eye projection" switch checked by the few `rgluPerspective` call sites.

## Tasks

### 4b-1 Render flow survey (documentation, about half a day) ✅ 2026-11-13
- [x] Draw the call graph from `rndRenderTask` through `regFunctionsDraw` to each region's draw function, marking which draw 3D and which draw 2D.
- [x] List every projection setup and matrix read-back, in four categories (see "Matrix code by category" above).
- [x] List code with side effects during drawing (see "Side-effect list" above). Whether trails update while drawing is left to a 4b-2 test.
- **Acceptance**: this document gains a "Render flow" section; later tasks can change code straight from the lists.

### 4b-2 Framework for several passes per frame (about 1 day) ✅ 2026-11-13
- [x] The drawing part of `rndRenderTask` becomes a loop over `rndPassCount` passes (`rndPassIndex` is the current pass, declared in `render.h`).
  - Only in pass 0: `soundEventUpdate`, `rndFrameCount++`, cursor style setting.
  - Only in the last pass: screenshot, `rndFillCounter--`.
  - `tutPointersDrawnThisFrame` reset at the start of each pass.
- [x] `mrRegionDraw`'s side effects run only in pass 0: `mrFrameCounter++`, `ccControl()`, formation selection expiry issuing an order, move line dash counter, disconnect message timeout, `feRenderEverything`'s clearing logic.
  - The move disc callback needs no change: `mrRegionDraw` sets it again at the start of every pass.
  - The cloud lightning countdown decrements only in pass 0.
  - Trails confirmed safe: the counter decrements in `trailUpdate` (game logic); the state changes during drawing can safely run repeatedly.
- [x] `xr.c` switches to a three-step protocol:
  - `xrFrameBegin()`: wait for and begin a frame, update input, return how many passes to draw this frame;
  - `xrPassEnd(pass)`: blit the window framebuffer to this pass's swapchain;
  - `xrPresentFrame(1)`: at the end of the task copy the last pass and submit.

  In addition, `xrFrameFinish()` submits the frame when the flush was skipped. Flushes outside the task (e.g. `rndClear`) go through `xrPresentFrame(0)`, each as a frame of its own. One swapchain per pass (`XR_MAX_PASSES` = 2).
- [x] Debug switch: with an `xr-debug-2pass` file in the data directory, two passes are drawn and shown side by side as two small screens. The cursor is still converted by the single-screen region, so it is off; ignore that when testing.
- **Acceptance result**:
  - Single-pass mode is exactly the same as before.
  - In two-pass mode both screens show the same content; game speed, camera speed and sound are all normal (confirmed by the maintainer).
  - The Mac build still compiles.

### 4b-3 Stereo swapchains and projection layer (about 1 day) ✅ 2026-11-13
- [x] `xrEnumerateViewConfigurationViews`: get each eye's recommended resolution and take 70% (`EYE_RESOLUTION_SCALE`). Quest 3 recommends 1680×1760; 1176×1232 is used, same format as the cinema big screen (sRGB).
- [x] One swapchain per eye (`eyeTargets`). `xrFrameBegin` calls `xrLocateViews` (LOCAL space) to get each eye's pose and field of view, stored in `eyeViews`; `endFrame` submits an `XrCompositionLayerProjection` as the bottom layer, with the cinema big screen's quad layer on top.
- [x] Test content (debug switch `xr-debug-stereo`): left eye cleared dark red, right eye dark blue. Also fixed markers on a sphere of radius 4 m in LOCAL space (one every 20°, three rows at elevation 0°/±20°), to verify the pose and field-of-view maths.
  - `projectToEye()` projects a world point to pixels using the eye pose and asymmetric field of view; 4b-4 can compare against it when building the projection matrix.
  - Without the debug switch no projection layer is submitted; the image is the same as 4a.
- **Acceptance result**: the two eyes have different background colours (confirmed by screenshot); markers stay fixed in space when turning the head; both eyes fuse into a single marker with a sense of distance of about 4 m; walking gives parallax; cinema big screen and controls work as usual (confirmed by the maintainer).

### 4b-4 Camera takeover: main view rendered per eye (about 1–2 days) → milestone M4b ✅ 2026-11-14
- [x] In the eye render passes, `rndMainViewRenderFunction` and `rndBackgroundRender` use the XR matrices:
  - Projection matrix: in eye passes `rndPerspective()` builds an asymmetric frustum from the four tangents of `xrEyeFrustum()`; near and far planes keep the game's values. The main view, background, planets and world effects, 5 places, all use it; `rndShipVisibleUsingCoordSys` keeps the game camera.
  - View matrix: `rndEyeViewApply()` multiplies by `xrEyeViewMatrix()` (the inverse of the eye's pose in LOCAL space, translation converted to game units) before `rgluLookAt`.
  - First world scale: the camera focus point is always shown `RND_XR_FOCUS_DISTANCE_M` = 2 m ahead, i.e. "game units per metre" = camera distance / 2, which follows zoom automatically. Tuned in 4b-5.
- [x] `rndCameraMatrix` / `rndProjectionMatrix` are read back in each pass separately (existing code, no change needed).
- [x] The background starfield and nebulae use only the eye's rotation (`rndEyeViewApply(camera, TRUE)`, translation times 0). Before this, after zooming out a small head movement pushed the background sphere thousands of units away and part of it was clipped, leaving black broken faces.
- [x] No 2D in eye passes:
  - Pass order is left eye, right eye, full pass (screen). `rndFirstFullPass` is the first full pass.
  - Eye passes are handled by `rndRenderEyePass()`: viewport is the window's bottom-left 916×960, and only `regFunctionsDrawOnly(mrRegionDraw)` is called. `mrRegionDraw` returns once the 3D is drawn.
  - Side effects before the 3D (`ccControl` etc.) run in pass 0; side effects after the 3D run in the full pass.
  - The full pass is drawn last, so the selection circles used for picking come from the screen's view, and picking on the screen works as usual.
- [x] Switch: with an `xr-stereo` file in the data directory, stereo mode is on (a proper toggle comes in 4b-12). The screen shrinks and moves down to chest level (1.0×0.75 m, 1.3 m away, 0.55 m lower); the ray conversion follows.
- [x] Fallback: when the eye passes draw no 3D in a frame (main menu, loading, sensors manager, etc.), no projection layer is submitted and the screen returns to the big screen straight ahead (`xrEyeSceneDrawn()`). This already mostly provides 4b-9's fallback.
- Eye resolution is 916×960 for now: eye passes draw into the window framebuffer first and are copied out, so they are limited by the 1280×960 window. Rendering straight into the swapchain is left to 4b-11.
- **Acceptance result (M4b)**: a stereo fleet in the headset; stable when turning the head and walking, natural depth; stick rotation and zoom normal; the screen below works normally; no more black broken faces after zooming out (confirmed by the maintainer).

### 4b-5 First world scale (about half a day) ✅ 2026-11-14
- [x] World scale adjustable: `xrUnitsPerMetre(cameraDistance)` (`xr.c`) gives "game units per metre"; eye separation and head translation are both scaled by it (`render.c`'s `rndEyeViewApply`).
- [x] At the maintainer's request made into an **XR settings menu**, switched live in the headset:
  - Long-press ☰ for 0.6 s to open or close it; a short press of ☰ is still P (pause, sent on release). The game pauses while the menu is open and resumes after it closes.
  - Point with the ray, select with the trigger, close with B or CLOSE. The trigger or B press that closes the menu is swallowed and passed to the game again only after release.
  - Drawn in the screen pass, below the cursor (`SDL/xrmenu.c`, uses the game's font and 2D primitives, English only). Click hit-testing reuses the layout of the last draw and the game cursor position, consistent with the hover highlight. The first version re-laid out with the ray coordinates on click, and clicks landed a few items too low; fixed.
  - Switching transitions smoothly over 0.5 s in log space. The choice is saved in `xr-settings.cfg` in the data directory (`scale=N`).
- [x] 5 presets:
  - Fixed focus distance (the model grows and shrinks with zoom): DESK 1 M, DESK 2 M, TABLE 5 M.
  - Fixed ratio (zooming flies you around): FIXED 1:1000, REAL SCALE (1 metre = 1 game unit).
- **Acceptance result**: the maintainer tried each one; **TABLE 5 M** (focus 5 m ahead, a big sand table) felt best and is now the default. The final presentation (sand table or being out in space) is decided in phase 5.

### 4b-6 2D UI split into its own layer (about 1–2 days) ✅ 2026-11-14
- [x] New UI render pass: in a stereo frame where the eye passes drew 3D, the last full pass is the UI pass (`rndUiLayerPass`, decided by `xrUiLayerPass()`). It clears with alpha=0; the main view's 3D runs as usual but with colour writes off (`glColorMask`), so the side effects (selection circles, matrix read-back, picking) remain and the pixels are left to the eye passes. The window framebuffer gained an alpha channel (`SDL_GL_ALPHA_SIZE` 8).
- [x] Alpha check: tested, UI, text and health bars all display correctly, background transparent.
- [x] **Approach chosen (the maintainer's decision): aligned HUD**. The UI layer is placed on the main view's frustum: the UI pass uses a 60° vertical field of view (`xrUiFieldOfView()`, instead of the game's default 90°), the quad is placed at the camera focus distance (5 m with TABLE 5 M), size = 2·d·tan(30°), aspect ratio 4:3.
  - Overlay elements drawn from projected coordinates (health bars, selection boxes, move lines) and ray picking of ships all line up with the stereo scene automatically. Fully aligned at the focus depth; away from the focus there is a little parallax from controller and head movement.
  - Consequence: most of what 4b-7 (overlay elements drawn per eye) and 4b-8 (3D pointing) needed is already met, see below.
  - The other option was a "small panel": 2.2 m ahead, 2.4 m wide, but health bars and picking would only work after 4b-7/4b-8.
- [x] The cinema big screen is no longer shown in 3D mode. Frames that draw no 3D (menus, sensors manager) still fall back to the opaque big screen.
- [x] Fix: on Android the game always uses the surface size 1280×960 (`ANDROID_SURFACE_WIDTH/HEIGHT`, `InitWindow` in `main.c`), no longer the 1024×768 in `Homeworld.cfg`. Before, the UI was drawn centred at 1024×768 while the HUD's field of view matched 1280×960, so health bars drifted towards the centre. This also fixed the old issue "the UI doesn't fill the screen, a blue band all around".
- **Acceptance result**: UI sharp, background transparent, health bars and selection boxes stick to the ships, ray picking, box selection, right-click menu and taskbar basically all work (confirmed by the maintainer).

### Selection moved into 3D space: background and decision (2026-11-14)

**Problem (the maintainer's feedback)**: box-selecting with the cursor clearly feels like dragging inside an invisible window; the cursor gets stuck near the window's edges.
- This window is 4b-6's aligned HUD (about 77°×60°), equal to the game camera's field of view. When the ray points outside it, the cursor is held at the edge by 4a's "snap to edge" logic (originally meant for reaching the taskbar at the bottom).
- The game's click picking (`selSelectionClick`), box selection and health bars are all computed in screen coordinates (based on `selCircleX/Y/Radius`) and only work for ships inside the camera's field of view.
- So the original 4b-8 plan, "project the ray to screen coordinates and hand it to the existing picking logic", can't solve this: the ray can still only land inside this window.

**Decision (confirmed by the maintainer)**:
1. ~~First widen the HUD field of view from 60° to 75° as a fallback (4b-7a).~~ Changed to **postponed** on 2026-11-14, see 4b-7a.
2. Move selection as a whole into 3D space directly, in three steps (4b-7, 4b-8, 4b-8b), checking each one in the headset before doing the next.

Target form when done:
- UI panels (taskbar, tutorial, menus, selection panel) stay on the fixed HUD; the cursor appears only when the ray points at a panel.
- When the ray points into 3D space, a laser and hit point are shown, and picking, box selection and orders work in any direction you turn your head.

Total effort about 4–6 days, more than the original estimate (1–2 days each for 4b-7 and 4b-8), mainly because the game's selection and order code that depends on screen coordinates has to be converted to 3D one by one; the move order is the most complex.

### 4b-7a HUD field of view to 75° (not doing it, 2026-12-08)
**2026-12-08 conclusion**: not doing it. Selection has moved into 3D space (4b-7/8/8b done), so the selectable range is no longer limited by the HUD and the original reason is gone; a larger field of view would push the UI towards the edges of the view, where the lenses blur and text is harder to read (same problem as the unreadable ends of subtitles, see 2026-11-21). The list below is kept for the record.
**2026-11-14 decision (proposed by the maintainer)**: do 4b-7/8/8b first. The UI is drawn at fixed pixels; a larger field of view spreads 1280×960 wider, pixels per degree drop from about 16 to about 12.8, and text gets softer. Once 3D selection works, selection is no longer limited by the HUD's range and this step is unnecessary. If it still needs widening later, use "75° + surface 1600×1200" to keep about 16 pixels per degree.
- [ ] Change `UI_FIELD_OF_VIEW` in `xr.c` from 60 to 75. The HUD quad size is computed from it (2·d·tan(fov/2)) and the UI pass's projection uses it too, so overlay elements and picking stay aligned.
- [ ] Confirm in the headset: the selectable range grows; the UI gets bigger and more spread out, pixels per degree drop (1280×960 over about 92°×75°, about 13 pixels per degree, previously about 16.6); whether text is still acceptable; whether looking at the bottom taskbar is too much effort.
- [ ] If 75° is too much, try 70°; it could also go into the XR menu later.
- **Acceptance**: the selectable range is clearly larger, the UI is still readable, the maintainer confirms the value to use.

### 4b-7 Overlay elements drawn per eye (about 1 day)
- [x] (2026-11-14, `3b6c988d`) The overlay elements `mrRegionDraw` draws from projected coordinates after the 3D (health bars, selection boxes, move disc and move lines, tactical overlay icons, etc.) are now drawn in the eye passes: each eye computes positions from its own read-back matrices, and they are no longer drawn into the UI layer.
  - These functions (`selSelectedDraw`, `selSelectingDraw`, `toAllShipsDraw`, etc.) read `selCircle*`. In the eye pass `selCircleCompute` has already run with this eye's matrices, so calling them in the eye pass puts them in the right place.
  - Screen coordinate conversion must use the eye viewport (`xrEyeViewport`), not `MAIN_WindowWidth/Height`. Check `primScreenToGLX/Y` and the 2D orthographic projection setup in the eye passes.
  - Line widths and font sizes may look thin/small at the eye resolution (1680×1760); enlarge if needed.
  - Implementation: `mainrgn.c`'s `mrObjectOverlaysDraw()` (tactical icons, selection state, box selection highlight), called after the eye pass has drawn the 3D; during the call `MAIN_WindowWidth/Height` are temporarily set to the eye viewport, pixel offsets stay square and 1:1 with eye pixels. The move disc and move lines were already drawn in the 3D (`rndPostObjectCallback`), so already per eye.
- [x] (2026-11-14, `3b6c988d`) These elements are no longer shown in the UI pass; only UI panels, the tactical legend and the box selection rectangle remain. They are still called (colour writes off), because drawing the health bars updates the tutorial arrow's screen rectangle (`Select.c`'s `tutPointerShipHealthRect`).
- [x] Note: the UI pass still has to run the 3D once (colour writes off), because picking still depends on the selection circles computed in the UI pass, until 4b-8 is done.
- [x] (2026-12-09) Checked one by one the code in 4b-1's "must be handled per eye" list. The matrix ones were already read back per eye; also checked the 154 places that use the game camera's **position**: things facing the viewer (pseudo-billboard mesh particles, trail ribbons, cloud lightning) and nebula tendrils' "don't draw when behind" now go by the eye (`rndViewEyePosition`, `rndViewEyeBackward`); game logic such as LOD, bullet effect culling, the render list and visibility used by mission scripts stays on the game camera (tested: same counts in the headset and on the Mac). Details in `devlog/2026-12-09.md`.
- **Acceptance (confirmed by the maintainer 2026-11-14)**: health bars aligned, no double images. Health bars outside the view, tutorial arrows, font size and frame rate were not specifically checked; watch for them in later tests. Original criteria: health bars and selection boxes stick to the ships in both eyes, no double images; turning the head to ships outside the HUD's range also shows their health bars.

### 4b-8 3D ray picking (about 1 day)
- [x] (2026-11-14, `9b573d83`) Ray test order: first check whether the ray lands on a UI element on the HUD (taskbar, panels, menus, etc., using the game's region system to see whether a non-main-view region is under the cursor). If so, keep the 4a approach and convert to a cursor position; otherwise enter 3D mode.
- [x] (2026-11-14, `9b573d83`) Draw the laser (from the controller to the target or 3 m) and the target box in the eye passes. The 2D cursor is not hidden yet: inside the HUD it sits at the ray's hit point, outside the HUD it stays in the centre.
- [x] (2026-11-14, `9b573d83`) Picking (implemented differently from the original plan, see below):
  - What was done: no intersection of our own; instead a "controller camera" is placed at the controller (looking along the ray, same field of view as the UI layer, projection shifted to where the cursor is parked). After the UI pass `rndXrPickCompute` uses it to recompute the render list's selection circles, and all the game's existing rules for picking, double click, hover and right-click menu are reused. Hover detection is turned off in the render passes (`selUnderMouseOff`). While the trigger is held the controller camera is frozen and the cursor moves along the ray inside it, so box selection becomes a cone with the controller at its apex.
  - Mode decision: `mrPointOnMainView` finds the region under the cursor in region processing order; only the main view enters 3D mode; the band 6% below the HUD's bottom edge still counts as the bottom row (pops up the taskbar).
  - Original plan:
  - Convert the ray from the controller pose to game world coordinates (using the same transform as 4b-4: LOCAL space → scaled by `xrUnitsPerMetre` → the game camera's inverse view matrix).
  - Intersect with the bounding spheres of the selectable objects in `universe.RenderList`, take the nearest.
  - On selection call the game's selection interface (single select, Shift add/remove, double click to select the same type, Alt focus, etc.), without going through screen coordinates. Which `Select.c` functions exactly, to be checked when starting.
- [x] (2026-11-14) Hover feedback (laser to the target + target box): the ship the ray points at is highlighted, or its name shown, modelled on the game's original mouse hover effect (`mouseCursorObjPtr`).
- [x] Raised by the maintainer: health bars and boxes turned with the head. Changed to one "card" per object: at the object, perpendicular to the line of sight, its top towards world up (`rndXrOverlayObject`, selection circles recomputed with a camera facing the object). The maintainer confirmed they stay upright when tilting or turning the head and looking up and down, and both eyes line up.
- **Acceptance (picking confirmed working by the maintainer 2026-11-14)**: not separately confirmed after the right-click menu fix. Original criteria: turning the head in any direction, pointing at a ship and pulling the trigger selects it; Shift add, double click and Alt focus work; pointing at UI panels clicks buttons as usual.

### 4b-8b 3D box selection and orders (about 2–3 days)
- [x] (2026-11-14, `60ccd435`) Box selection: what was done is freezing the controller camera while the trigger is held (no roll, 90° field of view); the cursor moves along the ray inside it, and the game's existing box selection logic works directly with the controller as apex; the eye passes draw the cone and the rectangle (the rectangle placed behind the farthest boxed object). Original plan: record ray direction A when the trigger is pressed, drag to direction B. With the head (or controller) as apex, A and B span a cone or frustum region; test whether ship centres fall inside it. Draw the region's outline in the eye passes as feedback. Ctrl box-select attack, Alt box-select focus, Z special ability, etc. use the same region test.
- [x] (2026-11-15, `ed9b6c6c`) Right-click menu: pops up where the ray meets the HUD (the maintainer's choice; the centre is less handy than at the ray).
  - Far from the HUD centre the menu looks skewed, so an open menu is made into its own quad layer facing the head: `FEFlow.c`'s `feMenuBoundsGet` reports the menu rectangle, `xr.c` copies it each frame from the UI pass to the panel swapchain and clears it to transparent on the HUD; when the ray hits the panel it is converted back to window pixels.
  - Original plan: pop up on the ship the ray hits, or for the current selection. The menu itself is 2D UI drawn on the HUD, positioned near the ray direction or at the HUD centre, to be decided when starting.
- [x] (2026-11-15, verified by the maintainer, no code change needed) Orders that need a target, such as attack, guard and dock: use the ship the ray hits as the target.
  - Attack (click, Ctrl box select), guard (Ctrl+Alt click, box select) and dock (double click) all work directly through the controller camera.
- [x] (2026-11-15, `3ed8a61c`) Move order (M, the most complex):
  - The game originally drags out a move plane on the screen with the mouse, Shift adjusts the height (`PiePlate.c`, `cameraRayCast`).
  - What was done (`pieXrPointSpec`, world-space ray `rndXrPointerWorldRay`):
    - Horizontal placement: intersect the ray with the horizontal plane at the target point's height.
    - Hold the left grip to adjust height: a vertical plane facing the controller is set up at the target point and the ray's intersection with it is taken, so up/down adjusts the height and left/right moves too; the laser always points at the target point.
    - After releasing the left grip, the horizontal offset between the target point and the ray intersection is recorded, so the target point doesn't jump.
    - The distance readout is drawn per eye next to the target point; the angle ring is drawn as a full circle in the headset, its tick numbers drawn per eye on their own ticks.
  - Original plan: intersect the ray with the move plane to get the target point; while holding Shift (left grip), adjust height with the ray's up/down movement.
- [x] (checked 2026-11-15, already done naturally with 4b-8) 4a's cursor snap-to-edge logic only applies to HUD panels: `updatePointer` snaps only on the big screen, when dragging on a panel, and while the right-click menu is open; in the 3D view a ray outside the bounds leaves the cursor inside the main view.
- **Acceptance**: tutorial lessons 3, 5, 8, 9 (selection, movement, combat, Alt focus) can be completed in stereo mode, not limited by the HUD window's range.
- **Acceptance (passed, confirmed by the maintainer 2026-11-15)**: 4b-8b done.
- [x] (2026-12-08, the maintainer's feedback) A box couldn't be dragged from the top left of the view to the bottom right; when turning the head further while dragging it also got stuck. Cause: the selection camera was frozen in its direction at the press, with a fixed 90° field of view, so from the start point you could only drag ±53° (horizontal) / ±45° (vertical). Fix (`xr.c`'s `pickCursorFromRay`): while dragging, the camera (still positioned where it was pressed) turns each frame to the bisector of the start ray and the current ray, the projection centre is shifted so that the start ray still lands on the anchor pixel the game recorded (`xrPickNdc` now returns the projection centre), and the field of view widens as needed to contain the current ray (limit about 170°, the angle between the two rays can reach about 170°); pointing back shrinks it again. The selection circles, cursor and the box drawn in the eye passes all read these values each frame, so they agree. Claude verified it with XR Operator injection: dragging from top left (45° left, 30° up) to bottom right (45° right, 30° down), the box covers the whole view and all ships are selected on release (camera opens to 118°); small box selections give the same result as the version before the change.
  - Same day the maintainer tested in the headset: starting a box on the left and turning the head right, with a very large box the right vertical edge disappeared (top and bottom edges still there). Cause: the box was drawn on a plane "behind the farthest boxed object, perpendicular to the ray through the box's centre pixel"; with a wide box the corner rays are nearly perpendicular to that ray, so the intersection is pushed beyond the far clip plane. Changed to a plane perpendicular to the selection camera's axis (the bisector) (it draws as a true rectangle, corners never more than half the total angle off the axis), and when the farthest corner goes beyond 90% of the far clip plane (computed from the eye projection matrix) the whole thing is pulled closer (`rndXrSelectionRectDraw`, new interface `xrPickAxisRay`). Reproduced by injection (dragging from 85° left to 40° right): old version's top edge broken, right edge only the lower half left; new version complete.

### 4b-9 Full-screen screens fall back to cinema mode automatically (about half a day – 1 day)
- [x] (verified one by one in the headset by the maintainer 2026-11-15) When build, research, launch, the sensors manager or the game menu are open, switch back to the cinema big screen automatically; back to 3D after closing. (4b-4 already implemented "fall back when this frame drew no 3D"; here each screen is verified.)
  - Build, research, launch, sensors manager: big screen, background all black, fine.
  - The game menu (Esc) is an exception: while open the game still draws the paused 3D scene behind it, so it goes through HUD mode and the menu floats in front of the stereo scene (the original also covers the paused picture). The maintainer decided to keep it this way.
  - Idea (raised by the maintainer, not doing it for now): the other way round, make build, research, etc. like the game menu, keeping the 3D scene behind them.
- [x] (done 2026-11-20) New (raised by the maintainer 2026-11-14): make the sensors manager stereo; plan in 4b-9b below.
- **Acceptance**: tutorial lessons 2, 4 and 6 can also be completed smoothly in 3D mode.

### 4b-9b Stereo sensors manager (about 2.5–3 days, plan 2026-11-15; done 2026-11-20)
Current state (from reading the code):
- The sensors manager (SM) is a full-screen screen. The map in the middle is drawn by `Sensors.c`'s `smViewportRender` with its own camera `smCamera`, surrounded by buttons. While it is open the main view draws no 3D (`mrRenderMainScreen = FALSE`), so it currently falls back to the big screen.
- Eye passes draw only the main view (`render.c`'s `rndRenderEyePass` calls `regFunctionsDrawOnly(mrRegionDraw)`); the SM map is not in the eye passes.
- Most map content is "3D points projected to the screen, then drawn in 2D": ships are blurry dots (`smBlurryArray`), fleets are screen circles (`selCircleComputeGeneral` plus `primGLToScreen*`), ship type names and formation hotkeys are text (`smHotkeyGroupsDraw`, `smCursorTextDraw`).
  - Projected with each eye's own matrices before drawing, parallax comes out right naturally and the depth is correct.
  - Circles and dots are rotationally symmetric, so they don't have the main view health bars' "turns with the head" problem. Text tilts with the head, not a big deal; if needed use cards (`rndXrCardAtWorld`).

- [x] (2026-11-20, `cd018a0d`, confirmed "basically fine" by the maintainer in the headset) SM-1 stereo display (about 1 day). Scale provisionally puts the look-at point at 5 m (`RND_XR_SM_FOCUS_METRES`); the 0.5 projection scale is dropped in stereo; interaction still uses the 4a cursor.
  - Eye passes also draw the SM map: using the eye frustum and pose (same `rndPerspective`, `rndEyeViewApply` as the main view), the map region fills the eye viewport; while drawing, `MAIN_WindowWidth/Height` are temporarily switched to the eye viewport size so 2D dots and circles are drawn in eye pixels (same approach as the main view's overlay elements).
  - State updates (camera control, pan interpolation, zoom animation, `smRenderCount`) happen only in the first pass of each frame; later passes only draw. `smViewportRender` currently mixes updating and drawing and needs to be split.
  - The surrounding buttons and bottom bar go through the UI layer and are shown as the HUD; opening the SM calls `xrEyeSceneDrawn()`, so it no longer falls back to the big screen.
  - The background (`rndBackgroundRender`) is at infinity and uses only the eye rotation (same as the main view).
- [x] (2026-11-20, `3d4d6598`, the maintainer confirmed picking, box selection and moving work in the headset) SM-2 ray interaction (about 1 day). After the UI pass the map is drawn once more with the controller camera (compute only, no image, `smXrPickCompute`); box selection and single click are "focus", not "select", as in the original.
  - Picking fleets and box selection (`smViewportProcess`, `smSelectHold`) use the controller ray, reusing the main view's controller camera (the `rndXrPickCompute` approach: after the UI pass recompute the circles with the controller camera, and the game's existing click rules apply directly).
  - Move orders in the SM also go through `piePointSpecDraw` (`mrCamera = &smCamera`), so most of 4b-8b's ray movement carries over; need to confirm that the look-at matrix `rndXrPointerWorldRay` uses is switched to the SM camera.
  - The laser, cursor and box selection cone are drawn in the SM too.
- [x] (2026-11-20, no code change needed, confirmed by the maintainer) SM-3 world scale and enter/exit animation (about half a day – 1 day)
  - Result: the scale stays at SM-1's provisional "look-at point at 5 m" (`RND_XR_SM_FOCUS_METRES` in `render.c`); the maintainer finds it comfortable; no sand table. The maintainer confirmed the enter/exit animation is fine: in the switching frame the main view and the SM use the same camera position, and the default preset TABLE 5 M is also "look-at point at 5 m", so the scale is continuous.
  - Known issue: with a fixed-ratio preset chosen in the XR menu (not by look-at distance), the main view and the SM have different scales, and the world size jumps at the moment of entering/leaving the SM. Handle it when someone uses it, e.g. borrow `xrUnitsPerMetre`'s half-second transition when switching.
  - Original plan:
  - Scale (to be decided, leaning towards "sand table"): the whole map shrunk to a tabletop about 2–3 m wide, placed in front and slightly low; turning the view turns the sand table. The other option is to keep the main view preset (focus at 5 m); the map would be huge, mostly outside the view. Exact size tuned in the headset after SM-1.
  - The camera zoom-out/zoom-in animation entering/leaving the SM: the first half drawn by the main view, the second half by the SM (`smZoomingOut/In`, `smCurrentMainViewZoomLength`). The scale must be continuous at the switch; `xrUnitsPerMetre`'s existing half-second transition can be borrowed.
- **Acceptance**: tutorial lesson 6 (sensors manager) completed in 3D mode; fleets can be selected in the sand table, move orders given, double click to focus.
- **Acceptance (confirmed by the maintainer 2026-11-20)**: opened the SM in a mission and verified stereo display, ray picking, box selection (focus) and move orders. Tutorial lesson 6 was not specifically played through in full.

### 4b-10 Cutscenes and special cameras (about half a day)
- [x] Cutscenes (NIS), hyperspace jumps and other scenes with special cameras: confirm per-eye rendering works; otherwise fall back to cinema mode. (done 2026-11-21, `5defc779` `1d781d11` `e557feed` `ddb0cf0a`)
- **Acceptance**: the first mission's opening cutscene can be watched through normally.
> 2026-11-21 progress: mission 3's opening cutscene watched through normally in the headset (replayed via XR menu CHEATS > PLAY MISSION CUTSCENE). Fixed: cutscene camera uses a fixed world scale (`5defc779`, the two eyes' views used to differ too much), fades/white flash/static drawn in both eyes (`1d781d11`), ray hidden during cutscenes (`c3a68aca`), black bars removed (`e3126851`). Hyperspace jumps (white flash, cut) confirmed fine by the maintainer; also fixed the floating blackboard/frame of the mission-start briefing (`e557feed`) and narrowed subtitles in stereo (`ddb0cf0a`).

### 4b-11 Performance measurement (about half a day)
> 2026-11-14, part done early (the maintainer agreed), complete:
> - Eye passes draw into their own offscreen framebuffer (`render.c`'s `rndEyeFramebufferEnsure`: colour texture created through gl4es + 24-bit depth, size = recommended size 1680×1760). Resolution no longer limited by the 1280×960 window. `xrPassEnd` copies from the currently bound framebuffer, no longer always the window.
> - Eye swapchains are allocated at the recommended size. The actual render size is set by the XR menu's EYE RESOLUTION (55/70/85/100%); only the bottom-left part is used and the matching imageRect is submitted in the projection layer, so switching needs no swapchain rebuild.
> - Frame rate: timed between `xrFrameBegin` calls, computed every 2 seconds, shown in the XR menu's top right, logged every 10 seconds (`fps 72.0 (stereo, eye WxH)`).
> - The UI layer turns on `XR_FB_composition_layer_settings` supersampling and sharpening (when the runtime supports it).
> - The XR menu became a generic list: group titles + items, entries provided by `xr.c`'s `xrMenuItemGet`.
> - **Measurements**: in the tutorial in stereo mode, both 70% (1176×1232) and 100% (1680×1760) hold a steady 72.0 fps (the Quest refresh rate cap). Default changed to 100%. Large late-game battles to be re-measured; the rest of 4b-11 (cinema mode comparison, multiview decision) left until then.
> 2026-11-21 measurements and first optimisation (mission 16 warp battle, `scripts/warp/Warp.script`):
> - Frame rate always shown (centred above the HUD); per-part perf log every 2 seconds (`perf ...` and `perf eye ...`, `xr.c`'s `xrPerfAdd`).
> - Conclusion: **CPU-bound** (time waiting on the headset is 0; eye resolution 55% and 100% give the same frame rate). Game logic takes only 0.3-2.4 ms.
> - Optimisation one: the stereo UI pass no longer draws 3D (only the selection circle computation etc. stay; auto-LOD looks only at the eye passes). UI pass 8-15 ms → 1 ms, big battle 20-25 → 28-38 fps. The maintainer confirmed picking, box selection, health bars and the move disc work.
> - Broken down further: ship meshes are the most expensive (about 200 ships per eye, 5-7.6 thousand polygons, 14-19 ms for both eyes, about 40 µs per ship per eye; the cost is a fixed per-ship cost, not the polygon count), effects 8-9 ms at 400 of them, trails about 4 ms. Worst case about 23-25 fps.
- [x] Measure frame times (own timing, or OVR Metrics Tool), compare cinema mode and 3D mode. (2026-11-21, stereo mode; see above)
- [x] Decide from the results: lower the resolution, switch to multiview (needs the 3B custom shader layer first), or keep things as they are for now. (2026-11-21: don't lower the resolution; go for "both eyes share one round of CPU work", ending in multiview; route below)

#### 4b-11b Single-pass stereo rendering route (decided by the maintainer 2026-11-21)

Goal: the CPU work for both eyes (game drawing code, CPU lighting, gl4es translation) is done only once.

Rejected approach: gl4es display list recording with right-eye playback. While recording, gl4es only records matrix operations and executes them at `glEndList` (also with `GL_COMPILE_AND_EXECUTE`), but the game reads matrices back while drawing (billboard orientation, selection circles, culling), so during recording it reads stale values.

Work items:
1. Two-eye projection bypass: right-eye projection = right-eye frustum × left-to-right eye transform, handed to the render layer by the code that sets projections (`rndPerspective` etc.); the background uses rotation only; 2D (identity/orthographic projection) is the same for both eyes.
2. Game side: widen view culling to the union of both eye frustums; things computed per eye in the eye passes (3D cards, cursor, sensors map, etc.) become computed once.
3. Render target: a two-eye canvas (first a side-by-side double-width one; later a two-layer texture array), copied to the two swapchains separately.
4. Change gl4es's generated shaders from GLSL ES 1.00 to 3.00 (multiview only works with 3.00; gl4es's own 3.00 support is switched off).
5. Add `GL_OVR_multiview2` to the shaders: two MVPs, picked by `gl_ViewID_OVR`.
6. gl4es's shader cache distinguishes multiview and normal versions (the UI pass and pick pass are not two-eye).

Steps:
- [x] **Step one** (done 2026-11-21, big battle 29-30 → 42-52 fps; the sensors map is still one pass per eye because many of its 2D elements are projected per eye): do 1 and 2, then add the simplest "draw twice" at gl4es's draw exit (left half drawn with the left-eye matrices, then switch to the right-eye projection and draw the right half), double-width canvas. Confirm the stereo image is correct in the headset, measure the frame rate. About 1-2 days. The gl4es changes are kept as a patch file under `scripts/`, applied at build time.
- [x] **Step two, decided from step one's data** (2026-11-21: the second draw costs only about 3 ms; game code + gl4es translation, about 9 ms, is the bulk → skip multiview in gl4es, do 3B, plan written separately):
  - If the extra driver calls of "draw twice" are the bulk → do 3-6 in gl4es (real multiview), about 2-3 days.
  - If gl4es's own translation overhead is the bulk → skip 3-6 and go straight to 3B (custom shader layer, with multiview designed in from the start).
- Relation to 3B: 1, 2 and 3 are all kept in 3B; 4 and 6 are gl4es-specific and are thrown away with 3B (about 1.5-2 days), but 4 leaves a "list of fixed-function features the game actually uses", which is exactly 3B's implementation scope.
- Further out: AppSW (`XR_FB_space_warp`: the game renders only 36 fps and the system fills in frames from motion vectors and depth, the most effective for a CPU bottleneck) needs shaders that output motion vectors, so it fits into 3B.
- **Acceptance**: data and a conclusion, recorded in the dev log.

### 4b-12 Mode switching and comfort (about half a day)
- [x] Recenter (2026-12-08, confirmed by the maintainer in the headset): the system's own long press of the Meta button works. Everything is in LOCAL space; when the system re-anchors LOCAL, the stereo scene, HUD and big screen all turn to straight ahead together, so the game doesn't need its own.
- [x] ~~Switch between cinema mode and 3D mode with a button combination~~ (2026-12-08 the maintainer decided not to keep cinema mode: the point of the port is XR stereo play). 3D is now the default and the `xr-stereo` file is no longer needed; cinema mode is debug only, enabled by putting `xr-cinema` in the data directory, untested since the stereo work, not guaranteed to work.
- [x] ~~Don't let the game camera force-turn with the head~~ (2026-12-08 the maintainer decided not to change it: focus flights, following the focus, cutscene cameras and stick rotation are all part of the game's features and stay as they are; if specific discomfort shows up later, handle it then). 4b-12 done.
- **Acceptance**: can switch at any time, long play sessions don't cause dizziness.

### 4b-13 Health bars and selection boxes with depth (left to consider last, decided by the maintainer 2026-12-04) ✅ 2026-12-08
- **Symptom (found by the maintainer)**: with several ships selected, health bars of ships behind cover the 3D models of ships in front.
- **Cause**: the original does the same. `selSelectedDraw` (`Select.c`) etc. draw in 2D primitive mode after the 3D, without depth testing, so overlay elements are always on top. Since 4b-7 they are drawn per eye in the eye passes (`mrObjectOverlaysDraw`), in the right place, but still without depth. On a flat screen this looks natural; in stereo you can see the ship is nearer while the health bar blocks it from in front, which is awkward.
- **Approach**: make health bars small camera-facing quads that carry the ship's depth and are depth tested (offset slightly towards the camera to avoid cutting into the hull), batched through a `rlpart.c`-style queue. Occluded parts are still shown translucent (one extra pass with an inverted depth test), so the information isn't completely hidden by big ships. Sorting by distance alone doesn't solve it; not used.
- **Performance**: even 100 selected ships are only a few thousand vertices, one or two draws after batching, estimated 0.1-0.3 ms; dropping the current one-by-one draws through gl4es may offset that or even save time. The main difficulty is readability (how to show occluded parts), not performance.
- **Acceptance**: ships in front hide the health bars of ships behind; occluded health bars are still readable; no double images between the eyes; the tutorial arrow's health bar rectangle (`tutPointerShipHealthRect`) is still correct.
- [x] **Implemented 2026-12-08** (the maintainer said "very nice" in the headset): no separate queue; instead depth was added to the existing cards (`rndXrCardAt`): the whole card takes the NDC depth of the point "object centre moved towards the eye by the bounding sphere radius × 1.05" (bounding sphere = the larger of the bounding box and the collision sphere, `rndXrBoundRadius`; ships times the N-LIPS scale factor), so a ship's own hull doesn't hide its own overlay. `rndXrDepthOverlaysDraw` draws twice: `GL_GREATER` + alpha 90/255 (`primAlphaScale`; 2D primitive and font colours all go through it) for the occluded part, then `GL_LEQUAL` normally; no depth writes, alpha test off meanwhile. Covered: selected ships' health bars and brackets, highlight boxes of ships inside a box being dragged, tactical icons, the target box the ray points at; cursor, laser and move readout stay on top. Debug switch `debug.hw.ovdepth=0` returns to the old drawing. Cost: with about 250 ships selected the overlays go 1.1 → 2.2 ms/frame (still 72 fps); can be batched later. The tutorial arrow's health bar rectangle is still computed in the UI layer's screen coordinates, unaffected.

## Risks

- Some drawing code may rely on "draw only once per frame" (e.g. advancing animations or statistics while drawing). Checked early by 4b-1 and 4b-2.
- gl4es's performance for reading back matrices with `glGetFloatv` and loading matrices frequently is unknown. Observed in 4b-2 and 4b-11.
- The UI's alpha may not be written cleanly, making the UI layer opaque or giving stray colours. Handled in 4b-6; worst case, give the UI layer a translucent backing plate.
