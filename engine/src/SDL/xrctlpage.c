/*=============================================================================
    Name    : xrctlpage.c
    Purpose : The options' read-only CONTROLLER page (S-2), see xrctlpage.h

    Facts come from the code: xr.c updateInput (buttons, sticks, menu button),
    xrradial.c (the rings, read through its accessors), and are written up in
    Docs/controller-mapping.md. Change the rows here when the mapping changes.

    Layout: the region is the key binding list's place, widened to the frame's
    inner area (about 440 x 280 front-end pixels). Text is the list's own font
    (hw_eurosecond_11), the size the key binding list used, which reads in the
    headset; headings sit on the list title's translucent green bar.
=============================================================================*/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xrctlpage.h"

#include "Color.h"
#include "Debug.h"
#include "FastMath.h"
#include "FEColour.h"
#include "FEFlow.h"
#include "font.h"
#include "glinc.h"
#include "main.h"
#include "prim2d.h"
#include "FontReg.h"
#include "Region.h"
#include "render.h"
#include "xrcaps.h"
#include "xrglyph.h"
#include "xrhandpic.h"
#include "xrradial.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#include "xrhands.h"
#endif

extern fonthandle kbKeyListFont;        // KeyBindings.c: the key binding list's font
extern bool32 feRenderEverything;       // FEFlow.c

#define COL_HEAD      colRGB(255, 200, 40)      // headings, part names (the front end's gold)
#define COL_ROLE      colRGB(235, 235, 235)
#define COL_PART      colRGB(255, 200, 40)
#define COL_HINT      colRGB(150, 150, 150)
#define COL_BAR       colRGBA(0, 160, 100, 63)  // kbListTitleDraw's title bar
#define COL_DISC      colRGBA(10, 22, 40, 255)
#define COL_SUBRING   colRGBA(30, 70, 110, 255)
#define COL_CENTRE    colRGBA(18, 30, 52, 255)
#define COL_LINE      colRGB(90, 140, 190)
#define COL_BORDER    colRGB(120, 180, 230)

#define GLYPH_SIZE    80        // the controller drawings (textures are XRG_SIZE)
#define COLUMN_GAP    12
#define ROW_GAP_CONTROLLERS 2  // pixels between rows: page 0 is full, page 1 has room
#define ROW_GAP_RADIAL      3

static int page = XRCTL_PAGE_CONTROLLERS;
static sdword rowGap = ROW_GAP_CONTROLLERS;

/*-----------------------------------------------------------------------------
    The mapping (xr.c updateInput). In the strings, '#' is this controller's
    lower face button (A on the right controller, X on the left), '$' the upper
    one (B / Y); '<' the pointer hand's side (RIGHT / LEFT), '>' the modifier
    hand's, '!' the pointer hand's upper face button (B / Y).
    No parentheses: the options font draws '(' as a plain bar with no gap
    after it, so "SHIFT (ADD)" read like "SHIFT |ADD".
-----------------------------------------------------------------------------*/
typedef struct
{
    const char *part;
    const char *action;
}
ctlrow;

static const ctlrow pointerRows[] =
{
    {"RAY",         "CURSOR, POINT AT SHIPS"},
    {"TRIGGER",     "CLICK, DRAG TO SELECT"},
    {"GRIP",        "ORDERS MENU = RIGHT CLICK"},
    {"STICK",       "ROTATE CAMERA"},
    {"STICK PRESS", "MOVE"},
    {"#",           "FOCUS ON SELECTION"},
    {"$",           "BACK / CANCEL / GAME MENU"},
    {NULL}
};

static const ctlrow modifierRows[] =
{
    {"TRIGGER",        "HOLD = CTRL: ATTACK"},
    {"GRIP",           "HOLD = SHIFT: ADD"},
    {"#",              "HOLD = ALT: FOCUS"},
    {"$",              "SPECIAL ABILITY"},
    {"TRIGGER + GRIP", "FORCE ATTACK"},
    {"TRIGGER + #",    "GUARD"},
    {"STICK UP / DN",  "ZOOM"},
    {"STICK L / R",    "PREV / NEXT FORMATION"},
    {"# + STICK L / R", "FOCUS BACK / FORWARD"},
    {"STICK PRESS",    "SENSORS MANAGER"},
    {"STICK HOLD",     "RADIAL MENU"},
    {NULL}
};

// the menu button: only on the left controller, whatever the handedness
static const ctlrow menuRows[] =
{
    {"MENU",      "PAUSE / RESUME"},
    {"MENU HOLD", "XR SETTINGS"},
    {NULL}
};

