/*=============================================================================
    XRMENU.C: XR settings menu, drawn on the virtual screen with the game's own
    2D primitives and font (English only: the game font has no CJK glyphs).
    Opened and driven from xr.c (long-press the menu button, aim + trigger);
    the items come from xr.c (xrMenuItemGet). Content items (CONTROLS page) are
    the options' controller page (xrctlpage.c), drawn at the height it last used.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <stdio.h>
#include <string.h>

#include "xrmenu.h"
#include "xrhand.h"

#include "Color.h"
#include "font.h"
#include "main.h"
#include "mouse.h"
#include "prim2d.h"
#include "render.h"
#include "rlpart.h"
#include "xrctlpage.h"
#include "FontReg.h"
#include "texreg.h"
#include "Debug.h"
#include "stb_image.h"

extern fonthandle ghDefaultFont;

#define PANEL_WIDTH   760
#define PANEL_PAD     20
#define ROW_GAP       6
#define MAX_ITEMS     24
#define CONTENT_GAP   8         // under a content item

#define COL_PANEL     colRGBA(0, 0, 0, 225)
#define COL_PANEL_SOLID colRGB(8, 10, 16)
#define COL_BORDER    colRGB(255, 170, 0)
#define COL_TITLE     colRGB(255, 200, 60)
#define COL_HEADER    colRGB(255, 170, 0)
#define COL_NAME      colRGB(255, 255, 255)
#define COL_DESC      colRGB(150, 170, 200)
#define COL_SELECTED  colRGBA(40, 80, 170, 230)
#define COL_HOVER     colRGB(255, 255, 255)
#define COL_HINT      colRGB(130, 130, 130)
#define COL_DISABLED  colRGB(110, 110, 110)

typedef struct
{
    rectangle panel;
    sdword titleY;
    sdword count;
    rectangle rows[MAX_ITEMS];
    rectangle closeButton;
    sdword hintY;
    sdword lineHeight;
} MenuLayout;

static int contentPage(const XrMenuItem *item)
{
    return item->content == XRMENU_CONTENT_RADIAL ? XRCTL_PAGE_RADIAL :
           item->content == XRMENU_CONTENT_HANDS ? XRCTL_PAGE_HANDS : XRCTL_PAGE_CONTROLLERS;
}

static sdword rowHeight(const XrMenuItem *item, sdword itemHeight, sdword headerHeight)
{
    if (item->content) return xrCtlPageHeight(contentPage(item)) + CONTENT_GAP;
    return item->header ? headerHeight : itemHeight;
}

static void layoutMenu(MenuLayout *l)
{
    sdword lh = fontHeight(" ");
    sdword itemHeight = lh * 2 + 12, headerHeight = lh + 14;
    sdword i, height, x0, y;
    XrMenuItem item;

    l->count = xrMenuItemCount();
    if (l->count > MAX_ITEMS) l->count = MAX_ITEMS;
    l->lineHeight = lh;

    height = PANEL_PAD + lh + 10;                                // title
    for (i = 0; i < l->count; i++)
    {
        xrMenuItemGet(i, &item);
        height += rowHeight(&item, itemHeight, headerHeight) + ROW_GAP;
    }
    height += 8 + lh + 16 + 8 + lh + PANEL_PAD;                  // close button, hint

    x0 = (MAIN_WindowWidth - PANEL_WIDTH) / 2;
    y = (MAIN_WindowHeight - height) / 2;
    l->panel.x0 = x0;
    l->panel.y0 = y;
    l->panel.x1 = x0 + PANEL_WIDTH;
    l->panel.y1 = y + height;

    y += PANEL_PAD;
    l->titleY = y;
    y += lh + 10;
    for (i = 0; i < l->count; i++)
    {
        xrMenuItemGet(i, &item);
        l->rows[i].x0 = x0 + PANEL_PAD;
        l->rows[i].x1 = x0 + PANEL_WIDTH - PANEL_PAD;
        l->rows[i].y0 = y;
        y += rowHeight(&item, itemHeight, headerHeight);
        l->rows[i].y1 = y;
        y += ROW_GAP;
    }
    y += 8;
    l->closeButton.x0 = x0 + PANEL_WIDTH / 2 - 90;
    l->closeButton.x1 = x0 + PANEL_WIDTH / 2 + 90;
    l->closeButton.y0 = y;
    l->closeButton.y1 = y + lh + 16;
    y += lh + 16 + 8;
    l->hintY = y;
}

// The layout as last drawn: clicks are tested against exactly what the player sees, at the
// game's own cursor position (the same one the hover highlight uses).
static MenuLayout drawnLayout;
static bool32 drawnLayoutValid = FALSE;

static bool32 inRect(const rectangle *r, sdword x, sdword y)
{
    return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1;
}

int xrMenuBoundsGet(int r[4])
{
    if (!xrMenuIsOpen() || !drawnLayoutValid) return 0;
    r[0] = drawnLayout.panel.x0;
    r[1] = drawnLayout.panel.y0;
    r[2] = drawnLayout.panel.x1;
    r[3] = drawnLayout.panel.y1;
    return 1;
}

int xrMenuHitTest(int x, int y)
{
    const MenuLayout *l = &drawnLayout;
    sdword i;
    XrMenuItem item;
    if (!drawnLayoutValid) return XRMENU_HIT_NONE;
    x = mouseCursorX();
    y = mouseCursorY();

    for (i = 0; i < l->count; i++)
    {
        if (inRect(&l->rows[i], x, y))
        {
            xrMenuItemGet(i, &item);
            return item.header || item.disabled || item.content ? XRMENU_HIT_NONE : i;
        }
    }
    if (inRect(&l->closeButton, x, y)) return XRMENU_HIT_CLOSE;
    return XRMENU_HIT_NONE;
}

void xrMenuDraw(void)
{
    MenuLayout l;
    fonthandle old = fontMakeCurrent(ghDefaultFont);
    sdword i, mx = mouseCursorX(), my = mouseCursorY();
    XrMenuItem item;
    char fps[32];

    layoutMenu(&l);
    drawnLayout = l;
    drawnLayoutValid = TRUE;
    if (rndUiLayerPass)
    {   // stereo: on its own panel (xr.c), opaque over the 3D scene
        primRectSolid2(&l.panel, COL_PANEL_SOLID);
    }
    else
    {
        primRectTranslucent2(&l.panel, COL_PANEL);
    }
    primRectOutline2(&l.panel, 2, COL_BORDER);
    fontPrint(l.panel.x0 + PANEL_PAD, l.titleY, COL_TITLE, (char *)xrMenuTitle());
    snprintf(fps, sizeof(fps), "%.0f FPS", xrFramesPerSecond());
    fontPrint(l.panel.x1 - PANEL_PAD - fontWidth(fps), l.titleY, COL_TITLE, fps);

    for (i = 0; i < l.count; i++)
    {
        rectangle *r = &l.rows[i];
        xrMenuItemGet(i, &item);
        if (item.content)
        {   // (in the font the controller page uses; ours is put back after)
            xrCtlPageDrawArea(contentPage(&item), r->x0, r->y0, r->x1 - r->x0, r->y1 - r->y0 - CONTENT_GAP);
            continue;
        }
        if (item.header)
        {
            fontPrint(r->x0, r->y0 + 8, COL_HEADER, (char *)item.name);
            continue;
        }
        if (item.selected) primRectTranslucent2(r, COL_SELECTED);
        if (inRect(r, mx, my) && !item.disabled) primRectOutline2(r, 1, COL_HOVER);
        fontPrint(r->x0 + 10, r->y0 + 4, item.disabled ? COL_DISABLED : COL_NAME, (char *)item.name);
        if (item.description)
        {
            fontPrint(r->x0 + 10, r->y0 + 8 + l.lineHeight, item.disabled ? COL_DISABLED : COL_DESC,
                      (char *)item.description);
        }
    }

    primRectOutline2(&l.closeButton, inRect(&l.closeButton, mx, my) ? 2 : 1,
                     inRect(&l.closeButton, mx, my) ? COL_HOVER : COL_BORDER);
    fontPrintCentreCentreRectangle(&l.closeButton, COL_NAME, (char *)xrMenuCloseLabel());
    fontPrint(l.panel.x0 + PANEL_PAD, l.hintY, COL_HINT, (char *)xrMenuHint());

    fontMakeCurrent(old);
}

/*-----------------------------------------------------------------------------
    Hints over the finished final pass, outside the render task's own 2D part.
-----------------------------------------------------------------------------*/
static bool32 hintBegin(void)
{
    bool32 wasPrimMode = primModeEnabled;
    primModeSet2();
    rlPartDeferPass(TRUE);
    return wasPrimMode;
}

