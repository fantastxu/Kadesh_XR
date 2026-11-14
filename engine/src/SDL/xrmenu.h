#ifndef ___XRMENU_H
#define ___XRMENU_H

#ifdef HW_ENABLE_XR

// XR settings menu (long-press the controller menu button), drawn with the game's 2D
// primitives on the virtual screen. Items and state live in xr.c; this file does layout,
// drawing and hit testing.

#define XRMENU_HIT_NONE  (-1)
#define XRMENU_HIT_CLOSE (-2)

typedef struct
{
    const char *name;
    const char *description;    // NULL for headers
    int header;                 // a section title, not clickable
    int selected;               // the current choice in its section
} XrMenuItem;

void xrMenuDraw(void);                  // full render pass, before the mouse cursor
int xrMenuHitTest(int x, int y);        // item index, XRMENU_HIT_CLOSE or XRMENU_HIT_NONE

// From xr.c
int xrMenuIsOpen(void);
int xrMenuItemCount(void);
void xrMenuItemGet(int i, XrMenuItem *item);
float xrFramesPerSecond(void);

#endif

#endif
