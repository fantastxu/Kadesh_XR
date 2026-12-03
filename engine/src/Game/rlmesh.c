/*=============================================================================
    Name    : rlmesh.c
    Purpose : Render layer (3B) mesh path. Each polygon object becomes one vertex buffer
              (position, normal, texture coordinate per polygon corner, in polygon
              order) with runs of polygons that share a material. Drawing a run sets the
              material through the game's own meshCurrentMaterial (texture, culling,
              blending, Shader.c's material colours), then the shader does what
              shColourSet0 does per vertex on the CPU.

    B-0: the path and its plumbing. Known gaps, all for B-1: polygons are not indexed
    (corners shared between polygons are repeated); the special modes (wireframe,
    specular, morphing) never reach here (MESH_OBJECT_RENDER picks other functions).
=============================================================================*/

#include "rlmesh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "AutoLOD.h"
#include "glinc.h"
#include "Memory.h"
#include "render.h"
#include "rlayer.h"
#include "Shader.h"
#include "texreg.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif

// Mesh.c state the old path uses
extern sdword meshPolyMode;
extern bool32 bFade;
extern bool8 g_WireframeHack;
extern void (*meshCurrentMaterial)(materialentry *material, sdword iColorScheme);
extern udword rndTextureEnviron;
extern bool32 rndTextureEnabled;
extern sdword enableSmoothing;
extern sdword texLinearFiltering;

/*-----------------------------------------------------------------------------
    Shader
-----------------------------------------------------------------------------*/
// Attribute locations. gl4es keeps the game's fixed-function arrays in generic attribute
// slots (ARB_vertex_program numbering: 0 vertex, 2 normal, 3 colour, 4 secondary colour,
// 5 fog, 8+ texture coordinates), so on gl4es all three use slots nothing else touches
// (1, 6, 7). Sharing slot 0 breaks the game's arrays: gl4es's glVertexPointer doesn't reset
// the slot's buffer that glVertexAttribPointer set, so the game's next client array pointer
// was taken as an offset into our buffer's CPU copy (crash in the next glDrawElements).
// On desktop compatibility profiles drawing needs attribute 0, so the position is there.
#if defined(HW_USE_GL4ES)
enum { RLM_POSITION = 1, RLM_NORMAL = 6, RLM_TEXCOORD = 7 };
static const char *const rlmAttribs[] = {
    "", "aPosition", "", "", "", "", "aNormal", "aTexCoord"
};
#else
enum { RLM_POSITION = 0, RLM_NORMAL = 6, RLM_TEXCOORD = 7 };
static const char *const rlmAttribs[] = {
    "aPosition", "", "", "", "", "", "aNormal", "aTexCoord"
};
#endif

static const char rlmVertexShader[] =
    "attribute vec3 aPosition;\n"
    "attribute vec3 aNormal;\n"
    "attribute vec2 aTexCoord;\n"
    "uniform mat4 uMVP;\n"
    "uniform vec4 uBase;\n"             // ambient part (rgb) and alpha
    "uniform vec3 uLightDir0;\n"        // lights' directions in the object's space
    "uniform vec3 uLightDir1;\n"
    "uniform vec3 uLightDiffuse0;\n"    // light diffuse x material diffuse (0 if no light)
    "uniform vec3 uLightDiffuse1;\n"
    "uniform vec4 uDock;\n"             // dock light: factor, rgb
    "varying vec4 vColor;\n"
    "varying vec2 vTexCoord;\n"
    "void main()\n"
    "{\n"
    "    vec3 c = uBase.rgb;\n"
    "    c += max(dot(aNormal, uLightDir0), 0.0) * uLightDiffuse0;\n"
    "    c += max(dot(aNormal, uLightDir1), 0.0) * uLightDiffuse1;\n"
    "    if (uDock.x != 0.0)\n"
    "    {\n"
    "        c = c * min(1.1 - uDock.x, 1.0) + uDock.x * uDock.yzw;\n"
    "    }\n"
    "    vColor = vec4(min(c, vec3(1.0)), uBase.a);\n"
    "    vTexCoord = aTexCoord;\n"
    "    gl_Position = uMVP * vec4(aPosition, 1.0);\n"
    "}\n";