static void hintEnd(bool32 wasPrimMode)
{
    rlPartDeferPass(FALSE);
    if (!wasPrimMode) primModeClear2();
    glFlush();                          // (gl4es) submit before xr.c copies the pixels
}

void xrMenuHandsHintDraw(int rect[4])
{
    bool32 wasPrimMode = hintBegin();
    xrCtlHandsHintDraw(rect);
    hintEnd(wasPrimMode);
}

/*-----------------------------------------------------------------------------
    Hand tracking permission hint: two lines on a dark backing (as the captions
    have), in the upper part of the window, clear of the subtitles.
-----------------------------------------------------------------------------*/
void xrMenuPermissionHintDraw(int rect[4])
{
    static char *line[2] = {"Kadesh XR needs hand tracking.",
                            "Allow it in Settings > Apps > Kadesh XR > Permissions."};
    fonthandle old = fontMakeCurrent(ghDefaultFont);
    bool32 wasPrimMode;
    sdword lh = fontHeight(" ") + 4, w = max(fontWidth(line[0]), fontWidth(line[1])), i;
    rectangle r;

    r.x0 = (MAIN_WindowWidth - w) / 2 - 12;
    r.y0 = MAIN_WindowHeight / 5;
    r.x1 = r.x0 + w + 24;
    r.y1 = r.y0 + 2 * lh + 16;
    wasPrimMode = hintBegin();
    rndTextureEnable(FALSE);
    primRectTranslucent2(&r, colRGBA(0, 0, 0, 200));
    for (i = 0; i < 2; i++)
    {
        fontPrint((MAIN_WindowWidth - fontWidth(line[i])) / 2, r.y0 + 8 + i * lh, COL_NAME, line[i]);
    }
    hintEnd(wasPrimMode);
    fontMakeCurrent(old);
    rect[0] = r.x0;
    rect[1] = r.y0;
    rect[2] = r.x1;
    rect[3] = r.y1;
}

