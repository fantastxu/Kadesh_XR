#ifndef ___XR_H
#define ___XR_H

#ifdef HW_ENABLE_XR

// Start OpenXR on the current (SDL-created, GLES 3) context. Returns 0 on failure; the game
// then keeps presenting to its window as before.
int xrStartup(void);
int xrIsActive(void);           // xrStartup succeeded (XR drives the cursor)

// Vibrate a controller: hand 0 left, 1 right, or by role (left-handed mode swaps the roles).
// durationMs at least the runtime's minimum; amplitude 0-1. No-op without a focused session.
enum { XR_HAND_POINTER = -1, XR_HAND_MODIFIER = -2 };
void xrHaptic(int hand, int durationMs, float amplitude);

// Left-handed mode (<data>/xr-left-handed): the pointer hand is the left one.
int xrLeftHanded(void);

// A hand without a controller is in use now (the help opens on the hands' page).
int xrBareHandInUse(void);

// Radial menu (xrradial.c), at the end of the stereo UI pass: xrRadialBegin() copies the pass to
// the HUD now and clears the window's top-left XRR_SIZE square; if it returns 1, draw the menu
// (xrRadialDraw) and call xrRadialEnd(), which copies the square to the menu's quad layer.
int xrRadialBegin(void);
void xrRadialEnd(void);

// Frame protocol, driven by rndRenderTask (render.c):
//   n = xrFrameBegin()            wait for / begin the XR frame, update input; n = passes to draw
//   for each pass < n-1:          draw, then xrPassEnd(pass) copies the window framebuffer
//   rndFlush -> xrPresentFrame(1) copies the last pass and submits the frame
//   xrFrameFinish()               submits the frame if the flush was skipped
// xrPresentFrame(0) is a flush outside the task (rndClear etc.) and presents a frame of its own.
// Both return non-zero when XR owns presentation (the caller must not swap the window).
int xrFrameBegin(void);
void xrPassEnd(int pass);
int xrPresentFrame(int taskFrame);
void xrFrameFinish(void);

// Stereo (phase 4b). In a stereo frame the first passes are eye passes: xrPassEye(pass) returns
// the eye (0 left, 1 right) or -1 for a normal pass. An eye pass draws into the bottom-left
// xrEyeViewport() part of the window. xrEyeFrustum gives the eye's left/right/down/up
// tangents; xrEyeViewMatrix the column-major view matrix of the eye relative to the session
// origin, with translations converted to game units.
int xrPassEye(int pass);
// 4b-11b: draw both eyes in one pass (left eye in the left half of a double-width framebuffer,
// right eye beside it); xrPassEndStereo() then copies both halves (instead of xrPassEnd(0/1)).
int xrSinglePassStereo(void);
int xrNewRenderer(void);         // XR menu NEW RENDERER (3B render layer)
int xrShowFps(void);             // XR menu SHOW FPS: frame rate counter on the HUD
void xrPassEndStereo(void);
void xrEyeSceneDrawn(void);    // called when an eye pass drew the 3D scene
// Stereo UI layer: the full pass after eye passes that drew the 3D scene is drawn transparent
// (3D colour masked) and shown as a HUD on the main view's frustum, xrUiFieldOfView() degrees
// vertically (constant within a frame), instead of the game camera's own field of view.
int xrUiLayerPass(void);
// Stereo mode is on (xrStartup succeeded and no <data>/xr-cinema debug file).
int xrStereoMode(void);
float xrUiFieldOfView(void);
// The flat screen (build manager etc.): window rows at its top and at its bottom that a narrow view
// doesn't show from straight ahead (0 if all fit). Subtitles stay out of them.
int xrFlatCaptionInset(void);
// 4b-11 profiling: time (SDL performance counter ticks) spent in a part of the frame, summed
// per 2-second window and logged with the frame rate ("perf ..." lines).
enum { XRPERF_EYES, XRPERF_UI, XRPERF_PRESENT, XRPERF_SIM,
       // inside the eye passes (both eyes summed): "perf eye ..." lines
       XRPERF_EYE_BG, XRPERF_EYE_SHIPS, XRPERF_EYE_EFFECTS, XRPERF_EYE_BULLETS, XRPERF_EYE_TRAILS,
       XRPERF_EYE_OBJECTS, XRPERF_EYE_OVERLAYS, XRPERF_EYE_BLIT,
       XRPERF_RL_MESH,      // render layer mesh draws, any pass ("perf new renderer" line)
       XRPERF_RL_PART,      // render layer particle draws (rlpart.c), any pass
       XRPERF_COUNT };
