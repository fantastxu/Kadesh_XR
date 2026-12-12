/*=============================================================================
    Name    : prim2d.c
    Purpose : Functions to draw 2D primitives.

    Created 6/26/1997 by lmoloney
    Copyright Relic Entertainment, Inc.  All rights reserved.
=============================================================================*/

#include "prim2d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "Debug.h"
#include "FastMath.h"
#include "glinc.h"
#include "render.h"
#include "rglu.h"
#include "rlpart.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif

#ifdef _WIN32
    #include <windows.h>
#endif

/*=============================================================================
    Data:
=============================================================================*/
sdword primModeEnabled = FALSE;
ubyte primAlphaScale = 255;

/*-----------------------------------------------------------------------------
    Render layer (3B stage D-5): the primitives go into the particle queue (rlpart.c) when
    rlPart2DBegin allows (native drawing, HW_RL_2D / debug.hw.rl2d not 0, a texture
    environment and format it can draw): the same vertices and colours (primColor3ub /
    primColor4ub's), strips, fans and loops split into triangles and lines as gl4es does
    when it merges them, drawn with the game's own blending. Within a deferred pass
    (rlPartDeferPass, render.c) they wait for the next draw that isn't the queue's, so the
    2D drawing in a row goes in a few native draws. The state the old paths leave behind
    (current colour, blending, shade model) is made the same way; gl4es ignores
    GL_LINE_SMOOTH and the shade model (always smooth), so those aren't the queue's.
-----------------------------------------------------------------------------*/
#define P2D_MAX     1024

static real32 p2dXY[P2D_MAX][2];
static ubyte p2dCol[P2D_MAX][4];
static real32 p2dUV[P2D_MAX][2];
static real32 p2dOutXY[P2D_MAX * 3][2];
static ubyte p2dOutCol[P2D_MAX * 3][4];
static real32 p2dOutUV[P2D_MAX * 3][2];

#ifdef HW_ENABLE_XR
#define P2D_COUNT(what)     xrPerfCount(what, 1)
#else
#define P2D_COUNT(what)
#endif

// alpha as primColor3ub / primColor4ub set it
#define P2D_A3              ((ubyte)(primAlphaScale == 255 ? 255 : primAlphaScale))
#define P2D_A4(a)           ((ubyte)(((a) * primAlphaScale + 127) / 255))

// vertex i: position (GL coordinates), colour
static void p2dV(sdword i, real32 x, real32 y, ubyte r, ubyte g, ubyte b, ubyte a)
{
    p2dXY[i][0] = x;
    p2dXY[i][1] = y;
    p2dCol[i][0] = r;
    p2dCol[i][1] = g;
    p2dCol[i][2] = b;
    p2dCol[i][3] = a;
}

static void p2dOut(sdword o, sdword i, bool32 uv)
{
    p2dOutXY[o][0] = p2dXY[i][0];
    p2dOutXY[o][1] = p2dXY[i][1];
    memcpy(p2dOutCol[o], p2dCol[i], 4);
    if (uv)
    {
        p2dOutUV[o][0] = p2dUV[i][0];
        p2dOutUV[o][1] = p2dUV[i][1];
    }
}

// queues vertices 0..n-1 drawn as mode (as gl4es splits strips, fans and loops when it
// merges them), texture coordinates p2dUV if uv; size: line width / point size, 0 the
// current one
static void p2dEmit(GLenum mode, sdword n, bool32 uv, real32 size)
{
    sdword i, o = 0;
    udword prim;

    switch (mode)
    {
        case GL_TRIANGLE_STRIP:
            for (i = 0; i + 2 < n; i++)
            {   // odd triangles reversed, as GL orders them
                p2dOut(o++, (i & 1) ? i + 1 : i, uv);
                p2dOut(o++, (i & 1) ? i : i + 1, uv);
                p2dOut(o++, i + 2, uv);
            }
            prim = GL_TRIANGLES;
            break;
        case GL_TRIANGLE_FAN:
            for (i = 1; i + 1 < n; i++)
            {
                p2dOut(o++, 0, uv);
                p2dOut(o++, i, uv);
                p2dOut(o++, i + 1, uv);
            }
            prim = GL_TRIANGLES;
            break;
        case GL_LINE_STRIP:
        case GL_LINE_LOOP:
            for (i = 0; i + 1 < n; i++)
            {
                p2dOut(o++, i, uv);
                p2dOut(o++, i + 1, uv);
            }
            if (mode == GL_LINE_LOOP && n > 1)
            {
                p2dOut(o++, n - 1, uv);
                p2dOut(o++, 0, uv);
            }
            prim = GL_LINES;
            break;
        default:    // GL_TRIANGLES, GL_LINES, GL_POINTS
            for (i = 0; i < n; i++)
            {
                p2dOut(o++, i, uv);
            }
            prim = mode;
            break;
    }
    rlPart2DAdd(prim, (const real32 (*)[2])p2dOutXY, (const ubyte (*)[4])p2dOutCol,
                uv ? (const real32 (*)[2])p2dOutUV : NULL, o, size);
}

// the end of a queued primitive: drawn unless deferred, the current colour left as the
// old path's last
static void p2dEnd(sdword lastVertex)
{
    rlPartEnd();
    glColor4ub(p2dCol[lastVertex][0], p2dCol[lastVertex][1], p2dCol[lastVertex][2], p2dCol[lastVertex][3]);
    P2D_COUNT(XRCOUNT_2D);
}

/*=============================================================================
    Functions:
=============================================================================*/

/*-----------------------------------------------------------------------------
    Name        : primModeSetFunction2
    Description : Enables the primitive drawing mode.
    Inputs      : void
    Outputs     : sets primModeEnabled TRUE
    Return      : void
----------------------------------------------------------------------------*/
void primModeSetFunction2(void)
{
    glShadeModel(GL_FLAT);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);

    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();                                         //perform no transformations on the 2D primitives
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    rndLightingEnable(FALSE);                               //mouse is self-illuminated
    rndTextureEnable(FALSE);
    glDisable(GL_DEPTH_TEST);

    primModeEnabled = TRUE;
}

/*-----------------------------------------------------------------------------
    Name        : primModeClearFunction2
    Description : Disables the primitive drawing mode.
    Inputs      : void
    Outputs     : sets primModeEnabled FALSE
    Return      : void
----------------------------------------------------------------------------*/
void primModeClearFunction2(void)
{
    glShadeModel(GL_SMOOTH);
    glEnable(GL_DEPTH_TEST);
    rndLightingEnable(TRUE);                                //and lighting
    rndTextureEnable(TRUE);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();

    primModeEnabled = FALSE;
}