static const char rlmFragmentShader[] =
    "uniform sampler2D uTexture;\n"
    "uniform float uTexMode;\n"         // 0 no texture, 1 modulate, 2 replace
    "uniform float uTint;\n"            // debug: tint what this path draws magenta
    "varying vec4 vColor;\n"
    "varying vec2 vTexCoord;\n"
    "void main()\n"
    "{\n"
    "    vec4 c = vColor;\n"
    "    if (uTexMode > 0.5)\n"
    "    {\n"
    "        vec4 t = texture2D(uTexture, vTexCoord);\n"
    "        c = uTexMode > 1.5 ? t : t * c;\n"
    "    }\n"
    "    gl_FragColor = vec4(mix(c.rgb, vec3(1.0, 0.0, 1.0), uTint), c.a);\n"
    "}\n";

static GLuint rlmProgram;
static int rlmProgramFailed;
static int rlmGeneration = -1;      // rlGeneration() the program and buffers belong to
static GLint uMVP, uBase, uLightDir0, uLightDir1, uLightDiffuse0, uLightDiffuse1, uDock;
static GLint uTexture, uTexMode, uTint;
static GLfloat rlmTint;             // HW_RL_TINT=1 (environment, or debug.hw.rltint on Android)
static int rlmStage = 3;            // debugging: HW_RL_STAGE 1 build buffers only, 2 also bind, 3 draw

/*-----------------------------------------------------------------------------
    Buffers, found by polygon object (hash table)
-----------------------------------------------------------------------------*/
typedef struct
{
    sdword material;
    sdword first, count;            // vertices
}
rlmRun;

typedef struct rlmEntry
{
    struct rlmEntry *next;
    polygonobject *object;
    GLuint buffer;
    sdword vertices;
    sdword nRuns;
    rlmRun *runs;
    sdword smoothing, texFilter;    // enableSmoothing and the UV fix-up state it was built with
}
rlmEntry;

#define RLM_BUCKETS 4096
static rlmEntry *rlmTable[RLM_BUCKETS];
static int rlmBufferCount;
static long long rlmBufferBytes;

int rlMeshBufferCount(void) { return rlmBufferCount; }
long long rlMeshBufferBytes(void) { return rlmBufferBytes; }

static unsigned rlmHash(const polygonobject *object)
{
    smemsize p = (smemsize)object;
    return (unsigned)((p >> 4) ^ (p >> 16)) & (RLM_BUCKETS - 1);
}

static void rlmEntryFree(rlmEntry *e, int deleteBuffer)
{
    if (deleteBuffer && e->buffer)
    {
        glDeleteBuffers(1, &e->buffer);
    }
    rlmBufferCount--;
    rlmBufferBytes -= (long long)e->vertices * 8 * sizeof(GLfloat);
    free(e->runs);
    free(e);
}

static void rlmDropAll(int deleteBuffers)
{
    int i;
    for (i = 0; i < RLM_BUCKETS; i++)
    {
        while (rlmTable[i] != NULL)
        {
            rlmEntry *e = rlmTable[i];
            rlmTable[i] = e->next;
            rlmEntryFree(e, deleteBuffers);
        }
    }
}

static void rlmForgetObject(polygonobject *object)
{
    rlmEntry **link = &rlmTable[rlmHash(object)];
    while (*link != NULL)
    {
        if ((*link)->object == object)
        {
            rlmEntry *e = *link;
            *link = e->next;
            rlmEntryFree(e, rlmGeneration == rlGeneration());
            return;
        }
        link = &(*link)->next;
    }
}

void rlMeshForget(meshdata *mesh)
{
    sdword i;
    for (i = 0; i < mesh->nPolygonObjects; i++)
    {
        rlmForgetObject(&mesh->object[i]);
    }
}

// whether a material's polygons use the vertex normals (else the face normal), as
// meshCurrentMaterialDefault decides
static bool32 rlmSmooth(materialentry *material)
{
    return bitTest(material->flags, MPM_Smooth) && enableSmoothing == TRUE;
}

