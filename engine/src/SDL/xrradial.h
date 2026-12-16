#ifndef ___XRRADIAL_H
#define ___XRRADIAL_H

// The menu's contents, on every platform (the options' CONTROLLER page, xrctlpage.c, draws
// them). Ring 0 is the main ring; sector 0 is up, numbered clockwise.
int xrRadialRingCount(void);
const char *xrRadialRingTitle(int ring);
int xrRadialRingSectors(int ring);
// A sector's label (NULL: empty sector); *subRing = the ring it opens, or -1 for a command.
const char *xrRadialItemLabel(int ring, int sector, int *subRing);

#ifdef HW_ENABLE_XR

/*=============================================================================
    Radial menu for rare commands (Docs/controller-ui-plan.md 3, tasks R-3..R-5).

    Opened by holding the modifier hand's stick pressed (XRR_HOLD_MS, starting at
    the centre); a short press is the sensors manager (Space, sent on release).
    Sectors are picked with the same stick: release the press on a sector to run
    it. Released at the centre the menu stays open ("toggle mode"): push and
    press again, or aim the pointer ray at the menu and pull its trigger. B goes
    back / closes. Commands go through xrcmd (xrcmd.c).

    xr.c feeds the controller state each frame (xrRadialUpdate), places the menu's
    quad layer above the modifier hand and maps the pointer ray onto it; this file
    has the state machine, the rings and the drawing (game 2D primitives + font,
    into a square of XRR_SIZE pixels at the window's top-left corner, after the UI
    pass was copied to the HUD: see render.c).
=============================================================================*/

#define XRR_SIZE 400            // the menu's image, pixels (square)

typedef struct
{
    int canOpen;            // xr.c: the stereo HUD is up, no XR menu or game pop-up menu, focused
    int stickClick;         // modifier hand: stick pressed
    float stickX, stickY;   // modifier hand: stick (-1..1, up positive)
    int ctrl, shift;        // modifier hand: trigger / grip held (group modifiers)
    int back;               // pointer hand: B held
    int trigger;            // pointer hand: trigger held
    int rayOnMenu;          // pointer ray on the menu's quad, at menu pixel rayX, rayY
    float rayX, rayY;       // (a bare pointer hand's index fingertip near the disc takes the ray's place)
    // bare hands (H5, Docs/hand-gesture-design.md section 16)
    int handOpen;           // this frame: the modifier palm asks to open the menu (palm up held)
    int handClose;          // this frame: ... to close it (palm turned down)
    int pokePress;          // this frame: the pointer fingertip poked the disc at rayX, rayY
    int modifierBare;       // the modifier hand is a bare hand: no trigger / grip for the group
                            // modifiers, so the groups ring's centre cycles SELECT/ASSIGN/ADD/FOCUS
    int pointerBare;        // the pointer hand is a bare hand: hints name its gestures
    int sounds;             // feedback by sound (a bare hand has no haptics)
} XrRadialInput;

// What the menu took this frame (xr.c must not also use it).
enum
{
    XRR_TOOK_STICK = 1,     // modifier stick and its press (no zoom, flicks, Space)
    XRR_TOOK_BACK = 2,      // pointer B (no Esc to the game until released)
    XRR_TOOK_TRIGGER = 4,   // pointer trigger press (no click to the game until released)
    XRR_TOOK_MODIFIERS = 8, // modifier trigger/grip (no Ctrl/Shift held for the game)
};
int xrRadialUpdate(const XrRadialInput *in);
// Close and forget the stick press (XR menu opened, input focus lost). No Space is sent.
void xrRadialReset(void);
int xrRadialIsOpen(void);
// Whether a point on the menu's image (pixels) is on the disc (not the transparent corners).
int xrRadialRayOnDisc(float rayX, float rayY);
// Whether the game state allows the menu (a game running, no cutscene, no front-end screen).
int xrRadialGameReady(void);

// render.c, after the UI pass: draw the menu into the window's top-left XRR_SIZE square (2D
// mode, cleared to transparent by xr.c beforehand). While the radial menu is closed it draws the
// hands' modifier disc there instead, if one is shown (xrModDiscSet).
void xrRadialDraw(void);

/*-----------------------------------------------------------------------------
    The hands' modifier disc (H3, Docs/hand-gesture-design.md sections 3 and 15):
    a fist on the modifier hand dragged in the plane facing the head. Picked by
    xrhands.c, placed by xr.c on the radial menu's quad layer (fixed where the
    fist closed, facing the head; the two are never shown together), drawn here.
-----------------------------------------------------------------------------*/
typedef struct
{
    int shown;
    float alpha;                // 0..1 (fading in / out)
    int sector;                 // locked sector, clockwise from up; -1 none yet
    float handX, handY;         // the fist on the image, pixels
    float innerPx;              // the selection circle's radius, pixels
    const char *label[8];       // per sector: what it does, NULL unbound
    const char *keys[8];        // per sector: its keys
} XrModDisc;
void xrModDiscSet(const XrModDisc *disc);   // NULL: none

// The hands' held modifier ("ATTACK", "SHIFT") next to the cursor: xr.c sets it every frame (text
// NULL: none), render.c draws it on the HUD in the full pass.
void xrHandLabelSet(const char *text, int x, int y);
void xrHandLabelDraw(void);

#endif

#endif
