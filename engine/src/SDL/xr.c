/*=============================================================================
    XR.C: OpenXR platform layer for Quest (phase 4a, "virtual cinema").

    The game keeps rendering into SDL's window surface (a 1280x960 GLES 3 surface;
    gl4es translates its GL 1.x calls). At the end of each frame we blit that
    framebuffer into an OpenXR swapchain image and submit it as a quad layer
    floating in front of the player. Controller aim rays are intersected with the
    quad to drive the mouse cursor; triggers are the left mouse button.

    GL calls here go straight to the driver (libGLESv2 via dlsym), not through
    gl4es, and restore every piece of state they touch, so gl4es's cached state
    stays valid. The OpenXR loader (libopenxr_loader.so, packaged from Maven by
    Gradle) is dlopen()ed; all XR entry points come from xrGetInstanceProcAddr.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include "xr.h"
#include "android_glue.h"
#include "xrcaps.h"
#include "xrmenu.h"
#include "xrcheats.h"
#include "xrcmd.h"
#include "xrradial.h"

// render layer mesh buffers (Game/rlmesh.c; its header pulls in gl4es's GL, not GLES 3)
int rlMeshBufferCount(void);
const char *rlMeshMode(void);
long long rlMeshBufferBytes(void);
// particle queue buffers (Game/rlpart.c)
int rlPartBufferCount(void);
double rlPartBufferBytes(void);
// draws still made through gl4es (our gl4es patch; by source line: rlayer.c, glinc.h)
extern unsigned int gl4es_xrDrawCount;
void rlGl4esSitesLog(double frames);

#include <android/log.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <jni.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <EGL/egl.h>
#define GL_GLES_PROTOTYPES 0        // no gl* prototypes: they'd resolve to gl4es's exports
#include <GLES3/gl3.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <SDL2/SDL.h>

#include "xrhand.h"     // after openxr.h: its OpenXR part
#include "xrhands.h"
#include "xrhelp.h"
#include "SoundEvent.h"
#include "SoundEventDefs.h"

#define TAG "HWXR"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#ifndef GL_FRAMEBUFFER_SRGB_EXT
#define GL_FRAMEBUFFER_SRGB_EXT 0x8DB9
#endif

/*-----------------------------------------------------------------------------
    Virtual screen placement (LOCAL space: origin at the head when the session
    started, -Z forward, +Y up). 4:3 like the game.
-----------------------------------------------------------------------------*/
#define SCREEN_DISTANCE 2.2f
#define SCREEN_WIDTH_M  2.4f
#define SCREEN_HEIGHT_M 1.8f
// Over a stereo 3D view the screen becomes a transparent HUD laid out on the main view's
// frustum (uiFov vertically), at the camera's focus distance: selection boxes, health bars and
// ray picking line up with the 3D scene.
#define UI_DEFAULT_DISTANCE    5.0f     // for the fixed-scale presets, which have no focus distance
static float screenDistance = SCREEN_DISTANCE, screenWidth = SCREEN_WIDTH_M;
static float screenHeight = SCREEN_HEIGHT_M, screenY = 0.0f;
static int screenIsHud;                 // laid out as the HUD (setScreenLayout)
// Set once per frame, before its first pass (uiFovUpdate): the UI pass's projection, ray picking and
// the HUD quad must all use the same value.
static float uiFov = XRCAPS_UI_FOV_DEG;         // the HUD's vertical angle, degrees
static float captionFov = XRCAPS_UI_FOV_DEG;    // the captions' (the window's height takes this much)

/*-----------------------------------------------------------------------------
    OpenXR entry points
-----------------------------------------------------------------------------*/
static PFN_xrGetInstanceProcAddr pxrGetInstanceProcAddr;

#define XR_FUNCS(X) \
    X(xrResultToString) X(xrGetInstanceProperties) X(xrGetSystem) X(xrGetSystemProperties) \
    X(xrEnumerateEnvironmentBlendModes) X(xrGetOpenGLESGraphicsRequirementsKHR) \
    X(xrCreateSession) X(xrCreateReferenceSpace) X(xrEnumerateSwapchainFormats) \
    X(xrCreateSwapchain) X(xrEnumerateSwapchainImages) X(xrPollEvent) \
    X(xrBeginSession) X(xrEndSession) X(xrRequestExitSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) \
    X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage) X(xrReleaseSwapchainImage) \
    X(xrStringToPath) X(xrCreateActionSet) X(xrCreateAction) \
    X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets) X(xrSyncActions) \
    X(xrGetActionStateFloat) X(xrGetActionStateBoolean) X(xrGetActionStateVector2f) \
    X(xrCreateActionSpace) X(xrLocateSpace) X(xrEnumerateViewConfigurationViews) X(xrLocateViews) \
    X(xrApplyHapticFeedback)

#define XR_DECLARE(name) static PFN_##name p##name;
XR_FUNCS(XR_DECLARE)

/*-----------------------------------------------------------------------------
    Raw driver GL (bypassing gl4es)
-----------------------------------------------------------------------------*/
#define GL_FUNCS(X) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) \
    X(PFNGLGETINTEGERVPROC, glGetIntegerv) \
    X(PFNGLISENABLEDPROC, glIsEnabled) \
    X(PFNGLENABLEPROC, glEnable) \
    X(PFNGLDISABLEPROC, glDisable) \
    X(PFNGLGETSTRINGPROC, glGetString) \
    X(PFNGLGETFLOATVPROC, glGetFloatv) \
    X(PFNGLGETBOOLEANVPROC, glGetBooleanv) \
    X(PFNGLCLEARCOLORPROC, glClearColor) \
    X(PFNGLCLEARPROC, glClear) \
    X(PFNGLSCISSORPROC, glScissor) \
    X(PFNGLCOLORMASKPROC, glColorMask)

#define GL_DECLARE(type, name) static type raw_##name;
GL_FUNCS(GL_DECLARE)

/*-----------------------------------------------------------------------------
    State
-----------------------------------------------------------------------------*/
static int xrActive;                // xrStartup succeeded
static int haveLayerSettings;       // XR_FB_composition_layer_settings enabled
static XrInstance instance;
static XrSystemId systemId;
static XrSession session;
static XrSpace localSpace;
static XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
static int sessionRunning;

// One swapchain per render pass (rndPassCount in render.h); each pass's window framebuffer
// is copied to its own target.
#define XR_MAX_PASSES 2
typedef struct
{
    XrSwapchain handle;
    uint32_t imageCount;
    GLuint *framebuffers;           // one per swapchain image
    int width, height;
} PassTarget;
static PassTarget passTargets[XR_MAX_PASSES];
static int scWidth, scHeight;

// Stereo (phase 4b): one swapchain per eye, submitted as a projection layer under the screen quad.
#define EYE_COUNT 2
static PassTarget eyeTargets[EYE_COUNT];
static XrView eyeViews[EYE_COUNT];
static XrView eyeViewsSubmit[EYE_COUNT];    // the real poses, for the projection layer (eyeViews may be turned by debug.hw.headyaw)
static int eyeViewsValid;           // xrLocateViews succeeded for this frame
// Eye swapchains have the runtime's recommended size; eye passes render (and submit) a
// bottom-left part of it, scaled by the XR menu's resolution setting.
static int eyeMaxWidth, eyeMaxHeight;
static int debugStereo;             // 4b-3 test: <data>/xr-debug-stereo -> red/blue eyes + world markers
static int stereoMode;              // the game's 3D view in stereo (4b-4); off only with <data>/xr-cinema
static int stereoFrame;             // this frame draws eye passes (stereoMode and views located)
static int eyeSceneDrawn;           // an eye pass drew the 3D main view this frame (not a menu etc.)
static int64_t scFormat;
static int scIsSrgb, haveSrgbWriteControl;

// Frame in progress: xrFrameBegin .. (xrPassEnd per pass) .. end.
static int inFrame;
static XrFrameState frameState;
static int passCount = 1;
static unsigned passesDone;         // bit per pass copied this frame
static int debugTwoPasses;          // 4b-2 test: <data>/xr-debug-2pass -> two passes, side-by-side screens

/*-----------------------------------------------------------------------------
    Input state. Controls are assigned by role, not by hand: the pointer hand is
    the mouse, the modifier hand holds the keyboard modifiers
    (Docs/controller-mapping.md). Left-handed mode swaps the roles: the XR menu's
    CONTROLS page switches it at any time (setLeftHanded), saved in xr-settings.cfg
    as "lefthanded=". Back compatibility: while the cfg has no such line, the file
    "xr-left-handed" in the data directory turns it on; once the cfg has the line
    (written by any settings save), the cfg wins and the file is ignored.
    Everything else asks xrLeftHanded() or uses pointerHand / modifierHand when it
    needs them, nothing caches the handedness.
-----------------------------------------------------------------------------*/
enum { HAND_LEFT, HAND_RIGHT };
static int pointerHand = HAND_RIGHT, modifierHand = HAND_LEFT;
static int leftHandedCfg = -1;      // "lefthanded=" in xr-settings.cfg, -1: not there

int xrLeftHanded(void)
{
    return pointerHand == HAND_LEFT;
}

static XrActionSet actionSet;
static XrActionSet handActionSet;   // hand interaction profile (xrhand_openxr.c): game hands and the hand test
static XrAction aimAction, triggerAction, gripAction, stickAction, stickClickAction;
static XrAction primaryAction, secondaryAction, menuAction;   // A/X, B/Y, left menu
static XrAction hapticAction;                                  // vibration output (R-1)
static XrPath handPath[2];
static XrSpace aimSpace[2];

typedef struct
{
    float trigger, grip;
    XrVector2f stick;
    int stickClick, primary, secondary, menu;
    int active;                     // the controller's actions are bound and active (held in that hand)
} HandInput;

// Game keys are held and tapped through xrcmd (xrcmd.c): rebindable commands (F, M, Z, Tab)
// go out as the keys the player bound them to.

static int leftButtonDown, rightButtonDown;

// Bare hands (H1, xrhands.c): per hand, the device that serves it follows the runtime's input
// profile (a controller in that hand, or the bare hand), so each role is served independently:
// pointer role = the pointer hand's controller or bare hand, modifier role likewise. A bare hand's
// bindings come back as held keys / mouse buttons / commands and merge with the controller
// mapping. A hand switching device releases only what it held: its controller's controls stop
// (released by the normal path, as when letting go), its gestures stop; a controller picked up
// with a control pressed, or a hand tracked with a pinch closed, counts only after release.
static XrHandsOutput handsOut;
static int handDevice[2];           // XRHANDS_* as last seen (switch detection)
static unsigned controllerUsableSince[2];   // switched to the controller at (ticks), 0 = logged
static int pointerLost;             // the pointer hand is bare and not tracked (or in a system gesture)
static int pointerGrabbing;         // the pointer hand's fist grabs the world (H4): ray frozen, no hover, no clicks
// Hand camera motion (H3 zoom, H4 orbit) not yet given to the game: camJoy* holds at most 0.15 rad
// and x0.8..1.2 a frame, so a fast hand's rest goes in the next frames (1:1 overall).
static float handOrbitPending, handPitchPending, handZoomPending;
// The modifier disc (H3) is drawn on the radial menu's quad (never both: the disc doesn't start
// while the radial menu is open); radialSizeM is that quad's size for the one shown.
static int discOnQuad;
static unsigned char handOnlyKeys[XRK_COUNT];   // keys held only by hand bindings last frame
static int modifierStickEngaged;    // last frame: the modifier controller's stick pressed or pushed
static int pointerTrigger, pointerGrip, modifierTrigger, modifierGrip;  // with hysteresis
static int flickArmed = 1;
// Modifier-stick left/right flicks (Tab / Shift+Tab, or Alt+arrow with X held). Only a
// deliberate push counts, so zooming diagonally doesn't cycle formations by accident:
#define FLICK_TAN_MAX       0.4663f // tan(25 deg): at most 25 degrees off pure left/right
#define FLICK_MIN_X         0.9f    // pushed nearly all the way
#define FLICK_REARM_X       0.3f    // back near the centre before the next flick
#define FLICK_HOLD_MS       300     // Tab only: held this long (Alt+arrow fires at once)
#define FLICK_AFTER_ZOOM_MS 300     // ignored this long after the stick last zoomed (thumb bounce)
#define FLICK_HAPTIC_MS     15      // pulse on the modifier hand when a flick fires
#define FLICK_HAPTIC_AMP    0.3f
static int flickHolding;            // direction and magnitude met since flickHoldStart
static Uint32 flickHoldStart, flickZoomTicks;
static int menuButtonDown, menuLongPressDone;     // long press = XR menu, short press = P
static Uint32 menuButtonDownTicks;
#define MENU_LONG_PRESS_MS 600
static int cursorX = -1, cursorY = -1;

// 3D ray picking (4b-8). While the UI layer is shown and the ray isn't on an interface panel,
// the game's selection works through a virtual "pick camera" at the controller, looking down the
// ray: the game computes selection circles with it (xrPickViewMatrix), and the cursor is put at
// the pixel where that camera's view axis lands (pickCursorX/Y, the ray's spot on the HUD, or the
// centre when the ray misses the HUD). Clicks and hovering then use the game's own rules. While
// the trigger is held the pick camera stays where it was pressed, and the cursor follows the
// ray through it, so a drag (selection rectangle) is a cone from the controller.
static int hudShown;                // last frame showed the UI layer over the stereo view
static int pickActive;              // the game's selection uses the pick camera
static int pickDragging;            // trigger held: pick camera frozen at pickPose
static XrPosef pickPose;            // pick camera (aim pose, LOCAL space)
static XrPosef aimPose;             // pointer hand's aim pose this frame
static int aimValid;
static int pickCursorX, pickCursorY;
// The pick camera's vertical field of view: wider than the HUD's. During a drag the camera
// turns to look halfway between the press ray and the ray now (pickCursorFromRay), its
// projection shifted so the press ray stays on the pixel the game took as the rectangle's
// anchor, and its field of view widens as needed (pickTanY): a selection rectangle can span the
// whole view, and more when the head turns while dragging (up to ~170 degrees between the two
// rays). Pointing back shrinks it again.
#define PICK_FIELD_OF_VIEW 90.0f
#define PICK_TAN_MAX 12.0f              // about 170 degrees
#define PICK_EDGE_MARGIN 0.02f          // NDC kept free at the image edge
static float pickTanY;                  // tan(half the vertical field of view); 0 = PICK_FIELD_OF_VIEW
static XrQuaternionf pickPressOrientation;  // the pick camera at the press (level)
static float pickAxisX, pickAxisY;      // NDC where the view axis lands (the projection's shift)
static Uint32 lastClickTime;
static int lastClickX, lastClickY, clickCount;

// Pop-up menus (right-click menu and its sub-menus) on their own panel (4b-8b): the HUD is a
// wide flat plane, so a menu opened at the pointer far from its centre was seen at a slant. The
// UI pass's menu rectangle is copied to a quad facing the head, placed where the menu was on the
// HUD as it opened, and cleared from the HUD. The pointer's hit on the panel maps back to window
// pixels.
#define PANEL_MARGIN 4                  // pixels around the menu items (borders)
int feMenuBoundsGet(int r[4]);          // FEFlow.c
int feXrScreenOpened(void);             // FEFlow.c: a screen the player opened (or the front end) is up
static PassTarget panelTarget;
static int panelActive;                 // the UI pass's menus go on the panel this frame
static int panelRect[4];                // the menus' window rectangle: x0, y0, x1, y1 (y down)
static int panelAnchorX, panelAnchorY;  // the window pixel at panelAnchor
static XrVector3f panelAnchor, panelRight, panelUp, panelNormal;    // LOCAL space
static XrQuaternionf panelOrientation;
static float panelMetresPerPixel;
static int cursorOnPanel, panelDrag;    // the pointer is on the panel; the trigger was pressed there

// Captions (subtitles, location cards) on their own panels in stereo: on the HUD they were at
// fixed spots, the narration on top of the letterbox bar, seen at a slant when turning. Each
// caption the UI pass drew (subXrCaptionRects) is copied to the panel swapchain like the menus,
// cleared from the HUD, and shown as a quad facing the head, stacked below the line of sight.
// The stack follows the head lazily: it starts moving when the view has turned
// CAPTION_FOLLOW_START_DEG away and eases back.
#define CAPTION_MAX              4
#define CAPTION_DOWN_DEG         18.0f
#define CAPTION_FOLLOW_START_DEG 12.0f
#define CAPTION_FOLLOW_STOP_DEG  1.0f
#define CAPTION_FOLLOW_TIME      0.25f   // seconds (exponential ease)
#define CAPTION_GAP              6       // pixels between stacked captions
int subXrCaptionRects(int rects[][4], int max);    // Subtitle.c
static int captionCount;
static int captionRect[CAPTION_MAX][4]; // window rectangles, top to bottom: x0, y0, x1, y1 (y down)
static int captionPlaced, captionFollowing;
static float captionYaw, captionPitch;  // the stack's direction from the head (radians)
static Uint32 captionTicks;

// Hand tracking not allowed (Android XR asks the player for it) and no controller in use: a hint on
// the last pass, shown like a caption (updatePermission, xrMenuPermissionHintDraw).
#define PERMISSION_POLL_MS 1000
static int permissionHint;
static int permissionHintDrawn;         // this frame's final pass has it, at permissionHintRect
static int permissionHintRect[4];       // window pixels: x0, y0, x1, y1 (y down)

// The first start on a device without controllers: the basic gestures (xrMenuHandsHintDraw), in the
// front end, shown like a caption until a click closes it ("handshint=1" in xr-settings.cfg: closed).
#define HANDS_HINT_MIN_MS 1500          // a click this soon doesn't close it (an idle hand may read as a pinch)
static int handsHintClosed;
static int handsHintDrawn;              // this frame's final pass has it, at handsHintRect
static int handsHintRect[4];
static Uint32 handsHintSince;           // first drawn (0: not yet)
static int handsHintDown;               // the click was held already

// Radial menu (R-4, xrradial.c): drawn after the UI pass was copied to the HUD, into the
// window's top-left XRR_SIZE square, copied to its own swapchain and shown as a quad above the
// modifier hand, facing the head. The pointer ray picks on it too.
#define RADIAL_SIZE_M   0.20f       // the quad's width and height
#define RADIAL_ABOVE_M  0.11f       // its centre above the modifier hand's aim pose
#define DISC_MARGIN_M   0.06f       // modifier disc: its quad reaches this far past the selection circle
#define RADIAL_ABOVE_PALM_M 0.15f   // a bare modifier hand: the centre this far above the palm (clear of
                                    // its fingers, so the pointer fingertip can poke the lower sectors)
// Poking the radial menu with the pointer's index fingertip (H5): the tip's distance in front of
// the disc (towards the head) arms at POKE_ARM_M, presses at POKE_PRESS_M; within POKE_NEAR_M the
// fingertip's spot replaces the ray's (hover and the dot).
#define POKE_ARM_M      0.015f
#define POKE_PRESS_M    0.003f
#define POKE_NEAR_M     0.06f
#define POKE_BEHIND_M   0.04f       // ... and counts as on the disc down to this far behind it (a finger
                                    // that came in over the rim, or a fast poke, is caught there)
static int pokeArmed;
static int radialByPalm;            // the open radial menu was opened by the modifier palm (H5)
static float radialSizeM = RADIAL_SIZE_M;
static PassTarget radialTarget;
static int radialDrawn;             // this frame's image is in radialTarget
static int radialPlaced;            // radialCentre etc. are valid
static XrVector3f radialCentre, radialRight, radialUp, radialNormal;   // LOCAL space
static XrQuaternionf radialOrientation;
static float radialRayHitM;         // pointer ray to the menu's disc, metres (0: not on it)
static int pointerOnRadial;         // the pointer ray is on the open radial menu's disc
static int pointerBlocked;          // ... and owns the pointer (no game drag held): xrPointerBlocked

int mrPointOnMainView(int x, int y);    // mainrgn.c: no interface panel over this pixel
void xrfePatchTextsUpdate(void);       // xrfepatch.c: front-end texts that depend on xrcaps
int mrTaskbarBlocked(void);             // mainrgn.c: the taskbar won't pop up (move command)

// Camera control: the game's joystick hooks (Camera.c), consumed and reset every frame.
extern short camJoyZoom, camJoyDeclination, camJoyRightAscension;
// Options > Gameplay > CAMERA SENSITIVITY (the game's MOUSE SENSITIVITY slider, renamed by
// xrfepatch.c): cameraSensitivitySet sets it to 2^(-1..+1) for slider 0..100, 1 at the default 50.
// Set live while the slider moves; the options' CANCEL puts the saved value back.
extern float CAMERA_MOUSE_SENS;
#define CAM_JOY_ROT_SENS  0.15f     // CAMERA_JOYSTICK_*_SENS in Camera.c
#define CAM_JOY_ZOOM_SENS 0.2f      // CAMERA_JOYSTICK_ZOOM_SENS
#define STICK_DEADZONE    0.15f
#define ROTATE_MAX_RAD_S  1.75f     // ~100 degrees per second at full deflection (sensitivity 1)
#define ZOOM_MAX_PER_S    3.0f      // x3 closer / farther per second at full deflection (sensitivity 1)

static int xrCheck(XrResult r, const char *what)
{
    if (XR_SUCCEEDED(r)) return 1;
    char msg[XR_MAX_RESULT_STRING_SIZE] = "";
    if (pxrResultToString && instance) pxrResultToString(instance, r, msg);
    LOGE("%s failed: %d %s", what, r, msg);
    return 0;
}
#define XR_CHECK(call) xrCheck((call), #call)

static XrPath path(const char *s)
{
    XrPath p = XR_NULL_PATH;
    XR_CHECK(pxrStringToPath(instance, s, &p));
    return p;
}

/*-----------------------------------------------------------------------------
    World scale presets (XR menu). "Focus" presets keep the camera's focus point a
    fixed distance ahead, so zooming scales the model; "fixed" presets keep game
    units per metre constant, so zooming moves the player.
-----------------------------------------------------------------------------*/
typedef struct
{
    const char *name;
    const char *description;
    float focusMetres;          // > 0: units per metre = camera distance / focusMetres
    float unitsPerMetre;        // otherwise this
} ScalePreset;

static const ScalePreset scalePresets[] = {
    {"DESK 1 M",     "Focus 1 m ahead. Small model within reach, strongest depth.", 1.0f, 0.0f},
    {"DESK 2 M",     "Focus 2 m ahead. Tabletop model.",                           2.0f, 0.0f},
    {"TABLE 5 M",    "Focus 5 m ahead. Large war table (default).",                5.0f, 0.0f},
    {"FIXED 1:1000", "1 m = 1000 units. Zooming flies you in and out.",            0.0f, 1000.0f},
    {"REAL SCALE",   "1 m = 1 unit. Ships at true size; little depth when far.",   0.0f, 1.0f},
};
#define SCALE_PRESET_COUNT ((int)(sizeof(scalePresets) / sizeof(scalePresets[0])))
#define SCALE_DEFAULT 2      // TABLE 5 M: the user's pick (2026-11-14)
#define SCALE_BLEND_MS 500

static const struct { float scale; const char *description; } eyeResolutions[] = {
    {0.55f, "Lightest load."},
    {0.70f, "Balanced."},
    {0.85f, "Sharper."},
    {1.00f, "The headset's recommended size, sharpest (default)."},
};
#define EYE_RES_COUNT ((int)(sizeof(eyeResolutions) / sizeof(eyeResolutions[0])))
#define EYE_RES_DEFAULT 3    // 100%: holds 72 fps in the tutorial (2026-11-14)
static int eyeResolution = EYE_RES_DEFAULT;
// 4b-11b: both eyes drawn in one pass (gl4es draws each batch twice, see render.c), else one
// pass per eye. In the XR menu for comparing; saved.
static int singlePass = 1;
// 3B: the render layer's own shaders and vertex buffers for the hot paths (rlayer.c), else the
// old gl4es path. In the XR menu for comparing; saved.
static int newRenderer = 1;
// Frame rate counter on the HUD (render.c): off by default (it was always on for 4b-11
// performance testing); XR menu SHOW FPS, saved.
static int showFps = 0;
// MIX HANDS AND CONTROLLERS (XR menu > CONTROLS, "mixhands=" in xr-settings.cfg): on = each hand is
// a controller or a bare hand on its own (XR_META_simultaneous_hands_and_controllers resumed);
// off = the runtime's default, both hands are controllers or both are hands. Applied live
// (updateInput asks the source every frame; it calls the runtime only on a change).
static int mixHands = 1;

