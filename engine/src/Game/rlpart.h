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
// (not enabled, no native drawing, lighting, fog or clip plane 0 on): the caller then draws
// the old way.
bool32 rlPartBegin(void);
// The same for the 3D primitives (prim3d.c: lines, circles, points, billboard squares);
// also FALSE if HW_RL_PRIM=0 (debug.hw.rlprim, read again twice a second on Android).
bool32 rlPartPrimBegin(void);
// The same for nebulae, dust clouds and the hyperspace windows (Nebulae.c, Clouds.c, HS.c);
// also FALSE if HW_RL_NEB=0 (debug.hw.rlneb, read again twice a second on Android).
// rlPartNebOn: that switch alone (rlmesh.c's clip plane for ships in hyperspace follows it).
bool32 rlPartNebBegin(void);
bool32 rlPartNebOn(void);
// One sprite: centre in eye (camera) space, corners (x, y) in the plane facing the eye,
// texture coordinates per corner, colour. Drawn with the texture bound now and the alpha
// test on now; blendMode 0 blending off, 1 alpha, 2 additive. biasMode: the old path's
// second, additive pass with the bias colour: 0 none, 1 with the texture whitened
// (partBindAlternate), 2 with the texture itself.
void rlPartQuad(const real32 centre[3], const real32 corners[4][2], const real32 uv[4][2],
                const real32 color[4], const real32 bias[3], sdword biasMode, sdword blendMode);
// A sprite of an untextured system (partCircleSolid3: a triangle fan, nSlices around plus
// the closing point at the top), centre in eye space, in the plane facing the eye; colour,
// blendMode as rlPartQuad; drawn with the alpha test on now. uv NULL: untextured; else
// with the texture bound now, sampled at this one coordinate for every vertex (with
// texturing left on, the old fan samples it at the current texture coordinate).
void rlPartFan(const real32 centre[3], real32 radius, sdword nSlices, const real32 color[4], sdword blendMode,
               const real32 *uv);
// Lines (GL_LINES pairs: n points, n even) in the current model-view's space, colour per
// point, blendMode as for sprites; drawn with the depth writing and alpha test on now.
void rlPartLines(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                 real32 lineWidth);
// Triangles (n vertices, 3 per triangle) in the current model-view's space, colour per
// vertex, untextured; blendMode as for sprites; back faces culled if cull; drawn with the
// alpha test on now (near ships' ribbon trails, Trails.c).
void rlPartTriangles(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                     bool32 depthMask, bool32 cull);
// Blending on now as the queue's blendMode (0 off, 1 alpha, 2 additive: the two blend
// functions rndAdditiveBlends sets), or -1 if it is another one.
sdword rlPartBlendNow(void);
// Capital ships' engine glows (trailDrawCapitalGlow). It sets rlPartSpecCapture around its
// meshRender; meshSpecObjectRender (Mesh.c) then queues the triangles with their
// CPU-computed specular colours through rlPartTriangles, if rlPartBegin and the GL state
// allow, else draws them the old way.
extern bool32 rlPartSpecCapture;
// Points (point systems: GL_POINTS, square, size in pixels), in the current model-view's
// space, colour per point, blendMode as for sprites; drawn with the depth writing and
// alpha test on now.
void rlPartPoints(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                  real32 pointSize);
// Mesh particles (partRenderMeshSystem). It sets rlPartMeshCapture, after
// rlPartMeshBegin returned TRUE, around its mesh draws; meshObjectRender and
// meshMorphedObjectRender then hand each material run to the queue: rlPartMeshRunState
// takes the GL state now (FALSE: not the queue's, the object is drawn the old way) and
// rlPartMeshTriangles queues triangles in the model-view's space (n vertices, uv NULL
// if untextured).
typedef struct
{
    sdword texture, alphaFunc, depthMask, cull;
    real32 alphaRef;
    real32 modelview[16];
    ubyte color[4];
    ubyte blend, untextured;
    ubyte replace;              // texture environment GL_REPLACE (rlPartMeshRunStateEnv only)
}
rlPartMeshRun;
extern bool32 rlPartMeshCapture;
bool32 rlPartMeshBegin(void);
bool32 rlPartMeshRunState(rlPartMeshRun *run, bool32 texCoords);
// the same, also taking texture environment GL_REPLACE (run->replace: the caller makes the
// colour white, alpha its own for textures without alpha)
bool32 rlPartMeshRunStateEnv(rlPartMeshRun *run, bool32 texCoords, bool32 replaceOk);
void rlPartMeshTriangles(const rlPartMeshRun *run, const real32 (*positions)[3], const real32 (*uv)[2], sdword n);
// 2D (prim2d.c, font.c, mouse.c): rlPart2DBegin takes the GL state now (texture bound if
// texturing is on, environment modulate or replace, the game's own blending, alpha test,
// depth writes, culling, model-view); FALSE if the render layer can't take it (also if
// HW_RL_2D=0: debug.hw.rl2d, read again twice a second on Android). rlPart2DAdd then
// queues vertices (x, y, z = 0) in that model-view's space: GL_TRIANGLES, GL_LINES (size:
// line width, 0 the current one) or GL_POINTS (size: point size, 0 the current one), colour
// per vertex, uv NULL for none (with texturing on: the current texture coordinate).
// rlPart2DTexture changes the texture of what follows (another one of the same format: the
// font's pages). End with rlPartEnd.
bool32 rlPart2DOn(void);
bool32 rlPart2DBegin(void);
void rlPart2DTexture(udword texture);
void rlPart2DAdd(udword primitive, const real32 (*xy)[2], const ubyte (*colors)[4], const real32 (*uv)[2],
                 sdword n, real32 size);
