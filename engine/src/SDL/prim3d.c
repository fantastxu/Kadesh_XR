/*=============================================================================
    Name    : prim3d.c
    Purpose : Draw 3d primitives.

    Created 7/1/1997 by lmoloney
    Copyright Relic Entertainment, Inc.  All rights reserved.
=============================================================================*/

#include "prim3d.h"

#include <math.h>
#include <stdlib.h>

#include "Debug.h"
#include "FastMath.h"
#include "FastMath.h"
#include "glinc.h"
#include "LinkedList.h"
#include "Memory.h"
#include "render.h"
#include "rlpart.h"
#include "texreg.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif

#ifdef _WIN32
    #include <windows.h>
#endif

#define sizeofverticearray(x)   sizeof(vertice_array) + (sizeof(vector) * (x-1))

typedef struct
{
    Node   node;
    udword num_vertices;
    uword  axis;
    vector vertice[1];
} vertice_array;

//globals
LinkedList CircleList;

/*-----------------------------------------------------------------------------
    Render layer (3B stage D): lines, circles, points and the solid and textured
    billboards go into the particle queue (rlpart.c) when rlPartPrimBegin allows (native
    drawing, HW_RL_PRIM / debug.hw.rlprim not 0, lighting and fog off): same vertices and
    colours, transformed to eye space there, drawn with others of the same state in one
    native draw for both eyes. The GL state changes the old paths leave behind (blend
    function, blending, shade model, point size) are made the same way. Within a deferred
    stretch (rlPartDefer: the main view's render list, the post-object callback, the
    sensors manager's blobs and movement mechanism) they wait for the next draw.
-----------------------------------------------------------------------------*/
#define PRIM3D_MAX_POINTS   1040    // circles up to 256 slices with spokes

static real32 prim3dPoints[PRIM3D_MAX_POINTS][3];
static ubyte prim3dColors[PRIM3D_MAX_POINTS][4];

#ifdef HW_ENABLE_XR
#define PRIM3D_COUNT(what)  xrPerfCount(what, 1)
#else
#define PRIM3D_COUNT(what)
#endif

static void prim3dPoint(sdword i, real32 x, real32 y, real32 z)
{
    prim3dPoints[i][0] = x;
    prim3dPoints[i][1] = y;
    prim3dPoints[i][2] = z;
}

// prim3dPoints[0..n) as line pairs, all in colour c (alpha a), blending as rlPartLines
static void prim3dLinesQueue(sdword n, color c, ubyte a, sdword blend)
{
    GLfloat lineWidth = 1.0f;
    sdword i;

    for (i = 0; i < n; i++)
    {
        prim3dColors[i][0] = colRed(c);
        prim3dColors[i][1] = colGreen(c);
        prim3dColors[i][2] = colBlue(c);
        prim3dColors[i][3] = a;
    }
    glGetFloatv(GL_LINE_WIDTH, &lineWidth);
    rlPartLines((const real32 (*)[3])prim3dPoints, (const ubyte (*)[4])prim3dColors, n, blend, lineWidth);
    rlPartEnd();
    PRIM3D_COUNT(XRCOUNT_PRIM);
}

// one point in colour c (alpha a), point size, blending as rlPartPoints
static void prim3dPointQueue(vector *p, real32 size, color c, ubyte a, sdword blend)
{
    prim3dPoint(0, p->x, p->y, p->z);
    prim3dColors[0][0] = colRed(c);
    prim3dColors[0][1] = colGreen(c);
    prim3dColors[0][2] = colBlue(c);
    prim3dColors[0][3] = a;
    rlPartPoints((const real32 (*)[3])prim3dPoints, (const ubyte (*)[4])prim3dColors, 1, blend, size);
    rlPartEnd();
    PRIM3D_COUNT(XRCOUNT_PRIM);
}