// HUD SIZE (XR menu, "hudsize=" in xr-settings.cfg; only where the view is too narrow for the
// standard HUD): 0 = FIT, the HUD fits the view; 1 = LARGE, its standard size, read by turning
// the head. Screens and menus the player opens always have their standard size.
static int hudLarge = 0;

// Frame rate, measured between xrFrameBegin calls; shown in the XR menu and logged.
static Uint64 fpsWindowStart;
static int fpsFrames;
static float fpsLast;

static int scalePreset = SCALE_DEFAULT, scalePresetFrom = SCALE_DEFAULT;
static Uint32 scaleChangeTicks;
static char settingsPath[1024];

// The XR menu pauses the game while open.
typedef unsigned int bool32_t;      // the game's bool32 (Types.h)
extern bool32_t universePause, gameIsRunning;
extern int piePointSpecMode;        // PiePlate.h: PSM_Idle (0) unless a move destination is being picked
static int menuOpen, menuPausedGame;

static float presetUnitsPerMetre(int preset, float cameraDistance)
{
    const ScalePreset *p = &scalePresets[preset];
    return p->focusMetres > 0.0f ? cameraDistance / p->focusMetres : p->unitsPerMetre;
}

float xrUnitsPerMetre(float cameraDistance)
{
    float to = presetUnitsPerMetre(scalePreset, cameraDistance);
    Uint32 elapsed = SDL_GetTicks() - scaleChangeTicks;
    if (scalePresetFrom == scalePreset || elapsed >= SCALE_BLEND_MS) return to;
    // blend in log space: the presets differ by orders of magnitude
    float from = presetUnitsPerMetre(scalePresetFrom, cameraDistance);
    float t = (float)elapsed / SCALE_BLEND_MS;
    t = t * t * (3.0f - 2.0f * t);
    return expf(logf(from) + (logf(to) - logf(from)) * t);
}

static void loadSettings(void)
{
    const char *data = getenv("HW_Data");
    snprintf(settingsPath, sizeof(settingsPath), "%s/xr-settings.cfg", data ? data : ".");
    FILE *f = fopen(settingsPath, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f))
    {
        int v;
        if (sscanf(line, "scale=%d", &v) == 1 && v >= 0 && v < SCALE_PRESET_COUNT)
        {
            scalePreset = scalePresetFrom = v;
        }
        if (sscanf(line, "eyeres=%d", &v) == 1 && v >= 0 && v < EYE_RES_COUNT)
        {
            eyeResolution = v;
        }
        if (sscanf(line, "singlepass=%d", &v) == 1) singlePass = v != 0;
        if (sscanf(line, "newrenderer=%d", &v) == 1) newRenderer = v != 0;
        if (sscanf(line, "showfps=%d", &v) == 1) showFps = v != 0;
        if (sscanf(line, "cheatru=%d", &v) == 1) xrCheatSet(XRCHEAT_INFINITE_RU, v);
        if (sscanf(line, "cheatbuild=%d", &v) == 1) xrCheatSet(XRCHEAT_FAST_BUILD, v);
        if (sscanf(line, "cheatsensors=%d", &v) == 1) xrCheatSet(XRCHEAT_FULL_SENSORS, v);
        if (sscanf(line, "lefthanded=%d", &v) == 1) leftHandedCfg = v != 0;
        if (sscanf(line, "mixhands=%d", &v) == 1) mixHands = v != 0;
        if (sscanf(line, "hudsize=%d", &v) == 1) hudLarge = v != 0;
        if (sscanf(line, "handshint=%d", &v) == 1) handsHintClosed = v != 0;
    }
    fclose(f);
    LOGI("settings: scale preset %d (%s), eye resolution %d%%, show fps %d, mix hands and controllers %d, hud size %s", scalePreset,
         scalePresets[scalePreset].name, (int)(eyeResolutions[eyeResolution].scale * 100.0f + 0.5f), showFps, mixHands,
         hudLarge ? "large" : "fit");
}

static void saveSettings(void)
{
    FILE *f = fopen(settingsPath, "w");
    if (!f) { LOGE("can't write %s", settingsPath); return; }
    // (lefthanded= always written: from then on the cfg decides, not xr-left-handed)
    fprintf(f, "scale=%d\neyeres=%d\nsinglepass=%d\nnewrenderer=%d\ncheatru=%d\ncheatbuild=%d\ncheatsensors=%d\n"
            "lefthanded=%d\nshowfps=%d\nmixhands=%d\nhudsize=%d\nhandshint=%d\n",
            scalePreset, eyeResolution, singlePass, newRenderer,
            xrCheatGet(XRCHEAT_INFINITE_RU), xrCheatGet(XRCHEAT_FAST_BUILD), xrCheatGet(XRCHEAT_FULL_SENSORS),
            xrLeftHanded(), showFps, mixHands, hudLarge, handsHintClosed);
    fclose(f);
}

static void setScalePreset(int preset)
{
    if (preset == scalePreset) return;
    scalePresetFrom = scalePreset;
    scalePreset = preset;
    scaleChangeTicks = SDL_GetTicks();
    saveSettings();
    LOGI("scale preset %d (%s)", preset, scalePresets[preset].name);
}

static void eyeRenderSize(int *w, int *h)
{
    float s = eyeResolutions[eyeResolution].scale;
    *w = ((int)(eyeMaxWidth * s) + 1) & ~1;
    *h = ((int)(eyeMaxHeight * s) + 1) & ~1;
    if (*w > eyeMaxWidth) *w = eyeMaxWidth;
    if (*h > eyeMaxHeight) *h = eyeMaxHeight;
}

static void setEyeResolution(int r)
{
    if (r == eyeResolution) return;
    eyeResolution = r;
    saveSettings();
    int w, h;
    eyeRenderSize(&w, &h);
    LOGI("eye resolution %d%% (%dx%d)", (int)(eyeResolutions[r].scale * 100.0f + 0.5f), w, h);
}

/*-----------------------------------------------------------------------------
    XR menu items (drawn by xrmenu.c). Main page: a header and the scale presets, a
    header and the eye resolutions with the BOTH EYES IN ONE PASS, NEW RENDERER,
    SHOW FPS and (narrow view only) HUD SIZE toggles, a header, CONTROLS > and CHEATS >, which open
    the CONTROLS page (the LEFT-HANDED switch above the controller page's mapping
    and radial menu, xrctlpage.c) and the CHEATS page (toggles and actions from
    xrcheats.c). BACK or B returns.
-----------------------------------------------------------------------------*/
#define MENU_SCALE_FIRST 1
#define MENU_RES_HEADER  (MENU_SCALE_FIRST + SCALE_PRESET_COUNT)
#define MENU_RES_FIRST   (MENU_RES_HEADER + 1)
#define MENU_SINGLE_PASS (MENU_RES_FIRST + EYE_RES_COUNT)   // toggle: both eyes in one pass
#define MENU_NEW_RENDERER (MENU_SINGLE_PASS + 1) // toggle: render layer (3B)
#define MENU_SHOW_FPS    (MENU_NEW_RENDERER + 1) // toggle: frame rate counter on the HUD
#define MENU_HUD_SIZE    (MENU_SHOW_FPS + 1)     // toggle: FIT / LARGE; left out where FIT is the standard size
#define MENU_GAME_HEADER (MENU_HUD_SIZE + 1)
#define MENU_CONTROLS    (MENU_GAME_HEADER + 1)     // opens the CONTROLS page
#define MENU_CHEATS      (MENU_CONTROLS + 1)        // opens the CHEATS page
#define MENU_ITEM_COUNT  (MENU_CHEATS + 1)

// CHEATS page (xrcheats.c): the toggles, then the actions.
#define CHEAT_HEADER        0
#define CHEAT_TOGGLE_FIRST  1
#define CHEAT_ACTION_HEADER (CHEAT_TOGGLE_FIRST + XRCHEAT_TOGGLE_COUNT)
#define CHEAT_ALL_TECH      (CHEAT_ACTION_HEADER + 1)
#define CHEAT_CUTSCENE      (CHEAT_ALL_TECH + 1)
#define CHEAT_SKIP          (CHEAT_CUTSCENE + 1)
#define CHEAT_ITEM_COUNT    (CHEAT_SKIP + 1)
#define SKIP_CONFIRM_MS     3000

// CONTROLS page: the switches, then one of the controller help pages (xrctlpage.c) as panel
// content, picked by the HELP item (H5: three pages don't fit one under the other any more).
#define CTL_LEFT_HANDED     0
#define CTL_MIX_HANDS       1       // left out on a device without controllers
#define CTL_HELP            2       // cycles CONTROLLERS (if there are any) -> RADIAL MENU -> HANDS
#define CTL_CONTENT         3
#define CTL_ITEM_COUNT      4
static int ctlHelpPage = XRMENU_CONTENT_CONTROLLERS;   // XRMENU_CONTENT_*; set when the page opens

static const struct { const char *name, *description; } cheatToggles[XRCHEAT_TOGGLE_COUNT] = {
    {"INFINITE RU",  "Keeps your resource units topped up at 99999."},
    {"FAST BUILD",   "Ships build 10 times faster."},
    {"FULL SENSORS", "Sensor level 2: the sensors manager shows every enemy ship."},
};

enum { MENU_PAGE_MAIN, MENU_PAGE_CHEATS, MENU_PAGE_CONTROLS };
static int menuPage;
static Uint32 skipConfirmTicks;     // SKIP MISSION clicked once at this time (0: not armed)
static int allTechDone;             // ALL TECHNOLOGY used since the menu opened

static void setMenuOpen(int open);
static void saveSettings(void);
static void setLeftHanded(int left);
static void setMixHands(int on);

int xrMenuIsOpen(void) { return menuOpen; }
int xrSinglePassStereo(void) { return singlePass; }
int xrNewRenderer(void) { return newRenderer; }
int xrShowFps(void) { return showFps; }
static int hudSizeOffered(void)
{
    return xrCapsPolicy()->uiFovDeg < XRCAPS_UI_FOV_DEG;
}
// The main page's row -> MENU_*.
static int mainPageItem(int row)
{
    return row >= MENU_HUD_SIZE && !hudSizeOffered() ? row + 1 : row;
}
// The CONTROLS page's row -> CTL_*.
static int controlsPageItem(int row)
{
    return row >= CTL_MIX_HANDS && xrCapsPolicy()->handsOnly ? row + 1 : row;
}
int xrMenuItemCount(void)
{
    if (menuPage == MENU_PAGE_CHEATS) return CHEAT_ITEM_COUNT;
    if (menuPage == MENU_PAGE_CONTROLS) return xrCapsPolicy()->handsOnly ? CTL_ITEM_COUNT - 1 : CTL_ITEM_COUNT;
    return hudSizeOffered() ? MENU_ITEM_COUNT : MENU_ITEM_COUNT - 1;
}
int xrBareHandInUse(void)
{
    return handsOut.device[0] == XRHANDS_HANDS || handsOut.device[1] == XRHANDS_HANDS;
}
float xrFramesPerSecond(void) { return fpsLast; }

static unsigned long long perfTicks[XRPERF_COUNT];
static unsigned long long perfWaitTicks;
void xrPerfAdd(int slot, unsigned long long ticks)
{
    if (slot >= 0 && slot < XRPERF_COUNT) perfTicks[slot] += ticks;
}
static long long perfCounts[XRCOUNT_COUNT];
void xrPerfCount(int slot, int n)
{
    if (slot >= 0 && slot < XRCOUNT_COUNT) perfCounts[slot] += n;
}
extern int xrPerfShipCount(void);       // render.c
extern int xrPerfSensorsActive(void);   // render.c
extern int xrPerfSensorsOnePass(void);  // render.c
const char *xrMenuTitle(void)
{
    return menuPage == MENU_PAGE_CHEATS ? "XR SETTINGS  >  CHEATS"
         : menuPage == MENU_PAGE_CONTROLS ? "XR SETTINGS  >  CONTROLS" : "XR SETTINGS";
}
const char *xrMenuCloseLabel(void) { return menuPage != MENU_PAGE_MAIN ? "BACK" : "CLOSE"; }
const char *xrMenuHint(void)
{
    if (handsOut.device[pointerHand] == XRHANDS_HANDS && !xrCapsPolicy()->showMicroHelp)
        return menuPage != MENU_PAGE_MAIN ? "Pinch: choose.  BACK: back.  Hold the menu gesture: close."
                                          : "Pinch: choose.  CLOSE or hold the menu gesture: close.";
    if (handsOut.device[pointerHand] == XRHANDS_HANDS)   // (a bare pointer hand, H5)
        return menuPage != MENU_PAGE_MAIN ? "Pinch: choose.  Thumb swipe back: back.  Hold the menu gesture: close."
                                          : "Pinch: choose.  Thumb swipe back or hold the menu gesture: close.";
    // B is the pointer hand's second face button: Y in left-handed mode
    if (xrLeftHanded())
        return menuPage != MENU_PAGE_MAIN ? "Trigger: choose.  Y: back.  Hold MENU: close.  Game is paused while open."
                                          : "Trigger: choose.  Y or hold MENU: close.  Game is paused while open.";
    return menuPage != MENU_PAGE_MAIN ? "Trigger: choose.  B: back.  Hold MENU: close.  Game is paused while open."
                                      : "Trigger: choose.  B or hold MENU: close.  Game is paused while open.";
}

// The help page shown on the CONTROLS page: no controllers' page on a device without them.
static int helpPage(void)
{
    if (ctlHelpPage == XRMENU_CONTENT_CONTROLLERS && !xrCapsPolicy()->showControllerHelp) return XRMENU_CONTENT_HANDS;
    return ctlHelpPage;
}

static int skipArmed(void)
{
    return skipConfirmTicks != 0 && SDL_GetTicks() - skipConfirmTicks < SKIP_CONFIRM_MS;
}

static void cheatItemGet(int i, XrMenuItem *item)
{
    int available = xrCheatAvailable();
    if (i == CHEAT_HEADER)
    {
        item->header = 1;
        item->name = available ? "CHEATS (SAVED, CAMPAIGN MISSIONS ONLY)"
                               : "CHEATS (SAVED; INACTIVE: NOT IN A CAMPAIGN MISSION)";
    }
    else if (i < CHEAT_ACTION_HEADER)
    {
        int c = i - CHEAT_TOGGLE_FIRST;
        item->name = cheatToggles[c].name;
        item->description = cheatToggles[c].description;
        item->selected = xrCheatGet(c);
    }
    else if (i == CHEAT_ACTION_HEADER)
    {
        item->header = 1;
        item->name = "ACTIONS";
    }
    else if (i == CHEAT_ALL_TECH)
    {
        item->name = "ALL TECHNOLOGY";
        item->description = allTechDone ? "Done: every research topic is unlocked."
                                        : "Unlocks every research topic now.";
        item->disabled = !available;
    }
    else if (i == CHEAT_CUTSCENE)
    {
        int possible = xrCheatCutscenePossible();
        item->name = "PLAY MISSION CUTSCENE";
        item->description = possible ? "Replays the opening cutscene. Save first: ships may move."
                          : !available ? "Only in a campaign mission."
                          : xrCheatSkipMissionPossible() ? "This mission has no opening cutscene."
                                                         : "Not now: wait for the cutscene or jump to finish.";
        item->disabled = !possible;
    }
    else
    {
        int possible = xrCheatSkipMissionPossible();
        item->name = skipArmed() ? "SKIP MISSION: CLICK AGAIN TO CONFIRM" : "SKIP MISSION";
        item->description = possible ? "Ends this mission as won: the fleet jumps to the next one."
                          : available ? "Not now: wait for the cutscene or jump to finish."
                                      : "Only in a campaign mission.";
        item->disabled = !possible;
        item->selected = skipArmed();
    }
}

void xrMenuItemGet(int i, XrMenuItem *item)
{
    static char resNames[EYE_RES_COUNT][32];
    static char cheatSummary[96];
    memset(item, 0, sizeof(*item));
    if (menuPage == MENU_PAGE_MAIN) i = mainPageItem(i);
    else if (menuPage == MENU_PAGE_CONTROLS) i = controlsPageItem(i);
    if (menuPage == MENU_PAGE_CHEATS)
    {
        cheatItemGet(i, item);
    }
    else if (menuPage == MENU_PAGE_CONTROLS)
    {
        if (i == CTL_LEFT_HANDED)
        {
            item->name = "LEFT-HANDED";
            if (xrCapsPolicy()->handsOnly)
                item->description = xrLeftHanded()
                    ? "On: the left hand points and clicks, the right one opens the disc and the radial menu."
                    : "Off: the right hand points and clicks, the left one opens the disc and the radial menu.";
            else item->description = xrLeftHanded()
                ? "On: the left controller points and clicks, the right one holds the modifiers."
                : "Off: the right controller points and clicks, the left one holds the modifiers.";
            item->selected = xrLeftHanded();
        }
        else if (i == CTL_MIX_HANDS)
        {
            int state = htSourceSimultaneousState();
            item->name = "MIX HANDS AND CONTROLLERS";
            item->description = state < 0 ? "Not offered by this headset: both hands are controllers or both are hands."
                              : mixHands ? "On: each hand is its controller or a bare hand on its own (one of each works)."
                                         : "Off: both hands are controllers or both are bare hands, switched together.";
            item->selected = mixHands;
            item->disabled = state < 0;
        }
        else if (i == CTL_HELP)
        {
            item->name = helpPage() == XRMENU_CONTENT_HANDS ? "SHOWN: HANDS  >"
                       : helpPage() == XRMENU_CONTENT_RADIAL ? "SHOWN: RADIAL MENU  >" : "SHOWN: CONTROLLERS  >";
            item->description = xrCapsPolicy()->showControllerHelp
                ? "Select to show the next page: controllers, radial menu, bare hands."
                : "Select to show the next page: radial menu, bare hands.";
        }
        else
        {
            item->content = helpPage();
        }
    }
    else if (i == 0 || i == MENU_RES_HEADER || i == MENU_GAME_HEADER)
    {
        item->header = 1;
        item->name = i == 0 ? "WORLD SCALE" : i == MENU_RES_HEADER ? "EYE RESOLUTION" : "GAME";
    }
    else if (i < MENU_RES_HEADER)
    {
        int p = i - MENU_SCALE_FIRST;
        item->name = scalePresets[p].name;
        item->description = scalePresets[p].description;
        item->selected = p == scalePreset;
    }
    else if (i == MENU_SINGLE_PASS)
    {
        item->name = "BOTH EYES IN ONE PASS";
        item->description = singlePass ? "On: the scene is prepared once and drawn for both eyes (faster)."
                                       : "Off: the whole scene is drawn once per eye (for comparison).";
        item->selected = singlePass;
    }
    else if (i == MENU_NEW_RENDERER)
    {
        item->name = "NEW RENDERER";
        item->description = newRenderer ? "On: ships are drawn with the new shaders and vertex buffers (3B, in progress)."
                                        : "Off: everything is drawn through the old path (gl4es).";
        item->selected = newRenderer;
    }
    else if (i == MENU_SHOW_FPS)
    {
        item->name = "SHOW FPS";
        item->description = showFps ? "On: the frame rate is shown at the top of the view."
                                    : "Off: no frame rate counter (it is still shown in this menu).";
        item->selected = showFps;
    }
    else if (i == MENU_HUD_SIZE)
    {
        item->name = hudLarge ? "HUD SIZE: LARGE" : "HUD SIZE: FIT";
        item->description = hudLarge ? "The HUD is larger than the view: turn your head to read the edges. Select for FIT."
                                     : "The HUD fits the view, menus keep their size. Select for LARGE.";
        item->selected = hudLarge;
    }
    else if (i < MENU_GAME_HEADER)
    {
        int r = i - MENU_RES_FIRST;
        float s = eyeResolutions[r].scale;
        snprintf(resNames[r], sizeof(resNames[r]), "%d%%   %d x %d", (int)(s * 100.0f + 0.5f),
                 ((int)(eyeMaxWidth * s) + 1) & ~1, ((int)(eyeMaxHeight * s) + 1) & ~1);
        item->name = resNames[r];
        item->description = eyeResolutions[r].description;
        item->selected = r == eyeResolution;
    }
    else if (i == MENU_CONTROLS)
    {
        item->name = "CONTROLS  >";
        if (xrCapsPolicy()->handsOnly)
            item->description = xrLeftHanded() ? "Hand gestures, radial menu, left-handed. Now: left-handed."
                                               : "Hand gestures, radial menu, left-handed. Now: right-handed.";
        else item->description = xrLeftHanded() ? "Controller mapping, radial menu, left-handed, mixing hands. Now: left-handed."
                                                : "Controller mapping, radial menu, left-handed, mixing hands. Now: right-handed.";
    }
    else
    {   // CHEATS >, with the toggles that are on
        int c, n = 0;
        cheatSummary[0] = 0;
        for (c = 0; c < XRCHEAT_TOGGLE_COUNT; c++)
        {
            if (!xrCheatGet(c)) continue;
            snprintf(cheatSummary + strlen(cheatSummary), sizeof(cheatSummary) - strlen(cheatSummary),
                     "%s%s", n++ ? ", " : "On: ", cheatToggles[c].name);
        }
        item->name = "CHEATS  >";
        item->description = n ? cheatSummary : "Infinite RU, fast build, full sensors, all technology, cutscene, skip mission.";
    }
}

static void menuItemActivate(int i)
{
    if (menuPage == MENU_PAGE_CHEATS)
    {
        if (i >= CHEAT_TOGGLE_FIRST && i < CHEAT_ACTION_HEADER)
        {
            int c = i - CHEAT_TOGGLE_FIRST;
            xrCheatSet(c, !xrCheatGet(c));
            saveSettings();
            LOGI("cheat %s %s", cheatToggles[c].name, xrCheatGet(c) ? "on" : "off");
        }
        else if (i == CHEAT_ALL_TECH && xrCheatAvailable())
        {
            xrCheatAllTechnology();
            allTechDone = 1;
        }
        else if (i == CHEAT_CUTSCENE && xrCheatCutscenePossible())
        {
            xrCheatCutsceneRequest();
            setMenuOpen(0);
        }
        else if (i == CHEAT_SKIP && xrCheatSkipMissionPossible())
        {
            if (skipArmed())
            {
                skipConfirmTicks = 0;
                xrCheatSkipMissionRequest();
                setMenuOpen(0);
            }
            else
            {
                skipConfirmTicks = SDL_GetTicks();
                if (!skipConfirmTicks) skipConfirmTicks = 1;
            }
        }
        return;
    }
    if (menuPage == MENU_PAGE_CONTROLS)
    {
        i = controlsPageItem(i);
        if (i == CTL_LEFT_HANDED) setLeftHanded(!xrLeftHanded());
        else if (i == CTL_HELP)
        {
            ctlHelpPage = helpPage() == XRMENU_CONTENT_CONTROLLERS ? XRMENU_CONTENT_RADIAL
                        : helpPage() == XRMENU_CONTENT_RADIAL ? XRMENU_CONTENT_HANDS
                        : xrCapsPolicy()->showControllerHelp ? XRMENU_CONTENT_CONTROLLERS : XRMENU_CONTENT_RADIAL;
            LOGI("XR menu: controls help page %d", helpPage());
        }
        else if (i == CTL_MIX_HANDS && htSourceSimultaneousState() >= 0) setMixHands(!mixHands);
        return;
    }
    i = mainPageItem(i);
    if (i >= MENU_SCALE_FIRST && i < MENU_RES_HEADER) setScalePreset(i - MENU_SCALE_FIRST);
    else if (i == MENU_SINGLE_PASS)
    {
        singlePass = !singlePass;
        saveSettings();
        LOGI("both eyes in one pass: %s", singlePass ? "on" : "off");
    }
    else if (i == MENU_NEW_RENDERER)
    {
        newRenderer = !newRenderer;
        saveSettings();
        LOGI("new renderer: %s", newRenderer ? "on" : "off");
    }
    else if (i == MENU_SHOW_FPS)
    {
        showFps = !showFps;
        saveSettings();
        LOGI("show fps: %s", showFps ? "on" : "off");
    }
    else if (i == MENU_HUD_SIZE)
    {   // (from the next frame's passes on, uiFovUpdate)
        hudLarge = !hudLarge;
        saveSettings();
    }
    else if (i >= MENU_RES_FIRST && i < MENU_SINGLE_PASS) setEyeResolution(i - MENU_RES_FIRST);
    else if (i == MENU_CHEATS)
    {
        menuPage = MENU_PAGE_CHEATS;
        skipConfirmTicks = 0;
    }
    else if (i == MENU_CONTROLS)
    {
        menuPage = MENU_PAGE_CONTROLS;
        // the help page for what the player holds now: a bare hand -> the hands' page
        ctlHelpPage = xrCapsHelpHandsFirst(xrCapsPolicy(), xrBareHandInUse()) ? XRMENU_CONTENT_HANDS
                                                                              : XRMENU_CONTENT_CONTROLLERS;
    }
}