// the radial menu (xrradial.c): how to use it
static const ctlrow radialRows[] =
{
    {"OPEN",  "HOLD > STICK PRESSED"},
    {"PICK",  "PUSH STICK TO AN ITEM, RELEASE"},
    {"OR",    "POINT < RAY, PULL TRIGGER"},
    {"BACK",  "!, ON MAIN RING: CLOSE"},
    {"CLOSE", "PRESS STICK AT THE CENTRE"},
    {NULL}
};

// the same by hand, with (0) and without (1) microgestures
#define HAND_RADIAL_ROWS(back, more) \
{ \
    {"OPEN",   "> PALM UP, HOLD IT"}, \
    {"PICK",   "< RAY + PINCH, OR TOUCH IT WITH THE < INDEX TIP"}, \
    {"BACK",   back}, \
    {"CLOSE",  "> PALM DOWN"}, \
    {"GROUPS", "PINCH THE CENTRE: SELECT, ASSIGN, ADD, FOCUS"}, \
    more \
    {NULL} \
}
#define GAME_MENU_ROW {"GAME MENU", "IN SAVE / LOAD"},      // no gesture for it without microgestures
#define NO_MORE_ROWS
static const ctlrow handRadialRows[2][7] =
{
    HAND_RADIAL_ROWS("< THUMB SWIPE BACK, OR PINCH THE CENTRE", NO_MORE_ROWS),
    HAND_RADIAL_ROWS("PINCH THE CENTRE", GAME_MENU_ROW),
};
#undef HAND_RADIAL_ROWS
#undef GAME_MENU_ROW
#undef NO_MORE_ROWS

static const ctlrow *handRadial(void)
{
    return handRadialRows[xrCapsPolicy()->showMicroHelp ? 0 : 1];
}

static void expand(char *out, size_t size, const char *in, bool32 leftController)
{
    const bool32 lh = xrGlyphLeftHanded();
    size_t n = 0;
    for (; *in && n + 6 < size; in++)
    {
        const char *s = NULL;
        char c[2] = {*in, 0};
        switch (*in)
        {
            case '#': s = leftController ? "X" : "A"; break;
            case '$': s = leftController ? "Y" : "B"; break;
            case '<': s = lh ? "LEFT" : "RIGHT"; break;
            case '>': s = lh ? "RIGHT" : "LEFT"; break;
            case '!': s = lh ? "Y" : "B"; break;
            default: s = c; break;
        }
        while (*s && n + 1 < size) out[n++] = *s++;
    }
    out[n] = 0;
}

// Text wrapped at spaces into width w; returns the number of lines drawn.
static sdword printWrapped(sdword x, sdword y, sdword w, color c, const char *text)
{
    char buf[160];
    sdword lines = 0, h = fontHeight(" ") + rowGap;
    const char *p = text;

    while (*p)
    {
        size_t len = strlen(p), fit = len, i;
        snprintf(buf, sizeof(buf), "%s", p);
        if (fontWidth(buf) > w)
        {   // the longest prefix ending before a space that fits
            fit = 0;
            for (i = 1; i < len && i < sizeof(buf); i++)
            {
                if (p[i] == ' ')
                {
                    buf[i] = 0;
                    if (fontWidth(buf) > w) break;
                    fit = i;
                    buf[i] = ' ';
                }
            }
            if (fit == 0)
            {   // one word too wide: draw it anyway (and log it, the strings are ours)
                for (fit = 0; p[fit] && p[fit] != ' '; fit++) ;
                dbgMessagef("xrctlpage: '%s' wider than %d", text, w);
            }
        }
        memcpy(buf, p, fit);
        buf[fit] = 0;
        fontPrint(x, y + lines * h, c, buf);
        lines++;
        p += fit;
        while (*p == ' ') p++;
    }
    return lines;
}

static void bar(sdword x0, sdword y0, sdword x1, sdword y1)
{
    rectangle r;
    r.x0 = x0;
    r.y0 = y0;
    r.x1 = x1;
    r.y1 = y1;
    primRectTranslucent2(&r, COL_BAR);
}

// Width of the part name column for these rows.
static sdword partWidth(const ctlrow *rows, bool32 leftController)
{
    char part[64];
    sdword i, lw = 0;
    for (i = 0; rows[i].part != NULL; i++)
    {
        expand(part, sizeof(part), rows[i].part, leftController);
        lw = max(lw, fontWidth(part));
    }
    return lw + 10;
}

