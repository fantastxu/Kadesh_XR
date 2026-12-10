/*=============================================================================
    Name    : rlbg.c
    Purpose : Render layer (3B stage D) background. The old paths draw it through gl4es
              from client arrays every frame: the backdrop's polygons in one draw (their
              colours worked out on the CPU whenever the fade or the clear colour changes,
              e.g. every frame in a nebula), each backdrop star sprite in a draw of its own,
              and the random 3D stars in two point draws. Here all of it sits in static
              vertex buffers in the driver, built when the backdrop is loaded, and is drawn
              natively, both eyes at once (rlayer.h):
                polygons      one draw; colour from the vertex's alpha * brightness, the
                              fade and the clear colour in the vertex shader, with the
                              same integer arithmetic as btgColorVertices/btgBlendColour
                star sprites  one draw per texture (they are blended additively, so their
                              order doesn't matter)
                3D stars      one draw per point size
    The GL state (blending, depth test, culling, texturing) stays what BTG.c and render.c
    set through gl4es; the matrices are read back from it (rotation only in eye passes:
    the background is at infinity; the right eye's projection is render.c's mapping).

    Native builds only; elsewhere (the Mac) rlBgReady returns FALSE and the old paths draw.
    HW_RL_BG=0 (debug.hw.rlbg) keeps the old paths; on Android debug.hw.rlbg and
    debug.hw.rltint are read again twice a second, so the same paused frame can be
    compared both ways.
=============================================================================*/

#include "rlbg.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "glinc.h"
#include "render.h"
#include "rlayer.h"
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

/*-----------------------------------------------------------------------------
    Shader
-----------------------------------------------------------------------------*/
static const char *const rlbAttribs[] = { "aPosition", "aColor", "aTexCoord", "aWeight" };

static const char rlbVertexShader[] =
    "attribute vec3 aPosition;\n"
    "attribute vec4 aColor;\n"          // polygons: bytes 0-255 (not normalized); else normalized
    "attribute vec2 aTexCoord;\n"
    "attribute float aWeight;\n"        // polygons: alpha * brightness
    "varying vec4 vColor;\n"
    "varying vec2 vTexCoord;\n"
    "uniform int uPolygons;\n"
    "uniform float uFade;\n"            // 0-255
    "uniform vec3 uBg;\n"               // clear colour bytes
    "uniform float uPointSize;\n"
    RL_NATIVE_STEREO_GLSL
    "void main()\n"
    "{\n"
    "    gl_PointSize = uPointSize;\n"
    "    if (uPolygons != 0)\n"
    "    {\n"                           // btgColorVertices + btgBlendColour (exact in floats)
    "        float a = floor(aWeight * uFade / 65536.0);\n"
    "        vec3 c = floor(aColor.rgb * a / 256.0);\n"
    "        if (a < 252.0)\n"
    "        {\n"
    "            c = max(c, uBg);\n"
    "        }\n"
    "        vColor = vec4(c / 255.0, 1.0);\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        vColor = aColor;\n"
    "    }\n"
    "    vTexCoord = aTexCoord;\n"
    "    rlStereoPosition(vec4(aPosition, 1.0));\n"
    "}\n";

static const char rlbFragmentShader[] =
    "uniform sampler2D uTexture;\n"
    "uniform float uTextured;\n"
    "uniform float uTint;\n"            // debug: tint what this path draws magenta
    "varying vec4 vColor;\n"
    "varying vec2 vTexCoord;\n"
    "void main()\n"
    "{\n"
    "    vec4 c = vColor;\n"
    "    if (uTextured > 0.5)\n"
    "    {\n"
    "        c *= texture2D(uTexture, vTexCoord);\n"
    "    }\n"
    "    gl_FragColor = vec4(mix(c.rgb, vec3(1.0, 0.0, 1.0), uTint), c.a);\n"
    "}\n";

static GLuint rlbProgram;
static int rlbProgramFailed;
static rlNativeStereoUniforms rlbStereo;
static GLint rlbUPolygons, rlbUFade, rlbUBg, rlbUPointSize, rlbUTexture, rlbUTextured, rlbUTint;
static int rlbGeneration = -1;
static int rlbSwitch = 1;           // HW_RL_BG=0 (debug.hw.rlbg): old paths
static GLfloat rlbTint;             // HW_RL_TINT=1 (debug.hw.rltint)