// CLOSE / BACK button and B: a sub-page (CHEATS, CONTROLS) goes back to the main page.
static void menuBack(void)
{
    if (menuPage != MENU_PAGE_MAIN)
    {
        menuPage = MENU_PAGE_MAIN;
        skipConfirmTicks = 0;
    }
    else
    {
        setMenuOpen(0);
    }
}

/*-----------------------------------------------------------------------------
    Startup
-----------------------------------------------------------------------------*/
static int loadGl(void)
{
    void *lib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { LOGE("dlopen libGLESv2.so: %s", dlerror()); return 0; }
#define GL_LOAD(type, name) \
    if (!(raw_##name = (type)dlsym(lib, #name))) { LOGE("missing %s", #name); return 0; }
    GL_FUNCS(GL_LOAD)
    return 1;
}

static int loadLoader(void)
{
    void *lib = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { LOGE("dlopen libopenxr_loader.so: %s", dlerror()); return 0; }
    pxrGetInstanceProcAddr = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
    if (!pxrGetInstanceProcAddr) { LOGE("missing xrGetInstanceProcAddr"); return 0; }
    return 1;
}

static int createInstance(JavaVM *vm, jobject activity)
{
    PFN_xrInitializeLoaderKHR initLoader = NULL;
    pxrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&initLoader);
    if (initLoader)
    {
        XrLoaderInitInfoAndroidKHR li = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM = vm;
        li.applicationContext = activity;
        if (!XR_CHECK(initLoader((XrLoaderInitInfoBaseHeaderKHR *)&li))) return 0;
    }

    PFN_xrCreateInstance createInstanceFn = NULL;
    pxrGetInstanceProcAddr(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&createInstanceFn);
    if (!createInstanceFn) { LOGE("missing xrCreateInstance"); return 0; }

    const char *extensions[12] = {
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
        XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
    };
    int extensionCount = 2;

    // Optional: layer super-sampling / sharpening (sharper UI text on the screen quad).
    PFN_xrEnumerateInstanceExtensionProperties enumExt = NULL;
    pxrGetInstanceProcAddr(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", (PFN_xrVoidFunction *)&enumExt);
    if (enumExt)
    {
        uint32_t n = 0;
        if (XR_SUCCEEDED(enumExt(NULL, 0, &n, NULL)) && n > 0)
        {
            XrExtensionProperties *props = SDL_calloc(n, sizeof(*props));
            for (uint32_t i = 0; i < n; i++) props[i].type = XR_TYPE_EXTENSION_PROPERTIES;
            if (XR_SUCCEEDED(enumExt(NULL, n, &n, props)))
            {
                for (uint32_t i = 0; i < n; i++)
                {
                    if (!strcmp(props[i].extensionName, XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME))
                        haveLayerSettings = 1;
                }
                if (haveLayerSettings) extensions[extensionCount++] = XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME;
                // hand tracking test (H0, xrhand.c); also logs the whole list
                extensionCount = xrHandPickExtensions(props, n, extensions, extensionCount, 12);
            }
            SDL_free(props);
        }
    }
    LOGI("%s: %s", XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME, haveLayerSettings ? "yes" : "no");

    XrInstanceCreateInfoAndroidKHR android = {XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = activity;

    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    ci.next = &android;
    strncpy(ci.applicationInfo.applicationName, "Homeworld XR", XR_MAX_APPLICATION_NAME_SIZE - 1);
    ci.applicationInfo.applicationVersion = 1;
    strncpy(ci.applicationInfo.engineName, "HomeworldSDL", XR_MAX_ENGINE_NAME_SIZE - 1);
    ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ci.enabledExtensionCount = (uint32_t)extensionCount;
    ci.enabledExtensionNames = extensions;
    if (!XR_CHECK(createInstanceFn(&ci, &instance))) return 0;

#define XR_LOAD(name) \
    if (!XR_CHECK(pxrGetInstanceProcAddr(instance, #name, (PFN_xrVoidFunction *)&p##name))) return 0;
    XR_FUNCS(XR_LOAD)

    XrInstanceProperties ip = {XR_TYPE_INSTANCE_PROPERTIES};
    if (XR_CHECK(pxrGetInstanceProperties(instance, &ip)))
        LOGI("runtime: %s %d.%d.%d", ip.runtimeName, (int)XR_VERSION_MAJOR(ip.runtimeVersion),
             (int)XR_VERSION_MINOR(ip.runtimeVersion), (int)XR_VERSION_PATCH(ip.runtimeVersion));
    return 1;
}

// The system's name and the ways it can show our picture (opaque, or over the room), for xrcaps.
static void readSystemCaps(void)
{
    XrCapsFacts facts = *xrCapsFacts();
    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES};
    if (XR_CHECK(pxrGetSystemProperties(instance, systemId, &sp)))
        SDL_strlcpy(facts.systemName, sp.systemName, sizeof(facts.systemName));

    XrEnvironmentBlendMode modes[8];
    uint32_t n = 0;
    if (XR_CHECK(pxrEnumerateEnvironmentBlendModes(instance, systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                   8, &n, modes)))
    {
        for (uint32_t i = 0; i < n; i++)
        {
            LOGI("blend mode %u: %d%s", i, (int)modes[i],
                 modes[i] == XR_ENVIRONMENT_BLEND_MODE_OPAQUE ? " (opaque)" :
                 modes[i] == XR_ENVIRONMENT_BLEND_MODE_ADDITIVE ? " (additive)" :
                 modes[i] == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND ? " (alpha blend)" : "");
            switch (modes[i])
            {
                case XR_ENVIRONMENT_BLEND_MODE_OPAQUE:      facts.displayModes |= 1u << XRDISPLAY_OPAQUE; break;
                case XR_ENVIRONMENT_BLEND_MODE_ADDITIVE:    facts.displayModes |= 1u << XRDISPLAY_ADDITIVE; break;
                case XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND: facts.displayModes |= 1u << XRDISPLAY_ALPHA_BLEND; break;
                default: break;
            }
        }
    }
    xrCapsSetFacts(&facts);
}

static int createSession(void)
{
    XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!XR_CHECK(pxrGetSystem(instance, &sgi, &systemId))) return 0;
    readSystemCaps();

    // Required before xrCreateSession.
    XrGraphicsRequirementsOpenGLESKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    if (!XR_CHECK(pxrGetOpenGLESGraphicsRequirementsKHR(instance, systemId, &req))) return 0;
    LOGI("GLES requirement: %d.%d - %d.%d",
         XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
         XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));

    // Bind to the context SDL created and made current.
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext context = eglGetCurrentContext();
    EGLint configId = 0, count = 0;
    EGLConfig config = 0;
    eglQueryContext(display, context, EGL_CONFIG_ID, &configId);
    EGLint attribs[] = {EGL_CONFIG_ID, configId, EGL_NONE};
    if (!eglChooseConfig(display, attribs, &config, 1, &count) || count < 1)
    {
        LOGE("no EGLConfig for config id %d", configId);
        return 0;
    }

    XrGraphicsBindingOpenGLESAndroidKHR binding = {XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    binding.display = display;
    binding.config = config;
    binding.context = context;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &binding;
    sci.systemId = systemId;
    if (!XR_CHECK(pxrCreateSession(instance, &sci, &session))) return 0;

    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rs.poseInReferenceSpace.orientation.w = 1.0f;
    return XR_CHECK(pxrCreateReferenceSpace(session, &rs, &localSpace));
}

static int createPassTarget(PassTarget *target, int width, int height);

static int createEyeSwapchains(void)
{
    XrViewConfigurationView views[EYE_COUNT];
    uint32_t n = 0;
    for (int i = 0; i < EYE_COUNT; i++)
    {
        memset(&views[i], 0, sizeof(views[i]));
        views[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    }
    if (!XR_CHECK(pxrEnumerateViewConfigurationViews(instance, systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                     EYE_COUNT, &n, views))) return 0;
    if (n != EYE_COUNT) { LOGE("expected %d views, got %u", EYE_COUNT, n); return 0; }

    // Eye passes render into an offscreen framebuffer of this size (render.c); the resolution
    // setting picks how much of it is used, so it can change without new swapchains.
    int w = (int)views[0].recommendedImageRectWidth, h = (int)views[0].recommendedImageRectHeight;
    if (w > (int)views[0].maxImageRectWidth) w = views[0].maxImageRectWidth;
    if (h > (int)views[0].maxImageRectHeight) h = views[0].maxImageRectHeight;
    eyeMaxWidth = w;
    eyeMaxHeight = h;
    {
        XrCapsFacts facts = *xrCapsFacts();
        facts.eyeWidth = (int)views[0].recommendedImageRectWidth;
        facts.eyeHeight = (int)views[0].recommendedImageRectHeight;
        xrCapsSetFacts(&facts);
    }
    for (int i = 0; i < EYE_COUNT; i++)
    {
        LOGI("eye %d: recommended %ux%u (max %ux%u), swapchain %dx%d", i, views[i].recommendedImageRectWidth,
             views[i].recommendedImageRectHeight, views[i].maxImageRectWidth, views[i].maxImageRectHeight, w, h);
        if (!createPassTarget(&eyeTargets[i], w, h)) return 0;
    }
    for (int i = 0; i < EYE_COUNT; i++)
    {
        eyeViews[i].type = XR_TYPE_VIEW;
        eyeViews[i].next = NULL;
    }
    return 1;
}

static int createSwapchain(void)
{
    SDL_Window *window = SDL_GL_GetCurrentWindow();
    SDL_GL_GetDrawableSize(window, &scWidth, &scHeight);

    uint32_t n = 0;
    if (!XR_CHECK(pxrEnumerateSwapchainFormats(session, 0, &n, NULL)) || n == 0) return 0;
    int64_t *formats = SDL_malloc(n * sizeof(int64_t));
    if (!XR_CHECK(pxrEnumerateSwapchainFormats(session, n, &n, formats))) { SDL_free(formats); return 0; }
    {
        char line[800] = "";
        size_t len = 0;
        for (uint32_t i = 0; i < n && len < sizeof(line) - 20; i++)
            len += (size_t)snprintf(line + len, sizeof(line) - len, " 0x%llx", (unsigned long long)formats[i]);
        LOGI("%u swapchain formats:%s", n, line);
    }

    // The game writes gamma-encoded colours. Quest treats UNORM swapchains as linear, so use
    // an sRGB swapchain and copy the bytes unchanged (sRGB write conversion switched off).
    const char *ext = (const char *)raw_glGetString(GL_EXTENSIONS);
    haveSrgbWriteControl = ext && strstr(ext, "GL_EXT_sRGB_write_control") != NULL;
    LOGI("GL_EXT_sRGB_write_control: %s, GL_EXT_clip_cull_distance: %s", haveSrgbWriteControl ? "yes" : "no",
         ext && strstr(ext, "GL_EXT_clip_cull_distance") ? "yes" : "no");
    int64_t chosen = 0;
    for (uint32_t i = 0; i < n; i++)
    {
        if (formats[i] == GL_SRGB8_ALPHA8 && haveSrgbWriteControl) { chosen = formats[i]; break; }
    }
    if (!chosen)
    {
        for (uint32_t i = 0; i < n; i++)
        {
            if (formats[i] == GL_RGBA8) { chosen = formats[i]; break; }
        }
    }
    if (!chosen) chosen = formats[0];
    SDL_free(formats);
    scFormat = chosen;
    scIsSrgb = chosen == GL_SRGB8_ALPHA8;
    LOGI("swapchain %dx%d format 0x%llx (sRGB write control %s)", scWidth, scHeight,
         (unsigned long long)chosen, haveSrgbWriteControl ? "yes" : "no");

    for (int i = 0; i < XR_MAX_PASSES; i++)
    {
        if (!createPassTarget(&passTargets[i], scWidth, scHeight)) return 0;
    }
    if (!createPassTarget(&panelTarget, scWidth, scHeight)) return 0;
    if (!createPassTarget(&radialTarget, XRR_SIZE, XRR_SIZE)) return 0;
    return createEyeSwapchains();
}

static int createPassTarget(PassTarget *target, int width, int height)
{
    target->width = width;
    target->height = height;
    XrSwapchainCreateInfo sci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sci.format = scFormat;
    sci.sampleCount = 1;
    sci.width = width;
    sci.height = height;
    sci.faceCount = 1;
    sci.arraySize = 1;
    sci.mipCount = 1;
    if (!XR_CHECK(pxrCreateSwapchain(session, &sci, &target->handle))) return 0;

    uint32_t n = 0;     // how many images is the runtime's choice
    if (!XR_CHECK(pxrEnumerateSwapchainImages(target->handle, 0, &n, NULL)) || n == 0) return 0;
    XrSwapchainImageOpenGLESKHR *images = SDL_calloc(n, sizeof(*images));
    target->framebuffers = SDL_calloc(n, sizeof(*target->framebuffers));
    if (!images || !target->framebuffers) { SDL_free(images); return 0; }
    for (uint32_t i = 0; i < n; i++) images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    if (!XR_CHECK(pxrEnumerateSwapchainImages(target->handle, n, &target->imageCount,
                                              (XrSwapchainImageBaseHeader *)images))) { SDL_free(images); return 0; }

    GLint oldDraw = 0;
    raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    raw_glGenFramebuffers(target->imageCount, target->framebuffers);
    for (uint32_t i = 0; i < target->imageCount; i++)
    {
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target->framebuffers[i]);
        raw_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, images[i].image, 0);
        GLenum status = raw_glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) LOGE("swapchain FBO %u incomplete: 0x%x", i, status);
    }
    SDL_free(images);
    raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    return 1;
}

static XrAction makeAction(XrActionType type, const char *name, const char *label)
{
    XrActionCreateInfo aci = {XR_TYPE_ACTION_CREATE_INFO};
    aci.actionType = type;
    strncpy(aci.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    strncpy(aci.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    aci.countSubactionPaths = 2;
    aci.subactionPaths = handPath;
    XrAction action = XR_NULL_HANDLE;
    XR_CHECK(pxrCreateAction(actionSet, &aci, &action));
    return action;
}

static int createActions(void)
{
    XrActionSetCreateInfo asci = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(asci.actionSetName, "gameplay");
    strcpy(asci.localizedActionSetName, "Gameplay");
    if (!XR_CHECK(pxrCreateActionSet(instance, &asci, &actionSet))) return 0;

    handPath[HAND_LEFT] = path("/user/hand/left");
    handPath[HAND_RIGHT] = path("/user/hand/right");

    aimAction        = makeAction(XR_ACTION_TYPE_POSE_INPUT,     "aim",         "Aim");
    triggerAction    = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,    "trigger",     "Trigger");
    gripAction       = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,    "grip",        "Grip");
    stickAction      = makeAction(XR_ACTION_TYPE_VECTOR2F_INPUT, "stick",       "Thumbstick");
    stickClickAction = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "stick_click", "Thumbstick click");
    primaryAction    = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "primary",     "A / X");
    secondaryAction  = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "secondary",   "B / Y");
    menuAction       = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "menu",        "Menu");
    hapticAction     = makeAction(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic",    "Vibration");

    XrActionSuggestedBinding bindings[] = {
        {aimAction,        path("/user/hand/left/input/aim/pose")},
        {aimAction,        path("/user/hand/right/input/aim/pose")},
        {triggerAction,    path("/user/hand/left/input/trigger/value")},
        {triggerAction,    path("/user/hand/right/input/trigger/value")},
        {gripAction,       path("/user/hand/left/input/squeeze/value")},
        {gripAction,       path("/user/hand/right/input/squeeze/value")},
        {stickAction,      path("/user/hand/left/input/thumbstick")},
        {stickAction,      path("/user/hand/right/input/thumbstick")},
        {stickClickAction, path("/user/hand/left/input/thumbstick/click")},
        {stickClickAction, path("/user/hand/right/input/thumbstick/click")},
        {primaryAction,    path("/user/hand/left/input/x/click")},
        {primaryAction,    path("/user/hand/right/input/a/click")},
        {secondaryAction,  path("/user/hand/left/input/y/click")},
        {secondaryAction,  path("/user/hand/right/input/b/click")},
        {menuAction,       path("/user/hand/left/input/menu/click")},
        {hapticAction,     path("/user/hand/left/output/haptic")},
        {hapticAction,     path("/user/hand/right/output/haptic")},
    };
    XrInteractionProfileSuggestedBinding ipsb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    ipsb.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    ipsb.countSuggestedBindings = sizeof(bindings) / sizeof(bindings[0]);
    ipsb.suggestedBindings = bindings;
    // A runtime without these controllers may refuse them: the actions stay unbound, bare hands take over.
    int controllers = XR_CHECK(pxrSuggestInteractionProfileBindings(instance, &ipsb));
    {
        XrCapsFacts facts = *xrCapsFacts();
        facts.trackedControllers = controllers ? XRCAP_YES : XRCAP_NO;
        // (or accept them although it has none)
        int hardware = androidControllerHardware();
        facts.controllerHardware = hardware > 0 ? XRCAP_YES : hardware == 0 ? XRCAP_NO : XRCAP_UNKNOWN;
        xrCapsSetFacts(&facts);
    }

    // The hand test's set (xrhand.c, hand interaction profile only) is attached in the same call:
    // xrAttachSessionActionSets can be called once per session.
    XrActionSet sets[2] = {actionSet, XR_NULL_HANDLE};
    handActionSet = xrHandSetup(pxrGetInstanceProcAddr, instance, systemId, session, localSpace, handPath);
    if (handActionSet) sets[1] = handActionSet;
    if (!controllers)
    {
        if (!handActionSet && !htSourceAvailable()) { LOGE("neither controllers nor hand tracking: no input"); return 0; }
        LOGI("no controller bindings: bare hands only");
    }
    XrSessionActionSetsAttachInfo ai = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    ai.countActionSets = handActionSet ? 2 : 1;
    ai.actionSets = sets;
    if (!XR_CHECK(pxrAttachSessionActionSets(session, &ai))) return 0;

    for (int h = 0; h < 2; h++)
    {
        XrActionSpaceCreateInfo asc = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        asc.action = aimAction;
        asc.subactionPath = handPath[h];
        asc.poseInActionSpace.orientation.w = 1.0f;
        if (!XR_CHECK(pxrCreateActionSpace(session, &asc, &aimSpace[h]))) return 0;
    }

    loadSettings();

    // Handedness: the cfg's "lefthanded=" (XR menu), or while it has none the legacy file
    // <data>/xr-left-handed (see the input state's comment).
    char flag[1024];
    const char *data = getenv("HW_Data");
    snprintf(flag, sizeof(flag), "%s/xr-left-handed", data ? data : ".");
    int legacyFile = access(flag, F_OK) == 0;
    int left = leftHandedCfg >= 0 ? leftHandedCfg : legacyFile;
    pointerHand = left ? HAND_LEFT : HAND_RIGHT;
    modifierHand = left ? HAND_RIGHT : HAND_LEFT;
    LOGI("pointer hand: %s (%s%s)", pointerHand == HAND_RIGHT ? "right" : "left",
         leftHandedCfg >= 0 ? "xr-settings.cfg" : legacyFile ? "file xr-left-handed" : "default",
         leftHandedCfg >= 0 && legacyFile ? "; file xr-left-handed ignored" : "");

    snprintf(flag, sizeof(flag), "%s/xr-debug-2pass", data ? data : ".");
    debugTwoPasses = access(flag, F_OK) == 0;
    if (debugTwoPasses) LOGI("debug: two render passes, side-by-side screens");

    snprintf(flag, sizeof(flag), "%s/xr-debug-stereo", data ? data : ".");
    debugStereo = access(flag, F_OK) == 0;
    if (debugStereo) LOGI("debug: stereo projection layer test (red/blue eyes, world markers)");

    // Stereo is the game's XR mode (decided 2026-12-08). The old flat big screen (phase 4a,
    // "cinema") stays as a debug fallback only, untested since the stereo work.
    snprintf(flag, sizeof(flag), "%s/xr-cinema", data ? data : ".");
    stereoMode = access(flag, F_OK) != 0;
    LOGI("%s", stereoMode ? "stereo mode: 3D view per eye, screen below"
                          : "debug: cinema mode (xr-cinema), flat big screen only");
    return 1;
}

int xrStartup(void)
{
    if (xrActive) return 1;

    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject localActivity = (jobject)SDL_AndroidGetActivity();
    JavaVM *vm = NULL;
    if (!env || !localActivity || (*env)->GetJavaVM(env, &vm) != 0)
    {
        LOGE("no JNI environment / activity");
        return 0;
    }
    jobject activity = (*env)->NewGlobalRef(env, localActivity);  // OpenXR keeps it
    (*env)->DeleteLocalRef(env, localActivity);

    if (!loadGl() || !loadLoader() || !createInstance(vm, activity) || !createSession() ||
        !createSwapchain() || !createActions())
    {
        LOGE("OpenXR startup failed; staying a flat app");
        return 0;
    }
    xrActive = 1;
    LOGI("OpenXR ready");
    return 1;
}

/*-----------------------------------------------------------------------------
    Per-frame
-----------------------------------------------------------------------------*/
static void handleSessionState(XrSessionState state)
{
    sessionState = state;
    LOGI("session state %d", state);
    switch (state)
    {
        case XR_SESSION_STATE_READY:
        {
            XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
            bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (XR_CHECK(pxrBeginSession(session, &bi))) sessionRunning = 1;
            break;
        }
        case XR_SESSION_STATE_STOPPING:
            XR_CHECK(pxrEndSession(session));
            sessionRunning = 0;
            break;
        case XR_SESSION_STATE_EXITING:
        case XR_SESSION_STATE_LOSS_PENDING:
        {
            // The user quit from the system menu: let the game shut down normally.
            SDL_Event quit;
            SDL_zero(quit);
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
            sessionRunning = 0;
            break;
        }
        default:
            break;
    }
}

static void pollEvents(void)
{
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    while (pxrPollEvent(instance, &ev) == XR_SUCCESS)
    {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
        {
            handleSessionState(((XrEventDataSessionStateChanged *)&ev)->state);
        }
        else if (ev.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED)
        {
            xrHandProfileChanged();
        }
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        ev.next = NULL;
    }
}

// The XR target a pass is copied to: the eyes first in a stereo frame, then the screen(s).
static PassTarget *passTarget(int pass)
{
    if (stereoFrame)
    {
        return pass < EYE_COUNT ? &eyeTargets[pass] : &passTargets[pass - EYE_COUNT];
    }
    return &passTargets[pass];
}

// The menus' and captions' rectangles of the UI pass (the bound framebuffer) to the panel
// swapchain, at the same pixels.
static void copyPanel(void)
{
    int rects[1 + CAPTION_MAX][4], n = 0;
    if (panelActive) memcpy(rects[n++], panelRect, sizeof(panelRect));
    for (int i = 0; i < captionCount; i++) memcpy(rects[n++], captionRect[i], sizeof(captionRect[i]));
    if (n == 0) return;
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!XR_CHECK(pxrAcquireSwapchainImage(panelTarget.handle, &ai, &index))) return;
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_CHECK(pxrWaitSwapchainImage(panelTarget.handle, &wi)))
    {
        GLint oldRead = 0, oldDraw = 0;
        GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
        raw_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
        raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
        if (scissor) raw_glDisable(GL_SCISSOR_TEST);
        if (scIsSrgb) raw_glDisable(GL_FRAMEBUFFER_SRGB_EXT);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldDraw);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, panelTarget.framebuffers[index]);
        for (int i = 0; i < n; i++)
        {
            int x0 = rects[i][0], x1 = rects[i][2];
            int y0 = scHeight - rects[i][3], y1 = scHeight - rects[i][1];  // GL: y up
            raw_glBlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }
        if (scIsSrgb) raw_glEnable(GL_FRAMEBUFFER_SRGB_EXT);
        if (scissor) raw_glEnable(GL_SCISSOR_TEST);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    }
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR_CHECK(pxrReleaseSwapchainImage(panelTarget.handle, &ri));
}

