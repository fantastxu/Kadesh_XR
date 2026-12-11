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

    Two ways to draw (chosen once per GL context):
      stage B  through gl4es (the desktop's GL 2.1 on the Mac)
      stage C  native (gl4es builds): our program, buffer and vertex array object straight
               in the driver, both eyes in one instanced draw (rlayer.h); materials are
               still set through gl4es. HW_RL_NATIVE=0 (debug.hw.rlnative) keeps stage B.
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
#include "rlpart.h"
#include "Shader.h"
#include "texreg.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#define RLM_CLIP_DISTANCE2  0x3002  // GL_CLIP_DISTANCE2_EXT (gl_ClipDistance[2]: 0 and 1 are the eye's edges)

// Mesh.c state the old path uses
extern sdword meshPolyMode;
extern bool32 bFade;
extern bool8 g_WireframeHack;
extern bool8 g_ReplaceHack;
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

// Shader.c's lighting (shColourSet0) into vColor; the lights' directions in the object's
// space are RLM_DIR0 and RLM_DIR1, which the shader defines before this
#define RLM_LIGHTING_GLSL \
    "attribute vec3 aPosition;\n" \
    "attribute vec3 aNormal;\n" \
    "attribute vec2 aTexCoord;\n" \
    "uniform vec4 uBase;\n"            /* ambient part (rgb) and alpha */ \
    "uniform vec3 uLightDiffuse0;\n"   /* light diffuse x material diffuse (0 if no light) */ \
    "uniform vec3 uLightDiffuse1;\n" \
    "uniform vec4 uDock;\n"            /* dock light: factor, rgb */ \
    "varying vec4 vColor;\n" \
    "varying vec2 vTexCoord;\n" \
    "void rlmLighting()\n" \
    "{\n" \
    "    vec3 c = uBase.rgb;\n" \
    "    c += max(dot(aNormal, RLM_DIR0), 0.0) * uLightDiffuse0;\n" \
    "    c += max(dot(aNormal, RLM_DIR1), 0.0) * uLightDiffuse1;\n" \
    "    if (uDock.x != 0.0)\n" \
    "    {\n" \
    "        c = c * min(1.1 - uDock.x, 1.0) + uDock.x * uDock.yzw;\n" \
    "    }\n" \
    "    vColor = vec4(min(c, vec3(1.0)), uBase.a);\n" \
    "    vTexCoord = aTexCoord;\n" \
    "}\n"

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

// stage C: attributes in our own vertex array object, any slots
static const char *const rlmNativeAttribs[] = { "aPosition", "aNormal", "aTexCoord" };

static const char rlmNativeVertexShader[] =
    "uniform vec3 uLightDir0;\n"
    "uniform vec3 uLightDir1;\n"
    "uniform vec4 uClipPlane;\n"       // a ship cut by a hyperspace window: the plane in object space
    "#define RLM_DIR0 uLightDir0\n"
    "#define RLM_DIR1 uLightDir1\n"
    RLM_LIGHTING_GLSL
    RL_NATIVE_STEREO_GLSL
    "void main()\n"
    "{\n"
    "    rlmLighting();\n"
    "    rlStereoPosition(vec4(aPosition, 1.0));\n"
    "#ifdef RL_CLIP\n"
    "    gl_ClipDistance[2] = dot(uClipPlane, vec4(aPosition, 1.0));\n"   // (enabled only then)
    "#endif\n"
    "}\n";

// stage C, batched: one draw for every instance of an object (all ships of a type), the
// per-object values in instance attributes: model-view matrix and the lights' directions in
// the object's space; uMVP holds the eyes' projections
static const char *const rlmBatchAttribs[] = {
    "aPosition", "aNormal", "aTexCoord", "aModelView", "", "", "", "aLight0", "aLight1"
};
enum { RLMB_MODELVIEW = 3, RLMB_LIGHT0 = 7, RLMB_LIGHT1 = 8, RLMB_FLOATS = 22 };

static const char rlmBatchVertexShader[] =
    "attribute mat4 aModelView;\n"
    "attribute vec3 aLight0;\n"
    "attribute vec3 aLight1;\n"
    "#define RLM_DIR0 aLight0\n"
    "#define RLM_DIR1 aLight1\n"
    RLM_LIGHTING_GLSL
    RL_NATIVE_STEREO_GLSL
    "void main()\n"
    "{\n"
    "    rlmLighting();\n"
    "    rlStereoPosition(aModelView * vec4(aPosition, 1.0));\n"
    "}\n";

// stage C, GL lighting (planets, rlMeshWorldRender): the fixed-function lighting gl4es does
// for meshObjectRender's glBegin path, as its shader generator writes it (fpe_shader.c) for
// what the game uses there: directional lights (w = 0), no spot, no colour material, one-sided
// lighting or two-sided (the back colour picked in the fragment shader, as gl4es does),
// infinite viewer, no separate specular. Light positions are in eye space (as GL
// keeps them); a light that is off has zero products.
static const char *const rlmLitAttribs[] = { "aPosition", "aNormal", "aTexCoord" };

static const char rlmLitVertexShader[] =
    "attribute vec3 aPosition;\n"
    "attribute vec3 aNormal;\n"
    "attribute vec2 aTexCoord;\n"
    "uniform mat3 uNormalMatrix;\n"   // inverse transpose of the model-view's upper 3x3
    "uniform float uNormalize;\n"     // GL_NORMALIZE (or GL_RESCALE_NORMAL)
    "uniform float uTwoSide;\n"       // GL_LIGHT_MODEL_TWO_SIDE: also the back faces' colour
    "uniform vec3 uLightPos[2];\n"    // eye space
    // [0] front, [1] back material: rgb emission + ambient x model ambient, a diffuse alpha
    "uniform vec4 uScene[2];\n"
    "uniform vec3 uLightAmbient[4];\n"    // material x light: [side * 2 + light], 0 if off
    "uniform vec3 uLightDiffuse[4];\n"
    "uniform vec3 uLightSpecular[4];\n"
    "uniform float uShininess[2];\n"  // <= 0: no exponent (gl4es's cm_front/back_nullexp)
    "varying vec4 vColor;\n"
    "varying vec4 vBackColor;\n"
    "varying vec2 vTexCoord;\n"
    RL_NATIVE_STEREO_GLSL
    "void main()\n"
    "{\n"
    "    highp vec3 normal = uNormalMatrix * aNormal;\n"
    "    if (uNormalize > 0.5)\n"
    "    {\n"
    "        normal = normalize(normal);\n"
    "    }\n"
    "    vec4 c = vec4(uScene[0].rgb, 1.0);\n"
    "    vec4 b = vec4(uScene[1].rgb, 1.0);\n"
    "    for (int i = 0; i < 2; i++)\n"
    "    {\n"
    "        highp vec3 VP = normalize(uLightPos[i]);\n"
    "        highp float nVP = dot(normal, VP);\n"
    "        highp vec3 dd = (nVP > 0.) ? (nVP * uLightDiffuse[i]) : vec3(0.);\n"
    "        highp vec3 hi = normalize(VP + vec3(0., 0., 1.));\n"
    "        highp float lVP = dot(normal, hi);\n"
    "        highp vec3 ss;\n"
    "        if (uShininess[0] > 0.)\n"
    "        {\n"
    "            ss = (nVP > 0. && lVP > 0.) ? (pow(lVP, uShininess[0]) * uLightSpecular[i]) : vec3(0.);\n"
    "        }\n"
    "        else\n"
    "        {\n"
    "            ss = (nVP > 0. && lVP > 0.) ? uLightSpecular[i] : vec3(0.);\n"
    "        }\n"
    "        c.rgb += uLightAmbient[i] + dd + ss;\n"
    "        if (uTwoSide > 0.5)\n"
    "        {\n"
    "            highp vec3 bd = (nVP < 0.) ? (-nVP * uLightDiffuse[2 + i]) : vec3(0.);\n"
    "            highp vec3 bs;\n"
    "            if (uShininess[1] > 0.)\n"
    "            {\n"
    "                bs = (nVP < 0. && lVP < 0.) ? (pow(-lVP, uShininess[1]) * uLightSpecular[2 + i]) : vec3(0.);\n"
    "            }\n"
    "            else\n"
    "            {\n"
    "                bs = (nVP < 0. && lVP < 0.) ? uLightSpecular[2 + i] : vec3(0.);\n"
    "            }\n"
    "            b.rgb += uLightAmbient[2 + i] + bd + bs;\n"
    "        }\n"
    "    }\n"
    "    vColor = vec4(clamp(c.rgb, 0., 1.), uScene[0].a);\n"
    "    vBackColor = vec4(clamp(b.rgb, 0., 1.), uScene[1].a);\n"
    "    vTexCoord = aTexCoord;\n"
    "    rlStereoPosition(vec4(aPosition, 1.0));\n"
    "}\n";

static const char rlmLitFragmentShader[] =
    "uniform sampler2D uTexture;\n"
    "uniform float uTexMode;\n"         // 0 no texture, 1 modulate, 2 replace
    "uniform float uTint;\n"
    "uniform highp float uTwoSide;\n"  // (also in the vertex shader: the same precision)
    "varying vec4 vColor;\n"
    "varying vec4 vBackColor;\n"
    "varying vec2 vTexCoord;\n"
    "void main()\n"
    "{\n"
    "    vec4 c = (uTwoSide > 0.5 && !gl_FrontFacing) ? vBackColor : vColor;\n"
    "    if (uTexMode > 0.5)\n"
    "    {\n"
    "        vec4 t = texture2D(uTexture, vTexCoord);\n"
    "        c = uTexMode > 1.5 ? t : t * c;\n"
    "    }\n"
    "    gl_FragColor = vec4(mix(c.rgb, vec3(1.0, 0.0, 1.0), uTint), c.a);\n"
    "}\n";

static GLuint rlmLitProgram;        // 0: planets the old way
static int rlmLitFailed;
static rlNativeStereoUniforms lStereo;
static GLint lNormalMatrix, lNormalize, lTwoSide, lScene, lLightPos, lLightAmbient, lLightDiffuse, lLightSpecular;
static GLint lShininess, lTexture, lTexMode, lTint;
static int rlmPlanetSwitch = 1;     // HW_RL_PLANET=0 (debug.hw.rlplanet): planets the old way

static GLuint rlmProgram;
static int rlmProgramFailed;
static int rlmNative;               // this context draws natively (stage C)
static rlNativeStereoUniforms nStereo;
static GLint nBase, nLightDir0, nLightDir1, nLightDiffuse0, nLightDiffuse1, nDock;
static GLint nTexture, nTexMode, nTint, nClipPlane;
static GLuint rlmBatchProgram;      // 0: no batching
static rlNativeStereoUniforms bStereo;
static GLint bBase, bLightDiffuse0, bLightDiffuse1, bDock, bTexture, bTexMode, bTint;
static GLuint rlmInstanceBuffer;
static int rlmBatchSwitch = 1;      // HW_RL_BATCH=0 (debug.hw.rlbatch): no batching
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
    GLuint vao;                     // stage C: buffer and vao are the driver's
    GLuint batchVao;                // stage C, batched: also the instance attributes (made on first use)
    GLuint batchDivisor;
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
    if (deleteBuffer && e->vao)
    {
        rlN.DeleteVertexArrays(1, &e->vao);
        if (e->batchVao) rlN.DeleteVertexArrays(1, &e->batchVao);
        rlN.DeleteBuffers(1, &e->buffer);
    }
    else if (deleteBuffer && e->buffer)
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

    if (rlmNative)
    {   // in the driver, behind gl4es's back: put its array buffer binding back
        GLint arrayBuffer = 0;
        rlN.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
        rlN.GenBuffers(1, &e->buffer);
        rlN.GenVertexArrays(1, &e->vao);
        rlN.BindVertexArray(e->vao);
        rlN.BindBuffer(GL_ARRAY_BUFFER, e->buffer);
        rlN.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)e->vertices * 8 * sizeof(GLfloat), data, GL_STATIC_DRAW);
        rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)0);
        rlN.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(3 * sizeof(GLfloat)));
        rlN.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(6 * sizeof(GLfloat)));
        rlN.EnableVertexAttribArray(0);
        rlN.EnableVertexAttribArray(1);
        rlN.EnableVertexAttribArray(2);
        rlN.BindVertexArray(0);
        rlN.BindBuffer(GL_ARRAY_BUFFER, (GLuint)arrayBuffer);
    }
    else
    {
        glGenBuffers(1, &e->buffer);
        glBindBuffer(GL_ARRAY_BUFFER, e->buffer);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)e->vertices * 8 * sizeof(GLfloat), data, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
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
        rlmNative = 0;
        rlmBatchProgram = 0;
        rlmInstanceBuffer = 0;
        rlmLitProgram = 0;
        rlmLitFailed = 0;
        rlmGeneration = rlGeneration();
        {
            const char *tint = getenv("HW_RL_TINT");
            const char *stage = getenv("HW_RL_STAGE");
            const char *batch = getenv("HW_RL_BATCH");
            const char *planet = getenv("HW_RL_PLANET");
            rlmTint = (tint != NULL && atoi(tint) != 0) ? 0.6f : 0.0f;
            rlmPlanetSwitch = planet == NULL || atoi(planet) != 0;
            if (stage != NULL && atoi(stage) > 0) rlmStage = atoi(stage);
            rlmBatchSwitch = batch == NULL || atoi(batch) != 0;
            printf("rl: mesh tint %.1f stage %d batch %d planets %d\n", rlmTint, rlmStage, rlmBatchSwitch,
                   rlmPlanetSwitch);
        }
    }
    if (rlmProgram == 0 && !rlmProgramFailed && !rlmNative)
    {
        const char *native = getenv("HW_RL_NATIVE");
        if ((native == NULL || atoi(native) != 0) && rlNativeAvailable())
        {
            rlmProgram = rlNativeProgramBuild("mesh", rlmNativeVertexShader, rlmFragmentShader, rlmNativeAttribs,
                                              (int)(sizeof(rlmNativeAttribs) / sizeof(rlmNativeAttribs[0])));
            if (rlmProgram != 0)
            {
                rlmNative = 1;
                nStereo.mvp = rlNativeUniform(rlmProgram, "uMVP");
                nStereo.eye = rlNativeUniform(rlmProgram, "uEye");
                nStereo.eyeBase = rlNativeUniform(rlmProgram, "uEyeBase");
                nStereo.eyeCount = rlNativeUniform(rlmProgram, "uEyeCount");
                nBase = rlNativeUniform(rlmProgram, "uBase");
                nLightDir0 = rlNativeUniform(rlmProgram, "uLightDir0");
                nLightDir1 = rlNativeUniform(rlmProgram, "uLightDir1");
                nLightDiffuse0 = rlNativeUniform(rlmProgram, "uLightDiffuse0");
                nLightDiffuse1 = rlNativeUniform(rlmProgram, "uLightDiffuse1");
                nDock = rlNativeUniform(rlmProgram, "uDock");
                nTexture = rlNativeUniform(rlmProgram, "uTexture");
                nTexMode = rlNativeUniform(rlmProgram, "uTexMode");
                nTint = rlNativeUniform(rlmProgram, "uTint");
                nClipPlane = rlNativeUniform(rlmProgram, "uClipPlane");
                rlmBatchProgram = rlNativeProgramBuild("mesh batch", rlmBatchVertexShader, rlmFragmentShader,
                                                       rlmBatchAttribs, (int)(sizeof(rlmBatchAttribs) / sizeof(rlmBatchAttribs[0])));
                if (rlmBatchProgram != 0)
                {
                    bStereo.mvp = rlNativeUniform(rlmBatchProgram, "uMVP");
                    bStereo.eye = rlNativeUniform(rlmBatchProgram, "uEye");
                    bStereo.eyeBase = rlNativeUniform(rlmBatchProgram, "uEyeBase");
                    bStereo.eyeCount = rlNativeUniform(rlmBatchProgram, "uEyeCount");
                    bBase = rlNativeUniform(rlmBatchProgram, "uBase");
                    bLightDiffuse0 = rlNativeUniform(rlmBatchProgram, "uLightDiffuse0");
                    bLightDiffuse1 = rlNativeUniform(rlmBatchProgram, "uLightDiffuse1");
                    bDock = rlNativeUniform(rlmBatchProgram, "uDock");
                    bTexture = rlNativeUniform(rlmBatchProgram, "uTexture");
                    bTexMode = rlNativeUniform(rlmBatchProgram, "uTexMode");
                    bTint = rlNativeUniform(rlmBatchProgram, "uTint");
                    rlN.GenBuffers(1, &rlmInstanceBuffer);
                }
            }
            else
            {
                printf("rl: mesh: native program failed, drawing through gl4es\n");
            }
        }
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
    }
    return rlmProgram != 0;
}