/*-----------------------------------------------------------------------------
    Data: kept on the CPU too, so a new GL context can have its buffers again.
-----------------------------------------------------------------------------*/
typedef struct
{
    GLuint buffer, vao;             // 0 until built in this GL context
    int dirty;                      // data changed: upload again
}
rlbBuffer;

typedef struct
{
    udword texture;
    sdword first, count;            // vertices
}
rlbRun;

static udword rlbBtgKey;
static bool32 rlbBtgSet;
static rlBgPolyVertex *rlbPolys;
static sdword rlbNPolys;
static rlBgTexVertex *rlbSprites;   // sorted by texture
static sdword rlbNSprites;          // vertices
static rlbRun *rlbRuns;
static sdword rlbNRuns;
static rlbBuffer rlbPolyBuf, rlbSpriteBuf;

typedef struct
{
    ubyte  c[4];
    real32 v[3];
}
rlbStar;                            // render.c's c4ub_v3f

static rlbStar *rlbStars;
static sdword rlbNStars;
static rlbBuffer rlbStarBuf;

bool32 rlBgReady(void)
{
    if (rlbGeneration != rlGeneration())
    {   // a new GL context: the old program and buffers are gone with the old one
        const char *on = getenv("HW_RL_BG");
        const char *tint = getenv("HW_RL_TINT");
        rlbGeneration = rlGeneration();
        rlbProgram = 0;
        rlbProgramFailed = 0;
        memset(&rlbPolyBuf, 0, sizeof(rlbPolyBuf));
        memset(&rlbSpriteBuf, 0, sizeof(rlbSpriteBuf));
        memset(&rlbStarBuf, 0, sizeof(rlbStarBuf));
        rlbSwitch = on == NULL || atoi(on) != 0;
        rlbTint = (tint != NULL && atoi(tint) != 0) ? 0.6f : 0.0f;
        printf("rl: background %s\n", rlbSwitch ? "on" : "off (HW_RL_BG=0)");
    }
#ifdef __ANDROID__
    {   // switch while running (A/B on a paused frame)
        static Uint32 next;
        Uint32 now = SDL_GetTicks();
        if (now >= next)
        {
            char value[PROP_VALUE_MAX];
            next = now + 500;
            if (__system_property_get("debug.hw.rlbg", value) > 0)
            {
                rlbSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rltint", value) > 0)
            {
                rlbTint = atoi(value) != 0 ? 0.6f : 0.0f;
            }
        }
    }
#endif
    if (!rlbSwitch || rlbProgramFailed || !rlEnabled() || !rlNativeAvailable())
    {
        return FALSE;
    }
    if (glIsEnabled(GL_FOG) || glIsEnabled(GL_LIGHTING))
    {   // (never on here; not in the shader)
        return FALSE;
    }
    if (rlbProgram == 0)
    {
        rlbProgram = rlNativeProgramBuild("background", rlbVertexShader, rlbFragmentShader, rlbAttribs,
                                          (int)(sizeof(rlbAttribs) / sizeof(rlbAttribs[0])));
        if (rlbProgram == 0)
        {
            rlbProgramFailed = 1;   // logged; stay on the old paths
            return FALSE;
        }
        rlbStereo.mvp = rlNativeUniform(rlbProgram, "uMVP");
        rlbStereo.eye = rlNativeUniform(rlbProgram, "uEye");
        rlbStereo.eyeBase = rlNativeUniform(rlbProgram, "uEyeBase");
        rlbStereo.eyeCount = rlNativeUniform(rlbProgram, "uEyeCount");
        rlbUPolygons = rlNativeUniform(rlbProgram, "uPolygons");
        rlbUFade = rlNativeUniform(rlbProgram, "uFade");
        rlbUBg = rlNativeUniform(rlbProgram, "uBg");
        rlbUPointSize = rlNativeUniform(rlbProgram, "uPointSize");
        rlbUTexture = rlNativeUniform(rlbProgram, "uTexture");
        rlbUTextured = rlNativeUniform(rlbProgram, "uTextured");
        rlbUTint = rlNativeUniform(rlbProgram, "uTint");
    }
    return TRUE;
}

bool32 rlBgBtgHas(udword key)
{
    return rlbBtgSet && rlbBtgKey == key;
}

void rlBgBtgSet(udword key, const rlBgPolyVertex *verts, sdword n,
                const rlBgTexVertex *stars, const udword *textures, sdword nStars)
{
    sdword i, j, textureCount = 0;
    char *taken;

    free(rlbPolys);
    free(rlbSprites);
    free(rlbRuns);
    rlbPolys = malloc((size_t)(n > 0 ? n : 1) * sizeof(rlBgPolyVertex));
    memcpy(rlbPolys, verts, (size_t)n * sizeof(rlBgPolyVertex));
    rlbNPolys = n;

    // the sprites grouped by texture, in order of first use
    rlbSprites = malloc((size_t)(nStars > 0 ? nStars : 1) * 6 * sizeof(rlBgTexVertex));
    rlbRuns = malloc((size_t)(nStars > 0 ? nStars : 1) * sizeof(rlbRun));
    taken = calloc((size_t)(nStars > 0 ? nStars : 1), 1);
    rlbNSprites = 0;
    rlbNRuns = 0;
    for (i = 0; i < nStars; i++)
    {
        if (taken[i])
        {
            continue;
        }
        rlbRuns[rlbNRuns].texture = textures[i];
        rlbRuns[rlbNRuns].first = rlbNSprites;
        for (j = i; j < nStars; j++)
        {
            if (!taken[j] && textures[j] == textures[i])
            {
                taken[j] = 1;
                memcpy(&rlbSprites[rlbNSprites], &stars[j * 6], 6 * sizeof(rlBgTexVertex));
                rlbNSprites += 6;
            }
        }
        rlbRuns[rlbNRuns].count = rlbNSprites - rlbRuns[rlbNRuns].first;
        rlbNRuns++;
        textureCount++;
    }
    free(taken);

    rlbBtgKey = key;
    rlbBtgSet = TRUE;
    rlbPolyBuf.dirty = rlbSpriteBuf.dirty = 1;
    printf("rl: background: %d triangles, %d star sprites in %d textures\n",
           (int)(n / 3), (int)nStars, (int)textureCount);
}

void rlBgStarsSet(const void *c4ub_v3f, sdword n)
{
    free(rlbStars);
    rlbStars = malloc((size_t)(n > 0 ? n : 1) * sizeof(rlbStar));
    memcpy(rlbStars, c4ub_v3f, (size_t)n * sizeof(rlbStar));
    rlbNStars = n;
    rlbStarBuf.dirty = 1;
    printf("rl: background: %d stars\n", (int)n);
}

/*-----------------------------------------------------------------------------
    Drawing
-----------------------------------------------------------------------------*/
typedef struct
{
    rlNativeStereo ns;
    GLint arrayBuffer;
}
rlbDraw;

// enter a native section with our program and this eye pass's matrices
static void rlbBegin(rlbDraw *d)
{
    GLfloat modelview[16], projection[16];

    rlCurrentMatrices(modelview, projection);
    rlNativeBegin();
    rlN.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &d->arrayBuffer);
    rlN.UseProgram(rlbProgram);
    rlNativeStereoBegin(&d->ns, modelview, projection, &rlbStereo);
    rlN.Uniform1f(rlbUTint, rlbTint);
}