static XrVector3f v3(float x, float y, float z) { XrVector3f v = {x, y, z}; return v; }
static XrVector3f v3sub(XrVector3f a, XrVector3f b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static XrVector3f v3scaleAdd(XrVector3f a, XrVector3f b, float s) { return v3(a.x + b.x * s, a.y + b.y * s, a.z + b.z * s); }
static float v3dot(XrVector3f a, XrVector3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static XrVector3f v3cross(XrVector3f a, XrVector3f b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static XrVector3f v3normalize(XrVector3f a)
{
    float l = sqrtf(v3dot(a, a));
    return l > 1e-6f ? v3(a.x / l, a.y / l, a.z / l) : a;
}

// Rotation with these axes as its columns.
static XrQuaternionf quatFromBasis(XrVector3f x, XrVector3f y, XrVector3f z)
{
    XrQuaternionf q;
    float trace = x.x + y.y + z.z;
    if (trace > 0.0f)
    {
        float s = 0.5f / sqrtf(trace + 1.0f);
        q.w = 0.25f / s;
        q.x = (y.z - z.y) * s;
        q.y = (z.x - x.z) * s;
        q.z = (x.y - y.x) * s;
    }
    else if (x.x > y.y && x.x > z.z)
    {
        float s = 2.0f * sqrtf(1.0f + x.x - y.y - z.z);
        q.w = (y.z - z.y) / s;
        q.x = 0.25f * s;
        q.y = (y.x + x.y) / s;
        q.z = (z.x + x.z) / s;
    }
    else if (y.y > z.z)
    {
        float s = 2.0f * sqrtf(1.0f + y.y - x.x - z.z);
        q.w = (z.x - x.z) / s;
        q.x = (y.x + x.y) / s;
        q.y = 0.25f * s;
        q.z = (z.y + y.z) / s;
    }
    else
    {
        float s = 2.0f * sqrtf(1.0f + z.z - x.x - y.y);
        q.w = (x.y - y.x) / s;
        q.x = (z.x + x.z) / s;
        q.y = (z.y + y.z) / s;
        q.z = 0.25f * s;
    }
    return q;
}

// End of the UI pass: are menus open, and where does the panel go (fixed while they're open).
// The XR menu goes there too (opaque, xrmenu.c), placed in front of the head as it opens; the
// game's menus where they are on the HUD. Both have their standard size also with a smaller HUD.
static int panelIsXrMenu;

// Metres per window pixel, at the HUD's distance, where the window's height takes fovDeg.
static float metresPerPixel(float fovDeg)
{
    if (fovDeg == uiFov) return screenWidth / (float)scWidth;
    return 2.0f * screenDistance * tanf(fovDeg * (float)M_PI / 360.0f) / (float)scHeight;
}

// The menu panel's top left corner on the HUD's plane: where the menu's (window rectangle r) is on
// the HUD, which may be smaller than the panel's scale: then slid in from the HUD's right and
// bottom edges, as the game keeps its menus inside the window.
static void panelCorner(const int r[4], float hudMpp, float panelMpp, float *x, float *y)
{
    *x = ((float)r[0] - scWidth * 0.5f) * hudMpp;
    *y = screenY + (scHeight * 0.5f - (float)r[1]) * hudMpp;
    if (panelMpp > hudMpp)
    {
        float halfW = scWidth * 0.5f * hudMpp, halfH = scHeight * 0.5f * hudMpp;
        float w = (float)(r[2] - r[0]) * panelMpp, h = (float)(r[3] - r[1]) * panelMpp;
        if (*x + w > halfW) *x = halfW - w;
        if (*x < -halfW) *x = -halfW;
        if (*y - h < screenY - halfH) *y = screenY - halfH + h;
        if (*y > screenY + halfH) *y = screenY + halfH;
    }
}

static void updatePanel(void)
{
    int r[4];
    int xrMenu = menuOpen && xrMenuBoundsGet(r);
    if (!(stereoFrame && eyeSceneDrawn && eyeViewsValid) || !(xrMenu || feMenuBoundsGet(r)))
    {
        if (panelActive) LOGI("menu panel off");
        panelActive = 0;
        return;
    }
    if (panelActive && xrMenu != panelIsXrMenu)
    {   // the other kind of menu: place it anew
        panelActive = 0;
    }
    panelIsXrMenu = xrMenu;
    r[0] -= PANEL_MARGIN;
    r[1] -= PANEL_MARGIN;
    r[2] += PANEL_MARGIN;
    r[3] += PANEL_MARGIN;
    if (r[0] < 0) r[0] = 0;
    if (r[1] < 0) r[1] = 0;
    if (r[2] > scWidth) r[2] = scWidth;
    if (r[3] > scHeight) r[3] = scHeight;
    if (r[2] <= r[0] || r[3] <= r[1])
    {
        panelActive = 0;
        return;
    }
    if (!panelActive)
    {   // opening: the menu's corner where it is on the HUD, the panel turned to face the head
        XrVector3f head, worldUp = v3(0.0f, 1.0f, 0.0f);
        panelMetresPerPixel = metresPerPixel(XRCAPS_UI_FOV_DEG);
        panelAnchorX = r[0];
        panelAnchorY = r[1];
        panelCorner(r, metresPerPixel(uiFov), panelMetresPerPixel, &panelAnchor.x, &panelAnchor.y);
        panelAnchor.z = -screenDistance;
        head = v3((eyeViews[0].pose.position.x + eyeViews[1].pose.position.x) * 0.5f,
                  (eyeViews[0].pose.position.y + eyeViews[1].pose.position.y) * 0.5f,
                  (eyeViews[0].pose.position.z + eyeViews[1].pose.position.z) * 0.5f);
        if (xrMenu)
        {   // centred where the head looks (no roll), at the HUD's distance
            XrQuaternionf q = eyeViews[0].pose.orientation;
            XrVector3f f = v3normalize(v3(-2.0f * (q.x * q.z + q.w * q.y),
                                          -2.0f * (q.y * q.z - q.w * q.x),
                                          -(1.0f - 2.0f * (q.x * q.x + q.y * q.y))));
            XrVector3f centre = v3scaleAdd(head, f, screenDistance);
            panelNormal = v3(-f.x, -f.y, -f.z);
            panelRight = v3cross(worldUp, panelNormal);
            if (v3dot(panelRight, panelRight) < 1e-6f) panelRight = v3(1.0f, 0.0f, 0.0f);
            panelRight = v3normalize(panelRight);
            panelUp = v3cross(panelNormal, panelRight);
            panelAnchor = v3scaleAdd(centre, panelRight, -(r[2] - r[0]) * 0.5f * panelMetresPerPixel);
            panelAnchor = v3scaleAdd(panelAnchor, panelUp, (r[3] - r[1]) * 0.5f * panelMetresPerPixel);
        }
        else
        {
            panelNormal = v3normalize(v3sub(head, panelAnchor));
            panelRight = v3cross(worldUp, panelNormal);
            if (v3dot(panelRight, panelRight) < 1e-6f) panelRight = v3(1.0f, 0.0f, 0.0f);
            panelRight = v3normalize(panelRight);
            panelUp = v3cross(panelNormal, panelRight);
        }
        panelOrientation = quatFromBasis(panelRight, panelUp, panelNormal);
        LOGI("%s panel on at %d,%d", xrMenu ? "XR menu" : "menu", r[0], r[1]);
    }
    memcpy(panelRect, r, sizeof(panelRect));
    panelActive = 1;
}

// Height of the caption stack, window pixels.
static int captionStackPixels(void)
{
    int total = 0;
    for (int i = 0; i < captionCount; i++) total += captionRect[i][3] - captionRect[i][1] + (i ? CAPTION_GAP : 0);
    return total;
}

// End of the UI pass: the captions it drew, and where their stack goes (lazily following the head).
static void updateCaptions(void)
{
    int n, i, j;
    if (!(stereoFrame && eyeSceneDrawn && eyeViewsValid) || menuOpen || panelActive)
    {   // (with a menu up the captions stay on the HUD: the menu may cover them, and their
        // rectangles would take its pixels along)
        captionCount = 0;
        captionPlaced = 0;
        return;
    }
    n = subXrCaptionRects(captionRect, CAPTION_MAX);
    if (permissionHintDrawn && n < CAPTION_MAX) memcpy(captionRect[n++], permissionHintRect, sizeof(captionRect[0]));
    if (handsHintDrawn && n < CAPTION_MAX) memcpy(captionRect[n++], handsHintRect, sizeof(captionRect[0]));
    for (i = j = 0; i < n; i++)
    {   // on screen, not empty
        int *r = captionRect[i];
        if (r[0] < 0) r[0] = 0;
        if (r[1] < 0) r[1] = 0;
        if (r[2] > scWidth) r[2] = scWidth;
        if (r[3] > scHeight) r[3] = scHeight;
        if (r[2] > r[0] && r[3] > r[1]) memmove(captionRect[j++], r, sizeof(captionRect[0]));
    }
    captionCount = j;
    for (i = 1; i < captionCount; i++)
    {   // top to bottom, as on the screen
        for (j = i; j > 0 && captionRect[j][1] < captionRect[j - 1][1]; j--)
        {
            int t[4];
            memcpy(t, captionRect[j], sizeof(t));
            memcpy(captionRect[j], captionRect[j - 1], sizeof(t));
            memcpy(captionRect[j - 1], t, sizeof(t));
        }
    }
    if (captionCount == 0)
    {
        captionPlaced = 0;
        return;
    }

    // where the head looks (no roll), and the stack's place below that
    XrQuaternionf q = eyeViews[0].pose.orientation;
    float fx = -2.0f * (q.x * q.z + q.w * q.y);
    float fy = -2.0f * (q.y * q.z - q.w * q.x);
    float fz = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    float yaw = atan2f(-fx, -fz);
    float headPitch = asinf(fy < -1.0f ? -1.0f : fy > 1.0f ? 1.0f : fy);
    // half the stack's height as an angle: the window's height takes captionFov
    float half = atanf((float)captionStackPixels() / (float)scHeight * tanf(captionFov * (float)M_PI / 360.0f)) *
                 180.0f / (float)M_PI;
    float pitch = headPitch - xrCapsCaptionDown(xrCapsPolicy(), CAPTION_DOWN_DEG, half) * (float)M_PI / 180.0f;
    float limit = 80.0f * (float)M_PI / 180.0f;
    if (pitch < -limit) pitch = -limit;
    Uint32 now = SDL_GetTicks();
    if (!captionPlaced)
    {   // a caption appears: straight in place
        captionYaw = yaw;
        captionPitch = pitch;
        captionPlaced = 1;
        captionFollowing = 0;
    }
    else
    {
        float dYaw = yaw - captionYaw, dPitch = pitch - captionPitch;
        float dt = (float)(now - captionTicks) / 1000.0f;
        if (dYaw > (float)M_PI) dYaw -= 2.0f * (float)M_PI;
        if (dYaw < -(float)M_PI) dYaw += 2.0f * (float)M_PI;
        float off = sqrtf(dYaw * dYaw * cosf(pitch) * cosf(pitch) + dPitch * dPitch) * 180.0f / (float)M_PI;
        if (off > CAPTION_FOLLOW_START_DEG) captionFollowing = 1;
        if (captionFollowing)
        {
            float k = 1.0f - expf(-dt / CAPTION_FOLLOW_TIME);
            captionYaw += dYaw * k;
            captionPitch += dPitch * k;
            if (off < CAPTION_FOLLOW_STOP_DEG) captionFollowing = 0;
        }
        // (narrow view: it lags behind the head only as far as it stays in view)
        float offset = (captionPitch - headPitch) * 180.0f / (float)M_PI;
        float keep = xrCapsCaptionKeep(xrCapsPolicy(), offset, half);
        if (keep != offset) captionPitch = headPitch + keep * (float)M_PI / 180.0f;
    }
    captionTicks = now;
}

// The pointer's hit on the panel in window pixels. Outside the menus' rectangle: 0, or with
// clamp the nearest pixel inside.
static int panelHit(const XrPosef *pose, int clamp, int *px, int *py)
{
    XrQuaternionf q = pose->orientation;
    XrVector3f o = pose->position;
    XrVector3f d = v3(-2.0f * (q.x * q.z + q.w * q.y),
                      -2.0f * (q.y * q.z - q.w * q.x),
                      -(1.0f - 2.0f * (q.x * q.x + q.y * q.y)));
    float dn = v3dot(d, panelNormal);
    if (dn > -1e-4f) return 0;                          // parallel or from behind
    float t = v3dot(v3sub(panelAnchor, o), panelNormal) / dn;
    if (t <= 0.0f) return 0;
    XrVector3f rel = v3sub(v3scaleAdd(o, d, t), panelAnchor);
    float x = panelAnchorX + v3dot(rel, panelRight) / panelMetresPerPixel;
    float y = panelAnchorY - v3dot(rel, panelUp) / panelMetresPerPixel;
    int inside = x >= panelRect[0] && x < panelRect[2] && y >= panelRect[1] && y < panelRect[3];
    if (!inside && !clamp) return 0;
    if (x < panelRect[0]) x = (float)panelRect[0];
    if (x > panelRect[2] - 1) x = (float)(panelRect[2] - 1);
    if (y < panelRect[1]) y = (float)panelRect[1];
    if (y > panelRect[3] - 1) y = (float)(panelRect[3] - 1);
    *px = (int)x;
    *py = (int)y;
    return 1;
}

// Copy the framebuffer the pass drew into (the window, or render.c's eye framebuffer, whichever
// is bound) to the pass's swapchain.
// srcX: where the image starts in the framebuffer (the right eye's half in one-pass stereo)
static void copyFrameToSwapchain(int pass, int srcX)
{
    PassTarget *target = passTarget(pass);
    int copyWidth = target->width, copyHeight = target->height;
    if (stereoFrame && pass < EYE_COUNT) eyeRenderSize(&copyWidth, &copyHeight);
    XrSwapchain swapchain = target->handle;
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!XR_CHECK(pxrAcquireSwapchainImage(swapchain, &ai, &index))) return;
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_CHECK(pxrWaitSwapchainImage(swapchain, &wi)))
    {
        GLint oldRead = 0, oldDraw = 0;
        GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
        raw_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
        raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
        if (scissor) raw_glDisable(GL_SCISSOR_TEST);
        if (scIsSrgb) raw_glDisable(GL_FRAMEBUFFER_SRGB_EXT);   // copy bytes, don't re-encode

        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldDraw);     // what the game drew into
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target->framebuffers[index]);
        raw_glBlitFramebuffer(srcX, 0, srcX + copyWidth, copyHeight, 0, 0, copyWidth, copyHeight,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if ((panelActive || captionCount > 0) && stereoFrame && pass == EYE_COUNT)
        {   // the menus and captions are on their panels: transparent here
            GLfloat clear[4];
            GLboolean mask[4];
            raw_glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
            raw_glGetBooleanv(GL_COLOR_WRITEMASK, mask);
            raw_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            raw_glEnable(GL_SCISSOR_TEST);
            raw_glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            for (int i = -1; i < captionCount; i++)
            {
                const int *r = i < 0 ? panelRect : captionRect[i];
                if (i < 0 && !panelActive) continue;
                raw_glScissor(r[0], scHeight - r[3], r[2] - r[0], r[3] - r[1]);
                raw_glClear(GL_COLOR_BUFFER_BIT);
            }
            raw_glDisable(GL_SCISSOR_TEST);
            raw_glClearColor(clear[0], clear[1], clear[2], clear[3]);
            raw_glColorMask(mask[0], mask[1], mask[2], mask[3]);
        }

        if (scIsSrgb) raw_glEnable(GL_FRAMEBUFFER_SRGB_EXT);
        if (scissor) raw_glEnable(GL_SCISSOR_TEST);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    }
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR_CHECK(pxrReleaseSwapchainImage(swapchain, &ri));
    if ((panelActive || captionCount > 0) && stereoFrame && pass == EYE_COUNT)
    {
        copyPanel();
    }
}

static Uint32 currentWindowId(void)
{
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    return w ? SDL_GetWindowID(w) : 0;
}

static void pushMouseButton(Uint8 button, int down, int x, int y)
{
    SDL_Event e;
    SDL_zero(e);
    if (down && button == SDL_BUTTON_LEFT)
    {   // SDL can't see these clicks, so count double-clicks ourselves
        Uint32 now = SDL_GetTicks();
        if (now - lastClickTime < 400 && abs(x - lastClickX) < 12 && abs(y - lastClickY) < 12) clickCount++;
        else clickCount = 1;
        lastClickTime = now;
        lastClickX = x;
        lastClickY = y;
    }
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.button = button;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.clicks = button == SDL_BUTTON_LEFT ? (Uint8)(clickCount > 2 ? 2 : clickCount) : 1;
    e.button.x = x;
    e.button.y = y;
    e.button.windowID = currentWindowId();
    SDL_PushEvent(&e);
}

// Release everything we hold, e.g. when the system menu takes input focus.
static void releaseAll(void)
{
    xrRadialReset();
    xrcmdReleaseKeys();
    if (leftButtonDown) pushMouseButton(SDL_BUTTON_LEFT, 0, cursorX, cursorY);
    if (rightButtonDown) pushMouseButton(SDL_BUTTON_RIGHT, 0, cursorX, cursorY);
    leftButtonDown = rightButtonDown = 0;
    pickDragging = 0;
    pointerOnRadial = pointerBlocked = 0;
    pointerTrigger = pointerGrip = modifierTrigger = modifierGrip = 0;
    camJoyZoom = camJoyDeclination = camJoyRightAscension = 0;
    handOrbitPending = handPitchPending = handZoomPending = 0.0f;
    pointerGrabbing = 0;
    discOnQuad = 0;                     // (the modifier disc: xrHandsMaskHeld below ends its fist)
    xrModDiscSet(NULL);
    xrHandLabelSet(NULL, 0, 0);
    memset(handOnlyKeys, 0, sizeof(handOnlyKeys));
    xrHandsMaskHeld("everything released");
}