// Rows with the part names in a column lw wide; returns the y under them.
static sdword drawRows(const ctlrow *rows, sdword x, sdword y, sdword w, sdword lw, bool32 leftController)
{
    char part[64], action[128];
    sdword i, h = fontHeight(" ") + rowGap;

    for (i = 0; rows[i].part != NULL; i++)
    {
        expand(part, sizeof(part), rows[i].part, leftController);
        expand(action, sizeof(action), rows[i].action, leftController);
        fontPrint(x, y, COL_PART, part);
        y += h * printWrapped(x + lw, y, w - lw, FEC_ListItemStandard, action);
    }
    return y;
}

/*-----------------------------------------------------------------------------
    Page 0: one column per controller, the left controller on the left (as
    held). Each: role and side, the plain face and side views, the rows.
-----------------------------------------------------------------------------*/
static sdword drawController(sdword x, sdword y, sdword w, bool32 leftController)
{
    const bool32 pointer = leftController == (bool32)xrGlyphLeftHanded();
    const char *role = pointer ? "POINTER HAND" : "MODIFIER HAND";
    const char *side = leftController ? "LEFT CONTROLLER" : "RIGHT CONTROLLER";
    const ctlrow *rows = pointer ? pointerRows : modifierRows;
    sdword h = fontHeight(" "), gx, lw = partWidth(rows, leftController);

    bar(x, y, x + w, y + h + 3);
    fontPrint(x + 4, y + 2, COL_HEAD, (char *)role);
    fontPrint(x + w - 4 - fontWidth((char *)side), y + 2, COL_ROLE, (char *)side);
    y += h + 5;

    gx = x + (w - 2 * GLYPH_SIZE - 8) / 2;
    xrGlyphDrawSized(pointer ? XRG_VIEW_P : XRG_VIEW_M, gx, y, GLYPH_SIZE);
    xrGlyphDrawSized(pointer ? XRG_VIEW_P_SIDE : XRG_VIEW_M_SIDE, gx + GLYPH_SIZE + 8, y, GLYPH_SIZE);
    y += GLYPH_SIZE + 2;

    if (leftController)
    {
        lw = max(lw, partWidth(menuRows, leftController));
    }
    y = drawRows(rows, x + 4, y, w - 4, lw, leftController);
    if (leftController)
    {   // the menu button, a little apart: it is neither hand's role
        y += 4;
        y = drawRows(menuRows, x + 4, y, w - 4, lw, leftController);
    }
    return y;
}

/*-----------------------------------------------------------------------------
    Page 1: the radial menu. Left: the main ring as a diagram (sector 0 up,
    clockwise, like the real menu; items that open a sub-ring tinted, with an
    outward mark). Right: how to use it, then each sub-ring's items.
-----------------------------------------------------------------------------*/
static void polar(sdword cx, sdword cy, real32 r, real32 a, real32 *x, real32 *y)
{
    *x = cx + r * sinf(a);
    *y = cy - r * cosf(a);
}

static void wedge(sdword cx, sdword cy, real32 r0, real32 r1, real32 a0, real32 a1, color c)
{
    const int steps = 6;
    int k;
    for (k = 0; k < steps; k++)
    {
        real32 b0 = a0 + (a1 - a0) * k / steps, b1 = a0 + (a1 - a0) * (k + 1) / steps;
        real32 x[4], y[4];
        polar(cx, cy, r0, b0, &x[0], &y[0]);
        polar(cx, cy, r1, b0, &x[1], &y[1]);
        polar(cx, cy, r1, b1, &x[2], &y[2]);
        polar(cx, cy, r0, b1, &x[3], &y[3]);
        primTriSolid2F(x[0], y[0], x[1], y[1], x[2], y[2], c);
        primTriSolid2F(x[0], y[0], x[2], y[2], x[3], y[3], c);
    }
}

static void circleLine(sdword cx, sdword cy, real32 r, sdword thickness, color c)
{
    const int n = 64;
    real32 x0, y0, x1, y1;
    int i;
    polar(cx, cy, r, 0.0f, &x0, &y0);
    for (i = 1; i <= n; i++)
    {
        polar(cx, cy, r, 2.0f * PI * i / n, &x1, &y1);
        primLineThick2((sdword)x0, (sdword)y0, (sdword)x1, (sdword)y1, thickness, c);
        x0 = x1;
        y0 = y1;
    }
}