// the old triangle fan (centre, nSlices points around from the top, the top again) as
// triangles in colour c (alpha a), untextured or, with texturing left on, sampling the
// bound texture at the current texture coordinate; FALSE if the queue can't draw it now
static bool32 prim3dFanQueue(vector *centre, real32 radius, sdword nSlices, color c, ubyte a)
{
    GLboolean depthMask = GL_TRUE;
    sdword index, n = 0, blend;
    double theta;
    real32 x0, y0;

    rlPartMeshRun run;
    bool32 textured;

    if (nSlices < 1 || nSlices * 3 > PRIM3D_MAX_POINTS)
    {
        return FALSE;
    }
    textured = glIsEnabled(GL_TEXTURE_2D);
    if (textured)
    {   // texturing left on: the old fan samples the bound texture at the current coordinate
        if (!rlPartMeshRunState(&run, TRUE) || run.untextured)
        {
            return FALSE;
        }
        blend = 0;
    }
    else
    {
        blend = rlPartBlendNow();
        if (blend < 0)
        {
            return FALSE;
        }
    }
    x0 = centre->x;                                         // the top point
    y0 = centre->y + radius;
    for (index = 0, theta = 0.0; index < nSlices; index++)
    {
        real32 x1, y1;
        theta += 2.0 * PI / (double)nSlices;
        if (index == nSlices - 1)
        {                                                   // the closing point
            x1 = centre->x;
            y1 = centre->y + radius;
        }
        else
        {
            x1 = centre->x + (real32)(sin(theta)) * radius;
            y1 = centre->y + (real32)(cos(theta)) * radius;
        }
        prim3dPoint(n++, centre->x, centre->y, centre->z);
        prim3dPoint(n++, x0, y0, centre->z);
        prim3dPoint(n++, x1, y1, centre->z);
        x0 = x1;
        y0 = y1;
    }
    if (textured)
    {
        static real32 uv[PRIM3D_MAX_POINTS][2];
        GLfloat t[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        glGetFloatv(GL_CURRENT_TEXTURE_COORDS, t);
        for (index = 0; index < n; index++)
        {
            uv[index][0] = t[0];
            uv[index][1] = t[1];
        }
        run.color[0] = colRed(c);
        run.color[1] = colGreen(c);
        run.color[2] = colBlue(c);
        run.color[3] = a;
        rlPartMeshTriangles(&run, (const real32 (*)[3])prim3dPoints, (const real32 (*)[2])uv, n);
        rlPartEnd();
        PRIM3D_COUNT(XRCOUNT_PRIM);
        return TRUE;
    }
    for (index = 0; index < n; index++)
    {
        prim3dColors[index][0] = colRed(c);
        prim3dColors[index][1] = colGreen(c);
        prim3dColors[index][2] = colBlue(c);
        prim3dColors[index][3] = a;
    }
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    rlPartTriangles((const real32 (*)[3])prim3dPoints, (const ubyte (*)[4])prim3dColors, n, blend,
                    depthMask, glIsEnabled(GL_CULL_FACE));
    rlPartEnd();
    PRIM3D_COUNT(XRCOUNT_PRIM);
    return TRUE;
}

// the old textured square (triangle strip on z = 0 around p1) with the texture bound and
// the state set now, colour c with alpha (textureAlpha: the texture has alpha, TRF_Alpha);
// FALSE if the queue can't draw it now
static bool32 prim3dTextureQueue(vector *p1, real32 halfsize, color c, real32 alpha, bool32 textureAlpha)
{
    static const real32 corner[6][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { -1, 1 }, { 1, -1 }, { 1, 1 } };
    real32 positions[6][3], uv[6][2];
    rlPartMeshRun run;
    sdword i;

    if (!rlPartMeshRunStateEnv(&run, TRUE, TRUE) || run.untextured)
    {
        return FALSE;
    }
    run.color[3] = alpha <= 0.0f ? 0 : alpha >= 1.0f ? 255 : (ubyte)(alpha * 255.0f + 0.5f);
    if (run.replace)
    {   // GL_REPLACE: the texture's colour; its alpha, or for textures without one the colour's
        run.color[0] = run.color[1] = run.color[2] = 255;
        if (textureAlpha)
        {
            run.color[3] = 255;
        }
    }
    else
    {
        run.color[0] = colRed(c);
        run.color[1] = colGreen(c);
        run.color[2] = colBlue(c);
    }
    for (i = 0; i < 6; i++)
    {   // the strip's triangles: 0 1 2, 2 1 3
        positions[i][0] = p1->x + corner[i][0] * halfsize;
        positions[i][1] = p1->y + corner[i][1] * halfsize;
        positions[i][2] = 0.0f;
        uv[i][0] = corner[i][0] > 0.0f ? 1.0f : 0.0f;
        uv[i][1] = corner[i][1] > 0.0f ? 1.0f : 0.0f;
    }
    rlPartMeshTriangles(&run, (const real32 (*)[3])positions, (const real32 (*)[2])uv, 6);
    rlPartEnd();
    PRIM3D_COUNT(XRCOUNT_PRIM);
    return TRUE;
}

/*=============================================================================
    Functions:
=============================================================================*/
/*-----------------------------------------------------------------------------
    Name        : primLine3
    Description : Draw a line in 3D using having a thickness of 1 pixel
    Inputs      : p1, p2 - end points of line segment to draw
                  c - color to draw it in.
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primLine3(vector *p1, vector *p2, color c)
{
    bool32 blendon = FALSE;

    if (rlPartPrimBegin())
    {   // (blending on, alpha 1: as the old path; blending is back as it was)
        rndAdditiveBlends(FALSE);
        prim3dPoint(0, p1->x, p1->y, p1->z);
        prim3dPoint(1, p2->x, p2->y, p2->z);
        prim3dLinesQueue(2, c, 255, 1);
        return;
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    blendon = glIsEnabled(GL_BLEND);
    if (!blendon) glEnable(GL_BLEND);
    glEnable(GL_LINE_SMOOTH);
    rndAdditiveBlends(FALSE);

    glBegin(GL_LINES);
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3fv((const GLfloat *)p1);
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3fv((const GLfloat *)p2);
    glEnd();

    if (!blendon) glDisable(GL_BLEND);
    glDisable(GL_LINE_SMOOTH);
}

/*-----------------------------------------------------------------------------
    Name        : primCircleSolid3
    Description : Draw a solid circle on the z = centre->z plane
    Inputs      : centre - centre point (in 3D coords) of the circle
                  radius - radius of circle (actually, distance
                    from centre to vertices)
                  nSlices - number of polygons to draw
                  c - color of circle
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primCircleSolid3(vector *centre, real32 radius, sdword nSlices, color c)
{
    sdword index;
    GLfloat v[3];
    double theta;

    if (rlPartPrimBegin() && prim3dFanQueue(centre, radius, nSlices, c, 255))
    {
        return;
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    v[0] = centre->x;
    v[1] = centre->y;
    v[2] = centre->z;
    glBegin(GL_TRIANGLE_FAN);
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3fv(v);                                          //centre vertex
    for (index = 0, theta = 0.0; index < nSlices; index++)
    {
        v[0] = centre->x + (real32)(sin(theta)) * radius;
        v[1] = centre->y + (real32)(cos(theta)) * radius;
        theta += 2.0 * PI / (double)nSlices;
        glColor3ub(colRed(c), colGreen(c), colBlue(c));
        glVertex3fv(v);                                      //vertex on outer rim
    }
    v[0] = centre->x;
    v[1] = centre->y + radius;
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3fv(v);                                          //final vertex on outer rim
    glEnd();
}

void primCircleSolid3Fade(vector *centre, real32 radius, sdword nSlices, color c, real32 fade)
{
    sdword index;
    GLfloat v[3];
    double theta;
    GLboolean blend = glIsEnabled(GL_BLEND);

    if (!blend)
    {
        glEnable(GL_BLEND);
        rndAdditiveBlends(FALSE);
    }

    if (rlPartPrimBegin() && prim3dFanQueue(centre, radius, nSlices, c, (ubyte)(fade * 255.0f)))
    {
        if (!blend)
        {
            glDisable(GL_BLEND);
        }
        return;
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    v[0] = centre->x;
    v[1] = centre->y;
    v[2] = centre->z;
    glBegin(GL_TRIANGLE_FAN);
    glColor4ub(colRed(c), colGreen(c), colBlue(c), (ubyte)(fade * 255.0f));
    glVertex3fv(v);                                          //centre vertex
    for (index = 0, theta = 0.0; index < nSlices; index++)
    {
        v[0] = centre->x + (real32)(sin(theta)) * radius;
        v[1] = centre->y + (real32)(cos(theta)) * radius;
        theta += 2.0 * PI / (double)nSlices;
        glColor4ub(colRed(c), colGreen(c), colBlue(c), (ubyte)(fade * 255.0f));
        glVertex3fv(v);                                      //vertex on outer rim
    }
    v[0] = centre->x;
    v[1] = centre->y + radius;
    glColor4ub(colRed(c), colGreen(c), colBlue(c), (ubyte)(fade * 255.0f));
    glVertex3fv(v);                                          //final vertex on outer rim
    glEnd();

    if (!blend)
    {
        glDisable(GL_BLEND);
    }
}


/*-----------------------------------------------------------------------------
    Name        : primCreateNewCircleVerticeArray
    Description : Creates a set of vertices defining a unit circle around the axis given
    Inputs      : nSlices - the number of polygons in the unit circle,
                  axis - the axis around which the circle is drawn
    Outputs     : Allocates some memory and stuff
    Return      : the new vertice array
----------------------------------------------------------------------------*/
vertice_array *primCreateNewCircleVerticeArray(sdword nSlices, uword axis)
{
    udword i;
    double theta = 0.0;
    vertice_array *vertices = (vertice_array *)memAlloc(sizeofverticearray(nSlices+1), "circle_vertices", NonVolatile);

    vertices->num_vertices = nSlices + 1;
    vertices->axis         = axis;

    for (i = 0; i < vertices->num_vertices; i++)
    {
        switch (axis)
        {
            case X_AXIS:
                vertices->vertice[i].x = 0.0;
                vertices->vertice[i].y = (real32)(cos(theta));
                vertices->vertice[i].z = (real32)(sin(theta));
                break;
            case Y_AXIS:
                vertices->vertice[i].x = (real32)(sin(theta));
                vertices->vertice[i].y = 0.0;
                vertices->vertice[i].z = (real32)(cos(theta));
                break;
            case Z_AXIS:
                vertices->vertice[i].x = (real32)(sin(theta));
                vertices->vertice[i].y = (real32)(cos(theta));
                vertices->vertice[i].z = 0.0;
                break;
        }
        theta += 2.0 * PI / (double)nSlices;
    }

    listAddNode(&CircleList, &vertices->node, vertices);

    return vertices;
}


/*-----------------------------------------------------------------------------
    Name        : primCircleOutline3
    Description : Draw a solid circle on the z = centre->z plane
    Inputs      : centre - centre point (in 3D coords) of the circle
                  radius - radius of circle (actually, distance
                    from centre to vertices)
                  nSlices - number of polygons to draw
                  nSpokes - number of 'spokes' which actually get drawn.
                    nSlices should integer divide by this with no remainder.
                  color - color of circle
                  axis - axis on which to draw the circle
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void primCircleOutline3(vector *centre, real32 radius, sdword nSlices,
                        sdword nSpokes, color color, uword axis)
{
    Node *node;
    vertice_array *vertices;
    register vector *vec_ptr;
    sdword index;
    GLfloat c[3], rim[3];

    // find the vertice list containing the unit circle that has the same
    // number of slices and is aligned along the same axis as the circle to be drawn
    node = CircleList.head;
    while (node != NULL)
    {
        vertices = (vertice_array *)listGetStructOfNode(node);
        if ((vertices->num_vertices == (nSlices + 1)) && (vertices->axis == axis))
        {
            //found the correct unit circle
            break;
        }

        node = node->next;
    }

    //if the unit circle isn't found, generate a new one
    if (node == NULL)
    {
        vertices = primCreateNewCircleVerticeArray(nSlices, axis);
    }

    if (nSpokes != 0)
    {
        nSpokes = nSlices / nSpokes;
    }

    if (nSlices <= 256 && rlPartPrimBegin())
    {   // the loop's segments (rim point i to i + 1, the last back to the first) and the spokes
        sdword n = 0;
        glShadeModel(GL_SMOOTH);
        rndAdditiveBlends(FALSE);
        vec_ptr = &vertices->vertice[0];
        for (index = 0; index <= nSlices; index++)
        {
            vector *next = &vertices->vertice[index < nSlices ? index + 1 : 0];
            prim3dPoint(n++, centre->x + vec_ptr[index].x * radius, centre->y + vec_ptr[index].y * radius,
                        centre->z + vec_ptr[index].z * radius);
            prim3dPoint(n++, centre->x + next->x * radius, centre->y + next->y * radius,
                        centre->z + next->z * radius);
        }
        if (nSpokes)
        {
            for (index = 0; index <= nSlices; index += nSpokes)
            {
                prim3dPoint(n++, centre->x, centre->y, centre->z);
                prim3dPoint(n++, centre->x + vec_ptr[index].x * radius, centre->y + vec_ptr[index].y * radius,
                            centre->z + vec_ptr[index].z * radius);
            }
        }
        prim3dLinesQueue(n, color, 255, 1);                // (blending on, alpha 1)
        glDisable(GL_BLEND);
        return;
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    c[0] = centre->x;                                       //compute centre point
    c[1] = centre->y;
    c[2] = centre->z;

    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    glEnable(GL_LINE_SMOOTH);
    rndAdditiveBlends(FALSE);

    vec_ptr = &vertices->vertice[0];

    switch (axis)
    {
        case X_AXIS:
            rim[0] = centre->x + vec_ptr->x * radius;

            //draw the circle
            glBegin(GL_LINE_LOOP);
            for (index = 0; index <= nSlices; index++, vec_ptr++)
            {
                rim[1] = centre->y + vec_ptr->y * radius;
                rim[2] = centre->z + vec_ptr->z * radius;
                glColor3ub(colRed(color), colGreen(color), colBlue(color));
                glVertex3fv(rim);                                   //vertex on rim
            }
            glEnd();

            //now draw the spokes
            if (nSpokes)
            {
                vec_ptr = &vertices->vertice[0];
                glBegin(GL_LINES);
                for (index = 0; index <= nSlices; index += nSpokes, vec_ptr += nSpokes)
                {
                    rim[1] = centre->y + vec_ptr->y * radius;
                    rim[2] = centre->z + vec_ptr->z * radius;
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(c);
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(rim);
                }
                glEnd();
            }
            break;

        case Y_AXIS:
            rim[1] = centre->y + vec_ptr->y * radius;

            //draw the circle
            glBegin(GL_LINE_LOOP);
            for (index = 0; index <= nSlices; index++, vec_ptr++)
            {
                rim[0] = centre->x + vec_ptr->x * radius;
                rim[2] = centre->z + vec_ptr->z * radius;
                glColor3ub(colRed(color), colGreen(color), colBlue(color));
                glVertex3fv(rim);                                   //vertex on rim
            }
            glEnd();

            //draw the spokes
            if (nSpokes)
            {
                vec_ptr = &vertices->vertice[0];
                glBegin(GL_LINES);
                for (index = 0; index <= nSlices; index += nSpokes, vec_ptr += nSpokes)
                {
                    rim[0] = centre->x + vec_ptr->x * radius;
                    rim[2] = centre->z + vec_ptr->z * radius;
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(c);
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(rim);
                }
                glEnd();
            }
            break;

        case Z_AXIS:
            rim[2] = centre->z + vec_ptr->z * radius;

            //draw the circle
            glBegin(GL_LINE_LOOP);
            for (index = 0; index <= nSlices; index++, vec_ptr++)
            {
                rim[0] = centre->x + vec_ptr->x * radius;
                rim[1] = centre->y + vec_ptr->y * radius;
                glColor3ub(colRed(color), colGreen(color), colBlue(color));
                glVertex3fv(rim);                                   //vertex on rim
            }
            glEnd();

            //draw the spokes
            if (nSpokes)
            {
                vec_ptr = &vertices->vertice[0];
                glBegin(GL_LINES);
                for (index = 0; index <= nSlices; index += nSpokes, vec_ptr += nSpokes)
                {
                    rim[0] = centre->x + vec_ptr->x * radius;
                    rim[1] = centre->y + vec_ptr->y * radius;
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(c);
                    glColor3ub(colRed(color), colGreen(color), colBlue(color));
                    glVertex3fv(rim);
                }
                glEnd();
            }
            break;

        default:
            break;
    }

    glDisable(GL_BLEND);
    glDisable(GL_LINE_SMOOTH);
}

/*-----------------------------------------------------------------------------
    Name        : primCircleOutlineZ
    Description : Similar to the previous function, except that it has no spokes
                    and is optimized for circles aligned to the Z-axis.
    Inputs      : centre - where to draw it.
                  radius - obvious
                  nSegments - number of line segments to make up the circle
                  c - color to draw in
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primCircleOutlineZ(vector *centre, real32 radius, sdword nSegments, color c)
{
    //now that primCircleOutline3 has been optimized, it is faster than this one
    //this one can probably still be tweaked even further, so I'll leave it here
    primCircleOutline3(centre, radius, nSegments, 0, c, Z_AXIS);
/*
    GLfloat rim[3];
    double theta, thetaDelta;
    real32 x, y;

    theta = 0.0f;
    thetaDelta = 2.0 * PI / (double)nSegments;
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    rndGLStateLog("primCircleOutlineZ");
    x = centre->x;
    y = centre->y;
    rim[2] = centre->z;
    glBegin(GL_LINE_STRIP);
    for (; nSegments >= 0; nSegments--)
    {
        rim[0] = x + (real32)sin(theta) * radius;
        rim[1] = y + (real32)cos(theta) * radius;
        glVertex3fv(rim);
        theta += thetaDelta;
    }
    glEnd();
*/
}

