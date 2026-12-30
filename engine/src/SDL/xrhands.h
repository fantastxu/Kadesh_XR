#ifndef ___XRHANDS_H
#define ___XRHANDS_H

#ifdef HW_ENABLE_XR

/*=============================================================================
    Game input from bare hands (Docs/hand-gesture-design.md, step H1 on).

    hand data (xrhandsrc.h, one HtFrame per frame)
      -> recognizers (fixed code, per physical hand: index / middle pinch ...)
      -> named role-based inputs ("pointer.index.hold", "modifier.index.tap", ...)
      -> binding table (<data>/xr-hands.cfg, re-read when it changes)
      -> actions: held keys and mouse buttons (returned to xr.c), xrcmd commands.

    Per hand, the device that serves it follows the runtime's current input
    profile (a controller in that hand or the bare hand); xr.c keeps the
    controller mapping for a hand with a controller and takes this module's
    output for a bare hand. No OpenXR types here.
=============================================================================*/

#include "xrcmd.h"
#include "xrhandsrc.h"

enum { XRHANDS_CONTROLLER, XRHANDS_HANDS };

#define XRHANDS_MAX_CMDS 8

typedef struct
{
    int device[2];                  // per physical hand (0 left, 1 right): XRHANDS_*
    int tracked[2];                 // bare hand: joints tracked (palm location valid)
    int aimValid[2];                // bare hand: its ray is usable (tracked, not in a system gesture)
    HtPose aim[2];                  // bare hand: the ray, LOCAL space (steadied while a pinch closes)
    int buttonLeft, buttonRight;    // mouse buttons held by bindings
    unsigned char key[XRK_COUNT];   // keys held by bindings
    int cmdCount;                   // commands fired this frame (bindings with cmd:)
    XrCmd cmd[XRHANDS_MAX_CMDS];
    const char *cmdFrom[XRHANDS_MAX_CMDS];  // the input that fired it ("pointer.micro.tap"), for the log
    int cmdTap[XRHANDS_MAX_CMDS];   // 1: a tap input (microgesture or quick pinch): feedback sound in xr.c
    int menu;                       // system menu gesture (left palm facing the head + pinch): held
                                    // (the runtime's bit, or the pinch that raised it still closed, H5)
    // The command disc on the modifier palm (H5, modifier.palm_up = disc:commands)
    int palmOpen;                   // this frame: the palm was turned up and held palm_up_ms: open it
    int palmClose;                  // this frame: the (tracked) palm turned down again: close it
    int palmValid[2];               // per physical hand: palm position tracked this frame
    HtVec3 palm[2];                 // ... LOCAL space
    int tipValid[2];                // per physical hand: index fingertip tracked (poking the disc)
    HtVec3 tip[2];
    // The fist (H3, H4; Docs/hand-gesture-design.md section 15)
    int grabbing[2];                // per physical hand: its fist or pinch grabs the world (camera:grab);
                                    // its ray is frozen (aim[] holds the pose at the grab's start)
    float orbitYaw, orbitPitch;     // camera:grab this frame: the hand's angle change around the head
                                    // (radians; yaw left positive, pitch up positive)
    float zoomLog;                  // camera:zoom this frame: ln(camera distance multiplier), < 0 closer
    int zooming;                    // camera:zoom is active
    // modifier disc (disc:modifiers)
    int discShown;                  // the disc is drawn (fading in or out included)
    float discAlpha;                // 0..1
    HtVec3 discCentre, discRight, discUp, discNormal;   // LOCAL space; normal towards the head
    float discRadiusM;              // selection distance (disc_drag_cm)
    float discHandX, discHandY;     // the fist's offset from the centre in the disc plane, metres
    int discSector;                 // the locked sector (clockwise from up), -1 none yet
    const char *discLabel[8];       // per sector: what it does ("ATTACK"), NULL unbound
    const char *discKeys[8];        // per sector: its keys ("CTRL+SHIFT")
    const char *label;              // label next to the cursor: active held modifier ("ATTACK", "SHIFT"), NULL none
    unsigned sounds;                // XRHANDS_SOUND_* this frame
} XrHandsOutput;

enum { XRHANDS_SOUND_START = 1, XRHANDS_SOUND_END = 2, XRHANDS_SOUND_PICK = 4 };

// The data source should read the hands this frame (a hand is bare, or the test runs).
int xrHandsWanted(void);
// Once per focused frame, after the source handed over its frame (xrHandsFrame). pointerHand:
// 0 left, 1 right. Everything off for a hand that is not bare, not tracked, or while the
// hand recognition test (debug.hw.handtest) runs.
// moveMode: the game is asking for a move destination (Shift is the height there).
// fistAllowed: a fist or pinch may start a drag, zoom or the modifier disc now (no XR menu, no radial menu);
// one already going on continues.
void xrHandsUpdate(int pointerHand, int fistAllowed, int moveMode, XrHandsOutput *out);
// For the help (xrhelp.h): what serves a hand, XRHELP_DEVICE_* (device[] says controller for a hand
// the runtime names no profile for); whether the table without microgestures is the default one;
// whether the bindings in use differ from the default table (other thresholds don't count).
int xrHandsHelpDevice(int hand);
int xrHandsNoMicro(void);
int xrHandsBindingsChanged(void);
// Every gesture held now counts only after it was released (focus lost, handedness switched,
// XR menu, ...). why: for the log.
void xrHandsMaskHeld(const char *why);
// Logcat line describing the hands' state (for debug.hw.xrcmd state etc.).
const char *xrHandsDeviceName(int device);

#endif

// Help text from the live binding table (the options' CONTROLLER page, xrctlpage.c): row i of a
// role's (0 pointer, 1 modifier) bindings as "what the hand does" and "what it does in the game",
// upper case, no parentheses. Returns 0 past the last row. Built on every platform (without
// HW_ENABLE_XR: the default bindings).
int xrHandsHelpRow(int role, int i, char *part, int partSize, char *action, int actionSize);

#ifdef HW_ENABLE_XR

#endif

#endif