// a label centred on (x, y), on two lines (split at the space nearest the middle) if too wide
static void labelCentred(real32 x, real32 y, sdword maxWidth, color c, const char *text)
{
    char buf[64];
    char *best = NULL, *s;
    sdword h = fontHeight(" ");
    size_t len;

    snprintf(buf, sizeof(buf), "%s", text);
    len = strlen(buf);
    if (fontWidth(buf) > maxWidth)
    {
        for (s = strchr(buf, ' '); s != NULL; s = strchr(s + 1, ' '))
        {
            if (best == NULL || labs((long)(s - buf) - (long)len / 2) < labs((long)(best - buf) - (long)len / 2)) best = s;
        }
    }
    if (best != NULL)
    {
        *best = 0;
        fontPrint((sdword)x - fontWidth(buf) / 2, (sdword)y - h, c, buf);
        fontPrint((sdword)x - fontWidth(best + 1) / 2, (sdword)y, c, best + 1);
        return;
    }
    fontPrint((sdword)x - fontWidth(buf) / 2, (sdword)y - h / 2, c, buf);
}

static void drawRingDiagram(sdword cx, sdword cy, sdword rOuter, sdword rInner)
{
    const int n = xrRadialRingSectors(0);
    const real32 w = 2.0f * PI / (real32)n, labelR = (rOuter + rInner) * 0.5f + 2.0f;
    const sdword maxWidth = (sdword)(rOuter - rInner) - 4;
    bool32 cull = glIsEnabled(GL_CULL_FACE), blend = glIsEnabled(GL_BLEND);
    char back[32];
    int i;

    glDisable(GL_CULL_FACE);
    rndTextureEnable(FALSE);
    glEnable(GL_BLEND);
    rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    primCircleSolid2(cx, cy, rOuter, 64, COL_DISC);
    for (i = 0; i < n; i++)
    {
        int sub;
        if (xrRadialItemLabel(0, i, &sub) != NULL && sub >= 0)
        {
            real32 tx[3], ty[3];
            wedge(cx, cy, rInner + 2, rOuter - 2, i * w - w * 0.5f + 0.02f, i * w + w * 0.5f - 0.02f, COL_SUBRING);
            // an outward mark at the rim: this item opens a sub-ring
            polar(cx, cy, rOuter - 3.0f, i * w, &tx[0], &ty[0]);
            polar(cx, cy, rOuter - 10.0f, i * w - 0.07f, &tx[1], &ty[1]);
            polar(cx, cy, rOuter - 10.0f, i * w + 0.07f, &tx[2], &ty[2]);
            primTriSolid2F(tx[0], ty[0], tx[1], ty[1], tx[2], ty[2], COL_HEAD);
        }
    }
    for (i = 0; i < n; i++)
    {
        real32 x0, y0, x1, y1;
        polar(cx, cy, (real32)rInner, i * w - w * 0.5f, &x0, &y0);
        polar(cx, cy, (real32)rOuter, i * w - w * 0.5f, &x1, &y1);
        primLine2((sdword)x0, (sdword)y0, (sdword)x1, (sdword)y1, COL_LINE);
    }
    primCircleSolid2(cx, cy, rInner, 48, COL_CENTRE);
    circleLine(cx, cy, (real32)rInner, 1, COL_LINE);
    circleLine(cx, cy, (real32)rOuter, 2, COL_BORDER);
    for (i = 0; i < n; i++)
    {
        int sub;
        const char *label = xrRadialItemLabel(0, i, &sub);
        real32 x, y;
        if (label == NULL) continue;
        polar(cx, cy, labelR, i * w, &x, &y);
        labelCentred(x, y, maxWidth, sub >= 0 ? COL_HEAD : COL_ROLE, label);
    }
    expand(back, sizeof(back), xrCapsPolicy()->handsOnly ? "CLOSE" : "!: CLOSE", FALSE);
    labelCentred((real32)cx, cy - fontHeight(" ") * 0.5f, 1000, COL_ROLE, xrRadialRingTitle(0));
    labelCentred((real32)cx, cy + fontHeight(" ") * 0.8f, 1000, COL_HINT, back);
    if (cull) glEnable(GL_CULL_FACE);
    if (!blend) glDisable(GL_BLEND);
}

