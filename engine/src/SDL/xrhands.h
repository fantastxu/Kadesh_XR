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
} XrHandsOutput;

// The data source should read the hands this frame (a hand is bare, or the test runs).
int xrHandsWanted(void);
// Once per focused frame, after the source handed over its frame (xrHandsFrame). pointerHand:
// 0 left, 1 right. Everything off for a hand that is not bare, not tracked, or while the
// hand recognition test (debug.hw.handtest) runs.
void xrHandsUpdate(int pointerHand, XrHandsOutput *out);
// Every gesture held now counts only after it was released (focus lost, handedness switched,
// XR menu, ...). why: for the log.
void xrHandsMaskHeld(const char *why);
// Logcat line describing the hands' state (for debug.hw.xrcmd state etc.).
const char *xrHandsDeviceName(int device);

#endif

#endif
