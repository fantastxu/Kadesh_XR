/*=============================================================================
    Name    : rlpart.h
    Purpose : Render layer (3B stage C) particles and trails: billboard sprites and
              trail lines queued and drawn in a few native draws instead of one gl4es
              draw each (rlpart.c).
=============================================================================*/

#ifndef ___RLPART_H
#define ___RLPART_H

#include "Types.h"

// Start a billboard system or a trail. Returns FALSE if the render layer can't take it
// (not enabled, no native drawing, lighting or fog on): the caller then draws the old way.
bool32 rlPartBegin(void);
// One sprite: centre in eye (camera) space, corners (x, y) in the plane facing the eye,
// texture coordinates per corner, colour. Drawn with the texture bound now and the alpha
// test on now; blendMode 0 blending off, 1 alpha, 2 additive. biasMode: the old path's
// second, additive pass with the bias colour: 0 none, 1 with the texture whitened
// (partBindAlternate), 2 with the texture itself.
void rlPartQuad(const real32 centre[3], const real32 corners[4][2], const real32 uv[4][2],
                const real32 color[4], const real32 bias[3], sdword biasMode, sdword blendMode);
// Lines (GL_LINES pairs: n points, n even) in the current model-view's space, colour per
// point, blendMode as for sprites; drawn with the depth writing and alpha test on now.
void rlPartLines(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                 real32 lineWidth);
// End of the system or trail: draws what is queued, unless deferred.
void rlPartEnd(void);
// Deferred (rndMainViewRenderFunction, over its render list): the queue carries over and
// is drawn by rlPartFlush just before anything else draws (gl4es calls it at its draw
// entry points, rlNativeBegin for the render layer's own). Turning it off flushes.
void rlPartDefer(bool32 on);
void rlPartFlush(void);
bool32 rlPartPending(void);   // anything queued

#endif