static rlmEntry *rlmBuild(polygonobject *object, materialentry *materials)
{
    rlmEntry *e;
    GLfloat *data, *d;
    sdword iPoly, nRuns = 0, current = -1;
    vertexentry *vertexList = object->pVertexList;
    normalentry *normalList = object->pNormalList;
    polyentry *polygon;

    if (object->nPolygons <= 0)
    {
        return NULL;
    }
    for (iPoly = 0, polygon = object->pPolygonList; iPoly < object->nPolygons; iPoly++, polygon++)
    {
        if (polygon->iMaterial != current)
        {
            current = polygon->iMaterial;
            nRuns++;
        }
    }

    e = calloc(1, sizeof(*e));
    e->object = object;
    e->vertices = object->nPolygons * 3;
    e->runs = calloc((size_t)nRuns, sizeof(rlmRun));
    e->smoothing = enableSmoothing;
    e->texFilter = texLinearFiltering;
    data = d = malloc((size_t)e->vertices * 8 * sizeof(GLfloat));

    current = -1;
    for (iPoly = 0, polygon = object->pPolygonList; iPoly < object->nPolygons; iPoly++, polygon++)
    {
        sdword corner, iV[3];
        real32 st[3][2];
        bool32 smooth;
        if (polygon->iMaterial != current)
        {
            current = polygon->iMaterial;
            e->runs[e->nRuns].material = current;
            e->runs[e->nRuns].first = iPoly * 3;
            e->nRuns++;
        }
        e->runs[e->nRuns - 1].count += 3;
        smooth = rlmSmooth(&materials[current]);
        iV[0] = polygon->iV0; iV[1] = polygon->iV1; iV[2] = polygon->iV2;
        st[0][0] = polygon->s0; st[0][1] = polygon->t0;
        st[1][0] = polygon->s1; st[1][1] = polygon->t1;
        st[2][0] = polygon->s2; st[2][1] = polygon->t2;
        for (corner = 0; corner < 3; corner++)
        {
            vertexentry *v = &vertexList[iV[corner]];
            normalentry *n = &normalList[smooth ? v->iVertexNormal : polygon->iFaceNormal];
            *d++ = v->x; *d++ = v->y; *d++ = v->z;
            *d++ = n->x; *d++ = n->y; *d++ = n->z;
            *d++ = st[corner][0]; *d++ = st[corner][1];
        }
    }

    glGenBuffers(1, &e->buffer);
    glBindBuffer(GL_ARRAY_BUFFER, e->buffer);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)e->vertices * 8 * sizeof(GLfloat), data, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    free(data);

    rlmBufferCount++;
    rlmBufferBytes += (long long)e->vertices * 8 * sizeof(GLfloat);
    return e;
}

static rlmEntry *rlmFind(polygonobject *object, materialentry *materials)
{
    unsigned h = rlmHash(object);
    rlmEntry **link = &rlmTable[h], *e;
    for (e = *link; e != NULL; link = &e->next, e = e->next)
    {
        if (e->object == object)
        {
            if (e->smoothing == enableSmoothing && e->texFilter == texLinearFiltering)
            {
                return e;
            }
            *link = e->next;            // options changed what the buffer holds: rebuild
            rlmEntryFree(e, TRUE);
            break;
        }
    }
    e = rlmBuild(object, materials);
    if (e != NULL)
    {
        e->next = rlmTable[h];
        rlmTable[h] = e;
    }
    return e;
}

static bool32 rlmReady(void)
{
    if (rlmGeneration != rlGeneration())
    {   // a new GL context: the old program and buffers are gone with the old one
        rlmDropAll(FALSE);
        rlmProgram = 0;
        rlmProgramFailed = 0;
        rlmGeneration = rlGeneration();
    }
    if (rlmProgram == 0 && !rlmProgramFailed)
    {
        rlmProgram = rlProgramBuild("mesh", rlmVertexShader, rlmFragmentShader, rlmAttribs,
                                    (int)(sizeof(rlmAttribs) / sizeof(rlmAttribs[0])));
        if (rlmProgram == 0)
        {
            rlmProgramFailed = 1;       // logged; stay on the old path
            return FALSE;
        }
        uMVP = rlUniform(rlmProgram, "uMVP");
        uBase = rlUniform(rlmProgram, "uBase");
        uLightDir0 = rlUniform(rlmProgram, "uLightDir0");
        uLightDir1 = rlUniform(rlmProgram, "uLightDir1");
        uLightDiffuse0 = rlUniform(rlmProgram, "uLightDiffuse0");
        uLightDiffuse1 = rlUniform(rlmProgram, "uLightDiffuse1");
        uDock = rlUniform(rlmProgram, "uDock");
        uTexture = rlUniform(rlmProgram, "uTexture");
        uTexMode = rlUniform(rlmProgram, "uTexMode");
        uTint = rlUniform(rlmProgram, "uTint");
        {
            const char *tint = getenv("HW_RL_TINT");
            const char *stage = getenv("HW_RL_STAGE");
            rlmTint = (tint != NULL && atoi(tint) != 0) ? 0.6f : 0.0f;
            if (stage != NULL && atoi(stage) > 0) rlmStage = atoi(stage);
            printf("rl: mesh tint %.1f stage %d\n", rlmTint, rlmStage);
        }
    }
    return rlmProgram != 0;
}

