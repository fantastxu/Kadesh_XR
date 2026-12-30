#ifndef ___XRCTLPAGE_H
#define ___XRCTLPAGE_H

/*=============================================================================
    xrctlpage: the options' read-only CONTROLLER page (S-2,
    Docs/controller-ui-plan.md 4.3 / 4.6), in place of the key binding page.

    The key binding screens (Front_end.fib "Keyboard", In_game_ESC_menu.fib
    "Keys") keep their frame, title, tabs and ACCEPT / CANCEL; xrfepatch.c
    turns their binding list into a user region drawn here and their two
    buttons under it into this page's tabs (CONTROLLERS / RADIAL MENU).

    Content, by role (pointer hand / modifier hand) in the current handedness
    (xrGlyphLeftHanded): page 0 = both controllers' mapping with our own
    controller drawings (xrglyph.c), the menu button with the left controller;
    page 1 = the radial menu: its main ring (xrradial.c's table) as a diagram,
    how to open / pick / go back / close, and the sub-rings' items.

    Built on every platform; only reachable when xrfepatch is on (XR build, or
    HW_XR_FEPATCH on the Mac). The XR menu's CONTROLS page (S-4, xrmenu.c) draws
    the pages too, one under the other, through xrCtlPageDrawArea.
=============================================================================*/

#include "FEFlow.h"

#define XRCTL_REGION_NAME "XR_ControllerPage"

// XRCTL_PAGE_HANDS (H5): both bare hands' mapping, read from the hand binding table (xrhands.c,
// <data>/xr-hands.cfg) so it never goes stale, the system menu gesture and the radial menu by hand.
enum { XRCTL_PAGE_CONTROLLERS, XRCTL_PAGE_RADIAL, XRCTL_PAGE_HANDS, XRCTL_PAGE_COUNT };

// the page to open first: what the player uses now, hands or controllers (always HANDS without controllers)
int xrCtlPageFirst(void);

// the page shown now (the options' first tab toggles CONTROLLERS / HANDS; on a device without tracked
// controllers, xrcaps.h, it is always HANDS). Microgesture rows are left out where there are none.
int xrCtlPageCurrent(void);

// register the region's draw callback with the front end (once; before its screen starts)
void xrCtlPageRegister(void);

// show a page (redraws the region if its screen is up)
void xrCtlPageShow(int page);

// Draw a page into x, y, w, h of the current 2D frame (the front end's region, or the XR
// menu's CONTROLS page, xrmenu.c); in the current handedness. Returns the height the page
// used, which may differ from h; xrCtlPageHeight gives it as last drawn (an estimate before).
sdword xrCtlPageDrawArea(int page, sdword x, sdword y, sdword w, sdword h);
sdword xrCtlPageHeight(int page);

// The basic gestures, for the first start on a device without controllers (xr.c says when): drawn at
// the top of the current 2D frame. rect: the window pixels it covers, x0, y0, x1, y1 (y down).
void xrCtlHandsHintDraw(int rect[4]);
// Mac preview of it over every screen: HW_XR_HANDS_HINT=1 (never in the XR build).
bool32 xrCtlHandsHintPreview(void);

#endif