/*-----------------------------------------------------------------------------
    Name        : primTriSolid2
    Description : Draw a solid 2D triangle
    Inputs      : tri - pointer to triangle structure containing coordinates of corners
                  c - color to draw it in
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primTriSolid2(triangle *tri, color c)
{
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(tri->x0), primScreenToGLY(tri->y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(tri->x1), primScreenToGLY(tri->y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(2, primScreenToGLX(tri->x2), primScreenToGLY(tri->y2), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_TRIANGLES, 3, FALSE, 0.0f);
        p2dEnd(2);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_TRIANGLES);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x0), primScreenToGLY(tri->y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x1), primScreenToGLY(tri->y1));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x2), primScreenToGLY(tri->y2));
    glEnd();
}

// primTriSolid2 with sub-pixel corners (the XR tutorial's vector connector words).
void primTriSolid2F(real32 x0, real32 y0, real32 x1, real32 y1, real32 x2, real32 y2, color c)
{
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(x0), primScreenToGLY(y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(x1), primScreenToGLY(y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(2, primScreenToGLX(x2), primScreenToGLY(y2), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_TRIANGLES, 3, FALSE, 0.0f);
        p2dEnd(2);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_TRIANGLES);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x0), primScreenToGLY(y0));
    glVertex2f(primScreenToGLX(x1), primScreenToGLY(y1));
    glVertex2f(primScreenToGLX(x2), primScreenToGLY(y2));
    glEnd();
}

/*-----------------------------------------------------------------------------
    Name        : primTriOutline2
    Description : Draw a 2D triangle outline
    Inputs      : tri - pointer to triangle structure containing coordinates of corners
                  thickness - thickness of the lines
                  c - color to draw it in
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primTriOutline2(triangle *tri, sdword thickness, color c)
{
    GLfloat linewidth;
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(tri->x0), primScreenToGLY(tri->y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(tri->x1), primScreenToGLY(tri->y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(2, primScreenToGLX(tri->x2), primScreenToGLY(tri->y2), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINE_LOOP, 3, FALSE, (real32)thickness);
        p2dEnd(2);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glGetFloatv(GL_LINE_WIDTH, &linewidth);
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINE_LOOP);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x0), primScreenToGLY(tri->y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x1), primScreenToGLY(tri->y1));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(tri->x2), primScreenToGLY(tri->y2));
    glEnd();
    glLineWidth(linewidth);
}

/*-----------------------------------------------------------------------------
    Name        : primRectSolidTextured2
    Description : Draw a solid 2d rectangle with the current texture mapped thereupon.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
#define COORD(S,T,X,Y) \
    glTexCoord2f(S, T); \
    glVertex2f(primScreenToGLX(X), primScreenToGLY(Y));
// the textured rectangle as a strip (x0, y0), (x0, y1), (x1, y0), (x1, y1), colour, queued
static void p2dTexturedRect(sdword x0, sdword y0, sdword x1, sdword y1, ubyte r, ubyte g, ubyte b, ubyte a)
{
    p2dV(0, primScreenToGLX(x0), primScreenToGLY(y0), r, g, b, a);
    p2dV(1, primScreenToGLX(x0), primScreenToGLY(y1), r, g, b, a);
    p2dV(2, primScreenToGLX(x1), primScreenToGLY(y0), r, g, b, a);
    p2dV(3, primScreenToGLX(x1), primScreenToGLY(y1), r, g, b, a);
    p2dUV[0][0] = 0.0f; p2dUV[0][1] = 0.0f;
    p2dUV[1][0] = 0.0f; p2dUV[1][1] = 1.0f;
    p2dUV[2][0] = 1.0f; p2dUV[2][1] = 0.0f;
    p2dUV[3][0] = 1.0f; p2dUV[3][1] = 1.0f;
    p2dEmit(GL_TRIANGLE_STRIP, 4, TRUE, 0.0f);
    rlPartEnd();
    glTexCoord2f(1.0f, 1.0f);
    glColor4ub(r, g, b, a);
    P2D_COUNT(XRCOUNT_2D);
}
void primRectSolidTextured2(rectangle *rect)
{
    rndTextureEnvironment(RTE_Replace);
    rndTextureEnable(TRUE);
    if (rlPart2DBegin())
    {
        p2dTexturedRect(rect->x0, rect->y0, rect->x1, rect->y1 - 1, 255, 255, 255, P2D_A3);
        rndTextureEnable(FALSE);
        rndTextureEnvironment(RTE_Modulate);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);

    glBegin(GL_TRIANGLE_STRIP);
    primColor3ub(255, 255, 255);
    COORD(0.0f, 0.0f, rect->x0, rect->y0);
    primColor3ub(255, 255, 255);
    COORD(0.0f, 1.0f, rect->x0, rect->y1 - 1);
    primColor3ub(255, 255, 255);
    COORD(1.0f, 0.0f, rect->x1, rect->y0);
    primColor3ub(255, 255, 255);
    COORD(1.0f, 1.0f, rect->x1, rect->y1 - 1);
    glEnd();

    rndTextureEnable(FALSE);
    rndTextureEnvironment(RTE_Modulate);
}
void primRectSolidTexturedFullRect2(rectangle *rect)
{
    rndTextureEnvironment(RTE_Replace);
    rndTextureEnable(TRUE);
    if (rlPart2DBegin())
    {
        p2dTexturedRect(rect->x0, rect->y0, rect->x1, rect->y1, 255, 255, 255, P2D_A3);
        rndTextureEnable(FALSE);
        rndTextureEnvironment(RTE_Modulate);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);

    glBegin(GL_TRIANGLE_STRIP);
    primColor3ub(255, 255, 255);
    COORD(0.0f, 0.0f, rect->x0, rect->y0);
    primColor3ub(255, 255, 255);
    COORD(0.0f, 1.0f, rect->x0, rect->y1);
    primColor3ub(255, 255, 255);
    COORD(1.0f, 0.0f, rect->x1, rect->y0);
    primColor3ub(255, 255, 255);
    COORD(1.0f, 1.0f, rect->x1, rect->y1);
    glEnd();

    rndTextureEnable(FALSE);
    rndTextureEnvironment(RTE_Modulate);
}
void primRectSolidTexturedFullRectC2(rectangle *rect, color c)
{
    rndTextureEnable(TRUE);
    if (rlPart2DBegin())
    {
        p2dTexturedRect(rect->x0, rect->y0, rect->x1, rect->y1, colRed(c), colGreen(c), colBlue(c), P2D_A4(colAlpha(c)));
        rndTextureEnable(FALSE);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);

    glBegin(GL_TRIANGLE_STRIP);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    COORD(0.0f, 0.0f, rect->x0, rect->y0);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    COORD(0.0f, 1.0f, rect->x0, rect->y1);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    COORD(1.0f, 0.0f, rect->x1, rect->y0);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    COORD(1.0f, 1.0f, rect->x1, rect->y1);
    glEnd();

    rndTextureEnable(FALSE);
}
#undef COORD

/*-----------------------------------------------------------------------------
    Name        : primRectSolid2
    Description : Draw a solid 2d rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  c - color to draw it in.
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
// the rectangle as a strip (x0, y0), (x0, y1), (x1, y0), (x1, y1), one colour, queued
static void p2dSolidRect(rectangle *rect, ubyte r, ubyte g, ubyte b, ubyte a)
{
    p2dV(0, primScreenToGLX(rect->x0), primScreenToGLY(rect->y0), r, g, b, a);
    p2dV(1, primScreenToGLX(rect->x0), primScreenToGLY(rect->y1), r, g, b, a);
    p2dV(2, primScreenToGLX(rect->x1), primScreenToGLY(rect->y0), r, g, b, a);
    p2dV(3, primScreenToGLX(rect->x1), primScreenToGLY(rect->y1), r, g, b, a);
    p2dEmit(GL_TRIANGLE_STRIP, 4, FALSE, 0.0f);
    p2dEnd(3);
}
void primRectSolid2(rectangle *rect, color c)
{
    if (rlPart2DBegin())
    {
        p2dSolidRect(rect, colRed(c), colGreen(c), colBlue(c), P2D_A4(colAlpha(c)));
        return;
    }
    if (glIsEnabled(GL_LIGHTING))
    {   // lighting left on (the loading screen's progress bar): the lit colour, not c
        real32 xy[3][2] = { { primScreenToGLX(rect->x0), primScreenToGLY(rect->y0) },
                            { primScreenToGLX(rect->x0), primScreenToGLY(rect->y1) },
                            { primScreenToGLX(rect->x1), primScreenToGLY(rect->y0) } };
        ubyte lit[4];
        if (rlPart2DLitBegin((const real32 (*)[2])xy, lit))
        {
            p2dV(0, primScreenToGLX(rect->x0), primScreenToGLY(rect->y0), lit[0], lit[1], lit[2], lit[3]);
            p2dV(1, primScreenToGLX(rect->x0), primScreenToGLY(rect->y1), lit[0], lit[1], lit[2], lit[3]);
            p2dV(2, primScreenToGLX(rect->x1), primScreenToGLY(rect->y0), lit[0], lit[1], lit[2], lit[3]);
            p2dV(3, primScreenToGLX(rect->x1), primScreenToGLY(rect->y1), lit[0], lit[1], lit[2], lit[3]);
            p2dEmit(GL_TRIANGLE_STRIP, 4, FALSE, 0.0f);
            rlPartEnd();
            primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));  // (the old path's current colour)
            return;
        }
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_TRIANGLE_STRIP);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y0));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y1));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y0));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y1));
    glEnd(); 
}

/*-----------------------------------------------------------------------------
    Name        : primRectTranslucent2
    Description : Draw a translucent 2d rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  c - color to draw it in.
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primRectTranslucent2(rectangle* rect, color c)
{
    GLboolean blendOn;

    blendOn = glIsEnabled(GL_BLEND);
    if (!blendOn) glEnable(GL_BLEND);
    if (rlPart2DBegin())
    {
        p2dSolidRect(rect, colRed(c), colGreen(c), colBlue(c), P2D_A4(colAlpha(c)));
        if (!blendOn) glDisable(GL_BLEND);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_TRIANGLE_STRIP);
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y0));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y1));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y0));
    primColor4ub(colRed(c), colGreen(c), colBlue(c), colAlpha(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y1));
    glEnd();
    
    if (!blendOn) glDisable(GL_BLEND);
}

/*-----------------------------------------------------------------------------
    Name        : primRectOutline2
    Description : Draw an outline 2d rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  thickness - thickness of the lines
                  c - color to draw it in.
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primRectOutline2(rectangle *rect, sdword thickness, color c)
{
    sdword bottom = rect->y1 - 1;
    GLfloat linewidth;
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(rect->x0), primScreenToGLY(rect->y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(rect->x1), primScreenToGLY(rect->y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(2, primScreenToGLX(rect->x1), primScreenToGLY(bottom), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(3, primScreenToGLX(rect->x0), primScreenToGLY(bottom), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINE_LOOP, 4, FALSE, (real32)thickness);
        p2dEnd(3);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glGetFloatv(GL_LINE_WIDTH, &linewidth);

    glLineWidth((GLfloat)thickness);

    glBegin(GL_LINE_LOOP);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(bottom));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(bottom));
    glEnd();

    glLineWidth(linewidth);
}

/*-----------------------------------------------------------------------------
    Name        : primRectShaded2
    Description : Draw a shaded 2d rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  c - pointer to 4 color values to draw it in.
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primRectShaded2(rectangle *rect, color *c)
{
    glShadeModel(GL_SMOOTH);

    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(rect->x0), primScreenToGLY(rect->y0), colRed(c[0]), colGreen(c[0]), colBlue(c[0]), P2D_A3);
        p2dV(1, primScreenToGLX(rect->x0), primScreenToGLY(rect->y1), colRed(c[1]), colGreen(c[1]), colBlue(c[1]), P2D_A3);
        p2dV(2, primScreenToGLX(rect->x1), primScreenToGLY(rect->y0), colRed(c[3]), colGreen(c[3]), colBlue(c[3]), P2D_A3);
        p2dV(3, primScreenToGLX(rect->x1), primScreenToGLY(rect->y1), colRed(c[2]), colGreen(c[2]), colBlue(c[2]), P2D_A3);
        p2dEmit(GL_TRIANGLE_STRIP, 4, FALSE, 0.0f);
        p2dEnd(3);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_TRIANGLE_STRIP);

    primColor3ub(colRed(c[0]), colGreen(c[0]), colBlue(c[0]));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y0));

    primColor3ub(colRed(c[1]), colGreen(c[1]), colBlue(c[1]));
    glVertex2f(primScreenToGLX(rect->x0), primScreenToGLY(rect->y1));

    primColor3ub(colRed(c[3]), colGreen(c[3]), colBlue(c[3]));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y0));

    primColor3ub(colRed(c[2]), colGreen(c[2]), colBlue(c[2]));
    glVertex2f(primScreenToGLX(rect->x1), primScreenToGLY(rect->y1));

    glEnd();
}

/*-----------------------------------------------------------------------------
    Name        : primRectUnion2
    Description : Compute the union of 2 2d rectangles
    Inputs      : result - destination of union rect
                  r0, r1 - rectangles to compute union of
    Outputs     : fills reslult with union rect
    Return      : void
    Notes       : The x1/y1 parameters of the rectangles should be larger
                    than the x0/y0 members.
                  If no union exists (rectangles do not overlap), the x0
                    and/or y0 members of the reslult will be the same as
                    the x1 and/or y1 members.
----------------------------------------------------------------------------*/
void primRectUnion2(rectangle *result, rectangle *r0, rectangle *r1)
{
    result->x0 = max(r0->x0, r1->x0);                       //get min/max bounds
    result->y0 = max(r0->y0, r1->y0);
    result->x1 = min(r0->x1, r1->x1);
    result->y1 = min(r0->y1, r1->y1);

    result->x0 = min(result->x0, result->x1);               //make sure not negative width/height
    result->y0 = min(result->y0, result->y1);
}