/*-----------------------------------------------------------------------------
    Name        : rlMeshObjectRender
    Description : meshObjectRenderLit on the render layer
----------------------------------------------------------------------------*/
bool32 rlMeshObjectRender(polygonobject *object, materialentry *materials, sdword iColorScheme)
{
    rlmEntry *e;
    rlStereo st;
    GLfloat modelview[16], projection[16];
    sdword r;
    GLboolean vertexArrayWasOn;
#ifdef HW_ENABLE_XR
    Uint64 start = SDL_GetPerformanceCounter();
#endif

    if (!rlEnabled() || !rlmReady())
    {
        return FALSE;
    }
    e = rlmFind(object, materials);
    if (e == NULL)
    {
        return TRUE;                    // nothing to draw
    }
    if (rlmStage < 2)
    {
        return FALSE;
    }

    alodIncPolys(object->nPolygons);
    rndLightingEnable(FALSE);           // as the old path: lighting is in the colour
    glShadeModel(GL_SMOOTH);

    rlCurrentMatrices(modelview, projection);
    rlStereoBegin(&st, modelview, projection);

    vertexArrayWasOn = glIsEnabled(GL_VERTEX_ARRAY);
    rlUseProgram(rlmProgram);
    rlUniform1i(uTexture, 0);
    rlUniform1f(uTint, rlmTint);
    glBindBuffer(GL_ARRAY_BUFFER, e->buffer);
    rlVertexAttribPointer(RLM_POSITION, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)0);
    rlVertexAttribPointer(RLM_NORMAL, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(3 * sizeof(GLfloat)));
    rlVertexAttribPointer(RLM_TEXCOORD, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(6 * sizeof(GLfloat)));
    rlEnableVertexAttribArray(RLM_POSITION);
    rlEnableVertexAttribArray(RLM_NORMAL);
    rlEnableVertexAttribArray(RLM_TEXCOORD);

    for (r = 0; r < e->nRuns; r++)
    {
        rlmRun *run = &e->runs[r];
        real32 base[4], dir[2][3], diffuse[2][3], dock[4];
        sdword nLights;
        GLfloat texMode;

        meshCurrentMaterial(&materials[run->material], iColorScheme);   // texture, culling, colours
        if (bFade)
        {
            glEnable(GL_BLEND);
        }
        memset(dir, 0, sizeof(dir));
        memset(diffuse, 0, sizeof(diffuse));
        nLights = shLightingParams(base, dir, diffuse, dock);
        (void)nLights;
        rlUniform4fv(uBase, 1, base);
        rlUniform3fv(uLightDir0, 1, dir[0]);
        rlUniform3fv(uLightDir1, 1, dir[1]);
        rlUniform3fv(uLightDiffuse0, 1, diffuse[0]);
        rlUniform3fv(uLightDiffuse1, 1, diffuse[1]);
        rlUniform4fv(uDock, 1, dock);
        if (meshPolyMode == MPM_Texture || meshPolyMode == MPM_SmoothTexture)
        {
            texMode = rndTextureEnviron == RTE_Replace ? 2.0f : 1.0f;
        }
        else
        {
            texMode = 0.0f;
        }
        rlUniform1f(uTexMode, texMode);
        if (rlmStage >= 3)
        {
            rlStereoDrawArrays(&st, uMVP, GL_TRIANGLES, run->first, run->count);
        }
    }

    rlDisableVertexAttribArray(RLM_NORMAL);
    rlDisableVertexAttribArray(RLM_TEXCOORD);
#if defined(HW_USE_GL4ES)
    rlDisableVertexAttribArray(RLM_POSITION);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // leave no slot pointing into our buffer (see the attribute locations above)
    rlVertexAttribPointer(RLM_POSITION, 3, GL_FLOAT, GL_FALSE, 0, NULL);
    rlVertexAttribPointer(RLM_NORMAL, 3, GL_FLOAT, GL_FALSE, 0, NULL);
    rlVertexAttribPointer(RLM_TEXCOORD, 2, GL_FLOAT, GL_FALSE, 0, NULL);
#else
    if (!vertexArrayWasOn)
    {
        rlDisableVertexAttribArray(RLM_POSITION);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
#endif
    rlUseProgram(0);
    rlStereoEnd(&st);

    if (bFade)
    {
        glDisable(GL_BLEND);
    }
    rndLightingEnable(TRUE);

#ifdef HW_ENABLE_XR
    xrPerfAdd(XRPERF_RL_MESH, SDL_GetPerformanceCounter() - start);
    xrPerfCount(XRCOUNT_RL_OBJECTS, 1);
    xrPerfCount(XRCOUNT_RL_POLYS, object->nPolygons);
#endif
    return TRUE;
}
