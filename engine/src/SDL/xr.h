#ifndef ___XR_H
#define ___XR_H

#ifdef HW_ENABLE_XR

// Start OpenXR on the current (SDL-created, GLES 3) context. Returns 0 on failure; the game
// then keeps presenting to its window as before.
int xrStartup(void);
int xrIsActive(void);           // xrStartup succeeded (XR drives the cursor)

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
void xrEyeSceneDrawn(void);    // called when an eye pass drew the 3D scene
// Stereo UI layer: the full pass after eye passes that drew the 3D scene is drawn transparent
// (3D colour masked) and shown as a HUD on the main view's frustum, xrUiFieldOfView() degrees
// vertically, instead of the game camera's own field of view.
int xrUiLayerPass(void);
// Stereo mode is on (xrStartup succeeded and <data>/xr-stereo exists).
int xrStereoMode(void);
float xrUiFieldOfView(void);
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
// NDC xrPickNdc, where the cursor is).
int xrPickActive(void);
// 3D mode: where the pointer's ray meets the HUD, in window pixels (clamped onto its edges), for
// menus opened from the 3D view. Returns 0 if not in 3D mode or the ray points away from the HUD.
int xrPointerHudPixel(int *x, int *y);
// Distance (metres) of the HUD from the player.
float xrHudDistance(void);
void xrPickViewMatrix(float unitsPerMetre, float m[16]);
void xrPickNdc(float *x, float *y);
// tan(half the pick camera's vertical field of view); same aspect as the window.
float xrPickTanHalfFov(void);
// The pointer's aim ray in LOCAL space scaled to game units (origin) and its unit direction.
// Returns 0 unless picking is active.
int xrPointerRay(float unitsPerMetre, float origin[3], float direction[3]);
// While a drag holds the pick camera: the ray through cursor pixel (x, y) of the pick camera
// (LOCAL space, origin scaled to game units). Returns 0 otherwise.
int xrPickPixelRay(int x, int y, float unitsPerMetre, float origin[3], float direction[3]);

#endif

#endif
