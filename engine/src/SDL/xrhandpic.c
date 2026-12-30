/*=============================================================================
    Name    : xrhandpic.c
    Purpose : Pictures of hands for the tutorial and the first start's hint. See xrhandpic.h.

    A picture is two layers, the hand and what is drawn over it (arrows, rings:
    these pulse). The files are all right hands; a left hand is the mirrored
    file. That turns "to the right" into "to the left", so a thumb's swipe takes
    the other file for the left hand.

    Each layer is resampled here to the very size it is drawn at, so a texture's
    pixels fall on the window's: as sharp as it gets, and nothing to shimmer.
    Straight alpha, drawn like the controller glyphs (xrglyph.c).
=============================================================================*/

#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "xrhandpic.h"

#include "Color.h"
#include "Debug.h"
#include "glinc.h"
#include "prim2d.h"
#include "render.h"
#include "stb_image.h"
#include "texreg.h"
#include "xrglyph.h"

#define PULSE_LOW 140           // the arrows' opacity at the pulse's low point

static const struct
{
    const char *picture, *arrow;
    const char *hand[2];        // files, without "_hand": right, left (mirrored)
    const char *over[2];        // files, without "_overlay"; NULL: none
} pics[] =
{
#define BOTH(name) { name, name }
    { "PINCH",           NULL,        BOTH("index_pinch"),            BOTH("index_pinch") },
    { "PINCH_DRAG",      NULL,        BOTH("index_pinch_drag"),       BOTH("index_pinch_drag") },
    { "MIDDLE",          NULL,        BOTH("middle_pinch"),           BOTH("middle_pinch") },
    { "MIDDLE_DRAG",     NULL,        BOTH("middle_pinch_drag"),      BOTH("middle_pinch_drag") },
    { "MIDDLE_DRAG",     "LRUD",      BOTH("middle_pinch_drag"),      BOTH("middle_pinch_drag") },
    { "MIDDLE_DRAG",     "LR",        BOTH("middle_pinch_drag"),      BOTH("middle_pinch_drag_lr") },
    { "MIDDLE_DRAG",     "U",         BOTH("middle_pinch_drag"),      BOTH("middle_pinch_drag_u") },
    { "MIDDLE_DRAG",     "D",         BOTH("middle_pinch_drag"),      BOTH("middle_pinch_drag_d") },
    { "MIDDLE_PUSHPULL", "PULL+PUSH", BOTH("middle_pinch_push_pull"), BOTH("middle_pinch_push_pull") },
    { "MIDDLE_PUSHPULL", "PULL",      BOTH("middle_pinch_push_pull"), BOTH("middle_pinch_pull") },
    { "MIDDLE_PUSHPULL", "PUSH",      BOTH("middle_pinch_push_pull"), BOTH("middle_pinch_push") },
    { "FIST_DRAG",       "LRUD",      BOTH("fist_drag"),              BOTH("fist_drag") },
    { "FIST_DRAG",       "LR",        BOTH("fist_drag"),              BOTH("fist_drag_lr") },
    { "FIST_DRAG",       "U",         BOTH("fist_drag"),              BOTH("fist_drag_u") },
    { "FIST_DRAG",       "D",         BOTH("fist_drag"),              BOTH("fist_drag_d") },
    { "FIST_PUSHPULL",   "PULL+PUSH", BOTH("fist_push_pull"),         BOTH("fist_push_pull") },
    { "FIST_PUSHPULL",   "PULL",      BOTH("fist_push_pull"),         BOTH("fist_pull") },
    { "FIST_PUSHPULL",   "PUSH",      BOTH("fist_push_pull"),         BOTH("fist_push") },
    { "THUMB_TAP",       NULL,        BOTH("thumb_tap"),              BOTH("thumb_tap") },
    { "THUMB_FORWARD",   "FORWARD",   BOTH("thumb_swipe_forward"),    BOTH("thumb_swipe_forward") },
    { "THUMB_BACK",      "BACK",      BOTH("thumb_swipe_back"),       BOTH("thumb_swipe_back") },
    { "THUMB_RIGHT",     "RIGHT",     { "thumb_swipe_right", "thumb_swipe_left" }, { "thumb_swipe_right", "thumb_swipe_left" } },
    { "PALM_UP",         NULL,        BOTH("palm_up"),                BOTH(NULL) },
    { "PALM_DOWN",       NULL,        BOTH("palm_down"),              BOTH(NULL) },
    { "PALM_FACE_PINCH", NULL,        BOTH("palm_to_face_pinch"),     BOTH("palm_to_face_pinch") },
    { "POKE",            NULL,        BOTH("point"),                  BOTH(NULL) },
#undef BOTH
};
#define PIC_COUNT ((int)(sizeof(pics) / sizeof(pics[0])))

static struct
{
    sdword size;                // 0: not loaded
    udword tex[2];              // hand, over it; TR_InvalidInternalHandle: none
} loaded[PIC_COUNT][2];         // [id][left]

int xrHandPicFind(const char *picture, const char *arrow)
{
    int i;
    for (i = 0; i < PIC_COUNT; i++)
    {
        if (strcmp(pics[i].picture, picture) == 0 &&
            (arrow == NULL ? pics[i].arrow == NULL : pics[i].arrow != NULL && strcmp(pics[i].arrow, arrow) == 0))
        {
            return i;
        }
    }
    return -1;
}