// Returns the y under what it drew.
static sdword drawRadial(sdword x, sdword y, sdword w, sdword hgt)
{
    const sdword h = fontHeight(" "), rh = h + rowGap;
    const sdword dw = 196;                                  // the diagram's column
    const sdword tx = x + dw + COLUMN_GAP, tw = w - dw - COLUMN_GAP;
    // a device without controllers: how the hands use it (with them that is on the hands' page)
    const bool32 hands = xrCapsPolicy()->handsOnly;
    ctlrow rows[6] = {{NULL}};
    char *what = hands ? "COMMANDS THE GESTURES DON'T HAVE" : "COMMANDS THE BUTTONS DON'T HAVE";
    char title[64], text[256];
    sdword ty, r, i, lw = 0;

    if (hands)
    {   // open, pick, back, close: the rest is in the sub-rings' list
        memcpy(rows, handRadial(), 4 * sizeof(rows[0]));
    }
    else
    {
        memcpy(rows, radialRows, sizeof(radialRows));
    }
    expand(title, sizeof(title), "RADIAL MENU - > HAND", FALSE);
    bar(x, y, x + w, y + h + 3);
    fontPrint(x + 4, y + 2, COL_HEAD, title);
    fontPrint(x + w - 4 - fontWidth(what), y + 2, COL_ROLE, what);
    y += h + 5;

    hgt = max(hgt - (h + 5), dw);
    drawRingDiagram(x + dw / 2, y + hgt / 2, dw / 2 - 2, 30);

    ty = drawRows(rows, tx, y + 2, tw, partWidth(rows, FALSE), FALSE);
    ty += 4;
    bar(tx, ty, tx + tw, ty + h + 3);
    fontPrint(tx + 4, ty + 2, COL_HEAD, "SUB-RINGS");
    ty += h + 6;

    for (r = 1; r < xrRadialRingCount(); r++)
    {
        lw = max(lw, fontWidth((char *)xrRadialRingTitle(r)));
    }
    lw += 8;
    for (r = 1; r < xrRadialRingCount(); r++)
    {
        text[0] = 0;
        if (xrRadialRingSectors(r) == 10)
        {   // the groups ring: what the modifiers do (xrradial.c groupMods / focusMode)
            snprintf(text, sizeof(text), "%s", hands ? "0 - 9: SELECT; PINCH THE CENTRE FOR ASSIGN, ADD, FOCUS" :
                     "0 - 9: SELECT; HOLD TRIGGER: ASSIGN, HOLD GRIP: ADD; CENTRE PRESS: FOCUS MODE");
        }
        else
        {   // the items clockwise from the top
            for (i = 0; i < xrRadialRingSectors(r); i++)
            {
                const char *label = xrRadialItemLabel(r, i, NULL);
                if (label == NULL) continue;
                if (text[0]) strncat(text, ", ", sizeof(text) - strlen(text) - 1);
                strncat(text, label, sizeof(text) - strlen(text) - 1);
            }
        }
        fontPrint(tx, ty, COL_PART, (char *)xrRadialRingTitle(r));
        ty += rh * printWrapped(tx + lw, ty, tw - lw, FEC_ListItemStandard, text);
    }
    return max(ty, y + hgt);
}

/*-----------------------------------------------------------------------------
    Page 2 (H5): bare hands. One column per hand, the left hand on the left (as
    for the controllers), each with the bindings loaded now (xrHandsHelpRow;
    without the XR build the defaults); the system menu gesture under the left
    hand (fixed there whatever the handedness); then the radial menu by hand.
-----------------------------------------------------------------------------*/
#ifndef HW_ENABLE_XR
// the default bindings of <data>/xr-hands.cfg (xrhands.c defaultCfg), for the Mac preview
static const ctlrow defaultHandRows[2][2][12] =
{
  { // with microgestures
    {
        {"RAY",              "CURSOR, POINT AT SHIPS"},
        {"INDEX PINCH",      "CLICK, DRAG TO SELECT"},
        {"MIDDLE PINCH",     "ORDERS MENU = RIGHT CLICK"},
        {"FIST + MOVE",      "ROTATE CAMERA"},
        {"THUMB TAP",        "MOVE"},
        {"THUMB SWIPE FWD",  "FOCUS ON SELECTION"},
        {"THUMB SWIPE BACK", "BACK / CANCEL / GAME MENU"},
        {NULL}
    },
    {
        {"INDEX PINCH",       "HOLD = SHIFT: ADD, HEIGHT"},
        {"MIDDLE PINCH + MOVE", "MODIFIER DISC: ATTACK, FORCE ATTACK, FOCUS ON, GUARD, SPECIAL, MOVE, NEXT FORMATION, FOCUS"},
        {"FIST PUSH / PULL",  "ZOOM"},
        {"THUMB TAP",         "SENSORS MANAGER"},
        {"THUMB SWIPE FWD",   "FOCUS FORWARD"},
        {"THUMB SWIPE BACK",  "FOCUS BACK"},
        {"THUMB SWIPE LEFT",  "PREVIOUS FORMATION"},
        {"THUMB SWIPE RIGHT", "NEXT FORMATION"},
        {"PALM UP",           "RADIAL MENU"},
        {NULL}
    },
  },
  { // without (defaultCfgNoMicro)
    {
        {"RAY",                 "CURSOR, POINT AT SHIPS"},
        {"INDEX PINCH",         "CLICK, DRAG TO SELECT"},
        {"MIDDLE PINCH",        "ORDERS MENU = RIGHT CLICK"},
        {"MIDDLE PINCH + MOVE", "ROTATE CAMERA"},
        {NULL}
    },
    {
        {"INDEX PINCH",              "HOLD = SHIFT: ADD, HEIGHT"},
        {"INDEX PINCH + MOVE",       "MODIFIER DISC: ATTACK, FORCE ATTACK, FOCUS ON, GUARD, SPECIAL, MOVE, NEXT FORMATION, FOCUS"},
        {"MIDDLE PINCH PUSH / PULL", "ZOOM"},
        {"QUICK MIDDLE PINCH",       "SENSORS MANAGER"},
        {"PALM UP",                  "RADIAL MENU"},
        {NULL}
    },
  },
};
#endif