/*-----------------------------------------------------------------------------
    Name        : primRealRectUnion2
    Description : Same as above, just with real numbers instead
    Inputs      :
    Outputs     :
    Return      :
    Notes       :
----------------------------------------------------------------------------*/
void primRealRectUnion2(realrectangle *result, realrectangle *r0, realrectangle *r1)
{
    result->x0 = max(r0->x0, r1->x0);                       //get min/max bounds
    result->y0 = max(r0->y0, r1->y0);
    result->x1 = min(r0->x1, r1->x1);
    result->y1 = min(r0->y1, r1->y1);

    result->x0 = min(result->x0, result->x1);               //make sure not negative width/height
    result->y0 = min(result->y0, result->y1);
}

/*-----------------------------------------------------------------------------
    Name        : primOvalArcOutline2
    Description : Draw an outline section of an oval.
    Inputs      : o - oval structure describing location and size on-screen
                  degStarts, degEnd - degree stations of start and end of line
                  thickness - thickness of lines
                  segments - number of line segments for a complete oval
                  c - color to draw outline in
    Outputs     : ..
    Return      : void
    Note        : The coordinate system used will be the engineering system
                    where up (x = 0, y = -1) is 0 rad.
----------------------------------------------------------------------------*/
void primOvalArcOutline2(oval *o, real32 radStart, real32 radEnd, sdword thickness, sdword segments, color c)
{
    sdword segment, endSegment;
    real32 angle, angleInc;
    real32 centreX, centreY, width, height;
    real32 x, y;
    GLfloat linewidth;
    glGetFloatv(GL_LINE_WIDTH, &linewidth);

    centreX = primScreenToGLX(o->centreX);                  //get floating-point version of oval attributes
    centreY = primScreenToGLY(o->centreY);
    width  = primScreenToGLScaleX(o->radiusX);
    height = primScreenToGLScaleY(o->radiusY);

    segment = (sdword)(radStart * (real32)segments / (2.0f * PI));//get starting segment
    endSegment = (sdword)(radEnd * (real32)segments / (2.0f * PI) - 0.01f);//get ending segment

    if (endSegment - segment + 2 <= P2D_MAX && rlPart2DBegin())
    {
        sdword n = 0;
        x = centreX + (real32)sin((double)radStart) * width;
        y = centreY + (real32)cos((double)radStart) * height;
        p2dV(n++, x, y, colRed(c), colGreen(c), colBlue(c), P2D_A3);
        segment++;
        angle = (real32)segment * (2.0f * PI / (real32)segments);
        angleInc = (2.0f * PI / (real32)segments);
        for (; segment <= endSegment; segment++)
        {
            x = centreX + (real32)sin((double)angle) * width;
            y = centreY + (real32)cos((double)angle) * height;
            p2dV(n++, x, y, colRed(c), colGreen(c), colBlue(c), P2D_A3);
            angle += angleInc;
        }
        x = centreX + (real32)sin((double)radEnd) * width;
        y = centreY + (real32)cos((double)radEnd) * height;
        p2dV(n++, x, y, colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINE_STRIP, n, FALSE, (real32)thickness);
        p2dEnd(n - 1);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINE_STRIP);

    x = centreX + (real32)sin((double)radStart) * width;    //first vertex
    y = centreY + (real32)cos((double)radStart) * height;
    
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(x, y);
    
    segment++;
    angle = (real32)segment * (2.0f * PI / (real32)segments);
    angleInc = (2.0f * PI / (real32)segments);

    for (; segment <= endSegment; segment++)
    {                                                       //for start and all complete segments
        x = centreX + (real32)sin((double)angle) * width;
        y = centreY + (real32)cos((double)angle) * height;

        primColor3ub(colRed(c), colGreen(c), colBlue(c));
        glVertex2f(x, y);
        
        angle += angleInc;                                  //update angle
    }
    x = centreX + (real32)sin((double)radEnd) * width;
    y = centreY + (real32)cos((double)radEnd) * height;

    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(x, y);                                       //draw last vertex
    
    glEnd();
    glLineWidth(linewidth);
}