// w x h RGBA (straight alpha) averaged down to size x size, weighted with alpha so that clear
// pixels don't tint the edges.
static void resample(const ubyte *src, int w, int h, bool32 mirror, int size, ubyte *out)
{
    int x, y, sx, sy, c;

    for (y = 0; y < size; y++)
    {
        const real32 y0 = (real32)y * h / size, y1 = (real32)(y + 1) * h / size;
        for (x = 0; x < size; x++)
        {
            const real32 x0 = (real32)x * w / size, x1 = (real32)(x + 1) * w / size;
            ubyte *o = &out[(y * size + (mirror ? size - 1 - x : x)) * 4];
            real32 sum[4] = {0.0f, 0.0f, 0.0f, 0.0f}, area = 0.0f;

            for (sy = (int)y0; sy < h && sy < y1; sy++)
            {
                const real32 wy = min(y1, sy + 1.0f) - max(y0, (real32)sy);
                for (sx = (int)x0; sx < w && sx < x1; sx++)
                {
                    const real32 weight = wy * (min(x1, sx + 1.0f) - max(x0, (real32)sx));
                    const ubyte *s = &src[(sy * w + sx) * 4];
                    for (c = 0; c < 3; c++) sum[c] += weight * s[3] * s[c];
                    sum[3] += weight * s[3];
                    area += weight;
                }
            }
            for (c = 0; c < 3; c++) o[c] = sum[3] > 0.0f ? (ubyte)(sum[c] / sum[3] + 0.5f) : 0;
            o[3] = area > 0.0f ? (ubyte)(sum[3] / area + 0.5f) : 0;
        }
    }
}

static udword textureLoad(const char *name, const char *layer, bool32 mirror, int size)
{
    char file[64];
    const XrHandPng *png;
    ubyte *pixels, *out;
    int w, h, n;
    udword tex = TR_InvalidInternalHandle;

    if (name == NULL) return tex;
    SDL_snprintf(file, sizeof(file), "%s_%s", name, layer);
    for (png = xrHandPngs; png->name != NULL && strcmp(png->name, file) != 0; png++) {}
    pixels = png->name != NULL ? stbi_load_from_memory(png->data, (int)png->size, &w, &h, &n, 4) : NULL;
    out = (ubyte *)malloc((size_t)size * size * 4);
    if (pixels != NULL && out != NULL)
    {
        resample(pixels, w, h, mirror, size, out);
        tex = trRGBTextureCreate((color *)out, size, size, TRUE);
    }
    else
    {
        dbgMessagef("xrhandpic: can't load %s", file);
    }
    free(out);
    stbi_image_free(pixels);
    return tex;
}

static void unload(int id, int left)
{
    int layer;
    if (loaded[id][left].size == 0) return;
    for (layer = 0; layer < 2; layer++)
    {
        if (loaded[id][left].tex[layer] != TR_InvalidInternalHandle) trRGBTextureDelete(loaded[id][left].tex[layer]);
    }
    loaded[id][left].size = 0;
}

void xrHandPicsUnload(void)
{
    int id;
    for (id = 0; id < PIC_COUNT; id++)
    {
        unload(id, 0);
        unload(id, 1);
    }
}

void xrHandPicDraw(int id, bool32 left, sdword x, sdword y, sdword size, sdword pulse, const char *label, fonthandle font)
{
    bool32 blend = glIsEnabled(GL_BLEND);
    rectangle rect;

    if (id < 0 || id >= PIC_COUNT || size <= 0) return;
    left = left ? 1 : 0;
    if (loaded[id][left].size != size)
    {
        Uint32 t0 = SDL_GetTicks();
        unload(id, left);
        loaded[id][left].tex[0] = textureLoad(pics[id].hand[left], "hand", left, size);
        loaded[id][left].tex[1] = textureLoad(pics[id].over[left], "overlay", left, size);
        loaded[id][left].size = size;
        dbgMessagef("xrhandpic: %s %s, %d px, loaded in %u ms", left ? "left" : "right", pics[id].picture,
                    (int)size, SDL_GetTicks() - t0);
    }
    if (pulse < 0) pulse = 0;
    if (pulse > 255) pulse = 255;
    rect.x0 = x;
    rect.y0 = y;
    rect.x1 = x + size;
    rect.y1 = y + size;

    glEnable(GL_BLEND);
    rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rndTextureEnvironment(RTE_Modulate);
    if (loaded[id][left].tex[0] != TR_InvalidInternalHandle)
    {
        trRGBTextureMakeCurrent(loaded[id][left].tex[0]);
        primRectSolidTexturedFullRectC2(&rect, colRGBA(255, 255, 255, 255));
    }
    if (loaded[id][left].tex[1] != TR_InvalidInternalHandle)
    {
        trRGBTextureMakeCurrent(loaded[id][left].tex[1]);
        primRectSolidTexturedFullRectC2(&rect, colRGBA(255, 255, 255, PULSE_LOW + pulse * (255 - PULSE_LOW) / 255));
    }
    if (label != NULL)
    {
        // (the far hand of a push or pull is in the top corner: its tag goes to the bottom one)
        xrGlyphDrawTag(left, x, strstr(pics[id].picture, "PUSHPULL") ? y + size - 24 : y, size);
        // a little wider than the picture: "NEXT FORMATION"
        xrGlyphDrawLabel(label, x - 10, y + size + XRHANDPIC_LABEL, size + 20, font);
    }
    rndTextureEnable(FALSE);
    if (!blend) glDisable(GL_BLEND);
}