enum { XRCOUNT_SHIPS, XRCOUNT_EFFECTS, XRCOUNT_POLYS,   // per eye pass, summed
       XRCOUNT_RL_OBJECTS, XRCOUNT_RL_POLYS,               // render layer, per frame
       XRCOUNT_RL_QUEUED, XRCOUNT_RL_DRAWS,                // render layer batches: objects queued, groups
       XRCOUNT_PART_QUADS, XRCOUNT_PART_LINES, XRCOUNT_PART_FLUSHES, XRCOUNT_PART_DRAWS,  // render layer sprites, trail lines
       XRCOUNT_PART_OLD,                                   // billboards drawn the old way
       XRCOUNT_PART_MESH_TRIS, XRCOUNT_PART_MESH_OLD,      // mesh particles: triangles queued, objects drawn the old way
       XRCOUNT_PART_TRAIL_TRIS,                            // near ships' ribbon trails: triangles queued
       XRCOUNT_PART_GLOW_TRIS, XRCOUNT_PART_GLOW_OLD,      // capital ships' engine glows: triangles queued, objects drawn the old way
       XRCOUNT_PART_POINTS, XRCOUNT_PART_POINT_OLD,        // point systems: points queued, drawn the old way
       XRCOUNT_PRIM, XRCOUNT_PRIM_OLD,                     // 3D primitives (prim3d.c): queued, drawn the old way
       XRCOUNT_NEB_TRIS, XRCOUNT_NEB_OLD,                  // nebulae: triangles queued, old-path draws (glBegin)
       XRCOUNT_CLOUD_TRIS, XRCOUNT_CLOUD_OLD,              // dust clouds and lightning: triangles + lines queued, old-path draws
       XRCOUNT_HS, XRCOUNT_HS_OLD,                         // hyperspace windows' rectangles and lines: queued, old path
       XRCOUNT_HS_CLIP, XRCOUNT_HS_CLIP_OLD,               // ship meshes cut by the hyperspace window: native, old path
       XRCOUNT_2D, XRCOUNT_2D_OLD,                         // 2D primitives and the cursor (prim2d.c, mouse.c): queued, old path
       XRCOUNT_GLYPHS, XRCOUNT_GLYPHS_OLD,                 // text (font.c): glyphs queued, drawn the old way
       XRCOUNT_UI, XRCOUNT_UI_OLD,                         // front-end bitmaps, loading screen (rlPartUIQuad): queued, old path
       XRCOUNT_GL4ES_EYE,                                  // draws made through gl4es in the eye passes
       XRCOUNT_PLANET, XRCOUNT_PLANET_OLD,                 // planets (rlMeshWorldRender): native, old path
       XRCOUNT_SM_ANCHORS,                                 // sensors manager, one-pass eye pass: 2D items moved for the right eye
       XRCOUNT_NIS, XRCOUNT_NIS_OLD, XRCOUNT_NIS_VERTICES, // immediate-mode draws (rlPartImm*, lit 2D): queued, old path; vertices queued
       XRCOUNT_COUNT };
void xrPerfAdd(int slot, unsigned long long ticks);
void xrPerfCount(int slot, int n);
void xrEyeViewport(int *w, int *h);
void xrEyeMaxSize(int *w, int *h);     // largest eye viewport: size the eye framebuffer for this
void xrEyeFrustum(int eye, float tangents[4]);
void xrEyeViewMatrix(int eye, float unitsPerMetre, float m[16]);
// LOCAL space up in the eye's camera space.
void xrEyeUp(int eye, float up[3]);
// The eye's position in LOCAL space, scaled to game units.
void xrEyePosition(int eye, float unitsPerMetre, float p[3]);
// World scale (XR menu preset): game units per metre of head movement, for a camera this far
// from its focus point. Blends smoothly for half a second after a change.
float xrUnitsPerMetre(float cameraDistance);
// 3D ray picking (4b-8): while active, the game computes selection circles with a pick camera
// at the pointer controller (view: xrPickViewMatrix, LOCAL space scaled to game units, in front
// of the game camera's look-at; projection: the UI layer's, shifted so the view axis lands on
// NDC xrPickNdc: where the cursor is, except during a drag, when the camera turns and widens
// to take the whole rectangle and the axis moves so the rectangle's anchor keeps its pixel).
int xrPickActive(void);
// 3D mode: where the pointer's ray meets the HUD, in window pixels (clamped onto its edges), for
// menus opened from the 3D view. Returns 0 if not in 3D mode or the ray points away from the HUD.
int xrPointerHudPixel(int *x, int *y);
// Distance (metres) of the HUD from the player.
float xrHudDistance(void);
// Where window pixel (x, y) of the UI layer is on the HUD quad: LOCAL space, metres.
void xrHudPixelLocal(float x, float y, float p[3]);
void xrPickViewMatrix(float unitsPerMetre, float m[16]);
void xrPickNdc(float *x, float *y);
// tan(half the pick camera's vertical field of view); same aspect as the window.
float xrPickTanHalfFov(void);
// The pointer's aim ray in LOCAL space scaled to game units (origin) and its unit direction.
// Returns 0 unless picking is active.
int xrPointerRay(float unitsPerMetre, float origin[3], float direction[3]);
// Distance in metres along the pointer ray to the radial menu's disc, 0 when the ray isn't on it.
float xrPointerMenuHit(void);
// The pointer is on an XR surface of our own, which covers the game: the radial menu's disc
// (unless a game drag started elsewhere is still held), or the XR settings menu is open. The game
// must not react to where it points: no hover (ship under the cursor, cursor text, pick target,
// sensors manager blob/point), no move destination following it. Its mouse buttons are kept
// from the game in xr.c.
int xrPointerBlocked(void);
// While a drag holds the pick camera: the ray through cursor pixel (x, y) of the pick camera
// (LOCAL space, origin scaled to game units). Returns 0 otherwise.
int xrPickPixelRay(int x, int y, float unitsPerMetre, float origin[3], float direction[3]);
// While a drag holds the pick camera: its view axis (origin as xrPickPixelRay). Returns 0 otherwise.
int xrPickAxisRay(float unitsPerMetre, float origin[3], float direction[3]);

#endif

#endif
