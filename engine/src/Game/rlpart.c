/*=============================================================================
    Name    : rlpart.c
    Purpose : Render layer (3B stage C) particles and trails. The old paths draw each
              billboard sprite, mesh particle and trail on its own through gl4es: one
              driver draw each. Here the game hands over sprites (corners in eye space),
              mesh particles', trails' and capital ships' engine glows' triangles, lines
              and points (transformed to eye space here) and they are queued; what shares a
              texture, alpha test, primitive, line width and depth writing becomes one
              native draw, both eyes at once (rlayer.h).

    The queue is drawn (rlPartFlush) just before the game next draws anything else:
    gl4es calls gl4es_xrBeforeDraw at each of its draw entry points (glBegin, glDrawArrays,
    glDrawElements, ...), and rlNativeBegin does for the render layer's own draws. So
    sprites and trails of many objects in a row of the render list go in a few draws,
    while nothing drawn in between changes order. While not deferred (rlPartDefer: the
    main view's render list), each system or trail is drawn at its end.

    The game keeps setting textures through gl4es; the draw binds each run's texture
    through gl4es and realizes it in the driver (rlNativeTextures), then puts back the
    state the game had set since.

    Native builds only (gl4es with the driver's entry points); elsewhere rlPartBegin
    returns FALSE. HW_RL_PART=0 (debug.hw.rlpart) keeps the old paths. On Android the
    properties debug.hw.rlpart and debug.hw.rltint are read again twice a second, so the
    same paused frame can be compared both ways.
=============================================================================*/

#include "rlpart.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "FastMath.h"
#include "glinc.h"
#include "render.h"
#include "rlayer.h"
#include "texreg.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#if defined(HW_USE_GL4ES)
extern void (*gl4es_xrBeforeDraw)(void);    // gl4es patch: called before gl4es draws
#endif

/*-----------------------------------------------------------------------------
    Shader. Eye-space positions; uMVP holds the eyes' projections. Everything shares one
    blend function, GL_ONE / GL_ONE_MINUS_SRC_ALPHA (premultiplied), so the old paths'
    three blendings differ only in what the shader writes:
      blending off      colour, alpha 1 (replaces)
      GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA    colour x alpha, alpha
      additive (GL_SRC_ALPHA / GL_ONE)         colour x alpha, alpha 0 (adds)
    and a sprite's second, additive pass for its bias colour (the old path draws it again
    with the texture's whitened copy, partBindAlternate) is added in the same draw. The eye
    layers don't use the framebuffer's alpha, so it doesn't matter that it comes out
    differently.
-----------------------------------------------------------------------------*/
static const char *const rlpAttribs[] = { "aPosition", "aTexCoord", "aColor", "aBias", "aMode", "aEyeOffset" };

static const char rlpVertexShader[] =
    "attribute vec3 aPosition;\n"
    "attribute vec2 aTexCoord;\n"
    "attribute vec4 aColor;\n"
    "attribute vec4 aBias;\n"           // rgb: bias colour (second pass)
    "attribute vec4 aMode;\n"           // x: blending 0 off (2D too: alpha 1), 1 alpha, 2 additive, 3 the run's own (2D, blended); y: bias 0 none, 1 whitened texture, 2 texture; z: 1 untextured
    "varying vec4 vColor;\n"
    "varying vec3 vBias;\n"
    "varying vec3 vMode;\n"
    "varying vec2 vTexCoord;\n"
    "uniform float uPointSize;\n"      // GL_POINTS runs: the old glPointSize (square points)
    "attribute vec2 aEyeOffset;\n"     // the right eye's NDC shift (rlPart2DEyeOffset)
    "uniform vec4 uClipPlane;\n"       // GL_CLIP_PLANE0 in eye space (enabled only then)
    "#define RL_EYE_OFFSET(e) ((e) == 1 ? aEyeOffset : vec2(0.0))\n"
    RL_NATIVE_STEREO_GLSL
    "void main()\n"
    "{\n"
    "    gl_PointSize = uPointSize;\n"
    "    vColor = aColor;\n"
    "    vBias = aBias.rgb;\n"
    "    vMode = aMode.xyz;\n"
    "    vTexCoord = aTexCoord;\n"
    "    rlStereoPosition(vec4(aPosition, 1.0));\n"
    "#ifdef RL_CLIP\n"
    "    gl_ClipDistance[2] = dot(uClipPlane, vec4(aPosition, 1.0));\n"
    "#endif\n"
    "}\n";

static const char rlpFragmentShader[] =
    "uniform sampler2D uTexture;\n"
    "uniform vec2 uAlphaTest;\n"        // x: 0 off, 1 GL_GREATER, 2 GL_GEQUAL; y: reference
    "uniform float uTint;\n"            // debug: tint what this path draws magenta
    "varying vec4 vColor;\n"
    "varying vec3 vBias;\n"
    "varying vec3 vMode;\n"
    "varying vec2 vTexCoord;\n"
    "void main()\n"
    "{\n"
    "    vec4 t = vMode.z > 0.5 ? vec4(1.0) : texture2D(uTexture, vTexCoord);\n"
    "    vec4 c = t * vColor;\n"
    "    vec3 rgb;\n"
    "    float a;\n"
    "    if (uAlphaTest.x > 0.5 && (uAlphaTest.x < 1.5 ? c.a <= uAlphaTest.y : c.a < uAlphaTest.y))\n"
    "    {\n"
    "        discard;\n"
    "    }\n"
    "    if (vMode.x > 2.5)\n"
    "    {\n"                            // 2D: the run sets the game's own blending
    "        rgb = c.rgb;\n"
    "        a = c.a;\n"
    "    }\n"
    "    else if (vMode.x < 0.5)\n"
    "    {\n"
    "        rgb = c.rgb;\n"
    "        a = 1.0;\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        rgb = c.rgb * c.a;\n"
    "        a = vMode.x < 1.5 ? c.a : 0.0;\n"
    "    }\n"
    "    if (vMode.y > 0.5)\n"
    "    {\n"
    "        vec3 b = (vMode.y < 1.5 ? vec3(200.0 / 255.0) : t.rgb) * vBias;\n"
    "        if (vMode.x < 0.5)\n"
    "        {\n"
    "            rgb = b;\n"                // blending off: the second pass replaced the first
    "        }\n"
    "        else\n"
    "        {\n"
    "            rgb += b * (t.a * vColor.a);\n"
    "        }\n"
    "    }\n"
    "    gl_FragColor = vec4(mix(rgb, vec3(1.0, 0.0, 1.0), uTint), a);\n"
    "}\n";

static GLuint rlpProgram;
static int rlpProgramFailed;
static rlNativeStereoUniforms rlpStereo;
static GLint rlpUTexture, rlpUAlphaTest, rlpUTint, rlpUPointSize, rlpUClipPlane;
#define RLP_CLIP_DISTANCE2  0x3002  // GL_CLIP_DISTANCE2_EXT (0 and 1 are the eyes' edges)
/*-----------------------------------------------------------------------------
    Vertex buffers. Each flush uploads the queue into a buffer of its own that the GPU is
    done with: reused only RLP_REUSE_FRAMES frames later. Re-specifying one buffer at each
    flush (glBufferData, the driver orphans its storage) costs about 0.1 ms a flush on
    Quest 3 (kernel time), which added up to 3 ms a frame with ~60 flushes; writing into
    an idle buffer (glBufferSubData) doesn't. The buffers come in sizes 4 KB << class; each
    class is a ring ordered by last use, grown when its oldest buffer is still too recent,
    so it holds about RLP_REUSE_FRAMES frames' worth of flushes of that size.
-----------------------------------------------------------------------------*/
#define RLP_REUSE_FRAMES    3
#define RLP_CLASSES         16
#define RLP_CLASS_BYTES(c)  ((GLsizeiptr)4096 << (c))

typedef struct
{
    GLuint buffer, vao;
    udword frame;                   // rndFrameCount when last used
}
rlpSlot;

static rlpSlot *rlpSlots[RLP_CLASSES];
static sdword rlpNSlots[RLP_CLASSES], rlpSlotAlloc[RLP_CLASSES], rlpNextSlot[RLP_CLASSES];
static int rlpGeneration = -1;
static int rlpSwitch = 1;           // HW_RL_PART=0 (debug.hw.rlpart): old paths
static GLfloat rlpTint;             // HW_RL_TINT=1

/*-----------------------------------------------------------------------------
    Queue: vertices and runs of them drawn with the same state. The projection and the
    depth test are the queue's: a system or trail with others flushes first.
-----------------------------------------------------------------------------*/
typedef struct
{
    GLfloat x, y, z, u, v;
    GLubyte r, g, b, a;
    GLubyte br, bg, bb, ba;
    GLubyte blend, bias, untextured, pad;
}
rlpVertex;

typedef struct
{
    GLint texture;                  // 0: untextured
    GLint alphaFunc;                // 0 off, 1 GL_GREATER, 2 GL_GEQUAL
    GLfloat alphaRef;
    GLenum primitive;               // GL_TRIANGLES, GL_LINES or GL_POINTS
    GLfloat size;                   // line width, point size
    GLint depthMask;
    GLint cull;                     // back faces culled (mesh particles; sprites and lines never)
    GLint blend;                    // 0: the queue's (premultiplied, see the shader); 2D runs the
                                    // game's own: 1 blending off, 2 on with blendSrc, blendDst
    GLint blendSrc, blendDst;
    GLint projection;               // rlpProjections index
    GLint depthTest, depthFunc;     // (overlays draw twice: depth test GL_GREATER, then GL_LEQUAL)
    GLint clipOn;                   // GL_CLIP_PLANE0 (a hyperspace window, HS.c): clipPlane in eye space
    GLfloat clipPlane[4];
}
rlpState;

