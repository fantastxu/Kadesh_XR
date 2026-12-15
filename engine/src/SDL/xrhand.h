#ifndef ___XRHAND_H
#define ___XRHAND_H

#ifdef HW_ENABLE_XR

/*-----------------------------------------------------------------------------
    Hand tracking recognition test (step H0 of Docs/hand-gesture-design.md).
    Switch debug.hw.handtest: 0 off, 1 live readout, 2 guided test. Hand input
    never drives the game here; it is only measured, shown and logged.
-----------------------------------------------------------------------------*/

// Game side (render.c, xrmenu.c): no OpenXR types.
int xrHandTestMode(void);                       // debug.hw.handtest (0 when hand tracking is unavailable)
enum { XRHAND_LINE_TEXT, XRHAND_LINE_TITLE, XRHAND_LINE_PROMPT, XRHAND_LINE_DIM, XRHAND_LINE_WARN };
int xrHandTestLineCount(void);
const char *xrHandTestLine(int i, int *kind);   // kind: XRHAND_LINE_*
void xrHandTestDraw(void);                      // xrmenu.c: the readout on the HUD, in the full pass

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
// Each focused frame before xrSyncActions: re-reads the switches; non-zero = sync the hand set too
// and call xrHandUpdate after the sync.
int xrHandFrameStart(void);
void xrHandUpdate(XrTime time);
#endif

#endif

#endif
