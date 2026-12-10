/*=============================================================================
    Name    : rlbg.h
    Purpose : Render layer (3B stage D) background: the mission's backdrop (BTG.c: its
              polygons and star sprites) and the random 3D stars (render.c), from static
              vertex buffers in native draws, both eyes at once (rlbg.c).
=============================================================================*/

#ifndef ___RLBG_H
#define ___RLBG_H

#include "Types.h"

// The backdrop's polygons, as triangles (3 vertices each, in the old index order).
// weight: the vertex's alpha * brightness (the colour is worked out from it, the fade and
// the clear colour in the shader, as btgColorVertices does).
typedef struct
{
    real32 x, y, z;
    ubyte  r, g, b, pad;
    real32 weight;
}
rlBgPolyVertex;

// A backdrop star sprite's corners, as two triangles (6 vertices), with its colour.
typedef struct
{
    real32 x, y, z, u, v;
    ubyte  r, g, b, a;
}
rlBgTexVertex;

// TRUE if the render layer draws the background now (switched on, native drawing; on
// Android debug.hw.rlbg is read again twice a second). FALSE: the old paths.
bool32 rlBgReady(void);

// The backdrop for key (BTG.c changes it at each load): TRUE if it is set already.
bool32 rlBgBtgHas(udword key);
// Set the backdrop for key: n polygon vertices; nStars sprites (6 vertices each) and their
// textures (the game's texture names).
void rlBgBtgSet(udword key, const rlBgPolyVertex *verts, sdword n,
                const rlBgTexVertex *stars, const udword *textures, sdword nStars);
// Draw the polygons (with the GL state set now: blending off, no depth test) with this
// fade (0-255) and clear colour bytes, as btgColorVertices would colour them.
void rlBgBtgDrawPolys(sdword fade, const ubyte bg[4]);
// Draw the star sprites (with the GL state set now: additive blending, texturing on).
void rlBgBtgDrawStars(void);

// The random 3D stars (render.c's star array: colour bytes, then position), set once.
void rlBgStarsSet(const void *c4ub_v3f, sdword n);
// Draw stars first..first + count - 1 as points of this size (with the GL state set now).
// FALSE if not set: the caller draws them the old way.
bool32 rlBgStarsDraw(sdword first, sdword count, real32 pointSize);

#endif