/*-----------------------------------------------------------------------------
    A run's material, set the way the old path does (texture, culling, blending,
    Shader.c's material colours, through gl4es), and the shader's values for it
----------------------------------------------------------------------------*/
typedef struct
{
    real32 base[4], dir[2][3], diffuse[2][3], dock[4];
    GLfloat texMode;                // 0 no texture, 1 modulate, 2 replace
}
rlmRunParams;

static void rlmMaterial(materialentry *material, sdword iColorScheme, rlmRunParams *p)
{
    meshCurrentMaterial(material, iColorScheme);
    if (bFade)
    {
        glEnable(GL_BLEND);
    }
    memset(p->dir, 0, sizeof(p->dir));
    memset(p->diffuse, 0, sizeof(p->diffuse));
    (void)shLightingParams(p->base, p->dir, p->diffuse, p->dock);
    if (meshPolyMode == MPM_Texture || meshPolyMode == MPM_SmoothTexture)
    {
        p->texMode = rndTextureEnviron == RTE_Replace ? 2.0f : 1.0f;
    }
    else
    {
        p->texMode = 0.0f;
    }
}

/*-----------------------------------------------------------------------------
    Stage B: through gl4es
----------------------------------------------------------------------------*/
static void rlmDrawB(rlmEntry *e, materialentry *materials, sdword iColorScheme,
                     const GLfloat modelview[16], const GLfloat projection[16])
{
    rlStereo st;
    sdword r;
    GLboolean vertexArrayWasOn;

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
        rlmRunParams p;
        rlmMaterial(&materials[run->material], iColorScheme, &p);
        rlUniform4fv(uBase, 1, p.base);
        rlUniform3fv(uLightDir0, 1, p.dir[0]);
        rlUniform3fv(uLightDir1, 1, p.dir[1]);
        rlUniform3fv(uLightDiffuse0, 1, p.diffuse[0]);
        rlUniform3fv(uLightDiffuse1, 1, p.diffuse[1]);
        rlUniform4fv(uDock, 1, p.dock);
        rlUniform1f(uTexMode, p.texMode);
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
}

