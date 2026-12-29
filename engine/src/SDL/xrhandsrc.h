#ifndef ___XRHANDSRC_H
#define ___XRHANDSRC_H

/*-----------------------------------------------------------------------------
    Hand data source, platform-neutral. Shared by the hand recognition test
    (xrhand.c, H0) and the game's hand input (xrhands.c, H1 on).

    The test (step runner, features, statistics, CSV, display, cards and voice)
    and the game's recognizers only see these types. A data source fills one HtFrame per frame:
    xrhand_openxr.c for OpenXR (XR_EXT_hand_tracking joints, plus Meta's
    XR_FB_hand_tracking_aim / XR_EXT_hand_interaction / microgestures where
    offered). Another headset (another OpenXR runtime, ARKit on visionOS)
    replaces only that file: fill what it has, leave the rest at "not available".

    Conventions (those of XR_EXT_hand_tracking, which a source converts to):
    - positions in metres in a world space fixed at app start, +Y up;
    - the 26 joints in XR_EXT_hand_tracking order (HT_J_*);
    - the palm joint's +Y points out of the back of the hand (the palm faces -Y),
      its -Z towards the fingertips.
-----------------------------------------------------------------------------*/

typedef struct { float x, y, z; } HtVec3;
typedef struct { float x, y, z, w; } HtQuat;
typedef struct { HtVec3 p; HtQuat q; } HtPose;

enum {
    HT_J_PALM, HT_J_WRIST,
    HT_J_THUMB_METACARPAL, HT_J_THUMB_PROXIMAL, HT_J_THUMB_DISTAL, HT_J_THUMB_TIP,
    HT_J_INDEX_METACARPAL, HT_J_INDEX_PROXIMAL, HT_J_INDEX_INTERMEDIATE, HT_J_INDEX_DISTAL, HT_J_INDEX_TIP,
    HT_J_MIDDLE_METACARPAL, HT_J_MIDDLE_PROXIMAL, HT_J_MIDDLE_INTERMEDIATE, HT_J_MIDDLE_DISTAL, HT_J_MIDDLE_TIP,
    HT_J_RING_METACARPAL, HT_J_RING_PROXIMAL, HT_J_RING_INTERMEDIATE, HT_J_RING_DISTAL, HT_J_RING_TIP,
    HT_J_LITTLE_METACARPAL, HT_J_LITTLE_PROXIMAL, HT_J_LITTLE_INTERMEDIATE, HT_J_LITTLE_DISTAL, HT_J_LITTLE_TIP,
    HT_JOINT_COUNT
};

// System gesture flags (a source sets what its runtime reports).
#define HT_SYS_INDEX_PINCH   0x01u      // the runtime's own index pinch decision
#define HT_SYS_MIDDLE_PINCH  0x02u
#define HT_SYS_MENU_PRESSED  0x04u      // system menu gesture (palm facing head + pinch, left hand)
#define HT_SYS_SYSTEM_GESTURE 0x08u     // the system gesture is in progress
#define HT_SYS_AIM_VALID     0x10u      // aimPose is usable (as the runtime says; see the source)

enum { HT_MICRO_TAP, HT_MICRO_SWIPE_LEFT, HT_MICRO_SWIPE_RIGHT, HT_MICRO_SWIPE_FORWARD, HT_MICRO_SWIPE_BACK,
       HT_MICRO_COUNT };

typedef struct
{
    int active;                 // the source reports this hand at all
    int tracked;                // joints usable this frame (palm position and orientation valid)
    unsigned nativeJointFlags;  // diagnostic: the source's own palm joint flags
    unsigned nativeStatus;      // diagnostic: the source's own status bits (Meta: aim status)
    unsigned jointTracked;      // diagnostic: bit per HT_J_*, position tracked (not only valid/inferred)
    HtPose joint[HT_JOINT_COUNT];
    float radius[HT_JOINT_COUNT];
    unsigned sys;               // HT_SYS_*
    HtPose aimPose;             // system pointer ray, if any
    int extAimValid;            // the hand interaction profile's aim pose (fallback ray) is located
    HtPose extAimPose;
    float pinch[4];             // system pinch strengths index/middle/ring/little, 0..1
    int haveProfile;            // the runtime's hand interaction profile values below are active
    float profPinch, profGrasp, profAim;
    int ready[3];               // profile pinch / grasp / aim_activate "ready" flags
    int micro;                  // HT_MICRO_* fired this frame, -1 none (the last one if several)
    unsigned microMask;         // bit per HT_MICRO_* fired this frame (none lost if two come in one sync)
} HtHand;

typedef struct
{
    int headValid;
    HtPose head;                // in the same world space as the hands
    HtHand hand[2];             // 0 left, 1 right
} HtFrame;

// Implemented by the data source.
int htSourceAvailable(void);                    // the system can track hands at all
int htSourceStart(void);                        // create trackers (first use); 1 ok
// The player's permission for hand tracking: 1 granted, 0 not granted, -1 this device doesn't ask for
// it. When it turns to granted, trackers created or tried before that are made anew.
void htSourcePermission(int state);
const char *htSourceName(void);                 // e.g. "openxr"
const char *htSourceInfo(void);                 // one line for the summary header (extensions etc.)
const char *htSourceProfile(int hand);          // current input profile of a hand ("none" if unknown)
int htSourceHasMicro(void);                     // microgestures are reported
// The runtime offers microgestures at all: 1 yes, 0 no, -1 not known yet (no XR instance). Real
// device facts only (no debug override): it chooses the default bindings written to the player's file.
int htSourceMicroOffered(void);

// Hands or controllers: the runtime's current input profile per hand changes when the player
// puts a controller down or picks it up. ms = SDL ticks of the last change of that hand.
unsigned htSourceProfileChangeTicks(int hand);
// Simultaneous hands and controllers (Meta: one hand tracked while the other holds a controller).
// on: request; returns the state now: 1 on, 0 off, -1 the runtime doesn't offer it.
int htSourceSimultaneous(int on);
// The state now without a request: 1 on, 0 off, -1 not offered (or a request failed).
int htSourceSimultaneousState(void);

// Implemented by xrhand.c (the test, only while debug.hw.handtest is on) and xrhands.c (the
// game, always): the source hands over each frame (after reading it).
void htFrame(const HtFrame *frame);
void xrHandsFrame(const HtFrame *frame);

#endif