/*-----------------------------------------------------------------------------
    Name        : primCircleOutline2
    Description : Draw a circle
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primGLCircleOutline2(real32 x, real32 y, real32 radius, sdword nSegments, color c)
{
    sdword index;
    double angle, angleInc = 2.0 * PI / (double)nSegments;
    real32 radiusY = radius * MAIN_WindowWidth / MAIN_WindowHeight;

    if (nSegments + 2 <= P2D_MAX && rlPart2DBegin())
    {
        sdword n = 0;
        p2dV(n++, x, y + radiusY, colRed(c), colGreen(c), colBlue(c), P2D_A3);
        for (index = 0, angle = angleInc; index <= nSegments; index++, angle += angleInc)
        {
            p2dV(n++, x + (real32)sin(angle) * radius, y + (real32)cos(angle) * radiusY,
                 colRed(c), colGreen(c), colBlue(c), P2D_A3);
        }
        p2dEmit(GL_LINE_STRIP, n, FALSE, 0.0f);
        p2dEnd(n - 1);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_LINE_STRIP);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(x, y + radiusY);
    for (index = 0, angle = angleInc; index <= nSegments; index++, angle += angleInc)
    {
        primColor3ub(colRed(c), colGreen(c), colBlue(c));
        glVertex2f(x + (real32)sin(angle) * radius, y + (real32)cos(angle) * radiusY);
    }
    glEnd();
}

/*-----------------------------------------------------------------------------
    Name        : primErrorMessagePrint
    Description : Print any errors generated by rendering system
    Inputs      : line, file - location function called from
    Outputs     : checks error messages and prints out any errors found
    Return      :
----------------------------------------------------------------------------*/
void primErrorMessagePrintFunction(char *file, sdword line)
{
    GLenum errorEnum;
    //there can be multiple errors simultaneously.  detect them all
    //in one call to this fn for debugging simplicity
    for (;;)
    {
        errorEnum = glGetError();
        if (errorEnum == GL_NO_ERROR)
        {
            return;
        }
    }
}

/*-----------------------------------------------------------------------------
    Name        : primLine2
    Description : Draw a line 1 pixel wide
    Inputs      : c - attributes of line to be drawn
                  x0, y0, x1, y1 - start/end of line segment
    Outputs     : Sets GL_COLOR
    Return      : void
----------------------------------------------------------------------------*/
void primLine2(sdword x0, sdword y0, sdword x1, sdword y1, color c)
{
    bool32 blendon;

    blendon = glIsEnabled(GL_BLEND);
    if (!blendon) glEnable(GL_BLEND);
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(x0), primScreenToGLY(y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(x1), primScreenToGLY(y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINES, 2, FALSE, 0.0f);
        p2dEnd(1);
        if (!blendon) glDisable(GL_BLEND);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glEnable(GL_LINE_SMOOTH);
    glBegin(GL_LINES);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x0), primScreenToGLY(y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x1), primScreenToGLY(y1));
    glEnd();
    glDisable(GL_LINE_SMOOTH);
    if (!blendon) glDisable(GL_BLEND);
}

/*-----------------------------------------------------------------------------
    Name        : primNonAALine2
    Description : Draw a non-antialiased line 1 pixel wide
    Inputs      : c - attributes of line to be drawn
                  x0, y0, x1, y1 - start/end of line segment
    Outputs     : sets GL_COLOR
    Return      :
----------------------------------------------------------------------------*/
void primNonAALine2(sdword x0, sdword y0, sdword x1, sdword y1, color c)
{
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(x0), primScreenToGLY(y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(x1), primScreenToGLY(y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINES, 2, FALSE, 0.0f);
        p2dEnd(1);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_LINES);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x0), primScreenToGLY(y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x1), primScreenToGLY(y1));
    glEnd();
}

/*-----------------------------------------------------------------------------
    Name        : primLineThick2
    Description : Draw a line "thickness" pixels wide
    Inputs      : c - attributes of line to be drawn
                  x0, y0, y1, y1 - start/end of line segment
                  thickness - width of line
    Outputs     : Sets GL_COLOR
    Return      : void
----------------------------------------------------------------------------*/
void primLineThick2(sdword x0, sdword y0, sdword x1, sdword y1, sdword thickness, color c)
{
    GLfloat linewidth;
    if (rlPart2DBegin())
    {
        p2dV(0, primScreenToGLX(x0), primScreenToGLY(y0), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dV(1, primScreenToGLX(x1), primScreenToGLY(y1), colRed(c), colGreen(c), colBlue(c), P2D_A3);
        p2dEmit(GL_LINES, 2, FALSE, (real32)thickness);
        p2dEnd(1);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glGetFloatv(GL_LINE_WIDTH, &linewidth);
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINES);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x0), primScreenToGLY(y0));
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex2f(primScreenToGLX(x1), primScreenToGLY(y1));
    glEnd();
    glLineWidth(linewidth);
}

/*-----------------------------------------------------------------------------
    Name        : primLineLoopStart2
    Description : Start a line-loop by setting up color and thickness
    Inputs      : thickness, c - attributes of lines to be drawn
    Outputs     : Sets GL_COLOR and GL_LINE_THICKNESS
    Return      : void
    Note        : Must be matched with a primLineLoopEnd2 and have only
                    primLineLoopPoint calls inbetween
----------------------------------------------------------------------------*/
static bool32 LLblendon;
static GLfloat LLlinewidth;
static bool32 LLqueued;                 // the loop goes into the render layer's queue
static sdword LLn, LLthickness;
static real32 LLfirst[2];               // (a long loop is queued in parts: its first point)
static ubyte LLcolor[4];
void primLineLoopStart2(sdword thickness, color c)
{
    LLblendon = glIsEnabled(GL_BLEND);
    if (!LLblendon) glEnable(GL_BLEND);
    LLqueued = rlPart2DBegin();
    if (LLqueued)
    {
        LLn = 0;
        LLthickness = thickness;
        LLcolor[0] = colRed(c);
        LLcolor[1] = colGreen(c);
        LLcolor[2] = colBlue(c);
        LLcolor[3] = P2D_A3;
        glColor4ub(LLcolor[0], LLcolor[1], LLcolor[2], LLcolor[3]);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glGetFloatv(GL_LINE_WIDTH, &LLlinewidth);
    glEnable(GL_LINE_SMOOTH);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINE_LOOP);
}