/*-----------------------------------------------------------------------------
    Stage C: native. Between rlNativeBegin and rlNativeEnd the game's material calls
    still go through gl4es; none of them draws (nothing is batched: rlNativeBegin drew
    it), so gl4es never sees our program or vertex array object bound.
----------------------------------------------------------------------------*/
static void rlmDrawC(rlmEntry *e, materialentry *materials, sdword iColorScheme,
                     const GLfloat modelview[16], const GLfloat projection[16], const GLfloat *clipPlane)
{
    rlNativeStereo ns;
    sdword r;
    GLint unit = -1;

    rlNativeBegin();
    rlN.UseProgram(rlmProgram);
    rlN.BindVertexArray(e->vao);
    rlNativeStereoBegin(&ns, modelview, projection, &nStereo);
    rlN.Uniform1f(nTint, rlmTint);
    if (clipPlane != NULL)
    {
        rlN.Uniform4fv(nClipPlane, 1, clipPlane);
        rlN.Enable(RLM_CLIP_DISTANCE2);
    }

    for (r = 0; r < e->nRuns; r++)
    {
        rlmRun *run = &e->runs[r];
        rlmRunParams p;
        GLint u;
        rlmMaterial(&materials[run->material], iColorScheme, &p);
        rlN.Uniform4fv(nBase, 1, p.base);
        rlN.Uniform3fv(nLightDir0, 1, p.dir[0]);
        rlN.Uniform3fv(nLightDir1, 1, p.dir[1]);
        rlN.Uniform3fv(nLightDiffuse0, 1, p.diffuse[0]);
        rlN.Uniform3fv(nLightDiffuse1, 1, p.diffuse[1]);
        rlN.Uniform4fv(nDock, 1, p.dock);
        rlN.Uniform1f(nTexMode, p.texMode);
        u = rlNativeTextures();
        if (u != unit)
        {
            unit = u;
            rlN.Uniform1i(nTexture, unit);
        }
        if (rlmStage >= 3)
        {
            rlNativeStereoDrawArrays(&ns, GL_TRIANGLES, run->first, run->count);
        }
    }

    if (clipPlane != NULL)
    {
        rlN.Disable(RLM_CLIP_DISTANCE2);
    }
    rlNativeStereoEnd(&ns);
    rlNativeEnd();
}

