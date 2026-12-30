#ifndef ___XRCAPS_H
#define ___XRCAPS_H

/*=============================================================================
    xrcaps: what the XR device can do (AU-0.1, Docs/xr-device-caps-design.md).

    Facts are what the platform reports: each platform's own code fills them
    (OpenXR: xr.c and xrhand_openxr.c), any time, as they become known. Policy
    is what the game does about them: derived here by one pure function, read by
    everybody else. The game never asks which device it runs on; systemName is
    for the log only. "Unknown" is a value of its own and never read as "yes".

    Built on every platform. No OpenXR, Android or GL types here. Game thread only.

    Debug override: debug.hw.xrcaps (Android property, re-read twice a second)
    or HW_XR_CAPS (environment, read once), "key=value,...". An override
    replaces the reported fact, so the real policy runs. Keys: micro, menu,
    joints, perm, controllers (both of its facts) (1 yes, 0 no, -1 unknown), fov
    (vertical degrees).
=============================================================================*/

#define XRCAPS_UI_FOV_DEG 60.0f         // the HUD's vertical angle where the view is wide enough

typedef enum { XRCAP_UNKNOWN = -1, XRCAP_NO = 0, XRCAP_YES = 1 } XrCap;
typedef enum { XRDISPLAY_UNKNOWN, XRDISPLAY_OPAQUE, XRDISPLAY_ADDITIVE, XRDISPLAY_ALPHA_BLEND,
               XRDISPLAY_COUNT } XrDisplayMode;

typedef struct
{
    char  systemName[128];          // for the log only
    // display
    unsigned displayModes;          // bit (1 << XrDisplayMode) per mode the platform offers; 0 = not known
    float fovTan[2][4];             // per eye: left, right, down, up tangents (left, down negative); 0 = not known yet
    int   eyeWidth, eyeHeight;      // recommended size; 0 = not known yet
    // input
    XrCap handJoints;               // the 26 joints of xrhandsrc.h
    XrCap handPermission;           // the player allowed hand tracking (unknown: the platform doesn't ask)
    XrCap microgestures;            // thumb tap / swipe events
    XrCap systemMenuGesture;        // the platform reports its menu gesture to us
    XrCap trackedControllers;       // 6DoF controllers can be bound (a runtime may accept that without having any)
    XrCap controllerHardware;       // the platform lists such controllers among its inputs (unknown: it doesn't say)
} XrCapsFacts;

enum { XRHANDBIND_NO_MICRO, XRHANDBIND_MICRO };

typedef struct
{
    XrDisplayMode displayMode;      // what to submit
    float uiFovDeg;                 // vertical HUD angle that fits the view: XRCAPS_UI_FOV_DEG, or less in a narrow view
    float viewDownDeg, viewUpDeg;   // the view below / above straight ahead (the smaller eye's); 0 = not known yet
    int   handBindings;             // XRHANDBIND_* (logged only: xrhands.c asks the source, an override must not touch the player's file)
    int   menuGestureFromJoints;    // recognize the menu gesture ourselves (logged only until AU-4)
    int   handPermissionHint;       // tell a player without controllers to allow hand tracking
    int   handsOnly;                // known to have no tracked controllers: menus and help don't mention them
    int   showControllerHelp;       // help pages: the controllers' page
    int   showMicroHelp;            // help pages: thumb taps and swipes
    int   controllersAndHands;      // both can be used: the tutorial says so
    int   handsHint;                // a first start explains the basic gestures (once hand tracking may be used)
} XrCapsPolicy;

// The facts as reported so far (without overrides). To report: copy, change, xrCapsSetFacts.
const XrCapsFacts *xrCapsFacts(void);
// A change derives the policy again, bumps the version and logs both.
void xrCapsSetFacts(const XrCapsFacts *facts);
const XrCapsPolicy *xrCapsPolicy(void);
// Changes with every change of facts or override: users that cache something compare it.
int xrCapsVersion(void);
// Once per frame: follows the debug override.
void xrCapsFrame(void);

// Everything unknown.
void xrCapsFactsInit(XrCapsFacts *facts);
// Pure: the policy for these facts.
void xrCapsDerive(const XrCapsFacts *facts, XrCapsPolicy *out);
// Pure: the angle the captions are laid out for: what fits, or the debug switch's (debugDeg > 0).
float xrCapsCaptionFov(const XrCapsPolicy *p, float debugDeg);
// Pure: the HUD's angle. large: XRCAPS_UI_FOV_DEG even if the view is narrower.
float xrCapsHudFov(const XrCapsPolicy *p, int large, float debugDeg);
// Pure: height of a screen this far away: the standard one, or as much as fovDeg takes.
float xrCapsScreenHeight(float fovDeg, float distance, float standardHeight);
// Pure: how far below the line of sight a caption stack's centre goes (halfDeg: half its height).
// standardDeg, but in a narrow view its lower edge stays inside, clear of the view's edge.
float xrCapsCaptionDown(const XrCapsPolicy *p, float standardDeg, float halfDeg);
// Pure: the stack's elevation against the line of sight (up positive) as it lags behind the head:
// in a narrow view kept inside it.
float xrCapsCaptionKeep(const XrCapsPolicy *p, float offsetDeg, float halfDeg);
// Pure: whether the help opens on the hands' page. bareHand: a hand without a controller is in use now.
int xrCapsHelpHandsFirst(const XrCapsPolicy *p, int bareHand);
// Put an override ("micro=0,menu=0,fov=40") into facts. Returns how many items it didn't understand.
int xrCapsOverride(const char *spec, XrCapsFacts *facts);

#endif