/*-----------------------------------------------------------------------------
    Name        : primLineLoopPoint3F
    Description : Insert a point in a line-loop
    Inputs      : x, y - unconverted floating-point screen coordinates
    Outputs     : calls glVertex with the coordinates
    Return      :
----------------------------------------------------------------------------*/
void primLineLoopPoint3F(real32 x, real32 y)
{
    if (LLqueued)
    {
        if (LLn == P2D_MAX)
        {   // full: queue the strip so far and go on from its last point
            p2dEmit(GL_LINE_STRIP, LLn, FALSE, (real32)LLthickness);
            p2dXY[0][0] = p2dXY[LLn - 1][0];
            p2dXY[0][1] = p2dXY[LLn - 1][1];
            LLn = 1;
        }
        if (LLn == 0)
        {
            LLfirst[0] = x;
            LLfirst[1] = y;
        }
        p2dV(LLn++, x, y, LLcolor[0], LLcolor[1], LLcolor[2], LLcolor[3]);
        return;
    }
    glVertex2f(x, y);
}

/*-----------------------------------------------------------------------------
    Name        : primLineLoopEnd2
    Description : End a line - loop sequence
    Inputs      : void
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primLineLoopEnd2(void)
{
    if (LLqueued)
    {
        LLqueued = FALSE;
        if (LLn == P2D_MAX)
        {   // (full: queue the strip so far, as primLineLoopPoint3F does)
            p2dEmit(GL_LINE_STRIP, LLn, FALSE, (real32)LLthickness);
            p2dXY[0][0] = p2dXY[LLn - 1][0];
            p2dXY[0][1] = p2dXY[LLn - 1][1];
            LLn = 1;
        }
        if (LLn > 0)
        {   // the strip, then back to the first point
            p2dV(LLn++, LLfirst[0], LLfirst[1], LLcolor[0], LLcolor[1], LLcolor[2], LLcolor[3]);
            p2dEmit(GL_LINE_STRIP, LLn, FALSE, (real32)LLthickness);
        }
        rlPartEnd();
        P2D_COUNT(XRCOUNT_2D);
        if (!LLblendon) glDisable(GL_BLEND);
        return;
    }
    glEnd();
    glLineWidth(LLlinewidth);
    if (!LLblendon) glDisable(GL_BLEND);
    glDisable(GL_LINE_SMOOTH);
}

/*-----------------------------------------------------------------------------
    Name        : cparam
    Description : blends a single color component
    Inputs      : a - component a, b - com b, t - lerp parm
    Outputs     :
    Return      : blended component
----------------------------------------------------------------------------*/
/*
uword cparam(uword a, uword b, real32 t)
{
    uword c;
    real32 bt = (real32)1 - t;
    c = (uword)((real32)a * t + (real32)b * bt);
    if (c > 255)
        return 255;
    else
        return c;
}
*/
/*-----------------------------------------------------------------------------
    Name        : decRect
    Description : decrease size of a rectangle
    Inputs      : rect - the rectangle, width - amount to dec
    Outputs     : rect is modified
    Return      :
----------------------------------------------------------------------------*/
void decRect(rectangle *rect, uword width)
{
    rect->x0 = rect->x0 + width;
    rect->y0 = rect->y0 + width;
    rect->x1 = rect->x1 - width;
    rect->y1 = rect->y1 - width;
}