/*-----------------------------------------------------------------------------
    Hand tracking test (debug.hw.handtest, xrhand.c): in a guided round the
    step's prompt card (a PNG made by scripts/handtest/gen-assets.py: a hand
    diagram and the prompt in large type) with the status
    and live lines under it; in mode 1 the text readout alone. Centred in the
    window (on the HUD in stereo, like the FPS counter), on a dark box.
-----------------------------------------------------------------------------*/
#define CARD_W 960                  // drawn size of the 1024x512 card
#define CARD_H 480
#define BAR_H  22                   // countdown bar

static char cardLoaded[512];
static udword cardTex = TR_InvalidInternalHandle;

static int handCardTexture(const char *path)
{
    if (!path)
    {
        return 0;
    }
    if (strcmp(path, cardLoaded))
    {
        int w = 0, h = 0, n = 0;
        unsigned char *pixels;
        if (cardTex != TR_InvalidInternalHandle) trRGBTextureDelete(cardTex);
        cardTex = TR_InvalidInternalHandle;
        strncpy(cardLoaded, path, sizeof(cardLoaded) - 1);
        pixels = stbi_load(path, &w, &h, &n, 4);
        if (pixels)
        {
            cardTex = trRGBTextureCreate((color *)pixels, w, h, TRUE);
            stbi_image_free(pixels);
        }
        dbgMessagef("xrhand: card %s %dx%d %s", path, w, h, cardTex != TR_InvalidInternalHandle ? "loaded" : "FAILED");
    }
    return cardTex != TR_InvalidInternalHandle;
}