/*-----------------------------------------------------------------------------
    Name        : primEllipseOutlineZ
    Description : Draw an axis-aligned ellipse centred about a specified point on the Z plane
    Inputs      : centre - centre of the ellipse
                  rx - x - axis radius
                  ry - y - axis radius
                  nSegments - number of segments
                  c - color of ellipse
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primEllipseOutlineZ(vector *centre, real32 rx, real32 ry, sdword nSegments, color c)
{
    GLfloat rim[3];
    double theta, thetaDelta;
    real32 x, y;

    theta = 0.0f;
    thetaDelta = 2.0 * PI / (double)nSegments;
    x = centre->x;
    y = centre->y;
    rim[2] = centre->z;
    if (nSegments >= 1 && nSegments * 2 <= PRIM3D_MAX_POINTS && rlPartPrimBegin())
    {
        sdword blend = rlPartBlendNow();
        if (blend >= 0)
        {   // the strip's segments
            sdword n = 0;
            real32 x0 = x + (real32)sin(theta) * rx, y0 = y + (real32)cos(theta) * ry;
            for (; nSegments > 0; nSegments--)
            {
                theta += thetaDelta;
                prim3dPoint(n++, x0, y0, rim[2]);
                x0 = x + (real32)sin(theta) * rx;
                y0 = y + (real32)cos(theta) * ry;
                prim3dPoint(n++, x0, y0, rim[2]);
            }
            prim3dLinesQueue(n, c, 255, blend);
            return;
        }
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);
    glBegin(GL_LINE_STRIP);
    for (; nSegments >= 0; nSegments--)
    {
        rim[0] = x + (real32)sin(theta) * rx;
        rim[1] = y + (real32)cos(theta) * ry;
        glColor3ub(colRed(c), colGreen(c), colBlue(c));
        glVertex3fv(rim);
        theta += thetaDelta;
    }
    glEnd();
}

/*-----------------------------------------------------------------------------
    Name        : primPoint3
    Description : Draw a 3D point
    Inputs      : p1 - location of point
                  c - color of point
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primPoint3(vector *p1, color c)
{
    if (rlPartPrimBegin())
    {
        sdword blend = rlPartBlendNow();
        if (blend >= 0)
        {
            GLfloat size = 1.0f;
            glGetFloatv(GL_POINT_SIZE, &size);
            prim3dPointQueue(p1, size, c, 255, blend);
            return;
        }
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);
    glBegin(GL_POINTS);
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3f(p1->x, p1->y, p1->z);                        //!!! no size
    glEnd();
}

static bool32 gFastBlends;
static bool32 gWasBlending;

/*-----------------------------------------------------------------------------
    Name        : primBeginPointSize3Fade
    Description : begin drawing multiple 3D points
    Inputs      : size - size of point (ie. 1.0f, 2.0f, ...)
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primBeginPointSize3Fade(real32 size)
{
    glPointSize(size);
    gWasBlending = glIsEnabled(GL_BLEND);
    if (!gWasBlending)
    {
        glEnable(GL_BLEND);
    }
    rndAdditiveBlends(FALSE);
    glBegin(GL_POINTS);
}

/*-----------------------------------------------------------------------------
    Name        : primNextPointSize3Fade
    Description : render a 3D point (call from inside Begin/End block only)
    Inputs      : p1 - location of point
                  c - color of point
                  fade - fadeness of point (1.0f == no fade, 0.0f == faded to black)
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primNextPointSize3Fade(vector* p1, color c, real32 fade)
{
    sdword ifade = (sdword)(fade * 255.0f);
    if (gFastBlends)
    {
        glColor4ub((GLubyte)colRed(c),
                   (GLubyte)colGreen(c),
                   (GLubyte)colBlue(c),
                   (GLubyte)ifade);
    }
    else
    {
        glColor3ub((GLubyte)(((sdword)colRed(c) * ifade) >> 8),
                   (GLubyte)(((sdword)colGreen(c) * ifade) >> 8),
                   (GLubyte)(((sdword)colBlue(c) * ifade) >> 8));
    }
}

/*-----------------------------------------------------------------------------
    Name        : primEndPointSize3Fade
    Description : end multiple point mode
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void primEndPointSize3Fade(void)
{
    glEnd();
    if (gFastBlends && !gWasBlending)
    {
        glDisable(GL_BLEND);
    }
}

/*-----------------------------------------------------------------------------
    Name        : primPointSize3
    Description : Draw a 3D point with size
    Inputs      : p1 - location of point
                  size - physical size of point
                  c - color of point
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primPointSize3(vector *p1, real32 size, color c)
{
    if (rlPartPrimBegin())
    {
        sdword blend = rlPartBlendNow();
        if (blend >= 0)
        {
            prim3dPointQueue(p1, size, c, 255, blend);
            glPointSize(1.0f);
            return;
        }
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);
    glPointSize(size);
    glBegin(GL_POINTS);
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glVertex3f(p1->x, p1->y, p1->z);                        //!!! no size
    glEnd();
    glPointSize(1.0f);
}

void primPointSize3Fade(vector *p1, real32 size, color c, real32 fade)
{
    GLboolean blend = glIsEnabled(GL_BLEND);

    if (!blend)
    {
        glEnable(GL_BLEND);
    }

    if (rlPartPrimBegin())
    {
        sdword mode = rlPartBlendNow();
        if (mode >= 0)
        {
            prim3dPointQueue(p1, size, c, (ubyte)(fade * 255.0f), mode);
            glPointSize(1.0f);
            if (!blend)
            {
                glDisable(GL_BLEND);
            }
            return;
        }
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    glPointSize(size);
    glBegin(GL_POINTS);
    glColor4ub(colRed(c), colGreen(c), colBlue(c), (ubyte)(fade * 255.0f));
    glVertex3f(p1->x, p1->y, p1->z);                        //!!! no size
    glEnd();
    glPointSize(1.0f);

    if (!blend)
    {
        glDisable(GL_BLEND);
    }
}

static void primSolidTexture3_multi(vector* p1, real32 size, color c, trhandle tex)
{
    real32 halfsize;
    texreg* reg;

    halfsize = 0.5f * size;

    rndTextureEnable(TRUE);

    trMakeCurrent(tex);
    reg = trStructureGet(tex);
    if (bitTest(reg->flags, TRF_Alpha))
    {
        glEnable(GL_BLEND);
        glDisable(GL_ALPHA_TEST);
        rndAdditiveBlends(TRUE);
    }

    glBegin(GL_TRIANGLES);

    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);
    
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(p1->x+halfsize, p1->y-halfsize, 0.0f);
    
    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);


    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);

    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);

    glColor3ub(colRed(c), colGreen(c), colBlue(c));
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(p1->x-halfsize, p1->y+halfsize, 0.0f);



    glColor3ub(172, 172, 172);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);
    
    glColor3ub(172, 172, 172);
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(p1->x+halfsize, p1->y-halfsize, 0.0f);
    
    glColor3ub(172, 172, 172);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);


    glColor3ub(172, 172, 172);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);

    glColor3ub(172, 172, 172);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);

    glColor3ub(172, 172, 172);
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(p1->x-halfsize, p1->y+halfsize, 0.0f);

    glEnd();

    glDisable(GL_BLEND);
    rndAdditiveBlends(FALSE);
}

/*-----------------------------------------------------------------------------
    Name        : primSolidTexture3
    Description : Draw a 3D point with size
    Inputs      : p1 - location of point
                  size - physical size of point
                  c - color of point
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void primSolidTexture3(vector *p1, real32 size, color c, trhandle tex)
{
    real32 halfsize;
    real32 biasRed, biasGreen, biasBlue;
    texreg* reg;

    halfsize = 0.5f * size;

    rndTextureEnable(TRUE);
//    glDepthMask(GL_FALSE);

    trMakeCurrent(tex);
    reg = trStructureGet(tex);
    if (bitTest(reg->flags, TRF_Alpha))
    {
        glEnable(GL_BLEND);
        glDisable(GL_ALPHA_TEST);
        rndAdditiveBlends(TRUE);
    }

    if (rlPartPrimBegin() && prim3dTextureQueue(p1, halfsize, c, 1.0f, bitTest(reg->flags, TRF_Alpha)))
    {
        glDisable(GL_BLEND);
        rndAdditiveBlends(FALSE);
        return;
    }
    PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

    biasRed = colReal32(colRed(c));
    biasGreen = colReal32(colGreen(c));
    biasBlue = colReal32(colBlue(c));

    glBegin(GL_TRIANGLE_STRIP);
    glColor3f(biasRed, biasGreen, biasBlue);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);

    glColor3f(biasRed, biasGreen, biasBlue);
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(p1->x+halfsize, p1->y-halfsize, 0.0f);

    glColor3f(biasRed, biasGreen, biasBlue);
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(p1->x-halfsize, p1->y+halfsize, 0.0f);

    glColor3f(biasRed, biasGreen, biasBlue);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);
    glEnd();

    glDisable(GL_BLEND);
//    glDepthMask(GL_TRUE);
    rndAdditiveBlends(FALSE);
}

void primSolidTexture3Fade(vector *p1, real32 size, color c, trhandle tex, real32 fade)
{
   real32 halfsize = size / 2;
   real32 biasRed, biasGreen, biasBlue;
   texreg* reg;

   rndTextureEnable(TRUE);

   trMakeCurrent(tex);
   reg = trStructureGet(tex);
   if (bitTest(reg->flags, TRF_Alpha))
   {
      glEnable(GL_BLEND);
      glDisable(GL_ALPHA_TEST);
      rndAdditiveBlends(TRUE);
   }

   if (rlPartPrimBegin() && prim3dTextureQueue(p1, halfsize, c, fade, bitTest(reg->flags, TRF_Alpha)))
   {
      glDisable(GL_BLEND);
      rndAdditiveBlends(FALSE);
      return;
   }
   PRIM3D_COUNT(XRCOUNT_PRIM_OLD);

   biasRed = colReal32(colRed(c));
   biasGreen = colReal32(colGreen(c));
   biasBlue = colReal32(colBlue(c));

   glBegin(GL_TRIANGLE_STRIP);
   glColor4f(biasRed, biasGreen, biasBlue, fade);
   glTexCoord2f(0.0f, 0.0f);
   glVertex3f(p1->x-halfsize, p1->y-halfsize, 0.0f);

   glColor4f(biasRed, biasGreen, biasBlue, fade);
   glTexCoord2f(1.0f, 0.0f);
   glVertex3f(p1->x+halfsize, p1->y-halfsize, 0.0f);

   glColor4f(biasRed, biasGreen, biasBlue, fade);
   glTexCoord2f(0.0f, 1.0f);
   glVertex3f(p1->x-halfsize, p1->y+halfsize, 0.0f);

   glColor4f(biasRed, biasGreen, biasBlue, fade);
   glTexCoord2f(1.0f, 1.0f);
   glVertex3f(p1->x+halfsize, p1->y+halfsize, 0.0f);
   glEnd();

   glDisable(GL_BLEND);
   rndAdditiveBlends(FALSE);
}


/*-----------------------------------------------------------------------------
    Name        : prim3dStartup
    Description : Initializes some 3d drawing structures
    Inputs      :
    Outputs     : Initializes the circle vertice list
    Return      : void
----------------------------------------------------------------------------*/
void prim3dStartup(void)
{
    listInit(&CircleList);
}


/*-----------------------------------------------------------------------------
    Name        : prim3dShutdown
    Description : Performs shutdown on 3d drawing structures
    Inputs      :
    Outputs     : Deallocates the circle vertice list
    Return      : void
----------------------------------------------------------------------------*/
void prim3dShutdown(void)
{
    listDeleteAll(&CircleList);
}