static float getFloat(XrAction a, int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    XrActionStateFloat st = {XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(pxrGetActionStateFloat(session, &gi, &st)) && st.isActive ? st.currentState : 0.0f;
}

static int getBool(XrAction a, int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(pxrGetActionStateBoolean(session, &gi, &st)) && st.isActive && st.currentState;
}

static XrVector2f getStick(int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = stickAction;
    gi.subactionPath = handPath[hand];
    XrActionStateVector2f st = {XR_TYPE_ACTION_STATE_VECTOR2F};
    XrVector2f zero = {0.0f, 0.0f};
    return XR_SUCCEEDED(pxrGetActionStateVector2f(session, &gi, &st)) && st.isActive ? st.currentState : zero;
}

// Vibrate a controller (R-1). hand: HAND_LEFT/RIGHT, or XR_HAND_POINTER/XR_HAND_MODIFIER (xr.h).
// The first XR_HAPTIC_LOG_CALLS pulses are logged with their result, later only a failure (once).
#define XR_HAPTIC_LOG_CALLS 20
void xrHaptic(int hand, int durationMs, float amplitude)
{
    static int calls, failed;
    if (hand == XR_HAND_POINTER) hand = pointerHand;
    else if (hand == XR_HAND_MODIFIER) hand = modifierHand;
    if (session == XR_NULL_HANDLE || hapticAction == XR_NULL_HANDLE || (hand != HAND_LEFT && hand != HAND_RIGHT)) return;
    if (sessionState != XR_SESSION_STATE_FOCUSED) return;

    XrHapticActionInfo info = {XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = hapticAction;
    info.subactionPath = handPath[hand];
    XrHapticVibration vib = {XR_TYPE_HAPTIC_VIBRATION};
    vib.duration = (XrDuration)durationMs * 1000000;
    vib.frequency = XR_FREQUENCY_UNSPECIFIED;
    vib.amplitude = amplitude;
    XrResult r = pxrApplyHapticFeedback(session, &info, (const XrHapticBaseHeader *)&vib);
    if (calls < XR_HAPTIC_LOG_CALLS)
    {
        calls++;
        LOGI("haptic: %s hand %d ms %.2f -> %d", hand == HAND_LEFT ? "left" : "right", durationMs, amplitude, (int)r);
    }
    else if (XR_FAILED(r) && !failed)
    {
        failed = 1;
        LOGE("haptic: xrApplyHapticFeedback failed: %d", (int)r);
    }
}

static int actionActive(XrAction a, int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    XrActionStateFloat st = {XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(pxrGetActionStateFloat(session, &gi, &st)) && st.isActive;
}

static void readHand(int hand, HandInput *in)
{
    in->active = actionActive(triggerAction, hand);
    in->trigger = getFloat(triggerAction, hand);
    in->grip = getFloat(gripAction, hand);
    in->stick = getStick(hand);
    in->stickClick = getBool(stickClickAction, hand);
    in->primary = getBool(primaryAction, hand);
    in->secondary = getBool(secondaryAction, hand);
    in->menu = getBool(menuAction, hand);
}

static int analogPressed(float value, int wasDown)
{
    return wasDown ? value > 0.45f : value > 0.55f;     // hysteresis
}

static float deadzone(float v)
{
    if (fabsf(v) < STICK_DEADZONE) return 0.0f;
    return (v - copysignf(STICK_DEADZONE, v)) / (1.0f - STICK_DEADZONE);
}

static short toCamJoy(float v)
{
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return (short)(v * 32767.0f);
}

// Intersect a hand's aim ray with the virtual screen. A ray slightly past an edge is clamped onto
// that edge, like a mouse stopped by the screen border, so pointing below the screen reaches the
// bottom row and pops up the taskbar. Returns 1 and window pixel coords on a hit.
static int locateAim(int hand, XrTime time, XrPosef *pose)
{
    XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
    if (!XR_SUCCEEDED(pxrLocateSpace(aimSpace[hand], localSpace, time, &loc))) return 0;
    if ((loc.locationFlags & (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) !=
        (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) return 0;
    *pose = loc.pose;
    return 1;
}

// Where an aim ray crosses the screen plane, in 0..1 screen units (u left to right, v top to
// bottom; outside 0..1 = off the screen). Returns 0 when it points away from the screen.
static int aimScreenUV(const XrPosef *pose, float *pu, float *pv)
{
    XrQuaternionf q = pose->orientation;
    XrVector3f o = pose->position;
    // forward = q * (0,0,-1)
    float dx = -2.0f * (q.x * q.z + q.w * q.y);
    float dy = -2.0f * (q.y * q.z - q.w * q.x);
    float dz = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    if (dz > -1e-4f) return 0;                       // pointing away from the screen
    float t = (-screenDistance - o.z) / dz;
    float hx = o.x + t * dx, hy = o.y + t * dy - screenY;
    *pu = hx / screenWidth + 0.5f;
    *pv = 0.5f - hy / screenHeight;
    return 1;
}

// The aim ray's spot on the screen in window pixels. A ray slightly past an edge is clamped onto
// that edge, like a mouse stopped by the screen border.
static int aimAtScreen(const XrPosef *pose, int *px, int *py)
{
    float u, v;
    if (!aimScreenUV(pose, &u, &v)) return 0;
    const float margin = 0.25f;
    if (u < -margin || u > 1.0f + margin || v < -margin || v > 1.0f + margin) return 0;
    if (u < 0.0f) u = 0.0f;
    if (v < 0.0f) v = 0.0f;
    *px = u >= 1.0f ? scWidth - 1 : (int)(u * scWidth);
    *py = v >= 1.0f ? scHeight - 1 : (int)(v * scHeight);
    return 1;
}

static void moveCursor(int x, int y)
{
    if (x == cursorX && y == cursorY) return;
    cursorX = x;
    cursorY = y;
    SDL_WarpMouseInWindow(NULL, x, y);
}

static XrPosef fromHtPose(const HtPose *h)
{
    XrPosef p;
    p.position.x = h->p.x; p.position.y = h->p.y; p.position.z = h->p.z;
    p.orientation.x = h->q.x; p.orientation.y = h->q.y; p.orientation.z = h->q.z; p.orientation.w = h->q.w;
    return p;
}

// A hand's aim ray: its controller's aim pose, or for a bare hand the runtime's hand ray (xrhands.c).
static int handAim(int hand, XrTime time, XrPosef *pose)
{
    if (handsOut.device[hand] == XRHANDS_HANDS)
    {
        if (!handsOut.aimValid[hand]) return 0;
        *pose = fromHtPose(&handsOut.aim[hand]);
        return 1;
    }
    return locateAim(hand, time, pose);
}

static XrVector3f rotateInverse(XrQuaternionf q, XrVector3f v);

// The same forward direction (-Z) without roll: up as close to LOCAL up as possible. The pick
// camera uses it, so a wrist twist doesn't tilt the selection rectangle.
static XrQuaternionf levelFromForward(float fx, float fy, float fz)
{
    float yaw = atan2f(-fx, -fz);                   // about +Y, 0 = looking down -Z
    float pitch = asinf(fy < -1.0f ? -1.0f : fy > 1.0f ? 1.0f : fy);   // about +X
    XrQuaternionf r;
    float cy = cosf(yaw * 0.5f), sy = sinf(yaw * 0.5f);
    float cp = cosf(pitch * 0.5f), sp = sinf(pitch * 0.5f);
    // r = yaw(Y) * pitch(X)
    r.w = cy * cp;
    r.x = cy * sp;
    r.y = sy * cp;
    r.z = -sy * sp;
    return r;
}

static XrVector3f forwardOf(XrQuaternionf q)
{
    XrVector3f f = {-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x),
                    -(1.0f - 2.0f * (q.x * q.x + q.y * q.y))};
    return f;
}

static XrQuaternionf levelOrientation(XrQuaternionf q)
{
    XrVector3f f = forwardOf(q);
    return levelFromForward(f.x, f.y, f.z);
}

// A direction in the pick camera (-Z forward) as image-plane tangents; kept in front.
static void pickTangents(XrVector3f d, float t[2])
{
    XrVector3f e = rotateInverse(pickPose.orientation, d);
    if (e.z > -0.05f) e.z = -0.05f;
    t[0] = e.x / -e.z;
    t[1] = e.y / -e.z;
}

// Trigger held after a press in 3D: turns the pick camera (it stays at the press position) and
// widens it to take both the press ray and the ray now, and returns the cursor pixel where the
// ray now lands (the game's selection rectangle is drawn in that view, from its anchor).
static void pickCursorFromRay(int *px, int *py)
{
    XrVector3f start = forwardOf(pickPressOrientation), now = forwardOf(aimPose.orientation);
    XrVector3f half = {start.x + now.x, start.y + now.y, start.z + now.z};
    float len = sqrtf(half.x * half.x + half.y * half.y + half.z * half.z);
    float aspect = (float)scWidth / (float)scHeight;
    float anchorX = (float)pickCursorX / (float)scWidth * 2.0f - 1.0f;
    float anchorY = 1.0f - (float)pickCursorY / (float)scHeight * 2.0f;
    float ts[2], tn[2], dx, dy, roomX, roomY, tanY;

    if (len > 0.05f)
    {   // look halfway between the press ray and the ray now (else: as last frame)
        pickPose.orientation = levelFromForward(half.x / len, half.y / len, half.z / len);
    }
    pickTangents(start, ts);
    pickTangents(now, tn);
    // the field of view that fits the ray now, with the press ray on the anchor pixel
    dx = (tn[0] - ts[0]) / aspect;
    dy = tn[1] - ts[1];
    roomX = dx >= 0.0f ? (1.0f - PICK_EDGE_MARGIN) - anchorX : anchorX + (1.0f - PICK_EDGE_MARGIN);
    roomY = dy >= 0.0f ? (1.0f - PICK_EDGE_MARGIN) - anchorY : anchorY + (1.0f - PICK_EDGE_MARGIN);
    tanY = tanf(PICK_FIELD_OF_VIEW * (float)M_PI / 360.0f);
    if (roomX > 0.05f && fabsf(dx) / roomX > tanY) tanY = fabsf(dx) / roomX;
    if (roomY > 0.05f && fabsf(dy) / roomY > tanY) tanY = fabsf(dy) / roomY;
    if (tanY > PICK_TAN_MAX) tanY = PICK_TAN_MAX;
    pickTanY = tanY;
    // the view axis's NDC: the press ray lands on the anchor
    pickAxisX = anchorX - ts[0] / (tanY * aspect);
    pickAxisY = anchorY - ts[1] / tanY;

    int x = scWidth / 2 + (int)((anchorX + dx / tanY) * (float)scWidth / 2.0f);
    int y = scHeight / 2 - (int)((anchorY + dy / tanY) * (float)scHeight / 2.0f);
    *px = x < 0 ? 0 : x >= scWidth ? scWidth - 1 : x;
    *py = y < 0 ? 0 : y >= scHeight ? scHeight - 1 : y;
}

// Below the HUD's bottom edge, this much (in screen heights) still counts as the bottom row,
// so the taskbar pops up when pointing just under the HUD.
#define TASKBAR_BAND 0.06f

// Pointer hand ray -> cursor, and whether the game's selection uses the pick camera.
static void updatePointer(void)
{
    int x, y;
    float u, v;
    if (pointerLost)
    {   // a bare pointer hand out of tracking: no ray, no laser, no hover (xrPointerBlocked); over
        // the 3D view the cursor is parked hidden in the middle, as for a ray off the panels
        pickDragging = 0;
        cursorOnPanel = 0;
        if (hudShown && !panelActive && !menuOpen && mrPointOnMainView(scWidth / 2, scHeight / 2))
        {
            if (!pickActive) LOGI("pointer: hand lost, cursor parked at %d,%d", scWidth / 2, scHeight / 2);
            pickActive = 1;
            moveCursor(scWidth / 2, scHeight / 2);
        }
        return;
    }
    if (!hudShown || !aimValid || (menuOpen && !panelActive))
    {   // the screen alone (menus etc.), or the XR menu before its panel is up: the 4a mouse
        pickActive = pickDragging = 0;
        if (aimValid && aimAtScreen(&aimPose, &x, &y)) moveCursor(x, y);
        return;
    }
    if (panelActive)
    {   // menus open (on their panel)
        if (panelHit(&aimPose, leftButtonDown && panelDrag, &x, &y))
        {
            if (!cursorOnPanel) LOGI("pointer: menu at %d,%d", x, y);
            cursorOnPanel = 1;
            pickActive = pickDragging = 0;
            moveCursor(x, y);
            return;
        }
        // elsewhere a click closes them (their base region covers the window): keep the cursor
        // off the menus' (now blank) spot on the HUD
        cursorOnPanel = 0;
        pickActive = pickDragging = 0;
        if (!aimAtScreen(&aimPose, &x, &y) ||
            (x >= panelRect[0] && x < panelRect[2] && y >= panelRect[1] && y < panelRect[3]))
        {
            x = panelRect[0] >= 8 ? panelRect[0] - 8 : (panelRect[2] + 8 < scWidth ? panelRect[2] + 8 : scWidth - 1);
            y = panelRect[1];
        }
        moveCursor(x, y);
        return;
    }
    cursorOnPanel = 0;
    if (pickDragging)
    {
        pickCursorFromRay(&x, &y);
        moveCursor(x, y);
        return;
    }
    if (leftButtonDown)
    {   // dragging that started on a panel (slider, scroll bar): stay on the screen
        if (aimAtScreen(&aimPose, &x, &y)) moveCursor(x, y);
        return;
    }
    // On the radial menu's disc the ray stops there: whatever HUD panel is behind it is out of
    // reach, as is the 3D view. Park the cursor as in 3D (hidden); render.c etc. ignore the
    // pick camera then (xrPointerBlocked).
    int onPlane = !pointerBlocked && aimScreenUV(&aimPose, &u, &v);
    int onScreen = onPlane && u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f;
    int taskbarBand = onPlane && u >= 0.0f && u < 1.0f && v >= 1.0f && v < 1.0f + TASKBAR_BAND &&
                      !mrTaskbarBlocked();
    if (onScreen || taskbarBand)
    {
        x = (int)(u * scWidth);
        y = taskbarBand ? scHeight - 1 : (int)(v * scHeight);
        if (taskbarBand || !mrPointOnMainView(x, y))
        {   // on an interface panel: the 4a mouse
            if (pickActive) LOGI("pointer: panel at %d,%d", x, y);
            pickActive = 0;
            moveCursor(x, y);
            return;
        }
    }
    else
    {   // off the HUD: any pixel on the main view will do (a panel over the middle, such as
        // tutorial text, would get the clicks)
        static const float spots[][2] = {
            {0.5f, 0.5f}, {0.25f, 0.5f}, {0.75f, 0.5f}, {0.5f, 0.25f}, {0.5f, 0.75f},
            {0.25f, 0.25f}, {0.75f, 0.25f}, {0.25f, 0.75f}, {0.75f, 0.75f}};
        x = scWidth / 2;
        y = scHeight / 2;
        for (unsigned i = 0; i < sizeof(spots) / sizeof(spots[0]); i++)
        {
            int sx = (int)(spots[i][0] * scWidth), sy = (int)(spots[i][1] * scHeight);
            if (mrPointOnMainView(sx, sy))
            {
                x = sx;
                y = sy;
                break;
            }
        }
    }
    // Park the cursor in the middle (it's hidden in 3D): drags can go equally far every way.
    // Unless a panel covers the middle (tutorial text...), where clicks would go to the panel.
    if (mrPointOnMainView(scWidth / 2, scHeight / 2))
    {
        x = scWidth / 2;
        y = scHeight / 2;
    }
    if (!pickActive) LOGI("pointer: 3D at %d,%d", x, y);
    pickActive = 1;
    pickPose = aimPose;
    pickPose.orientation = levelOrientation(aimPose.orientation);
    pickPressOrientation = pickPose.orientation;
    pickTanY = 0.0f;                    // changed only while a drag holds this pick camera
    pickCursorX = x;
    pickCursorY = y;
    pickAxisX = (float)x / (float)scWidth * 2.0f - 1.0f;
    pickAxisY = 1.0f - (float)y / (float)scHeight * 2.0f;
    moveCursor(x, y);
}

// XR menu open/close. Opening releases everything the game holds and pauses it; closing
// swallows the trigger / B press that closed it, so it doesn't reach the game.
static int menuTriggerDown, menuBackDown, swallowTrigger, swallowSecondary, swallowGrip;

static void setMenuOpen(int open)
{
    if (open == menuOpen) return;
    menuOpen = open;
    if (open)
    {
        releaseAll();
        menuTriggerDown = menuBackDown = 1;     // a press already held doesn't count
        menuPage = MENU_PAGE_MAIN;
        skipConfirmTicks = 0;
        allTechDone = 0;
        menuPausedGame = gameIsRunning && !universePause;
        if (menuPausedGame) universePause = 1;
    }
    else
    {
        if (menuPausedGame) universePause = 0;
        menuPausedGame = 0;
        swallowTrigger = swallowSecondary = swallowGrip = 1;
    }
    LOGI("XR menu %s", open ? "open" : "closed");
}

/*-----------------------------------------------------------------------------
    Handedness switch (XR menu, CONTROLS page), at any time. Everything held for the
    game is released first (keys, mouse buttons, the radial menu). Then every control
    held at that moment, on both hands, is ignored until released: a press made in
    the old role must not act in the new one (the pointer trigger that clicked
    LEFT-HANDED becomes the modifier trigger = Ctrl; a B held on the new pointer hand
    would go straight back). The menu button is the same on both (only the left
    controller has one), so its long-press timing goes on.
-----------------------------------------------------------------------------*/
enum { HELD_TRIGGER = 1, HELD_GRIP = 2, HELD_STICK = 4, HELD_STICK_CLICK = 8, HELD_PRIMARY = 16,
       HELD_SECONDARY = 32 };
static unsigned heldSinceSwitch[2];

static unsigned heldControls(const HandInput *in)
{
    return (in->trigger > 0.45f ? HELD_TRIGGER : 0) | (in->grip > 0.45f ? HELD_GRIP : 0) |
           (fabsf(in->stick.x) >= STICK_DEADZONE || fabsf(in->stick.y) >= STICK_DEADZONE ? HELD_STICK : 0) |
           (in->stickClick ? HELD_STICK_CLICK : 0) | (in->primary ? HELD_PRIMARY : 0) |
           (in->secondary ? HELD_SECONDARY : 0);
}

static void maskHeldSinceSwitch(int hand, HandInput *in)
{
    unsigned *mask = &heldSinceSwitch[hand];
    if (*mask == 0) return;
    *mask &= heldControls(in);          // released ones count again
    if (*mask & HELD_TRIGGER) in->trigger = 0.0f;
    if (*mask & HELD_GRIP) in->grip = 0.0f;
    if (*mask & HELD_STICK) in->stick.x = in->stick.y = 0.0f;
    if (*mask & HELD_STICK_CLICK) in->stickClick = 0;
    if (*mask & HELD_PRIMARY) in->primary = 0;
    if (*mask & HELD_SECONDARY) in->secondary = 0;
    if (*mask == 0) LOGI("%s hand's held controls released (handedness or device switch)", hand == HAND_LEFT ? "left" : "right");
}

static void setLeftHanded(int left)
{
    HandInput in;
    left = left != 0;
    if (left == xrLeftHanded()) return;
    releaseAll();
    for (int h = 0; h < 2; h++)
    {
        readHand(h, &in);
        heldSinceSwitch[h] = heldControls(&in);
    }
    pointerHand = left ? HAND_LEFT : HAND_RIGHT;
    modifierHand = left ? HAND_RIGHT : HAND_LEFT;
    flickArmed = flickHolding = 0;      // the modifier stick re-arms at the centre
    swallowTrigger = swallowSecondary = swallowGrip = 0;    // (of the old pointer hand: masked now)
    menuTriggerDown = menuBackDown = 1;
    leftHandedCfg = left;
    saveSettings();
    LOGI("pointer hand: %s (XR menu; held left 0x%x right 0x%x ignored until released)",
         left ? "left" : "right", heldSinceSwitch[HAND_LEFT], heldSinceSwitch[HAND_RIGHT]);
    xrHaptic(XR_HAND_POINTER, 40, 0.5f);   // the hand that points now
}

// MIX HANDS AND CONTROLLERS (XR menu, CONTROLS page), at any time. The runtime switches hands
// and controllers when the mode changes (off: it picks one input for both hands, which may take
// a few seconds), so everything held is released first and every control and pinch held now
// counts only after release, as on a handedness switch. The runtime call itself is made by
// updateInput's next frame (htSourceSimultaneous, logged with its result).
static void setMixHands(int on)
{
    HandInput in;
    on = on != 0;
    if (on == mixHands) return;
    releaseAll();                       // (also masks the hands' pinches held now)
    for (int h = 0; h < 2; h++)
    {
        readHand(h, &in);
        heldSinceSwitch[h] = heldControls(&in);
    }
    flickArmed = flickHolding = 0;
    menuTriggerDown = menuBackDown = 1;
    mixHands = on;
    saveSettings();
    LOGI("mix hands and controllers: %s (XR menu; held left 0x%x right 0x%x ignored until released)",
         on ? "on" : "off", heldSinceSwitch[HAND_LEFT], heldSinceSwitch[HAND_RIGHT]);
}

// The gestures' hint is up: a new click closes it for good, and no click reaches the game under it.
static void updateHandsHint(const HandInput *p)
{
    int down;
    if (!handsHintDrawn) return;
    down = analogPressed(p->trigger, handsHintDown);
    if (down && !handsHintDown && SDL_GetTicks() - handsHintSince >= HANDS_HINT_MIN_MS)
    {
        handsHintClosed = 1;
        saveSettings();
        soundEvent(NULL, UI_Click);
        LOGI("hands hint closed");
    }
    handsHintDown = down;
    if (down) swallowTrigger = 1;
}

static void updateMenuInput(const HandInput *p)
{
    int trigger = analogPressed(p->trigger, menuTriggerDown);
    if (trigger && !menuTriggerDown && cursorX >= 0)
    {
        int hit = xrMenuHitTest(cursorX, cursorY);
        if (hit >= 0) menuItemActivate(hit);
        else if (hit == XRMENU_HIT_CLOSE) menuBack();
    }
    menuTriggerDown = trigger;
    if (p->secondary && !menuBackDown) menuBack();
    menuBackDown = p->secondary;
}

// Narrow view: the modifier disc at the hand is as large as the view. Its picture goes farther out
// instead, DISC_VIEW_HALF_DEG to its edge, as near the hand's direction as it is seen whole when it
// opens; then it stays there. The hand still picks by its own way moved (the dot on the disc).
#define DISC_VIEW_HALF_DEG 11.0f
#define DISC_VIEW_EDGE_DEG 1.5f
static void discIntoView(void)
{
    static HtVec3 at;                   // the disc this was worked out for
    static XrVector3f centre, normal;
    const float deg = (float)M_PI / 180.0f;
    HtVec3 c = handsOut.discCentre;
    if (xrCapsPolicy()->uiFovDeg >= XRCAPS_UI_FOV_DEG || !eyeViewsValid) return;
    if (c.x != at.x || c.y != at.y || c.z != at.z)
    {
        const XrVector3f a = eyeViews[0].pose.position, b = eyeViews[1].pose.position;
        const XrFovf l = eyeViews[0].fov, e = eyeViews[1].fov;
        XrQuaternionf q = eyeViews[0].pose.orientation;
        XrVector3f head = v3((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f), ipd = v3sub(a, b);
        XrVector3f f = v3(-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x),
                          -(1.0f - 2.0f * (q.x * q.x + q.y * q.y)));
        XrVector3f u = v3(2.0f * (q.x * q.y - q.w * q.z), 1.0f - 2.0f * (q.x * q.x + q.z * q.z),
                          2.0f * (q.y * q.z + q.w * q.x));
        XrVector3f right = v3cross(f, u), d = v3sub(radialCentre, head), dir;
        float dist = sqrtf(v3dot(d, d)), far = radialSizeM * 0.5f / tanf(DISC_VIEW_HALF_DEG * deg);
        float room, eyeOff, yaw, pitch, lim;
        if (dist < far) dist = far;
        room = atanf(radialSizeM * 0.5f / dist) + DISC_VIEW_EDGE_DEG * deg;
        eyeOff = atanf(sqrtf(v3dot(ipd, ipd)) * 0.5f / dist);       // (each eye sees it that much to the side)
        yaw = atan2f(v3dot(d, right), v3dot(d, f));
        pitch = atan2f(v3dot(d, u), hypotf(v3dot(d, right), v3dot(d, f)));
        lim = fmaxf(fminf(l.angleRight, e.angleRight) - room - eyeOff, 0.0f);
        if (yaw > lim) yaw = lim;
        lim = fmaxf(fminf(-l.angleLeft, -e.angleLeft) - room - eyeOff, 0.0f);
        if (yaw < -lim) yaw = -lim;
        lim = fmaxf(fminf(l.angleUp, e.angleUp) - room, 0.0f);
        if (pitch > lim) pitch = lim;
        lim = fmaxf(fminf(-l.angleDown, -e.angleDown) - room, 0.0f);
        if (pitch < -lim) pitch = -lim;
        dir = v3scaleAdd(v3scaleAdd(v3scaleAdd(v3(0, 0, 0), f, cosf(pitch) * cosf(yaw)), right, cosf(pitch) * sinf(yaw)),
                         u, sinf(pitch));
        centre = v3scaleAdd(head, dir, dist);
        normal = v3(-dir.x, -dir.y, -dir.z);
        at = c;
        LOGI("disc: shown %.0f cm away, %.0f deg right, %.0f up of the view's centre (hand: %.0f cm)", dist * 100.0f,
             yaw / deg, pitch / deg, sqrtf(v3dot(d, d)) * 100.0f);
    }
    radialCentre = centre;
    radialNormal = normal;
    radialRight = v3cross(v3(0.0f, 1.0f, 0.0f), normal);
    if (v3dot(radialRight, radialRight) < 1e-6f) radialRight = v3(1.0f, 0.0f, 0.0f);
    radialRight = v3normalize(radialRight);
    radialUp = v3cross(radialNormal, radialRight);
}

// The radial menu's quad: above the modifier hand, facing the head (no roll).
static void placeRadial(XrTime time)
{
    XrPosef hand;
    discOnQuad = 0;
    if (!xrRadialIsOpen() && handsOut.discShown)
    {   // the modifier disc (H3): fixed where the fist closed, facing the head as it was then
        radialCentre = v3(handsOut.discCentre.x, handsOut.discCentre.y, handsOut.discCentre.z);
        radialRight = v3(handsOut.discRight.x, handsOut.discRight.y, handsOut.discRight.z);
        radialUp = v3(handsOut.discUp.x, handsOut.discUp.y, handsOut.discUp.z);
        radialNormal = v3(handsOut.discNormal.x, handsOut.discNormal.y, handsOut.discNormal.z);
        radialSizeM = 2.0f * (handsOut.discRadiusM + DISC_MARGIN_M);
        discIntoView();
        radialOrientation = quatFromBasis(radialRight, radialUp, radialNormal);
        radialPlaced = discOnQuad = 1;
        {
            XrModDisc md;
            float ppm = XRR_SIZE / radialSizeM;
            memset(&md, 0, sizeof(md));
            md.shown = 1;
            md.alpha = handsOut.discAlpha;
            md.sector = handsOut.discSector;
            md.handX = XRR_SIZE * 0.5f + handsOut.discHandX * ppm;
            md.handY = XRR_SIZE * 0.5f - handsOut.discHandY * ppm;
            md.innerPx = handsOut.discRadiusM * ppm;
            for (int i = 0; i < 8; i++)
            {
                md.label[i] = handsOut.discLabel[i];
                md.keys[i] = handsOut.discKeys[i];
            }
            xrModDiscSet(&md);
        }
        return;
    }
    xrModDiscSet(NULL);
    radialSizeM = RADIAL_SIZE_M;
    if (handsOut.device[modifierHand] == XRHANDS_HANDS)
    {   // a bare modifier hand (H5): above its palm, whatever the palm's direction (its aim ray is
        // invalid while the palm faces the head: the system gesture); held where it was while untracked
        if (!eyeViewsValid || !handsOut.palmValid[modifierHand])
        {
            if (!xrRadialIsOpen()) radialPlaced = 0;
            return;
        }
        hand.position = v3(handsOut.palm[modifierHand].x, handsOut.palm[modifierHand].y + RADIAL_ABOVE_PALM_M - RADIAL_ABOVE_M,
                           handsOut.palm[modifierHand].z);
    }
    else if (!eyeViewsValid || !handAim(modifierHand, time, &hand))
    {   // an open menu stays where it was while the modifier hand has no pose (a bare hand out
        // of tracking, a controller just put down): the pointer can still pick or close it
        if (!xrRadialIsOpen()) radialPlaced = 0;
        return;
    }
    radialPlaced = 0;
    XrVector3f head = v3((eyeViews[0].pose.position.x + eyeViews[1].pose.position.x) * 0.5f,
                         (eyeViews[0].pose.position.y + eyeViews[1].pose.position.y) * 0.5f,
                         (eyeViews[0].pose.position.z + eyeViews[1].pose.position.z) * 0.5f);
    radialCentre = v3(hand.position.x, hand.position.y + RADIAL_ABOVE_M, hand.position.z);
    radialNormal = v3normalize(v3sub(head, radialCentre));
    radialRight = v3cross(v3(0.0f, 1.0f, 0.0f), radialNormal);
    if (v3dot(radialRight, radialRight) < 1e-6f) return;     // straight above or below the head
    radialRight = v3normalize(radialRight);
    radialUp = v3cross(radialNormal, radialRight);
    radialOrientation = quatFromBasis(radialRight, radialUp, radialNormal);
    radialPlaced = 1;
}

int xrRadialBegin(void)
{
    if (!inFrame || !frameState.shouldRender || !stereoFrame || !eyeSceneDrawn || !radialPlaced ||
        (!xrRadialIsOpen() && !discOnQuad)) return 0;
    xrPassEnd(passCount - 1);           // the HUD (and panels) first: the menu goes over its pixels
    GLfloat clear[4];
    GLboolean mask[4];
    GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
    raw_glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    raw_glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    raw_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    raw_glEnable(GL_SCISSOR_TEST);
    raw_glScissor(0, scHeight - XRR_SIZE, XRR_SIZE, XRR_SIZE);
    raw_glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    raw_glClear(GL_COLOR_BUFFER_BIT);
    raw_glClearColor(clear[0], clear[1], clear[2], clear[3]);
    raw_glColorMask(mask[0], mask[1], mask[2], mask[3]);
    if (!scissor) raw_glDisable(GL_SCISSOR_TEST);
    return 1;
}

void xrRadialEnd(void)
{
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!XR_CHECK(pxrAcquireSwapchainImage(radialTarget.handle, &ai, &index))) return;
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_CHECK(pxrWaitSwapchainImage(radialTarget.handle, &wi)))
    {
        GLint oldRead = 0, oldDraw = 0;
        GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
        raw_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
        raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
        if (scissor) raw_glDisable(GL_SCISSOR_TEST);
        if (scIsSrgb) raw_glDisable(GL_FRAMEBUFFER_SRGB_EXT);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldDraw);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, radialTarget.framebuffers[index]);
        raw_glBlitFramebuffer(0, scHeight - XRR_SIZE, XRR_SIZE, scHeight, 0, 0, XRR_SIZE, XRR_SIZE,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (scIsSrgb) raw_glEnable(GL_FRAMEBUFFER_SRGB_EXT);
        if (scissor) raw_glEnable(GL_SCISSOR_TEST);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
        radialDrawn = 1;
    }
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR_CHECK(pxrReleaseSwapchainImage(radialTarget.handle, &ri));
}

// Who has the pointer this frame. On the radial menu's disc the ray stops there, so the game
// gets nothing from it: no hover (xrPointerBlocked), no clicks (the menu takes the trigger,
// the grip is swallowed). A trigger or grip pressed for the game before the ray got onto the
// disc keeps the pointer with the game until released, like a mouse drag over a pop-up: the
// drag (selection rectangle, camera turn) goes on and ends where it would have.
static void updatePointerOwner(int onDisc)
{
    int blocked = onDisc && !leftButtonDown && !rightButtonDown;
    if (onDisc != pointerOnRadial)
    {
        LOGI("pointer: %s the radial menu%s", onDisc ? "on" : "off",
             onDisc && !blocked ? " (a game drag holds the pointer)" : "");
    }
    else if (blocked != pointerBlocked)
    {
        LOGI("pointer: %s", blocked ? "the radial menu has it (the game drag ended)" : "the game has it");
    }
    pointerOnRadial = onDisc;
    pointerBlocked = blocked;
}

/*-----------------------------------------------------------------------------
    Guided hand test (debug.hw.handtest 2/3, xrhand.c): while a round runs the
    controllers only steer the test. Trigger or A/X of either controller = next,
    B/Y = back. On taking over, everything the game held is released and controls
    already held must be released before they count; on handing back, controls
    still held are masked until released (as after a handedness switch), so no
    press carries over in either direction. The normal mapping is untouched
    while the test is off.
-----------------------------------------------------------------------------*/
static int handTestControllers(void)
{
    static int taking, nextDown, backDown;
    HandInput in[2];
    int h, next = 0, back = 0;

    if (!xrHandTestTakesControllers())
    {
        if (taking)
        {
            taking = 0;
            for (h = 0; h < 2; h++)
            {
                readHand(h, &in[h]);
                heldSinceSwitch[h] = heldControls(&in[h]);
            }
            menuButtonDown = in[0].menu || in[1].menu;     // a held menu button does nothing on release
            menuLongPressDone = 1;
            LOGI("hand test: controllers back to the game");
        }
        return 0;
    }
    for (h = 0; h < 2; h++) readHand(h, &in[h]);
    if (!taking)
    {
        taking = 1;
        releaseAll();
        if (menuOpen) setMenuOpen(0);
        nextDown = backDown = 1;            // held now: counts after a release
        LOGI("hand test: the controllers steer the test (trigger/A/X next, B/Y back)");
    }
    for (h = 0; h < 2; h++)
    {
        next |= in[h].trigger > (nextDown ? 0.45f : 0.55f) || in[h].primary;
        back |= in[h].secondary;
    }
    if (next && !nextDown) xrHandTestControl(1, 0);
    if (back && !backDown) xrHandTestControl(0, 1);
    if ((next && !nextDown) || (back && !backDown)) xrHaptic(XR_HAND_POINTER, 30, 0.4f);
    nextDown = next;
    backDown = back;
    return 1;
}

// A game key held by a controller control, or by a hand binding (handsOut.key). blocked: the
// hand binding doesn't count either (the radial menu has the modifiers).
static void keyHoldBlocked(XrKey k, int held, int blocked)
{
    xrcmdKeyHold(k, held || (handsOut.key[k] && !blocked));
}

static void keyHold(XrKey k, int held)
{
    keyHoldBlocked(k, held, 0);
}

/*-----------------------------------------------------------------------------
    Controller <-> bare hand, per hand (xrhands.c decides from the runtime's
    profile). Only what the switching hand held is released, and the rest of the
    game state stays (selection, move mode, camera, open menus):
    - its controller's controls read as released from now on (the normal path
      lets go of the mouse button / keys / camera, as if the player let go);
      its gestures stop (xrhands.c returns nothing for a hand not bare);
    - a controller picked up with a control pressed: that control counts after
      release (heldSinceSwitch); a hand tracked with a pinch closed: likewise
      (xrhands.c);
    - modifier hand: if its controller held the radial menu's stick (pressed or
      pushed), the menu is closed without running a sector (the stick's release
      would run the highlighted one); an open menu otherwise stays (ray +
      pinch/trigger pick it);
    - left hand: a menu button held on the controller put down does nothing on
      release (no pause);
    - the XR menu stays open: its trigger press counts after release.
-----------------------------------------------------------------------------*/
static void updateDevices(XrTime time)
{
    for (int h = 0; h < 2; h++)
    {
        int dev = handsOut.device[h];
        if (dev != handDevice[h])
        {
            const char *role = h == pointerHand ? "pointer" : "modifier";
            LOGI("hands: %s hand (%s) %s -> %s", h == HAND_LEFT ? "left" : "right", role,
                 xrHandsDeviceName(handDevice[h]), xrHandsDeviceName(dev));
            handDevice[h] = dev;
            if (dev == XRHANDS_CONTROLLER)
            {
                HandInput in;
                readHand(h, &in);
                heldSinceSwitch[h] = heldControls(&in);
                if (heldSinceSwitch[h]) LOGI("hands: controller controls 0x%x held at pick-up: ignored until released",
                                             heldSinceSwitch[h]);
                if (in.menu)
                {   // a menu button held at pick-up does nothing (no pause, no XR menu)
                    menuButtonDown = 1;
                    menuLongPressDone = 1;
                }
                unsigned since = htSourceProfileChangeTicks(h);
                controllerUsableSince[h] = since ? since : SDL_GetTicks();
                if (!controllerUsableSince[h]) controllerUsableSince[h] = 1;
            }
            else
            {
                heldSinceSwitch[h] = 0;
                controllerUsableSince[h] = 0;
                if (h == modifierHand && xrRadialIsOpen() && modifierStickEngaged)
                {
                    LOGI("hands: radial menu closed: its stick was held on the controller put down");
                    xrRadialReset();
                }
                else if (xrRadialIsOpen())
                {
                    LOGI("hands: radial menu stays open (pick with the pointer ray)");
                }
                if (h == modifierHand) modifierStickEngaged = 0;
                if (h == HAND_LEFT && menuButtonDown) menuLongPressDone = 1;   // its release: nothing
            }
            if (menuOpen)
            {
                LOGI("hands: XR menu stays open");
                menuTriggerDown = menuBackDown = 1;     // a press held now counts after release
            }
        }
        if (controllerUsableSince[h])
        {
            XrPosef pose;
            if (locateAim(h, time, &pose))
            {
                LOGI("hands: %s controller usable %u ms after the profile event", h == HAND_LEFT ? "left" : "right",
                     SDL_GetTicks() - controllerUsableSince[h]);
                controllerUsableSince[h] = 0;
            }
        }
    }
}

static void updateInput(XrTime time, XrDuration period)
{
    radialRayHitM = 0.0f;               // (set again below while the radial menu is open)
    if (sessionState != XR_SESSION_STATE_FOCUSED)
    {   // system menu etc. has the input
        releaseAll();
        return;
    }

    xrHandFrameStart();                 // debug.hw.handtest (xrhand.c)
    {   // the hands' current input profiles, once (in case the event came before we listened)
        static int profilesRead;
        if (!profilesRead)
        {
            profilesRead = 1;
            xrHandProfileChanged();
        }
    }
    // The hand set (hand interaction profile) is synced always: bare hands are game input (H1).
    XrActiveActionSet active[2] = {{actionSet, XR_NULL_PATH}, {handActionSet, XR_NULL_PATH}};
    XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = handActionSet ? 2 : 1;
    si.activeActionSets = active;
    if (!XR_SUCCEEDED(pxrSyncActions(session, &si))) return;
    // Hand data (joints, ray, pinch) for the test and the game's bare hands (xrhands.c)
    if (xrHandTestMode() || xrHandsWanted()) xrHandUpdate(time);
    // (a fist may start a drag, zoom or the modifier disc unless a menu has the input)
    xrHandsUpdate(pointerHand, !menuOpen && !xrRadialIsOpen(), piePointSpecMode != 0, &handsOut);   // nothing to the game while the hand test runs
    htSourceSimultaneous(mixHands);     // MIX HANDS AND CONTROLLERS: calls the runtime only on a change
    updateDevices(time);
    if (handsOut.sounds)
    {   // the fist's feedback (no haptics on bare hands): grab / zoom start and end, disc pick
        if (handsOut.sounds & XRHANDS_SOUND_PICK) soundEvent(NULL, UI_ClickAccept);
        else soundEvent(NULL, UI_Click);
    }
    if (handTestControllers())
    {   // a guided hand test round has the controllers (xrhand.c): nothing goes to the game
        return;
    }

    HandInput p, m;
    readHand(pointerHand, &p);
    readHand(modifierHand, &m);
    {   // A controller put down: its actions go inactive one sync before the runtime reports the
        // new profile (measured 2026-12-15: 12 ms), and they read as released. Releases that
        // *do* something must not fire then: the radial menu's stick released on a sector (runs
        // it) or after a short press (Space), the menu button released (pause).
        static int wasActive[2];
        const HandInput *in[2];
        in[pointerHand] = &p;
        in[modifierHand] = &m;
        for (int h = 0; h < 2; h++)
        {
            if (wasActive[h] && !in[h]->active)
            {
                LOGI("hands: %s controller inactive (put down?)", h == HAND_LEFT ? "left" : "right");
                if (h == modifierHand && modifierStickEngaged)
                {
                    LOGI("hands: radial menu / stick press dropped without running anything");
                    xrRadialReset();
                    modifierStickEngaged = 0;
                }
                if (menuButtonDown && !p.menu && !m.menu) menuLongPressDone = 1;   // its release: nothing
            }
            wasActive[h] = in[h]->active;
        }
    }
    // a bare hand has no controller controls (its gestures come from xrhands.c below)
    if (handsOut.device[pointerHand] == XRHANDS_HANDS) memset(&p, 0, sizeof(p));
    if (handsOut.device[modifierHand] == XRHANDS_HANDS) memset(&m, 0, sizeof(m));
    maskHeldSinceSwitch(pointerHand, &p);
    maskHeldSinceSwitch(modifierHand, &m);
    modifierStickEngaged = m.stickClick || fabsf(m.stick.x) >= STICK_DEADZONE || fabsf(m.stick.y) >= STICK_DEADZONE;
    // Hand bindings' mouse buttons act as the pointer's trigger / grip: the same click, drag,
    // double-click, radial menu and XR menu paths (whichever hand the binding is on).
    if (handsOut.buttonLeft) p.trigger = 1.0f;
    if (handsOut.buttonRight) p.grip = 1.0f;
    {   // Debug: debug.hw.xrstick "x,y" replaces the modifier stick (XR Operator injects one axis
        // at a time, so diagonal sectors of the radial menu need this); re-read twice a second
        static float ox, oy;
        static int overriding;
        static unsigned frames;
        if (frames++ % 36 == 0)
        {
            char value[PROP_VALUE_MAX] = "";
            overriding = __system_property_get("debug.hw.xrstick", value) > 0 &&
                         sscanf(value, "%f,%f", &ox, &oy) == 2;
        }
        if (overriding)
        {
            m.stick.x = ox;
            m.stick.y = oy;
        }
    }
    float dt = period > 0 ? (float)period * 1e-9f : 1.0f / 72.0f;

    // --- Pointer hand: the mouse. While the right button is held the game itself steers the
    // cursor (it centres it and measures drags), so the ray must leave it alone then.
    aimValid = handAim(pointerHand, time, &aimPose);
    pointerLost = handsOut.device[pointerHand] == XRHANDS_HANDS && !aimValid;
    {   // the pointer hand grabbing the world (its fist, H4, or a pinch): its ray is frozen (xrhands.c),
        // the cursor stays, nothing hovers (xrPointerBlocked), no clicks
        int g = handsOut.device[pointerHand] == XRHANDS_HANDS && handsOut.grabbing[pointerHand];
        if (g != pointerGrabbing) LOGI("pointer: %s", g ? "grabbing the world: ray frozen" : "grab ended: ray live");
        pointerGrabbing = g;
    }
    // The pointer ray on the radial menu's quad (in menu pixels), before the cursor is placed:
    // on its disc the game must not get the pointer at all.
    XrRadialInput ri;
    memset(&ri, 0, sizeof(ri));
    float hitM = 0.0f;
    placeRadial(time);
    if (radialPlaced && aimValid && xrRadialIsOpen())
    {
        XrQuaternionf q = aimPose.orientation;
        XrVector3f o = aimPose.position;
        XrVector3f d = v3(-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x),
                          -(1.0f - 2.0f * (q.x * q.x + q.y * q.y)));
        float dn = v3dot(d, radialNormal);
        if (dn < -1e-4f)
        {
            float t = v3dot(v3sub(radialCentre, o), radialNormal) / dn;
            XrVector3f rel = v3sub(v3scaleAdd(o, d, t), radialCentre);
            float ppm = XRR_SIZE / RADIAL_SIZE_M;
            ri.rayX = XRR_SIZE * 0.5f + v3dot(rel, radialRight) * ppm;
            ri.rayY = XRR_SIZE * 0.5f - v3dot(rel, radialUp) * ppm;
            ri.rayOnMenu = t > 0.0f && ri.rayX >= 0.0f && ri.rayX < XRR_SIZE && ri.rayY >= 0.0f && ri.rayY < XRR_SIZE;
            hitM = t;
        }
    }
    if (radialPlaced && xrRadialIsOpen() && handsOut.device[pointerHand] == XRHANDS_HANDS && handsOut.tipValid[pointerHand] &&
        !pointerGrabbing)
    {   // the pointer's index fingertip poking the disc (H5): near it, its spot is the pointer
        XrVector3f tip = v3(handsOut.tip[pointerHand].x, handsOut.tip[pointerHand].y, handsOut.tip[pointerHand].z);
        XrVector3f rel = v3sub(tip, radialCentre);
        float front = v3dot(rel, radialNormal), ppm = XRR_SIZE / RADIAL_SIZE_M;
        float x = XRR_SIZE * 0.5f + v3dot(rel, radialRight) * ppm, y = XRR_SIZE * 0.5f - v3dot(rel, radialUp) * ppm;
        int onDisc = xrRadialRayOnDisc(x, y);
        int near = onDisc && front > -POKE_BEHIND_M && front < POKE_NEAR_M;
        static int wasNear, pressed;
        static float closest;
        if (front > POKE_ARM_M) pokeArmed = 1;
        if (near && !wasNear)
        {
            closest = front;
            pressed = 0;
        }
        if (near && front < closest) closest = front;
        if (!near && wasNear && !pressed)
            LOGI("radial: fingertip left the disc without a poke (closest %.1f cm in front, now %.1f cm, %s, armed %d)",
                 closest * 100.0f, front * 100.0f, onDisc ? "over the disc" : "off the disc", pokeArmed);
        wasNear = near;
        if (near)
        {
            ri.rayOnMenu = 1;
            ri.rayX = x;
            ri.rayY = y;
            hitM = 0.0f;
            if (pokeArmed && front < POKE_PRESS_M)
            {
                pokeArmed = 0;
                ri.pokePress = 1;
                pressed = 1;
                LOGI("radial: poked at %.0f,%.0f", x, y);
            }
        }
    }
    else pokeArmed = 0;
    updatePointerOwner(xrRadialIsOpen() && ri.rayOnMenu && xrRadialRayOnDisc(ri.rayX, ri.rayY));
    if (!rightButtonDown && !pointerGrabbing)
    {
        updatePointer();
    }
    {   // the held modifier of the hands (disc pick, Shift pinch) next to the cursor (design section 7):
        // at the ray's spot on the HUD in 3D, else at the cursor
        int lx = cursorX, ly = cursorY;
        if (handsOut.label && !menuOpen && (xrPointerHudPixel(&lx, &ly) || cursorX >= 0)) xrHandLabelSet(handsOut.label, lx, ly);
        else xrHandLabelSet(NULL, 0, 0);
    }

    // Menu button (either hand; only the left controller has one): short press = P (pause),
    // long press = XR menu.
    int menuPressed = m.menu || p.menu || handsOut.menu;   // (bare left hand: the system menu gesture)
    if (menuPressed && !menuButtonDown)
    {
        menuButtonDown = 1;
        menuLongPressDone = 0;
        menuButtonDownTicks = SDL_GetTicks();
    }
    else if (menuPressed && !menuLongPressDone && SDL_GetTicks() - menuButtonDownTicks >= MENU_LONG_PRESS_MS)
    {
        menuLongPressDone = 1;
        setMenuOpen(!menuOpen);
    }
    else if (!menuPressed && menuButtonDown)
    {
        menuButtonDown = 0;
        if (!menuLongPressDone)
        {
            if (menuOpen) setMenuOpen(0);
            else xrcmdKeyTap(XRK_P);
        }
    }
    if (menuOpen)
    {   // hand commands: Esc is the menu's B (back / close), the rest wait for the game
        for (int c = 0; c < handsOut.cmdCount; c++)
        {
            if (handsOut.cmd[c] == XRCMD_ESC)
            {
                LOGI("hands: %s: esc -> XR menu back", handsOut.cmdFrom[c] ? handsOut.cmdFrom[c] : "?");
                menuBack();
                if (handsOut.cmdTap[c]) soundEvent(NULL, UI_Click);
            }
            else LOGI("hands: %s: %s ignored (XR menu open)", handsOut.cmdFrom[c] ? handsOut.cmdFrom[c] : "?",
                      xrcmdName(handsOut.cmd[c]));
        }
        updateMenuInput(&p);
        return;
    }
    // Commands of hand bindings (cmd:), not while the XR menu has the input. Run like the
    // controller's buttons: sent whatever xrcmdAvailable says (the game has the last word, e.g. the
    // tutorial's allowed keys). A tap input (microgesture, quick pinch) gets a sound instead of a
    // haptic pulse: UI_Click when the command can do something now, UI_ClickCancel when it can't
    // (e.g. focus with nothing selected, move on a front-end screen). Esc while the radial menu is
    // open is the menu's back (B), as with the controller.
    int handBack = 0;
    for (int c = 0; c < handsOut.cmdCount; c++)
    {
        XrCmd cmd = handsOut.cmd[c];
        const char *from = handsOut.cmdFrom[c] ? handsOut.cmdFrom[c] : "hold";
        if (cmd == XRCMD_ESC && xrRadialIsOpen())
        {
            LOGI("hands: %s: esc -> radial menu back", from);
            handBack = 1;
            if (handsOut.cmdTap[c]) soundEvent(NULL, UI_Click);
            continue;
        }
        int available = xrcmdAvailable(cmd, 0);
        LOGI("hands: %s: command %s (%s)", from, xrcmdName(cmd), available ? "available" : "not available now");
        xrcmdRun(cmd, 0);
        if (handsOut.cmdTap[c]) soundEvent(NULL, available ? UI_Click : UI_ClickCancel);
    }
    updateHandsHint(&p);
    // A trigger / B press that closed the menu stays out of the game until released.
    if (swallowTrigger)
    {
        if (p.trigger < 0.45f) swallowTrigger = 0;
        else p.trigger = 0.0f;
    }
    if (swallowSecondary)
    {
        if (!p.secondary) swallowSecondary = 0;
        else p.secondary = 0;
    }
    // A grip press on the radial menu's disc (or held when the XR menu closed) stays out of the
    // game until released: no right-click (context menu, camera drag) through the disc, and none
    // when the ray then leaves it. A grip already held for the game keeps going to the game.
    if (pointerBlocked && !rightButtonDown && analogPressed(p.grip, 0)) swallowGrip = 1;
    if (swallowGrip)
    {
        if (p.grip < 0.45f) swallowGrip = 0;
        else p.grip = 0.0f;
    }

    // Radial menu (xrradial.c): the modifier stick held pressed opens it, a short press is the
    // sensors manager. While open it has the modifier stick and grip/trigger (group modifiers),
    // the pointer's B, and the pointer's trigger when the ray is on the menu.
    modifierGrip = analogPressed(m.grip, modifierGrip);
    modifierTrigger = analogPressed(m.trigger, modifierTrigger);
    ri.canOpen = hudShown && !panelActive && xrRadialGameReady();
    ri.stickClick = m.stickClick;
    ri.stickX = m.stick.x;
    ri.stickY = m.stick.y;
    ri.ctrl = modifierTrigger || handsOut.key[XRK_CTRL];
    ri.shift = modifierGrip || handsOut.key[XRK_SHIFT];
    ri.back = p.secondary || handBack;     // (handBack: one frame, the menu takes the edge)
    ri.trigger = analogPressed(p.trigger, pointerTrigger);
    ri.modifierBare = handsOut.device[modifierHand] == XRHANDS_HANDS;
    ri.pointerBare = handsOut.device[pointerHand] == XRHANDS_HANDS;
    ri.sounds = ri.modifierBare || ri.pointerBare;
    // the command disc on the modifier palm (H5): palm up opens, palm turned down closes the menu it opened
    ri.handOpen = handsOut.palmOpen && ri.modifierBare;
    ri.handClose = handsOut.palmClose && radialByPalm;
    int radialWasOpen = xrRadialIsOpen();
    int radialTook = xrRadialUpdate(&ri);
    if (!radialWasOpen && xrRadialIsOpen())
    {
        radialByPalm = ri.handOpen;
        pokeArmed = 0;                  // (a fingertip already behind the disc must come out first)
        if (ri.sounds) soundEvent(NULL, UI_ClickAccept);
    }
    else if (radialWasOpen && !xrRadialIsOpen())
    {
        radialByPalm = 0;               // (xrradial.c plays the closing sound for a bare hand)
    }
    // the laser stops at the disc (render.c), which is composited over the 3D view (the menu may
    // have closed just now: then the pointer is the game's again from the next frame)
    radialRayHitM = xrRadialIsOpen() && ri.rayOnMenu && xrRadialRayOnDisc(ri.rayX, ri.rayY) ? hitM : 0.0f;
    if ((radialTook & XRR_TOOK_TRIGGER) ||
        (pointerBlocked && !pointerTrigger && analogPressed(p.trigger, 0)))
    {   // (the second: a press on the disc the menu didn't use, e.g. as it closed: not the game's)
        swallowTrigger = 1;
        p.trigger = 0.0f;
    }
    if (radialTook & XRR_TOOK_BACK)
    {
        if (p.secondary) swallowSecondary = 1;
        p.secondary = 0;
    }

    pointerTrigger = analogPressed(p.trigger, pointerTrigger);
    pointerGrip = analogPressed(p.grip, pointerGrip);
    if (cursorX >= 0)
    {
        if (pointerTrigger != leftButtonDown)
        {
            leftButtonDown = pointerTrigger;
            if (!leftButtonDown && pickDragging && pickTanY > 0.0f)
            {
                LOGI("pointer: drag ended with the pick camera at %.0f deg", atanf(pickTanY) * 360.0f / (float)M_PI);
            }
            pickDragging = leftButtonDown && pickActive;
            panelDrag = leftButtonDown && cursorOnPanel;
            pushMouseButton(SDL_BUTTON_LEFT, leftButtonDown, cursorX, cursorY);
        }
        if (pointerGrip != rightButtonDown)
        {
            rightButtonDown = pointerGrip;
            pushMouseButton(SDL_BUTTON_RIGHT, rightButtonDown, cursorX, cursorY);
        }
    }
    // (each key also held while a hand binding holds it: keyHold)
    keyHold(XRK_FOCUS, p.primary);              // focus
    keyHold(XRK_ESC, p.secondary);              // cancel / back / game menu
    keyHold(XRK_MOVE, p.stickClick);            // move

    // Camera orbit, like dragging with the right mouse button: stick right = drag right.
    // Speed scales with CAMERA SENSITIVITY (x0.5 .. x2).
    float rx = deadzone(p.stick.x), ry = deadzone(p.stick.y);
    float rotate = ROTATE_MAX_RAD_S * CAMERA_MOUSE_SENS * dt / CAM_JOY_ROT_SENS;
    // A grabbing fist (H4, xrhands.c): the world follows it around the head, 1:1 times CAMERA
    // SENSITIVITY. Its angle change is the camera's: fist right (yaw down) = camera angle down,
    // as the stick pushed right; fist up = declination up, as the stick pushed up.
    handOrbitPending += handsOut.orbitYaw * CAMERA_MOUSE_SENS;
    handPitchPending += handsOut.orbitPitch * CAMERA_MOUSE_SENS;
    {
        float a = -rx * rotate + handOrbitPending / CAM_JOY_ROT_SENS;
        float e = ry * rotate + handPitchPending / CAM_JOY_ROT_SENS;
        camJoyRightAscension = toCamJoy(a);
        camJoyDeclination = toCamJoy(e);
        // what didn't fit this frame (more than 0.15 rad) goes next frame; the stick's part is a speed
        handOrbitPending = (a - camJoyRightAscension / 32767.0f) * CAM_JOY_ROT_SENS;
        handPitchPending = (e - camJoyDeclination / 32767.0f) * CAM_JOY_ROT_SENS;
        if (fabsf(handOrbitPending) > 1.0f || fabsf(handPitchPending) > 1.0f || (rx != 0.0f || ry != 0.0f))
            handOrbitPending = handPitchPending = 0.0f;
    }

    // --- Modifier hand: keyboard modifiers, held (not while the radial menu has them: there
    // they only modify group picks). The stick press (sensors manager) is the radial menu's.
    int radialMods = (radialTook & XRR_TOOK_MODIFIERS) != 0;
    keyHoldBlocked(XRK_SHIFT, modifierGrip && !radialMods, radialMods);
    keyHoldBlocked(XRK_CTRL, modifierTrigger && !radialMods, radialMods);
    keyHold(XRK_ALT, m.primary);
    keyHold(XRK_SHIP_SPECIAL, m.secondary);
    // keys only hand bindings hold (any other key: key:e, key:ctrl+alt's parts not above, ...)
    for (int k = 0; k < XRK_COUNT; k++)
    {
        if (k == XRK_FOCUS || k == XRK_ESC || k == XRK_MOVE || k == XRK_SHIFT || k == XRK_CTRL || k == XRK_ALT ||
            k == XRK_SHIP_SPECIAL) continue;
        if (handsOut.key[k] || handOnlyKeys[k]) xrcmdKeyHold((XrKey)k, handsOut.key[k]);
        handOnlyKeys[k] = handsOut.key[k];
    }
    // A zooming fist (H3, xrhands.c): ln(distance multiplier), CAMERA SENSITIVITY in log space as
    // for the stick; what doesn't fit in camJoyZoom's x0.8..1.2 goes in the next frames.
    handZoomPending += handsOut.zoomLog * CAMERA_MOUSE_SENS;
    if (fabsf(handZoomPending) > 5.0f) handZoomPending = 0.0f;
    if (radialTook & XRR_TOOK_STICK)
    {   // the radial menu (or the press that may open it) has the stick: no zoom, no flicks
        camJoyZoom = 0;
        handZoomPending = 0.0f;
        flickArmed = 0;
        flickHolding = 0;
        return;
    }

    // Zoom: push forward to zoom in. camJoyZoom > 0 zooms out (multiplier 1 + 0.2 * v).
    float mz = deadzone(m.stick.y);
    // CAMERA SENSITIVITY scales the speed in log space: x3^sens per second (x1.7 .. x9).
    float factor = powf(ZOOM_MAX_PER_S, -mz * dt * CAMERA_MOUSE_SENS) * expf(handZoomPending);
    camJoyZoom = toCamJoy((factor - 1.0f) / CAM_JOY_ZOOM_SENS);
    if (handZoomPending != 0.0f)
    {   // keep the part camJoyZoom couldn't take
        float sent = 1.0f + CAM_JOY_ZOOM_SENS * camJoyZoom / 32767.0f;
        handZoomPending = mz != 0.0f ? 0.0f : logf(factor / sent);
        if (fabsf(handZoomPending) < 1e-5f) handZoomPending = 0.0f;
    }
    {   // log zoom gestures (one line each way), to check nothing zooms on its own
        static int zooming;
        if ((mz != 0.0f) != zooming)
        {
            zooming = mz != 0.0f;
            if (zooming) LOGI("zoom: %s (stick %.2f,%.2f)", mz > 0.0f ? "in" : "out", m.stick.x, m.stick.y);
            else LOGI("zoom: stop");
        }
    }

    // Flicks, re-armed near the centre:
    //   right = Tab (next formation), left = Shift+Tab (previous; tutorial lesson 7 needs Tab)
    //   with X (Alt) held: left/right = Alt+arrow, the game's own keys for focus back/forward
    // A flick needs a nearly horizontal, nearly full push, not within FLICK_AFTER_ZOOM_MS of
    // zooming (stick off the horizontal and past the deadzone); Tab also needs FLICK_HOLD_MS.
    // A short, light pulse on the modifier hand confirms a flick.
    Uint32 now = SDL_GetTicks();
    float fx = fabsf(m.stick.x), fy = fabsf(m.stick.y);
    int horizontal = fy <= fx * FLICK_TAN_MAX;
    if (fy > STICK_DEADZONE && !horizontal) flickZoomTicks = now;
    int flickPush = horizontal && fx > FLICK_MIN_X;
    if (!flickPush) flickHolding = 0;
    else if (!flickHolding)
    {
        flickHolding = 1;
        flickHoldStart = now;
    }
    if (flickArmed && flickPush && now - flickZoomTicks >= FLICK_AFTER_ZOOM_MS)
    {
        int right = m.stick.x > 0.0f;
        if (xrcmdKeyDown(XRK_ALT))
        {
            xrcmdKeyTap(right ? XRK_RIGHT : XRK_LEFT);
            flickArmed = 0;
            xrHaptic(modifierHand, FLICK_HAPTIC_MS, FLICK_HAPTIC_AMP);
            LOGI("flick: Alt+%s (stick %.2f,%.2f)", right ? "Right" : "Left", m.stick.x, m.stick.y);
        }
        else if (now - flickHoldStart >= FLICK_HOLD_MS)
        {
            if (!right) xrcmdKeyTap(XRK_SHIFT); // pressed before Tab, released a few frames later
            xrcmdKeyTap(XRK_NEXT_FORMATION);
            flickArmed = 0;
            xrHaptic(modifierHand, FLICK_HAPTIC_MS, FLICK_HAPTIC_AMP);
            LOGI("flick: %s (stick %.2f,%.2f)", right ? "Tab" : "Shift+Tab", m.stick.x, m.stick.y);
        }
    }
    else if (fx < FLICK_REARM_X)
    {
        flickArmed = 1;
    }
}