static void rlbEnd(rlbDraw *d)
{
    rlNativeStereoEnd(&d->ns);
    rlN.BindVertexArray(0);
    rlN.BindBuffer(GL_ARRAY_BUFFER, (GLuint)d->arrayBuffer);
    rlNativeEnd();
}

// binds b's vertex array, building it (layout: polygons, sprites or stars) or uploading
// the data again if needed
enum { RLB_POLYS, RLB_SPRITES, RLB_STARS };

static void rlbBind(rlbBuffer *b, int layout, const void *data, GLsizeiptr bytes)
{
    int fresh = b->buffer == 0;
    if (fresh)
    {
        rlN.GenBuffers(1, &b->buffer);
        rlN.GenVertexArrays(1, &b->vao);
    }
    rlN.BindVertexArray(b->vao);
    if (!fresh && !b->dirty)
    {
        return;
    }
    rlN.BindBuffer(GL_ARRAY_BUFFER, b->buffer);
    rlN.BufferData(GL_ARRAY_BUFFER, bytes, data, GL_STATIC_DRAW);
    b->dirty = 0;
    if (!fresh)
    {
        return;
    }
    switch (layout)
    {
        case RLB_POLYS:
            rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(rlBgPolyVertex), (const void *)offsetof(rlBgPolyVertex, x));
            rlN.VertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(rlBgPolyVertex), (const void *)offsetof(rlBgPolyVertex, r));
            rlN.VertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(rlBgPolyVertex), (const void *)offsetof(rlBgPolyVertex, weight));
            rlN.EnableVertexAttribArray(3);
            break;
        case RLB_SPRITES:
            rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(rlBgTexVertex), (const void *)offsetof(rlBgTexVertex, x));
            rlN.VertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(rlBgTexVertex), (const void *)offsetof(rlBgTexVertex, r));
            rlN.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(rlBgTexVertex), (const void *)offsetof(rlBgTexVertex, u));
            rlN.EnableVertexAttribArray(2);
            break;
        default:
            rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(rlbStar), (const void *)offsetof(rlbStar, v));
            rlN.VertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(rlbStar), (const void *)offsetof(rlbStar, c));
            break;
    }
    rlN.EnableVertexAttribArray(0);
    rlN.EnableVertexAttribArray(1);
}