void xrHandTestDraw(void)
{
    sdword n = xrHandTestLineCount(), i, w = 0, lh, bh, x0, y0, ty, height;
    int card = handCardTexture(xrHandTestCardPath());
    rectangle r;
    fonthandle old = fontMakeCurrent(ghDefaultFont);
    static fonthandle bigFont;

    if (n <= 0)
    {
        fontMakeCurrent(old);
        return;
    }
    if (!bigFont) bigFont = frFontRegister("Arial_b17.hff");
    lh = fontHeight(" ") + 3;
    fontMakeCurrent(bigFont ? bigFont : ghDefaultFont);
    bh = fontHeight(" ") + 8;
    fontMakeCurrent(ghDefaultFont);
    float remaining = 0.0f;
    int bar = xrHandTestBar(&remaining);
    height = (card ? CARD_H + 10 : 0) + (bar ? BAR_H + 8 : 0);
    for (i = 0; i < n; i++)
    {
        int kind = XRHAND_LINE_TEXT;
        const char *text = xrHandTestLine(i, &kind);
        sdword fw;
        if (kind == XRHAND_LINE_BIG && bigFont) fontMakeCurrent(bigFont);
        fw = fontWidth((char *)text);
        fontMakeCurrent(ghDefaultFont);
        if (fw > w) w = fw;
        height += kind == XRHAND_LINE_BIG ? bh : lh;
    }
    if (card && w < CARD_W) w = CARD_W;
    x0 = (MAIN_WindowWidth - w) / 2;
    y0 = card ? (MAIN_WindowHeight - height) / 2 : MAIN_WindowHeight / 10;
    if (y0 < 8) y0 = 8;
    r.x0 = x0 - 12;
    r.y0 = y0 - 8;
    r.x1 = x0 + w + 12;
    r.y1 = y0 + height + 8;
    rndTextureEnable(FALSE);
    primRectTranslucent2(&r, colRGBA(0, 0, 0, 245));
    primRectOutline2(&r, 1, COL_BORDER);
    ty = y0;
    if (card)
    {
        bool32 blend = glIsEnabled(GL_BLEND);
        rectangle cr;
        cr.x0 = (MAIN_WindowWidth - CARD_W) / 2;
        cr.y0 = y0;
        cr.x1 = cr.x0 + CARD_W;
        cr.y1 = cr.y0 + CARD_H;
        glEnable(GL_BLEND);
        rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        rndTextureEnvironment(RTE_Modulate);
        rndTextureEnable(TRUE);
        trRGBTextureMakeCurrent(cardTex);
        primRectSolidTexturedFullRectC2(&cr, colRGBA(255, 255, 255, 255));
        rndTextureEnable(FALSE);
        if (!blend) glDisable(GL_BLEND);
        ty += CARD_H + 10;
    }
    if (bar)
    {   // countdown: yellow while preparing, red while recording, green on the result
        rectangle br;
        color c = bar == XRHAND_BAR_PREP ? colRGB(255, 200, 40) : bar == XRHAND_BAR_REC ? colRGB(255, 60, 50) :
                  colRGB(80, 220, 100);
        br.x0 = x0;
        br.y0 = ty;
        br.x1 = x0 + (sdword)(w * remaining);
        br.y1 = ty + BAR_H;
        if (br.x1 > br.x0) primRectSolid2(&br, c);
        br.x1 = x0 + w;
        primRectOutline2(&br, 1, c);
        ty += BAR_H + 8;
    }
    for (i = 0; i < n; i++)
    {
        int kind = XRHAND_LINE_TEXT;
        const char *text = xrHandTestLine(i, &kind);
        color c = kind == XRHAND_LINE_TITLE ? COL_TITLE : kind == XRHAND_LINE_PROMPT ? colRGB(120, 255, 120) :
                  kind == XRHAND_LINE_DIM ? COL_DESC : kind == XRHAND_LINE_WARN ? colRGB(255, 120, 80) :
                  kind == XRHAND_LINE_BIG ? colRGB(255, 220, 80) : COL_NAME;
        if (kind == XRHAND_LINE_BIG && bigFont)
        {
            fontMakeCurrent(bigFont);
            fontPrint((MAIN_WindowWidth - fontWidth((char *)text)) / 2, ty + 3, c, (char *)text);
            fontMakeCurrent(ghDefaultFont);
            ty += bh;
            continue;
        }
        fontPrint(x0, ty, c, (char *)text);
        ty += kind == XRHAND_LINE_BIG ? bh : lh;
    }
    fontMakeCurrent(old);
}

#endif