/*-----------------------------------------------------------------------------
    Stereo views
-----------------------------------------------------------------------------*/
// The eyes' field of view to xrcaps and the log: at the first valid frame, and if it changes.
static void reportFov(void)
{
    const XrCapsFacts *known = xrCapsFacts();
    float t[EYE_COUNT][4];
    int changed = 0;
    for (int eye = 0; eye < EYE_COUNT; eye++)
    {
        const XrFovf *f = &eyeViews[eye].fov;
        t[eye][0] = tanf(f->angleLeft);
        t[eye][1] = tanf(f->angleRight);
        t[eye][2] = tanf(f->angleDown);
        t[eye][3] = tanf(f->angleUp);
        for (int i = 0; i < 4; i++) changed |= fabsf(t[eye][i] - known->fovTan[eye][i]) > 0.01f;
    }
    if (!changed) return;
    for (int eye = 0; eye < EYE_COUNT; eye++)
    {
        const XrFovf *f = &eyeViews[eye].fov;
        const float deg = 180.0f / (float)M_PI;
        LOGI("eye %d fov: left %.1f right %.1f down %.1f up %.1f deg", eye, f->angleLeft * deg, f->angleRight * deg,
             f->angleDown * deg, f->angleUp * deg);
    }
    XrCapsFacts facts = *known;
    memcpy(facts.fovTan, t, sizeof(t));
    xrCapsSetFacts(&facts);
}