// Full-screen and front-end bitmaps (FEReg.c's ferDraw, HorseRace.c's loading screen): one
// textured quad, its four corners as a GL_TRIANGLE_STRIP (xy in the model-view's space,
// z = 0; uv per corner), drawn like glDrawArrays with the texture bound now and the current
// colour, under rlPart2DBegin's conditions. FALSE (draw it the old way) if the queue can't
// take it or HW_RL_UI=0 (debug.hw.rlui, read again twice a second on Android).
bool32 rlPartUIQuad(const real32 xy[8], const real32 uv[8]);
// Immediate mode (3B D-8): the glBegin/glEnd draws left outside the other items (NIS fades,
// static, letterbox bars, the subtitle bar, the controller's laser, move-to lines, small
// asteroids, the sensors manager's nebula strands). rlPartImmBegin takes the GL state now
// (twoD: 2D with the game's own blending, as rlPart2DBegin; else 3D like the effects: no
// texturing, blending off or one of rndAdditiveBlends's) and returns FALSE (draw with
// glBegin) if the queue can't take it or HW_RL_NIS=0 (debug.hw.rlnis, read again twice a
// second on Android). Then colours, texture coordinates and vertices as between glBegin
// and glEnd, and rlPartImmEnd (queues them; the current colour and texture coordinate as
// glEnd leaves them). The RL_IMM_* macros pick the path by a flag the caller keeps.
bool32 rlPartNisOn(void);
bool32 rlPartImmBegin(udword mode, bool32 twoD);
void rlPartImmColor4f(real32 r, real32 g, real32 b, real32 a);
void rlPartImmTexCoord2f(real32 u, real32 v);
void rlPartImmVertex3f(real32 x, real32 y, real32 z);
void rlPartImmEnd(void);
#define RL_IMM_BEGIN(imm, mode, twoD)   do { (imm) = rlPartImmBegin(mode, twoD); if (!(imm)) glBegin(mode); } while (0)
#define RL_IMM_END(imm)                 do { if (imm) rlPartImmEnd(); else glEnd(); } while (0)
#define RL_IMM_COLOR3UB(imm, r, g, b)   do { if (imm) rlPartImmColor4f((r) / 255.0f, (g) / 255.0f, (b) / 255.0f, 1.0f); \
                                             else glColor3ub(r, g, b); } while (0)
#define RL_IMM_COLOR4UB(imm, r, g, b, a) do { if (imm) rlPartImmColor4f((r) / 255.0f, (g) / 255.0f, (b) / 255.0f, (a) / 255.0f); \
                                             else glColor4ub(r, g, b, a); } while (0)
#define RL_IMM_COLOR4F(imm, r, g, b, a) do { if (imm) rlPartImmColor4f(r, g, b, a); else glColor4f(r, g, b, a); } while (0)
#define RL_IMM_TEXCOORD2F(imm, u, v)    do { if (imm) rlPartImmTexCoord2f(u, v); else glTexCoord2f(u, v); } while (0)
#define RL_IMM_VERTEX2F(imm, x, y)      do { if (imm) rlPartImmVertex3f(x, y, 0.0f); else glVertex2f(x, y); } while (0)
#define RL_IMM_VERTEX3F(imm, x, y, z)   do { if (imm) rlPartImmVertex3f(x, y, z); else glVertex3f(x, y, z); } while (0)
#define RL_IMM_VERTEX3FV(imm, p)        do { const GLfloat *rlImmP_ = (const GLfloat *)(p); \
                                             if (imm) rlPartImmVertex3f(rlImmP_[0], rlImmP_[1], rlImmP_[2]); \
                                             else glVertex3fv(rlImmP_); } while (0)
// A 2D quad with GL lighting on (the loading screen's progress bar): FALSE (draw it the old
// way) unless the queue can take it (as rlPart2DBegin, HW_RL_NIS on) and the lighting is
// what this works out (no colour material, at most lights 0 and 1, directional). Else
// color is its lit colour (one for the whole quad; xy: its first three corners, for its
// facing under two-sided lighting), to be queued with rlPart2DAdd and rlPartEnd.
bool32 rlPart2DLitBegin(const real32 (*xy)[2], ubyte color[4]);
// What is queued from now on is drawn shifted by (dx, dy) in the right eye's NDC when a
// one-pass eye pass draws both eyes (render.c's rndXrAnchor2D: 2D at a point of the 3D
// scene, projected with the left eye's matrices). 0, 0 for none.
void rlPart2DEyeOffset(real32 dx, real32 dy);
// End of the system or trail: draws what is queued, unless deferred.
void rlPartEnd(void);
// Deferred (rndMainViewRenderFunction, over its render list): the queue carries over and
// is drawn by rlPartFlush just before anything else draws (gl4es calls it at its draw
// entry points, rlNativeBegin for the render layer's own). Turning it off flushes.
void rlPartDefer(bool32 on);
// Deferred over a whole render pass (render.c: the full passes, the eye passes), so 2D
// drawing in a row goes in a few draws; rlPartDefer(FALSE) inside doesn't end it. Turning
// it off flushes. In gl4es builds glinc.h makes texture changes, framebuffer binds and
// glFlush/glFinish flush the queue first.
void rlPartDeferPass(bool32 on);
void rlPartFlush(void);
bool32 rlPartPending(void);   // anything queued
// vertex buffers the queue's flushes go through (rlpart.c), for the perf log
sdword rlPartBufferCount(void);
double rlPartBufferBytes(void);

#endif