/*-----------------------------------------------------------------------------
    Projections of the queued draws (each run has its own: the 2D overlays of each object
    in an eye pass go on a card with a projection of its own, render.c). The right eye's is
    taken when queued: gl4es keeps a card's mapping only until the next card's.
-----------------------------------------------------------------------------*/
typedef struct
{
    GLfloat left[16], right[16];
    int hasRight;
}
rlpProjectionPair;

static rlpProjectionPair *rlpProjections;
static sdword rlpNProjections, rlpProjectionAlloc;

typedef struct
{
    rlpState state;
    sdword first, count;            // vertices
}
rlpRun;

static rlpVertex *rlpVertices;
static sdword rlpNVertices, rlpVertexAlloc;
// per vertex: the right eye's NDC shift (rlPart2DEyeOffset), uploaded after the vertices
static GLfloat (*rlpEyeOffsets)[2];
static GLfloat rlpEyeOffset[2];
static rlpRun *rlpRuns;
static sdword rlpNRuns, rlpRunAlloc;
static GLboolean rlpDepthTest;      // now, for what is queued next
static GLint rlpDepthFunc;
static GLint rlpClipOn;             // GL_CLIP_PLANE0 now (rlpBegin), its eye-space plane
static GLfloat rlpClipPlane[4];
static GLboolean rlpColorMask[4];   // (the UI layer pass runs the 3D with colour writes masked)
static GLint rlpViewport[4], rlpScissor[4];
static GLboolean rlpScissorTest;    // (the viewport and scissor aren't draws: queued draws keep theirs)
static int rlpDeferred;
static int rlpPassDeferred;         // rlPartDeferPass: a whole pass (2D)
static int rlp2DSwitch = 1;         // HW_RL_2D=0 (debug.hw.rl2d): 2D primitives, text, cursor the old way
static int rlpPrimSwitch = 1;       // HW_RL_PRIM=0 (debug.hw.rlprim): 3D primitives the old way
static int rlpNebSwitch = 1;        // HW_RL_NEB=0 (debug.hw.rlneb): nebulae, dust clouds, hyperspace the old way
static int rlpUISwitch = 1;         // HW_RL_UI=0 (debug.hw.rlui): front-end bitmaps, loading screen the old way
static int rlpNisSwitch = 1;        // HW_RL_NIS=0 (debug.hw.rlnis): cutscene 2D and the rest (rlPartImm*) the old way

static void rlpBeforeDraw(void)
{
    rlPartFlush();
}

