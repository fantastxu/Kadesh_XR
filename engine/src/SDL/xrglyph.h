// Controller glyphs (T-2, Docs/controller-ui-plan.md 4.4): our own vector drawings of the Quest
// controllers, rasterized at load with nanosvg and drawn through the 2D path. Used by the
// tutorial in place of the mouse/keyboard images.
#ifndef ___XRGLYPH_H
#define ___XRGLYPH_H

#include "xrglyph_svg.h"

#define XRG_SIZE 128           // pixels: the drawings' size and the textures' size

// Rasterize glyph g for one handedness into two size x size RGBA images (straight alpha):
// base = the controller with the part to press in orange, plus arrows and the L/R tag;
// hilite = that part brightened, with a glow around it, transparent elsewhere (drawn over
// base, its opacity pulsing). size must be a multiple of XRG_SIZE / 2. Returns 0 on failure.
// No game dependencies: also used by the offline contact sheet (scripts/xrglyph-sheet.sh).
int xrGlyphRasterize(int g, int leftHanded, int size, unsigned char *base, unsigned char *hilite);

// Glyph id from its lower-case name ("rotate", "click", ...), -1 if unknown.
int xrGlyphFromName(const char *name);
const char *xrGlyphName(int g);
// The word drawn under the drawing in the game font (centred), and the head-side bottom corner
// for that handedness (only the offline contact sheet places it there).
const char *xrGlyphLabel(int g);
int xrGlyphLabelRight(int g, int leftHanded);
// Whether glyph g shows the left controller (else the right) for that handedness.
int xrGlyphOnLeftController(int g, int leftHanded);

#ifndef XRGLYPH_OFFLINE

#include "font.h"
#include "Types.h"

// The glyphs replace the tutorial's mouse/keyboard images: always in the XR build; elsewhere
// only as a debug preview, with the environment variable HW_XR_GLYPHS set ("1", or "left" for
// the left-handed variants).
int xrGlyphEnabled(void);
// Left-handed mode: the XR setting (xrLeftHanded) or HW_XR_GLYPHS=left on other platforms.
int xrGlyphLeftHanded(void);

// Rasterize every glyph in both handedness variants into textures / free them.
void xrGlyphsLoad(void);
void xrGlyphsUnload(void);

// Draw glyph g with its top-left corner at (x, y), XRG_SIZE square, in the current handedness.
// pulse: 0-255 opacity of the highlight layer. font: the label's font (0: the default font).
void xrGlyphDraw(int g, sdword x, sdword y, sdword pulse, fonthandle font);
// Draw a separator between two glyphs in a column of the given width at (x, y) (y: the glyphs'
// top): '+' = both controls together, '/' = either one. Other kinds draw nothing.
#define XRG_SEPARATOR_GAP 40   // pixels: the column a separator needs between two glyphs
void xrGlyphDrawSeparator(char kind, sdword x, sdword y, sdword width);

#endif

#endif