/*-----------------------------------------------------------------------------
    Stage C, batched (C-3). rndMainViewRenderFunction draws the plain opaque ships first,
    before its render list loop (rndShipMeshPrepass); their objects are queued here and
    drawn per group (polygon object, materials, colour scheme) with one instanced draw per
    material run. The loop then skips those ships' meshes. Opaque ships first, then the
    rest back to front, looks the same as the old back-to-front order: what's drawn after
    them is blended with depth writes off and still depth tested.
----------------------------------------------------------------------------*/
typedef struct
{
    rlmEntry *e;
    materialentry *materials;
    sdword colorScheme;
    sdword count;                   // instances
    sdword first;                   // in the upload, while drawing
}
rlmGroup;

typedef struct
{
    sdword group;
    GLfloat data[RLMB_FLOATS];      // model-view (16), light directions (2 x 3)
}
rlmInstance;

#define RLM_GROUP_SLOTS 1024        // open addressing, power of two
#define RLM_SHIP_SLOTS 2048
static int rlmBatching;             // between rlMeshBatchBegin and rlMeshBatchEnd
static void *rlmBatchShip;          // the ship whose objects are being queued
static GLfloat rlmBatchProjection[16];
static int rlmBatchHaveProjection;
static rlmGroup *rlmGroups;
static sdword rlmNGroups, rlmGroupsAlloc;
static sdword rlmGroupSlot[RLM_GROUP_SLOTS];     // group + 1, 0 empty
static rlmInstance *rlmInstances;
static sdword rlmNInstances, rlmInstancesAlloc;
static GLfloat *rlmUpload;
static sdword rlmUploadAlloc;
static void *rlmShipSlot[RLM_SHIP_SLOTS];        // ships queued by the last batch
static sdword rlmNShips;

static unsigned rlmPtrHash(const void *p)
{
    smemsize v = (smemsize)p;
    return (unsigned)((v >> 4) ^ (v >> 13) ^ (v >> 22));
}

bool32 rlMeshBatchBegin(void)
{
    if (rlmNShips != 0)
    {   // the last batch's ships: a pass without a batch draws them all in its loop
        memset(rlmShipSlot, 0, sizeof(rlmShipSlot));
        rlmNShips = 0;
    }
    if (!rlEnabled() || !rlmReady() || !rlmNative || rlmBatchProgram == 0 || !rlmBatchSwitch || rlmStage < 3)
    {
        return FALSE;
    }
    rlmBatching = 1;
    rlmBatchShip = NULL;
    rlmBatchHaveProjection = 0;
    rlmNGroups = 0;
    rlmNInstances = 0;
    memset(rlmGroupSlot, 0, sizeof(rlmGroupSlot));
    return TRUE;
}

void rlMeshBatchShip(void *ship)
{
    rlmBatchShip = ship;
    if (ship != NULL && rlmNShips < RLM_SHIP_SLOTS / 2)
    {
        unsigned h = rlmPtrHash(ship) & (RLM_SHIP_SLOTS - 1);
        while (rlmShipSlot[h] != NULL && rlmShipSlot[h] != ship)
        {
            h = (h + 1) & (RLM_SHIP_SLOTS - 1);
        }
        if (rlmShipSlot[h] == NULL)
        {
            rlmShipSlot[h] = ship;
            rlmNShips++;
        }
    }
    else if (ship != NULL)
    {
        rlmBatchShip = NULL;            // set full: this ship draws in the loop
    }
}