// the switches; a new GL context resets the queue
static void rlpSwitches(void)
{
    if (rlpGeneration != rlGeneration())
    {   // a new GL context: the old program and buffer are gone with the old one
        const char *on = getenv("HW_RL_PART");
        const char *prim = getenv("HW_RL_PRIM");
        const char *neb = getenv("HW_RL_NEB");
        const char *tint = getenv("HW_RL_TINT");
        const char *twoD = getenv("HW_RL_2D");
        const char *ui = getenv("HW_RL_UI");
        const char *nis = getenv("HW_RL_NIS");
        rlpGeneration = rlGeneration();
        rlpProgram = 0;
        rlpProgramFailed = 0;
        for (int c = 0; c < RLP_CLASSES; c++)
        {   // (the GL objects went with the old context)
            rlpNSlots[c] = rlpNextSlot[c] = 0;
        }
        rlpNVertices = rlpNRuns = rlpNProjections = 0;
        rlpSwitch = on == NULL || atoi(on) != 0;
        rlpPrimSwitch = prim == NULL || atoi(prim) != 0;
        rlpNebSwitch = neb == NULL || atoi(neb) != 0;
        rlp2DSwitch = twoD == NULL || atoi(twoD) != 0;
        rlpUISwitch = ui == NULL || atoi(ui) != 0;
        rlpNisSwitch = nis == NULL || atoi(nis) != 0;
        rlpTint = (tint != NULL && atoi(tint) != 0) ? 0.6f : 0.0f;
        printf("rl: particles %s\n", rlpSwitch ? "on" : "off (HW_RL_PART=0)");
        printf("rl: 3D primitives %s\n", rlpPrimSwitch ? "on" : "off (HW_RL_PRIM=0)");
        printf("rl: nebulae, dust clouds, hyperspace %s\n", rlpNebSwitch ? "on" : "off (HW_RL_NEB=0)");
        printf("rl: 2D primitives, text, cursor %s\n", rlp2DSwitch ? "on" : "off (HW_RL_2D=0)");
        printf("rl: front-end bitmaps, loading screen %s\n", rlpUISwitch ? "on" : "off (HW_RL_UI=0)");
        printf("rl: cutscene 2D, fades, static, the rest %s\n", rlpNisSwitch ? "on" : "off (HW_RL_NIS=0)");
    }
#ifdef __ANDROID__
    {   // switch while running (A/B on a paused frame)
        static Uint32 next;
        Uint32 now = SDL_GetTicks();
        if (now >= next)
        {
            char value[PROP_VALUE_MAX];
            next = now + 500;
            if (__system_property_get("debug.hw.rlpart", value) > 0)
            {
                rlpSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rlprim", value) > 0)
            {
                rlpPrimSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rlneb", value) > 0)
            {
                rlpNebSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rl2d", value) > 0)
            {
                rlp2DSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rlui", value) > 0)
            {
                rlpUISwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rlnis", value) > 0)
            {
                rlpNisSwitch = atoi(value) != 0;
            }
            if (__system_property_get("debug.hw.rltint", value) > 0)
            {
                rlpTint = atoi(value) != 0 ? 0.6f : 0.0f;
            }
        }
    }
#endif
}

static bool32 rlpReady(void)
{
    rlpSwitches();
    if (!rlpSwitch || rlpProgramFailed || !rlNativeAvailable())
    {
        return FALSE;
    }
    if (rlpProgram == 0)
    {
        rlpProgram = rlNativeProgramBuild("particles", rlpVertexShader, rlpFragmentShader, rlpAttribs,
                                          (int)(sizeof(rlpAttribs) / sizeof(rlpAttribs[0])));
        if (rlpProgram == 0)
        {
            rlpProgramFailed = 1;   // logged; stay on the old paths
            return FALSE;
        }
        rlpStereo.mvp = rlNativeUniform(rlpProgram, "uMVP");
        rlpStereo.eye = rlNativeUniform(rlpProgram, "uEye");
        rlpStereo.eyeBase = rlNativeUniform(rlpProgram, "uEyeBase");
        rlpStereo.eyeCount = rlNativeUniform(rlpProgram, "uEyeCount");
        rlpUTexture = rlNativeUniform(rlpProgram, "uTexture");
        rlpUAlphaTest = rlNativeUniform(rlpProgram, "uAlphaTest");
        rlpUTint = rlNativeUniform(rlpProgram, "uTint");
        rlpUPointSize = rlNativeUniform(rlpProgram, "uPointSize");
        rlpUClipPlane = rlNativeUniform(rlpProgram, "uClipPlane");
    }
    return TRUE;
}

static bool32 rlpBegin(bool32 mesh)
{
    GLfloat projection[16];
    GLboolean depthTest, colorMask[4], scissorTest;
    GLint depthFunc = GL_LESS, viewport[4], scissor[4];

    if (!rlEnabled() || !rlpReady())
    {
        return FALSE;
    }
    if (!mesh && (glIsEnabled(GL_LIGHTING) || glIsEnabled(GL_FOG)))
    {   // lit sprites, fog: not in the shader (mesh particles check each material run)
        return FALSE;
    }
    rlpClipOn = 0;
    if (glIsEnabled(GL_CLIP_PLANE0))
    {   // what is drawn while a ship slices through a hyperspace window (HS.c): clipped by
        // the plane in eye space (as GL keeps it), gl_ClipDistance[2], if the driver has
        // clip distances (and not with HW_RL_NIS=0)
        GLdouble eq[4] = { 0.0, 0.0, 0.0, 1.0 };
        if (!rlpNisSwitch || !rlNativeStereoOneDraw())
        {
            return FALSE;
        }
        glGetClipPlane(GL_CLIP_PLANE0, eq);
        rlpClipOn = 1;
        rlpClipPlane[0] = (GLfloat)eq[0];
        rlpClipPlane[1] = (GLfloat)eq[1];
        rlpClipPlane[2] = (GLfloat)eq[2];
        rlpClipPlane[3] = (GLfloat)eq[3];
    }
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    depthTest = glIsEnabled(GL_DEPTH_TEST);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
    glGetIntegerv(GL_VIEWPORT, viewport);
    scissorTest = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_SCISSOR_BOX, scissor);
    if (rlpNVertices != 0 &&
        (memcmp(colorMask, rlpColorMask, sizeof(colorMask)) != 0 || memcmp(viewport, rlpViewport, sizeof(viewport)) != 0 ||
         scissorTest != rlpScissorTest || (scissorTest && memcmp(scissor, rlpScissor, sizeof(scissor)) != 0)))
    {
        rlPartFlush();
    }
    if (rlpNProjections == 0 || memcmp(projection, rlpProjections[rlpNProjections - 1].left, sizeof(projection)) != 0)
    {
        rlpProjectionPair *pp;
        if (rlpNProjections == rlpProjectionAlloc)
        {
            rlpProjectionAlloc = rlpProjectionAlloc ? rlpProjectionAlloc * 2 : 64;
            rlpProjections = realloc(rlpProjections, (size_t)rlpProjectionAlloc * sizeof(rlpProjectionPair));
        }
        pp = &rlpProjections[rlpNProjections++];
        memcpy(pp->left, projection, sizeof(projection));
        pp->hasRight = 0;
#ifdef HW_ENABLE_XR
        {
            sdword offset;
            pp->hasRight = rndXrStereoRight(projection, pp->right, &offset) ? 1 : 0;
        }
#endif
    }
    rlpDepthTest = depthTest;
    rlpDepthFunc = depthFunc;
    memcpy(rlpColorMask, colorMask, sizeof(colorMask));
    memcpy(rlpViewport, viewport, sizeof(viewport));
    memcpy(rlpScissor, scissor, sizeof(scissor));
    rlpScissorTest = scissorTest;
    return TRUE;
}

bool32 rlPartBegin(void)
{
    return rlpBegin(FALSE);
}

bool32 rlPartPrimBegin(void)
{
    rlpSwitches();
    if (!rlpPrimSwitch)
    {
        return FALSE;
    }
    return rlpBegin(FALSE);
}

void rlPart2DEyeOffset(real32 dx, real32 dy)
{
    rlpEyeOffset[0] = dx;
    rlpEyeOffset[1] = dy;
}

bool32 rlPartNebOn(void)
{
    rlpSwitches();
    return rlpNebSwitch;
}

bool32 rlPartNebBegin(void)
{
    if (!rlPartNebOn())
    {
        return FALSE;
    }
    return rlpBegin(FALSE);
}


static GLubyte rlpByte(real32 c)
{
    return c <= 0.0f ? 0 : c >= 1.0f ? 255 : (GLubyte)(c * 255.0f + 0.5f);
}

// the GL state now: texture, alpha test, depth writes
static void rlpStateNow(rlpState *s_, bool32 textured, GLenum primitive, GLfloat size)
{
    rlpState s;
    GLboolean depthMask = GL_TRUE;

    memset(&s, 0, sizeof(s));
    if (textured)
    {
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture);
    }
    if (glIsEnabled(GL_ALPHA_TEST))
    {
        GLint func = GL_ALWAYS;
        glGetIntegerv(GL_ALPHA_TEST_FUNC, &func);
        glGetFloatv(GL_ALPHA_TEST_REF, &s.alphaRef);
        s.alphaFunc = func == GL_GREATER ? 1 : func == GL_GEQUAL ? 2 : 0;
        if (s.alphaFunc == 0)
        {
            s.alphaRef = 0.0f;
        }
    }
    s.primitive = primitive;
    s.size = primitive == GL_TRIANGLES ? 0.0f : size;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    s.depthMask = depthMask ? 1 : 0;
    *s_ = s;
}

// room for n more vertices in a run with this state
static rlpVertex *rlpAddState(sdword n, const rlpState *state)
{
    rlpVertex *v;
    rlpState s = *state;

    s.projection = rlpNProjections - 1;
    s.depthTest = rlpDepthTest ? 1 : 0;
    s.depthFunc = rlpDepthFunc;
    s.clipOn = rlpClipOn;
    if (rlpClipOn)
    {
        memcpy(s.clipPlane, rlpClipPlane, sizeof(s.clipPlane));
    }
    else
    {
        memset(s.clipPlane, 0, sizeof(s.clipPlane));
    }

    if (rlpNRuns == 0 || memcmp(&rlpRuns[rlpNRuns - 1].state, &s, sizeof(s)) != 0)
    {
        if (rlpNRuns == rlpRunAlloc)
        {
            rlpRunAlloc = rlpRunAlloc ? rlpRunAlloc * 2 : 64;
            rlpRuns = realloc(rlpRuns, (size_t)rlpRunAlloc * sizeof(rlpRun));
        }
        rlpRuns[rlpNRuns].state = s;
        rlpRuns[rlpNRuns].first = rlpNVertices;
        rlpRuns[rlpNRuns].count = 0;
        rlpNRuns++;
    }
    if (rlpNVertices + n > rlpVertexAlloc)
    {
        while (rlpNVertices + n > rlpVertexAlloc)
        {
            rlpVertexAlloc = rlpVertexAlloc ? rlpVertexAlloc * 2 : 1536;
        }
        rlpVertices = realloc(rlpVertices, (size_t)rlpVertexAlloc * sizeof(rlpVertex));
        rlpEyeOffsets = realloc(rlpEyeOffsets, (size_t)rlpVertexAlloc * sizeof(rlpEyeOffsets[0]));
    }
#if defined(HW_USE_GL4ES)
    if (rlpNVertices == 0)
    {   // drawn before gl4es next draws
        gl4es_xrBeforeDraw = rlpBeforeDraw;
    }
#endif
    v = &rlpVertices[rlpNVertices];
    {
        sdword i;
        for (i = 0; i < n; i++)
        {
            rlpEyeOffsets[rlpNVertices + i][0] = rlpEyeOffset[0];
            rlpEyeOffsets[rlpNVertices + i][1] = rlpEyeOffset[1];
        }
    }
    rlpNVertices += n;
    rlpRuns[rlpNRuns - 1].count += n;
    return v;
}

// room for n more vertices in a run with the GL state now
static rlpVertex *rlpAdd(sdword n, bool32 textured, GLenum primitive, GLfloat size)
{
    rlpState s;
    rlpStateNow(&s, textured, primitive, size);
    return rlpAddState(n, &s);
}

void rlPartQuad(const real32 centre[3], const real32 corners[4][2], const real32 uv[4][2],
                const real32 color[4], const real32 bias[3], sdword biasMode, sdword blendMode)
{
    static const int order[6] = { 0, 1, 2, 1, 3, 2 };     // the old triangle strip's triangles
    rlpVertex *v, proto;
    int i;

    memset(&proto, 0, sizeof(proto));
    proto.z = centre[2];
    proto.r = rlpByte(color[0]);
    proto.g = rlpByte(color[1]);
    proto.b = rlpByte(color[2]);
    proto.a = rlpByte(color[3]);
    if (biasMode != 0)
    {
        proto.br = rlpByte(bias[0]);
        proto.bg = rlpByte(bias[1]);
        proto.bb = rlpByte(bias[2]);
    }
    proto.blend = (GLubyte)blendMode;
    proto.bias = (GLubyte)biasMode;

    v = rlpAdd(6, TRUE, GL_TRIANGLES, 0.0f);
    for (i = 0; i < 6; i++, v++)
    {
        int k = order[i];
        *v = proto;
        v->x = centre[0] + corners[k][0];
        v->y = centre[1] + corners[k][1];
        v->u = uv[k][0];
        v->v = uv[k][1];
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_PART_QUADS, 1);
#endif
}

void rlPartFan(const real32 centre[3], real32 radius, sdword nSlices, const real32 color[4], sdword blendMode,
               const real32 *uv)
{
    real32 ring[65][2];
    rlpVertex *v, proto;
    double theta;
    sdword i, k;

    if (nSlices < 1 || nSlices > 64)
    {
        return;
    }
    for (i = 0, theta = 0.0; i < nSlices; i++)
    {   // as partCircleSolid3 (sin for x, cos for y)
        ring[i][0] = (real32)sin(theta) * radius;
        ring[i][1] = (real32)cos(theta) * radius;
        theta += 2.0 * PI / (double)nSlices;
    }
    ring[nSlices][0] = 0.0f;
    ring[nSlices][1] = radius;

    memset(&proto, 0, sizeof(proto));
    proto.z = centre[2];
    proto.r = rlpByte(color[0]);
    proto.g = rlpByte(color[1]);
    proto.b = rlpByte(color[2]);
    proto.a = rlpByte(color[3]);
    proto.blend = (GLubyte)blendMode;
    proto.untextured = uv == NULL ? 1 : 0;
    if (uv != NULL)
    {
        proto.u = uv[0];
        proto.v = uv[1];
    }

    v = rlpAdd(3 * nSlices, uv != NULL, GL_TRIANGLES, 0.0f);
    for (i = 0; i < nSlices; i++)
    {   // the fan's triangles: centre, point i, point i + 1
        for (k = 0; k < 3; k++, v++)
        {
            *v = proto;
            v->x = centre[0] + (k == 0 ? 0.0f : ring[i + k - 1][0]);
            v->y = centre[1] + (k == 0 ? 0.0f : ring[i + k - 1][1]);
        }
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_PART_QUADS, 1);
#endif
}

void rlPartLines(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                 real32 lineWidth)
{
    GLfloat m[16];
    rlpVertex *v;
    sdword i;

    n &= ~1;
    if (n < 2)
    {
        return;
    }
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    v = rlpAdd(n, FALSE, GL_LINES, lineWidth);
    for (i = 0; i < n; i++, v++)
    {
        const real32 *p = points[i];
        memset(v, 0, sizeof(*v));
        v->x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        v->y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        v->z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        v->r = colors[i][0];
        v->g = colors[i][1];
        v->b = colors[i][2];
        v->a = colors[i][3];
        v->blend = (GLubyte)blendMode;
        v->untextured = 1;
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_PART_LINES, n / 2);
#endif
}

void rlPartPoints(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                  real32 pointSize)
{
    GLfloat m[16];
    rlpVertex *v;
    sdword i;

    if (n <= 0)
    {
        return;
    }
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    v = rlpAdd(n, FALSE, GL_POINTS, pointSize);
    for (i = 0; i < n; i++, v++)
    {
        const real32 *p = points[i];
        memset(v, 0, sizeof(*v));
        v->x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        v->y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        v->z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        v->r = colors[i][0];
        v->g = colors[i][1];
        v->b = colors[i][2];
        v->a = colors[i][3];
        v->blend = (GLubyte)blendMode;
        v->untextured = 1;
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_PART_POINTS, n);
#endif
}

sdword rlPartBlendNow(void)
{
    GLint src = GL_ONE, dst = GL_ZERO;

    if (!glIsEnabled(GL_BLEND))
    {
        return 0;
    }
    glGetIntegerv(GL_BLEND_SRC, &src);
    glGetIntegerv(GL_BLEND_DST, &dst);
    if (src != GL_SRC_ALPHA || (dst != GL_ONE && dst != GL_ONE_MINUS_SRC_ALPHA))
    {
        return -1;
    }
    return dst == GL_ONE ? 2 : 1;
}

bool32 rlPartSpecCapture;

void rlPartTriangles(const real32 (*points)[3], const ubyte (*colors)[4], sdword n, sdword blendMode,
                     bool32 depthMask, bool32 cull)
{
    GLfloat m[16];
    rlpState s;
    rlpVertex *v;
    sdword i;

    n -= n % 3;
    if (n <= 0)
    {
        return;
    }
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    rlpStateNow(&s, FALSE, GL_TRIANGLES, 0.0f);
    s.depthMask = depthMask ? 1 : 0;
    s.cull = cull ? 1 : 0;
    v = rlpAddState(n, &s);
    for (i = 0; i < n; i++, v++)
    {
        const real32 *p = points[i];
        memset(v, 0, sizeof(*v));
        v->x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        v->y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        v->z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        v->r = colors[i][0];
        v->g = colors[i][1];
        v->b = colors[i][2];
        v->a = colors[i][3];
        v->blend = (GLubyte)blendMode;
        v->untextured = 1;
    }
}

/*-----------------------------------------------------------------------------
    2D (3B stage D-5): prim2d.c's primitives, font.c's glyphs, mouse.c's cursor. Unlike
    the 3D effects these keep the game's own blending (the UI layer's alpha is composited,
    so it has to come out as the old path's): a run carries the blend function, the shader
    writes the texture-modulated colour as is (mode 3). The state is taken once per call
    (rlPart2DBegin), the vertices added after (rlPart2DAdd).
-----------------------------------------------------------------------------*/
static struct
{
    rlpState state;
    GLfloat modelview[16];
    GLfloat texCoord[2];            // texturing on, vertices without coordinates: the current one
    GLfloat lineWidth, pointSize;
    int replace;                    // texture environment GL_REPLACE
    int textureAlpha;               // the texture has alpha (GL_REPLACE takes it)
}
rlp2D;

bool32 rlPart2DOn(void)
{
    rlpSwitches();
    return rlp2DSwitch;
}

// the texture formats sampled the same natively (alpha 1 without an alpha channel);
// -1 another (luminance, alpha, ...): not taken
static int rlpTextureAlpha(void)
{
    GLint format = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
    switch (format)
    {
        case GL_RGBA: case GL_RGBA8: case GL_RGBA4: case GL_RGB5_A1: case 4:
            return 1;
        case GL_RGB: case GL_RGB8: case GL_RGB5: case 3:
            return 0;
        default:
        {
            static int logged;
            if (!logged)
            {
                logged = 1;
                printf("rl: 2D: texture format 0x%x drawn the old way\n", (unsigned)format);
            }
            return -1;
        }
    }
}

// the GL state now for 2D (rlPart2DBegin, rlPartUIQuad); lit: lighting may be on (the
// caller has checked that it changes nothing; fog off)
static bool32 rlp2DBegin(bool32 lit)
{
    extern udword rndTextureEnviron;
    rlpState s;
    GLboolean depthMask = GL_TRUE;

    if (!rlpBegin(lit))
    {
        return FALSE;
    }
    memset(&s, 0, sizeof(s));
    rlp2D.replace = 0;
    rlp2D.textureAlpha = 1;
    if (glIsEnabled(GL_TEXTURE_2D))
    {
        int alpha;
        if (rndTextureEnviron != GL_MODULATE && rndTextureEnviron != GL_REPLACE)
        {
            return FALSE;
        }
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture);
        if (s.texture == 0 || (alpha = rlpTextureAlpha()) < 0)
        {
            return FALSE;
        }
        rlp2D.replace = rndTextureEnviron == GL_REPLACE;
        rlp2D.textureAlpha = alpha;
        {
            GLfloat t[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            glGetFloatv(GL_CURRENT_TEXTURE_COORDS, t);
            rlp2D.texCoord[0] = t[0];
            rlp2D.texCoord[1] = t[1];
        }
    }
    if (glIsEnabled(GL_ALPHA_TEST))
    {
        GLint func = GL_ALWAYS;
        glGetIntegerv(GL_ALPHA_TEST_FUNC, &func);
        if (func != GL_GREATER && func != GL_GEQUAL && func != GL_ALWAYS)
        {
            return FALSE;
        }
        glGetFloatv(GL_ALPHA_TEST_REF, &s.alphaRef);
        s.alphaFunc = func == GL_GREATER ? 1 : func == GL_GEQUAL ? 2 : 0;
        if (s.alphaFunc == 0)
        {
            s.alphaRef = 0.0f;
        }
    }
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    s.depthMask = depthMask ? 1 : 0;
    s.cull = glIsEnabled(GL_CULL_FACE) ? 1 : 0;
    if (glIsEnabled(GL_BLEND))
    {
        s.blend = 2;
        glGetIntegerv(GL_BLEND_SRC, &s.blendSrc);
        glGetIntegerv(GL_BLEND_DST, &s.blendDst);
    }
    else
    {
        s.blend = 1;
    }
    rlp2D.state = s;
    glGetFloatv(GL_MODELVIEW_MATRIX, rlp2D.modelview);
    glGetFloatv(GL_LINE_WIDTH, &rlp2D.lineWidth);
    glGetFloatv(GL_POINT_SIZE, &rlp2D.pointSize);
    return TRUE;
}

bool32 rlPart2DBegin(void)
{
    return rlPart2DOn() && rlp2DBegin(FALSE);
}

bool32 rlPartUIQuad(const real32 xy[8], const real32 uv[8])
{
    static const int order[6] = { 0, 1, 2, 2, 1, 3 };   // the strip's two triangles (rlPart2DAdd)
    real32 oxy[6][2], ouv[6][2];
    ubyte col[6][4];
    GLfloat c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    bool32 lit;
    int i;

    rlpSwitches();
    // Lighting is often left on here (the loading screen). With the texture environment
    // GL_REPLACE it changes nothing for a texture with alpha; for one without, the alpha is
    // the lit colour's: the material's diffuse alpha (no colour material in the game).
    lit = glIsEnabled(GL_LIGHTING) ? TRUE : FALSE;
    if (!rlpUISwitch || glIsEnabled(GL_FOG) || !rlp2DBegin(lit) ||
        (lit && (!rlp2D.replace || rlp2D.state.texture == 0)))
    {
#ifdef HW_ENABLE_XR
        xrPerfCount(XRCOUNT_UI_OLD, 1);
#endif
        return FALSE;
    }
    if (lit && !rlp2D.textureAlpha)
    {
        GLboolean twoSide = GL_FALSE;
        glGetMaterialfv(GL_FRONT, GL_DIFFUSE, c);
        glGetBooleanv(GL_LIGHT_MODEL_TWO_SIDE, &twoSide);
        if (twoSide)
        {   // a back-facing quad takes the back material's: the same, or which side isn't
            // worked out here
            GLfloat back[4] = { 0.0f, 0.0f, 0.0f, -1.0f };
            glGetMaterialfv(GL_BACK, GL_DIFFUSE, back);
            if (back[3] != c[3])
            {
#ifdef HW_ENABLE_XR
                xrPerfCount(XRCOUNT_UI_OLD, 1);
#endif
                return FALSE;
            }
        }
    }
    else
    {
        glGetFloatv(GL_CURRENT_COLOR, c);   // (replace: only the alpha of a texture without one)
    }
    for (i = 0; i < 6; i++)
    {
        oxy[i][0] = xy[order[i] * 2];
        oxy[i][1] = xy[order[i] * 2 + 1];
        ouv[i][0] = uv[order[i] * 2];
        ouv[i][1] = uv[order[i] * 2 + 1];
        col[i][0] = rlpByte(c[0]);
        col[i][1] = rlpByte(c[1]);
        col[i][2] = rlpByte(c[2]);
        col[i][3] = rlpByte(c[3]);
    }
    rlPart2DAdd(GL_TRIANGLES, (const real32 (*)[2])oxy, (const ubyte (*)[4])col, (const real32 (*)[2])ouv, 6, 0.0f);
    rlPartEnd();
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_UI, 1);
#endif
    return TRUE;
}

/*-----------------------------------------------------------------------------
    Immediate mode (3B stage D-8): the scattered glBegin/glEnd draws left after the other
    items (NIS fades, static and letterbox bars, subtitle bar, the controller's laser, the
    move-to lines, small asteroids, the sensors manager's nebula strands). The caller
    records its vertices here instead of glBegin/glColor/glVertex/glEnd (rlpart.h's
    RL_IMM_* macros), with the GL state at rlPartImmBegin; rlPartImmEnd splits strips,
    fans and loops as GL orders them and queues the result: 2D with the game's own
    blending (rlPart2DAdd), 3D like the effects (rlPartLines/Triangles/Points). The current
    colour and texture coordinate are left as glEnd would leave them.
-----------------------------------------------------------------------------*/
static struct
{
    int twoD, mode, blend, depthMask, cull, colorSet, texSet;
    GLfloat lineWidth, pointSize;
    GLfloat color[4], tex[2];       // current colour, texture coordinate
    sdword n, alloc;
    real32 (*xyz)[3];
    real32 (*uv)[2];
    ubyte (*col)[4];
    // the primitives' vertices (rlpImmEmit)
    sdword nOut, allocOut;
    real32 (*outXYZ)[3];
    real32 (*outXY)[2];
    real32 (*outUV)[2];
    ubyte (*outCol)[4];
}
rlpImm;

bool32 rlPartNisOn(void)
{
    rlpSwitches();
    return rlpNisSwitch;
}

bool32 rlPartImmBegin(udword mode, bool32 twoD)
{
    switch (mode)
    {
        case GL_POINTS: case GL_LINES: case GL_LINE_STRIP: case GL_LINE_LOOP:
        case GL_TRIANGLES: case GL_TRIANGLE_STRIP: case GL_TRIANGLE_FAN:
            break;
        default:
            goto old;
    }
    if (!rlPartNisOn())
    {
        goto old;
    }
    if (twoD)
    {
        if (!rlp2DBegin(FALSE))
        {
            goto old;
        }
        if ((mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) && glIsEnabled(GL_LINE_SMOOTH))
        {   // (as prim2d.c's lines)
            goto old;
        }
    }
    else
    {
        if (glIsEnabled(GL_TEXTURE_2D) || !rlpBegin(FALSE) || (rlpImm.blend = rlPartBlendNow()) < 0)
        {
            goto old;
        }
        {
            GLboolean depthMask = GL_TRUE;
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
            rlpImm.depthMask = depthMask ? 1 : 0;
        }
        rlpImm.cull = glIsEnabled(GL_CULL_FACE) ? 1 : 0;
        glGetFloatv(GL_LINE_WIDTH, &rlpImm.lineWidth);
        glGetFloatv(GL_POINT_SIZE, &rlpImm.pointSize);
    }
    rlpImm.twoD = twoD ? 1 : 0;
    rlpImm.mode = (int)mode;
    rlpImm.n = 0;
    rlpImm.colorSet = rlpImm.texSet = 0;
    glGetFloatv(GL_CURRENT_COLOR, rlpImm.color);
    {
        GLfloat t[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        glGetFloatv(GL_CURRENT_TEXTURE_COORDS, t);
        rlpImm.tex[0] = t[0];
        rlpImm.tex[1] = t[1];
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_NIS, 1);
#endif
    return TRUE;
old:
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_NIS_OLD, 1);
#endif
    return FALSE;
}

void rlPartImmColor4f(real32 r, real32 g, real32 b, real32 a)
{
    rlpImm.color[0] = r;
    rlpImm.color[1] = g;
    rlpImm.color[2] = b;
    rlpImm.color[3] = a;
    rlpImm.colorSet = 1;
}

void rlPartImmTexCoord2f(real32 u, real32 v)
{
    rlpImm.tex[0] = u;
    rlpImm.tex[1] = v;
    rlpImm.texSet = 1;
}

void rlPartImmVertex3f(real32 x, real32 y, real32 z)
{
    sdword i = rlpImm.n;
    if (i == rlpImm.alloc)
    {
        rlpImm.alloc = rlpImm.alloc ? rlpImm.alloc * 2 : 256;
        rlpImm.xyz = realloc(rlpImm.xyz, (size_t)rlpImm.alloc * sizeof(rlpImm.xyz[0]));
        rlpImm.uv = realloc(rlpImm.uv, (size_t)rlpImm.alloc * sizeof(rlpImm.uv[0]));
        rlpImm.col = realloc(rlpImm.col, (size_t)rlpImm.alloc * sizeof(rlpImm.col[0]));
    }
    rlpImm.xyz[i][0] = x;
    rlpImm.xyz[i][1] = y;
    rlpImm.xyz[i][2] = z;
    rlpImm.uv[i][0] = rlpImm.tex[0];
    rlpImm.uv[i][1] = rlpImm.tex[1];
    rlpImm.col[i][0] = rlpByte(rlpImm.color[0]);
    rlpImm.col[i][1] = rlpByte(rlpImm.color[1]);
    rlpImm.col[i][2] = rlpByte(rlpImm.color[2]);
    rlpImm.col[i][3] = rlpByte(rlpImm.color[3]);
    rlpImm.n = i + 1;
}

static void rlpImmOut(sdword i)
{
    sdword o = rlpImm.nOut;
    if (o == rlpImm.allocOut)
    {
        rlpImm.allocOut = rlpImm.allocOut ? rlpImm.allocOut * 2 : 512;
        rlpImm.outXYZ = realloc(rlpImm.outXYZ, (size_t)rlpImm.allocOut * sizeof(rlpImm.outXYZ[0]));
        rlpImm.outXY = realloc(rlpImm.outXY, (size_t)rlpImm.allocOut * sizeof(rlpImm.outXY[0]));
        rlpImm.outUV = realloc(rlpImm.outUV, (size_t)rlpImm.allocOut * sizeof(rlpImm.outUV[0]));
        rlpImm.outCol = realloc(rlpImm.outCol, (size_t)rlpImm.allocOut * sizeof(rlpImm.outCol[0]));
    }
    memcpy(rlpImm.outXYZ[o], rlpImm.xyz[i], sizeof(rlpImm.outXYZ[0]));
    rlpImm.outXY[o][0] = rlpImm.xyz[i][0];
    rlpImm.outXY[o][1] = rlpImm.xyz[i][1];
    memcpy(rlpImm.outUV[o], rlpImm.uv[i], sizeof(rlpImm.outUV[0]));
    memcpy(rlpImm.outCol[o], rlpImm.col[i], sizeof(rlpImm.outCol[0]));
    rlpImm.nOut = o + 1;
}

void rlPartImmEnd(void)
{
    sdword i, n = rlpImm.n;
    udword prim;

    rlpImm.nOut = 0;
    switch (rlpImm.mode)
    {   // (as prim2d.c's p2dEmit)
        case GL_TRIANGLE_STRIP:
            for (i = 0; i + 2 < n; i++)
            {   // odd triangles reversed, as GL orders them
                rlpImmOut((i & 1) ? i + 1 : i);
                rlpImmOut((i & 1) ? i : i + 1);
                rlpImmOut(i + 2);
            }
            prim = GL_TRIANGLES;
            break;
        case GL_TRIANGLE_FAN:
            for (i = 1; i + 1 < n; i++)
            {
                rlpImmOut(0);
                rlpImmOut(i);
                rlpImmOut(i + 1);
            }
            prim = GL_TRIANGLES;
            break;
        case GL_LINE_STRIP:
        case GL_LINE_LOOP:
            for (i = 0; i + 1 < n; i++)
            {
                rlpImmOut(i);
                rlpImmOut(i + 1);
            }
            if (rlpImm.mode == GL_LINE_LOOP && n > 1)
            {
                rlpImmOut(n - 1);
                rlpImmOut(0);
            }
            prim = GL_LINES;
            break;
        case GL_TRIANGLES:
            for (i = 0; i < n - n % 3; i++) rlpImmOut(i);   // (whole triangles, as GL)
            prim = GL_TRIANGLES;
            break;
        case GL_LINES:
            for (i = 0; i < (n & ~1); i++) rlpImmOut(i);
            prim = GL_LINES;
            break;
        default:    // GL_POINTS
            for (i = 0; i < n; i++) rlpImmOut(i);
            prim = GL_POINTS;
            break;
    }
    if (rlpImm.nOut != 0)
    {
        if (rlpImm.twoD)
        {
            rlPart2DAdd(prim, (const real32 (*)[2])rlpImm.outXY, (const ubyte (*)[4])rlpImm.outCol,
                        rlp2D.state.texture != 0 ? (const real32 (*)[2])rlpImm.outUV : NULL, rlpImm.nOut, 0.0f);
        }
        else if (prim == GL_TRIANGLES)
        {
            rlPartTriangles((const real32 (*)[3])rlpImm.outXYZ, (const ubyte (*)[4])rlpImm.outCol, rlpImm.nOut,
                            rlpImm.blend, rlpImm.depthMask, rlpImm.cull);
        }
        else if (prim == GL_LINES)
        {
            rlPartLines((const real32 (*)[3])rlpImm.outXYZ, (const ubyte (*)[4])rlpImm.outCol, rlpImm.nOut,
                        rlpImm.blend, rlpImm.lineWidth);
        }
        else
        {
            rlPartPoints((const real32 (*)[3])rlpImm.outXYZ, (const ubyte (*)[4])rlpImm.outCol, rlpImm.nOut,
                         rlpImm.blend, rlpImm.pointSize);
        }
#ifdef HW_ENABLE_XR
        xrPerfCount(XRCOUNT_NIS_VERTICES, rlpImm.nOut);
#endif
    }
    rlPartEnd();
    if (rlpImm.colorSet)
    {   // (what glEnd leaves current)
        glColor4f(rlpImm.color[0], rlpImm.color[1], rlpImm.color[2], rlpImm.color[3]);
    }
    if (rlpImm.texSet)
    {
        glTexCoord2f(rlpImm.tex[0], rlpImm.tex[1]);
    }
}

/*-----------------------------------------------------------------------------
    A 2D quad drawn with GL lighting on (the loading screen's progress bar: lighting is
    left on there). Its colour is the lit colour, not the vertex colour: the same at every
    vertex (one normal, directional lights, infinite viewer), worked out here as gl4es's
    fixed-function shader does it (fpe_shader.c; as rlmesh.c's planets), front or back
    material and normal by the quad's facing in the window under two-sided lighting.
-----------------------------------------------------------------------------*/
bool32 rlPart2DLitBegin(const real32 (*xy)[2], ubyte color[4])
{
    GLfloat modelview[16], projection[16], normal[3], modelAmbient[4], v[4];
    GLfloat result[4];
    GLint twoSide = 0, frontFace = GL_CCW;
    bool32 back = FALSE;
    sdword i, k;

    if (!rlPartNisOn() || !glIsEnabled(GL_LIGHTING) || glIsEnabled(GL_COLOR_MATERIAL) || glIsEnabled(GL_FOG) ||
        glIsEnabled(GL_TEXTURE_2D))
    {
        goto old;
    }
    for (i = 0; i < 8; i++)
    {
        if (glIsEnabled(GL_LIGHT0 + i))
        {
            if (i >= 2)
            {
                goto old;
            }
            glGetLightfv(GL_LIGHT0 + i, GL_POSITION, v);
            if (v[3] != 0.0f)
            {
                goto old;           // a point light
            }
            glGetLightfv(GL_LIGHT0 + i, GL_SPOT_CUTOFF, v);
            if (v[0] != 180.0f)
            {
                goto old;
            }
        }
    }
    if (!rlp2DBegin(TRUE))
    {
        goto old;
    }
    glGetFloatv(GL_MODELVIEW_MATRIX, modelview);
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    glGetIntegerv(GL_LIGHT_MODEL_TWO_SIDE, &twoSide);
    if (twoSide)
    {   // the first triangle's winding in clip space (w > 0 here: 2D)
        GLfloat c[3][4];
        real32 area;
        for (i = 0; i < 3; i++)
        {
            GLfloat e[4];
            for (k = 0; k < 4; k++)
            {
                e[k] = modelview[k] * xy[i][0] + modelview[4 + k] * xy[i][1] + modelview[12 + k];
            }
            for (k = 0; k < 4; k++)
            {
                c[i][k] = projection[k] * e[0] + projection[4 + k] * e[1] + projection[8 + k] * e[2] +
                          projection[12 + k] * e[3];
            }
            if (c[i][3] <= 0.0f)
            {
                goto old;
            }
            c[i][0] /= c[i][3];
            c[i][1] /= c[i][3];
        }
        area = (c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) - (c[2][0] - c[0][0]) * (c[1][1] - c[0][1]);
        if (area == 0.0f)
        {
            goto old;
        }
        glGetIntegerv(GL_FRONT_FACE, &frontFace);
        back = (area > 0.0f) != (frontFace == GL_CCW);
    }
    {   // the normal: current normal x inverse transpose of the model-view's 3x3
        GLfloat nIn[4] = { 0.0f, 0.0f, 1.0f, 0.0f }, inv[9], det;
        const GLfloat *m = modelview;
        glGetFloatv(GL_CURRENT_NORMAL, nIn);
        // cofactors of the upper 3x3 (column-major m[col * 4 + row])
        inv[0] = m[5] * m[10] - m[9] * m[6];
        inv[1] = m[8] * m[6] - m[4] * m[10];
        inv[2] = m[4] * m[9] - m[8] * m[5];
        inv[3] = m[9] * m[2] - m[1] * m[10];
        inv[4] = m[0] * m[10] - m[8] * m[2];
        inv[5] = m[8] * m[1] - m[0] * m[9];
        inv[6] = m[1] * m[6] - m[5] * m[2];
        inv[7] = m[4] * m[2] - m[0] * m[6];
        inv[8] = m[0] * m[5] - m[4] * m[1];
        det = m[0] * inv[0] + m[4] * inv[1] + m[8] * inv[2];
        if (det == 0.0f)
        {
            goto old;
        }
        // (inverse transpose: row r of the cofactor matrix over det)
        for (k = 0; k < 3; k++)
        {
            normal[k] = (inv[k * 3 + 0] * nIn[0] + inv[k * 3 + 1] * nIn[1] + inv[k * 3 + 2] * nIn[2]) / det;
        }
        if (glIsEnabled(GL_NORMALIZE) || glIsEnabled(GL_RESCALE_NORMAL))
        {
            real32 len = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
            if (len > 0.0f)
            {
                for (k = 0; k < 3; k++) normal[k] /= len;
            }
        }
    }
    glGetFloatv(GL_LIGHT_MODEL_AMBIENT, modelAmbient);
    {
        GLenum face = back ? GL_BACK : GL_FRONT;
        GLfloat ambient[4], diffuse[4], specular[4], emission[4], shininess = 0.0f;
        real32 sign = back ? -1.0f : 1.0f;
        glGetMaterialfv(face, GL_AMBIENT, ambient);
        glGetMaterialfv(face, GL_DIFFUSE, diffuse);
        glGetMaterialfv(face, GL_SPECULAR, specular);
        glGetMaterialfv(face, GL_EMISSION, emission);
        glGetMaterialfv(face, GL_SHININESS, &shininess);
        for (k = 0; k < 3; k++)
        {
            result[k] = ambient[k] * modelAmbient[k] + emission[k];
        }
        result[3] = diffuse[3];
        for (i = 0; i < 2; i++)
        {
            GLfloat pos[4], la[4], ld[4], ls[4], vp[3], hi[3], len, nVP, lVP;
            if (!glIsEnabled(GL_LIGHT0 + i))
            {
                continue;
            }
            glGetLightfv(GL_LIGHT0 + i, GL_POSITION, pos);
            glGetLightfv(GL_LIGHT0 + i, GL_AMBIENT, la);
            glGetLightfv(GL_LIGHT0 + i, GL_DIFFUSE, ld);
            glGetLightfv(GL_LIGHT0 + i, GL_SPECULAR, ls);
            len = sqrtf(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
            if (len == 0.0f)
            {
                goto old;
            }
            for (k = 0; k < 3; k++) vp[k] = pos[k] / len;
            hi[0] = vp[0];
            hi[1] = vp[1];
            hi[2] = vp[2] + 1.0f;
            len = sqrtf(hi[0] * hi[0] + hi[1] * hi[1] + hi[2] * hi[2]);
            if (len == 0.0f)
            {
                goto old;
            }
            for (k = 0; k < 3; k++) hi[k] /= len;
            // (the back colour uses the reversed normal)
            nVP = sign * (normal[0] * vp[0] + normal[1] * vp[1] + normal[2] * vp[2]);
            lVP = sign * (normal[0] * hi[0] + normal[1] * hi[1] + normal[2] * hi[2]);
            for (k = 0; k < 3; k++)
            {
                real32 c = ambient[k] * la[k];
                if (nVP > 0.0f)
                {
                    c += nVP * diffuse[k] * ld[k];
                    if (lVP > 0.0f)
                    {
                        c += (shininess > 0.0f ? powf(lVP, shininess) : 1.0f) * specular[k] * ls[k];
                    }
                }
                result[k] += c;
            }
        }
    }
    for (k = 0; k < 4; k++)
    {
        color[k] = rlpByte(result[k]);
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_NIS, 1);
#endif
    return TRUE;
old:
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_NIS_OLD, 1);
#endif
    return FALSE;
}

void rlPart2DTexture(udword texture)
{
    if (rlp2D.state.texture != 0)
    {
        rlp2D.state.texture = (GLint)texture;
    }
}

void rlPart2DAdd(udword primitive, const real32 (*xy)[2], const ubyte (*colors)[4], const real32 (*uv)[2],
                 sdword n, real32 size)
{
    const GLfloat *m = rlp2D.modelview;
    rlpState s = rlp2D.state;
    rlpVertex *v;
    sdword i;

    if (n <= 0)
    {
        return;
    }
    s.primitive = primitive;
    s.size = primitive == GL_LINES ? (size > 0.0f ? size : rlp2D.lineWidth) :
             primitive == GL_POINTS ? (size > 0.0f ? size : rlp2D.pointSize) : 0.0f;
    v = rlpAddState(n, &s);
    for (i = 0; i < n; i++, v++)
    {
        const real32 x = xy[i][0], y = xy[i][1];
        memset(v, 0, sizeof(*v));
        v->x = m[0] * x + m[4] * y + m[12];
        v->y = m[1] * x + m[5] * y + m[13];
        v->z = m[2] * x + m[6] * y + m[14];
        if (rlp2D.replace)
        {   // GL_REPLACE: the texture's colour; its alpha, or without one the colour's
            v->r = v->g = v->b = 255;
            v->a = rlp2D.textureAlpha ? 255 : colors[i][3];
        }
        else
        {
            v->r = colors[i][0];
            v->g = colors[i][1];
            v->b = colors[i][2];
            v->a = colors[i][3];
        }
        if (s.texture == 0)
        {
            v->untextured = 1;
        }
        else if (uv != NULL)
        {
            v->u = uv[i][0];
            v->v = uv[i][1];
        }
        else
        {
            v->u = rlp2D.texCoord[0];
            v->v = rlp2D.texCoord[1];
        }
        // Blending off writes alpha 1 (mode 0), not the texture's or colour's alpha: what
        // the game drew there replaces what was below, so on the stereo UI layer the pixel is
        // opaque (the front end's box glows are drawn so; with their texture alpha the 3D
        // scene showed through a ring around nested dialogs). Blended runs keep the game's
        // factors (mode 3; the alpha's factors are rndBlendFunc's).
        v->blend = s.blend == 1 ? 0 : 3;
    }
}

/*-----------------------------------------------------------------------------
    Mesh particles. partRenderMeshSystem sets rlPartMeshCapture around its mesh draws;
    meshObjectRender and meshMorphedObjectRender then set each material run's state as
    always (through gl4es: no drawing) and hand it here. A run goes into the queue if
    what it draws is the queue's: lighting, fog and specular off, texture environment
    modulate, blending off or one of the two blend functions rndAdditiveBlends sets. Its
    triangles are transformed to eye space here.
-----------------------------------------------------------------------------*/
bool32 rlPartMeshCapture;

bool32 rlPartMeshBegin(void)
{
    return rlpBegin(TRUE);
}

bool32 rlPartMeshRunState(rlPartMeshRun *run, bool32 texCoords)
{
    return rlPartMeshRunStateEnv(run, texCoords, FALSE);
}

bool32 rlPartMeshRunStateEnv(rlPartMeshRun *run, bool32 texCoords, bool32 replaceOk)
{
    extern udword rndTextureEnviron;
    rlpState s;
    GLfloat c[4];
    bool32 textured;
    sdword blend;

    if (glIsEnabled(GL_LIGHTING) || glIsEnabled(GL_FOG))
    {
        return FALSE;
    }
    textured = glIsEnabled(GL_TEXTURE_2D);
    if (textured && (!texCoords || (rndTextureEnviron != GL_MODULATE && !(replaceOk && rndTextureEnviron == GL_REPLACE))))
    {   // no texture coordinates per vertex (the current one for all), other environments
        return FALSE;
    }
    run->replace = textured && rndTextureEnviron == GL_REPLACE ? 1 : 0;
    blend = rlPartBlendNow();
    if (blend < 0)
    {
        return FALSE;
    }
    run->blend = (ubyte)blend;
    rlpStateNow(&s, textured, GL_TRIANGLES, 0.0f);
    s.cull = glIsEnabled(GL_CULL_FACE) ? 1 : 0;
    run->texture = s.texture;
    run->alphaFunc = s.alphaFunc;
    run->alphaRef = s.alphaRef;
    run->depthMask = s.depthMask;
    run->cull = s.cull;
    run->untextured = textured ? 0 : 1;
    glGetFloatv(GL_CURRENT_COLOR, c);
    run->color[0] = rlpByte(c[0]);
    run->color[1] = rlpByte(c[1]);
    run->color[2] = rlpByte(c[2]);
    run->color[3] = rlpByte(c[3]);
    glGetFloatv(GL_MODELVIEW_MATRIX, run->modelview);
    return TRUE;
}

void rlPartMeshTriangles(const rlPartMeshRun *run, const real32 (*positions)[3], const real32 (*uv)[2], sdword n)
{
    const GLfloat *m = run->modelview;
    rlpState s;
    rlpVertex *v, proto;
    sdword i;

    if (n <= 0)
    {
        return;
    }
    memset(&s, 0, sizeof(s));
    s.texture = run->texture;
    s.alphaFunc = run->alphaFunc;
    s.alphaRef = run->alphaRef;
    s.primitive = GL_TRIANGLES;
    s.depthMask = run->depthMask;
    s.cull = run->cull;

    memset(&proto, 0, sizeof(proto));
    proto.r = run->color[0];
    proto.g = run->color[1];
    proto.b = run->color[2];
    proto.a = run->color[3];
    proto.blend = run->blend;
    proto.untextured = run->untextured;

    v = rlpAddState(n, &s);
    for (i = 0; i < n; i++, v++)
    {
        const real32 *p = positions[i];
        *v = proto;
        v->x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        v->y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        v->z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        if (uv != NULL)
        {
            v->u = uv[i][0];
            v->v = uv[i][1];
        }
    }
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_PART_MESH_TRIS, n / 3);
#endif
}

void rlPartEnd(void)
{
    if (!rlpDeferred && !rlpPassDeferred)
    {
        rlPartFlush();
    }
}

bool32 rlPartPending(void)
{
    return rlpNVertices != 0;
}

void rlPartDefer(bool32 on)
{
    if (!on)
    {
        rlPartFlush();
    }
    rlpDeferred = on ? 1 : 0;
}

void rlPartDeferPass(bool32 on)
{
    if (!on)
    {
        rlPartFlush();
    }
    rlpPassDeferred = on ? 1 : 0;
}

sdword rlPartBufferCount(void)
{
    sdword c, n = 0;
    for (c = 0; c < RLP_CLASSES; c++)
    {
        n += rlpNSlots[c];
    }
    return n;
}

double rlPartBufferBytes(void)
{
    sdword c;
    double bytes = 0.0;
    for (c = 0; c < RLP_CLASSES; c++)
    {   // (the largest class's are sized to fit: counted at the class size)
        bytes += (double)rlpNSlots[c] * (double)RLP_CLASS_BYTES(c);
    }
    return bytes;
}

// binds a buffer (and its vertex array) the GPU is done with and uploads the queue into it
static void rlpUpload(void)
{
    GLsizeiptr vertexBytes = (GLsizeiptr)rlpNVertices * sizeof(rlpVertex);
    GLsizeiptr bytes = vertexBytes + (GLsizeiptr)rlpNVertices * sizeof(rlpEyeOffsets[0]);
    rlpSlot *slot;
    sdword c = 0, k;

    while (c < RLP_CLASSES - 1 && RLP_CLASS_BYTES(c) < bytes)
    {
        c++;
    }
    k = rlpNextSlot[c];
    if (rlpNSlots[c] == 0 || rndFrameCount - rlpSlots[c][k].frame < RLP_REUSE_FRAMES)
    {   // the oldest is still in use (or there's none): a new one, before it in the ring
        int i;
        if (rlpNSlots[c] == rlpSlotAlloc[c])
        {
            rlpSlotAlloc[c] = rlpSlotAlloc[c] ? rlpSlotAlloc[c] * 2 : 8;
            rlpSlots[c] = realloc(rlpSlots[c], (size_t)rlpSlotAlloc[c] * sizeof(rlpSlot));
        }
        memmove(&rlpSlots[c][k + 1], &rlpSlots[c][k], (size_t)(rlpNSlots[c] - k) * sizeof(rlpSlot));
        rlpNSlots[c]++;
        slot = &rlpSlots[c][k];
        rlN.GenBuffers(1, &slot->buffer);
        rlN.GenVertexArrays(1, &slot->vao);
        rlN.BindVertexArray(slot->vao);
        rlN.BindBuffer(GL_ARRAY_BUFFER, slot->buffer);
        rlN.BufferData(GL_ARRAY_BUFFER, c < RLP_CLASSES - 1 ? RLP_CLASS_BYTES(c) : bytes, NULL, GL_STREAM_DRAW);
        rlN.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(rlpVertex), (const void *)offsetof(rlpVertex, x));
        rlN.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(rlpVertex), (const void *)offsetof(rlpVertex, u));
        rlN.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(rlpVertex), (const void *)offsetof(rlpVertex, r));
        rlN.VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(rlpVertex), (const void *)offsetof(rlpVertex, br));
        rlN.VertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(rlpVertex), (const void *)offsetof(rlpVertex, blend));
        for (i = 0; i < 6; i++)
        {
            rlN.EnableVertexAttribArray((GLuint)i);
        }
    }
    else
    {
        slot = &rlpSlots[c][k];
        rlN.BindVertexArray(slot->vao);
        rlN.BindBuffer(GL_ARRAY_BUFFER, slot->buffer);
        if (c == RLP_CLASSES - 1)
        {   // (the largest class: sized to fit)
            rlN.BufferData(GL_ARRAY_BUFFER, bytes, NULL, GL_STREAM_DRAW);
        }
    }
    slot->frame = rndFrameCount;
    rlpNextSlot[c] = (k + 1) % rlpNSlots[c];
    rlN.BufferSubData(GL_ARRAY_BUFFER, 0, vertexBytes, rlpVertices);
    rlN.BufferSubData(GL_ARRAY_BUFFER, vertexBytes, bytes - vertexBytes, rlpEyeOffsets);
    rlN.VertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, 0, (const void *)vertexBytes);
}