// (the hand binding table's names for microgestures all start like this)
static bool32 rowIsMicro(const char *part)
{
    return strncmp(part, "THUMB ", 6) == 0;
}

#define HAND_ROWS_MAX 16
static void handRows(int role, ctlrow *rows)
{
    static char text[2][HAND_ROWS_MAX][2][96];
    const bool32 micro = xrCapsPolicy()->showMicroHelp;     // no thumb taps and swipes: leave them out
    int n = 0, i;
#ifdef HW_ENABLE_XR
    for (i = 0; n < HAND_ROWS_MAX - 1 &&
           xrHandsHelpRow(role, i, text[role][n][0], sizeof(text[0][0][0]), text[role][n][1], sizeof(text[0][0][1])); i++)
    {
        if (!micro && rowIsMicro(text[role][n][0])) continue;
        rows[n].part = text[role][n][0];
        rows[n].action = text[role][n][1];
        n++;
    }
#else
    for (i = 0; defaultHandRows[micro ? 0 : 1][role][i].part != NULL; i++)
    {
        rows[n++] = defaultHandRows[micro ? 0 : 1][role][i];
    }
    (void)text;
#endif
    rows[n].part = NULL;
    rows[n].action = NULL;
}

// the system menu gesture: the left hand's, whatever the handedness (the right one is Meta home)
static const ctlrow handMenuRows[] =
{
    {"PALM TO FACE + PINCH", "PAUSE / RESUME"},
    {"... HELD", "XR SETTINGS"},
    {NULL}
};

static sdword drawHand(sdword x, sdword y, sdword w, bool32 leftHand)
{
    const bool32 pointer = leftHand == (bool32)xrGlyphLeftHanded();
    const char *role = pointer ? "POINTER HAND" : "MODIFIER HAND";
    const char *side = leftHand ? "LEFT HAND" : "RIGHT HAND";
    ctlrow rows[HAND_ROWS_MAX];
    sdword h = fontHeight(" "), lw;

    handRows(pointer ? 0 : 1, rows);
    lw = partWidth(rows, leftHand);
    if (leftHand) lw = max(lw, partWidth(handMenuRows, leftHand));
    bar(x, y, x + w, y + h + 3);
    fontPrint(x + 4, y + 2, COL_HEAD, (char *)role);
    fontPrint(x + w - 4 - fontWidth((char *)side), y + 2, COL_ROLE, (char *)side);
    y += h + 5;
    y = drawRows(rows, x + 4, y, w - 4, lw, leftHand);
    if (leftHand)
    {   // the system menu gesture, a little apart: it is neither hand's role
        y += 4;
        y = drawRows(handMenuRows, x + 4, y, w - 4, lw, leftHand);
    }
    return y;
}

// The radial menu block goes under the shorter column (it is the pointer hand's with the
// default bindings), so the page fits the options screen's region.
static sdword drawHands(sdword x, sdword y, sdword w)
{
    sdword cw = (w - COLUMN_GAP) / 2, h = fontHeight(" ");
    const ctlrow *radial = handRadial();
    sdword lb, rb, bx, bw, by;
    lb = drawHand(x, y, cw, TRUE);
    rb = drawHand(x + cw + COLUMN_GAP, y, w - cw - COLUMN_GAP, FALSE);
    bx = lb <= rb ? x : x + cw + COLUMN_GAP;
    bw = lb <= rb ? cw : w - cw - COLUMN_GAP;
    by = min(lb, rb) + 8;
    bar(bx, by, bx + bw, by + h + 3);
    fontPrint(bx + 4, by + 2, COL_HEAD, "RADIAL MENU BY HAND");
    by += h + 5;
    by = drawRows(radial, bx + 4, by, bw - 4, partWidth(radial, FALSE), FALSE);
    if (xrCapsPolicy()->showControllerHelp)
    {   // under the other column: the rule for mixing hands and controllers
        sdword nx = lb <= rb ? x + cw + COLUMN_GAP : x, nw = lb <= rb ? w - cw - COLUMN_GAP : cw;
        sdword ny = max(lb, rb) + 8;
        ny += (h + rowGap) * printWrapped(nx + 4, ny, nw - 4, COL_ROLE,
                                          "A HAND THAT HOLDS A CONTROLLER USES THE CONTROLLER.");
        by = max(by, ny);
    }
    return by;
}