bool32 rlMeshShipBatched(void *ship)
{
    unsigned h;
    if (rlmNShips == 0)
    {
        return FALSE;
    }
    h = rlmPtrHash(ship) & (RLM_SHIP_SLOTS - 1);
    while (rlmShipSlot[h] != NULL)
    {
        if (rlmShipSlot[h] == ship)
        {
            return TRUE;
        }
        h = (h + 1) & (RLM_SHIP_SLOTS - 1);
    }
    return FALSE;
}

// a ship's object while batching: queue it if it is plain; FALSE to draw it now
static bool32 rlmQueue(rlmEntry *e, materialentry *materials, sdword iColorScheme,
                       const GLfloat modelview[16], const GLfloat projection[16])
{
    real32 base[4], dir[2][3], diffuse[2][3], dock[4];
    sdword g;
    unsigned h;
    rlmInstance *inst;

    if (bFade || g_WireframeHack || g_ReplaceHack)
    {
        return FALSE;
    }
    memset(dir, 0, sizeof(dir));
    (void)shLightingParams(base, dir, diffuse, dock);
    if (dock[0] != 0.0f)
    {
        return FALSE;
    }
    if (!rlmBatchHaveProjection)
    {
        memcpy(rlmBatchProjection, projection, sizeof(rlmBatchProjection));
        rlmBatchHaveProjection = 1;
    }
    else if (memcmp(rlmBatchProjection, projection, sizeof(rlmBatchProjection)) != 0)
    {
        return FALSE;
    }

    h = (rlmPtrHash(e) ^ ((unsigned)iColorScheme * 0x9e3779b1u)) & (RLM_GROUP_SLOTS - 1);
    for (;;)
    {
        g = rlmGroupSlot[h] - 1;
        if (g < 0)
        {
            if (rlmNGroups >= RLM_GROUP_SLOTS / 2)
            {
                return FALSE;           // table full
            }
            if (rlmNGroups == rlmGroupsAlloc)
            {
                rlmGroupsAlloc = rlmGroupsAlloc ? rlmGroupsAlloc * 2 : 64;
                rlmGroups = realloc(rlmGroups, (size_t)rlmGroupsAlloc * sizeof(rlmGroup));
            }
            g = rlmNGroups++;
            rlmGroups[g].e = e;
            rlmGroups[g].materials = materials;
            rlmGroups[g].colorScheme = iColorScheme;
            rlmGroups[g].count = 0;
            rlmGroupSlot[h] = g + 1;
            break;
        }
        if (rlmGroups[g].e == e && rlmGroups[g].materials == materials && rlmGroups[g].colorScheme == iColorScheme)
        {
            break;
        }
        h = (h + 1) & (RLM_GROUP_SLOTS - 1);
    }

    if (rlmNInstances == rlmInstancesAlloc)
    {
        rlmInstancesAlloc = rlmInstancesAlloc ? rlmInstancesAlloc * 2 : 256;
        rlmInstances = realloc(rlmInstances, (size_t)rlmInstancesAlloc * sizeof(rlmInstance));
    }
    inst = &rlmInstances[rlmNInstances++];
    inst->group = g;
    memcpy(inst->data, modelview, 16 * sizeof(GLfloat));
    inst->data[16] = dir[0][0]; inst->data[17] = dir[0][1]; inst->data[18] = dir[0][2];
    inst->data[19] = dir[1][0]; inst->data[20] = dir[1][1]; inst->data[21] = dir[1][2];
    rlmGroups[g].count++;
    return TRUE;
}

// the instance attributes of an object's batch vertex array object, at the group's place
static void rlmBatchVao(rlmEntry *e, GLintptr offset, GLuint divisor)
{
    const GLsizei stride = RLMB_FLOATS * sizeof(GLfloat);
    int c;
    if (e->batchVao == 0)
    {
        rlN.GenVertexArrays(1, &e->batchVao);
        rlN.BindVertexArray(e->batchVao);
        rlN.BindBuffer(GL_ARRAY_BUFFER, e->buffer);
        rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)0);
        rlN.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(3 * sizeof(GLfloat)));
        rlN.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(GLfloat), (const void *)(6 * sizeof(GLfloat)));
        for (c = 0; c < 3; c++)
        {
            rlN.EnableVertexAttribArray((GLuint)c);
        }
        for (c = RLMB_MODELVIEW; c <= RLMB_LIGHT1; c++)
        {
            rlN.EnableVertexAttribArray((GLuint)c);
        }
        e->batchDivisor = 0;
    }
    else
    {
        rlN.BindVertexArray(e->batchVao);
    }
    rlN.BindBuffer(GL_ARRAY_BUFFER, rlmInstanceBuffer);
    for (c = 0; c < 4; c++)
    {
        rlN.VertexAttribPointer((GLuint)(RLMB_MODELVIEW + c), 4, GL_FLOAT, GL_FALSE, stride,
                                (const void *)(offset + c * 4 * sizeof(GLfloat)));
    }
    rlN.VertexAttribPointer(RLMB_LIGHT0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)(offset + 16 * sizeof(GLfloat)));
    rlN.VertexAttribPointer(RLMB_LIGHT1, 3, GL_FLOAT, GL_FALSE, stride, (const void *)(offset + 19 * sizeof(GLfloat)));
    if (e->batchDivisor != divisor)
    {
        for (c = RLMB_MODELVIEW; c <= RLMB_LIGHT1; c++)
        {
            rlN.VertexAttribDivisor((GLuint)c, divisor);
        }
        e->batchDivisor = divisor;
    }
}

