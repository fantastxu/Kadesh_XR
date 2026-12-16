#ifndef ___XRHAND_H
#define ___XRHAND_H

#ifdef HW_ENABLE_XR

/*-----------------------------------------------------------------------------
    Hand tracking recognition test (step H0 of Docs/hand-gesture-design.md).
    Switch debug.hw.handtest: 0 off, 1 live readout, 2 guided round 1 (basic
    shapes), 3 guided round 2 (quick gestures, drags, microgestures). Hand input
    never drives the game here; it is only measured, shown and logged.
    xrhand.c: switches, step runner, features, statistics, output, display (neutral);
    xrhand_openxr.c: the OpenXR data source (xrhandsrc.h).
-----------------------------------------------------------------------------*/

// Game side (render.c, xrmenu.c, xr.c): no OpenXR types.
int xrHandTestMode(void);                       // debug.hw.handtest (0 when hand tracking is unavailable)
enum { XRHAND_LINE_TEXT, XRHAND_LINE_TITLE, XRHAND_LINE_PROMPT, XRHAND_LINE_DIM, XRHAND_LINE_WARN,
       XRHAND_LINE_BIG };
int xrHandTestLineCount(void);
const char *xrHandTestLine(int i, int *kind);   // kind: XRHAND_LINE_*
const char *xrHandTestCardPath(void);           // the current step's card image (PNG) or NULL
enum { XRHAND_BAR_NONE, XRHAND_BAR_PREP, XRHAND_BAR_REC, XRHAND_BAR_RESULT };
int xrHandTestBar(float *remaining);            // XRHAND_BAR_*: a countdown bar, remaining 1..0
void xrHandTestDraw(void);                      // xrmenu.c: card and readout on the HUD, in the full pass

// The guided test steers with the controllers (xr.c): while this returns 1 the game gets no
// controller input and xr.c reports presses here instead.
int xrHandTestTakesControllers(void);
void xrHandTestControl(int next, int back);     // a new press: trigger/A/X = next, B/Y = back

// OpenXR side (xr.c), only where openxr.h is included.
#ifdef XR_CURRENT_API_VERSION
// At instance creation: logs the runtime's extension list and appends the hand extensions it
// offers to names[*count] (up to max). Returns the new count.
int xrHandPickExtensions(const XrExtensionProperties *props, uint32_t n, const char **names, int count, int max);
// Before xrAttachSessionActionSets: loads the entry points, creates the hand action set with
// suggested bindings for /interaction_profiles/ext/hand_interaction_ext. Returns the set to attach
// alongside the controller set, or XR_NULL_HANDLE.
XrActionSet xrHandSetup(PFN_xrGetInstanceProcAddr gpa, XrInstance instance, XrSystemId systemId,
                        XrSession session, XrSpace localSpace, const XrPath handPaths[2]);
// XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED: log each hand's profile.
void xrHandProfileChanged(void);
// Each focused frame before xrSyncActions: re-reads the switches; non-zero = the test is on.
// (xr.c syncs the hand set every frame: bare hands are game input too, xrhands.c.)
int xrHandFrameStart(void);
// After the sync, while the test is on or a hand is bare (xrHandsWanted): reads the hands and
// hands the frame to the test (htFrame, test on only) and the game (xrHandsFrame).
void xrHandUpdate(XrTime time);
#endif

#endif

#endif