void rlPartFlush(void)
{
    static const GLfloat identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    rlNativeStereo ns;
    GLint arrayBuffer = 0, unit = -1, texture = -1, depthMask = -1, cull = 0;
    GLint textureWas = 0, blendSrc = GL_ONE, blendDst = GL_ZERO;
    GLboolean blendWas, cullWas, depthTestWas, depthMaskWas = GL_TRUE, colorMaskWas[4];
    GLint projection = -1, depthTest = -1, depthFunc = -1;
    GLfloat alphaTestNow[2] = { 0.0f, 0.0f };
    GLint depthFuncWas = GL_LESS, viewportWas[4], scissorWas[4], blend = 1, src = GL_ONE, dst = GL_ONE_MINUS_SRC_ALPHA;
    GLboolean scissorTestWas;
    GLfloat lineWidthWas = 1.0f, lineWidth = -1.0f, pointSize = -1.0f;
    GLint clipOn = 0;
    GLfloat clipPlane[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    sdword textureEnabledWas;
    sdword i;
#ifdef HW_ENABLE_XR
    Uint64 start;
#endif

    if (rlpNVertices == 0)
    {
        return;
    }
#if defined(HW_USE_GL4ES)
    gl4es_xrBeforeDraw = NULL;      // (also: nothing here flushes again)
#endif
#ifdef HW_ENABLE_XR
    start = SDL_GetPerformanceCounter();
#endif

    // the GL state the game has now, put back afterwards (all through gl4es)
    blendWas = glIsEnabled(GL_BLEND);
    cullWas = glIsEnabled(GL_CULL_FACE);
    depthTestWas = glIsEnabled(GL_DEPTH_TEST);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMaskWas);
    glGetIntegerv(GL_BLEND_SRC, &blendSrc);
    glGetIntegerv(GL_BLEND_DST, &blendDst);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureWas);
    glGetFloatv(GL_LINE_WIDTH, &lineWidthWas);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFuncWas);
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMaskWas);
    glGetIntegerv(GL_VIEWPORT, viewportWas);
    scissorTestWas = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_SCISSOR_BOX, scissorWas);

    rlNativeBegin();
    // the queue's state, as the old paths had it
    textureEnabledWas = rndTextureEnable(TRUE);
    glDisable(GL_CULL_FACE);
    if (memcmp(rlpColorMask, colorMaskWas, sizeof(colorMaskWas)) != 0)
    {
        glColorMask(rlpColorMask[0], rlpColorMask[1], rlpColorMask[2], rlpColorMask[3]);
    }
    if (memcmp(rlpViewport, viewportWas, sizeof(viewportWas)) != 0)
    {   // (before rlNativeStereoBegin, which reads it)
        glViewport(rlpViewport[0], rlpViewport[1], rlpViewport[2], rlpViewport[3]);
    }
    if (rlpScissorTest != scissorTestWas)
    {
        if (rlpScissorTest) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    }
    if (rlpScissorTest && memcmp(rlpScissor, scissorWas, sizeof(scissorWas)) != 0)
    {
        glScissor(rlpScissor[0], rlpScissor[1], rlpScissor[2], rlpScissor[3]);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    rlN.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
    rlpUpload();
    rlN.UseProgram(rlpProgram);
    rlN.Uniform1f(rlpUTint, rlpTint);

    for (i = 0; i < rlpNRuns; i++)
    {
        const rlpState *s = &rlpRuns[i].state;
        GLfloat alphaTest[2];
        if (s->projection != projection)
        {
            const rlpProjectionPair *pp = &rlpProjections[s->projection];
            if (projection < 0)
            {
                rlStereoRightOverride(pp->hasRight ? pp->right : NULL);
                rlNativeStereoBegin(&ns, identity, pp->left, &rlpStereo);
                rlStereoRightOverride(NULL);
            }
            else
            {   // the same eyes and viewport: only the matrices change (an object's card)
                GLfloat m[2][16];
                memcpy(m[0], pp->left, sizeof(m[0]));
                memcpy(m[1], ns.st.twoEyes && pp->hasRight ? pp->right : pp->left, sizeof(m[1]));
                rlN.UniformMatrix4fv(rlpStereo.mvp, 2, GL_FALSE, m[0]);
            }
            projection = s->projection;
        }
        if (s->depthTest != depthTest)
        {
            depthTest = s->depthTest;
            if (depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
        }
        if (s->depthFunc != depthFunc)
        {
            depthFunc = s->depthFunc;
            glDepthFunc((GLenum)depthFunc);
        }
        if (s->texture != 0)
        {
            if (s->texture != texture)
            {   // through gl4es, which keeps its view of the binding; then realized in the driver
                GLint u;
                texture = s->texture;
                glBindTexture(GL_TEXTURE_2D, (GLuint)texture);
                u = rlNativeTextures();
                if (u != unit)
                {
                    unit = u;
                    rlN.Uniform1i(rlpUTexture, unit);
                }
            }
        }
        if (s->blend == 1)
        {   // 2D: blending off, as the game had it
            if (blend != 0)
            {
                blend = 0;
                glDisable(GL_BLEND);
            }
        }
        else
        {   // the queue's premultiplied blending, or a 2D run's own blend function
            GLint sSrc = s->blend == 2 ? s->blendSrc : GL_ONE, sDst = s->blend == 2 ? s->blendDst : GL_ONE_MINUS_SRC_ALPHA;
            if (blend != 1)
            {
                blend = 1;
                glEnable(GL_BLEND);
            }
            if (sSrc != src || sDst != dst)
            {
                src = sSrc;
                dst = sDst;
                rndBlendFunc((GLenum)src, (GLenum)dst);   // (the UI layer: premultiplied alpha)
            }
        }
        if (s->cull != cull)
        {
            cull = s->cull;
            if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        }
        if (s->depthMask != depthMask)
        {
            depthMask = s->depthMask;
            glDepthMask(depthMask ? GL_TRUE : GL_FALSE);
        }
        if (s->primitive == GL_LINES && s->size != lineWidth)
        {
            lineWidth = s->size;
            glLineWidth(lineWidth);
        }
        if (s->primitive == GL_POINTS && s->size != pointSize)
        {
            pointSize = s->size;
            rlN.Uniform1f(rlpUPointSize, pointSize);
        }
        alphaTest[0] = (GLfloat)s->alphaFunc;
        alphaTest[1] = s->alphaRef;
        if (i == 0 || alphaTest[0] != alphaTestNow[0] || alphaTest[1] != alphaTestNow[1])
        {
            alphaTestNow[0] = alphaTest[0];
            alphaTestNow[1] = alphaTest[1];
            rlN.Uniform2fv(rlpUAlphaTest, 1, alphaTest);
        }
        if (s->clipOn != clipOn)
        {
            clipOn = s->clipOn;
            if (clipOn) rlN.Enable(RLP_CLIP_DISTANCE2); else rlN.Disable(RLP_CLIP_DISTANCE2);
        }
        if (clipOn && memcmp(s->clipPlane, clipPlane, sizeof(clipPlane)) != 0)
        {
            memcpy(clipPlane, s->clipPlane, sizeof(clipPlane));
            rlN.Uniform4fv(rlpUClipPlane, 1, clipPlane);
        }
        rlNativeStereoDrawArrays(&ns, s->primitive, rlpRuns[i].first, rlpRuns[i].count);
    }
    if (clipOn)
    {
        rlN.Disable(RLP_CLIP_DISTANCE2);
    }

    rlNativeStereoEnd(&ns);
    rlN.BindVertexArray(0);
    rlN.BindBuffer(GL_ARRAY_BUFFER, (GLuint)arrayBuffer);
    rlNativeEnd();

    glBindTexture(GL_TEXTURE_2D, (GLuint)textureWas);  // trCurrentHandle stays right
    rndBlendFunc((GLenum)blendSrc, (GLenum)blendDst);
    if (blendWas) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (depthTestWas) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (cullWas) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    glDepthMask(depthMaskWas);
    glDepthFunc((GLenum)depthFuncWas);
    if (memcmp(rlpColorMask, colorMaskWas, sizeof(colorMaskWas)) != 0)
    {
        glColorMask(colorMaskWas[0], colorMaskWas[1], colorMaskWas[2], colorMaskWas[3]);
    }
    if (lineWidth >= 0.0f)
    {
        glLineWidth(lineWidthWas);
    }
    if (memcmp(rlpViewport, viewportWas, sizeof(viewportWas)) != 0)
    {
        glViewport(viewportWas[0], viewportWas[1], viewportWas[2], viewportWas[3]);
    }
    if (rlpScissorTest != scissorTestWas)
    {
        if (scissorTestWas) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    }
    if (rlpScissorTest && memcmp(rlpScissor, scissorWas, sizeof(scissorWas)) != 0)
    {
        glScissor(scissorWas[0], scissorWas[1], scissorWas[2], scissorWas[3]);
    }
    rndTextureEnable(textureEnabledWas);

#ifdef HW_ENABLE_XR
    xrPerfAdd(XRPERF_RL_PART, SDL_GetPerformanceCounter() - start);
    xrPerfCount(XRCOUNT_PART_FLUSHES, 1);
    xrPerfCount(XRCOUNT_PART_DRAWS, rlpNRuns);
#endif
    rlpNVertices = 0;
    rlpNRuns = 0;
    rlpNProjections = 0;
}