void rlMeshBatchEnd(void)
{
    static const GLfloat identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    rlNativeStereo ns;
    GLint arrayBuffer = 0, unit = -1;
    sdword i, g, r;
#ifdef HW_ENABLE_XR
    Uint64 start = SDL_GetPerformanceCounter();
#endif

    rlmBatching = 0;
    rlmBatchShip = NULL;
    if (rlmNInstances == 0)
    {
        return;
    }

    // instances in group order
    for (g = 0, i = 0; g < rlmNGroups; g++)
    {
        rlmGroups[g].first = i;
        i += rlmGroups[g].count;
        rlmGroups[g].count = 0;
    }
    if (rlmUploadAlloc < rlmNInstances)
    {
        rlmUploadAlloc = rlmNInstances * 2;
        rlmUpload = realloc(rlmUpload, (size_t)rlmUploadAlloc * RLMB_FLOATS * sizeof(GLfloat));
    }
    for (i = 0; i < rlmNInstances; i++)
    {
        rlmGroup *group = &rlmGroups[rlmInstances[i].group];
        memcpy(&rlmUpload[(size_t)(group->first + group->count++) * RLMB_FLOATS], rlmInstances[i].data,
               RLMB_FLOATS * sizeof(GLfloat));
    }

    rndLightingEnable(FALSE);
    glShadeModel(GL_SMOOTH);
    rlNativeBegin();
    rlN.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
    rlN.BindBuffer(GL_ARRAY_BUFFER, rlmInstanceBuffer);
    rlN.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)rlmNInstances * RLMB_FLOATS * sizeof(GLfloat), rlmUpload, GL_STREAM_DRAW);
    rlN.UseProgram(rlmBatchProgram);
    rlNativeStereoBegin(&ns, identity, rlmBatchProjection, &bStereo);
    rlN.Uniform1f(bTint, rlmTint);

    for (g = 0; g < rlmNGroups; g++)
    {
        rlmGroup *group = &rlmGroups[g];
        rlmEntry *e = group->e;
        rlmBatchVao(e, (GLintptr)group->first * RLMB_FLOATS * sizeof(GLfloat), (GLuint)rlNativeStereoEyes(&ns));
        for (r = 0; r < e->nRuns; r++)
        {
            rlmRun *run = &e->runs[r];
            rlmRunParams p;
            GLint u;
            rlmMaterial(&group->materials[run->material], group->colorScheme, &p);
            rlN.Uniform4fv(bBase, 1, p.base);
            rlN.Uniform3fv(bLightDiffuse0, 1, p.diffuse[0]);
            rlN.Uniform3fv(bLightDiffuse1, 1, p.diffuse[1]);
            rlN.Uniform4fv(bDock, 1, p.dock);
            rlN.Uniform1f(bTexMode, p.texMode);
            u = rlNativeTextures();
            if (u != unit)
            {
                unit = u;
                rlN.Uniform1i(bTexture, unit);
            }
            rlNativeStereoDrawArraysInstanced(&ns, GL_TRIANGLES, run->first, run->count, group->count);
        }
    }

    rlNativeStereoEnd(&ns);
    rlN.BindVertexArray(0);
    rlN.BindBuffer(GL_ARRAY_BUFFER, (GLuint)arrayBuffer);
    rlNativeEnd();
    rndLightingEnable(TRUE);

#ifdef HW_ENABLE_XR
    xrPerfAdd(XRPERF_RL_MESH, SDL_GetPerformanceCounter() - start);
    xrPerfCount(XRCOUNT_RL_DRAWS, rlmNGroups);
#endif
}

