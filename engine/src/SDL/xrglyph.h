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
// A label as the glyphs have it, its bottom at the given line, centred in a cell at x; and their
// L/R tag in the outer top corner of a cell (xrhandpic.c). Both need blending on.
void xrGlyphDrawLabel(const char *text, sdword x, sdword bottom, sdword width, fonthandle font);
void xrGlyphDrawTag(int left, sdword x, sdword y, sdword width);
// Draw only glyph g's drawing (no highlight, no label), size x size pixels at (x, y), in the
// current handedness. The options' CONTROLLER page (xrctlpage.c) uses the plain views.
void xrGlyphDrawSized(int g, sdword x, sdword y, sdword size);
// Connectors between two glyphs (2026-12-11, user decision), drawn as bold orange words:
// AND = both controls together, OR = either one, THEN = one after the other; a plain gap
// (XRG_SEP_NONE) between independent controls.
#define XRG_SEP_NONE ' '
#define XRG_SEP_AND  '&'
#define XRG_SEP_OR   '|'
#define XRG_SEP_THEN '>'
#define XRG_SEPARATOR_PLAIN 10 // pixels: the gap between two glyphs without a word
// Width of the column a connector needs between two glyphs (its word plus margins).
sdword xrGlyphSeparatorWidth(char kind);
// Draw connector kind in a column of the given width at (x, y) (y: the glyphs' top).
void xrGlyphDrawSeparator(char kind, sdword x, sdword y, sdword width);

#endif

#endif