/*-----------------------------------------------------------------------------
    The first start's hint on a device without controllers (AU-6): the gestures a
    player can't guess. Fixed ones and both default tables' (xrhands.c); the rest
    is on the hands' page. Larger type than the pages: it is read in a narrow view.
-----------------------------------------------------------------------------*/
static const struct
{
    ctlrow row;
    const char *picture;        // xrhandpic.h
    int hand;                   // the pointer hand, the modifier hand, or always the left one
} hintRows[] =
{
    {{"POINT",       "Aim the ray from your < hand."}, "POKE", 0},
    {{"CLICK",       "Pinch < thumb and index finger. Hold it and drag: select ships."}, "PINCH", 0},
    {{"RADIAL MENU", "In a mission: turn your > palm up. Pinch an item with the < hand."}, "PALM_UP", 1},
    {{"PAUSE",       "In a mission: LEFT palm to your face, then pinch. Hold it: XR settings."}, "PALM_FACE_PINCH", 2},
};
#define HINT_COUNT     ((sdword)(sizeof(hintRows) / sizeof(hintRows[0])))
// Two columns: the picture at the left of its text. The window's top 280 lines are free of the
// main menu, which xr.c cuts under the hint.
#define HINT_WIDTH     900      // of the window's 1280: inside a narrow view
#define HINT_PAD       12
#define HINT_ROW_GAP   2
#define HINT_PICTURE   84       // pixels, square

void xrCtlHandsHintDraw(int rect[4])
{
    static fonthandle font;
    fonthandle oldFont;
    char text[128];
    const bool32 lh = xrGlyphLeftHanded();
    const sdword columnW = (HINT_WIDTH - 3 * HINT_PAD) / 2;
    sdword x, y, h, i, rowH;
    char *title = "KADESH XR IS PLAYED WITH YOUR HANDS";
    rectangle r;

    if (!font) font = frFontRegister("ScrollingText.hff");
    oldFont = fontMakeCurrent(font);
    rowGap = HINT_ROW_GAP;
    h = fontHeight(" ") + rowGap;
    rowH = max(HINT_PICTURE, 3 * h) + 4;        // the name and two lines of text
    r.x0 = (MAIN_WindowWidth - HINT_WIDTH) / 2;
    r.y0 = 4;
    r.x1 = r.x0 + HINT_WIDTH;
    r.y1 = r.y0 + 2 * HINT_PAD + 2 * (h + 4) + (HINT_COUNT + 1) / 2 * rowH;
    rndTextureEnable(FALSE);
    primRectTranslucent2(&r, colRGBA(0, 0, 0, 215));
    primRectOutline2(&r, 1, COL_BORDER);
    y = r.y0 + HINT_PAD;
    fontPrint((MAIN_WindowWidth - fontWidth(title)) / 2, y, COL_HEAD, title);
    y += h + 4;
    for (i = 0; i < HINT_COUNT; i++)
    {
        const bool32 left = hintRows[i].hand == 2 || (hintRows[i].hand == 1) != (lh != 0);
        const sdword ty = y + i / 2 * rowH, tx = HINT_PICTURE + 10;
        x = r.x0 + HINT_PAD + i % 2 * (columnW + HINT_PAD);
        xrHandPicDraw(xrHandPicFind(hintRows[i].picture, NULL), left, x, ty, HINT_PICTURE, 255, NULL, 0);
        expand(text, sizeof(text), hintRows[i].row.action, FALSE);
        fontPrint(x + tx, ty + 4, COL_PART, (char *)hintRows[i].row.part);
        printWrapped(x + tx, ty + 4 + h, columnW - tx, COL_ROLE, text);
    }
    y += (HINT_COUNT + 1) / 2 * rowH + 4;
    expand(text, sizeof(text), "Click to close. All gestures: OPTIONS, page HANDS.", FALSE);
    fontPrint((MAIN_WindowWidth - fontWidth(text)) / 2, y, COL_PART, text);
    rndTextureEnable(FALSE);
    fontMakeCurrent(oldFont);
    rect[0] = r.x0;
    rect[1] = r.y0;
    rect[2] = r.x1;
    rect[3] = r.y1;
}