static void locateEyes(XrTime time)
{
    eyeViewsValid = 0;
    XrViewLocateInfo li = {XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = time;
    li.space = localSpace;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    uint32_t n = 0;
    if (!XR_SUCCEEDED(pxrLocateViews(session, &li, &vs, EYE_COUNT, &n, eyeViews)) || n != EYE_COUNT) return;
    const XrViewStateFlags need = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    eyeViewsValid = (vs.viewStateFlags & need) == need;
    memcpy(eyeViewsSubmit, eyeViews, sizeof(eyeViews));
    if (eyeViewsValid) reportFov();

    // Debug: render as if the head were turned by debug.hw.headyaw degrees (left positive) about
    // the LOCAL origin, while the layer keeps the real pose: the headset shows what the player
    // would see turned that way (e.g. behind), without anyone wearing it.
    static float yaw = 0.0f;
    static unsigned frames = 0;
    if (frames++ % 36 == 0)
    {   // re-read twice a second
        char value[PROP_VALUE_MAX] = "";
        yaw = __system_property_get("debug.hw.headyaw", value) > 0 ? (float)atof(value) : 0.0f;
    }
    if (yaw != 0.0f)
    {
        float a = yaw * (float)M_PI / 360.0f;    // half angle
        XrQuaternionf r = {0.0f, sinf(a), 0.0f, cosf(a)};
        float c = cosf(2.0f * a), sn = sinf(2.0f * a);
        for (int eye = 0; eye < EYE_COUNT; eye++)
        {
            XrPosef *pose = &eyeViews[eye].pose;
            XrQuaternionf q = pose->orientation;
            XrVector3f p = pose->position;
            pose->orientation.x = r.w * q.x + r.x * q.w + r.y * q.z - r.z * q.y;
            pose->orientation.y = r.w * q.y - r.x * q.z + r.y * q.w + r.z * q.x;
            pose->orientation.z = r.w * q.z + r.x * q.y - r.y * q.x + r.z * q.w;
            pose->orientation.w = r.w * q.w - r.x * q.x - r.y * q.y - r.z * q.z;
            pose->position.x = c * p.x + sn * p.z;
            pose->position.z = -sn * p.x + c * p.z;
        }
    }
}

// v rotated by the inverse of q (q is unit length).
static XrVector3f rotateInverse(XrQuaternionf q, XrVector3f v)
{
    float qx = -q.x, qy = -q.y, qz = -q.z, qw = q.w;
    // t = 2 * cross(q.xyz, v); v' = v + w * t + cross(q.xyz, t)
    float tx = 2.0f * (qy * v.z - qz * v.y);
    float ty = 2.0f * (qz * v.x - qx * v.z);
    float tz = 2.0f * (qx * v.y - qy * v.x);
    XrVector3f r;
    r.x = v.x + qw * tx + (qy * tz - qz * ty);
    r.y = v.y + qw * ty + (qz * tx - qx * tz);
    r.z = v.z + qw * tz + (qx * ty - qy * tx);
    return r;
}

// Project a LOCAL-space point into an eye image. Returns 0 if behind the eye; *scale is pixels per
// metre at that point's depth.
static int projectToEye(int eye, XrVector3f world, float *px, float *py, float *scale)
{
    const XrView *view = &eyeViews[eye];
    XrVector3f d = {world.x - view->pose.position.x, world.y - view->pose.position.y,
                    world.z - view->pose.position.z};
    XrVector3f e = rotateInverse(view->pose.orientation, d);   // eye space: -Z forward, +Y up
    if (e.z > -0.05f) return 0;
    float tl = tanf(view->fov.angleLeft), tr = tanf(view->fov.angleRight);
    float td = tanf(view->fov.angleDown), tu = tanf(view->fov.angleUp);
    float w = (float)eyeTargets[eye].width, h = (float)eyeTargets[eye].height;
    *px = (e.x / -e.z - tl) / (tr - tl) * w;       // GL convention: origin bottom-left
    *py = (e.y / -e.z - td) / (tu - td) * h;
    *scale = w / ((tr - tl) * -e.z);
    return 1;
}

// 4b-3 test pattern: left eye red, right eye blue, plus markers fixed in LOCAL space on a 4 m sphere
// (every 20 degrees of azimuth at -20/0/+20 degrees elevation; the one straight ahead is bigger).
// If the poses and fields of view are right, the markers stay put when the head turns, and the
// two eyes fuse them at a single depth.
static void drawEyeTestPattern(int eye, GLuint framebuffer)
{
    raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    raw_glDisable(GL_SCISSOR_TEST);
    if (eye == 0) raw_glClearColor(0.45f, 0.05f, 0.05f, 1.0f);
    else          raw_glClearColor(0.05f, 0.08f, 0.45f, 1.0f);
    raw_glClear(GL_COLOR_BUFFER_BIT);

    raw_glEnable(GL_SCISSOR_TEST);
    for (int el = -1; el <= 1; el++)
    {
        float elev = el * 20.0f * (float)M_PI / 180.0f;
        if (el > 0)      raw_glClearColor(1.0f, 0.9f, 0.2f, 1.0f);  // above: yellow
        else if (el < 0) raw_glClearColor(0.2f, 1.0f, 0.3f, 1.0f);  // below: green
        else             raw_glClearColor(1.0f, 1.0f, 1.0f, 1.0f);  // horizon: white
        for (int az = 0; az < 18; az++)
        {
            float azim = az * 20.0f * (float)M_PI / 180.0f;
            XrVector3f p = {4.0f * cosf(elev) * sinf(azim), 4.0f * sinf(elev), -4.0f * cosf(elev) * cosf(azim)};
            float x, y, s;
            if (!projectToEye(eye, p, &x, &y, &s)) continue;
            float half = (az == 0 && el == 0 ? 0.12f : 0.05f) * s;  // metres
            int x0 = (int)(x - half), y0 = (int)(y - half), size = (int)(2.0f * half) + 1;
            if (x0 + size < 0 || y0 + size < 0 || x0 >= eyeTargets[eye].width || y0 >= eyeTargets[eye].height)
                continue;
            raw_glScissor(x0, y0, size, size);
            raw_glClear(GL_COLOR_BUFFER_BIT);
        }
    }
}

// Fill both eye swapchains. Returns 1 if the projection layer can be submitted.
static int renderEyes(void)
{
    if (!eyeViewsValid) return 0;

    GLint oldDraw = 0, oldScissor[4];
    GLfloat oldClear[4];
    GLboolean oldMask[4];
    GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
    raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    raw_glGetIntegerv(GL_SCISSOR_BOX, oldScissor);
    raw_glGetFloatv(GL_COLOR_CLEAR_VALUE, oldClear);
    raw_glGetBooleanv(GL_COLOR_WRITEMASK, oldMask);
    raw_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (scIsSrgb) raw_glDisable(GL_FRAMEBUFFER_SRGB_EXT);   // colours are already gamma-encoded

    int ok = 1;
    for (int eye = 0; eye < EYE_COUNT && ok; eye++)
    {
        XrSwapchain swapchain = eyeTargets[eye].handle;
        uint32_t index = 0;
        XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        if (!XR_CHECK(pxrAcquireSwapchainImage(swapchain, &ai, &index))) { ok = 0; break; }
        XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = XR_INFINITE_DURATION;
        if (XR_CHECK(pxrWaitSwapchainImage(swapchain, &wi)))
            drawEyeTestPattern(eye, eyeTargets[eye].framebuffers[index]);
        else
            ok = 0;
        XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        XR_CHECK(pxrReleaseSwapchainImage(swapchain, &ri));
    }

    if (scIsSrgb) raw_glEnable(GL_FRAMEBUFFER_SRGB_EXT);
    raw_glColorMask(oldMask[0], oldMask[1], oldMask[2], oldMask[3]);
    raw_glClearColor(oldClear[0], oldClear[1], oldClear[2], oldClear[3]);
    raw_glScissor(oldScissor[0], oldScissor[1], oldScissor[2], oldScissor[3]);
    if (scissor) raw_glEnable(GL_SCISSOR_TEST);
    else raw_glDisable(GL_SCISSOR_TEST);
    raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    return ok;
}

// Screen placement: in front while it's the whole picture, lower and smaller below a stereo view.
static void setScreenLayout(int hud)
{
    screenIsHud = hud;
    if (hud)
    {
        float focus = scalePresets[scalePreset].focusMetres;
        screenDistance = focus > 0.0f ? focus : UI_DEFAULT_DISTANCE;
        screenHeight = 2.0f * screenDistance * tanf(uiFov * (float)M_PI / 360.0f);
        screenWidth = screenHeight * (float)scWidth / (float)scHeight;
    }
    else
    {
        screenDistance = SCREEN_DISTANCE;
        // (uiFov is smaller here only in the tutorial, whose text over the managers must be in view)
        screenHeight = xrCapsScreenHeight(uiFov, SCREEN_DISTANCE, SCREEN_HEIGHT_M);
        screenWidth = screenHeight == SCREEN_HEIGHT_M ? SCREEN_WIDTH_M
                                                      : screenHeight * (SCREEN_WIDTH_M / SCREEN_HEIGHT_M);
    }
    screenY = 0.0f;
}

float xrUiFieldOfView(void)
{
    return uiFov;
}

int xrFlatCaptionInset(void)
{
    float shown = xrCapsScreenHeight(captionFov, SCREEN_DISTANCE, SCREEN_HEIGHT_M);
    float screen = xrCapsScreenHeight(uiFov, SCREEN_DISTANCE, SCREEN_HEIGHT_M);
    return shown < screen ? (int)((1.0f - shown / screen) * 0.5f * (float)scHeight) : 0;
}

// The HUD's angle for this frame, after its input (which refers to the screen as last shown) and
// before its first pass. The standard one while a screen the player opened is up (sensors manager,
// build, game menu ...) and in the front end; else it changes with the eyes' reported view, HUD SIZE
// and the debug switch.
static void uiFovUpdate(void)
{
    static float debugDeg = 0.0f;
    static unsigned frames = 0;
    if (frames++ % 36 == 0)
    {   // debug.hw.uifov: HUD and captions at this vertical angle; re-read twice a second
        char value[PROP_VALUE_MAX] = "";
        debugDeg = __system_property_get("debug.hw.uifov", value) > 0 ? (float)atof(value) : 0.0f;
        if (!(debugDeg >= 10.0f && debugDeg <= 120.0f)) debugDeg = 0.0f;
    }
    int opened = feXrScreenOpened();
    float hud = opened ? XRCAPS_UI_FOV_DEG : xrCapsHudFov(xrCapsPolicy(), hudLarge, debugDeg);
    float caption = xrCapsCaptionFov(xrCapsPolicy(), debugDeg);
    if (hud == uiFov && caption == captionFov) return;
    LOGI("HUD %.1f deg high, captions %.1f (screen opened %d, hud size %s%s)", hud, caption, opened,
         hudLarge ? "large" : "fit", debugDeg > 0.0f ? ", debug.hw.uifov" : "");
    uiFov = hud;
    captionFov = caption;
    setScreenLayout(screenIsHud);       // (the eye passes use it too: xrHudPixelLocal)
}

int xrStereoMode(void)
{
    return xrActive && stereoMode;
}

int xrUiLayerPass(void)
{
    return inFrame && stereoFrame && eyeSceneDrawn;
}

void xrEyeSceneDrawn(void)
{
    eyeSceneDrawn = 1;
}

int xrPassEye(int pass)
{
    return inFrame && stereoFrame && pass >= 0 && pass < EYE_COUNT ? pass : -1;
}

void xrEyeViewport(int *w, int *h)
{
    eyeRenderSize(w, h);
}

void xrEyeMaxSize(int *w, int *h)
{
    *w = eyeMaxWidth;
    *h = eyeMaxHeight;
}

void xrEyeFrustum(int eye, float tangents[4])
{
    const XrFovf *fov = &eyeViews[eye].fov;
    tangents[0] = tanf(fov->angleLeft);
    tangents[1] = tanf(fov->angleRight);
    tangents[2] = tanf(fov->angleDown);
    tangents[3] = tanf(fov->angleUp);
}

// View matrix of a LOCAL-space pose: rotation R^T, translation -R^T * (p * scale).
static void poseViewMatrix(const XrPosef *pose, float unitsPerMetre, float m[16])
{
    XrQuaternionf q = pose->orientation;
    XrVector3f p = pose->position;
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    float r[3][3] = {   // r[row][col] = R
        {1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz),        2.0f * (xz + wy)},
        {2.0f * (xy + wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx)},
        {2.0f * (xz - wy),        2.0f * (yz + wx),        1.0f - 2.0f * (xx + yy)},
    };
    float t[3] = {p.x * unitsPerMetre, p.y * unitsPerMetre, p.z * unitsPerMetre};
    for (int row = 0; row < 3; row++)
    {
        for (int col = 0; col < 3; col++)
        {
            m[col * 4 + row] = r[col][row];         // column-major, transposed
        }
        m[12 + row] = -(r[0][row] * t[0] + r[1][row] * t[1] + r[2][row] * t[2]);
        m[row * 4 + 3] = 0.0f;
    }
    m[15] = 1.0f;
}

void xrEyeViewMatrix(int eye, float unitsPerMetre, float m[16])
{
    poseViewMatrix(&eyeViews[eye].pose, unitsPerMetre, m);
}

void xrEyePosition(int eye, float unitsPerMetre, float p[3])
{
    p[0] = eyeViews[eye].pose.position.x * unitsPerMetre;
    p[1] = eyeViews[eye].pose.position.y * unitsPerMetre;
    p[2] = eyeViews[eye].pose.position.z * unitsPerMetre;
}

void xrEyeUp(int eye, float up[3])
{
    XrVector3f y = {0.0f, 1.0f, 0.0f};
    XrVector3f w = rotateInverse(eyeViews[eye].pose.orientation, y);
    up[0] = w.x;
    up[1] = w.y;
    up[2] = w.z;
}

float xrHudDistance(void)
{
    return screenDistance;
}

void xrHudPixelLocal(float x, float y, float p[3])
{   // (the quad's layout in endFrame: centred at (0, screenY, -screenDistance), facing +z)
    p[0] = (x / (float)scWidth - 0.5f) * screenWidth;
    p[1] = screenY + (0.5f - y / (float)scHeight) * screenHeight;
    p[2] = -screenDistance;
}

int xrIsActive(void)
{
    return xrActive;
}

int xrPickActive(void)
{
    return xrActive && hudShown && pickActive;
}

int xrPointerHudPixel(int *x, int *y)
{
    float u, v;
    if (!xrPickActive() || !aimValid || !aimScreenUV(&aimPose, &u, &v))
    {
        return 0;
    }
    // off the HUD: the nearest point of its edge
    if (u < 0.0f) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    *x = (int)(u * (scWidth - 1));
    *y = (int)(v * (scHeight - 1));
    return 1;
}

void xrPickViewMatrix(float unitsPerMetre, float m[16])
{
    poseViewMatrix(&pickPose, unitsPerMetre, m);
}

float xrPickTanHalfFov(void)
{
    return pickTanY > 0.0f ? pickTanY : tanf(PICK_FIELD_OF_VIEW * (float)M_PI / 360.0f);
}

void xrPickNdc(float *x, float *y)
{
    *x = pickAxisX;
    *y = pickAxisY;
}

int xrPickPixelRay(int x, int y, float unitsPerMetre, float origin[3], float direction[3])
{
    if (!xrPickActive() || !pickDragging) return 0;
    float tanY = xrPickTanHalfFov();
    float aspect = (float)scWidth / (float)scHeight;
    float nx0, ny0;
    xrPickNdc(&nx0, &ny0);
    float nx = (float)x / (float)scWidth * 2.0f - 1.0f;
    float ny = 1.0f - (float)y / (float)scHeight * 2.0f;
    // pick camera space (-Z forward) -> LOCAL: v' = q v q^-1
    XrVector3f v = {(nx - nx0) * tanY * aspect, (ny - ny0) * tanY, -1.0f};
    XrQuaternionf q = pickPose.orientation;
    float tx = 2.0f * (q.y * v.z - q.z * v.y);
    float ty = 2.0f * (q.z * v.x - q.x * v.z);
    float tz = 2.0f * (q.x * v.y - q.y * v.x);
    float dx = v.x + q.w * tx + (q.y * tz - q.z * ty);
    float dy = v.y + q.w * ty + (q.z * tx - q.x * tz);
    float dz = v.z + q.w * tz + (q.x * ty - q.y * tx);
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    direction[0] = dx / len;
    direction[1] = dy / len;
    direction[2] = dz / len;
    origin[0] = pickPose.position.x * unitsPerMetre;
    origin[1] = pickPose.position.y * unitsPerMetre;
    origin[2] = pickPose.position.z * unitsPerMetre;
    return 1;
}

