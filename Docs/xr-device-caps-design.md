# XR device capability module (`xrcaps`)

> Version: 2026-12-28 · Status: **first version implemented 2026-12-28 (`eb7be2b6`), checked on Quest 3** · Built in AU-0 of `aura-port-plan.md`, for Quest and Aura; shaped so Pico, PC VR and Apple Vision Pro (AVP) can fill it later.

## 1. Purpose

One place that answers "what can this device do", so game and UI code never ask "which device is this". Today those answers are constants or assumptions spread over `xr.c`, `xrhand_openxr.c` and the scripts: blend mode `OPAQUE`, a 60 deg HUD, Touch controllers present, microgestures present.

**Rules**
1. No OpenXR, Android, GL, Metal or ARKit types in `xrcaps.h`. AVP has no OpenXR.
2. A device name is stored for logs only. Behaviour never branches on it.
3. **Facts** (what the platform reports) are kept apart from **policy** (what we do about it). Policy is one pure function, testable on the Mac without a headset.
4. "Unknown" is a value of its own; it is never read as "yes".
5. Only fields with a user in the code are added. The AVP column below checks that the shape fits; it is not a list to implement now.

## 2. Parts

```
 platform source (one per platform)          shared, platform-neutral
 ----------------------------------          ------------------------
 xr.c + xrhand_openxr.c  (OpenXR) --+
                                    +--> XrCapsFacts --> xrCapsDerive() --> XrCapsPolicy --> xr.c, xrhands.c, xrmenu.c,
 visionOS source  (later)         --+                        ^                              xrctlpage.c, Tutor.c, ...
                                                       player settings
```

- `engine/src/SDL/xrcaps.h/.c`: types, storage, `xrCapsDerive`, logging, debug overrides. Built on every platform, like `xrcmd.c`.
- Each platform fills `XrCapsFacts`. For OpenXR this stays in the existing files; no new abstraction over the OpenXR calls themselves.

## 3. Facts and policy (first version)

As implemented, `xrcaps.h` differs from the sketch below: `dimming`, `requestDimming` and the settings argument of `xrCapsDerive` wait for AU-2; added are the fact `controllerHardware` (the platform lists tracked controllers among its inputs; a runtime may accept controller bindings without having any), the policies `handPermissionHint`, `handsOnly`, `handsHint` and `controllersAndHands`, and `xrCapsFrame()` (follows the debug override).

```c
typedef enum { XRCAP_UNKNOWN = -1, XRCAP_NO = 0, XRCAP_YES = 1 } XrCap;
typedef enum { XRDISPLAY_UNKNOWN, XRDISPLAY_OPAQUE, XRDISPLAY_ADDITIVE, XRDISPLAY_ALPHA_BLEND } XrDisplayMode;

typedef struct {
    char  systemName[128];          // logs only
    // display
    unsigned displayModes;          // bit per XrDisplayMode the platform offers
    XrCap dimming;                  // the app can ask for a darker view of the room
    float fovTan[2][4];             // per eye: left, right, down, up tangents; 0 = not known yet
    int   eyeWidth, eyeHeight;      // recommended size
    // input
    XrCap handJoints;               // 26 joints (or a full set converted to them)
    XrCap handPermission;           // the player allowed hand tracking
    XrCap microgestures;            // thumb tap / swipe events
    XrCap systemMenuGesture;        // the platform reports its menu gesture to us
    XrCap trackedControllers;       // 6DoF controllers can be bound
} XrCapsFacts;

typedef struct {
    XrDisplayMode displayMode;      // what to submit
    int   requestDimming;
    float uiFovDeg;                 // vertical HUD angle
    int   handBindings;             // XRHANDBIND_MICRO or XRHANDBIND_NO_MICRO
    int   menuGestureFromJoints;
    int   showControllerHelp, showMicroHelp;
} XrCapsPolicy;

void xrCapsSetFacts(const XrCapsFacts *facts);   // any time; changes re-derive and bump the version
const XrCapsPolicy *xrCapsPolicy(void);
int  xrCapsVersion(void);                        // users that cache something compare this
void xrCapsDerive(const XrCapsFacts *facts, const XrCapsSettings *settings, XrCapsPolicy *out);  // pure
```

