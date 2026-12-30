#ifndef ___XRMENU_H
#define ___XRMENU_H

#ifdef HW_ENABLE_XR

// XR settings menu (long-press the controller menu button), drawn with the game's 2D
// primitives on the virtual screen. Items, pages (main, CONTROLS, CHEATS) and state live in xr.c; this
// file does layout, drawing and hit testing.

#define XRMENU_HIT_NONE  (-1)
#define XRMENU_HIT_CLOSE (-2)

typedef struct
{
    const char *name;
    const char *description;    // NULL for headers
    int header;                 // a section title, not clickable
    int selected;               // the current choice in its section (or a toggle that is on)
    int disabled;               // shown greyed out, not clickable
    int content;                // XRMENU_CONTENT_*: drawn panel content (no name), not clickable
} XrMenuItem;

// Panel content items: the controller page's pages (xrctlpage.c), live in the current handedness.
enum { XRMENU_CONTENT_NONE, XRMENU_CONTENT_CONTROLLERS, XRMENU_CONTENT_RADIAL, XRMENU_CONTENT_HANDS };

void xrMenuDraw(void);                  // full render pass, before the mouse cursor
int xrMenuHitTest(int x, int y);        // item index, XRMENU_HIT_CLOSE or XRMENU_HIT_NONE
int xrMenuBoundsGet(int r[4]);          // the open menu's panel as last drawn: x0, y0, x1, y1

// From xr.c
int xrMenuIsOpen(void);
int xrMenuItemCount(void);
void xrMenuItemGet(int i, XrMenuItem *item);
const char *xrMenuTitle(void);          // of the page shown
const char *xrMenuCloseLabel(void);     // CLOSE, or BACK on a sub-page
const char *xrMenuHint(void);
float xrFramesPerSecond(void);

// A hint that hand tracking isn't allowed (xr.c: Android XR, no controller in use), drawn over the
// finished final pass. rect: the window pixels it covers, x0, y0, x1, y1 (y down).
void xrMenuPermissionHintDraw(int rect[4]);
// The same for the first start's gestures hint (xr.c; its content: xrctlpage.c).
void xrMenuHandsHintDraw(int rect[4]);

#endif

#endif
