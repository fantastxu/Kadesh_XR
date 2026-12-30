// Pictures of hands for the bare hands' help (AU-6, Docs/aura-port-plan.md): what xrglyph.h's
// drawings are for the controllers. Photo-like PNGs in handpics/, put into the program by the
// build; scripts/import-hand-pictures.py makes them.
#ifndef ___XRHANDPIC_H
#define ___XRHANDPIC_H

// One embedded file (the build's xrhandpic_png.c); the list ends with name 0.
typedef struct
{
    const char *name;           // file name without .png
    const unsigned char *data;
    unsigned size;
} XrHandPng;
extern const XrHandPng xrHandPngs[];

#include "font.h"
#include "Types.h"

#define XRHANDPIC_SIZE       160    // pixels: the picture; hands need more than the glyphs' 128
#define XRHANDPIC_SIZE_SMALL 128    // where two must fit beside the build manager
#define XRHANDPIC_LABEL      24     // pixels: the label's row under it

// Picture id, -1 if there is none. picture: "PINCH", "FIST_DRAG" ...; arrow: which way it moves
// ("LRUD", "LR", "PULL" ...), NULL for the usual ones (the tables are in xrhandpic.c and Tutor.c).
int xrHandPicFind(const char *picture, const char *arrow);

// Draw picture id as the left or right hand with its top-left corner at (x, y), size x size
// pixels. pulse: 0-255, the arrows' and rings' pulse. label: drawn in the row under the picture,
// with the L/R tag in the outer top corner; NULL for the plain picture. Loaded at the first use.
void xrHandPicDraw(int id, bool32 left, sdword x, sdword y, sdword size, sdword pulse, const char *label, fonthandle font);
void xrHandPicsUnload(void);

#endif
