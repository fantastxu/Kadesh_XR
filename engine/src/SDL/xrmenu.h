#ifndef ___XRMENU_H
#define ___XRMENU_H

#ifdef HW_ENABLE_XR

// XR settings menu (long-press the controller menu button), drawn with the game's 2D
// primitives on the virtual screen. State lives in xr.c; this file does layout and drawing.

#define XRMENU_HIT_NONE  (-1)
#define XRMENU_HIT_CLOSE (-2)

void xrMenuDraw(void);                  // full render pass, before the mouse cursor
int xrMenuHitTest(int x, int y);        // window pixels -> preset index, XRMENU_HIT_CLOSE or _NONE

// From xr.c
int xrMenuIsOpen(void);
int xrScalePresetCount(void);
int xrScalePresetCurrent(void);
const char *xrScalePresetName(int i);
const char *xrScalePresetDescription(int i);

#endif

#endif
