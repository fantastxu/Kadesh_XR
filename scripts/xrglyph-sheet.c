// Offline contact sheet of the controller glyphs (engine/src/SDL/xrglyph.c), rasterized by the
// same code the game uses. Built and run by scripts/xrglyph-sheet.sh.
//
// Output (in the directory given as the only argument):
//   sheet.png        one row per glyph: right-handed (pulse high, pulse low, 2x at high),
//                    then left-handed (same three); background = the tutorial text box colour
//   <name>-<R|L>.png each glyph at 128 px, highlight full, transparent background
//   sheet.txt        row order, labels and label corners (the labels are drawn by the game font)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include "xrglyph.h"

#define S XRG_SIZE
#define PAD 8

static void over(unsigned char *dst, const unsigned char *src, float opacity)
{
    float a = src[3] / 255.0f * opacity, da = dst[3] / 255.0f, oa = a + da * (1.0f - a);
    int c;
    if (oa <= 0.0f) return;
    for (c = 0; c < 3; c++)
        dst[c] = (unsigned char)((src[c] * a + dst[c] * da * (1.0f - a)) / oa + 0.5f);
    dst[3] = (unsigned char)(oa * 255.0f + 0.5f);
}

// Put the glyph (base, then highlight at `opacity`) at (x, y) of the sheet, scaled by `zoom`.
static void put(unsigned char *sheet, int sw, int x, int y, int zoom,
                const unsigned char *base, const unsigned char *hl, float opacity)
{
    int i, j;
    for (j = 0; j < S * zoom; j++)
        for (i = 0; i < S * zoom; i++)
        {
            unsigned char *d = &sheet[((y + j) * sw + x + i) * 4];
            int k = ((j / zoom) * S + i / zoom) * 4;
            over(d, &base[k], 1.0f);
            over(d, &hl[k], opacity);
        }
}

int main(int argc, char **argv)
{
    int sw = PAD + 2 * (S + PAD + S + PAD + 2 * S + PAD) + PAD, sh = PAD + XRG_COUNT * (2 * S + PAD);
    unsigned char *sheet, *base, *hl, *one;
    char path[1024];
    FILE *txt;
    int g, lh, i;

    if (argc != 2)
    {
        fprintf(stderr, "usage: %s <output dir>\n", argv[0]);
        return 2;
    }
    sheet = (unsigned char *)calloc((size_t)sw * sh, 4);
    base = (unsigned char *)malloc(S * S * 4);
    hl = (unsigned char *)malloc(S * S * 4);
    one = (unsigned char *)malloc(S * S * 4);
    for (i = 0; i < sw * sh; i++)
    {   // the tutorial text box: rgba(0, 0, 64, 192) over a dark HUD
        sheet[i * 4 + 0] = 2; sheet[i * 4 + 1] = 2; sheet[i * 4 + 2] = 52; sheet[i * 4 + 3] = 255;
    }
    snprintf(path, sizeof(path), "%s/sheet.txt", argv[1]);
    txt = fopen(path, "w");
    for (g = 0; g < XRG_COUNT; g++)
    {
        for (lh = 0; lh < 2; lh++)
        {
            int x = PAD + lh * (S + PAD + S + PAD + 2 * S + PAD), y = PAD + g * (2 * S + PAD);
            if (!xrGlyphRasterize(g, lh, S, base, hl))
            {
                fprintf(stderr, "glyph %s (%s) failed\n", xrGlyphName(g), lh ? "left" : "right");
                return 1;
            }
            put(sheet, sw, x, y, 1, base, hl, 1.0f);
            put(sheet, sw, x, y + S, 1, base, hl, 0.0f);
            put(sheet, sw, x + S + PAD, y, 2, base, hl, 1.0f);
            memset(one, 0, S * S * 4);
            for (i = 0; i < S * S; i++)
            {
                over(&one[i * 4], &base[i * 4], 1.0f);
                over(&one[i * 4], &hl[i * 4], 1.0f);
            }
            snprintf(path, sizeof(path), "%s/%s-%s.png", argv[1], xrGlyphName(g), lh ? "L" : "R");
            stbi_write_png(path, S, S, 4, one, S * 4);
        }
        if (txt != NULL)
            fprintf(txt, "%d %s \"%s\" labelRight %d %d\n", g, xrGlyphName(g), xrGlyphLabel(g),
                    xrGlyphLabelRight(g, 0), xrGlyphLabelRight(g, 1));
    }
    if (txt != NULL) fclose(txt);
    snprintf(path, sizeof(path), "%s/sheet.png", argv[1]);
    if (!stbi_write_png(path, sw, sh, 4, sheet, sw * 4)) return 1;
    printf("%s (%d x %d)\n", path, sw, sh);
    return 0;
}