/*-----------------------------------------------------------------------------
    Name        : primSeriesOfRects
    Description : draws a series of rects decreasing in size and color
    Inputs      : rect - starting rectangle, width - width,
                  fore - fg, back - fg, steps - number of rects
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primSeriesOfRects(rectangle *rect, uword width,
                       color fore, color back, uword steps)
{
    // ignore width
    rectangle drect;
    real32 cfrac, frac;
    uword i;
    color Color;
    cfrac = (real32)1.0 / (real32)steps;
    steps++;
    frac = (real32)1.0;
    Color = fore;
    memcpy(&drect, rect, sizeof(rectangle));
    for (i = 0; i < steps; i++)
    {
        decRect(&drect, 1);
        primRectOutline2(&drect, 2, Color);
        frac -= cfrac;
        Color = colBlend(fore, back, frac);
    }
}

#define SX(x) primScreenToGLX(x)
#define SY(y) primScreenToGLY(y)
#define X0 rect->x0
#define Y0 rect->y0
#define X1 rect->x1
#define Y1 rect->y1
#define SEGS 4
/*-----------------------------------------------------------------------------
    Name        : primRectSolid2
    Description : Draw a solid 2d rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  c - color to draw it in, xb - x offset, yb - y offset
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primBeveledRectSolid(rectangle *rect, color c, uword xb, uword yb)
{
    bool32 cull;

    cull = glIsEnabled(GL_CULL_FACE) ? TRUE : FALSE;
    glDisable(GL_CULL_FACE);

    if (rlPart2DBegin())
    {
        const ubyte r = colRed(c), g = colGreen(c), b = colBlue(c), a = P2D_A3;
        p2dV(0, SX((X0 + X1)/2.0), SY((Y0 + Y1)/2.0), r, g, b, a);
        p2dV(1, SX(X0+xb), SY(Y0), r, g, b, a);
        p2dV(2, SX(X1-xb), SY(Y0), r, g, b, a);
        p2dV(3, SX(X1), SY(Y0+yb), r, g, b, a);
        p2dV(4, SX(X1), SY(Y1-yb), r, g, b, a);
        p2dV(5, SX(X1-xb), SY(Y1), r, g, b, a);
        p2dV(6, SX(X0+xb), SY(Y1), r, g, b, a);
        p2dV(7, SX(X0), SY(Y1-yb), r, g, b, a);
        p2dV(8, SX(X0), SY(Y0+yb), r, g, b, a);
        p2dV(9, SX(X0+xb), SY(Y0), r, g, b, a);
        p2dEmit(GL_TRIANGLE_FAN, 10, FALSE, 0.0f);
        p2dEnd(9);
        if (cull)
        {
            glEnable(GL_CULL_FACE);
        }
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(SX((X0 + X1)/2.0), SY((Y0 + Y1)/2.0));
    glVertex2f(SX(X0+xb), SY(Y0));
    glVertex2f(SX(X1-xb), SY(Y0));
    glVertex2f(SX(X1), SY(Y0+yb));
    glVertex2f(SX(X1), SY(Y1-yb));
    glVertex2f(SX(X1-xb), SY(Y1));
    glVertex2f(SX(X0+xb), SY(Y1));
    glVertex2f(SX(X0), SY(Y1-yb));
    glVertex2f(SX(X0), SY(Y0+yb));
    glVertex2f(SX(X0+xb), SY(Y0));
    glEnd();

    if (cull)
    {
        glEnable(GL_CULL_FACE);
    }

}

/*-----------------------------------------------------------------------------
    Name        : primBeveledRectOutline
    Description : Draw an outline 2d beveled rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  thickness - thickness of the lines
                  c - color to draw it in, xb - x offset, yb - y offset
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primBeveledRectOutline(rectangle *rect, sdword thickness, color c,
                            uword xb, uword yb)
{
    GLfloat linewidth;
    glGetFloatv(GL_LINE_WIDTH, &linewidth);
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINE_LOOP);
    glVertex2f(SX(X0+xb), SY(Y0));
    glVertex2f(SX(X1-xb), SY(Y0));
    glVertex2f(SX(X1), SY(Y0+yb));
    glVertex2f(SX(X1), SY(Y1-yb));
    glVertex2f(SX(X1-xb), SY(Y1));
    glVertex2f(SX(X0+xb), SY(Y1));
    glVertex2f(SX(X0), SY(Y1-yb));
    glVertex2f(SX(X0), SY(Y0+yb));
    glEnd();
    glLineWidth(linewidth);
}

/*-----------------------------------------------------------------------------
    Name        : primRoundRectOutline
    Description : Draw an outline 2d rounded rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  thickness - thickness of the lines
                  c - color to draw it in, xb - x offset, yb - y offset
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primRoundRectOutline(rectangle *rect, sdword thickness, color c, uword xb, uword yb)
{
    oval o;
    sdword segs = SEGS;
    GLfloat linewidth;

    if (rlPart2DBegin())
    {
        const ubyte r = colRed(c), g = colGreen(c), b = colBlue(c), a = P2D_A3;
        p2dV(0, SX(X0+xb), SY(Y0), r, g, b, a);
        p2dV(1, SX(X1-xb), SY(Y0), r, g, b, a);
        p2dV(2, SX(X1), SY(Y0+yb), r, g, b, a);
        p2dV(3, SX(X1), SY(Y1-yb), r, g, b, a);
        p2dV(4, SX(X1-xb), SY(Y1), r, g, b, a);
        p2dV(5, SX(X0+xb), SY(Y1), r, g, b, a);
        p2dV(6, SX(X0), SY(Y1-yb), r, g, b, a);
        p2dV(7, SX(X0), SY(Y0+yb), r, g, b, a);
        p2dEmit(GL_LINES, 8, FALSE, (real32)thickness);
        p2dEnd(7);
    }
    else
    {
        P2D_COUNT(XRCOUNT_2D_OLD);
        glGetFloatv(GL_LINE_WIDTH, &linewidth);
        primColor3ub(colRed(c), colGreen(c), colBlue(c));
        glLineWidth((GLfloat)thickness);
        glBegin(GL_LINES);
        glVertex2f(SX(X0+xb), SY(Y0));
        glVertex2f(SX(X1-xb), SY(Y0));
        glVertex2f(SX(X1), SY(Y0+yb));
        glVertex2f(SX(X1), SY(Y1-yb));
        glVertex2f(SX(X1-xb), SY(Y1));
        glVertex2f(SX(X0+xb), SY(Y1));
        glVertex2f(SX(X0), SY(Y1-yb));
        glVertex2f(SX(X0), SY(Y0+yb));
        glEnd();
        glLineWidth(linewidth);
    }

//    if (xb > 4 || yb > 4)
//        segs *= 2;

    // upper left
    o.centreX = X0+xb;
    o.centreY = Y0+yb;
    o.radiusX = xb;
    o.radiusY = yb;
    primOvalArcOutline2(&o, 3*PI/2, TWOPI, 2, segs, c);

    // upper right
    o.centreX = X1-xb;
    primOvalArcOutline2(&o, (real32)0, PI/2, 2, segs, c);

    // lower right
    o.centreY = Y1-yb;
    primOvalArcOutline2(&o, PI/2, PI, 2, segs, c);

    // lower left
    o.centreX = X0+xb;
    primOvalArcOutline2(&o, PI, 3*PI/2, 2, segs, c);
}

/*-----------------------------------------------------------------------------
    Name        : primMaskedRoundRectOutline
    Description : Draw an outline 2d rounded rectangle.
    Inputs      : rect - pointer to rectangle structure containing coordinates.
                  thickness - thickness of the lines, mask - OL_* mask for roundedness
                  c - color to draw it in, xb - x offset, yb - y offset
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primMaskedRoundRectOutline(rectangle *rect, sdword thickness, color c,
                                uword xb, uword yb, uword mask)
{
    oval o;
    sdword segs = SEGS;
    GLfloat linewidth;
    glGetFloatv(GL_LINE_WIDTH, &linewidth);

    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glLineWidth((GLfloat)thickness);
    glBegin(GL_LINES);
    glVertex2f(SX(X0+xb), SY(Y0));
    glVertex2f(SX(X1-xb), SY(Y0));
    glVertex2f(SX(X1), SY(Y0+yb));
    glVertex2f(SX(X1), SY(Y1-yb));
    glVertex2f(SX(X1-xb), SY(Y1));
    glVertex2f(SX(X0+xb), SY(Y1));
    glVertex2f(SX(X0), SY(Y1-yb));
    glVertex2f(SX(X0), SY(Y0+yb));

    if (!(mask & OL_UL))
    {
        glVertex2f(SX(X0), SY(Y0));
        glVertex2f(SX(X0+xb), SY(Y0));
        glVertex2f(SX(X0), SY(Y0));
        glVertex2f(SX(X0), SY(Y0+yb));
    }
    if (!(mask & OL_LL))
    {
        glVertex2f(SX(X0), SY(Y1));
        glVertex2f(SX(X0+xb), SY(Y1));
        glVertex2f(SX(X0), SY(Y1));
        glVertex2f(SX(X0), SY(Y1-yb));
    }
    if (!(mask & OL_UR))
    {
        glVertex2f(SX(X1-xb), SY(Y0));
        glVertex2f(SX(X1), SY(Y0));
        glVertex2f(SX(X1), SY(Y0));
        glVertex2f(SX(X1), SY(Y0+yb));
    }
    if (!(mask & OL_LR))
    {
        glVertex2f(SX(X1), SY(Y1-yb));
        glVertex2f(SX(X1), SY(Y1));
        glVertex2f(SX(X1), SY(Y1));
        glVertex2f(SX(X1-xb), SY(Y1));
    }

    glEnd();
    glLineWidth(linewidth);

    if (xb > 4 || yb > 4)
        segs *= 2;

    // upper left
    o.centreX = X0+xb;
    o.centreY = Y0+yb;
    o.radiusX = xb;
    o.radiusY = yb;
    if (mask & OL_UL)
        primOvalArcOutline2(&o, 3*PI/2, TWOPI, 2, segs, c);

    // upper right
    o.centreX = X1-xb;
    if (mask & OL_UR)
        primOvalArcOutline2(&o, 0.0f, PI/2, 2, segs, c);

    // lower right
    o.centreY = Y1-yb;
    if (mask & OL_LR)
        primOvalArcOutline2(&o, PI/2, PI, 2, segs, c);

    // lower left
    o.centreX = X0+xb;
    if (mask & OL_LL)
        primOvalArcOutline2(&o, PI, 3*PI/2, 2, segs, c);
}
#undef SEGS
#undef Y1
#undef X1
#undef Y0
#undef X0
#undef SY
#undef SX

/*-----------------------------------------------------------------------------
    Name        : primSeriesOfBeveledRects
    Description : draws a series of rects decreasing in size and color
    Inputs      : rect - starting rectangle, width - width,
                  fore - fg, back - fg, steps - number of rects,
                  xb - x offset, yb - y offset
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primSeriesOfBeveledRects(rectangle *rect, uword width,
                              color fore, color back, uword steps,
                              uword xb, uword yb)
{
    // ignore width
    rectangle drect;
    real32 cfrac, frac;
    uword i;
    color Color;
    cfrac = (real32)1.0 / (real32)steps;
    steps++;
    frac = (real32)1.0;
    Color = fore;
    memcpy(&drect, rect, sizeof(rectangle));
    for (i = 0; i < steps; i++)
    {
        decRect(&drect, 1);
        primBeveledRectOutline(&drect, 2, Color, xb, yb);
        frac -= cfrac;
        Color = colBlend(fore, back, frac);
    }
}

/*-----------------------------------------------------------------------------
    Name        : primSeriesOfRoundRects
    Description : draws a series of rects decreasing in size and color
    Inputs      : rect - starting rectangle, width - width,
                  fore - fg, back - fg, steps - number of rects,
                  xb - x offset, yb - y offset
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primSeriesOfRoundRects(rectangle *rect, uword width,
                            color fore, color back, uword steps,
                            uword xb, uword yb)
{
    // ignore width
    rectangle drect;
    real32 cfrac, frac;
    uword i;
    color Color;
    cfrac = (real32)1.0 / (real32)steps;
    steps++;
    frac = (real32)1.0;
    Color = fore;
    memcpy(&drect, rect, sizeof(rectangle));
    for (i = 0; i < steps; i++)
    {
        decRect(&drect, 1);
        primRoundRectOutline(&drect, 2, Color, xb, yb);
        frac -= cfrac;
        Color = colBlend(fore, back, frac);
    }
}

/*-----------------------------------------------------------------------------
    Name        : partCircleSolid2
    Description : Render a 2d circle, like the 3D one.
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primCircleSolid2(sdword x, sdword y, sdword rad, sdword nSlices, color c)
{
    sdword index;
    GLfloat v[3];
    double theta;
    vector centre;
    real32 radiusX, radiusY;
    bool32 cull;

    cull = glIsEnabled(GL_CULL_FACE) ? TRUE : FALSE;

    centre.x = primScreenToGLX(x);
    centre.y = primScreenToGLY(y);
    radiusX = primScreenToGLScaleX(rad);
    radiusY = primScreenToGLScaleY(rad);

    if (nSlices + 2 <= P2D_MAX)
    {
        glDisable(GL_CULL_FACE);
        if (rlPart2DBegin())
        {
            const ubyte r = colRed(c), g = colGreen(c), b = colBlue(c), a = P2D_A4(colAlpha(c));
            sdword n = 0;
            p2dV(n++, centre.x, centre.y, r, g, b, a);
            for (index = 0, theta = 0.0; index < nSlices; index++)
            {
                v[0] = centre.x + (real32)(sin(theta)) * radiusX;
                v[1] = centre.y + (real32)(cos(theta)) * radiusY;
                theta += 2.0 * PI / (double)nSlices;
                p2dV(n++, v[0], v[1], r, g, b, a);
            }
            p2dV(n++, centre.x, centre.y + radiusY, r, g, b, a);
            p2dEmit(GL_TRIANGLE_FAN, n, FALSE, 0.0f);
            p2dEnd(n - 1);
            if (cull)
            {
                glEnable(GL_CULL_FACE);
            }
            return;
        }
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    primColor4ub(colRed(c), colGreen(c),
               colBlue(c), colAlpha(c));
    v[0] = centre.x;
    v[1] = centre.y;
    glDisable(GL_CULL_FACE);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(v[0], v[1]);
    for (index = 0, theta = 0.0; index < nSlices; index++)
    {
        v[0] = centre.x + (real32)(sin(theta)) * radiusX;
        v[1] = centre.y + (real32)(cos(theta)) * radiusY;
        theta += 2.0 * PI / (double)nSlices;
        glVertex2f(v[0], v[1]);
    }
    v[0] = centre.x;
    v[1] = centre.y + radiusY;
    glVertex2f(v[0], v[1]);
    glEnd();
    if (cull)
    {
        glEnable(GL_CULL_FACE);
    }
}

/*-----------------------------------------------------------------------------
    Name        : primCircleBorder
    Description : Draw a special type of circle with a solid inner with a
                    alpha ramped outer ring.
    Inputs      : x, y - location of centre of image
                  radInner - radius of the inner circle
                  radOuter - total radius of the inner and outer circles
                  nSlices - number of radial slices must be multiple of 2
                  colInner - color of inner circle
                  colOuter - color of the outer edge
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/

void primCircleBorder(sdword x, sdword y, sdword radInner, sdword radOuter, sdword nSlices, color colInner)
{
    sdword index;
    real32 centreX, centreY;
    double theta, addAmount;
    real32 radXInner, radXOuter, radYInner, radYOuter;
    real32 x0, y0, x1, y1, x2, y2;
    real32 sinTheta, cosTheta;
    ubyte red = colRed(colInner);
    ubyte green = colGreen(colInner);
    ubyte blue = colBlue(colInner);

    dbgAssertOrIgnore(nSlices >= 3);

    centreX = primScreenToGLX(x);                           //make floating-point versions of parameters
    centreY = primScreenToGLY(y);
    radXInner = primScreenToGLScaleX(radInner);
    radYInner = primScreenToGLScaleY(radInner);
    radXOuter = primScreenToGLScaleX(radOuter);
    radYOuter = primScreenToGLScaleY(radOuter);
    addAmount = (double)(2.0f * PI / (real32)(nSlices - 1));
    theta = addAmount;

    x0 = x2 = centreX;
    y0 = centreY - radYInner;
    y2 = centreY - radYOuter;

    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    if (nSlices * 9 <= P2D_MAX && rlPart2DBegin())
    {   // each slice's fan (5 points) as its 3 triangles
        sdword n = 0;
        for (index = 0; index < nSlices; index++)
        {
            real32 cx0 = x0, cy0 = y0;
            sinTheta = (real32)sin(theta);
            cosTheta = (real32)cos(theta);
            x0 = centreX + sinTheta * radXInner;
            y0 = centreY + cosTheta * radYInner;
            x1 = centreX + sinTheta * radXOuter;
            y1 = centreY + cosTheta * radYOuter;
            p2dV(n + 0, cx0, cy0, red, green, blue, P2D_A4(255));
            p2dV(n + 1, centreX, centreY, red, green, blue, P2D_A4(255));
            p2dV(n + 2, x0, y0, red, green, blue, P2D_A4(255));
            p2dV(n + 3, x1, y1, red, green, blue, P2D_A4(0));
            p2dV(n + 4, x2, y2, red, green, blue, P2D_A4(0));
            n += 5;
            x2 = x1;
            y2 = y1;
            theta += addAmount;
        }
        {   // fans to triangles (p2dEmit takes one primitive)
            sdword k, o = 0;
            for (k = 0; k < n; k += 5)
            {
                sdword i;
                for (i = 1; i < 4; i++)
                {
                    p2dOut(o++, k, FALSE);
                    p2dOut(o++, k + i, FALSE);
                    p2dOut(o++, k + i + 1, FALSE);
                }
            }
            rlPart2DAdd(GL_TRIANGLES, (const real32 (*)[2])p2dOutXY, (const ubyte (*)[4])p2dOutCol, NULL, o, 0.0f);
        }
        p2dEnd(n - 1);
        glDisable(GL_BLEND);
        glShadeModel(GL_FLAT);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    for (index = 0; index < nSlices; index++)
    {
        glBegin(GL_TRIANGLE_FAN);
        
        primColor4ub(red, green, blue, 255);
        glVertex2f(x0, y0);                                 //2 common points

        primColor4ub(red, green, blue, 255);
        glVertex2f(centreX, centreY);

        sinTheta = (real32)sin(theta);
        cosTheta = (real32)cos(theta);

        x0 = centreX + sinTheta * radXInner;
        y0 = centreY + cosTheta * radYInner;

        primColor4ub(red, green, blue, 255);
        glVertex2f(x0, y0);                                 //complete

        x1 = centreX + sinTheta * radXOuter;
        y1 = centreY + cosTheta * radYOuter;

        primColor4ub(red, green, blue, 0);
        glVertex2f(x1, y1);                                 //complete
        
        primColor4ub(red, green, blue, 0);
        glVertex2f(x2, y2);
        x2 = x1;
        y2 = y1;

        glEnd();
        theta += addAmount;
    }
    glDisable(GL_BLEND);
    glShadeModel(GL_FLAT);
}


/*-----------------------------------------------------------------------------
    Name        : primBlurryPoint2
    Description : Renders a 2D blurry dot in a specified color.
    Inputs      : x, y - location of the point on-screen
                  c - color to draw it in
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
#define PD1_FuzzyPointYStart     -1
#define PD1_FuzzyPointYEnd       2
#define PD1_FuzzyPointXStart     -1
#define PD1_FuzzyPointXEnd       2
#define PD1_FuzzyPointHeight     4
#define PD1_FuzzyPointWidth      4

#define PD2_FuzzyPointYStart     -2
#define PD2_FuzzyPointYEnd       3
#define PD2_FuzzyPointXStart     -2
#define PD2_FuzzyPointXEnd       3
#define PD2_FuzzyPointHeight     6
#define PD2_FuzzyPointWidth      6
/*
ubyte p2dAlphaArray[PD1_FuzzyPointWidth][PD1_FuzzyPointHeight] =
{
    {0x10, 0x20, 0x10},
    {0x20, 0x3f, 0x20},
    {0x10, 0x20, 0x10},
};
*/
//1x1 pixel alpha'd out
/*
ubyte p2dAlphaArray1[PD1_FuzzyPointWidth][PD1_FuzzyPointHeight] =
{
    {0x07, 0x0e, 0x0e, 0x07},
    {0x0e, 0x1d, 0x1d, 0x0e},
    {0x0e, 0x1d, 0x1c, 0x0e},
    {0x07, 0x0e, 0x0e, 0x07},
};
*/
//1x1 pixel alpha'd out
ubyte p2dAlphaArray1[PD1_FuzzyPointWidth][PD1_FuzzyPointHeight] =
{
    {(0x0e * 2), (0x1c * 2), (0x1c * 2), (0x0e * 2)},
    {(0x1c * 2), (0x3a * 2), (0x3a * 2), (0x1c * 2)},
    {(0x1c * 2), (0x3a * 2), (0x3a * 2), (0x1c * 2)},
    {(0x0e * 2), (0x1c * 2), (0x1c * 2), (0x0e * 2)},
};
//2x2 pixel alpha'd out
ubyte p2dAlphaArray2[PD2_FuzzyPointWidth][PD2_FuzzyPointHeight] =
{
    {(0x04 * 2), (0x09 * 2), (0x13 * 2), (0x13 * 2), (0x09 * 2), (0x04 * 2)},
    {(0x0a * 2), (0x1a * 2), (0x2d * 2), (0x2d * 2), (0x1a * 2), (0x0a * 2)},
    {(0x13 * 2), (0x2d * 2), (0x4f * 2), (0x4f * 2), (0x2d * 2), (0x13 * 2)},
    {(0x13 * 2), (0x2d * 2), (0x4f * 2), (0x4f * 2), (0x2d * 2), (0x13 * 2)},
    {(0x0a * 2), (0x1a * 2), (0x2d * 2), (0x2d * 2), (0x1a * 2), (0x0a * 2)},
    {(0x04 * 2), (0x09 * 2), (0x13 * 2), (0x13 * 2), (0x09 * 2), (0x04 * 2)}
};
void primBlurryPoint2(sdword x, sdword y, color c)
{
    sdword iX, iY;
    ubyte *alpha, red = colRed(c), green = colGreen(c), blue = colBlue(c);

    glEnable(GL_BLEND);
    if (rlPart2DBegin())
    {
        sdword n = 0;
        alpha = &p2dAlphaArray1[0][0];
        for (iY = PD1_FuzzyPointYStart; iY <= PD1_FuzzyPointYEnd; iY++)
        {
            for (iX = PD1_FuzzyPointXStart; iX <= PD1_FuzzyPointXEnd; iX++, alpha++)
            {
                p2dV(n++, primScreenToGLX((x + iX)), primScreenToGLY((y + iY)), red, green, blue, P2D_A4(*alpha));
            }
        }
        p2dEmit(GL_POINTS, n, FALSE, 0.0f);
        rlPartEnd();
        P2D_COUNT(XRCOUNT_2D);
        primColor4ub(0, 0, 0, 0xff);
        glDisable(GL_BLEND);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_POINTS);
    alpha = &p2dAlphaArray1[0][0];
    for (iY = PD1_FuzzyPointYStart; iY <= PD1_FuzzyPointYEnd; iY++)
    {
        for (iX = PD1_FuzzyPointXStart; iX <= PD1_FuzzyPointXEnd; iX++, alpha++)
        {
            primColor4ub(red, green, blue, *alpha);
            glVertex2f(primScreenToGLX((x + iX)), primScreenToGLY((y + iY)));
        }
    }
    glEnd();
    primColor4ub(0, 0, 0, 0xff);
    glDisable(GL_BLEND);
}
void primBlurryPoint22(sdword x, sdword y, color c)
{
    sdword iX, iY;
    ubyte *alpha, red = colRed(c), green = colGreen(c), blue = colBlue(c);

    glEnable(GL_BLEND);
    if (rlPart2DBegin())
    {
        sdword n = 0;
        alpha = &p2dAlphaArray2[0][0];
        for (iY = PD2_FuzzyPointYStart; iY <= PD2_FuzzyPointYEnd; iY++)
        {
            for (iX = PD2_FuzzyPointXStart; iX <= PD2_FuzzyPointXEnd; iX++, alpha++)
            {
                p2dV(n++, primScreenToGLX((x + iX)), primScreenToGLY((y + iY)), red, green, blue, P2D_A4(*alpha));
            }
        }
        p2dEmit(GL_POINTS, n, FALSE, 0.0f);
        rlPartEnd();
        P2D_COUNT(XRCOUNT_2D);
        primColor4ub(0, 0, 0, 0xff);
        glDisable(GL_BLEND);
        return;
    }
    P2D_COUNT(XRCOUNT_2D_OLD);
    glBegin(GL_POINTS);
    alpha = &p2dAlphaArray2[0][0];
    for (iY = PD2_FuzzyPointYStart; iY <= PD2_FuzzyPointYEnd; iY++)
    {
        for (iX = PD2_FuzzyPointXStart; iX <= PD2_FuzzyPointXEnd; iX++, alpha++)
        {
            primColor4ub(red, green, blue, *alpha);
            glVertex2f(primScreenToGLX((x + iX)), primScreenToGLY((y + iY)));
        }
    }
    glEnd();
    primColor4ub(0, 0, 0, 0xff);
    glDisable(GL_BLEND);
}

/*-----------------------------------------------------------------------------
    Name        : primPointLineIntersection
    Description : Computes an intersection of a point and a line segment
    Inputs      : xp/yp - location of point
                  x/y|0/1 - endpoints of the line segment
    Outputs     :
    Return      : positive/negative for different sides
----------------------------------------------------------------------------*/
real32 primPointLineIntersection(real32 xp, real32 yp, real32 x0, real32 y0, real32 x1, real32 y1)
{
    return((y0 - y1) * xp + (x1 - x0) * yp + (x0 * y1 - y0 * x1));
}