Facts arrive at different times: extensions at instance creation, blend modes and sizes with the system, FOV with the first located frame, the hand permission whenever the player answers. Therefore they can be set repeatedly and users look at the version instead of caching at startup.

Policy rules, first version:

| Policy | Rule |
|---|---|
| `displayMode` | OPAQUE if offered, else ADDITIVE, else the platform's first |
| `requestDimming` | dimming == YES, displayMode == ADDITIVE, player setting not CLEAR (used from AU-2) |
| `uiFovDeg` | 60 deg, or less if the known FOV can't show it (the fit is switched on in AU-3; until then 60) |
| `handBindings` | MICRO only when microgestures == YES (second table comes in AU-4) |
| `menuGestureFromJoints` | systemMenuGesture != YES and handJoints == YES (AU-4) |
| help flags | follow trackedControllers and controllerHardware / microgestures |

Pinch strength is not a capability: whether a finger's value really moves is only seen while running, so that check stays in `xrhands.c`.

## 4. How the platforms would fill it

| Fact | Quest 3 | Aura | Pico (expected) | AVP (expected) |
|---|---|---|---|---|
| Source | OpenXR | OpenXR | OpenXR | ARKit, Compositor Services, Game Controller |
| Display | OPAQUE | ADDITIVE expected | OPAQUE | OPAQUE (full immersion) |
| Dimming | no | extension exists; device unknown | no | not needed |
| FOV, size | `xrLocateViews` | same | same | from the Compositor Services drawable |
| Hand joints | yes | yes | to check | ARKit, converted to our 26-joint order in `xrhandsrc.h` |
| Hand permission | not asked by us today | Android run-time request | to check | ARKit authorization request |
| Microgestures | yes | no | assume no | assume no |
| System menu gesture | yes | not guaranteed | to check | assume no |
| Tracked controllers | Touch | none documented | yes, own binding profile | PS VR2 Sense since visionOS 26 |

Everything in the Pico and AVP columns must be checked when that port starts.

## 5. What AVP needs beyond this module

`xrcaps` does not make an AVP build possible. It only avoids building OpenXR or Android assumptions into shared code. AVP also needs:

1. 3B stage E (our own GL state layer), then a Metal backend for the render layer.
2. A visionOS app shell (SwiftUI `ImmersiveSpace` with a compositor layer) and its frame loop in place of `xrWaitFrame` / `xrEndFrame`.
3. A hand source for `xrhandsrc.h` from ARKit; gestures, menus and commands are shared.
4. `xr.c` split into frame loop / session (per platform) and pointer, HUD layout and menus (shared). To be done with the second non-Android platform, when there is something to test the split against.

**Guard until then**: new shared code (`xrcaps`, `xrhands`, `xrmenu`, `xrradial`, HUD layout) includes no OpenXR or Android headers; code for one platform goes into `xr.c`, `xrhand_openxr.c`, `android_glue.c` or Java. Matrices and FOV are passed as tangents, not as GL projection matrices, because Metal's depth range differs.

## 6. Tests and debugging

- `scripts/test-xrcaps.sh`: compiles `xrcaps.c` alone on the Mac and checks `xrCapsDerive` for made-up Quest 3, Aura, "all unknown" and AVP-like facts.
- Log line `xrcaps: ...` with all facts and the policy, at every change.
- Override for testing on Quest what the Aura will do: `debug.hw.xrcaps` (`HW_XR_CAPS`), e.g. `micro=0,menu=0,fov=40`. Overrides replace facts, so the real policy code runs.

## 7. Sources

- OpenXR side: see `aura-port-plan.md` section 9
- Compositor Services: https://developer.apple.com/documentation/compositorservices ; Metal and ARKit in an immersive app: https://developer.apple.com/videos/play/wwdc2024/10092/
- Spatial controllers on visionOS: https://developer.apple.com/videos/play/wwdc2025/289/