bool32 xrCtlHandsHintPreview(void)
{
#ifdef HW_ENABLE_XR
    return FALSE;
#else
    const char *e = getenv("HW_XR_HANDS_HINT");
    return e != NULL && atoi(e) != 0;
#endif
}

static sdword pageHeight[XRCTL_PAGE_COUNT] = {300, 230, 290};   // as last drawn (before that: about)

sdword xrCtlPageDrawArea(int p, sdword x, sdword y, sdword w, sdword h)
{
    fonthandle oldFont;
    bool32 blend = glIsEnabled(GL_BLEND);
    sdword bottom;

    p = p >= 0 && p < XRCTL_PAGE_COUNT ? p : XRCTL_PAGE_CONTROLLERS;
    xrGlyphsLoad();                     // (once; the tutorial may have loaded them already)
    oldFont = fontMakeCurrent(kbKeyListFont);
    glEnable(GL_BLEND);
    rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rowGap = p == XRCTL_PAGE_RADIAL ? ROW_GAP_RADIAL : ROW_GAP_CONTROLLERS;
    if (p == XRCTL_PAGE_RADIAL)
    {
        bottom = drawRadial(x, y, w, h);
    }
    else if (p == XRCTL_PAGE_HANDS)
    {
        bottom = drawHands(x, y, w);
    }
    else
    {
        sdword cw = (w - COLUMN_GAP) / 2;
        bottom = drawController(x, y, cw, TRUE);
        bottom = max(bottom, drawController(x + cw + COLUMN_GAP, y, w - cw - COLUMN_GAP, FALSE));
    }
    rndTextureEnable(FALSE);
    if (!blend) glDisable(GL_BLEND);
    fontMakeCurrent(oldFont);
    pageHeight[p] = bottom - y;
    return pageHeight[p];
}

int xrCtlPageFirst(void)
{
#ifdef HW_ENABLE_XR
    const int bareHand = xrBareHandInUse();
#else
    const int bareHand = FALSE;
#endif
    return xrCapsHelpHandsFirst(xrCapsPolicy(), bareHand) ? XRCTL_PAGE_HANDS : XRCTL_PAGE_CONTROLLERS;
}

// (no controllers' page on a device without them: the hands' page instead)
int xrCtlPageCurrent(void)
{
    return page == XRCTL_PAGE_CONTROLLERS && !xrCapsPolicy()->showControllerHelp ? XRCTL_PAGE_HANDS : page;
}

sdword xrCtlPageHeight(int p)
{
    return pageHeight[p >= 0 && p < XRCTL_PAGE_COUNT ? p : XRCTL_PAGE_CONTROLLERS];
}

static void xrCtlPageDraw(featom *atom, regionhandle region)
{
    if (atom != NULL && bitTest(atom->status, FAS_OnDelete))
    {
        return;
    }
    xrCtlPageDrawArea(xrCtlPageCurrent(), region->rect.x0, region->rect.y0, region->rect.x1 - region->rect.x0,
                      region->rect.y1 - region->rect.y0);
}

void xrCtlPageRegister(void)
{
    static bool32 registered = FALSE;
    if (!registered)
    {
#ifndef HW_ENABLE_XR
        // The Mac preview has no device to report anything: show everything (HW_XR_CAPS still applies).
        XrCapsFacts facts = *xrCapsFacts();
        facts.trackedControllers = XRCAP_YES;
        facts.microgestures = XRCAP_YES;
        xrCapsSetFacts(&facts);
#endif
        feDrawCallbackAdd(XRCTL_REGION_NAME, xrCtlPageDraw);
        registered = TRUE;
    }
}

void xrCtlPageShow(int p)
{
    fescreen *screen;
    sdword i;

    page = p >= 0 && p < XRCTL_PAGE_COUNT ? p : XRCTL_PAGE_CONTROLLERS;
    page = xrCtlPageCurrent();
    dbgMessagef("xrctlpage: page %d (%s)", page, page == XRCTL_PAGE_RADIAL ? "radial menu" : page == XRCTL_PAGE_HANDS ? "hands" : "controllers");
    feRenderEverything = TRUE;
    if (feStackIndex < 0 || (screen = feStack[feStackIndex].screen) == NULL)
    {
        return;
    }
    for (i = 0; i < screen->nAtoms; i++)
    {
        featom *atom = &screen->atoms[i];
        if (atom->type == FA_UserRegion && atom->name != NULL && feNamesEqual(atom->name, XRCTL_REGION_NAME) &&
            atom->region != NULL)
        {
            bitSet(((regionhandle)atom->region)->status, RSF_DrawThisFrame);
        }
    }
}