int xrPickAxisRay(float unitsPerMetre, float origin[3], float direction[3])
{
    if (!xrPickActive() || !pickDragging) return 0;
    XrVector3f f = forwardOf(pickPose.orientation);
    direction[0] = f.x;
    direction[1] = f.y;
    direction[2] = f.z;
    origin[0] = pickPose.position.x * unitsPerMetre;
    origin[1] = pickPose.position.y * unitsPerMetre;
    origin[2] = pickPose.position.z * unitsPerMetre;
    return 1;
}

int xrPointerBlocked(void)
{
    return xrActive && (menuOpen || (pointerBlocked && xrRadialIsOpen()) || pointerLost || pointerGrabbing);
}

float xrPointerMenuHit(void)
{
    return aimValid ? radialRayHitM : 0.0f;
}

int xrPointerRay(float unitsPerMetre, float origin[3], float direction[3])
{
    if (!xrPickActive() || !aimValid) return 0;
    XrQuaternionf q = aimPose.orientation;
    origin[0] = aimPose.position.x * unitsPerMetre;
    origin[1] = aimPose.position.y * unitsPerMetre;
    origin[2] = aimPose.position.z * unitsPerMetre;
    direction[0] = -2.0f * (q.x * q.z + q.w * q.y);
    direction[1] = -2.0f * (q.y * q.z - q.w * q.x);
    direction[2] = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    return 1;
}

// Hand tracking permission, about once a second: until the player allows it, and never on a device
// that doesn't ask for it. Without it and without a controller in use, show the hint.
static void updatePermission(void)
{
    static Uint32 last;
    static int polled, state, without;
    Uint32 now = SDL_GetTicks();
    if (!xrCapsPolicy()->handPermissionHint) permissionHint = without = 0;
    if (polled && now - last < PERMISSION_POLL_MS) return;
    last = now;
    if (!polled || state == 0)
    {
        state = androidHandPermission();
        htSourcePermission(state);
        polled = 1;
    }
    // (only while we have the input: otherwise a controller reads as inactive; twice in a row,
    // as one may need a moment after the start)
    if (!xrCapsPolicy()->handPermissionHint || sessionState != XR_SESSION_STATE_FOCUSED) return;
    without = actionActive(triggerAction, HAND_LEFT) || actionActive(triggerAction, HAND_RIGHT) ? 0 : without + 1;
    if ((without >= 2) != permissionHint) LOGI("hand permission hint %s", permissionHint ? "off" : "on");
    permissionHint = without >= 2;
}

int xrFrameBegin(void)
{
    if (!xrActive) return 1;

    pollEvents();
    xrCapsFrame();
    xrfePatchTextsUpdate();
    {   // (without the focus too: a profile that goes away then changes nothing)
        const int device[2] = {xrHandsHelpDevice(HAND_LEFT), xrHandsHelpDevice(HAND_RIGHT)};
        xrHelpFrame(device, xrHandsNoMicro(), xrHandsBindingsChanged(), SDL_GetTicks());
    }
    passCount = debugTwoPasses ? 2 : 1;

    // Frame rate over 2-second windows; logged every 10 seconds.
    {
        static int windows;
        Uint64 now = SDL_GetPerformanceCounter();
        if (!fpsWindowStart) fpsWindowStart = now;
        fpsFrames++;
        double seconds = (double)(now - fpsWindowStart) / (double)SDL_GetPerformanceFrequency();
        if (seconds >= 2.0)
        {
            fpsLast = (float)(fpsFrames / seconds);
            {   // per-frame averages of each part, in ms; "other" = the rest (other tasks, gaps)
                double f = (double)SDL_GetPerformanceFrequency() / 1000.0 * (double)fpsFrames;
                double frame = seconds * 1000.0 / (double)fpsFrames;
                double eyes = perfTicks[XRPERF_EYES] / f, ui = perfTicks[XRPERF_UI] / f;
                double present = perfTicks[XRPERF_PRESENT] / f, sim = perfTicks[XRPERF_SIM] / f;
                double wait = perfWaitTicks / f;
                LOGI("perf fps %.1f frame %.1f | eyes %.1f ui %.1f present %.1f sim %.1f wait %.1f other %.1f ms | ships %d sm %d stereo %d",
                     fpsLast, frame, eyes, ui, present, sim, wait,
                     frame - eyes - ui - present - sim - wait,
                     xrPerfShipCount(), xrPerfSensorsActive(), stereoFrame);
                {
                    double bg = perfTicks[XRPERF_EYE_BG] / f, ships = perfTicks[XRPERF_EYE_SHIPS] / f;
                    double fx = perfTicks[XRPERF_EYE_EFFECTS] / f, bullets = perfTicks[XRPERF_EYE_BULLETS] / f;
                    double trails = perfTicks[XRPERF_EYE_TRAILS] / f, objects = perfTicks[XRPERF_EYE_OBJECTS] / f;
                    double overlays = perfTicks[XRPERF_EYE_OVERLAYS] / f, blit = perfTicks[XRPERF_EYE_BLIT] / f;
                    double frames = (double)fpsFrames * 2.0;    // eye passes
                    LOGI("perf eye bg %.1f ships %.1f effects %.1f bullets %.1f trails %.1f objects %.1f overlays %.1f blit %.1f rest %.1f ms | per eye: ships %.0f effects %.0f polys %.0f",
                         bg, ships, fx, bullets, trails, objects, overlays, blit,
                         eyes - bg - ships - fx - bullets - trails - objects - overlays - blit,
                         perfCounts[XRCOUNT_SHIPS] / frames, perfCounts[XRCOUNT_EFFECTS] / frames,
                         perfCounts[XRCOUNT_POLYS] / frames);
                    if (newRenderer)
                    {   // the render layer's share (all passes, also counted in the parts above)
                        LOGI("perf new renderer (%s): meshes %.1f ms (objects %.0f, batched %.0f in %.0f groups, polys %.0f per frame), buffers %d (%.1f MB)",
                             rlMeshMode(), perfTicks[XRPERF_RL_MESH] / f, perfCounts[XRCOUNT_RL_OBJECTS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_RL_QUEUED] / (double)fpsFrames, perfCounts[XRCOUNT_RL_DRAWS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_RL_POLYS] / (double)fpsFrames, rlMeshBufferCount(),
                             rlMeshBufferBytes() / (1024.0 * 1024.0));
                        LOGI("perf new renderer: particles, trails %.1f ms (%.0f sprites, %.0f mesh triangles, %.0f trail triangles, %.0f glow triangles, %.0f lines, %.0f points in %.0f flushes, %.0f draws per frame; old path %.0f sprites, %.0f meshes, %.0f glows, %.0f points), buffers %d (%.1f MB)",
                             perfTicks[XRPERF_RL_PART] / f, perfCounts[XRCOUNT_PART_QUADS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_MESH_TRIS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_TRAIL_TRIS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_GLOW_TRIS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_LINES] / (double)fpsFrames, perfCounts[XRCOUNT_PART_POINTS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_FLUSHES] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_DRAWS] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_OLD] / (double)fpsFrames, perfCounts[XRCOUNT_PART_MESH_OLD] / (double)fpsFrames,
                             perfCounts[XRCOUNT_PART_GLOW_OLD] / (double)fpsFrames, perfCounts[XRCOUNT_PART_POINT_OLD] / (double)fpsFrames,
                             rlPartBufferCount(), rlPartBufferBytes() / (1024.0 * 1024.0));
                        LOGI("perf new renderer: 3D primitives (lines, circles, points; any pass) %.0f queued, %.0f old path per frame",
                             perfCounts[XRCOUNT_PRIM] / (double)fpsFrames, perfCounts[XRCOUNT_PRIM_OLD] / (double)fpsFrames);
                        LOGI("perf new renderer: nebulae %.0f triangles queued, %.0f old-path draws; dust clouds %.0f queued, %.0f old-path draws; hyperspace windows %.0f queued, %.0f old path, cut ship meshes %.0f native, %.0f old path per frame",
                             perfCounts[XRCOUNT_NEB_TRIS] / (double)fpsFrames, perfCounts[XRCOUNT_NEB_OLD] / (double)fpsFrames,
                             perfCounts[XRCOUNT_CLOUD_TRIS] / (double)fpsFrames, perfCounts[XRCOUNT_CLOUD_OLD] / (double)fpsFrames,
                             perfCounts[XRCOUNT_HS] / (double)fpsFrames, perfCounts[XRCOUNT_HS_OLD] / (double)fpsFrames,
                             perfCounts[XRCOUNT_HS_CLIP] / (double)fpsFrames, perfCounts[XRCOUNT_HS_CLIP_OLD] / (double)fpsFrames);
                        LOGI("perf new renderer: 2D primitives and cursor %.0f queued, %.0f old path; text %.0f glyphs queued, %.0f old path per frame (all passes)",
                             perfCounts[XRCOUNT_2D] / (double)fpsFrames, perfCounts[XRCOUNT_2D_OLD] / (double)fpsFrames,
                             perfCounts[XRCOUNT_GLYPHS] / (double)fpsFrames, perfCounts[XRCOUNT_GLYPHS_OLD] / (double)fpsFrames);
                    }
                    if (newRenderer)
                    {
                        LOGI("perf new renderer: planets %.0f native, %.0f old path per frame; sensors manager eyes in one pass %d (%.0f 2D items moved for the right eye per frame)",
                             perfCounts[XRCOUNT_PLANET] / (double)fpsFrames, perfCounts[XRCOUNT_PLANET_OLD] / (double)fpsFrames,
                             xrPerfSensorsOnePass(), perfCounts[XRCOUNT_SM_ANCHORS] / (double)fpsFrames);
                        LOGI("perf new renderer: front-end bitmaps, loading screen %.0f queued, %.0f old path per frame",
                             perfCounts[XRCOUNT_UI] / (double)fpsFrames, perfCounts[XRCOUNT_UI_OLD] / (double)fpsFrames);
                        LOGI("perf new renderer: immediate mode (fades, static, bars, laser, move lines, asteroids, ...) %.1f queued (%.0f vertices), %.1f old path per frame",
                             perfCounts[XRCOUNT_NIS] / (double)fpsFrames, perfCounts[XRCOUNT_NIS_VERTICES] / (double)fpsFrames,
                             perfCounts[XRCOUNT_NIS_OLD] / (double)fpsFrames);
                    }
                    {   // what still draws through gl4es (glinc.h)
                        static unsigned int gl4esLast;
                        unsigned int gl4esNow = gl4es_xrDrawCount;
                        LOGI("perf gl4es: %.1f draws per frame (eye passes %.1f)",
                             (gl4esNow - gl4esLast) / (double)fpsFrames, perfCounts[XRCOUNT_GL4ES_EYE] / (double)fpsFrames);
                        gl4esLast = gl4esNow;
                        rlGl4esSitesLog((double)fpsFrames);
                    }
                }
                memset(perfTicks, 0, sizeof(perfTicks));
                memset(perfCounts, 0, sizeof(perfCounts));
                perfWaitTicks = 0;
            }
            fpsFrames = 0;
            fpsWindowStart = now;
            if (++windows % 5 == 0)
            {
                int w, h;
                eyeRenderSize(&w, &h);
                LOGI("fps %.1f (%s, eye %dx%d)", fpsLast, stereoMode ? "stereo" : "screen", w, h);
            }
        }
    }
    stereoFrame = 0;    // (after the perf log, which reports the previous frame's)
    eyeSceneDrawn = 0;
    radialDrawn = 0;
    if (!sessionRunning)
    {
        SDL_Delay(10);          // headset off / not ready: don't spin
        return 1;
    }

    XrFrameWaitInfo fwi = {XR_TYPE_FRAME_WAIT_INFO};
    frameState.type = XR_TYPE_FRAME_STATE;
    frameState.next = NULL;
    {
        Uint64 waitStart = SDL_GetPerformanceCounter();
        if (!XR_CHECK(pxrWaitFrame(session, &fwi, &frameState))) return 1;
        perfWaitTicks += SDL_GetPerformanceCounter() - waitStart;
    }
    XrFrameBeginInfo fbi = {XR_TYPE_FRAME_BEGIN_INFO};
    if (!XR_CHECK(pxrBeginFrame(session, &fbi))) return 1;
    inFrame = 1;
    passesDone = 0;

    updateInput(frameState.predictedDisplayTime, frameState.predictedDisplayPeriod);
    updatePermission();
    locateEyes(frameState.predictedDisplayTime);
    uiFovUpdate();
    stereoFrame = stereoMode && eyeViewsValid && frameState.shouldRender;
    if (stereoFrame) passCount = EYE_COUNT + 1;     // left eye, right eye, screen
    return passCount;
}

void xrPassEnd(int pass)
{
    if (!inFrame || !frameState.shouldRender || pass < 0 || pass >= passCount) return;
    if (passesDone & (1u << pass)) return;     // (the last pass, copied early for the radial menu)
    if (pass == passCount - 1)
    {   // (stereoFrame: not in a flush outside the render task, whose GL state isn't the 2D one)
        permissionHintDrawn = permissionHint && stereoFrame && !menuOpen;
        if (permissionHintDrawn) xrMenuPermissionHintDraw(permissionHintRect);
        handsHintDrawn = xrCapsPolicy()->handsHint && !handsHintClosed && !gameIsRunning && !permissionHintDrawn &&
                         stereoFrame && eyeSceneDrawn && !menuOpen;
        if (handsHintDrawn)
        {
            if (!handsHintSince)
            {
                handsHintSince = SDL_GetTicks() | 1;
                handsHintDown = 1;      // (a click held already doesn't count)
                LOGI("hands hint shown");
            }
            xrMenuHandsHintDraw(handsHintRect);
        }
        updatePanel();
        updateCaptions();
    }
    copyFrameToSwapchain(pass, 0);
    passesDone |= 1u << pass;
}

void xrPassEndStereo(void)
{
    int w, h;
    if (!inFrame || !frameState.shouldRender || !stereoFrame) return;
    eyeRenderSize(&w, &h);
    copyFrameToSwapchain(0, 0);
    copyFrameToSwapchain(1, w);
    passesDone |= 3u;
}

// xrcaps' choice: opaque where offered, or if the runtime's modes couldn't be read.
static XrEnvironmentBlendMode blendMode(void)
{
    switch (xrCapsPolicy()->displayMode)
    {
        case XRDISPLAY_ADDITIVE:    return XR_ENVIRONMENT_BLEND_MODE_ADDITIVE;
        case XRDISPLAY_ALPHA_BLEND: return XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
        default:                    return XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    }
}

static void endFrame(void)
{
    XrCompositionLayerProjection projection = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView projViews[EYE_COUNT];
    XrCompositionLayerQuad quads[XR_MAX_PASSES];
    XrCompositionLayerSettingsFB quadSettings = {XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
    quadSettings.layerFlags = XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB |
                              XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB;
    const XrCompositionLayerBaseHeader *layers[3 + XR_MAX_PASSES + CAPTION_MAX];
    XrCompositionLayerQuad panelQuad, radialQuad;
    XrCompositionLayerQuad captionQuads[CAPTION_MAX];
    uint32_t layerCount = 0;

    // Bottom layer: the per-eye images, drawn by the eye passes (or the 4b-3 test pattern).
    int haveEyes = 0;
    if (stereoFrame)
    {   // nothing 3D drawn (menus, sensors manager, ...): the screen alone, in front
        haveEyes = (passesDone & 3u) == 3u && eyeSceneDrawn;
        setScreenLayout(haveEyes);
        if (haveEyes != hudShown) LOGI("HUD %s", haveEyes ? "on" : "off");
        hudShown = haveEyes;
    }
    else if (debugStereo && frameState.shouldRender && eyeViewsValid)
    {
        haveEyes = renderEyes();
    }
    if (haveEyes)
    {
        for (int eye = 0; eye < EYE_COUNT; eye++)
        {
            XrCompositionLayerProjectionView *pv = &projViews[eye];
            memset(pv, 0, sizeof(*pv));
            pv->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            pv->pose = eyeViewsSubmit[eye].pose;
            pv->fov = eyeViews[eye].fov;
            pv->subImage.swapchain = eyeTargets[eye].handle;
            int w = eyeTargets[eye].width, h = eyeTargets[eye].height;
            if (stereoFrame) eyeRenderSize(&w, &h);     // (the 4b-3 test pattern fills it all)
            pv->subImage.imageRect.extent.width = w;
            pv->subImage.imageRect.extent.height = h;
        }
        projection.space = localSpace;
        projection.viewCount = EYE_COUNT;
        projection.views = projViews;
        layers[layerCount++] = (const XrCompositionLayerBaseHeader *)&projection;
    }

    // On top: the virtual screen(s).
    for (int pass = stereoFrame ? EYE_COUNT : 0; pass < passCount; pass++)
    {
        if (!(passesDone & (1u << pass))) continue;
        XrCompositionLayerQuad *quad = &quads[layerCount];
        memset(quad, 0, sizeof(*quad));
        quad->type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        quad->space = localSpace;
        quad->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        if (haveLayerSettings) quad->next = &quadSettings;     // sharper text
        if (haveEyes)
        {   // the UI layer: transparent where the game drew nothing; its alpha is kept
            // premultiplied (rndBlendFunc), like the captions and the menus' panel cut from it
            quad->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        }
        quad->subImage.swapchain = passTarget(pass)->handle;
        quad->subImage.imageRect.extent.width = scWidth;
        quad->subImage.imageRect.extent.height = scHeight;
        quad->pose.orientation.w = 1.0f;
        quad->pose.position.y = screenY;
        quad->pose.position.z = -screenDistance;
        if (!debugTwoPasses)
        {
            quad->size.width = screenWidth;
            quad->size.height = screenHeight;
        }
        else
        {   // debug: passes side by side (input still maps to the single-screen area)
            quad->size.width = SCREEN_WIDTH_M * 0.65f;
            quad->size.height = SCREEN_HEIGHT_M * 0.65f;
            quad->pose.position.x = (pass == 0 ? -0.5f : 0.5f) * SCREEN_WIDTH_M * 0.7f;
        }
        layers[layerCount++] = (const XrCompositionLayerBaseHeader *)quad;
    }

    // Above the HUD: the captions, stacked below where the head looks, facing it.
    if (haveEyes && captionCount > 0 && (passesDone & (1u << EYE_COUNT)))
    {
        float mpp = metresPerPixel(captionFov);       // at the HUD's distance
        float cp = cosf(captionPitch);
        XrVector3f f = v3(-sinf(captionYaw) * cp, sinf(captionPitch), -cosf(captionYaw) * cp);
        XrVector3f r = v3normalize(v3cross(f, v3(0.0f, 1.0f, 0.0f)));
        XrVector3f u = v3cross(r, f);
        XrVector3f head = v3((eyeViews[0].pose.position.x + eyeViews[1].pose.position.x) * 0.5f,
                             (eyeViews[0].pose.position.y + eyeViews[1].pose.position.y) * 0.5f,
                             (eyeViews[0].pose.position.z + eyeViews[1].pose.position.z) * 0.5f);
        XrVector3f centre = v3scaleAdd(head, f, screenDistance);
        XrQuaternionf orientation = quatFromBasis(r, u, v3(-f.x, -f.y, -f.z));
        int total = captionStackPixels(), y = 0;
        for (int i = 0; i < captionCount; i++)
        {
            const int *cr = captionRect[i];
            int h = cr[3] - cr[1];
            XrCompositionLayerQuad *cq = &captionQuads[i];
            memset(cq, 0, sizeof(*cq));
            cq->type = XR_TYPE_COMPOSITION_LAYER_QUAD;
            cq->space = localSpace;
            cq->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            if (haveLayerSettings) cq->next = &quadSettings;
            cq->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;  // (premultiplied)
            cq->subImage.swapchain = panelTarget.handle;
            cq->subImage.imageRect.offset.x = cr[0];
            cq->subImage.imageRect.offset.y = scHeight - cr[3];     // GL: rows from the bottom
            cq->subImage.imageRect.extent.width = cr[2] - cr[0];
            cq->subImage.imageRect.extent.height = h;
            cq->pose.orientation = orientation;
            cq->pose.position = v3scaleAdd(centre, u, ((float)total * 0.5f - (float)y - (float)h * 0.5f) * mpp);
            cq->size.width = (cr[2] - cr[0]) * mpp;
            cq->size.height = h * mpp;
            layers[layerCount++] = (const XrCompositionLayerBaseHeader *)cq;
            y += h + CAPTION_GAP;
        }
    }

    // Topmost: the menus' panel.
    if (haveEyes && panelActive && (passesDone & (1u << EYE_COUNT)))
    {
        float cx = (panelRect[0] + panelRect[2]) * 0.5f - panelAnchorX;
        float cy = (panelRect[1] + panelRect[3]) * 0.5f - panelAnchorY;
        XrVector3f c = v3scaleAdd(panelAnchor, panelRight, cx * panelMetresPerPixel);
        c = v3scaleAdd(c, panelUp, -cy * panelMetresPerPixel);
        memset(&panelQuad, 0, sizeof(panelQuad));
        panelQuad.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        panelQuad.space = localSpace;
        panelQuad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        if (haveLayerSettings) panelQuad.next = &quadSettings;
        panelQuad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;  // (premultiplied)
        panelQuad.subImage.swapchain = panelTarget.handle;
        panelQuad.subImage.imageRect.offset.x = panelRect[0];
        panelQuad.subImage.imageRect.offset.y = scHeight - panelRect[3];   // GL: rows from the bottom
        panelQuad.subImage.imageRect.extent.width = panelRect[2] - panelRect[0];
        panelQuad.subImage.imageRect.extent.height = panelRect[3] - panelRect[1];
        panelQuad.pose.orientation = panelOrientation;
        panelQuad.pose.position = c;
        panelQuad.size.width = (panelRect[2] - panelRect[0]) * panelMetresPerPixel;
        panelQuad.size.height = (panelRect[3] - panelRect[1]) * panelMetresPerPixel;
        layers[layerCount++] = (const XrCompositionLayerBaseHeader *)&panelQuad;
    }

    // Above everything: the radial menu, at the modifier hand.
    if (haveEyes && radialDrawn && radialPlaced)
    {
        memset(&radialQuad, 0, sizeof(radialQuad));
        radialQuad.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        radialQuad.space = localSpace;
        radialQuad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        if (haveLayerSettings) radialQuad.next = &quadSettings;
        // (premultiplied alpha: rndBlendFunc, as on the UI layer)
        radialQuad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        radialQuad.subImage.swapchain = radialTarget.handle;
        radialQuad.subImage.imageRect.extent.width = XRR_SIZE;
        radialQuad.subImage.imageRect.extent.height = XRR_SIZE;
        radialQuad.pose.orientation = radialOrientation;
        radialQuad.pose.position = radialCentre;
        radialQuad.size.width = radialSizeM;
        radialQuad.size.height = radialSizeM;
        layers[layerCount++] = (const XrCompositionLayerBaseHeader *)&radialQuad;
    }

    XrFrameEndInfo fei = {XR_TYPE_FRAME_END_INFO};
    fei.displayTime = frameState.predictedDisplayTime;
    fei.environmentBlendMode = blendMode();
    fei.layerCount = layerCount;
    fei.layers = layers;
    XR_CHECK(pxrEndFrame(session, &fei));
    inFrame = 0;
}

int xrPresentFrame(int taskFrame)
{
    if (!xrActive) return 0;

    if (inFrame)
    {
        if (taskFrame)
        {   // end of rndRenderTask: the final pass is in the window framebuffer
            xrPassEnd(passCount - 1);
            endFrame();
        }
        return 1;               // a flush in the middle of a frame (e.g. rndClear) shows nothing
    }
    if (taskFrame)
    {
        return 1;               // the task's frame had no XR frame (session not running)
    }

    // A flush outside rndRenderTask (rndClear during loading etc.): present it as its own frame.
    xrFrameBegin();
    stereoFrame = 0;
    hudShown = 0;            // a loading screen etc.: just the screen
    passCount = 1;
    if (inFrame)
    {
        xrPassEnd(0);
        endFrame();
    }
    return 1;
}

void xrFrameFinish(void)
{
    if (inFrame) endFrame();
}

#endif