void rlBgBtgDrawPolys(sdword fade, const ubyte bg[4])
{
    rlbDraw d;
    GLfloat bgf[3];

    if (!rlbBtgSet || rlbNPolys == 0)
    {
        return;
    }
    rlbBegin(&d);
    rlbBind(&rlbPolyBuf, RLB_POLYS, rlbPolys, (GLsizeiptr)rlbNPolys * sizeof(rlBgPolyVertex));
    bgf[0] = (GLfloat)bg[0];
    bgf[1] = (GLfloat)bg[1];
    bgf[2] = (GLfloat)bg[2];
    rlN.Uniform1i(rlbUPolygons, 1);
    rlN.Uniform1f(rlbUFade, (GLfloat)fade);
    rlN.Uniform3fv(rlbUBg, 1, bgf);
    rlN.Uniform1f(rlbUTextured, 0.0f);
    rlNativeStereoDrawArrays(&d.ns, GL_TRIANGLES, 0, rlbNPolys);
    rlbEnd(&d);
}

void rlBgBtgDrawStars(void)
{
    rlbDraw d;
    GLint unit = -1;
    sdword i;

    if (!rlbBtgSet || rlbNSprites == 0)
    {
        return;
    }
    rlbBegin(&d);
    rlbBind(&rlbSpriteBuf, RLB_SPRITES, rlbSprites, (GLsizeiptr)rlbNSprites * sizeof(rlBgTexVertex));
    rlN.Uniform1i(rlbUPolygons, 0);
    rlN.Uniform1f(rlbUTextured, 1.0f);
    for (i = 0; i < rlbNRuns; i++)
    {
        GLint u;
        // through gl4es, which keeps its view of the binding; then realized in the driver
        glBindTexture(GL_TEXTURE_2D, (GLuint)rlbRuns[i].texture);
        u = rlNativeTextures();
        if (u != unit)
        {
            unit = u;
            rlN.Uniform1i(rlbUTexture, unit);
        }
        rlNativeStereoDrawArrays(&d.ns, GL_TRIANGLES, rlbRuns[i].first, rlbRuns[i].count);
    }
    rlbEnd(&d);
}

bool32 rlBgStarsDraw(sdword first, sdword count, real32 pointSize)
{
    rlbDraw d;

    if (rlbStars == NULL || first < 0 || first + count > rlbNStars)
    {
        return FALSE;
    }
    if (count <= 0)
    {
        return TRUE;
    }
    rlbBegin(&d);
    rlbBind(&rlbStarBuf, RLB_STARS, rlbStars, (GLsizeiptr)rlbNStars * sizeof(rlbStar));
    rlN.Uniform1i(rlbUPolygons, 0);
    rlN.Uniform1f(rlbUTextured, 0.0f);
    rlN.Uniform1f(rlbUPointSize, pointSize);
    rlNativeStereoDrawArrays(&d.ns, GL_POINTS, first, count);
    rlbEnd(&d);
    return TRUE;
}