/*-----------------------------------------------------------------------------
    Name        : rlMeshObjectRender
    Description : meshObjectRenderLit on the render layer
----------------------------------------------------------------------------*/
bool32 rlMeshObjectRender(polygonobject *object, materialentry *materials, sdword iColorScheme)
{
    rlmEntry *e;
    GLfloat modelview[16], projection[16];
    bool32 clipped;
#ifdef HW_ENABLE_XR
    Uint64 start = SDL_GetPerformanceCounter();
#endif

    if (!rlEnabled() || !rlmReady())
    {
        return FALSE;
    }
    clipped = glIsEnabled(GL_CLIP_PLANE0);
    if (clipped && (!rlmNative || !rlNativeStereoOneDraw() || !rlPartNebOn()))
    {   // a ship cut by a hyperspace window (HS.c's hsContinue) and no clip distances here
        // (stage B, no GL_EXT_clip_cull_distance) or HW_RL_NEB=0: the old path clips it
#ifdef HW_ENABLE_XR
        xrPerfCount(XRCOUNT_HS_CLIP_OLD, 1);
#endif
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
    if (!clipped && rlmBatching && rlmBatchShip != NULL &&
        rlmQueue(e, materials, iColorScheme, modelview, projection))
    {
        rndLightingEnable(TRUE);
#ifdef HW_ENABLE_XR
        xrPerfAdd(XRPERF_RL_MESH, SDL_GetPerformanceCounter() - start);
        xrPerfCount(XRCOUNT_RL_OBJECTS, 1);
        xrPerfCount(XRCOUNT_RL_POLYS, object->nPolygons);
        xrPerfCount(XRCOUNT_RL_QUEUED, 1);
#endif
        return TRUE;
    }
    if (rlmNative && clipped)
    {   // gl4es keeps the plane in eye space and clips where dot(eye-space vertex, plane) < 0;
        // the same plane in object space: transpose(modelview) x plane
        GLdouble eye[4];
        GLfloat plane[4];
        int j;
        glGetClipPlane(GL_CLIP_PLANE0, eye);
        for (j = 0; j < 4; j++)
        {
            plane[j] = (GLfloat)(modelview[j * 4 + 0] * eye[0] + modelview[j * 4 + 1] * eye[1] +
                                 modelview[j * 4 + 2] * eye[2] + modelview[j * 4 + 3] * eye[3]);
        }
        rlmDrawC(e, materials, iColorScheme, modelview, projection, plane);
#ifdef HW_ENABLE_XR
        xrPerfCount(XRCOUNT_HS_CLIP, 1);
#endif
    }
    else if (rlmNative)
    {
        rlmDrawC(e, materials, iColorScheme, modelview, projection, NULL);
    }
    else
    {
        rlmDrawB(e, materials, iColorScheme, modelview, projection);
    }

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

/*-----------------------------------------------------------------------------
    Planets (stage D): rndRenderAHomeworld draws a world's mesh with meshObjectRender, the
    path with GL's own lighting (glNormal per vertex, gl4es's fixed-function shader). Drawn
    natively from the object's buffer instead, with that lighting in rlmLitVertexShader. The
    GL lighting state is read back per material run, after the game's meshCurrentMaterial set
    it: with usingShader that sets only the specular colour (and the whole material for team
    colours), so the ambient and diffuse are whatever an earlier material left, as gl4es
    would use them.
----------------------------------------------------------------------------*/
static void rlmPlanetSwitchRead(void)
{
#ifdef __ANDROID__
    static Uint32 next;
    Uint32 now = SDL_GetTicks();
    if (now >= next)
    {   // switch while running (A/B on a paused frame)
        char value[PROP_VALUE_MAX];
        next = now + 500;
        if (__system_property_get("debug.hw.rlplanet", value) > 0)
        {
            rlmPlanetSwitch = atoi(value) != 0;
        }
        if (__system_property_get("debug.hw.rltint", value) > 0)
        {
            rlmTint = atoi(value) != 0 ? 0.6f : 0.0f;
        }
    }
#endif
}

static bool32 rlmLitReady(void)
{
    if (rlmLitProgram == 0 && !rlmLitFailed)
    {
        rlmLitProgram = rlNativeProgramBuild("mesh lit", rlmLitVertexShader, rlmLitFragmentShader, rlmLitAttribs,
                                             (int)(sizeof(rlmLitAttribs) / sizeof(rlmLitAttribs[0])));
        if (rlmLitProgram == 0)
        {
            rlmLitFailed = 1;           // logged; planets stay on the old path
            return FALSE;
        }
        lStereo.mvp = rlNativeUniform(rlmLitProgram, "uMVP");
        lStereo.eye = rlNativeUniform(rlmLitProgram, "uEye");
        lStereo.eyeBase = rlNativeUniform(rlmLitProgram, "uEyeBase");
        lStereo.eyeCount = rlNativeUniform(rlmLitProgram, "uEyeCount");
        lNormalMatrix = rlNativeUniform(rlmLitProgram, "uNormalMatrix");
        lNormalize = rlNativeUniform(rlmLitProgram, "uNormalize");
        lTwoSide = rlNativeUniform(rlmLitProgram, "uTwoSide");
        lScene = rlNativeUniform(rlmLitProgram, "uScene");
        lLightPos = rlNativeUniform(rlmLitProgram, "uLightPos");
        lLightAmbient = rlNativeUniform(rlmLitProgram, "uLightAmbient");
        lLightDiffuse = rlNativeUniform(rlmLitProgram, "uLightDiffuse");
        lLightSpecular = rlNativeUniform(rlmLitProgram, "uLightSpecular");
        lShininess = rlNativeUniform(rlmLitProgram, "uShininess");
        lTexture = rlNativeUniform(rlmLitProgram, "uTexture");
        lTexMode = rlNativeUniform(rlmLitProgram, "uTexMode");
        lTint = rlNativeUniform(rlmLitProgram, "uTint");
    }
    return rlmLitProgram != 0;
}

// the inverse transpose of the model-view's upper 3x3 (column-major, as GL's normal matrix)
static bool32 rlmNormalMatrix(const GLfloat mv[16], GLfloat n[9])
{
    // a = upper 3x3, a[c * 3 + r] = mv[c * 4 + r]
    GLfloat a[9], det, inv;
    int c, r;
    for (c = 0; c < 3; c++) for (r = 0; r < 3; r++) a[c * 3 + r] = mv[c * 4 + r];
    // cofactor matrix = det * inverse transpose
    n[0] = a[4] * a[8] - a[5] * a[7];
    n[1] = a[5] * a[6] - a[3] * a[8];
    n[2] = a[3] * a[7] - a[4] * a[6];
    n[3] = a[2] * a[7] - a[1] * a[8];
    n[4] = a[0] * a[8] - a[2] * a[6];
    n[5] = a[1] * a[6] - a[0] * a[7];
    n[6] = a[1] * a[5] - a[2] * a[4];
    n[7] = a[2] * a[3] - a[0] * a[5];
    n[8] = a[0] * a[4] - a[1] * a[3];
    det = a[0] * n[0] + a[3] * n[3] + a[6] * n[6];
    if (det == 0.0f)
    {
        return FALSE;
    }
    inv = 1.0f / det;
    for (c = 0; c < 9; c++) n[c] *= inv;
    return TRUE;
}

// the GL state is one this path draws the same as gl4es
static bool32 rlmLitSupported(void)
{
    GLfloat v[4];
    int i;
    if (!glIsEnabled(GL_LIGHTING) || glIsEnabled(GL_COLOR_MATERIAL) || glIsEnabled(GL_FOG) ||
        glIsEnabled(GL_ALPHA_TEST) || glIsEnabled(GL_CLIP_PLANE0))
    {
        return FALSE;
    }
    for (i = 2; i < 8; i++)
    {
        if (glIsEnabled(GL_LIGHT0 + i))
        {
            return FALSE;
        }
    }
    for (i = 0; i < 2; i++)
    {
        if (glIsEnabled(GL_LIGHT0 + i))
        {
            glGetLightfv(GL_LIGHT0 + i, GL_POSITION, v);
            if (v[3] != 0.0f)
            {
                return FALSE;           // a point light
            }
            glGetLightfv(GL_LIGHT0 + i, GL_SPOT_CUTOFF, v);
            if (v[0] != 180.0f)
            {
                return FALSE;
            }
        }
    }
    return TRUE;
}

bool32 rlMeshWorldRender(polygonobject *object, materialentry *materials, sdword iColorScheme)
{
    rlmEntry *e;
    rlNativeStereo ns;
    GLfloat modelview[16], projection[16], normalMatrix[9];
    GLfloat lightPos[2][3], lightAmbient[2][4], lightDiffuse[2][4], lightSpecular[2][4], modelAmbient[4];
    bool32 lightOn[2];
    sdword r, i, k;
    GLint unit = -1;
#ifdef HW_ENABLE_XR
    Uint64 start = SDL_GetPerformanceCounter();
#endif

    if (!rlEnabled() || !rlmReady() || !rlmNative)
    {
        return FALSE;
    }
    rlmPlanetSwitchRead();
    if (!rlmPlanetSwitch || g_WireframeHack || !rlmLitSupported() || !rlmLitReady())
    {
#ifdef HW_ENABLE_XR
        xrPerfCount(XRCOUNT_PLANET_OLD, 1);
#endif
        return FALSE;
    }
    rlCurrentMatrices(modelview, projection);
    if (!rlmNormalMatrix(modelview, normalMatrix))
    {
        return FALSE;
    }
    e = rlmFind(object, materials);
    if (e == NULL)
    {
        return TRUE;                    // nothing to draw
    }
    alodIncPolys(object->nPolygons);

    glGetFloatv(GL_LIGHT_MODEL_AMBIENT, modelAmbient);
    for (i = 0; i < 2; i++)
    {
        lightOn[i] = glIsEnabled(GL_LIGHT0 + i);
        if (lightOn[i])
        {
            GLfloat p[4];
            glGetLightfv(GL_LIGHT0 + i, GL_POSITION, p);
            for (k = 0; k < 3; k++) lightPos[i][k] = p[k];
            glGetLightfv(GL_LIGHT0 + i, GL_AMBIENT, lightAmbient[i]);
            glGetLightfv(GL_LIGHT0 + i, GL_DIFFUSE, lightDiffuse[i]);
            glGetLightfv(GL_LIGHT0 + i, GL_SPECULAR, lightSpecular[i]);
        }
        else
        {   // (any direction: the products are zero)
            lightPos[i][0] = lightPos[i][1] = 0.0f;
            lightPos[i][2] = 1.0f;
        }
    }

    rlNativeBegin();
    rlN.UseProgram(rlmLitProgram);
    rlN.BindVertexArray(e->vao);
    rlNativeStereoBegin(&ns, modelview, projection, &lStereo);
    rlN.Uniform1f(lTint, rlmTint);
    rlN.UniformMatrix3fv(lNormalMatrix, 1, GL_FALSE, normalMatrix);
    rlN.Uniform1f(lNormalize, (glIsEnabled(GL_NORMALIZE) || glIsEnabled(GL_RESCALE_NORMAL)) ? 1.0f : 0.0f);
    rlN.Uniform3fv(lLightPos, 2, lightPos[0]);
    {
        GLint twoSide = 0;
        glGetIntegerv(GL_LIGHT_MODEL_TWO_SIDE, &twoSide);
        rlN.Uniform1f(lTwoSide, twoSide ? 1.0f : 0.0f);
    }

    for (r = 0; r < e->nRuns; r++)
    {
        rlmRun *run = &e->runs[r];
        GLfloat scene[2][4], prod[3][4][3], shininess[2];
        sdword side;
        GLint u;
        meshCurrentMaterial(&materials[run->material], iColorScheme);
        if (bFade)
        {
            glEnable(GL_BLEND);
        }
        for (side = 0; side < 2; side++)
        {   // as gl4es: material x light products, scene colour = ambient x model ambient + emission
            GLenum face = side == 0 ? GL_FRONT : GL_BACK;
            GLfloat ambient[4], diffuse[4], specular[4], emission[4];
            glGetMaterialfv(face, GL_AMBIENT, ambient);
            glGetMaterialfv(face, GL_DIFFUSE, diffuse);
            glGetMaterialfv(face, GL_SPECULAR, specular);
            glGetMaterialfv(face, GL_EMISSION, emission);
            glGetMaterialfv(face, GL_SHININESS, &shininess[side]);
            for (k = 0; k < 3; k++)
            {
                scene[side][k] = ambient[k] * modelAmbient[k] + emission[k];
                for (i = 0; i < 2; i++)
                {
                    prod[0][side * 2 + i][k] = lightOn[i] ? ambient[k] * lightAmbient[i][k] : 0.0f;
                    prod[1][side * 2 + i][k] = lightOn[i] ? diffuse[k] * lightDiffuse[i][k] : 0.0f;
                    prod[2][side * 2 + i][k] = lightOn[i] ? specular[k] * lightSpecular[i][k] : 0.0f;
                }
            }
            scene[side][3] = diffuse[3];
        }
        rlN.Uniform4fv(lScene, 2, scene[0]);
        rlN.Uniform3fv(lLightAmbient, 4, prod[0][0]);
        rlN.Uniform3fv(lLightDiffuse, 4, prod[1][0]);
        rlN.Uniform3fv(lLightSpecular, 4, prod[2][0]);
        rlN.Uniform1fv(lShininess, 2, shininess);
        if (meshPolyMode == MPM_Texture || meshPolyMode == MPM_SmoothTexture)
        {
            rlN.Uniform1f(lTexMode, rndTextureEnviron == RTE_Replace ? 2.0f : 1.0f);
        }
        else
        {
            rlN.Uniform1f(lTexMode, 0.0f);
        }
        u = rlNativeTextures();
        if (u != unit)
        {
            unit = u;
            rlN.Uniform1i(lTexture, unit);
        }
        if (rlmStage >= 3)
        {
            rlNativeStereoDrawArrays(&ns, GL_TRIANGLES, run->first, run->count);
        }
    }

    rlNativeStereoEnd(&ns);
    rlNativeEnd();
    // what the old path leaves: smooth shading, blending off after a fade, and the current
    // normal and texture coordinate of its last vertex
    glShadeModel(GL_SMOOTH);
    if (bFade)
    {
        glDisable(GL_BLEND);
    }
    {
        polyentry *last = &object->pPolygonList[object->nPolygons - 1];
        normalentry *n = &object->pNormalList[rlmSmooth(&materials[last->iMaterial]) ?
                                              object->pVertexList[last->iV2].iVertexNormal : last->iFaceNormal];
        glNormal3f(n->x, n->y, n->z);
        if (meshPolyMode == MPM_Texture || meshPolyMode == MPM_SmoothTexture)
        {
            glTexCoord2f(last->s2, last->t2);
        }
    }

#ifdef HW_ENABLE_XR
    xrPerfAdd(XRPERF_RL_MESH, SDL_GetPerformanceCounter() - start);
    xrPerfCount(XRCOUNT_RL_OBJECTS, 1);
    xrPerfCount(XRCOUNT_RL_POLYS, object->nPolygons);
    xrPerfCount(XRCOUNT_PLANET, 1);
#endif
    return TRUE;
}

const char *rlMeshMode(void)
{
    if (!rlmNative) return "B";
    if (rlmBatchProgram != 0 && rlmBatchSwitch)
    {
        return rlNativeStereoOneDraw() ? "C, eyes in one draw, batched" : "C, batched";
    }
    return rlNativeStereoOneDraw() ? "C, eyes in one draw" : "C";
}
