/*=============================================================================
    Name    : render.c
    Purpose : Render module initialization and render a specific scene.

    Created 6/21/1997 by lmoloney
    Copyright Relic Entertainment, Inc.  All rights reserved.
=============================================================================*/

#include "rlayer.h"
#include "rlbg.h"
#include "render.h"
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "AIShip.h"
#include "Animatic.h"
#include "AutoLOD.h"
//#include "bink.h"
#include "BTG.h"
#include "CameraCommand.h"
#include "Clipper.h"
#include "Clouds.h"
#include "Collision.h"
#include "CommandNetwork.h"
#include "Debug.h"
#include "DefenseFighter.h"
#include "Demo.h"
#include "Dock.h"
#include "FastMath.h"
#include "File.h"
#include "font.h"
#include "glinc.h"
#include "Globals.h"
#include "Gun.h"
#include "HS.h"
#include "Key.h"
#include "LagPrint.h"
#include "LaunchMgr.h"
#include "Light.h"
#include "main.h"
#include "mainrgn.h"
#include "Memory.h"
#include "Mesh.h"
#include "mouse.h"
#include "NavLights.h"
#include "Nebulae.h"
#include "NetCheck.h"
#include "NIS.h"
#include "Objectives.h"
#include "PiePlate.h"
#include "prim2d.h"
#include "prim3d.h"
#include "ProfileTimers.h"
#include "ProximitySensor.h"
#include "rglu.h"
#include "rlmesh.h"
#include "rlpart.h"
#include "Region.h"
#include "SalCapCorvette.h"
#include "screenshot.h"
#include "Select.h"
#include "Sensors.h"
#include "Shader.h"
#include "SinglePlayer.h"
#include "SoundEvent.h"
#include "StringsOnly.h"
#include "Subtitle.h"
#include "Switches.h"
#include "Tactical.h"
#include "Task.h"
#include "Teams.h"
#include "texreg.h"
#include "Tracking.h"
#include "Tutor.h"
#include "Tweak.h"
#include "Universe.h"
#include "UnivUpdate.h"
#include "utility.h"
#include "xrcmd.h"
#include "xrctlpage.h"
#ifdef HW_ENABLE_GLES
#include "SDL_syswm.h"
#endif
#ifdef HW_USE_GL4ES
#include <gl4esinit.h>
#endif
#ifdef HW_ENABLE_XR
#include "xr.h"
#include "xrmenu.h"
#include "xrhand.h"
#include "xrradial.h"
#include "xrcheats.h"
#endif

// Window title (Mac/desktop; on Android the app label comes from the manifest).
#define HW_WINDOW_TITLE "Kadesh XR"

#if defined _MSC_VER
	#define isnan(x) _isnan(x)
#endif

#ifdef _WIN32
    #include <windows.h>
#else
    #include <sys/mman.h>
#endif


#define DEBUG_COLLISIONS            0
#define DEBUG_DISPLAY_LOD_SCALE     0
#define DEBUG_FONT_CHECK_SPECIAL    0     // special define for testing extended characters
#define DEBUG_RND_DOCK_LIGHT_TWEAK  0
#define DEBUG_VERBOSE_SHIP_STATS    0
#define DEBUG_VISIBLE_POLYS         0

#define SHOW_TRAIL_STATS      0
#define RND_WILL_PANIC        0
#define USE_RND_HINT          0
#define WILL_TWO_PASS         0
#define DISABLE_RANDOM_STARS  0     // turn off drawing of random stars over background


extern bool32 debugScreenshots;
extern bool32 hyperspaceOverride;

bool8 rndFogOn = FALSE;

#if RND_VISUALIZATION
extern bool32 dockLines;
extern bool32 gunLines;
extern bool8 RENDER_BOXES;
extern bool8 RENDER_LIGHTLINES;
#endif

extern bool8 g_ReplaceHack;
extern bool8 g_WireframeHack;
extern bool8 g_HiddenRemoval;

extern color HorseRaceDropoutColor;

vector g_RndPosition;

bool32 rndTakeScreenshot = FALSE;

extern bool32 enableMSAA;

/*=============================================================================
    Private Types:
=============================================================================*/

/*=============================================================================
    Data:
=============================================================================*/
//this function pointer is what to call to render the main view
renderfunction rndMainViewRender = rndMainViewRenderFunction;
sdword rndPassIndex = 0;
sdword rndPassCount = 1;
sdword rndEyeIndex = -1;
sdword rndFirstFullPass = 0;
bool32 rndUiLayerPass = FALSE;
bool32 rndUiPremultiplied = FALSE;
static bool32 rndFlushingFrame = FALSE;  // rndFlush called by rndRenderTask at the end of a frame

#if USE_RND_HINT
static sdword rndHint = 0;
#endif

SDL_Window *sdlwindow=NULL;
SDL_GLContext glcontext;
#ifdef HW_ENABLE_GLES
static EGLDisplay *egl_display = EGL_NO_DISPLAY;
static EGLSurface egl_surface = EGL_NO_SURFACE;
static EGLContext egl_context = EGL_NO_CONTEXT;
static EGLConfig egl_config;
#else

#if !defined(__EMSCRIPTEN__) && !defined(HW_USE_GL4ES)
PFNGLBINDBUFFERPROC glBindBuffer = 0;
PFNGLDELETEBUFFERSPROC glDeleteBuffers = 0;
PFNGLGENBUFFERSPROC glGenBuffers = 0;
PFNGLBUFFERDATAPROC glBufferData = 0;
PFNGLBUFFERSUBDATAPROC glBufferSubData = 0;
PFNGLTEXSTORAGE2DPROC glTexStorage2D = 0;
PFNGLGENERATEMIPMAPPROC glGenerateMipmap = 0;
#endif
#endif

static char const* gl_extensions = 0;

static bool32 useVBO = FALSE;
static GLuint vboStars;

/* Should remove this stuff after cleaning up rgl functions. */
/*
HGLRC hGLRenderContext;
HDC hGLDeviceContext;
HWND hGLWindow;
*/
udword hGLRenderContext;
udword hGLDeviceContext;
udword hGLWindow;

udword meshRenders;

real32 rndAspectRatio;                                      //aspect ratio of rendering context

static sdword rndFillCounter = 0;
static color rndFillColour = 0;

GLfloat rndClearColor[4];

//callback functions optionally called during rendering a mission sphere
rendercallback rndPreObjectCallback = NULL, rndPostObjectCallback = NULL;

udword rndTextureEnviron = RTE_Modulate;

bool32 rndAdditiveBlending   = FALSE;
bool32 rndLightingEnabled    = TRUE;
bool32 rndNormalization      = FALSE;
bool32 rndScissorEnabled     = FALSE;
bool32 rndTextureEnabled     = FALSE;

//data for billboard geometry
hmatrix rndCameraMatrix;

/*-----------------------------------------------------------------------------
    Name        : rndViewEyePosition
    Description : The world position the view being drawn is seen from: in a stereo eye
                  pass the eye (from rndCameraMatrix, which holds the eye's view), else the
                  main camera's eye. For things built to face the viewer (pseudo-billboard
                  mesh particles, trail ribbons, lightning, nebula tendrils): in the headset
                  the eye is the game camera moved by the head's offset, and turning toward
                  the game camera leaves them at an angle to the real eye.
    Outputs     : out - the position
----------------------------------------------------------------------------*/
void rndViewEyePosition(vector *out)
{
    if (rndEyeIndex >= 0)
    {   // inverse of the rigid world -> eye matrix: -R^T t
        const real32 *m = (const real32 *)&rndCameraMatrix;
        out->x = -(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]);
        out->y = -(m[4] * m[12] + m[5] * m[13] + m[6] * m[14]);
        out->z = -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14]);
        return;
    }
    *out = mrCamera->eyeposition;
}

/*-----------------------------------------------------------------------------
    Name        : rndViewEyeBackward
    Description : The backward direction (unit, world) of the view being drawn: in a stereo
                  eye pass the eye's (the head can look anywhere), else the main camera's
                  (eye position minus look-at point, not normalized).
    Outputs     : out - the direction
----------------------------------------------------------------------------*/
void rndViewEyeBackward(vector *out)
{
    if (rndEyeIndex >= 0)
    {   // the eye's +z axis in world space: third row of the world -> eye rotation
        const real32 *m = (const real32 *)&rndCameraMatrix;
        out->x = m[2];
        out->y = m[6];
        out->z = m[10];
        return;
    }
    vecSub(*out, mrCamera->eyeposition, mrCamera->lookatpoint);
}
hmatrix rndProjectionMatrix;
hvector rndBillboardCentre;
#if RND_ERROR_CHECKING
sdword rndBillboardEnabled = FALSE;
#endif


typedef struct c4ub_v3f_s
{
    ubyte  c[4];
    real32 v[3];
} c4ub_v3f;
c4ub_v3f* stararray = NULL;

//asteroid0 stuff
typedef struct asteroid0data
{
    color c;
    vector* position;
} asteroid0data;

#define ASTEROID0DATA_SIZE 80
asteroid0data asteroid0Data[ASTEROID0DATA_SIZE];


//frame counter
udword rndFrameCount;

//frame rate data and definitions
#if RND_FRAME_RATE
#define RND_FrameRatePeriod         2.0f
#define RND_FrameRateSeconds        2.0f
#define RND_FrameRateMaxRate        10
#define RND_FrameRateStack          1024
#define RND_FrameRateKey            NUMPAD7
udword rndFrameRateStart;
udword rndFrameRate;
udword rndFrameCountMax, rndFrameCountMin;
udword rndPrintCount;
sdword rndDisplayFrameRate = 0;
taskhandle rndFrameRateTaskHandle;
extern regionhandle ghMainRegion;
#endif //RND_FRAME_RATE
#if defined(COLLISION_CHECK_STATS) || defined(PROFILE_TIMERS)
sdword rndDisplayCollStats = 0;
#define RND_CollStatsKey            NUMPADSLASH
#endif

//polygon statistics measurements
#if RND_POLY_STATS
#define RND_PolyStatsPeriod         2.0f
#define RND_PolyStatsSeconds        2.0f
#define RND_PolyStatsStack          1024
#define RND_PolyStatsKey            NUMPAD8
sdword rndDisplayPolyStats = 0;
sdword rndNumberPolys;
sdword rndNumberTextured;
sdword rndNumberSmoothed;
sdword rndNumberDots;
sdword rndNumberLines;
taskhandle rndPolyStatsTaskHandle;
char rndPolyStatsString[256];
color rndPolyStatsColor = colReddish;
sdword rndPolyStatFrameCounter = 0;
#endif //RND_POLY_STATS

#if RND_XYZ
#define RND_XYZKey                  NUMPAD9
bool32 rndXYZPrint = FALSE;
#endif

//scaling minimum cap crap
char rndCapScaleCapStatsString[256];
#if RND_SCALECAP_TWEAK
#define scaleCapSlopeDelta  0.000001f                       //adjust the scaling cap
static sdword RND_CAPSCALECAP_STATS = 0;
static char scaleCapString[256] = "";
#endif //RND_SCALECAP_TWEAK

#define RND_FOV_TWEAK 0

real32 btgFieldOfView = 50.0f;

#if RND_FOV_TWEAK
#define btgFieldOfViewDelta 1.0f
static char fovString[256] = "";
#endif

#if DEBUG_VERBOSE_SHIP_STATS
static sdword shipsAtLOD[5];
static sdword polysAtLOD[5];
#endif

//data for debugging the GL state by dumping it's contents
#if RND_GL_STATE_DEBUG
typedef struct
{
    char *name;
    GLenum enumeration;
    bool32 bDefault;
}
enumentry;
#define enumEntry(string, n)            {string, n, FALSE}
#define enumDefaultEntry(string, n)     {string, n, TRUE}
#define enumEnd                         {NULL, 0, FALSE}
#define enumError                       {"ERROR", 0xffffff8, TRUE}
enumentry rndBoolEnums[] =
{
    enumEntry("GL_TRUE", GL_TRUE),
    enumDefaultEntry("GL_FALSE", GL_FALSE),
    enumEnd
};
enumentry rndAlphaTestFuncEnum[] =
{
    enumEntry("GL_NEVER", GL_NEVER),
    enumEntry("GL_LESS", GL_LESS),
    enumEntry("GL_EQUAL", GL_EQUAL),
    enumEntry("GL_LEQUAL", GL_LEQUAL),
    enumEntry("GL_GREATER", GL_GREATER),
    enumEntry("GL_NOTEQUAL", GL_NOTEQUAL),
    enumEntry("GL_GEQUAL", GL_GEQUAL),
    enumEntry("GL_ALWAYS", GL_ALWAYS),
    enumError,
    enumEnd
};
enumentry rndBlendFuncEnums[] =
{
    enumEntry("GL_ZERO", GL_ZERO),
    enumEntry("GL_ONE", GL_ONE),
    enumEntry("GL_DST_COLOR", GL_DST_COLOR),
    enumEntry("GL_ONE_MINUS_DST_COLOR", GL_ONE_MINUS_DST_COLOR),
    enumEntry("GL_SRC_ALPHA", GL_SRC_ALPHA),
    enumEntry("GL_ONE_MINUS_SRC_ALPHA", GL_ONE_MINUS_SRC_ALPHA),
    enumEntry("GL_DST_ALPHA", GL_DST_ALPHA),
    enumEntry("GL_ONE_MINUS_DST_ALPHA", GL_ONE_MINUS_DST_ALPHA),
    enumEntry("GL_SRC_ALPHA_SATURATE", GL_SRC_ALPHA_SATURATE),
    enumError,
    enumEnd
};
enumentry rndFaceEnums[] =
{
    enumEntry("GL_FRONT", GL_FRONT),
    enumEntry("GL_BACK", GL_BACK),
    enumEntry("GL_FRONT_AND_BACK", GL_FRONT_AND_BACK),
    enumError,
    enumEnd
};
enumentry rndMatrixEnums[] =
{
    enumEntry("GL_MODELVIEW", GL_MODELVIEW),
    enumEntry("GL_PROJECTION", GL_PROJECTION),
    enumEntry("GL_TEXTURE", GL_TEXTURE),
    enumError,
    enumEnd
};
enumentry rndHintEnums[] =
{
    enumEntry("GL_FASTEST", GL_FASTEST),
    enumEntry("GL_NICEST", GL_NICEST),
    enumEntry("GL_DONT_CARE", GL_DONT_CARE),
    enumError,
    enumEnd
};
enumentry rndShadeModelEnums[] =
{
    enumEntry("GL_FLAT", GL_FLAT),
    enumEntry("GL_SMOOTH", GL_SMOOTH),
    enumError,
    enumEnd
};

enumentry rndTextureEnvEnums[] =
{
    enumEntry("GL_MODULATE", GL_MODULATE),
    enumEntry("GL_DECAL", GL_DECAL),
    enumEntry("GL_BLEND", GL_BLEND),
    enumEntry("GL_REPLACE", GL_REPLACE),
    enumError,
    enumEnd
};

typedef struct
{
    char *heading;
    GLenum enumeration;
    sdword type;
    sdword nValues;
    enumentry *enumTable;
}
glstateentry;

#define stateEntry(string, enumb, type, nValues, table)  {string, enumb, type, nValues, table}
#define G_Bool                  0
#define G_GetBool               1
#define G_Integer               2
#define G_Float                 3
#define G_FloatByte             4
#define G_IntFunc               5

//definitions for special-case functions
#define G_TextureEnv            0

glstateentry rndStateSaveTable[] =
{
    stateEntry("GL_ALPHA_TEST", GL_ALPHA_TEST,                                  G_Bool, 1, rndBoolEnums),
    stateEntry("GL_BLEND", GL_BLEND,                                            G_Bool, 1, rndBoolEnums),
    stateEntry("GL_CULL_FACE", GL_CULL_FACE,                                    G_Bool, 1, rndBoolEnums),
    stateEntry("GL_DEPTH_TEST", GL_DEPTH_TEST,                                  G_Bool, 1, rndBoolEnums),
    stateEntry("GL_FOG", GL_FOG,                                                G_Bool, 1, rndBoolEnums),
    stateEntry("GL_LIGHT0", GL_LIGHT0,                                          G_Bool, 1, rndBoolEnums),
    stateEntry("GL_LIGHT1", GL_LIGHT1,                                          G_Bool, 1, rndBoolEnums),
    stateEntry("GL_LIGHTING", GL_LIGHTING,                                      G_Bool, 1, rndBoolEnums),
    stateEntry("GL_LINE_SMOOTH", GL_LINE_SMOOTH,                                G_Bool, 1, rndBoolEnums),
    stateEntry("GL_LINE_STIPPLE", GL_LINE_STIPPLE,                              G_Bool, 1, rndBoolEnums),
    stateEntry("GL_NORMALIZE", GL_NORMALIZE,                                    G_Bool, 1, rndBoolEnums),
    stateEntry("GL_POINT_SMOOTH", GL_POINT_SMOOTH,                              G_Bool, 1, rndBoolEnums),
    stateEntry("GL_POLYGON_SMOOTH", GL_POLYGON_SMOOTH,                          G_Bool, 1, rndBoolEnums),
    stateEntry("GL_POLYGON_STIPPLE", GL_POLYGON_STIPPLE,                        G_Bool, 1, rndBoolEnums),
    stateEntry("GL_SCISSOR_TEST", GL_SCISSOR_TEST,                              G_Bool, 1, rndBoolEnums),
    stateEntry("GL_TEXTURE_2D", GL_TEXTURE_2D,                                  G_Bool, 1, rndBoolEnums),

    //stateEntry("GL_TEXTURE_ENV", G_TextureEnv,                                  G_IntFunc,   1, rndTextureEnvEnums),
    //stateEntry("GL_TEXTURE_2D_BINDING", GL_TEXTURE_2D_BINDING,                  G_Integer,   1, NULL),
    stateEntry("GL_ALPHA_TEST_FUNC", GL_ALPHA_TEST_FUNC,                        G_Integer,   1, rndAlphaTestFuncEnum),
    stateEntry("GL_ALPHA_TEST_REF", GL_ALPHA_TEST_REF,                          G_Float,     1, NULL),
    stateEntry("GL_BLEND_DST", GL_BLEND_DST,                                    G_Integer,   1, rndBlendFuncEnums),
    stateEntry("GL_BLEND_SRC", GL_BLEND_SRC,                                    G_Integer,   1, rndBlendFuncEnums),
    stateEntry("GL_BLUE_BIAS", GL_BLUE_BIAS,                                    G_FloatByte, 1, NULL),
    stateEntry("GL_COLOR_CLEAR_VALUE", GL_COLOR_CLEAR_VALUE,                    G_Float,     4, NULL),
    stateEntry("GL_COLOR_MATERIAL_FACE", GL_COLOR_MATERIAL_FACE,                G_Integer,   1, rndFaceEnums),
    stateEntry("GL_CULL_FACE_MODE", GL_CULL_FACE_MODE,                          G_Integer,   1, rndFaceEnums),
    stateEntry("GL_CURRENT_COLOR", GL_CURRENT_COLOR,                            G_FloatByte, 4, NULL),
    stateEntry("GL_CURRENT_RASTER_COLOR", GL_CURRENT_RASTER_COLOR,              G_FloatByte, 4, NULL),
    stateEntry("GL_CURRENT_RASTER_POSITION", GL_CURRENT_RASTER_POSITION,        G_Float,     4, NULL),
    stateEntry("GL_CURRENT_TEXTURE_COORDS", GL_CURRENT_TEXTURE_COORDS,          G_Float,     4, NULL),
    stateEntry("GL_DEPTH_BITS", GL_DEPTH_BITS,                                  G_Integer,   1, NULL),
    stateEntry("GL_DEPTH_WRITEMASK", GL_DEPTH_WRITEMASK,                        G_GetBool,   1, rndBoolEnums),
    stateEntry("GL_FOG_COLOR", GL_FOG_COLOR,                                    G_FloatByte, 4, NULL),
    stateEntry("GL_FOG_DENSITY", GL_FOG_DENSITY,                                G_Float,     1, NULL),
    stateEntry("GL_GREEN_BIAS", GL_GREEN_BIAS,                                  G_FloatByte, 1, NULL),
    stateEntry("GL_LIGHT_MODEL_AMBIENT", GL_LIGHT_MODEL_AMBIENT,                G_FloatByte, 4, NULL),
    stateEntry("GL_LIGHT_MODEL_TWO_SIDE", GL_LIGHT_MODEL_TWO_SIDE,              G_GetBool,   1, rndBoolEnums),
    stateEntry("GL_LINE_WIDTH", GL_LINE_WIDTH,                                  G_Float,     1, NULL),
    stateEntry("GL_LINE_WIDTH_GRANULARITY", GL_LINE_WIDTH_GRANULARITY,          G_Float,     1, NULL),
    stateEntry("GL_MATRIX_MODE", GL_MATRIX_MODE,                                G_Integer,   1, rndMatrixEnums),
    stateEntry("GL_MAX_TEXTURE_SIZE", GL_MAX_TEXTURE_SIZE,                      G_Integer,   1, NULL),
    stateEntry("GL_MAX_VIEWPORT_DIMS", GL_MAX_VIEWPORT_DIMS,                    G_Integer,   2, NULL),
    stateEntry("GL_MODELVIEW_MATRIX", GL_MODELVIEW_MATRIX,                      G_Float,     16, NULL),
    stateEntry("GL_PERSPECTIVE_CORRECTION_HINT", GL_PERSPECTIVE_CORRECTION_HINT,G_Integer,   1, rndHintEnums),
    stateEntry("GL_POINT_SIZE", GL_POINT_SIZE,                                  G_Float,     1, NULL),
    stateEntry("GL_POINT_SIZE_GRANULARITY", GL_POINT_SIZE_GRANULARITY,          G_Float,     1, NULL),
    stateEntry("GL_POLYGON_MODE", GL_POLYGON_MODE,                              G_Integer,   1, rndFaceEnums),
    stateEntry("GL_PROJECTION_MATRIX", GL_PROJECTION_MATRIX,                    G_Float,     16, NULL),
    stateEntry("GL_RED_BIAS", GL_RED_BIAS,                                      G_FloatByte, 1, NULL),
    stateEntry("GL_SCISSOR_BOX", GL_SCISSOR_BOX,                                G_Integer,   4, NULL),
    stateEntry("GL_SHADE_MODEL", GL_SHADE_MODEL,                                G_Integer,   1, rndShadeModelEnums),
    stateEntry("GL_SUBPIXEL_BITS", GL_SUBPIXEL_BITS,                            G_Integer,   1, NULL),
    stateEntry("GL_VIEWPORT", GL_VIEWPORT,                                      G_Integer,   1, NULL),
    {NULL, 0, 0, 0, NULL}
};
bool32 rndGLStateSaving = FALSE;
char rndGLStateLogFileName[128];
sdword rndGLStateLogIndex = 0;
#endif //RND_GL_STATE_DEBUG

/*=============================================================================
    Functions:
=============================================================================*/
#if RND_GL_STATE_DEBUG

/*-----------------------------------------------------------------------------
    Name        : rndIntToString
    Description : Convert a GL enumeration to a string
    Inputs      : enumb - enumeration to convert
                  table - table of enumerations/strings
    Outputs     :
    Return      : name of enumeration
----------------------------------------------------------------------------*/
char *rndIntToString(GLenum enumb, enumentry *table)
{
    sdword index;

    for (index = 0; table[index].name != NULL; index++)
    {
        if (enumb == table[index].enumeration || table[index].bDefault)
        {
            return(table[index].name);
        }
    }
    dbgAssertOrIgnore(FALSE);
    return NULL;
}

/*-----------------------------------------------------------------------------
    Name        : rndGLStateLog
    Description : Log the state of the GL machine.
    Inputs      : location - user-specified name for where this function is called from
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
#define MAX_FLOATS          16
#define MAX_INTS            4
#define MAX_BOOLS           1
void rndGLStateLogFunction(char *location)
{
    sdword index, j;
    GLfloat floats[MAX_FLOATS];
    GLint ints[MAX_INTS];
    GLboolean bools[MAX_BOOLS];
    char totalString[256];
    char valueString[128];
    char *fileNameFull;
    FILE *f;

    fileNameFull = filePathPrepend(rndGLStateLogFileName, FF_UserSettingsPath);

    if (!fileMakeDestinationDirectory(fileNameFull))
    {
        dbgMessagef(
            "\nError creating directory for '%s' for GL state logging.",
            rndGLStateLogFileName);

        return;
    }

    f = fopen(fileNameFull, "at");
    if (f == NULL)
    {
        dbgMessagef("Error opening '%s' for GL state logging.", rndGLStateLogFileName);
        return;
    }

#if RND_GL_STATE_WINDOW
    dbgMessagef("******************** %s", location);
#endif
    fprintf(f, "******************** %s\n", location);
    for (index = 0; rndStateSaveTable[index].heading != NULL; index++)
    {
        sprintf(totalString, "%32s:", rndStateSaveTable[index].heading);
        switch (rndStateSaveTable[index].type)
        {
            case G_Bool:
                bools[0] = glIsEnabled(rndStateSaveTable[index].enumeration);
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    if (rndStateSaveTable[index].enumTable != NULL)
                    {
                        sprintf(valueString, "%s", rndIntToString(bools[j], rndStateSaveTable[index].enumTable));
                    }
                    else
                    {
                        sprintf(valueString, "%d", bools[j]);
                    }
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            case G_GetBool:
                glGetBooleanv(rndStateSaveTable[index].enumeration, bools);
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    if (rndStateSaveTable[index].enumTable != NULL)
                    {
                        sprintf(valueString, "%s", rndIntToString(bools[j], rndStateSaveTable[index].enumTable));
                    }
                    else
                    {
                        sprintf(valueString, "%d", bools[j]);
                    }
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            case G_Integer:
                glGetIntegerv(rndStateSaveTable[index].enumeration, ints);
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    if (rndStateSaveTable[index].enumTable != NULL)
                    {
                        sprintf(valueString, "%s", rndIntToString(ints[j], rndStateSaveTable[index].enumTable));
                    }
                    else
                    {
                        sprintf(valueString, "%d", ints[j]);
                    }
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            case G_Float:
                glGetFloatv(rndStateSaveTable[index].enumeration, floats);
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    sprintf(valueString, "%.2f", floats[j]);
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            case G_FloatByte:
                glGetFloatv(rndStateSaveTable[index].enumeration, floats);
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    sprintf(valueString, "%d", colRealToUbyte(floats[j]));
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            case G_IntFunc:
                switch (rndStateSaveTable[index].enumeration)
                {
                    case G_TextureEnv:
//                        glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, ints);
                        break;
                    default:
                        dbgAssertOrIgnore(FALSE);
                }
                for (j = 0; j < rndStateSaveTable[index].nValues; j++)
                {
                    if (rndStateSaveTable[index].enumTable != NULL)
                    {
                        sprintf(valueString, "%s", rndIntToString(ints[j], rndStateSaveTable[index].enumTable));
                    }
                    else
                    {
                        sprintf(valueString, "%d", ints[j]);
                    }
                    strcat(totalString, valueString);
                    if (j + 1 < rndStateSaveTable[index].nValues)
                    {
                        strcat(totalString, ", ");
                    }
                }
                break;
            default:
                dbgAssertOrIgnore(FALSE);
        }
#if RND_GL_STATE_WINDOW
        dbgMessagef("%s", totalString);
#endif
        fprintf(f, "%s\n", totalString);
    }
    fclose(f);
}

#endif //RND_GL_STATE_DEBUG
#if RND_FRAME_RATE
/*-----------------------------------------------------------------------------
    Name        : rndFrameRateTaskFunction
    Description : Task function for the frame rate
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
DEFINE_TASK(rndFrameRateTaskFunction)
{
    taskBegin;

    rndFrameRateStart = rndFrameRate = rndPrintCount = 0;   //it counters
    rndFrameCountMax = 0;                                   //set min/max counters
    rndFrameCountMin = SDWORD_Max;                          //to rediculous values

    taskYield(0);

    while (1)
    {
        rndFrameRate = rndFrameCount - rndFrameRateStart;   //number of frames since last printed
        rndFrameRateStart = rndFrameCount;                  //reset start frame
        rndFrameCountMax = max(rndFrameCountMax, rndFrameRate);//update min/max
        rndFrameCountMin = min(rndFrameCountMin, rndFrameRate);

        if (rndDisplayFrameRate)
        {                                                   //display frame rate
            dbgMessagef("Frame rate: %.2f <= %.2f <= %.2f",
                       (real32)(rndFrameCountMin) / RND_FrameRateSeconds,
                       (real32)(rndFrameRate) / RND_FrameRateSeconds,
                       (real32)(rndFrameCountMax) / RND_FrameRateSeconds);
        }
        rndPrintCount++;
        if (rndPrintCount >= RND_FrameRateMaxRate)
        {                                                   //if time to reset min/max
            rndPrintCount = 0;
            rndFrameCountMax = 0;                           //set min/max counters
            rndFrameCountMin = SDWORD_Max;                  //to rediculous values
        }
        taskYield(0);
    }
    taskEnd;
}

//toggle frame rate on/off
sdword rndFrameRateToggle(regionhandle region, sdword ID, udword event, udword data)
{
    rndDisplayFrameRate ^= TRUE;
    dbgMessagef("Frame rate printing %s", rndDisplayFrameRate ? "ON" : "OFF");
    return(0);
}

#endif //RND_FRAME_RATE

#if defined(COLLISION_CHECK_STATS) || defined(PROFILE_TIMERS)
udword rndCollStatsToggle(regionhandle region, sdword ID, udword event, udword data)
{
    rndDisplayCollStats ^= TRUE;
    dbgMessagef("Collision stats printing %s", rndDisplayCollStats ? "ON" : "OFF");
    return(0);
}
#endif //COLLISION_CHECK_STATS

#if RND_POLY_STATS
DEFINE_TASK(rndPolyStatsTaskFunction)
{
    taskBegin;

    rndNumberPolys    = 0;
    rndNumberTextured = 0;
    rndNumberSmoothed = 0;
    rndNumberDots     = 0;
    rndNumberLines    = 0;

    taskYield(0);

    while (1)
    {
        if (rndDisplayPolyStats && (rndPolyStatFrameCounter != 0 && rndNumberPolys != 0))
        {                                                   //display frame rate
            sprintf(rndPolyStatsString, "\n%d, (%.2f, %.2f), %d, %d",
                    rndNumberPolys / rndPolyStatFrameCounter,
                    100.0f * rndNumberTextured / rndNumberPolys,
                    100.0f * rndNumberSmoothed / rndNumberPolys, 10, 11);
            //print the poly count of the current LOD
            if (selSelected.numShips == 1)
            {
                static char polyCountString[256];
                static Ship *ship;
                static lod *lodInfo;
                static sdword index, polyCount, vertexCount, lodIndex;
                static meshdata *mesh;

                ship = selSelected.ShipPtr[0];
                if (lodTuningMode)
                {
                    lodIndex = rndLOD;
                }
                else
                {
                    lodIndex = ship->obj.currentLOD;
                }
                if (lodIndex < ship->staticinfo->common.LOD->nLevels)
                {
                    lodInfo = &ship->staticinfo->common.LOD->level[lodIndex];
                    if ((lodInfo->flags & LM_LODType) == LT_Mesh)
                    {                                       //if it's a mesh type lod
                        mesh = (meshdata *)lodInfo->pData;  //get the mesh pointer
                        for (index = vertexCount = polyCount = 0; index < mesh->nPolygonObjects; index++)
                        {                                   //count vertices and polygons
                            polyCount += mesh->object[index].nPolygons;
                            vertexCount += mesh->object[index].nVertices;
                        }
                        sprintf(polyCountString, ", %d, %d, %d", lodIndex, vertexCount, polyCount);
                        strcat(rndPolyStatsString, polyCountString);
                    }
                }
            }
            dbgMessage(rndPolyStatsString);
#if MESH_MATERIAL_STATS
            sprintf(meshMaterialStatsString, "\n%.2f / %.2f / %.2f",
                    (real32)meshMaterialChanges / (real32)rndPolyStatFrameCounter,
                    (real32)meshTotalMaterials / (real32)rndPolyStatFrameCounter,
                    (real32)meshMaterialChanges / (real32)meshTotalMaterials);
            dbgMessage(meshMaterialStatsString);
#endif //MESH_MATERIAL_STATS
        }
        rndPrintCount++;
        rndPolyStatsColor = colReddish;
        rndNumberPolys    = 0;
        rndNumberTextured = 0;
        rndNumberSmoothed = 0;
        rndNumberDots     = 0;
        rndNumberLines    = 0;
        rndPolyStatFrameCounter = 0;
#if MESH_MATERIAL_STATS
        meshMaterialChanges = 0;
        meshTotalMaterials = 0;
#endif //MESH_MATERIAL_STATS
        taskYield(0);
    }
    taskEnd;
}

//toggle frame rate on/off
sdword rndPolyStatsToggle(regionhandle region, sdword ID, udword event, udword data)
{
    rndDisplayPolyStats ^= TRUE;
    dbgMessagef("Frame rate printing %s", rndDisplayPolyStats ? "ON" : "OFF");
    if (rndDisplayPolyStats)
    {
        strcpy(rndPolyStatsString, "\nnPolys (%textured, %smoothed), nDots, nLines, shipLod, nVertices, nPolys");
        dbgMessage(rndPolyStatsString);
        rndPolyStatsColor = colWhite;
#if MESH_MATERIAL_STATS
        strcpy(meshMaterialStatsString, "\nnMaterialChanges / nMaterials / factor");
        dbgMessage(meshMaterialStatsString);
#endif //MESH_MATERIAL_STATS
    }
    return(0);
}

#endif //RND_POLY_STATS

static real32 scalar;
void rndCapScaleCapStatsTaskFunction(void)
{
    if (selSelected.numShips == 1)
    {
        Ship* ship = selSelected.ShipPtr[0];

        if (ship->trail[0] == NULL)
        {
            scalar = 0.0f;
        }
        else
        {
            scalar = ship->trail[0]->scalecap;
            if (scalar == -1.0f)
            {
                scalar = 0.0f;
            }
        }
    }
    else
    {
        scalar = 0.0f;
    }

    sprintf(rndCapScaleCapStatsString, "\n trailScaleCap %f", scalar);
}

/*bool32 setupPixelFormat(HDC hDC)*/
bool32 setupPixelFormat()
{
	Uint32 flags;
	static Uint32 lastWidth  = 0;
	static Uint32 lastHeight = 0;
	static Uint32 lastDepth  = 0;
	static bool32   lastFull   = FALSE;
	int MSAA = 0;
#ifdef HW_ENABLE_GLES
    SDL_SysWMinfo info;
    EGLint num_config = 1;
    EGLint attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };
    EGLContext new_context = EGL_NO_CONTEXT;
    EGLSurface new_surface = EGL_NO_SURFACE;
#endif

    // don't bother doing anything if nothing's actually changed
	if(lastWidth  == MAIN_WindowWidth
    && lastHeight == MAIN_WindowHeight
    && lastDepth  == MAIN_WindowDepth
    && lastFull   == fullScreen)
    {
		return TRUE;
    }

	/* SDL video initialized? */
	flags = SDL_WasInit(SDL_INIT_EVERYTHING);
	if (!flags)
	{
		if (SDL_Init(SDL_INIT_VIDEO) == -1)
			return FALSE;
	}
	else if (!(flags & SDL_INIT_VIDEO))
	{
		if (SDL_InitSubSystem(SDL_INIT_VIDEO) == -1)
			return FALSE;
	}

    /* Create OpenGL window. */
    flags = SDL_WINDOW_OPENGL;

#ifdef _WIN32
    HRESULT hr = SetProcessDPIAware();
#endif

#ifndef HW_ENABLE_GLES
    /* Set attributes. */
    SDL_GL_SetAttribute(SDL_GL_BUFFER_SIZE,  MAIN_WindowDepth);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,   24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#endif

#ifndef __EMSCRIPTEN__
    if (/* main */ fullScreen)
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#else
    flags |= SDL_WINDOW_RESIZABLE;
#endif

#if defined(HW_ENABLE_GLES) && defined(__ANDROID__)
    // The renderer is fixed-function, so it needs an ES 1.x context; SDL owns EGL on Android.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    if (!(sdlwindow=SDL_CreateWindow(HW_WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        MAIN_WindowWidth, MAIN_WindowHeight, flags)))
        return FALSE;

    if(!(glcontext = SDL_GL_CreateContext(sdlwindow)))
        return FALSE;
#elif defined(HW_ENABLE_GLES)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    if (!(sdlwindow=SDL_CreateWindow(HW_WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        MAIN_WindowWidth, MAIN_WindowHeight, flags)))
        return FALSE;

    if(!(glcontext = SDL_GL_CreateContext(sdlwindow)))
        return FALSE;

    SDL_VERSION(&info.version);
    if (SDL_GetWMInfo(&info) != 1) {
        fprintf(stderr, "EGL cannot use this SDL version\n");
        return FALSE;
    }

    egl_display = eglGetDisplay((EGLNativeDisplayType)info.info.x11.gfxdisplay);
    if (egl_display == EGL_NO_DISPLAY) {
        fprintf(stderr, "EGL found no available displays\n");
        return FALSE;
    }

    if (!eglInitialize(egl_display, NULL, NULL)) {
        fprintf(stderr, "EGL failed to initialize: code 0x%x\n", eglGetError());
        return FALSE;
    }

    if (!eglChooseConfig(egl_display, attribs, &egl_config, 1, &num_config) || num_config < 1) {
        fprintf(stderr, "EGL failed to find any valid config with required attributes: code 0x%x\n", eglGetError());
        return FALSE;
    }

    new_context = eglCreateContext(egl_display, egl_config, EGL_NO_CONTEXT, NULL);
    if (new_context == EGL_NO_CONTEXT) {
        fprintf(stderr, "EGL failed to create context: code 0x%x\n", eglGetError());
        return FALSE;
    }
    
    new_surface = eglCreateWindowSurface(egl_display, egl_config, (EGLNativeWindowType)info.info.x11.window, NULL);
    if (new_surface == EGL_NO_SURFACE) {
        fprintf(stderr, "EGL failed to create a window surface: 0x%x\n", eglGetError());
        return FALSE;
    }

    if (!eglMakeCurrent(egl_display, new_surface, new_surface, new_context)) {
        fprintf(stderr, "EGL failed to change current surface: 0x%x\n", eglGetError());
        return FALSE;
    }

    if (egl_context != EGL_NO_CONTEXT) {
        eglMakeCurrent(egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(egl_display, egl_context);
        eglDestroySurface(egl_display, egl_surface);
    }
    egl_context = new_context;
    egl_surface = new_surface;
#elif defined(HW_USE_GL4ES)
    // gl4es translates to GLES 2 calls; ask for ES 3.0 (a superset), which is what OpenXR will need.
    SDL_GL_SetAttribute(SDL_GL_BUFFER_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);  // the stereo UI layer is transparent where nothing is drawn
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    {
        // Built with NO_INIT_CONSTRUCTOR. Initialize before SDL creates its context: gl4es probes
        // the hardware with its own pbuffer context and leaves *no* context current afterwards,
        // so initializing later unbinds SDL's context and every shader it compiles fails.
        static bool32 gl4esReady = FALSE;
        if (!gl4esReady)
        {
            initialize_gl4es();
            gl4esReady = TRUE;
        }
    }
    if (!(sdlwindow=SDL_CreateWindow(HW_WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        MAIN_WindowWidth, MAIN_WindowHeight, flags)))
        return FALSE;

    if(!(glcontext = SDL_GL_CreateContext(sdlwindow)))
        return FALSE;
    {
        // Desktop GL starts with viewport and scissor box = window size. gl4es didn't create the
        // context, so it reports 0x0 until they're set, and code that saves/restores the viewport
        // (ShipView.c in the build manager) then leaves everything after it drawn into a 0x0 viewport.
        int w = 0, h = 0;
        SDL_GL_GetDrawableSize(sdlwindow, &w, &h);
        glViewport(0, 0, w, h);
        glScissor(0, 0, w, h);
    }
#ifdef HW_ENABLE_XR
    xrStartup();    // on failure the game just keeps presenting to its window
#endif
#else
	if (enableMSAA) {
        MSAA = 8;
	    SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, 1 );
	    SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, MSAA );
	}

	while (!(sdlwindow=SDL_CreateWindow(HW_WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
		MAIN_WindowWidth, MAIN_WindowHeight, flags)))
	{
        if (MSAA < 2)
        {
            SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, 0 );
            SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, 0 );

            if (!(sdlwindow=SDL_CreateWindow(HW_WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                MAIN_WindowWidth, MAIN_WindowHeight, flags)))
            {
            fprintf (stderr, "Couldn't set video mode: %s\n", SDL_GetError ());
            //exit (1);
                    return FALSE;
            }
        }

	    fprintf (stderr, "Couldn't set %dx MSAA video mode: %s\n", MSAA, SDL_GetError ());

        MSAA /= 2;
        
        SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, 1 );
        SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, MSAA );
	}

    if(!(glcontext = SDL_GL_CreateContext(sdlwindow)))
        return FALSE;
#endif

    SDL_GL_SetSwapInterval(1);

    SDL_GL_MakeCurrent(sdlwindow, glcontext);

	SDL_ShowCursor(SDL_DISABLE);

    // query actual resolution we render into (e.g. in fullscreen desktop mode it may be different from requested)
    SDL_GL_GetDrawableSize(sdlwindow, &MAIN_WindowWidthActual, &MAIN_WindowHeightActual);
    printf("UI resolution: %dx%d\n", MAIN_WindowWidth, MAIN_WindowHeight);
    printf("Render resolution: %dx%d\n", MAIN_WindowWidthActual, MAIN_WindowHeightActual);

	lastWidth  = MAIN_WindowWidth;
	lastHeight = MAIN_WindowHeight;
	lastDepth  = MAIN_WindowDepth;
	lastFull   = fullScreen;

#if !defined(__EMSCRIPTEN__) && !defined(HW_ENABLE_GLES) && !defined(HW_USE_GL4ES)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
    glBindBuffer = SDL_GL_GetProcAddress("glBindBuffer");
    glDeleteBuffers = SDL_GL_GetProcAddress("glDeleteBuffers");
    glGenBuffers = SDL_GL_GetProcAddress("glGenBuffers");
    glBufferData = SDL_GL_GetProcAddress("glBufferData");
    glBufferSubData = SDL_GL_GetProcAddress("glBufferSubData");
    glTexStorage2D = SDL_GL_GetProcAddress("glTexStorage2D");
    glGenerateMipmap = SDL_GL_GetProcAddress("glGenerateMipmap");
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#endif

    gl_extensions = glGetString(GL_EXTENSIONS);
    printf("GL Extensions:\n%s\n", gl_extensions);

    useVBO = glCheckExtension("GL_ARB_vertex_buffer_object");

    rlShutdown();                       // (a new context: the render layer starts over)
    rlStartup();

	return TRUE;
}

int glCheckExtension(char const* ext) {
        bool32 gotext = gl_extensions && strstr(gl_extensions, ext) != NULL;
        if (strcmp(ext, "GL_ARB_vertex_buffer_object") == 0) {
#ifdef HW_ENABLE_GLES
        /* part of the standard in GLES */
        return 1;
#else
        return gotext && glBindBuffer && glDeleteBuffers && glGenBuffers && glBufferData && glBufferSubData;
#endif
        } else if (strcmp(ext, "GL_OES_draw_texture") == 0) {
        return gotext;
        }
    return gotext;
}

/*bool32 setupPalette(HDC hDC)*/
bool32 setupPalette()
{
	int pix_size;

#ifndef HW_ENABLE_GLES
	if (SDL_GL_GetAttribute(SDL_GL_BUFFER_SIZE, &pix_size) == -1)
	{
#endif
		/* Hoping it will work... */
		pix_size = MAIN_WindowDepth;
#ifndef HW_ENABLE_GLES
	}
#endif
	if (pix_size >= 15)
		return TRUE;

	dbgMessage("rndInit: needs paletted display");
	return FALSE;
}

typedef int (*AUXINITPOSITIONPROC)(GLuint, GLuint, GLuint, GLuint, GLuint);

sdword rndSmallInit(rndinitdata* initData, bool32 GL)
{
    Uint32 flags;

    /*
    hGLWindow = initData->hWnd;
    hGLDeviceContext = GetDC(initData->hWnd);
    */
    /*if (!setupPixelFormat(hGLDeviceContext))*/
    if (!setupPixelFormat())
    {
        return FALSE;
    }
    /*if (!setupPalette(hGLDeviceContext))*/
    if (!setupPalette())
    {
        /* Kill the window we created. */
        flags = SDL_WasInit(SDL_INIT_EVERYTHING);
#if defined(HW_ENABLE_GLES) && !defined(__ANDROID__)
        eglMakeCurrent(egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(egl_display, egl_context);
        egl_config = EGL_NO_CONTEXT;
        eglDestroySurface(egl_display, egl_surface);
        egl_surface = EGL_NO_SURFACE;
        eglTerminate(egl_display);
        egl_display = EGL_NO_DISPLAY;
#endif
        if (flags & ~SDL_INIT_VIDEO)
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        else
            SDL_Quit();
        return FALSE;
    }

    return TRUE;
}

/*-----------------------------------------------------------------------------
    Name        : rndInit
    Description : Initialize the rendering system.
    Inputs      : initData - pointer to a structure containing initialization
                    info.
    Outputs     : ??
    Return      : ERROR if an error occurred.
----------------------------------------------------------------------------*/
sdword rndInit(rndinitdata *initData)
{
    static GLfloat  ambientProperties[] = {0.9f, 0.5f, 0.5f, 1.0f};
    static GLfloat  diffuseProperties[] = {0.8f, 0.8f, 0.8f, 1.0f};
    static GLfloat  specularProperties[] = {1.0f, 1.0f, 1.0f, 1.0f};

    if (!setupPixelFormat())
    {
        dbgMessage("rndInit: GL couldn't setupPixelFormat");
        return !OKAY;
    }
    if (!setupPalette())
    {
        dbgMessage("rndInit: GL couldn't setupPalette");
        return !OKAY;
    }

#if RND_VERBOSE_LEVEL >= 1
    dbgMessagef("rndInit: OpenGL Vendor     :%s", glGetString(GL_VENDOR));
    dbgMessagef("rndInit: OpenGL Renderer   :%s", glGetString(GL_RENDERER));
    dbgMessagef("rndInit: OpenGL Version    :%s", glGetString(GL_VERSION));
    dbgMessagef("rndInit: OpenGL Extensions :%s", glGetString(GL_EXTENSIONS));
#endif
    rndSetClearColor(colRGBA(0,0,0,255));
#ifdef HW_ENABLE_GLES
    glClearDepthf( 1.0f );
#else
    glClearDepth( 1.0 );
#endif

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rndAdditiveBlending = FALSE;

    glEnable(GL_DEPTH_TEST);

    glEnable(GL_LIGHTING);

    glLightfv( GL_LIGHT0, GL_AMBIENT, ambientProperties);
    glLightfv( GL_LIGHT0, GL_DIFFUSE, diffuseProperties);
    glLightfv( GL_LIGHT0, GL_SPECULAR, specularProperties);
    glLightModelf(GL_LIGHT_MODEL_TWO_SIDE, 1.0f);
//    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambientProperties);

    glEnable( GL_LIGHT0 );

//    glShadeModel(GL_FLAT);

    glCullFace(GL_BACK);                                    //enable culling of back-facing polys
    glEnable(GL_CULL_FACE);

    rndPreObjectCallback = rndPostObjectCallback = NULL;    //no render callbacks yet

    rndAspectRatio = (GLfloat)initData->width / (GLfloat)initData->height;

    rndFrameCount = 0;

#if RND_FRAME_RATE
    rndFrameRateTaskHandle = taskStart(rndFrameRateTaskFunction, RND_FrameRatePeriod, 0);//start frame rate task
    regKeyChildAlloc(ghMainRegion, RND_FrameRateKey, RPE_KeyDown, (regionfunction) rndFrameRateToggle, 1, RND_FrameRateKey);
#endif//RND_FRAME_RATE
#if defined(COLLISION_CHECK_STATS) || defined(PROFILE_TIMERS)
    regKeyChildAlloc(ghMainRegion, RND_CollStatsKey, RPE_KeyDown, (regionfunction) rndCollStatsToggle, 1, RND_CollStatsKey);
#endif
#if RND_POLY_STATS
    rndPolyStatsTaskHandle = taskStart(rndPolyStatsTaskFunction, RND_PolyStatsPeriod, 0);//start frame rate task
    regKeyChildAlloc(ghMainRegion, RND_PolyStatsKey, RPE_KeyDown, (regionfunction) rndPolyStatsToggle, 1, RND_PolyStatsKey);
#endif //RND_POLY_STATS

    glDepthFunc(GL_LEQUAL);

    return(OKAY);
}

/*-----------------------------------------------------------------------------
    Name        : rndClose
    Description : Closes the rendering module.
    Inputs      : void
    Outputs     : ..
    Return      : void
----------------------------------------------------------------------------*/
void rndClose(void)
{
    Uint32 flags = SDL_WasInit(SDL_INIT_EVERYTHING);
    if (!(flags & SDL_INIT_VIDEO))
        return;
    rlShutdown();
    if (stararray) {
        if (useVBO)
            glDeleteBuffers(1, &vboStars);
        else
            memFree(stararray);
    }
#if defined(HW_ENABLE_GLES) && !defined(__ANDROID__)
    eglMakeCurrent(egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(egl_display, egl_context);
    egl_config = EGL_NO_CONTEXT;
    eglDestroySurface(egl_display, egl_surface);
    egl_surface = EGL_NO_SURFACE;
    eglTerminate(egl_display);
    egl_display = EGL_NO_DISPLAY;
#endif
    if (flags ^ SDL_INIT_VIDEO)
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    else
        SDL_Quit();
}

/*-----------------------------------------------------------------------------
    Name        : rndBillboardEnable
    Description : Enable billboard mode
    Inputs      : centre - location of the centre or 'pivot' point of the
                    billboard geometry.
    Outputs     : Loads identity for modelview matrix and translates by
                    (cameramatrix * centre) which is stored in rndBillboardCentre.
    Return      : void
    Note        : Billboard geometry should be drawn on the z = 0 plane
                    about x = y = 0.
----------------------------------------------------------------------------*/
void rndBillboardEnable(vector *centre)
{
    hvector hCentre;

#if RND_ERROR_CHECKING
    if (rndBillboardEnabled)
    {
        dbgFatal(DBG_Loc, "Billboarding already enabled");
    }
    rndBillboardEnabled = TRUE;
#endif
    glLoadIdentity();
    hCentre.x = centre->x;
    hCentre.y = centre->y;
    hCentre.z = centre->z;
    hCentre.w = 1.0f;
    hmatMultiplyHMatByHVec(&rndBillboardCentre, &rndCameraMatrix, &hCentre);
    glTranslatef(rndBillboardCentre.x, rndBillboardCentre.y, rndBillboardCentre.z);
}

/*-----------------------------------------------------------------------------
    Name        : rndBillboardDisable
    Description : Disable billboard mode.
    Inputs      : void
    Outputs     : Loads rndCameraMatrix into modelview (should only be 1
                    level on the model-view matrix stack).
    Return      : void
----------------------------------------------------------------------------*/
void rndBillboardDisable(void)
{
#if RND_ERROR_CHECKING
    if (rndBillboardEnabled == FALSE)
    {
        dbgFatal(DBG_Loc, "Billboarding already disabled.");
    }
    rndBillboardEnabled = FALSE;
#endif
    glLoadMatrixf((GLfloat *)(&rndCameraMatrix));    //restore previous camera matrix
}

void rndFilter(bool32 on)
{
}

static real64 rndNear(real64 in)
{
    return in;
}

/*-----------------------------------------------------------------------------
    Stereo (phase 4b). In an eye pass (rndEyeIndex >= 0) the main view uses the eye's
    asymmetric frustum instead of the game's field of view, and the eye's pose (relative to
    where the head was when the session started) in front of the game camera's view.
----------------------------------------------------------------------------*/
// World scale comes from the XR menu (xrUnitsPerMetre), by default the camera's focus point
// 5 m ahead of the player.
#define RND_XR_MIN_CAMERA_DISTANCE  50.0f

#ifdef HW_ENABLE_XR
/*-----------------------------------------------------------------------------
    One-pass stereo (4b-11b). The eye pass draws the left eye as before, and gl4es (our patch,
    scripts/patches/gl4es-xr-stereo.patch) draws every batch a second time into the right half
    of a double-width framebuffer. For that second draw, each eye-0 projection matrix set here
    is mapped to the matrix replacing it: the right eye's frustum times the change from the
    left eye's view to the right eye's (the modelview still holds the left eye's view).
    Projections without a mapping (2D) draw the same in both halves.
-----------------------------------------------------------------------------*/
void gl4es_xrStereoBegin(int offsetX);
void gl4es_xrStereoEnd(void);
void gl4es_xrStereoMap(const GLfloat *key, const GLfloat *replacement, int transient);
const GLfloat *gl4es_xrStereoLookup(const GLfloat *p);

static bool32 rndXrOnePass = FALSE;     // this eye pass draws both eyes
static sdword rndXrOnePassOffset;       // ... the right eye's x offset in the eye framebuffer
void gl4es_xrStereoSuspend(int suspend);
static bool32 rndXrOnePassFrame = FALSE;    // ... and did so this frame (skip the eye-1 pass)
static bool32 rndXrBackgroundProjection = FALSE;    // projections set for things at infinity
static GLfloat rndXrDelta[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};  // left -> right eye view
static GLfloat rndXrMainKey[16], rndXrMainP1[16];   // the last projection the delta applies to
static bool32 rndXrMainValid = FALSE;

static void rndXrMatMul(const GLfloat *a, const GLfloat *b, GLfloat *out);

// glFrustum's matrix for an eye (column-major)
static void rndXrEyeFrustumMatrix(int eye, GLfloat n, GLfloat f, GLfloat m[16])
{
    float t[4];
    GLfloat l, r, b, tp;
    xrEyeFrustum(eye, t);
    l = t[0] * n; r = t[1] * n; b = t[2] * n; tp = t[3] * n;
    memset(m, 0, 16 * sizeof(GLfloat));
    m[0] = 2.0f * n / (r - l);
    m[5] = 2.0f * n / (tp - b);
    m[8] = (r + l) / (r - l);
    m[9] = (tp + b) / (tp - b);
    m[10] = -(f + n) / (f - n);
    m[11] = -1.0f;
    m[14] = -2.0f * f * n / (f - n);
}

// the projection just set (eye 0's frustum): map it for the right eye
static void rndXrStereoRegister(GLfloat n, GLfloat f)
{
    GLfloat key[16], p1[16], repl[16];
    glGetFloatv(GL_PROJECTION_MATRIX, key);
    rndXrEyeFrustumMatrix(1, n, f, p1);
    if (rndXrBackgroundProjection)
    {   // at infinity: the eyes' rotation only
        GLfloat e0[16], e1[16], inv[16], delta[16];
        sdword i, j;
        xrEyeViewMatrix(0, 0.0f, e0);
        xrEyeViewMatrix(1, 0.0f, e1);
        memset(inv, 0, sizeof(inv));
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) inv[i * 4 + j] = e0[j * 4 + i];
        inv[15] = 1.0f;
        rndXrMatMul(e1, inv, delta);
        rndXrMatMul(p1, delta, repl);
        gl4es_xrStereoMap(key, repl, 0);
        return;
    }
    rndXrMatMul(p1, rndXrDelta, repl);
    gl4es_xrStereoMap(key, repl, 0);
    memcpy(rndXrMainKey, key, sizeof(key));
    memcpy(rndXrMainP1, p1, sizeof(p1));
    rndXrMainValid = TRUE;
}

// the eye views at this scale (eye view apply): set the left -> right change, and update the
// last projection's mapping with it
static void rndXrStereoDeltaSet(real32 unitsPerMetre)
{
    GLfloat e0[16], e1[16], inv[16], repl[16];
    sdword i, j;
    xrEyeViewMatrix(0, unitsPerMetre, e0);
    xrEyeViewMatrix(1, unitsPerMetre, e1);
    memset(inv, 0, sizeof(inv));                // rigid inverse of e0
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) inv[i * 4 + j] = e0[j * 4 + i];
    for (i = 0; i < 3; i++)
    {
        inv[12 + i] = -(e0[i * 4 + 0] * e0[12] + e0[i * 4 + 1] * e0[13] + e0[i * 4 + 2] * e0[14]);
    }
    inv[15] = 1.0f;
    rndXrMatMul(e1, inv, rndXrDelta);
    if (rndXrMainValid)
    {
        rndXrMatMul(rndXrMainP1, rndXrDelta, repl);
        gl4es_xrStereoMap(rndXrMainKey, repl, 0);
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndXrStereoRight
    Description : For the render layer's own draws (rlayer.c), which gl4es doesn't repeat:
                  in a one-pass stereo eye pass, the projection to use for the right eye
                  instead of proj (proj itself if it has no mapping: 2D draws the same in both
                  halves) and the right half's x offset.
    Return      : TRUE in a one-pass eye pass (draw twice), else FALSE (draw once)
----------------------------------------------------------------------------*/
bool32 rndXrStereoRight(const GLfloat *proj, GLfloat *right, sdword *offsetX)
{
    const GLfloat *repl;
    if (!rndXrOnePass)
    {
        return FALSE;
    }
    repl = gl4es_xrStereoLookup(proj);
    memcpy(right, repl != NULL ? repl : proj, 16 * sizeof(GLfloat));
    *offsetX = rndXrOnePassOffset;
    return TRUE;
}

// gl4es stops (TRUE) or resumes repeating draws for the right eye
void rndXrStereoSuspend(bool32 suspend)
{
    if (rndXrOnePass)
    {
        gl4es_xrStereoSuspend(suspend);
    }
}

/*-----------------------------------------------------------------------------
    The sensors manager's eye passes in one pass too (3B D-7; HW_RL_SM=0 / debug.hw.rlsm=0:
    each eye in a pass of its own, as before). Much of its map is 2D at points of the 3D
    scene projected on the CPU (blob circles, ship icons, pings, bearing and hotkey
    numbers, blurry points). Those are drawn for the left eye and queued (rlpart.c) with a
    shift for the right eye: where the point is in the right eye, in whole pixels
    (rndXrAnchor2D). A separate right-eye pass placed each item by its own projection; the
    positions agree to the pixel's rounding, sizes (a blob's circle) are the left eye's.
-----------------------------------------------------------------------------*/
static sdword rndXrOnePassHeight;       // one-pass eye pass: the eye viewport's height
static int rndXrSmSwitch = -1;          // -1 not read yet

bool32 rndXrSensorsOnePass(void)
{
    if (rndXrSmSwitch < 0)
    {
        const char *on = getenv("HW_RL_SM");
        rndXrSmSwitch = on == NULL || atoi(on) != 0;
        printf("rl: sensors manager eyes in one pass %s\n", rndXrSmSwitch ? "on" : "off (HW_RL_SM=0)");
    }
#ifdef __ANDROID__
    {   // switch while running (A/B on a paused frame)
        static Uint32 next;
        Uint32 now = SDL_GetTicks();
        if (now >= next)
        {
            char value[PROP_VALUE_MAX];
            next = now + 500;
            if (__system_property_get("debug.hw.rlsm", value) > 0)
            {
                rndXrSmSwitch = atoi(value) != 0;
            }
        }
    }
#endif
    return rndXrSmSwitch && rlEnabled() && rlNativeStereoOneDraw();
}

/*-----------------------------------------------------------------------------
    Name        : rndXrAnchor2D
    Description : In a one-pass eye pass, 2D drawn from now on (through the render layer's
                  queue) sits at world point p, projected with the left eye's matrices
                  (rndCameraMatrix, rndProjectionMatrix): the right eye draws it shifted to
                  where p is in the right eye, rounded to whole pixels. NULL: no shift.
                  Does nothing in other passes.
----------------------------------------------------------------------------*/
void rndXrAnchor2D(const vector *p)
{
    const GLfloat *proj = (const GLfloat *)&rndProjectionMatrix, *right;
    const GLfloat *mv = (const GLfloat *)&rndCameraMatrix;
    GLfloat e[4], l[4], r[4];
    real32 dx, dy;
    sdword i;

    if (!rndXrOnePass)
    {
        return;
    }
    if (p == NULL)
    {
        rlPart2DEyeOffset(0.0f, 0.0f);
        return;
    }
    right = gl4es_xrStereoLookup(proj);
    if (right == NULL)
    {
        rlPart2DEyeOffset(0.0f, 0.0f);
        return;
    }
    for (i = 0; i < 4; i++)
    {   // eye space (the left eye's view), then each eye's clip space
        e[i] = mv[i] * p->x + mv[4 + i] * p->y + mv[8 + i] * p->z + mv[12 + i];
    }
    for (i = 0; i < 4; i++)
    {
        l[i] = proj[i] * e[0] + proj[4 + i] * e[1] + proj[8 + i] * e[2] + proj[12 + i] * e[3];
        r[i] = right[i] * e[0] + right[4 + i] * e[1] + right[8 + i] * e[2] + right[12 + i] * e[3];
    }
    if (l[3] <= 0.0f || r[3] <= 0.0f)
    {   // behind an eye: its 2D isn't drawn (or doesn't matter)
        rlPart2DEyeOffset(0.0f, 0.0f);
        return;
    }
    // whole pixels of the eye's viewport, as NDC
    dx = (real32)floor((r[0] / r[3] - l[0] / l[3]) * (real32)rndXrOnePassOffset * 0.5f + 0.5f);
    dy = (real32)floor((r[1] / r[3] - l[1] / l[3]) * (real32)rndXrOnePassHeight * 0.5f + 0.5f);
    rlPart2DEyeOffset(dx * 2.0f / (real32)rndXrOnePassOffset, dy * 2.0f / (real32)rndXrOnePassHeight);
    xrPerfCount(XRCOUNT_SM_ANCHORS, 1);
}
#endif

static void rndPerspective(GLfloat fovy, GLfloat aspect, GLfloat zNear, GLfloat zFar)
{
#ifdef HW_ENABLE_XR
    if (rndEyeIndex >= 0)
    {
        float t[4];     // left, right, down, up tangents
        if (rndXrOnePass && rndXrBackgroundProjection)
        {   // (a slightly different matrix than the main view's, to map it differently)
            zFar *= 1.0001f;
        }
        xrEyeFrustum(rndEyeIndex, t);
        glFrustum(t[0] * zNear, t[1] * zNear, t[2] * zNear, t[3] * zNear, zNear, zFar);
        if (rndXrOnePass)
        {
            rndXrStereoRegister(zNear, zFar);
        }
        return;
    }
#endif
    rgluPerspective(fovy, aspect, zNear, zFar);
}

// Multiply the eye's view transform onto the modelview matrix (before the game camera's
// look-at). Does nothing outside eye passes.
// The UI layer is laid out to match the main view's frustum, so overlays and picking line up
// with the stereo scene. It uses a narrower field of view than the game's default 90 degrees,
// which would spread the interface over the whole headset view.
static real32 rndMainViewFieldOfView(Camera *camera)
{
#ifdef HW_ENABLE_XR
    if (rndUiLayerPass)
    {
        return xrUiFieldOfView();
    }
#endif
    return camera->fieldofview;
}

#ifdef HW_ENABLE_XR
static real32 rndXrCameraDistance(Camera *camera)
{
    vector d;
    real32 dist;
    vecSub(d, camera->eyeposition, camera->lookatpoint);
    dist = fsqrt(vecMagnitudeSquared(d));
    return dist < RND_XR_MIN_CAMERA_DISTANCE ? RND_XR_MIN_CAMERA_DISTANCE : dist;
}
#endif

#ifdef HW_ENABLE_XR
// World scale of the eye views. NIS cameras look at a point always 10000 units ahead
// (nisCamera's lookatpoint is a direction), so the usual scale from the look-at distance
// put the eyes ~128 units apart and the two eyes saw different shots. Cutscenes get a
// fixed scale instead.
#define RND_XR_NIS_UNITS_PER_METRE  100.0f
static real32 rndXrEyeUnitsPerMetre(Camera *camera)
{
    if (nisCaptureCamera && camera == nisCamera)
    {
        return RND_XR_NIS_UNITS_PER_METRE;
    }
    return xrUnitsPerMetre(rndXrCameraDistance(camera));
}
#endif

// rotationOnly: for things at infinity (background, stars), which must not get parallax.
static void rndEyeViewApply(Camera *camera, bool32 rotationOnly)
{
#ifdef HW_ENABLE_XR
    if (rndEyeIndex >= 0)
    {
        GLfloat m[16];
        xrEyeViewMatrix(rndEyeIndex, rotationOnly ? 0.0f : rndXrEyeUnitsPerMetre(camera), m);
        glMultMatrixf(m);
        if (rndXrOnePass && !rotationOnly)
        {
            rndXrStereoDeltaSet(rndXrEyeUnitsPerMetre(camera));
        }
    }
#endif
}

#ifdef HW_ENABLE_XR
/*-----------------------------------------------------------------------------
    Stereo sensors manager (phase 4b-9b). Its map has its own camera (smCamera) and its own
    world scale: the camera's look-at point RND_XR_SM_FOCUS_METRES ahead (to be tuned, SM-3).
    Not the XR menu's preset: the fixed-scale presets would make the map kilometres wide.
----------------------------------------------------------------------------*/
#define RND_XR_SM_FOCUS_METRES      5.0f
extern Camera smCamera;                 // Sensors.c

// Projection of the map: the eye's frustum in eye passes, the UI layer's field of view in the
// UI pass (so the cursor on the HUD lines up with the map), else the given field of view.
void rndXrSensorsProjection(real32 fieldOfView, real32 zNear, real32 zFar)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rndPerspective(rndUiLayerPass ? xrUiFieldOfView() : fieldOfView, rndAspectRatio, zNear, zFar);
    glMatrixMode(GL_MODELVIEW);
}

// Like rndEyeViewApply, at the map's scale. Does nothing outside eye passes.
void rndXrSensorsViewApply(Camera *camera, bool32 rotationOnly)
{
    if (rndEyeIndex >= 0)
    {
        GLfloat m[16];
        xrEyeViewMatrix(rndEyeIndex,
                        rotationOnly ? 0.0f : rndXrCameraDistance(camera) / RND_XR_SM_FOCUS_METRES, m);
        glMultMatrixf(m);
        if (rndXrOnePass && !rotationOnly)
        {
            rndXrStereoDeltaSet(rndXrCameraDistance(camera) / RND_XR_SM_FOCUS_METRES);
        }
    }
}
#endif

/*-----------------------------------------------------------------------------
    XR ray picking (phase 4b-8). See xrPickActive() in xr.h.
----------------------------------------------------------------------------*/
#ifdef HW_ENABLE_XR
bool32 rndXrPicking = FALSE;            // this frame: selection uses the pick camera
static SpaceObj *rndXrPickTarget;       // what a click would select now (any kind of object)
static vector rndXrPickPoint;           // else, sensors manager: what the pointer is on (world)
static bool32 rndXrPickPointValid = FALSE;
static hmatrix rndXrLookAtMatrix;       // the game camera's look-at (UI pass of the last frame)
static GLfloat rndXrCardView[16], rndXrCardProjection[16];  // last rndXrOverlayObject camera
static GLfloat rndXrCardPlane[16];      // last card: its NDC (x, y, 0, 1) -> world (rndXrCardAt)
#define RND_XR_OVERLAY_FRONT    1.05f   // overlay card depth: this times the collision sphere in front
static bool32 rndXrLookAtValid = FALSE;

// The laser reaches as far as anything is drawn (RENDER_MAXVIEWABLE_DISTANCE, from the game
// camera) unless it hits the pick target. It is a ribbon of real width facing the eye, so it
// thins with distance, plus a thin line for where the ribbon is under a pixel.
#define RND_XR_LASER_WIDTH_M    0.003f
#define RND_XR_LASER_COLOR      colRGB(80, 200, 255)
#define RND_XR_TARGET_COLOR     colRGB(80, 200, 255)
#define RND_XR_TARGET_SCALE     1.25f   // models reach a little past their collision boxes
#define RND_XR_TARGET_MARGIN    3       // pixels

static real32 rndXrUnitsPerMetre(Camera *camera)
{
    if (camera == &smCamera)
    {   // the sensors manager's map has its own scale (rndXrSensorsViewApply)
        return rndXrCameraDistance(camera) / RND_XR_SM_FOCUS_METRES;
    }
    return rndXrEyeUnitsPerMetre(camera);
}

// column-major 4x4 times vector
static void rndXrMatVec(const GLfloat *m, const GLfloat *v, GLfloat *out)
{
    sdword row;
    for (row = 0; row < 4; row++)
    {
        out[row] = m[row] * v[0] + m[4 + row] * v[1] + m[8 + row] * v[2] + m[12 + row] * v[3];
    }
}

// column-major 4x4: out = a * b
static void rndXrMatMul(const GLfloat *a, const GLfloat *b, GLfloat *out)
{
    sdword row, col, k;
    for (col = 0; col < 4; col++)
    {
        for (row = 0; row < 4; row++)
        {
            GLfloat sum = 0.0f;
            for (k = 0; k < 4; k++)
            {
                sum += a[k * 4 + row] * b[col * 4 + k];
            }
            out[col * 4 + row] = sum;
        }
    }
}

// The pick target can be deleted between frames: only trust it while it's in the render list.
static SpaceObj *rndXrPickTargetGet(void)
{
    Node *node;
    if (rndXrPickTarget == NULL)
    {
        return NULL;
    }
    for (node = universe.RenderList.head; node != NULL; node = node->next)
    {
        if ((SpaceObj *)listGetStructOfNode(node) == rndXrPickTarget)
        {
            return rndXrPickTarget;
        }
    }
    rndXrPickTarget = NULL;
    return NULL;
}

/*-----------------------------------------------------------------------------
    Name        : rndXrPointerWorldRay
    Description : The pointer's aim ray in world coordinates (for the move command's plane and
                  height, 4b-8b).
    Outputs     : origin, dir (unit)
    Return      : FALSE unless 3D picking is active
----------------------------------------------------------------------------*/
bool32 rndXrPointerWorldRay(Camera *camera, vector *origin, vector *dir)
{
    const GLfloat *m = (const GLfloat *)&rndXrLookAtMatrix;
    GLfloat o[3], d[3];
    real32 *wo = (real32 *)origin, *wd = (real32 *)dir;
    sdword j;

    if (!rndXrPicking || !rndXrLookAtValid || !xrPointerRay(rndXrUnitsPerMetre(camera), o, d))
    {
        return FALSE;
    }
    // LOCAL (scaled) = look-at * world; the look-at is rigid: world = R^T (local - t)
    for (j = 0; j < 3; j++)
    {
        o[j] -= m[12 + j];
    }
    for (j = 0; j < 3; j++)
    {
        wo[j] = m[j * 4 + 0] * o[0] + m[j * 4 + 1] * o[1] + m[j * 4 + 2] * o[2];
        wd[j] = m[j * 4 + 0] * d[0] + m[j * 4 + 1] * d[1] + m[j * 4 + 2] * d[2];
    }
    return TRUE;
}

/*-----------------------------------------------------------------------------
    Name        : rndXrPickCompute
    Description : Recompute the selection circles of the objects in the render list with the
                  pick camera, and the object under the cursor, after the UI pass. Clicks and
                  drags, handled before the next frame, then use the pointer ray.
    Inputs      : camera - the main view's camera
----------------------------------------------------------------------------*/
/*-----------------------------------------------------------------------------
    Name        : rndXrPickMatrices
    Description : The pick camera's matrices, from the UI pass's camera (look-at) and
                  projection. Also makes that look-at the one the pointer's world ray and
                  laser use.
    Inputs      : camera - the camera drawn (main view or sensors manager)
                  lookAt, uiProjection - the UI pass's matrices for it
    Outputs     : modelView, projection - for selCircleCompute and the like
----------------------------------------------------------------------------*/
void rndXrPickMatrices(Camera *camera, hmatrix *lookAt, hmatrix *uiProjection,
                       hmatrix *modelView, hmatrix *projection)
{
    GLfloat view[16], nx, ny;
    GLfloat *p = (GLfloat *)projection;
    sdword j;

    rndXrLookAtMatrix = *lookAt;            // the game camera alone
    rndXrLookAtValid = TRUE;
    xrPickViewMatrix(rndXrUnitsPerMetre(camera), view);
    rndXrMatMul(view, (GLfloat *)lookAt, (GLfloat *)modelView);
    *projection = *uiProjection;            // the UI layer's aspect; the pick camera's wider fov
    {
        GLfloat k = (GLfloat)(tan(xrUiFieldOfView() * PI / 360.0) / xrPickTanHalfFov());
        p[0] *= k;
        p[5] *= k;
    }
    // The view axis lands where xr.c parks the cursor, not where the game's cursor is now: a
    // right-button press moves that to the centre (camera drag) and puts it back on release,
    // when the context menu looks for the ship under it.
    xrPickNdc(&nx, &ny);
    for (j = 0; j < 4; j++)
    {                                       // shift: the view axis lands on the cursor
        p[j * 4 + 0] += nx * p[j * 4 + 3];
        p[j * 4 + 1] += ny * p[j * 4 + 3];
    }
}

// Sensors manager: the pointer is on this world point (NULL: nothing), instead of an object.
void rndXrPickPointSet(vector *point)
{
    rndXrPickTarget = NULL;
    rndXrPickPointValid = point != NULL;
    if (point != NULL)
    {
        rndXrPickPoint = *point;
    }
}

static void rndXrPickCompute(Camera *camera)
{
    hmatrix modelView, projection;
    hmatrix lookAt = rndCameraMatrix, uiProjection = rndProjectionMatrix;  // the UI pass's
    Node *objnode;
    SpaceObj *spaceobj;

    rndXrPickPointValid = FALSE;
    rndXrPickMatrices(camera, &lookAt, &uiProjection, &modelView, &projection);

    mouseCursorObjPtr = NULL;
#if PIE_MOVE_NEARTO
    selClosestTarget = NULL;
    selClosestDistance = SDWORD_Max;
#endif
    // the same objects, and conditions, as rndMainViewRenderFunction
    for (objnode = universe.RenderList.head; objnode != NULL; objnode = objnode->next)
    {
        spaceobj = (SpaceObj *)listGetStructOfNode(objnode);
        switch (spaceobj->header.objtype)
        {
            case OBJ_ShipType:
            {
                Ship *ship = (Ship *)spaceobj;
                if (ship->staticinfo->common.LOD != NULL &&
                    (!bitTest(ship->header.flags, SOF_Cloaked) ||
                     ship->playerowner == universe.curPlayerPtr ||
                     proximityCanPlayerSeeShip(universe.curPlayerPtr, ship)))
                {
                    selCircleCompute(&modelView, &projection, &ship->targetable);
                    // N-LIPS scale from the UI pass, as rndMainViewRenderFunction applies it
                    ship->impactable.collInfo.selCircleRadius *= ship->magnitudeSquared;
                }
                break;
            }
            case OBJ_DerelictType:
            {
                Derelict *derelict = (Derelict *)spaceobj;
                if (derelict->staticinfo->worldRender)
                {
                    break;
                }
                if (derelict->derelicttype == HyperspaceGate)
                {
                    selCircleCompute(&modelView, &projection, &derelict->targetable);
                    break;
                }
            }   // else fall through
            case OBJ_AsteroidType:
            case OBJ_DustType:
            case OBJ_GasType:
            case OBJ_MissileType:
                if (!bitTest(spaceobj->header.flags, SOF_Cloaked) && spaceobj->staticinfo->LOD != NULL)
                {
                    selCircleCompute(&modelView, &projection, (SpaceObjRotImpTarg *)spaceobj);
                }
                break;
            default:
                break;
        }
    }
    // (the pointer on the radial menu: the circles are kept for the next click off it, but
    // nothing is under the pointer; selUnderMouseOff is on, see rndXrPickCompute's caller)
    rndXrPickTarget = xrPointerBlocked() ? NULL :
                      (SpaceObj *)selSelectionClick(universe.RenderList.head, camera,
                                                    mouseCursorX(), mouseCursorY(), TRUE, TRUE);
}

/*-----------------------------------------------------------------------------
    Name        : rndXrOverlayObject
    Description : Eye pass: set up the 2D overlays of one object (health bar, selection and
                  tactical brackets) as a card that faces this eye: centred on the object,
                  perpendicular to the line of sight to it, upright (LOCAL space up). Turning
                  or tilting the head doesn't turn the card, unlike overlays drawn flat on the
                  eye image.
                  The object's selection circle is recomputed for a camera at the eye looking
                  straight at it (same angular size per pixel as the eye's image), and the
                  projection is set to map that camera's image plane, placed at the object,
                  into the eye's image.
    Inputs      : target - the object about to have its overlays drawn
    Note        : Does nothing outside eye passes. Called in 2D mode; the caller restores the
                  projection (identity) when done.
----------------------------------------------------------------------------*/
// NDC depth of world point p through camera matrix cm and projection pr (-1 if at or behind
// the eye, clamped to the clip volume).
static real32 rndXrNdcDepth(const GLfloat *pr, const GLfloat *cm, const GLfloat p[3])
{
    GLfloat e[4], z, w;
    sdword j;

    for (j = 0; j < 3; j++)
    {
        e[j] = cm[j] * p[0] + cm[4 + j] * p[1] + cm[8 + j] * p[2] + cm[12 + j];
    }
    e[3] = 1.0f;
    z = pr[2] * e[0] + pr[6] * e[1] + pr[10] * e[2] + pr[14] * e[3];
    w = pr[3] * e[0] + pr[7] * e[1] + pr[11] * e[2] + pr[15] * e[3];
    if (w <= 1e-6f)
    {
        return -1.0f;
    }
    z /= w;
    return z < -1.0f ? -1.0f : z > 1.0f ? 1.0f : z;
}

// A card at world point o facing this eye (see rndXrOverlayObject): loads the projection that
// maps the card's NDC into the eye's image, and gives the facing camera's view and projection.
// front >= 0: the card gets the depth of the point that far in front of o (towards the eye),
// for overlays drawn with a depth test; else depth 0.
// Returns FALSE (projection untouched) if there is no upright for it.
static bool32 rndXrCardAt(const GLfloat o[3], real32 front, GLfloat mv[16], GLfloat proj[16])
{
    const GLfloat *cm = (const GLfloat *)&rndCameraMatrix;      // world -> eye camera
    GLfloat t[4], upEye[3], eye[3], up[3], f[3], r[3];
    GLfloat card[16], viewProj[16], m[16], p[3];
    real32 d, hx, hy, dot, z;
    sdword i, j;

    // eye position and LOCAL up in world coordinates (inverse of the rigid camera matrix)
    xrEyeUp(rndEyeIndex, upEye);
    for (j = 0; j < 3; j++)
    {
        eye[j] = -(cm[j * 4 + 0] * cm[12] + cm[j * 4 + 1] * cm[13] + cm[j * 4 + 2] * cm[14]);
        up[j] = cm[j * 4 + 0] * upEye[0] + cm[j * 4 + 1] * upEye[1] + cm[j * 4 + 2] * upEye[2];
    }
    for (j = 0; j < 3; j++) f[j] = o[j] - eye[j];
    d = fsqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (d < 1e-3f)
    {
        return FALSE;
    }
    for (j = 0; j < 3; j++) f[j] /= d;
    dot = up[0] * f[0] + up[1] * f[1] + up[2] * f[2];
    for (j = 0; j < 3; j++) up[j] -= dot * f[j];
    dot = fsqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (dot < 1e-4f)
    {   // straight above or below: no upright
        return FALSE;
    }
    for (j = 0; j < 3; j++) up[j] /= dot;
    r[0] = f[1] * up[2] - f[2] * up[1];             // right = forward x up
    r[1] = f[2] * up[0] - f[0] * up[2];
    r[2] = f[0] * up[1] - f[1] * up[0];

    // the facing camera: at the eye, looking at the point; symmetric frustum with the eye's
    // angular size per pixel
    xrEyeFrustum(rndEyeIndex, t);
    hx = (t[1] - t[0]) * 0.5f;
    hy = (t[3] - t[2]) * 0.5f;
    memset(mv, 0, 16 * sizeof(GLfloat));
    for (j = 0; j < 3; j++)
    {
        mv[j * 4 + 0] = r[j];
        mv[j * 4 + 1] = up[j];
        mv[j * 4 + 2] = -f[j];
    }
    mv[12] = -(r[0] * eye[0] + r[1] * eye[1] + r[2] * eye[2]);
    mv[13] = -(up[0] * eye[0] + up[1] * eye[1] + up[2] * eye[2]);
    mv[14] = f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2];
    mv[15] = 1.0f;
    memcpy(proj, &rndProjectionMatrix, 16 * sizeof(GLfloat));
    proj[0] = 1.0f / hx;
    proj[5] = 1.0f / hy;
    proj[8] = proj[9] = 0.0f;

    // its image plane, at the point: NDC (x, y) -> o + x * d * hx * right + y * d * hy * up
    memset(card, 0, sizeof(card));
    for (j = 0; j < 3; j++)
    {
        card[0 + j] = d * hx * r[j];
        card[4 + j] = d * hy * up[j];
        card[12 + j] = o[j];
    }
    card[15] = 1.0f;
    memcpy(rndXrCardPlane, card, sizeof(card));     // (rndXrCardNdcToWorld)
    if (front >= 0.0f)
    {   // the point in front of o, where the depth is taken
        for (j = 0; j < 3; j++) p[j] = o[j] - f[j] * min(front, d);
    }
    rndXrMatMul((const GLfloat *)&rndProjectionMatrix, cm, viewProj);
    rndXrMatMul(viewProj, card, m);
    // Constant NDC depth over the card: z = depth * w. Without depth, 0 keeps it inside the
    // clip volume.
    z = front >= 0.0f ? rndXrNdcDepth((const GLfloat *)&rndProjectionMatrix, cm, p) : 0.0f;
    for (i = 0; i < 4; i++)
    {
        m[i * 4 + 2] = z * m[i * 4 + 3];
    }
    if (rndXrOnePass)
    {   // the same card, through the right eye's projection
        const GLfloat *repl = gl4es_xrStereoLookup((const GLfloat *)&rndProjectionMatrix);
        if (repl != NULL)
        {
            GLfloat viewProj1[16], m1[16];
            rndXrMatMul(repl, cm, viewProj1);
            rndXrMatMul(viewProj1, card, m1);
            z = front >= 0.0f ? rndXrNdcDepth(repl, cm, p) : 0.0f;
            for (i = 0; i < 4; i++)
            {
                m1[i * 4 + 2] = z * m1[i * 4 + 3];
            }
            gl4es_xrStereoMap(m, m1, 1);
        }
    }
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(m);
    glMatrixMode(GL_MODELVIEW);
    return TRUE;
}

// Radius of the sphere around the collision centre that holds the object's bounding box and
// its collision sphere (world units, not enlarged)
static real32 rndXrBoundRadius(SpaceObjRotImpTarg *target)
{
    vector corner;
    real32 d2, maxd2 = 0.0f;
    sdword k;

    for (k = 0; k < 8; k++)
    {
        vecAdd(corner, ((SpaceObjRotImp *)target)->collInfo.rectpos[k], ((SpaceObj *)target)->posinfo.position);
        vecSubFrom(corner, target->impactable.collInfo.collPosition);
        d2 = vecMagnitudeSquared(corner);
        maxd2 = max(maxd2, d2);
    }
    return max(fsqrt(maxd2), ((SpaceObj *)target)->staticinfo->staticCollInfo.collspheresize);
}

void rndXrOverlayObject(SpaceObjRotImpTarg *target)
{
    GLfloat o[3], mv[16], proj[16];
    real32 front;
    bool32 underMouseOff;

    if (rndEyeIndex < 0)
    {
        return;
    }
    o[0] = target->impactable.collInfo.collPosition.x;
    o[1] = target->impactable.collInfo.collPosition.y;
    o[2] = target->impactable.collInfo.collPosition.z;
    // depth: the front of the sphere holding the object's bounding box and collision sphere
    // (as drawn: N-LIPS enlarges distant ships), so the object never hides its own overlays,
    // long ships included, but nearer objects do
    front = rndXrBoundRadius(target) * RND_XR_OVERLAY_FRONT;
    if (target->header.objtype == OBJ_ShipType)
    {
        front *= ((Ship *)target)->magnitudeSquared;
    }
    if (!rndXrCardAt(o, front, mv, proj))
    {
        return;
    }
    underMouseOff = selUnderMouseOff;
    selUnderMouseOff = TRUE;
    selCircleCompute((hmatrix *)mv, (hmatrix *)proj, target);
    selUnderMouseOff = underMouseOff;
    if (target->header.objtype == OBJ_ShipType)
    {   // N-LIPS: distant ships are drawn enlarged, and their circle with them (this pass's factor)
        target->impactable.collInfo.selCircleRadius *= ((Ship *)target)->magnitudeSquared;
    }
    memcpy(rndXrCardView, mv, sizeof(mv));
    memcpy(rndXrCardProjection, proj, sizeof(proj));
}

/*-----------------------------------------------------------------------------
    Name        : rndXrDepthOverlaysDraw
    Description : Eye pass: draw 2D overlays on objects' cards (rndXrOverlayObject) with depth,
                  so nearer objects hide the overlays of objects behind them. The hidden parts
                  are drawn first, translucent (depth test GREATER), then the visible parts as
                  usual (4b-13). Depth is not written.
    Inputs      : draw - draws the overlays (called twice; it must only draw), data - its argument
    Note        : Called in 2D mode after the eye's 3D scene. debug.hw.ovdepth=0 (Android
                  property, read twice a second) draws them the old way, once, without depth.
----------------------------------------------------------------------------*/
#define RND_XR_OVERLAY_HIDDEN_ALPHA 90      // alpha of the overlay parts behind objects (of 255)
void rndXrDepthOverlaysDraw(void (*draw)(void *data), void *data)
{
    GLboolean alphaTest;
#ifdef __ANDROID__
    static Uint32 next;
    static bool32 on = TRUE;
    Uint32 now = SDL_GetTicks();
    if (now >= next)
    {
        char value[PROP_VALUE_MAX];
        next = now + 500;
        on = __system_property_get("debug.hw.ovdepth", value) <= 0 || atoi(value) != 0;
    }
    if (!on)
    {
        draw(data);
        return;
    }
#endif
    // (an alpha test left on by the 3D pass would drop the translucent parts)
    alphaTest = glIsEnabled(GL_ALPHA_TEST);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    glDepthFunc(GL_GREATER);
    glEnable(GL_BLEND);
    rndAdditiveBlends(FALSE);
    primAlphaScale = RND_XR_OVERLAY_HIDDEN_ALPHA;
    draw(data);
    primAlphaScale = 255;
    glDisable(GL_BLEND);

    glDepthFunc(GL_LEQUAL);
    draw(data);

    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    if (alphaTest)
    {
        glEnable(GL_ALPHA_TEST);
    }
}

// The pointer's target box (rndXrPointerDraw): a square on the object's card, around the
// sphere that holds its bounding box (the selection circle is the collision sphere, smaller
// than long ships; the game uses precise boxes only for close LODs).
static void rndXrTargetBoxDraw(void *data)
{
    SpaceObjRotImpTarg *target = (SpaceObjRotImpTarg *)data;
    CollInfo *coll = &target->impactable.collInfo;
    rectangle rect;
    real32 r, worldRadius, collSphere;

    rndXrOverlayObject(target);
    if (coll->selCircleRadius <= 0.0f)
    {
        return;
    }
    worldRadius = rndXrBoundRadius(target) * RND_XR_TARGET_SCALE;
    // selCircleRadius is collspheresize in this card's NDC
    r = coll->selCircleRadius;
    collSphere = ((SpaceObj *)target)->staticinfo->staticCollInfo.collspheresize;
    if (collSphere > 0.0f)
    {
        r *= worldRadius / collSphere;
    }
    r = max(r, selMinSelectionRadius);
    rect.x0 = primGLToScreenX(coll->selCircleX - r) - RND_XR_TARGET_MARGIN;
    rect.x1 = primGLToScreenX(coll->selCircleX + r) + RND_XR_TARGET_MARGIN;
    rect.y0 = primGLToScreenY(coll->selCircleY + r) - RND_XR_TARGET_MARGIN;
    rect.y1 = primGLToScreenY(coll->selCircleY - r) + RND_XR_TARGET_MARGIN;
    primRectOutline2(&rect, 2, RND_XR_TARGET_COLOR);
}

/*-----------------------------------------------------------------------------
    Name        : rndXrPointerDraw
    Description : Eye pass: draw the pointer's laser (to the pick target, or a few metres) and
                  a box around the pick target.
    Inputs      : camera - the main view's camera
    Note        : Called in 2D mode after the eye's 3D scene, with MAIN_WindowWidth/Height set
                  to the eye viewport (mrRegionDraw).
----------------------------------------------------------------------------*/
void rndXrPointerDraw(Camera *camera)
{
    real32 scale;
    GLfloat origin[3], dir[3], view[16], eyePos[3];
    vector a, b;
    SpaceObj *target;
    const GLfloat *m = (const GLfloat *)&rndXrLookAtMatrix;

    if (rndEyeIndex < 0 || !rndXrPicking || !rndXrLookAtValid)
    {
        return;
    }
    scale = rndXrUnitsPerMetre(camera);
    if (!xrPointerRay(scale, origin, dir))
    {
        return;
    }
    target = rndXrPickTargetGet();
    a.x = origin[0];
    a.y = origin[1];
    a.z = origin[2];
    if (target != NULL || rndXrPickPointValid || piePointSpecMode == PSM_XY || piePointSpecMode == PSM_Z)
    {   // straight along the ray (never bent towards the target, or a target flickering in and
        // out at a ship's edge shows two lines): end where the ray passes the target's centre,
        // or the move destination. World -> game camera space = LOCAL space scaled to game units.
        vector *w = (piePointSpecMode == PSM_XY || piePointSpecMode == PSM_Z) ? &pieHeightPoint :
                    target != NULL ? &target->posinfo.position : &rndXrPickPoint;
        GLfloat c[3], along;
        c[0] = m[0] * w->x + m[4] * w->y + m[8] * w->z + m[12];
        c[1] = m[1] * w->x + m[5] * w->y + m[9] * w->z + m[13];
        c[2] = m[2] * w->x + m[6] * w->y + m[10] * w->z + m[14];
        along = (c[0] - origin[0]) * dir[0] + (c[1] - origin[1]) * dir[1] + (c[2] - origin[2]) * dir[2];
        if (along < 0.0f) along = 0.0f;
        b.x = origin[0] + dir[0] * along;
        b.y = origin[1] + dir[1] * along;
        b.z = origin[2] + dir[2] * along;
    }
    else
    {
        real32 length = camera == &smCamera ? rndXrCameraDistance(camera) * 3.0f :  // past the map
                        fsqrt(RENDER_MAXVIEWABLE_DISTANCE_SQR);
        b.x = origin[0] + dir[0] * length;
        b.y = origin[1] + dir[1] * length;
        b.z = origin[2] + dir[2] * length;
    }
    {   // the radial menu's disc (a quad layer over the 3D view) stops the laser where it hits it
        real32 hit = xrPointerMenuHit() * scale, len;
        len = (b.x - a.x) * dir[0] + (b.y - a.y) * dir[1] + (b.z - a.z) * dir[2];
        if (hit > 0.0f && hit < len)
        {
            b.x = origin[0] + dir[0] * hit;
            b.y = origin[1] + dir[1] * hit;
            b.z = origin[2] + dir[2] * hit;
        }
    }

    // laser, in LOCAL space: projection = this eye's frustum, view = the eye alone
    xrEyeViewMatrix(rndEyeIndex, scale, view);
    xrEyePosition(rndEyeIndex, scale, eyePos);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadMatrixf((GLfloat *)&rndProjectionMatrix);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadMatrixf(view);
    glEnable(GL_DEPTH_TEST);
    {
        vector *ends[2] = {&a, &b};
        GLfloat side[2][3];
        sdword e, k;
        for (e = 0; e < 2; e++)
        {   // side = dir x (point - eye), half the width long
            GLfloat v[3], len;
            v[0] = ends[e]->x - eyePos[0];
            v[1] = ends[e]->y - eyePos[1];
            v[2] = ends[e]->z - eyePos[2];
            side[e][0] = dir[1] * v[2] - dir[2] * v[1];
            side[e][1] = dir[2] * v[0] - dir[0] * v[2];
            side[e][2] = dir[0] * v[1] - dir[1] * v[0];
            len = fsqrt(side[e][0] * side[e][0] + side[e][1] * side[e][1] + side[e][2] * side[e][2]);
            if (len < 1e-6f) len = 1e-6f;
            for (k = 0; k < 3; k++) side[e][k] *= RND_XR_LASER_WIDTH_M * 0.5f * scale / len;
        }
        GLboolean cull = glIsEnabled(GL_CULL_FACE);
        glDisable(GL_CULL_FACE);                // the ribbon's winding depends on the view
        bool32 imm;                             // (the render layer's queue, rlpart.c)
        glColor3ub(colRed(RND_XR_LASER_COLOR), colGreen(RND_XR_LASER_COLOR), colBlue(RND_XR_LASER_COLOR));
        RL_IMM_BEGIN(imm, GL_TRIANGLE_STRIP, FALSE);
        RL_IMM_VERTEX3F(imm, a.x - side[0][0], a.y - side[0][1], a.z - side[0][2]);
        RL_IMM_VERTEX3F(imm, a.x + side[0][0], a.y + side[0][1], a.z + side[0][2]);
        RL_IMM_VERTEX3F(imm, b.x - side[1][0], b.y - side[1][1], b.z - side[1][2]);
        RL_IMM_VERTEX3F(imm, b.x + side[1][0], b.y + side[1][1], b.z + side[1][2]);
        RL_IMM_END(imm);
        if (cull) glEnable(GL_CULL_FACE);
    }
    primLine3(&a, &b, RND_XR_LASER_COLOR);
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();

    // box around the target, facing this eye, with depth
    if (target != NULL && bitTest(target->header.flags, SOF_Targetable) &&
        ((SpaceObjRotImpTarg *)target)->impactable.collInfo.selCircleRadius > 0.0f)
    {
        rndXrDepthOverlaysDraw(rndXrTargetBoxDraw, target);
    }
}
/* 4b-11 profiling context for xr.c's "perf" log line */
int xrPerfShipCount(void)
{
    return universe.ShipList.num;
}

int xrPerfSensorsActive(void)
{
    return smSensorsActive ? 1 : 0;
}

int xrPerfSensorsOnePass(void)
{
    return rndXrSensorsOnePass() ? 1 : 0;
}

/*-----------------------------------------------------------------------------
    Name        : rndXrSelectionRectDraw
    Description : Eye pass: the selection rectangle being dragged, as the cone it selects:
                  from the controller through the rectangle's corners in the pick camera,
                  with the rectangle on a plane square to the pick camera's axis (so it is
                  drawn as a rectangle), behind what it selects but within the far plane.
    Inputs      : camera - the main view's camera
                  rect - the selection rectangle, in pick camera pixels
----------------------------------------------------------------------------*/
void rndXrSelectionRectDraw(Camera *camera, rectangle *rect)
{
    const GLfloat *m = (const GLfloat *)&rndXrLookAtMatrix;
    const GLfloat *proj = (const GLfloat *)&rndProjectionMatrix;
    real32 scale, depth, d, cosMin, farPlane;
    GLfloat origin[3], dir[4][3], axis[3], view[16], c[3];
    vector o, p[4];
    sdword corner[4][2], k, index;

    if (rndEyeIndex < 0 || !rndXrPicking || !rndXrLookAtValid || (rect->x0 == rect->x1 && rect->y0 == rect->y1))
    {
        return;
    }
    scale = rndXrUnitsPerMetre(camera);
    corner[0][0] = rect->x0; corner[0][1] = rect->y0;
    corner[1][0] = rect->x1; corner[1][1] = rect->y0;
    corner[2][0] = rect->x1; corner[2][1] = rect->y1;
    corner[3][0] = rect->x0; corner[3][1] = rect->y1;
    for (k = 0; k < 4; k++)
    {
        if (!xrPickPixelRay(corner[k][0], corner[k][1], scale, origin, dir[k]))
        {
            return;
        }
    }
    // the pick camera's axis: during a drag it looks halfway between the press ray and the
    // ray now, so no corner is much more than half the rectangle's angle off it (the ray
    // through the rectangle's centre pixel can be nearly square to a corner's)
    if (!xrPickAxisRay(scale, origin, axis))
    {
        return;
    }

    // The rectangle goes a little behind the farthest object being selected (depth along the
    // cone's axis), so what it selects is inside it; the HUD's distance if nothing is.
    depth = 0.0f;
    for (index = 0; index < selSelecting.numTargets; index++)
    {
        vector *w = &selSelecting.TargetPtr[index]->impactable.collInfo.collPosition;
        c[0] = m[0] * w->x + m[4] * w->y + m[8] * w->z + m[12] - origin[0];
        c[1] = m[1] * w->x + m[5] * w->y + m[9] * w->z + m[13] - origin[1];
        c[2] = m[2] * w->x + m[6] * w->y + m[10] * w->z + m[14] - origin[2];
        d = c[0] * axis[0] + c[1] * axis[1] + c[2] * axis[2];
        depth = max(depth, d);
    }
    depth = depth > 0.0f ? depth * 1.1f : xrHudDistance() * scale;
    // a wide rectangle's corners are far along their rays: keep them inside the far plane
    // (from the eye's projection), or the far edge is clipped away
    cosMin = 1.0f;
    for (k = 0; k < 4; k++)
    {
        cosMin = min(cosMin, max(dir[k][0] * axis[0] + dir[k][1] * axis[1] + dir[k][2] * axis[2], 0.05f));
    }
    farPlane = proj[10] != -1.0f ? proj[14] / (proj[10] + 1.0f) : 0.0f;
    if (farPlane > 0.0f && depth / cosMin > farPlane * 0.9f)
    {
        depth = farPlane * 0.9f * cosMin;
    }
    for (k = 0; k < 4; k++)
    {   // on the plane square to the axis at that depth
        d = depth / max(dir[k][0] * axis[0] + dir[k][1] * axis[1] + dir[k][2] * axis[2], 0.05f);
        p[k].x = origin[0] + dir[k][0] * d;
        p[k].y = origin[1] + dir[k][1] * d;
        p[k].z = origin[2] + dir[k][2] * d;
    }
    o.x = origin[0];
    o.y = origin[1];
    o.z = origin[2];

    xrEyeViewMatrix(rndEyeIndex, scale, view);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadMatrixf((GLfloat *)&rndProjectionMatrix);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadMatrixf(view);
    glEnable(GL_DEPTH_TEST);                // ships in front of the cone's far end hide it
    glLineWidth(2.0f);
    for (k = 0; k < 4; k++)
    {
        primLine3(&p[k], &p[(k + 1) & 3], TW_SELECT_BOX_COLOR);
        primLine3(&o, &p[k], TW_SELECT_BOX_COLOR);
    }
    glLineWidth(1.0f);
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

/*-----------------------------------------------------------------------------
    Name        : rndXrCursorDraw
    Description : Eye pass: the game's cursor (its type shows add / attack / dock...) and the
                  ship-type text, on a card at the pointer: at the pick target, or on the ray
                  at the HUD's distance.
    Inputs      : camera - the main view's camera
    Note        : Called in 2D mode with MAIN_WindowWidth/Height set to the eye viewport; the
                  caller restores the projection.
----------------------------------------------------------------------------*/
#define RND_XR_CURSOR_TEXT_X    20      // ship-type text, from the cursor's hot spot (pixels)
#define RND_XR_CURSOR_TEXT_Y    24

void rndXrCursorDraw(Camera *camera)
{
    real32 scale;
    GLfloat origin[3], dir[3], p[3], mv[16], proj[16];
    SpaceObj *target;
    sdword x, y;

    if (rndEyeIndex < 0 || !rndXrPicking || !rndXrLookAtValid)
    {
        return;
    }
    scale = rndXrUnitsPerMetre(camera);
    if (!xrPointerRay(scale, origin, dir))
    {
        return;
    }
    if (xrPointerBlocked())
    {   // the ray ends on the radial menu, which hides what is behind it: no cursor out there
        return;
    }
    target = rndXrPickTargetGet();
    if (target != NULL && bitTest(target->header.flags, SOF_Impactable))
    {
        vector *c = &((SpaceObjRotImp *)target)->collInfo.collPosition;
        p[0] = c->x;
        p[1] = c->y;
        p[2] = c->z;
    }
    else if (target == NULL && rndXrPickPointValid)
    {
        p[0] = rndXrPickPoint.x;
        p[1] = rndXrPickPoint.y;
        p[2] = rndXrPickPoint.z;
    }
    else
    {   // on the ray at the HUD's distance, LOCAL (scaled) -> world: inverse of the look-at
        const GLfloat *m = (const GLfloat *)&rndXrLookAtMatrix;
        GLfloat q[3];
        real32 dist = xrHudDistance() * scale;
        sdword j;
        for (j = 0; j < 3; j++)
        {
            q[j] = origin[j] + dir[j] * dist - m[12 + j];
        }
        for (j = 0; j < 3; j++)
        {
            p[j] = m[j * 4 + 0] * q[0] + m[j * 4 + 1] * q[1] + m[j * 4 + 2] * q[2];
        }
    }
    if (!rndXrCardAt(p, -1.0f, mv, proj))
    {
        return;
    }
    x = MAIN_WindowWidth / 2;
    y = MAIN_WindowHeight / 2;
    mouseDrawAt(x, y);
    mouseCursorTextDrawNear(x + RND_XR_CURSOR_TEXT_X, y + RND_XR_CURSOR_TEXT_Y);
}

// A card at world point p facing this eye (2D drawing around the window centre lands there).
bool32 rndXrCardAtWorld(vector *p)
{
    GLfloat o[3], mv[16], proj[16];
    if (rndEyeIndex < 0)
    {
        return FALSE;
    }
    o[0] = p->x;
    o[1] = p->y;
    o[2] = p->z;
    return rndXrCardAt(o, -1.0f, mv, proj);
}

// Like rndXrCardAtWorld, and gives the facing camera's matrices (for selCircleComputeGeneral:
// circles around p come out centred at NDC 0, 0 and sized in the card's NDC).
bool32 rndXrCardAtWorldMatrices(vector *p, hmatrix *modelView, hmatrix *projection)
{
    GLfloat o[3];
    if (rndEyeIndex < 0)
    {
        return FALSE;
    }
    o[0] = p->x;
    o[1] = p->y;
    o[2] = p->z;
    return rndXrCardAt(o, -1.0f, (GLfloat *)modelView, (GLfloat *)projection);
}

// The world point at NDC (x, y) of the last card set up (rndXrOverlayObject, rndXrCardAtWorld...)
void rndXrCardNdcToWorld(real32 x, real32 y, vector *out)
{
    const GLfloat *c = rndXrCardPlane;
    out->x = c[0] * x + c[4] * y + c[12];
    out->y = c[1] * x + c[5] * y + c[13];
    out->z = c[2] * x + c[6] * y + c[14];
}

/*-----------------------------------------------------------------------------
    Name        : rndXrHudPixelToWorld
    Description : Eye pass: the world point where window pixel (x, y) of the UI layer is shown
                  (on the HUD quad, at the focus distance), so a line from there into the scene
                  starts at that 2D point in both eyes.
    Inputs      : camera - the camera drawn (main view or sensors manager: its own scale)
                  x, y - window pixels (the UI layer's, not the eye viewport's)
    Outputs     : out - world coordinates
    Return      : FALSE outside eye passes
----------------------------------------------------------------------------*/
bool32 rndXrHudPixelToWorld(Camera *camera, real32 x, real32 y, vector *out)
{
    const GLfloat *cm = (const GLfloat *)&rndCameraMatrix;     // world -> this eye
    GLfloat local[3], q[4], e[4], view[16];
    real32 scale;
    real32 *w = (real32 *)out;
    sdword j;

    if (rndEyeIndex < 0)
    {
        return FALSE;
    }
    scale = rndXrUnitsPerMetre(camera);
    xrHudPixelLocal(x, y, local);
    q[0] = local[0] * scale;            // LOCAL space scaled to game units
    q[1] = local[1] * scale;
    q[2] = local[2] * scale;
    q[3] = 1.0f;
    xrEyeViewMatrix(rndEyeIndex, scale, view);
    rndXrMatVec(view, q, e);            // this eye's space; the camera matrix is that times
    for (j = 0; j < 3; j++)             // the game camera's look-at, both rigid: invert it
    {
        e[j] -= cm[12 + j];
    }
    for (j = 0; j < 3; j++)
    {
        w[j] = cm[j * 4 + 0] * e[0] + cm[j * 4 + 1] * e[1] + cm[j * 4 + 2] * e[2];
    }
    return TRUE;
}

// The move command's distance readout, next to the destination on a card facing the eye (in the
// window it follows the cursor, which in 3D mode is parked and the same pixel in both eyes).
void rndXrMoveReadoutDraw(Camera *camera)
{
    GLfloat p[3], mv[16], proj[16];

    if (rndEyeIndex < 0 || !(piePointSpecMode == PSM_XY || piePointSpecMode == PSM_Z))
    {
        return;
    }
    p[0] = pieHeightPoint.x;
    p[1] = pieHeightPoint.y;
    p[2] = pieHeightPoint.z;
    if (!rndXrCardAt(p, -1.0f, mv, proj))
    {
        return;
    }
    pieDistanceReadoutTextDraw(MAIN_WindowWidth / 2, MAIN_WindowHeight / 2);
}
#endif

/*-----------------------------------------------------------------------------
    Name        : rndBackgroundRender
    Description : Render the background of a mission sphere
    Inputs      : radius - radius of mission sphere
                  galaxy - pointer to galaxyinfo structure describing background
    Outputs     : renders each segment as a quadrangle about the mission sphere
    Return      : void
----------------------------------------------------------------------------*/
void rndBackgroundRender(real32 radius, Camera* camera, bool32 bDrawStars)
{
    real32 projection[16];
    sdword index;

#if DISABLE_RANDOM_STARS
    bDrawStars = FALSE;
#endif

    glGetFloatv(GL_PROJECTION_MATRIX, projection);
#ifdef HW_ENABLE_XR
    rndXrBackgroundProjection = TRUE;
#endif

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rndPerspective(btgFieldOfView, rndAspectRatio,      //set projection matrix
                    rndNear(camera->clipPlaneNear), camera->clipPlaneFar);
    glMatrixMode(GL_MODELVIEW);

    if (showBackgrounds && gameIsRunning)
    {
        btgRender();
    }

    //draw the stars in the mission sphere
    trClearCurrent();
    glBindTexture(GL_TEXTURE_2D, 0);
    rndTextureEnable(FALSE);
    if (bDrawStars && gameIsRunning)
    {
        bool32 blends, pointSize;
        real32 smallSize = 1.0f, bigSize = 1.0f;
        sdword numSmall = universe.star3dinfo->Num3dStars - NUM_BIG_STARS;

        blends = TRUE;
        pointSize = TRUE;

        if (blends)
        {
            glEnable(GL_POINT_SMOOTH);
            glEnable(GL_BLEND);
            //additively blend only if background are enabled
            rndAdditiveBlends(showBackgrounds);
            if (pointSize && (MAIN_WindowWidth > 1024))
            {
                smallSize = 1.2f;
            }
        }
        if (blends && pointSize)
        {
            switch (MAIN_WindowWidth)
            {
            case 640:
            case 800:
                bigSize = 2.1f;
                break;
            case 1024:
                bigSize = 2.5f;
                break;
            case 1280:
                bigSize = 2.65f;
                break;
            default:
                bigSize = 2.8f;
            }
        }
        glPointSize(smallSize);

        //need to reset the projection matrix
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        rndPerspective(btgFieldOfView, rndAspectRatio,
                        rndNear(camera->clipPlaneNear), camera->clipPlaneFar);

        //the render layer (rlbg.c) draws them from a static buffer
        if (rlBgReady() && rlBgStarsDraw(0, numSmall, smallSize))
        {
            glPointSize(bigSize);
            rlBgStarsDraw(numSmall, NUM_BIG_STARS, bigSize);
        }
        else
        {
            //draw small stars
            glEnableClientState(GL_COLOR_ARRAY);
            glEnableClientState(GL_VERTEX_ARRAY);
            if (useVBO) {
                glBindBuffer(GL_ARRAY_BUFFER, vboStars);
                glColorPointer(4, GL_UNSIGNED_BYTE, 16, 0);
                glVertexPointer(3, GL_FLOAT, 16, (GLubyte*)4);
                glBindBuffer(GL_ARRAY_BUFFER, 0);
            } else {
                glColorPointer(4, GL_UNSIGNED_BYTE, 16, (GLubyte*)stararray);
                glVertexPointer(3, GL_FLOAT, 16, ((GLubyte*)stararray) + 4);
            }
            glDrawArrays(GL_POINTS, 0, numSmall);

            //draw big stars
            glPointSize(bigSize);
            glDrawArrays(GL_POINTS, numSmall, NUM_BIG_STARS);
            glDisableClientState(GL_COLOR_ARRAY);
            glDisableClientState(GL_VERTEX_ARRAY);
        }

        if (blends)
        {
            glDisable(GL_BLEND);
            glDisable(GL_POINT_SMOOTH);
            if (pointSize)
            {
                glPointSize(1.0f);
            }
        }
    }

    rndAdditiveBlends(FALSE);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);
#ifdef HW_ENABLE_XR
    rndXrBackgroundProjection = FALSE;
#endif
}

/*-----------------------------------------------------------------------------
    Name        : rndCameraInside
    Description : decides whether the camera is inside a ship or not
    Inputs      : spaceobj - the object to test
                  camera - the current camera object
    Outputs     :
    Return      : TRUE if camera is inside, FALSE otherwise
----------------------------------------------------------------------------*/
bool32 rndCameraInside(SpaceObj* spaceobj, Camera* camera)
{
    if ((spaceobj->header.flags & SOF_Rotatable) && (spaceobj->header.flags & SOF_Impactable))
    {
        vector dist;
        real32 collspheresize;

        collspheresize = spaceobj->staticinfo->staticCollInfo.collspheresize;
        collspheresize *= collspheresize;

        //sphere test
        vecSub(dist, spaceobj->posinfo.position, camera->eyeposition);
        if (vecMagnitudeSquared(dist) > collspheresize)
        {
            //further away than the bounding sphere, trivially reject
            return FALSE;
        }

        //rect test (final)
        return collCheckRectPoint((SpaceObjRotImp*)spaceobj, &camera->eyeposition);
    }
    else
    {
        return FALSE;
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndInsideShip
    Description : determines whether the camera is inside a ship
    Inputs      : spaceobj - the object to consider
                  camera - current camera object
    Outputs     :
    Return      : TRUE if camera inside, else FALSE
----------------------------------------------------------------------------*/
bool32 rndInsideShip(SpaceObj* spaceobj, Camera* camera)
{
    if (nisIsRunning)
    {
        return FALSE;
    }
    if (bitTest(universe.mainCameraCommand.ccMode,CCMODE_PILOT_SHIP))
    {
        return FALSE;
    }
    return rndCameraInside(spaceobj, camera);
}

/*-----------------------------------------------------------------------------
    Name        : rndShipVisible
    Description : determines if a SpaceObj is within the viewing frustum via
                  a few different means
    Inputs      : spaceobj - the spaceobject to consider
                  camera - current camera object
    Outputs     :
    Return      : TRUE if ship is visible, else FALSE
----------------------------------------------------------------------------*/
bool32 rndShipVisible(SpaceObj* spaceobj, Camera* camera)
{
    vector veye, vobj;

    vecSub(veye, camera->eyeposition, camera->lookatpoint);
    vecSub(vobj, camera->eyeposition, spaceobj->posinfo.position);

    if ((spaceobj->header.flags & SOF_Rotatable) && (spaceobj->header.flags & SOF_Impactable))
    {
        //bbox frustum culling
        StaticCollInfo* sinfo = &spaceobj->staticinfo->staticCollInfo;

        return !clipBBoxIsClipped((real32*)&sinfo->collrectoffset,
                                  sinfo->uplength, sinfo->rightlength,
                                  sinfo->forwardlength);
    }
    else
    {
        //sphere test

        if (spaceobj->header.objtype == OBJ_ShipType)
        {
            //account for ship's radius
            real32 radius = spaceobj->staticinfo->staticCollInfo.approxcollspheresize;
            return (vecDotProduct(veye, vobj) > -radius);
        }
        else
        {
            return (vecDotProduct(veye, vobj) > 0.0f);
        }
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndShipVisibleUsingCoordSys
    Description : calls rndShipVisible after setting up appropriate matrices in the GL
    Inputs      : spaceobj - the spaceobject to consider
                  camera - current camera object
    Outputs     :
    Return      : TRUE if visible, FALSE otherwise
----------------------------------------------------------------------------*/
bool32 rndShipVisibleUsingCoordSys(SpaceObj* spaceobj, Camera* camera)
{
    GLfloat projection[16], modelview[16];
    hmatrix coordMatrixForGL;
    bool32    result;

    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    glGetFloatv(GL_MODELVIEW_MATRIX,  modelview);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rgluPerspective(camera->fieldofview, rndAspectRatio,
                    rndNear(camera->clipPlaneNear), camera->clipPlaneFar);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    rgluLookAt(camera->eyeposition.x, camera->eyeposition.y, camera->eyeposition.z,
               camera->lookatpoint.x, camera->lookatpoint.y, camera->lookatpoint.z,
               camera->upvector.x, camera->upvector.y, camera->upvector.z);

    //TODO(type safety, 2026-04-24): Take SpaceObjRot* as argument instead of SpaceObj*
    hmatMakeHMatFromMat(&coordMatrixForGL, &((SpaceObjRot*)spaceobj)->rotinfo.coordsys);
    hmatPutVectIntoHMatrixCol4(spaceobj->posinfo.position, coordMatrixForGL);
    glMultMatrixf((GLfloat*)&coordMatrixForGL);

    result = rndShipVisible(spaceobj, camera);

    glMatrixMode(GL_PROJECTION_MATRIX);
    glLoadMatrixf(projection);

    glMatrixMode(GL_MODELVIEW_MATRIX);
    glLoadMatrixf(modelview);

    return result;
}

/*-----------------------------------------------------------------------------
    Name        : rndFade
    Description : configures the rendering pipeline for fading ships out of existence
                  at the edge of the renderlist
    Inputs      : spaceobj - the object
                  camera - the camera
    Outputs     :
    Return      : TRUE if the ship is not visible (totally faded), FALSE otherwise
----------------------------------------------------------------------------*/
bool32 rndFade(SpaceObj* spaceobj, Camera* camera)
{
    vector distvec;
    real32 distsqr0, distsqr1, distsqr;
    real32 fadedist, maxdist, mindist;

    // Not sure when and why the 1.3 multiplier was introduced
    // but culling of render objects, based on renderlistLimitSqr, doesn't include this multiplier
    // and hence some objects won't ever fade and just disappear suddenly.
    real32 mult = 1.0f; //1.3f;

    vecSub(distvec, camera->lookatpoint, spaceobj->posinfo.position);
    distsqr0 = vecMagnitudeSquared(distvec);

    vecSub(distvec, camera->eyeposition, spaceobj->posinfo.position);
    distsqr1 = vecMagnitudeSquared(distvec);

    distsqr = (distsqr0 < distsqr1) ? distsqr0 : distsqr1;

    if (spaceobj->header.objtype == OBJ_ShipType)
    {
        switch (((ShipStaticInfo*)spaceobj->staticinfo)->shipclass)
        {
        case CLASS_Mothership:
            fadedist = RENDER_FADE_MOTHERSHIP;
            maxdist  = RENDER_LIMIT_MOTHERSHIP;
            break;
        case CLASS_HeavyCruiser:
            fadedist = RENDER_FADE_HEAVYCRUISER;
            maxdist  = RENDER_LIMIT_HEAVYCRUISER;
            break;
        case CLASS_Carrier:
            fadedist = RENDER_FADE_CARRIER;
            maxdist  = RENDER_LIMIT_CARRIER;
            break;
        case CLASS_Destroyer:
            fadedist = RENDER_FADE_DESTROYER;
            maxdist  = RENDER_LIMIT_DESTROYER;
            break;
        case CLASS_Frigate:
            fadedist = RENDER_FADE_FRIGATE;
            maxdist  = RENDER_LIMIT_FRIGATE;
            break;
        case CLASS_Corvette:
            fadedist = RENDER_FADE_CORVETTE;
            maxdist  = RENDER_LIMIT_CORVETTE;
            break;
        case CLASS_Fighter:
            fadedist = RENDER_FADE_FIGHTER;
            maxdist  = RENDER_LIMIT_FIGHTER;
            break;
        case CLASS_Resource:
            fadedist = RENDER_FADE_RESOURCE;
            maxdist  = RENDER_LIMIT_RESOURCE;
            break;
        case CLASS_NonCombat:
            fadedist = RENDER_FADE_NONCOMBAT;
            maxdist  = RENDER_LIMIT_NONCOMBAT;
            break;
        default:
            fadedist = RENDER_FADE_FRIGATE;     //happy medium
            maxdist  = RENDER_LIMIT_FRIGATE;
        }

        if (((ShipStaticInfo*)spaceobj->staticinfo)->renderlistFade != 0.0f)
        {
            fadedist = ((ShipStaticInfo*)spaceobj->staticinfo)->renderlistFade;
            maxdist  = ((ShipStaticInfo*)spaceobj->staticinfo)->renderlistLimitSqr;
        }

        fadedist *= mult;
        maxdist = mult * fsqrt(maxdist);
    }
    else if (spaceobj->header.objtype == OBJ_DerelictType)
    {
        if (((DerelictStaticInfo*)spaceobj->staticinfo)->renderlistFade != 0.0f)
        {
            fadedist = ((DerelictStaticInfo*)spaceobj->staticinfo)->renderlistFade;
            maxdist  = ((DerelictStaticInfo*)spaceobj->staticinfo)->renderlistLimitSqr;
        }
        else if (spaceobj->header.flags & SOF_BigObject)
        {
            fadedist = RENDER_MAXVIEWABLE_FADE;
            maxdist  = RENDER_MAXVIEWABLE_DISTANCE_SQR;
        }
        else
        {
            fadedist = RENDER_VIEWABLE_FADE;
            maxdist  = RENDER_VIEWABLE_DISTANCE_SQR;
        }

        fadedist *= mult;
        maxdist = mult * fsqrt(maxdist);
    }
    else
    {
        if (spaceobj->header.flags & SOF_BigObject)
        {
            fadedist = mult * RENDER_MAXVIEWABLE_FADE;
            maxdist  = mult * fsqrt(RENDER_MAXVIEWABLE_DISTANCE_SQR);
        }
        else
        {
            fadedist = mult * RENDER_VIEWABLE_FADE;
            maxdist  = mult * fsqrt(RENDER_VIEWABLE_DISTANCE_SQR);
        }
    }

    mindist = maxdist - fadedist;
    fadedist *= fadedist;
    mindist *= mindist;

    real32 fadeAmount = 0.0f;

    if (distsqr < mindist || g_ReplaceHack)
    {
        fadeAmount = 0.0f;
    }
    else if (distsqr < mindist+fadedist)
    {
        fadeAmount = (distsqr - mindist) / fadedist;
    }
    else
    {
        fadeAmount = 1.0f;
    }

    // When the camera eye is far from an object it can happen
    // that the object is rendered further away then the camera far clip plane and
    // gets only partially rendered (if at all). Lets fade out the object gracefully before that happens.
    real32 cameraDistFade = 0.1f * CAMERA_CLIP_FAR;
    real32 cameraDist = fsqrt(distsqr1);
    if (cameraDist > (CAMERA_CLIP_FAR - cameraDistFade))
    {
        fadeAmount = min(1.0f, max(fadeAmount, (cameraDist - (CAMERA_CLIP_FAR - cameraDistFade))/cameraDistFade));
    }

    if (fadeAmount >= 1.0f)
    {
        meshSetFade(1.0f);
        return TRUE;
    }
    else if (fadeAmount > 0.0f)
    {
        meshSetFade(fadeAmount);
        rndAdditiveBlends(FALSE);
    }
    else
    {
        meshSetFade(0.0f);
    }


    return FALSE;
}

void rndUnFade()
{
    meshSetFade(0.0f);
}

/*-----------------------------------------------------------------------------
    Name        : rndRenderAHomeworld
    Description : Special 'world-render' code for drawing planets
    Inputs      : camera - what camera we're rendering from
                  world - what planet we're drawing
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
//TODO(type safety, 2026-04-24): Get rid of these
#define camera ((Camera *)voidCamera)
#define world  ((Derelict *)voidWorld)
void rndRenderAHomeworld(void* voidCamera, void *voidWorld)
{
    real32 planetScale;
    vector *position;
    meshdata *worldMesh;
    hmatrix coordMatrixForGL;
    sdword colorScheme = world->colorScheme;

    planetScale = world->staticinfo->scaleFactor;
    position = &world->obj.posinfo.position;
    worldMesh = (meshdata *)world->staticinfo->common.LOD->level[0].pData;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rndPerspective(btgFieldOfView, rndAspectRatio, rndNear(camera->clipPlaneNear), CAMERA_CLIP_FAR_PLANET);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    hmatMakeHMatFromMat(&coordMatrixForGL,&world->rotatable.rotinfo.coordsys);
    hmatPutVectIntoHMatrixCol4(*position, coordMatrixForGL);
    glMultMatrixf((float *)&coordMatrixForGL);//ship's rotation matrix
    glScalef(planetScale, planetScale, planetScale);

    rndNormalizeEnable(TRUE);
    glDisable(GL_DEPTH_TEST);
    if (!rlMeshWorldRender(&worldMesh->object[0], worldMesh->localMaterial, colorScheme))
    {   // (the render layer draws it natively with the same lighting, rlmesh.c)
        meshObjectRender(&worldMesh->object[0], worldMesh->localMaterial, colorScheme);
    }
    glEnable(GL_DEPTH_TEST);
    rndNormalizeEnable(FALSE);

    glPopMatrix();

    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf((GLfloat*)&rndProjectionMatrix);
    glMatrixMode(GL_MODELVIEW);
}
#undef world
#undef camera

/*-----------------------------------------------------------------------------
    Name        : rndRenderAWorldEffect
    Description : Render an effect in the manner of a homeworld.
    Inputs      : camera - camera we're looking at it from
                  effect - effect we are to render
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void rndRenderAWorldEffect(Camera *camera, Effect *effect)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rndPerspective(btgFieldOfView, rndAspectRatio, rndNear(camera->clipPlaneNear), CAMERA_CLIP_FAR_PLANET);

    glMatrixMode(GL_MODELVIEW);

    rndNormalizeEnable(TRUE);
    glDisable(GL_DEPTH_TEST);

    etgEffectDraw(effect);

    glEnable(GL_DEPTH_TEST);
    rndNormalizeEnable(FALSE);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf((GLfloat*)&rndProjectionMatrix);
    glMatrixMode(GL_MODELVIEW);
}

static real32 lastTime0 = 0.0f;
static real32 lastTime1 = 0.0f;

void rndResetFloatTime(void)
{
    lastTime0 = taskTimeElapsed;
    lastTime1 = taskTimeElapsed;
}

/*-----------------------------------------------------------------------------
    Name        : rndCameraOffset0
    Description : camera offset fn 0
    Inputs      :
    Outputs     :
    Return      : a value to be added to a camera coordinate
----------------------------------------------------------------------------*/
real32 rndCameraOffset0(void)
{
    real32 et;
    static real32 t = 0.0f;

    t += taskTimeElapsed - lastTime0;
    lastTime0 = taskTimeElapsed;

    et = t * CAMERA_FLOAT_SCALAR0;

    return (real32)(sin((real64)et) - cos(0.5f * (real64)et));
}

/*-----------------------------------------------------------------------------
    Name        : rndCameraOffset1
    Description : camera offset fn 1
    Inputs      :
    Outputs     :
    Return      : a value to be added to a camera coordinate
----------------------------------------------------------------------------*/
real32 rndCameraOffset1(void)
{
    real32 et;
    static real32 t = 0.0f;

    t += taskTimeElapsed - lastTime1;
    lastTime1 = taskTimeElapsed;

    et = t * CAMERA_FLOAT_SCALAR1;

    return (real32)(sin((real64)et) + cos(0.5f * (real64)et));
}

/*-----------------------------------------------------------------------------
    Name        : rndScaleCameraOffsets
    Description : apply scaling to the camera float offsets to fudge a slightly
                  more linear falloff with distance
    Inputs      : camera - the camera
                  offset - offsets, 2 of 'em
    Outputs     : scaledOffset - scaled versions of the offsets
    Return      :
----------------------------------------------------------------------------*/
void rndScaleCameraOffsets(real32 *scaledOffset, Camera* camera, real32* offset)
{
    real32 dist;

    dist = camera->distance * CAMERA_FLOAT_DIST_SCALAR;
    if (dist > 1.0f)
    {
        scaledOffset[0] = offset[0] * dist;
        scaledOffset[1] = offset[1] * dist;
        scaledOffset[2] = offset[2] * dist;
    }
    else
    {
        scaledOffset[0] = offset[0];
        scaledOffset[1] = offset[1];
        scaledOffset[2] = offset[2];
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndDockScalar
    Description : returns a value [0..1] indicating the amount of docking light
                  being received
    Inputs      : ship - ship to light
                  dockship - the ship that 'ship' is docking with
                  nearVal, farVal - range of light
    Outputs     :
    Return      : scalar [0..1] indicating amount of light being received
----------------------------------------------------------------------------*/
real32 rndDockScalar(Ship* ship, Ship* dockship, real32 nearVal, real32 farVal)
{
    vector veclen;
    real32 dist;

    vecSub(veclen, dockship->obj.posinfo.position, ship->obj.posinfo.position);
    dist = fsqrt(vecMagnitudeSquared(veclen));
    if (dist < nearVal) dist = nearVal;
    if (dist > farVal)  dist = farVal;
    dist -= nearVal;
    dist /= (farVal - nearVal);
    return 1.0f - dist;
}

/*-----------------------------------------------------------------------------
    Name        : rndDrawAsteroid0
    Description : renders asteroid0's (small asteroids that provide visible
                  structure to a level)
    Inputs      : n - number of points to render
    Outputs     : displays the asteroid0Data list
    Return      :
----------------------------------------------------------------------------*/
void rndDrawAsteroid0(sdword n)
{
    sdword  index;
    color   c;
    vector* v;
    bool32  imm;

    glPointSize(2.0f);
    RL_IMM_BEGIN(imm, GL_POINTS, FALSE);    // (the render layer's queue, rlpart.c)
    for (index = 0; index < n; index++)
    {
        c = asteroid0Data[index].c;
        v = asteroid0Data[index].position;
        RL_IMM_COLOR3UB(imm, colRed(c), colGreen(c), colBlue(c));
        RL_IMM_VERTEX3FV(imm, v);
    }
    RL_IMM_END(imm);
    glPointSize(1.0f);
}

/*-----------------------------------------------------------------------------
    Name        : rndPreRenderDebugStuff
    Description : A bunch of debug stuff from the beginning of the render
                    function.
    Inputs      : camera - same as parameter to rndMainViewRender
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void rndPreRenderDebugStuff(Camera *camera)
{
#if GUN_TUNE_MODE
    if (gunTuningMode && (selSelected.numShips == 1))
    {
        if (keyIsStuck(INSERTKEY))
        {
            tuningGun++;

            keyClearSticky(INSERTKEY);
        }
    }
#endif

#if LOD_PRINT_DISTANCE
    if (keyIsStuck(INSERTKEY))
    {
        if (rndLOD < 10)
        {
            rndLOD++;
            dbgMessagef("Level of detail = %d", rndLOD);
        }
        keyClearSticky(INSERTKEY);
    }
    if (keyIsStuck(HOMEKEY))
    {
        if (rndLOD > 0)
        {
            rndLOD--;
            dbgMessagef("Level of detail = %d", rndLOD);
        }
        keyClearSticky(HOMEKEY);
    }
    if (keyIsStuck(DELETEKEY))
    {
        lodDrawingMode ^= TRUE;
        if (selSelected.numShips == 1)
        {
            vector length;

            length.x = camera->eyeposition.x - selSelected.ShipPtr[0]->obj.posinfo.position.x;
            length.y = camera->eyeposition.y - selSelected.ShipPtr[0]->obj.posinfo.position.y;
            length.z = camera->eyeposition.z - selSelected.ShipPtr[0]->obj.posinfo.position.z;
            dbgMessagef("Camera distance = %f", vecMagnitudeSquared(length));
        }
        else
        {
            dbgMessagef("Please select one and only one object for LOD tuning.");
        }
        keyClearSticky(DELETEKEY);
    }
    if (keyIsStuck(ENDKEY))
    {
        lodTuningMode ^= TRUE;
        dbgMessagef("LOD tuning %s", lodTuningMode ? "ON" : "OFF");
        keyClearSticky(ENDKEY);
    }
#endif
#if RND_XYZ
    if (keyIsStuck(RND_XYZKey))
    {
        keyClearSticky(RND_XYZKey);
        rndXYZPrint ^= TRUE;
    }
#endif //RND_XYZ
}

/*-----------------------------------------------------------------------------
    Name        : rndPostRender3DStuff
    Description : Post-object rendering of 3D debugging stuff
    Inputs      : camera - same as parameter to rndMainViewRender
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndPostRenderDebug3DStuff(Camera *camera)
{
#if NIS_DRAW_CAMERA
    if (nisIsRunning && nisCamera != NULL && nisCamera != camera)
    {                                                       //if we should draw the NIS camera
        vector upVector = nisCamera->eyeposition;
        vector cameraVector;
        static bool32 flashFlag;

        rndLightingEnable(FALSE);
        vecSub(cameraVector, nisCamera->lookatpoint, nisCamera->eyeposition);
        vecMultiplyByScalar(cameraVector, 200);
        vecAdd(cameraVector, cameraVector, nisCamera->lookatpoint);
        primLine3(&nisCamera->eyeposition, &cameraVector, flashFlag ? colWhite : colFuscia);
        vecScalarMultiply(upVector, nisCamera->upvector, 200);
        vecAdd(upVector, nisCamera->eyeposition, upVector);
//        upVector.z -= ABS(nisCamera->eyeposition.z - cameraVector.z) +
//            ABS(nisCamera->eyeposition.y - cameraVector.y);
        primLine3(&nisCamera->eyeposition, &upVector, colWhite);
//      if (selSelected.numShips > 0)
//      {
//          primLine3(&nisCamera->eyeposition, &selSelected.ShipPtr[0]->obj.posinfo.position, flashFlag ? colWhite : colFuscia);
//      }
        flashFlag ^= TRUE;
    }
#endif
}


#if DEBUG_FONT_CHECK_SPECIAL
fonthandle testing=1;
extern fontregistry frFontRegistry[FR_NumberFonts];
#endif

/*-----------------------------------------------------------------------------
    Name        : rndPostRenderDebug2DStuff
    Description : Post-object rendering of 2D debug stuff
    Inputs      : camera - same as parameter to rndMainViewRender
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndPostRenderDebug2DStuff(Camera *camera)
{
#if LOD_PRINT_DISTANCE
    if (lodDrawingMode && selSelected.numShips == 1)
    {
        vector length;
        vector shippos = selSelected.ShipPtr[0]->impactable.collInfo.collPosition;
        sdword nCurrentLOD;

        if (!lodTuningMode)
        {
            nCurrentLOD = selSelected.ShipPtr[0]->obj.currentLOD;
        }
        else
        {
            nCurrentLOD = rndLOD;
        }

        vecSub(length,camera->eyeposition,shippos);

        fontPrintf(0, MAIN_WindowHeight - fontHeight(" ") - 1, colWhite,
                   "Current LOD = %d, distance = %f, x = %.1f y = %.1f z = %.1f",
                   nCurrentLOD, vecMagnitudeSquared(length),shippos.x,shippos.y,shippos.z);
    }
#endif
#if GUN_TUNE_MODE
    if (gunTuningMode && (selSelected.numShips == 1))
    {
        gunTuneGun(selSelected.ShipPtr[0]);
    }
#endif

#if RND_SCALECAP_TWEAK
    fontPrint(0, 0, colWhite, scaleCapString);
#endif

#if SHOW_TRAIL_STATS
    {
        char buf[256];
        static lastUpdated;
        static lastNotUpdated;

        if (trailsUpdated == 0)
        {
            sprintf(buf, "ren %3d up %3d not %3d",
                    trailsRendered, lastUpdated, lastNotUpdated);
        }
        else
        {
            sprintf(buf, "ren %3d up %3d not %3d",
                    trailsRendered, trailsUpdated, trailsNotUpdated);
            lastUpdated = trailsUpdated;
            lastNotUpdated = trailsNotUpdated;
        }

        fontPrint(0, 32, colWhite, buf);
        trailsUpdated = trailsNotUpdated = 0;

        {
            extern sdword bTrailRender, bTrailDraw;

            sprintf(buf, "render %d draw %d", bTrailRender, bTrailDraw);
            fontPrint(0, 48, colWhite, buf);

            if (keyIsHit(SHIFTKEY))
            {
                if (keyIsHit(NINEKEY)) bTrailRender = 1;
                if (keyIsHit(ZEROKEY)) bTrailDraw = 1;
            }
            else
            {
                if (keyIsHit(NINEKEY)) bTrailRender = 0;
                if (keyIsHit(ZEROKEY)) bTrailDraw = 0;
            }
        }
    }
#endif

#if USE_RND_HINT
    {
        char buf[32];
        switch (rndHint)
        {
        case 0:
            sprintf(buf, "hint [default]");
            break;
        case 1:
            sprintf(buf, "hint [on]");
            break;
        case 2:
            sprintf(buf, "hint [off]");
            break;
        default:
            sprintf(buf, "hint [?]");
        }
        fontPrint(MAIN_WindowWidth - fontWidth(buf), fontHeight(buf), colWhite, buf);
    }
#endif

#if RND_FOV_TWEAK
    if (keyIsHit(NINEKEY))
    {
        btgFieldOfView -= btgFieldOfViewDelta;
        sprintf(fovString, "fov = %f", btgFieldOfView);
    }
    if (keyIsHit(ZEROKEY))
    {
        btgFieldOfView += btgFieldOfViewDelta;
        sprintf(fovString, "fov = %f", btgFieldOfView);
    }
    fontPrint(MAIN_WindowWidth - fontWidth(fovString), 0, colWhite, fovString);
#endif //RND_FOV_TWEAK

#if RND_SCALECAP_TWEAK
    if (keyIsHit(RND_CapScaleCapKey))
    {
        if (keyIsHit(CONTROLKEY))
        {
            RND_CAPSCALECAP_STATS = TRUE;
        }
        else
        {
            RND_CAPSCALECAP_STATS = FALSE;
        }
    }
    if (RND_CAPSCALECAP_STATS)
    {
        rndCapScaleCapStatsTaskFunction();
    }
#endif //RND_SCALECAP_TWEAK

#if DEBUG_RND_DOCK_LIGHT_TWEAK
    if (selSelected.numShips == 1)
    {
        Ship* ship = selSelected.ShipPtr[0];
        if (ship->dockvars.reserveddocking != -1 &&
            ship->dockvars.dockship != NULL)
        {
            vector veclen;
            real32 dist;
            Ship* dockship;
            char string[64];

            dockship = ship->dockvars.dockship;
            vecSub(veclen, ship->obj.posinfo.position, dockship->obj.posinfo.position);
            dist = fsqrt(vecMagnitudeSquared(veclen));
            sprintf(string, "%0.2f m", dist);
            fontPrint(0, 0, colWhite, string);
        }
    }
#endif

#if RND_FRAME_RATE
    if (rndDisplayFrameRate)
    {
        char   string[256];
#if DEBUG_VERBOSE_SHIP_STATS
        sdword i;
#endif
        extern sdword trTextureChanges, trAvoidedChanges;

        sprintf(string, "(%d . %d) (%u) . %u",
                trTextureChanges, trAvoidedChanges,
                alodGetPolys(), meshRenders);

        trTextureChanges = 0;
        trAvoidedChanges = 0;

        meshRenders = 0;
        fontPrint(MAIN_WindowWidth - fontWidth(string), 0, colWhite, string);
#if DEBUG_VERBOSE_SHIP_STATS
        for (i = 0; i < 5; i++)
        {
            sprintf(string, "%d: %d / %d", i, shipsAtLOD[i], polysAtLOD[i]);
            shipsAtLOD[i] = 0;
            polysAtLOD[i] = 0;
            fontPrint(MAIN_WindowWidth - fontWidth(string), (i+1)*fontHeight(string), colWhite, string);
        }
#endif
#if DEBUG_DISPLAY_LOD_SCALE
        sprintf(string, "scale %f", lodScaleFactor);
        fontPrintf(0, fontHeight(string), colWhite, string);
#endif
        if (alodGetPanic())
        {
            sprintf(string, "PANIC!");
            fontPrint((MAIN_WindowWidth - fontWidth(string)) / 2, 0, colRGB(255,0,0), string);
        }

        if (universe.mainCameraCommand.currentCameraStack->focus.numShips == 1)
        {
            Ship* ship = universe.mainCameraCommand.currentCameraStack->focus.ShipPtr[0];
            vector veclen;
            real32 dist;

//            vecSub(veclen, ship->obj.posinfo.position, camera->eyeposition);
            vecSub(veclen, ship->impactable.collInfo.collPosition, camera->eyeposition);
            dist = fsqrt(vecMagnitudeSquared(veclen));
            sprintf(string, "dist %0.2f m", dist);
            fontPrint((MAIN_WindowWidth - fontWidth(string)) / 2,
                      fontHeight(" "),
                      colWhite, string);
        }
    }
#endif
#if MEM_STATISTICS
        if (memStatsLogging)
        {
            sdword y = 0, x = 0, maxWidth = 0, width, index;
            fontPrint(0, y, colWhite, memStatString);
            for (index = 0; index < MS_NumberCookieNames; index++)
            {
                if (memStatsCookieNames[index].outputString[0] == 0)
                {
                    continue;
                }
                y += fontHeight(" ") + 1;
                width = fontWidth(memStatsCookieNames[index].outputString);
                maxWidth = max(maxWidth, width);
                if (y >= MAIN_WindowHeight)
                {
                    y = fontHeight(" ") + 1;
                    x += maxWidth + 1;
                    maxWidth = 0;
                    if (x > MAIN_WindowWidth)
                    {
                        break;
                    }
                }
                fontPrint(x, y, colWhite, memStatsCookieNames[index].outputString);
            }
        }
#endif
#if DEM_CHECKSUM
    if (demChecksumError)
    {
        fontPrint(2, MAIN_WindowHeight - 60, colWhite, demChecksumString);
    }
#endif

#if DEBUG_FONT_CHECK_SPECIAL
    fontMakeCurrent(testing);
    fontPrint(10,50,colWhite,"����������������������������������������������������������������");

    if ((keyIsStuck(CONTROLKEY)) && (keyIsHit(SHIFTKEY)))
    {
        testing--;
        if (testing < 1) testing = 1;
        keyClearSticky(CONTROLKEY);
    }
    else if (keyIsStuck(CONTROLKEY))
    {
        testing++;
        if (frFontRegistry[testing].name == NULL)
        {
            testing--;
        }
        keyClearSticky(CONTROLKEY);
    }

#endif

    trkTrackValuesDisplay();
}

/*-----------------------------------------------------------------------------
    Name        : rndMainViewRenderNothingFunction
    Description : Don't do anything; just return.  For when something else is
                    already rendering the screen.
    Inputs      : camera - it's not even used
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void rndMainViewRenderNothingFunction(Camera *camera)
{
    return;
}

/*-----------------------------------------------------------------------------
    Name        : rndMainViewAllButRenderFunction
    Description : Compute selection info for space obj's but don't render them
    Inputs      :
    Outputs     :
    Return      :
    Note        : Because this function mirrors much of the functionality of
                    rndMainViewRenderFunction, any drastic changes to
                    rndMainViewRenderFunction will have to be made this function.
----------------------------------------------------------------------------*/
void rndMainViewAllButRenderFunction(Camera *camera)
{
    ;
}

enum WhetherToDraw {
    Draw = 1,
    DontDraw = 0,
};

static enum WhetherToDraw onRenderEffect(Effect* effect) {
    SpaceObj* effectowner = (SpaceObj*)effect->owner;
    if (effectowner == NULL) return Draw;
    if (effectowner->header.objtype != OBJ_BulletType) return Draw;

    // effect is owned by a bullet
    Bullet* bullet = (Bullet*)effectowner;
    if (bullet->bulletType == BULLET_Beam && bullet->timelived <= UNIVERSE_UPDATE_PERIOD) {
        return DontDraw;
    }

    if (bullet->bulletType != BULLET_Laser) return Draw;

    /** Effect is owned by a defense fighter laser beam
     *
     * If we are rendering the nozzle flash effect, we can't know if the owner is still valid, so just skip to drawing
     * and let the beam effect do the dereferencing for length adjustments (plus, we wouldn't want to do that twice).
     *
     * Gitlab #30 "Segfault on defense fighter laser" - Thibault Lemaire - 2024-04-10 - 3 of 3
     */
    if (bullet->effect != effect) return Draw;

    // Effect is the laser beam
    // bullet update 'feature' to draw laser to bullet
    defenseFighterAdjustLaser(bullet);

    // TODO: What length problem?
    // Comment from 1997: "luke suggested fix to laser length problem"
    etgEffectUpdate(effect, 0.0f);

    return Draw;
}

/*-----------------------------------------------------------------------------
    Name        : rndMainViewRenderFunction
    Description : Render a mission sphere as referenced by a specific camera.
    Inputs      : camera - pointer to a camera structure which includes a
                    mission sphere.
    Outputs     : ??
    Return      : void
    Note        : Because much of the functionality of this function is mirrored
                    in rndMainViewAllButRenderFunction, any drastic changes to
                    rndMainViewRenderFunction will have to be made to
                    rndMainViewAllButRenderFunction.
----------------------------------------------------------------------------*/
/* 4b-11 profiling inside the eye passes (see xrPerfAdd) */
#ifdef HW_ENABLE_XR
#define RND_PERF_START(t)       Uint64 t = rndEyeIndex >= 0 ? SDL_GetPerformanceCounter() : 0
#define RND_PERF_STOP(slot, t)  if (rndEyeIndex >= 0) xrPerfAdd(slot, SDL_GetPerformanceCounter() - (t))
#define RND_PERF_COUNT(slot, n) if (rndEyeIndex >= 0) xrPerfCount(slot, n)
#else
#define RND_PERF_START(t)
#define RND_PERF_STOP(slot, t)
#define RND_PERF_COUNT(slot, n)
#endif

/*-----------------------------------------------------------------------------
    Name        : rndShipMeshPrepass
    Description : Render layer batching (3B stage C-3): before the render list loop,
                  draw the meshes of the plain opaque ships (not cloaked, fading, hit,
                  docking, in hyperspace, or with the camera inside), queued in rlmesh.c
                  and drawn per ship type. The loop then skips those meshes and draws the
                  rest as before. Mirrors the ship case of the loop up to the mesh; what
                  it computes again there (LOD, selection circle) comes out the same.
----------------------------------------------------------------------------*/
extern bool32 bFade;

static void rndShipMeshPrepass(Camera *camera)
{
    Node *objnode;

    if (!rlMeshBatchBegin())
    {
        return;
    }
    for (objnode = universe.RenderList.head; objnode != NULL; objnode = objnode->next)
    {
        SpaceObj *spaceobj = (SpaceObj *)listGetStructOfNode(objnode);
        Ship *ship;
        ShipStaticInfo *info;
        ShipSinglePlayerGameInfo *ssinfo;
        lod *level;
        hmatrix coordMatrixForGL;

        if (spaceobj->header.objtype != OBJ_ShipType)
        {
            continue;
        }
        ship = (Ship *)spaceobj;
        info = (ShipStaticInfo *)ship->staticinfo;
        ssinfo = ship->shipSinglePlayerGameInfo;
        if (info->common.LOD == NULL ||
            bitTest(ship->header.flags, SOF_Cloaked) ||
            taskTimeElapsed - ship->targetable.flashtimer < FLASH_TIMER ||                  // hit: g_ReplaceHack
            (ssinfo != NULL && ssinfo->shipHyperspaceState != SHIPHYPERSPACE_NONE) ||
            (ship->dockvars.reserveddocking != -1 && ship->dockvars.dockship != NULL))      // dock light
        {
            continue;
        }
        level = lodLevelGet((void *)spaceobj, &camera->eyeposition, &ship->impactable.collInfo.collPosition);
        if ((level->flags & LM_LODType) != LT_Mesh)
        {
            continue;
        }

        glPushMatrix();
        selCircleCompute(&rndCameraMatrix, &rndProjectionMatrix, &ship->targetable);    // selCameraSpace
        hmatMakeHMatFromMat(&coordMatrixForGL, &ship->rotatable.rotinfo.coordsys);
        hmatPutVectIntoHMatrixCol4(spaceobj->posinfo.position, coordMatrixForGL);
        glMultMatrixf((float *)&coordMatrixForGL);
        shPushLightMatrix(&coordMatrixForGL);
        if (selCameraSpace.z < 0.0f && info->scaleCap != 0.0f)
        {
            real32 scaleFactor = 1.0f - selCameraSpace.z * info->scaleCap;
            glScalef(scaleFactor, scaleFactor, scaleFactor);
        }
#if SO_CLOOGE_SCALE
        if (info->scaleFactor != 1.0f)
        {
            glScalef(info->scaleFactor, info->scaleFactor, info->scaleFactor);
        }
#endif
        if (rndShipVisible(spaceobj, camera) && !rndFade(spaceobj, camera) && !bFade &&
            !rndInsideShip(spaceobj, camera))
        {
            rlMeshBatchShip(ship);
            if (ship->bindings != NULL)
            {
                meshRenderShipHierarchy(ship->bindings, ship->obj.currentLOD, (meshdata *)level->pData,
                                        ship->colorScheme);
            }
            else
            {
                meshRender((meshdata *)level->pData, ship->colorScheme);
            }
            rlMeshBatchShip(NULL);
        }
        rndUnFade();
        shPopLightMatrix();
        glPopMatrix();
    }
    rlMeshBatchEnd();
}

#ifdef HW_ENABLE_XR
/*-----------------------------------------------------------------------------
    Name        : rndXrLodScaleUpdate
    Description : LOD in the headset. The game picks a ship's level of detail by its distance
                  from the camera (lodLevelGet: squared distance against the LOD table times
                  lodScaleFactor). Two things made ships drop to their crude meshes while still
                  tens of pixels big in the headset:
                  - auto-LOD (AutoLOD.c) lowers lodScaleFactor until the polygons drawn fit the
                    options' detail budget (22 * detail, 1892 at the default 86: a 1999
                    graphics card's), so in any sizeable fleet it sits at its minimum, 0.1
                    (switch distances x0.32). The headset isn't limited by polygons (it is CPU
                    bound per ship), so the eyes use the factor's largest value instead.
                  - the table is tuned for the flat view: the window's height over the camera's
                    vertical field of view. The eyes see the same angles (the eye is at the
                    camera, at any world scale) with more pixels per radian (x1.18 on Quest 3),
                    so the distances are scaled by that ratio (squared: the table holds squared
                    distances) and a ship switches at the same size in headset pixels.
                  debug.hw.xrlod (Android property, read twice a second): 0 = the flat game's
                  LOD, 1 = pixel ratio only (auto-LOD kept), 2 = both (default).
    Inputs      : camera - the main view's camera (an eye or UI pass), NULL: flat LOD
----------------------------------------------------------------------------*/
static void rndXrLodScaleUpdate(Camera *camera)
{
    static Uint32 next = 0;
    static sdword mode = 2;
    float t[4];
    int eyeWidth, eyeHeight;
    real32 flatPixels, eyePixels, base;
    Uint32 now = SDL_GetTicks();

#ifdef __ANDROID__
    if (now >= next)
    {
        char value[PROP_VALUE_MAX];
        next = now + 500;
        mode = __system_property_get("debug.hw.xrlod", value) > 0 ? atoi(value) : 2;
    }
#endif
    if (camera == NULL || mode == 0)
    {
        lodXrScaleFactor = 0.0f;
        return;
    }
    // pixels per unit of tangent at the view's centre: the flat window, the eye's recommended
    // size (not the XR menu's eye resolution, which only trades sharpness for speed).
    // alodGetMax(): auto-LOD's largest factor (AutoLOD.script), the one it uses with noLOD.
    flatPixels = (real32)MAIN_WindowHeight / 2.0f / (real32)tan(DEG_TO_RAD(camera->fieldofview) / 2.0f);
    xrEyeMaxSize(&eyeWidth, &eyeHeight);
    xrEyeFrustum(0, t);
    eyePixels = (real32)eyeHeight / (t[3] - t[2]);
    base = mode == 2 ? alodGetMax() : lodScaleFactor;
    lodXrScaleFactor = base * (eyePixels * eyePixels) / (flatPixels * flatPixels);
}
#endif

void rndMainViewRenderFunction(Camera *camera)
{
    Node *objnode;
    SpaceObj *spaceobj;
    udword i,numstars;
    Star3d *star;
//    hvector cameraSpace, eyeSpace;
    vector to;
    lod *level;
    ShipStaticInfo *shipStaticInfo;
    sdword playerIndex;
    hmatrix coordMatrixForGL;
    // matrix scaledMatrix;
    // real32 scaleFactor;
    // meshdata *worldMesh;
    static sdword shipTrails;
#if SHOW_TRAIL_STATS
    extern sdword trailsUpdated, trailsNotUpdated;
#endif
    extern sdword trailsRendered;
    sdword colorScheme;
    bool32 displayEffect = FALSE;

    sdword asteroid0Count;

    real32 scaledOffset[3];
    static real32 cameraOffset[3] = {0.0f, 0.0f, 0.0f};
    static bool32   cameraFloating = FALSE;
    // Stereo UI layer pass (4b-11): its pixels are masked anyway; only run what the 2D layer
    // and picking need (selection circles and their scaling, LODs, the move disc callback),
    // not the drawing itself, which costs as much CPU as an eye pass.
    bool32 noDraw = rndUiLayerPass;

#ifdef HW_ENABLE_XR
    rndXrLodScaleUpdate(rndEyeIndex >= 0 || rndUiLayerPass ? camera : NULL);
#endif

#ifdef HW_ENABLE_XR
    if (!rndXrPicking)      // (picking: the pick camera pass after the UI pass sets it)
#endif
    mouseCursorObjPtr  = NULL;               //Falko: got an obscure crash where mouseCursorObjPtr was mangled, will this work?

    dbgAssertOrIgnore(camera != NULL); //verify parameters

#if 0   /* Bink stuff... */
    if (!binkDonePlaying)
    {                               //!!! can be cleaned up using the render function pointer
        return;
    }
#endif

    primModeClear2();                                       //go to 3D rendering mode

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    rndPerspective(rndMainViewFieldOfView(camera), rndAspectRatio,  //set projection matrix
                    rndNear(camera->clipPlaneNear), camera->clipPlaneFar);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    if (gameIsRunning && !nisIsRunning && piePointSpecMode == PSM_Idle && !universePause)
    {
        if (!cameraFloating)
        {
            rndResetFloatTime();
        }
        cameraFloating = TRUE;
    }
    else
    {
        cameraFloating = FALSE;
        if (nisIsRunning)
        {
            cameraOffset[0] = cameraOffset[1] = cameraOffset[2] = 0.0f;
        }
    }

    if (bitTest(universe.mainCameraCommand.ccMode,CCMODE_PILOT_SHIP))
    {
        cameraFloating = FALSE;
        cameraOffset[0] = cameraOffset[1] = cameraOffset[2] = 0.0f;
    }

    if (cameraFloating && !debugScreenshots)
    {
        cameraOffset[0] = CAMERA_FLOAT_OFFSET_SCALAR0 * rndCameraOffset0();
        cameraOffset[1] = CAMERA_FLOAT_OFFSET_SCALAR1 * rndCameraOffset1();
        cameraOffset[2] = (0.5f * cameraOffset[0]) + (0.5f * cameraOffset[1]);
    }
    rndScaleCameraOffsets(scaledOffset, camera, cameraOffset);
    rndEyeViewApply(camera, FALSE);
    rgluLookAt(camera->eyeposition.x + scaledOffset[2],
               camera->eyeposition.y + scaledOffset[0],
               camera->eyeposition.z + scaledOffset[1],
               camera->lookatpoint.x, camera->lookatpoint.y, camera->lookatpoint.z,
               camera->upvector.x, camera->upvector.y, camera->upvector.z);
    //get local copy of matrices
    glGetFloatv(GL_MODELVIEW_MATRIX, (GLfloat *)(&rndCameraMatrix));
    glGetFloatv(GL_PROJECTION_MATRIX, (GLfloat *)(&rndProjectionMatrix));

    //position light(s) in world
    lightPositionSet();

    rndPreRenderDebugStuff(camera);

    //!!! should this be here?  It does not sound like it.
    if (feRenderEverything)
    {
        glClear(GL_COLOR_BUFFER_BIT);
        feRenderEverything = FALSE;
    }

//draw the texture-mapped background
#if RND_BACKGROUND_STATIC
    glPushMatrix();
        if (rndEyeIndex >= 0)
        {   // the background is at infinity: eye rotation only, no head-movement parallax
            glLoadIdentity();
            rndEyeViewApply(camera, TRUE);
            rgluLookAt(camera->eyeposition.x + scaledOffset[2],
                       camera->eyeposition.y + scaledOffset[0],
                       camera->eyeposition.z + scaledOffset[1],
                       camera->lookatpoint.x, camera->lookatpoint.y, camera->lookatpoint.z,
                       camera->upvector.x, camera->upvector.y, camera->upvector.z);
        }
        glTranslatef(camera->eyeposition.x, camera->eyeposition.y, camera->eyeposition.z);
#endif
        primErrorMessagePrint();

        numstars=universe.star3dinfo->Num3dStars;
        if (stararray == NULL)
        {
            c4ub_v3f* ptr;

            stararray = (c4ub_v3f*)memAlloc(numstars * sizeof(c4ub_v3f), "stararray", NonVolatile);

            ptr = stararray;
            for (i = 0, star = universe.star3dinfo->Stars; i < numstars; i++, star++, ptr++)
            {
                ptr->c[0] = star->r;
                ptr->c[1] = star->g;
                ptr->c[2] = star->b;
                ptr->c[3] = 200;
                ptr->v[0] = star->position.x;
                ptr->v[1] = star->position.y;
                ptr->v[2] = star->position.z;
            }

            rlBgStarsSet(stararray, numstars);          // the render layer's copy (rlbg.c)
            if (useVBO) {
                glGenBuffers(1, &vboStars);
                glBindBuffer(GL_ARRAY_BUFFER, vboStars);
                glBufferData(GL_ARRAY_BUFFER, numstars * sizeof(c4ub_v3f), stararray, GL_STATIC_DRAW);
                glBindBuffer(GL_ARRAY_BUFFER, 0);
                memFree(stararray);
            }
        }

        rndLightingEnable(FALSE);                           //stars are self-illuminated
        primErrorMessagePrint();
        glDisable(GL_DEPTH_TEST);                           //and infinitely far away
        primErrorMessagePrint();
        RND_PERF_START(perfBg);
        if (noDraw)
        {
            ;
        }
        else if (singlePlayerGame && spGetCurrentMission() == MISSION_13_THE_KAROS_GRAVEYARD)
        {
            // third arg = draw stars => don't draw stars at Karos graveyard since the large
            // hulks would obscure them but if we're not drawing backgrounds for performance
            // reasons anyway, then draw stars to provide player with orientation reference
            rndBackgroundRender(BG_RADIUS, camera, !showBackgrounds);
        }
        else
        {
            rndBackgroundRender(BG_RADIUS, camera, TRUE);
        }
        RND_PERF_STOP(XRPERF_EYE_BG, perfBg);

        rndTextureEnvironment(RTE_Modulate);
        glEnable(GL_DEPTH_TEST);                            //re-enable depth test
        primErrorMessagePrint();
        rndLightingEnable(TRUE);                            //and lighting
        primErrorMessagePrint();
#if RND_BACKGROUND_STATIC
    glPopMatrix();
#endif
#if !LIGHT_PLAYER_COLORS
//    lightDefaultLightSet();
    lightSetLighting();
#endif

    //render all worlds in the universe
    RND_PERF_START(perfWorlds);
    for (i = 0; i < UNIV_NUMBER_WORLDS && !noDraw; i++)
    {
        if (universe.world[i] != NULL)
        {                                                   //if this one defined
            if (universe.world[i]->header.objtype == OBJ_DerelictType)
            {                                               //if it's a derelict
                rndRenderAHomeworld(camera, universe.world[i]);
            }
            else
            {                                               //else it must be a world effect
                dbgAssertOrIgnore(universe.world[i]->header.objtype == OBJ_EffectType);
                rndRenderAWorldEffect(camera, (Effect *)universe.world[i]);
            }
        }
        else
        {                                                   //stop processing worlds
            break;
        }
    }
    RND_PERF_STOP(XRPERF_EYE_OBJECTS, perfWorlds);
    if (rndPreObjectCallback != NULL)
    {                                                       //render the pre-object callback if needed
        rendercallback rc = rndPreObjectCallback;
        rndPreObjectCallback = NULL;
        rc();
    }

#if PIE_MOVE_NEARTO
    //clear out the 'move near to' info
    selClosestTarget = NULL;
    selClosestDistance = SDWORD_Max;
#endif //PIE_MOVE_NEARTO

    trailsRendered = shipTrails = 0;
    if (!noDraw)
    {   // (auto-LOD counts the polygons drawn: the eye passes only)
        alodSetPolys(0);
    }

    if (!noDraw)
    {
        RND_PERF_START(perfPrepass);
        rndShipMeshPrepass(camera);
        RND_PERF_STOP(XRPERF_EYE_SHIPS, perfPrepass);
        rlPartDefer(TRUE);      // sprites and trails queued until something else draws (rlpart.c)
    }

    objnode = universe.RenderList.head;

    while (objnode != NULL)
    {
        spaceobj = (SpaceObj *)listGetStructOfNode(objnode);
        dbgAssertOrIgnore(spaceobj->renderlink.belongto != NULL);

        g_WireframeHack = FALSE;

        switch (spaceobj->header.objtype)
        {
            case OBJ_BulletType:                            //type bullet
                if (((Bullet *)spaceobj)->effect == NULL && !noDraw)
                {
                    RND_PERF_START(perfBullet);                                           //if there is no effect for this bullet
                    rndLightingEnable(FALSE);               //draw default line
                    rndTextureEnable(FALSE);
                    if(((Bullet *)spaceobj)->bulletType == BULLET_Laser)
                    {   //bullet update 'feature' to draw laser to bullet
                        defenseFighterAdjustLaser(((Bullet *)spaceobj));
                    }
                    else if (((Bullet *)spaceobj)->bulletType == BULLET_Beam)
                    {
                        if(((Bullet *)spaceobj)->timelived <= UNIVERSE_UPDATE_PERIOD)
                        {
                            goto dontdraw;
                        }
                    }
                    vecAdd(to,spaceobj->posinfo.position,((Bullet *)spaceobj)->lengthvec);
                    primLine3(&spaceobj->posinfo.position, &to, ((Bullet *)spaceobj)->bulletColor);
dontdraw:
                    rndLightingEnable(TRUE);
                    RND_PERF_STOP(XRPERF_EYE_BULLETS, perfBullet);
                }
                break;
            case OBJ_EffectType: { // if type effect
                Effect* effect = (Effect*)spaceobj;
                if (!noDraw && onRenderEffect(effect) == Draw) {
                    RND_PERF_START(perfEffect);
                    etgEffectDraw(effect);
                    RND_PERF_STOP(XRPERF_EYE_EFFECTS, perfEffect);
                    RND_PERF_COUNT(XRCOUNT_EFFECTS, 1);
                }
            } break;
            case OBJ_ShipType: {
                Ship* ship = (Ship*)spaceobj;
                if (ship->staticinfo->common.LOD != NULL)
                {
                    if(!bitTest(ship->header.flags,SOF_Cloaked) ||
                       ship->playerowner == universe.curPlayerPtr ||
                       (proximityCanPlayerSeeShip(universe.curPlayerPtr,ship)))       //if ship isn't cloaked or it is the players
                    {
                        //put the ship into the mission map array
//                        mmAddShipToMapArray((ShipPtr)spaceobj);
                        shipStaticInfo = (ShipStaticInfo *)spaceobj->staticinfo;
                        playerIndex = (sdword)ship->playerowner->playerIndex;
                        dbgAssertOrIgnore((spaceobj->header.flags & SOF_Rotatable) != 0);
                        selCircleCompute(&rndCameraMatrix, &rndProjectionMatrix, &ship->targetable);//compute selection circle

#if RND_VISUALIZATION
    #if DEBUG_COLLISIONS
                        collDrawCollisionInfo((SpaceObjRotImp *)spaceobj);
    #else
                        if (RENDER_BOXES)
                        {
                            collDrawCollisionInfo((SpaceObjRotImp *)spaceobj);
                        }
    #endif
#endif

                        glPushMatrix();
                        level = lodLevelGet((void *)spaceobj, &camera->eyeposition, &ship->impactable.collInfo.collPosition);

                        if (taskTimeElapsed-ship->targetable.flashtimer < FLASH_TIMER)
                        {
                            g_ReplaceHack = TRUE;
                        }

                        switch (level->flags & LM_LODType)
                        {
                            case LT_Invalid:
                                break;
                            case LT_Mesh:
                                displayEffect = hsShouldDisplayEffect(ship);
#if LIGHT_PLAYER_COLORS
                                lightPlayerColorLightSet(playerIndex);
#endif //LIGHT_PLAYER_COLORS
                                hmatMakeHMatFromMat(&coordMatrixForGL,&ship->rotatable.rotinfo.coordsys);
                                hmatPutVectIntoHMatrixCol4(spaceobj->posinfo.position,coordMatrixForGL);
                                glMultMatrixf((float *)&coordMatrixForGL);//ship's rotation matrix
                                shPushLightMatrix(&coordMatrixForGL);
                                if (selCameraSpace.z < 0.0f)
                                {
                                    //ship->magnitudeSquared = 1.0f - selCameraSpace.z * shipStaticInfo->NLIPS;
#if RND_SCALECAP_TWEAK
                                    if (selSelected.numShips == 1 &&
                                        selSelected.ShipPtr[0]->staticinfo == shipStaticInfo)
                                    {
                                        if (keyIsHit(ONEKEY))
                                        {
                                            shipStaticInfo->scaleCap -= scaleCapSlopeDelta;
                                            dbgMessagef(scaleCapString, "\nN-LIPS = %f", shipStaticInfo->scaleCap);
                                            sprintf(scaleCapString, "N-LIPS = %f", shipStaticInfo->scaleCap);
                                        }
                                        if (keyIsHit(TWOKEY))
                                        {
                                            shipStaticInfo->scaleCap += scaleCapSlopeDelta;
                                            dbgMessagef(scaleCapString, "\nN-LIPS = %f", shipStaticInfo->scaleCap);
                                            sprintf(scaleCapString, "N-LIPS = %f", shipStaticInfo->scaleCap);
                                        }
                                    }
#endif //RND_SCALECAP_TWEAK

                                    if (shipStaticInfo->scaleCap != 0.0f)
                                    {                   //if there's a scaling cap
                                        real32 scaleFactor;
                                        glEnable(GL_RESCALE_NORMAL);
                                        rndNormalization = TRUE;
                                        scaleFactor = 1.0f - selCameraSpace.z * shipStaticInfo->scaleCap;
#if RND_VERBOSE_LEVEL >= 1
                                        if (isnan((double)scaleFactor))
                                        {
                                            dbgMessage("-- scaleFactor is NaN --");
                                        }
#endif
                                        ship->magnitudeSquared = scaleFactor;
                                        glScalef(scaleFactor, scaleFactor, scaleFactor);
                                        ship->impactable.collInfo.selCircleRadius *= scaleFactor;
                                    }
                                    else
                                    {
                                        ship->magnitudeSquared = 1.0f;
                                    }
                                }
                                else                        //don't even bother rendering if behind camera
                                {
                                    ship->magnitudeSquared = 1.0f;
//!!!                                    break;
                                }
#if SO_CLOOGE_SCALE
                                if (shipStaticInfo->scaleFactor != 1.0f)
                                {
                                    glScalef(shipStaticInfo->scaleFactor,
                                             shipStaticInfo->scaleFactor,
                                             shipStaticInfo->scaleFactor);
                                }
#endif
#if RND_VISUALIZATION
                                if (dockLines) dockDrawDockInfo(ship);
                                if (gunLines) gunDrawGunInfo(ship);
                                if (dockLines) dockDrawSalvageInfo(&ship->shipOrDerelict);
#endif

 /*
                                switch (shipStaticInfo->shiprace)
                                {
                                    case R1:
                                    case R2:
                                        i = ship->playerowner->playerIndex;
                                        dbgAssertOrIgnore(i >= 0 && i < 8);//!!!
                                        break;
                                    default:
                                        i = 0;
                                        break;
                                }
*/
                                i = ship->colorScheme;
                                dbgAssertOrIgnore(i >= 0 && i < MAX_MULTIPLAYER_PLAYERS);
                                if (bitTest(spaceobj->header.flags,SOF_Cloaked))
                                {
                                    g_WireframeHack = (bool8)((ship->playerowner == universe.curPlayerPtr) || proximityCanPlayerSeeShip(universe.curPlayerPtr,ship));
                                }

                                RND_PERF_START(perfShip);
                                if (!noDraw && rndShipVisible(spaceobj, camera))
                                {
                                    bool32 result = rndFade(spaceobj, camera);
                                    RND_PERF_COUNT(XRCOUNT_SHIPS, 1);
                                    ShipSinglePlayerGameInfo* ssinfo = ship->shipSinglePlayerGameInfo;

                                    if (ssinfo != NULL)
                                    {
                                        if (ssinfo->shipHyperspaceState == SHIPHYPERSPACE_NONE)
                                        {
                                            ssinfo = NULL;
                                        }
                                    }

                                    if (!result)
                                    {
                                        meshRenders++;

                                        if (rndInsideShip(spaceobj, camera))
                                        {
                                            g_WireframeHack = TRUE;
                                            g_HiddenRemoval = FALSE;
                                        }

                                        if (ssinfo != NULL &&
                                            ssinfo->hsState != HS_INACTIVE &&
                                            ssinfo->hsState != HS_FINISHED)
                                        {
                                            if (ssinfo->staticHyperspaceGate)
                                            {
                                                hsNoGate(TRUE);
                                            }
                                            hsContinue(ship, displayEffect);
                                            if (ssinfo->staticHyperspaceGate)
                                            {
                                                hsNoGate(FALSE);
                                            }
                                        }

                                        //
                                        // lighting while docking
                                        //
                                        if (ship->dockvars.reserveddocking != -1 &&
                                            ship->dockvars.dockship != NULL)
                                        {
                                            Ship* dockship;
                                            real32 t, nearVal, farVal;

                                            dockship = ship->dockvars.dockship;
                                            nearVal = dockship->staticinfo->dockLightNear;
                                            farVal  = dockship->staticinfo->dockLightFar;
                                            t = rndDockScalar(ship,
                                                              ship->dockvars.dockship,
                                                              nearVal, farVal);
                                            shDockLightColor(dockship->staticinfo->dockLightColor);
                                            shDockLight(t);
                                        }

                                        if ((ssinfo != NULL &&
                                             (ssinfo->hsState != HS_FINISHED || singlePlayerGameInfo.hyperspaceFails)) ||
                                            ssinfo == NULL)
                                        {
#if DEBUG_VISIBLE_POLYS
                                            extern sdword visiblePoly;
                                            extern bool32 g_Points;
                                            extern bool32 g_SpecificPoly;
#endif
                                            if (rlMeshShipBatched(ship))
                                            {
                                                ;   // drawn already (rndShipMeshPrepass)
                                            }
                                            else if (ship->bindings != NULL)
                                            {
                                                meshRenderShipHierarchy(ship->bindings,
                                                        ship->obj.currentLOD,
                                                        (meshdata *)level->pData, i);
#if DEBUG_VISIBLE_POLYS
                                                if (visiblePoly >= 0)
                                                {
                                                    g_SpecificPoly = TRUE;
                                                    g_WireframeHack = TRUE;
                                                    glScalef(1.02f, 1.02f, 1.02f);
                                                    meshRenderShipHierarchy(ship->bindings,
                                                                            ship->obj.currentLOD,
                                                                            (meshdata*)level->pData, i);
                                                    g_WireframeHack = FALSE;
                                                    glScalef(1.01f, 1.01f, 1.01f);
                                                    g_Points = TRUE;
                                                    meshRenderShipHierarchy(ship->bindings,
                                                                            ship->obj.currentLOD,
                                                                            (meshdata*)level->pData, i);
                                                    g_Points = FALSE;
                                                    g_SpecificPoly = FALSE;
                                                }
#endif
                                            }
                                            else
                                            {
                                                meshRender((meshdata *)level->pData, i);
#if DEBUG_VISIBLE_POLYS
                                                if (visiblePoly >= 0)
                                                {
                                                    g_SpecificPoly = TRUE;
                                                    g_WireframeHack = TRUE;
                                                    glScalef(1.02f, 1.02f, 1.02f);
                                                    meshRender((meshdata *)level->pData, i);
                                                    g_WireframeHack = FALSE;
                                                    glScalef(1.01f, 1.01f, 1.01f);
                                                    g_Points = TRUE;
                                                    meshRender((meshdata *)level->pData, i);
                                                    g_Points = FALSE;
                                                    g_SpecificPoly = FALSE;
                                                }
#endif
                                            }
                                            spaceobj->renderedLODs |= (1 << spaceobj->currentLOD);

                                            //navlights
                                            if (!bitTest(ship->header.flags, SOF_Cloaked))
                                            {
                                                RenderNAVLights(ship);
                                            }
                                        }

                                        g_WireframeHack = FALSE;
                                        g_HiddenRemoval = TRUE;

                                        shDockLight(0.0f);

#if DEBUG_VERBOSE_SHIP_STATS
                                        if (rndDisplayFrameRate)
                                        {
                                            shipsAtLOD[spaceobj->currentLOD]++;
                                            {
                                                meshdata* mesh = (meshdata*)level->pData;
                                                polysAtLOD[spaceobj->currentLOD] += mesh->object[0].nPolygons;
                                            }
                                        }
#endif
                                    }

                                    rndUnFade();
                                }
                                RND_PERF_STOP(XRPERF_EYE_SHIPS, perfShip);
                                shPopLightMatrix();

                                glDisable(GL_RESCALE_NORMAL);
                                rndNormalization = FALSE;
                                break;
                            case LT_TinySprite:
                                dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                                break;
                            case LT_SubPixel:
                                if (noDraw) break;
                                rndTextureEnable(FALSE);
                                rndLightingEnable(FALSE);
                                primPointSize3(&spaceobj->posinfo.position,
                                    ship->impactable.collInfo.selCircleRadius,
                                    toPlayerColor[playerIndex]);
                                rndLightingEnable(TRUE);
                                break;
                            case LT_Function:
                                dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                                break;
                            case LT_NULL:
                                break;
                            default:
                                dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                        }

                        if (g_ReplaceHack)
                        {
                            g_ReplaceHack = FALSE;
                        }

                        {
                            udword index;
                            for (index = 0; index < 2; index++)
                            {
                                if (ship->lightning[index] != NULL)
                                {
                                    lightning* l = (lightning*)ship->lightning[index];
                                    if (!noDraw)
                                    {
                                        cloudRenderAndUpdateLightning(l, spaceobj->currentLOD);
                                    }

                                    if (rndPassIndex == 0)  // lifetime ticks once per frame, not per pass
                                    {
                                        l->countdown--;
                                        if (l->countdown == 0)
                                        {
                                            cloudKillLightning(l);
                                            ship->lightning[index] = NULL;
                                        }
                                    }
                                }
                            }
                        }

                        glPopMatrix();

                        {
                            ShipSinglePlayerGameInfo* ssinfo = ship->shipSinglePlayerGameInfo;

                            if (ssinfo != NULL && !noDraw &&
                                ssinfo->hsState != HS_INACTIVE &&
                                ssinfo->hsState != HS_FINISHED)
                            {
                                if (ssinfo->staticHyperspaceGate)
                                {
                                    hsNoGate(TRUE);
                                }
                                hsEnd(ship, displayEffect);
                                if (ssinfo->staticHyperspaceGate)
                                {
                                    hsNoGate(FALSE);
                                }
                            }
                        }

                        rndFade(spaceobj, camera);
                        RND_PERF_START(perfTrail);
                        if (noDraw)
                        {
                            ;
                        }
                        else if (!bitTest(spaceobj->header.flags, SOF_Cloaked) || (ship->playerowner == universe.curPlayerPtr) || proximityCanPlayerSeeShip(universe.curPlayerPtr,ship))

                        {
                            udword idx;
                            for (idx = 0; idx < MAX_NUM_TRAILS; idx++)
                            {
                                if (ship->trail[idx] != NULL)
                                {
                                    trailDraw(&ship->enginePosition,
                                              ship->trail[idx],
                                              spaceobj->currentLOD,
                                              ship->colorScheme);
                                }
                            }
                        }
                        RND_PERF_STOP(XRPERF_EYE_TRAILS, perfTrail);
                        rndUnFade();
                    }
                }
                else
                {                                           //else behind camera
                    ship->impactable.collInfo.selCircleRadius = -1.0f;
                }
            } break;
            case OBJ_DerelictType: {
                Derelict* derelict = (Derelict*)spaceobj;
                if (derelict->staticinfo->worldRender)
                {                                           //if it's a world derelict
                    break;                                  //render as normal
                }

                if (derelict->derelicttype == HyperspaceGate)
                {
                    selCircleCompute(&rndCameraMatrix, &rndProjectionMatrix, &derelict->targetable);//compute selection circle

#if RND_VISUALIZATION
                    if (RENDER_BOXES)
                    {
                        collDrawCollisionInfo(&derelict->impactable);
                    }
#endif
                    break;
                }
            } //else fall through
            case OBJ_AsteroidType:
            case OBJ_DustType:
            case OBJ_GasType:
            case OBJ_MissileType:
                //cloaked effect hack...change later when implement 'stages maybe'
                if(bitTest(spaceobj->header.flags,SOF_Cloaked))
                    break;   //if it isn't cloaked, or it is and it is the local players field draw it

                if (spaceobj->staticinfo->LOD != NULL)
                {
                    dbgAssertOrIgnore((spaceobj->header.flags & (SOF_Rotatable+SOF_Impactable+SOF_Targetable)) != 0);
                    SpaceObjRotImpTarg* targetable = (SpaceObjRotImpTarg*)spaceobj;

                    //add this space object to the mission map array
//                    mmAddObjToMapArray(spaceobj);

                    selCircleCompute(&rndCameraMatrix, &rndProjectionMatrix, targetable);//compute selection circle

#if RND_VISUALIZATION
#if DEBUG_COLLISIONS
                    collDrawCollisionInfo((SpaceObjRotImp *)spaceobj);
#else
                    if (RENDER_BOXES)
                    {
                        collDrawCollisionInfo(&targetable->impactable);
                    }
#endif
#endif

                    glPushMatrix();
                    level = lodLevelGet((void *)spaceobj, &camera->eyeposition, &targetable->impactable.collInfo.collPosition);

                    if (taskTimeElapsed- targetable->flashtimer < FLASH_TIMER)
                    {
                        g_ReplaceHack = TRUE;
                    }

                    switch (level->flags & LM_LODType)
                    {
                        case LT_Invalid:
                            break;
                        case LT_Mesh:
#if LIGHT_PLAYER_COLORS
//                            lightDefaultLightSet();
//!!!                            lightSetLighting();
#endif
                            g_RndPosition = spaceobj->posinfo.position;
                            hmatMakeHMatFromMat(&coordMatrixForGL, &targetable->rotatable.rotinfo.coordsys);
                            hmatPutVectIntoHMatrixCol4(spaceobj->posinfo.position,coordMatrixForGL);
                            glMultMatrixf((float *)&coordMatrixForGL);//ship's rotation matrix
                            shPushLightMatrix(&coordMatrixForGL);

                            if (spaceobj->header.objtype == OBJ_AsteroidType)
                            {
                                real32 scaling = ((Asteroid *)spaceobj)->scaling;
                                if (scaling != 1.0f)
                                {
                                    glScalef(scaling,scaling,scaling);
                                }
                            }

#ifdef HW_BUILD_FOR_DEBUGGING
                            if (spaceobj->header.objtype == OBJ_DerelictType &&
                                ((Derelict*)spaceobj)->derelicttype < NUM_DERELICTTYPES && dockLines)
                                dockDrawSalvageInfo((ShipOrDerelict*)spaceobj);
#endif
                            RND_PERF_START(perfObject);
                            colorScheme = 0;
                            if (noDraw)
                            {
                                shPopLightMatrix();
                                break;
                            }
                            switch (spaceobj->header.objtype)
                            {
                            case OBJ_GasType:
                            case OBJ_DustType:
                                rndFade(spaceobj, camera);
                                meshRenders++;
                                cloudRenderSystem((void*)level->pData, ((DustCloud*)spaceobj)->stub, spaceobj->currentLOD);
//                                shipsAtLOD[spaceobj->currentLOD]++;
                                rndUnFade();
                                break;
                            case OBJ_MissileType:
                                colorScheme = ((Missile *)spaceobj)->colorScheme;
                                goto renderDefault;
                            case OBJ_DerelictType:
                                colorScheme = ((Derelict *)spaceobj)->colorScheme;
                                //fall through
renderDefault:
                            default:
                                if (rndShipVisible(spaceobj, camera))
                                {
                                    rndFade(spaceobj, camera);

                                    rndGLStateLog("Before Derelict");
                                    meshRenders++;
                                    meshRender((meshdata *)level->pData,colorScheme);
                                    spaceobj->renderedLODs |= (1 << spaceobj->currentLOD);
                                    rndGLStateLog("After Derelict");
                                    //navlights
                                    if (spaceobj->header.objtype == OBJ_DerelictType && !bitTest(spaceobj->header.flags, SOF_Cloaked))
                                    {
                                        RenderNAVLights((Ship*)spaceobj);
                                    }

#if DEBUG_VERBOSE_SHIP_STATS
                                    if (rndDisplayFrameRate)
                                    {
                                        shipsAtLOD[spaceobj->currentLOD]++;
                                        {
                                            meshdata* mesh = (meshdata*)level->pData;
                                            polysAtLOD[spaceobj->currentLOD] += mesh->object[0].nPolygons;
                                        }
                                    }
#endif
                                    rndUnFade();
                                }
                            }
                            RND_PERF_STOP(XRPERF_EYE_OBJECTS, perfObject);
                            shPopLightMatrix();
                            break;

                        case LT_TinySprite:
                            dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                            break;
                        case LT_SubPixel:
                            if (noDraw) break;
                            rndTextureEnable(FALSE);
                            rndLightingEnable(FALSE);
                            primPointSize3(&spaceobj->posinfo.position,
                                           targetable->impactable.collInfo.selCircleRadius,
                                           spaceobj->staticinfo->LOD->pointColor);
                            rndLightingEnable(TRUE);
                            break;
                        case LT_Function:
                            dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                            break;
                        case LT_NULL:
                            break;
                        default:
                            dbgFatalf(DBG_Loc, "Unsupported LOD type 0x%x", level->flags);
                    }

                    if (g_ReplaceHack)
                    {
                        g_ReplaceHack = FALSE;
                    }

                    glPopMatrix();

                    if (spaceobj->header.objtype == OBJ_MissileType)
                    {
                        Missile* mis = (Missile*)spaceobj;

                        if (mis->trail != NULL && !noDraw)
                        {
                            RND_PERF_START(perfMisTrail);
                            playerIndex = (sdword)mis->playerowner->playerIndex;
                            mistrailDraw(&mis->enginePosition, mis->trail,
                                         spaceobj->currentLOD, mis->colorScheme);
                            RND_PERF_STOP(XRPERF_EYE_TRAILS, perfMisTrail);
                        }
                    }
                }
                break;
            case OBJ_NebulaType:
                //do nothing
                break;
            default:
                dbgFatalf(DBG_Loc, "Undefined object type %d", spaceobj->header.objtype);
        }
        objnode = objnode->next;
    }
    {
        RND_PERF_START(perfFlush);
        rlPartDefer(FALSE);
        RND_PERF_STOP(XRPERF_EYE_EFFECTS, perfFlush);
    }

    //
    // minor renderlist (asteroid0 list)
    //
    rndTextureEnable(FALSE);
    rndLightingEnable(FALSE);
    g_WireframeHack = FALSE;
    glPointSize(1.0f);

    asteroid0Count = 0;

    RND_PERF_START(perfMinor);
    objnode = noDraw ? NULL : universe.MinorRenderList.head;
    while (objnode != NULL)
    {
        spaceobj = (SpaceObj*)listGetStructOfNode(objnode);

        switch (spaceobj->header.objtype)
        {
        case OBJ_AsteroidType:
            asteroid0Data[asteroid0Count].c = spaceobj->staticinfo->LOD->pointColor;
            asteroid0Data[asteroid0Count].position = &spaceobj->posinfo.position;
            asteroid0Count++;
            if (asteroid0Count == ASTEROID0DATA_SIZE)
            {
                rndDrawAsteroid0(asteroid0Count);
                asteroid0Count = 0;
            }
            break;

        default:
            dbgFatalf(DBG_Loc, "MinorRenderList contains invalid object type %d", spaceobj->header.objtype);
        }

        objnode = objnode->next;
    }
    if (asteroid0Count != 0)
    {
        rndDrawAsteroid0(asteroid0Count);
    }
    rndLightingEnable(TRUE);

    if (!noDraw)
    {
        RND_PERF_COUNT(XRCOUNT_POLYS, alodGetPolys());
        //hyperspace
        hsStaticRender();

        alodAdjustScaleFactor();

        nebRender();
    }
    RND_PERF_STOP(XRPERF_EYE_OBJECTS, perfMinor);

    if (rndPostObjectCallback != NULL)
    {                                                       //render the post-object callback if needed
        rlPartDefer(TRUE);      // (the movement mechanism's lines, rlpart.c)
        rndPostObjectCallback();
        rlPartDefer(FALSE);
        rndPostObjectCallback = NULL;
    }
    rndPostRenderDebug3DStuff(camera);
    primModeSet2();
    rndPostRenderDebug2DStuff(camera);
}

GLuint plug_handle = 0;
sdword plug_width, plug_height;

typedef struct tagTGAHeader
{
    unsigned char idLength;
    unsigned char colorMapType;
    unsigned char imageType;
    // Color Map information.
    unsigned short colorMapStartIndex;
    unsigned short colorMapNumEntries;
    unsigned char colorMapBitsPerEntry;
    // Image Map information.
    signed short imageOffsetX;
    signed short imageOffsetY;
    unsigned short imageWidth;
    unsigned short imageHeight;
    unsigned char pixelDepth;
    unsigned char imageDescriptor;
} TGAHeader;

//rndLoadTarga
udword rndLoadTarga(char* filename, sdword* width, sdword* height)
{
    TGAHeader head;
    ubyte* data;
    ubyte* pdata;
    ubyte* bp;
    uword* psdata;
    sdword i;
    GLuint handle;

    fileLoadAlloc(filename, (void**)&data, 0);

    pdata = data;
    head.idLength = *pdata++;
    head.colorMapType = *pdata++;
    head.imageType = *pdata++;
    psdata = (uword*)pdata;

    head.colorMapStartIndex = *psdata;
    pdata += 2;
    psdata = (uword*)pdata;
    head.colorMapNumEntries = *psdata;
    pdata += 2;
    head.colorMapBitsPerEntry = *pdata++;
    psdata = (uword*)pdata;
    head.imageOffsetX = (sword)*psdata;
    pdata += 2;
    psdata = (uword*)pdata;
    head.imageOffsetY = (sword)*psdata;
    pdata += 2;
    psdata = (uword*)pdata;
    head.imageWidth = *psdata;
    pdata += 2;
    psdata = (uword*)pdata;
    head.imageHeight = *psdata;

    pdata += 2;
    head.pixelDepth = *pdata++;
    head.imageDescriptor = *pdata++;

    dbgAssertOrIgnore(head.pixelDepth == 32);

    pdata += head.idLength;

    *width  = (sdword)head.imageWidth;
    *height = (sdword)head.imageHeight;

    for (i = 0, bp = pdata; i < 4*(*width)*(*height); i += 4, bp += 4)
    {
        ubyte r, b;
        r = bp[0];
        b = bp[2];
        bp[0] = b;
        bp[2] = r;
        bp[3] = (ubyte)(255 - (int)bp[3]);
    }

    glGenTextures(1, &handle);
    trClearCurrent();
    glBindTexture(GL_TEXTURE_2D, handle);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, *width, *height,
                 0, GL_RGBA, GL_UNSIGNED_BYTE, pdata);

    memFree(data);

    return handle;
}

extern udword receivedPacketNumber;

static udword printLagMinFrames = 0;

extern udword PRINTLAG_IFGREATERTHAN;
extern udword PRINTLAG_MINFRAMES;

/*-----------------------------------------------------------------------------
    Name        : rndDrawOnScreenSyncStatus
    Description : Prints sync status to screen
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndDrawOnScreenSyncStatus(void)
{
#if SYNC_CHECK
    if ((multiPlayerGame|playPackets) && (gameIsRunning))
    {
        sdword y;
        udword rsyncpkts = queueNumberEntries(ProcessSyncPktQ);

        if (randSyncErr)
        {
            fontPrintf(400,10,colWhite,"RAND SYNC ERR: Frame %d",randSyncErrFrame);
        }
        if (univSyncErr)
        {
            fontPrintf(400,20,colWhite,"UNIV SYNC ERR: Frame %d",univSyncErrFrame);
        }
        if ((blobSyncErr) && (multiPlayerGame)) // only print cheat detect in multiPlayerGame
        {
            fontPrintf(400,30,colWhite,strGetString(strCheatDetect),blobSyncErrFrame);
        }
        if (pktSyncErr)
        {
            fontPrint(400,40,colWhite,"PKT SYNC ERR");
        }

        y = 50;

        if ((printLagMinFrames) || (rsyncpkts > PRINTLAG_IFGREATERTHAN))
        {
            if (rsyncpkts > PRINTLAG_IFGREATERTHAN)
                printLagMinFrames = PRINTLAG_MINFRAMES;
            else if (printLagMinFrames)
                printLagMinFrames--;

            //fontPrintf(400,y,colWhite,"Lag >= %3.3f",(real32)(rsyncpkts * CAPTAINSERVER_PERIOD));
            lagSlowComputerIcon();
        }

        lagSlowInternetIcon();

        if ((playPackets) && (!recordplayPacketsInGame))
        {
            fontPrintf(400,y,colWhite,"%d %f",receivedPacketNumber,universe.totaltimeelapsed);
            y += 10;
        }

/*        if (multiPlayerGame)
        {
            sdword i;

            for (i=0;i<sigsNumPlayers;i++)
            {
                if (playersReadyToGo[i] == PLAYER_DROPPED_OUT)
                {
                    fontPrintf(400,y,HorseRaceDropoutColor,"%s %s",playerNames[i],strGetString(strDroppedOut));
                    y += 10;
                }
            }
        }*/
    }
#endif
}

/*-----------------------------------------------------------------------------
    Name        : rndDrawOnScreenDebugInfo
    Description : Handle render-time debugging info to print on the screen
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
#if RND_VERBOSE_LEVEL >= 1
extern sdword numchans[];
extern sdword channelsinuse;

void rndDrawOnScreenDebugInfo(void)
{
    sdword y = 0;

#if DEBUG_VISIBLE_POLYS
    static color c;
    static sdword counter = 0;
#endif

#if MR_TEST_HPB
    if (mrTestHPBMode)
    {
        if (selSelected.numShips == 1)
        {
            sdword width = fontWidth("H:  -9999.00");
            fontPrintf(MAIN_WindowWidth - width, 0, colWhite, "H:  %.2f", mrHeading * 180.0f / PI);
            fontPrintf(MAIN_WindowWidth - width, fontHeight(" ") + 1, colWhite, "P:  %.2f", mrPitch * 180.0f / PI);
            fontPrintf(MAIN_WindowWidth - width, (fontHeight(" ") + 1) * 2, colWhite, "B:  %.2f", mrBank * 180.0f / PI);
            fontPrintf(MAIN_WindowWidth - width, (fontHeight(" ") + 1) * 3, colWhite, "I: %d", madTestHPBIndex);
            if (keyIsHit(ALTKEY) || keyIsHit(RALTKEY))
            {
                mrHeading = mrPitch = mrBank = 0.0f;
            }
        }
        mouseCursorHide();
    }
    mrTestHPBMode = FALSE;
#endif
#if PIE_VISUALIZE_VERTICAL
    if (pieOnScreen)
    {
        static bool32 pieFlashFlag = FALSE;
        pieFlashFlag ^= TRUE;
        if (pieFlashFlag)
        {
            primLine2((sdword)pieScreen0.x, 479 - (sdword)pieScreen0.y, (sdword)pieScreen1.x, 479 - (sdword)pieScreen1.y, colWhite);
        }
    }
#endif //PIE_VISUALIZE_VERTICAL

    y = 0;

#if DEBUG_VISIBLE_POLYS
    if (selSelected.numShips == 1)
    {
        extern sdword visiblePoly, visibleSegment, visibleDirection, visibleWhich;
        extern real32 visibleUV[3][2];
        if (counter > 0)
        {
            counter--;
        }
        else
        {
            counter = 4;
            if (keyIsHit(NINEKEY))
            {
                //dec
                if (visiblePoly >= 0)
                {
                    if (keyIsHit(SHIFTKEY))
                    {
                        visiblePoly -= 10;
                        if (visiblePoly < -1)
                        {
                            visiblePoly = -1;
                        }
                    }
                    else
                    {
                        visiblePoly--;
                    }
                }
            }
            else if (keyIsHit(ZEROKEY))
            {
                //inc
                if (keyIsHit(SHIFTKEY))
                {
                    visiblePoly += 10;
                }
                else
                {
                    visiblePoly++;
                }
            }
            else if (keyIsHit(ONEKEY))
            {
                visibleDirection = -1;
                visibleWhich = 0;
            }
            else if (keyIsHit(TWOKEY))
            {
                visibleDirection = +1;
                visibleWhich = 0;
            }
            else if (keyIsHit(THREEKEY))
            {
                visibleDirection = -1;
                visibleWhich = 1;
            }
            else if (keyIsHit(FOURKEY))
            {
                visibleDirection = +1;
                visibleWhich = 1;
            }
            else if (keyIsHit(FIVEKEY))
            {
                visibleSegment++;
                if (visibleSegment > 2)
                {
                    visibleSegment = 0;
                }
            }
            else if (keyIsHit(SEVENKEY))
            {
                extern bool32 g_Output;
                g_Output = TRUE;
            }
        }
        fontPrintf(0, 0, colWhite, "%d poly %d", visibleSegment, visiblePoly);
        c = (visibleSegment == 0) ? colRGB(255,0,0) : colWhite;
        fontPrintf(0, 16, c, "%0.4f %0.4f", visibleUV[0][0], visibleUV[0][1]);
        c = (visibleSegment == 1) ? colRGB(0,255,0) : colWhite;
        fontPrintf(0, 32, c, "%0.4f %0.4f", visibleUV[1][0], visibleUV[1][1]);
        c = (visibleSegment == 2) ? colRGB(0,0,255) : colWhite;
        fontPrintf(0, 48, c, "%0.4f %0.4f", visibleUV[2][0], visibleUV[2][1]);
    }
#endif

#if RND_FRAME_RATE
    if (rndDisplayFrameRate)
    {                                                   //display frame rate
        cmDeterministicBuildDisplay();
        if (rndFrameCountMin == SDWORD_Max)
        {
            fontPrintf(0, 0, colReddish, "%.2f <= %.2f <= %.2f",
                       (real32)(rndFrameRate) / RND_FrameRateSeconds,
                       (real32)(rndFrameRate) / RND_FrameRateSeconds,
                       (real32)(rndFrameRate) / RND_FrameRateSeconds);
        }
        else
        {
            fontPrintf(0, 0, colWhite, "%.2f <= %.2f <= %.2f",
                       (real32)(rndFrameCountMin) / RND_FrameRateSeconds,
                       (real32)(rndFrameRate) / RND_FrameRateSeconds,
                       (real32)(rndFrameCountMax) / RND_FrameRateSeconds);
        }
        y += 10;

        fontPrintf(0,y += 20,colRGB(255,255,0),"Channels in use:%d Guns:%d Ships:%d SFX:%d UI:%d",channelsinuse,numchans[0],numchans[1],numchans[2],numchans[3]);

    }
#endif//RND_FRAME_RATE

#ifdef COLLISION_CHECK_STATS
    if (rndDisplayCollStats)
    {
        fontPrintf(0,y += 20,colWhite, "Ship:%d  %d  Resources:%d  %d  Derelicts:%d %d  Total:%d  %d",shipshipwalks,shipshipchecks,
                   shipresourcewalks,shipresourcechecks,shipderelictwalks,shipderelictchecks,
                   shipshipwalks+shipresourcewalks+shipderelictwalks,shipshipchecks+shipresourcechecks+shipderelictchecks);

        fontPrintf(0,y += 20,colWhite, "Bullet:%d  %d  Missile:%d  %d  Mine:%d  %d  Total:%d  %d",
                   bulletwalks,bulletchecks,missilewalks,missilechecks,minewalks,minechecks,
                   bulletwalks+missilewalks+minewalks,bulletchecks+missilechecks+minechecks);

        fontPrintf(0,y += 20,colWhite, "Ships Avoiding Stuff:%d   Avoided Walks:%d   Avoided Checks:%d",
                   shipsavoidingstuff,shipsavoidedwalks,shipsavoidedchecks);
#if BOB_STATS
        if (bobStats.statsValid)
        {
            sdword timeDuration = bobStats.timeDuration / (1000L);
            fontPrintf(0,y += 20,colWhite, "Blobtype %d Time: %d numPasses:%d numWalks: %d",
                       bobStats.subBlobs, timeDuration, bobStats.numPasses, bobStats.numWalks);
            fontPrintf(0,y += 20,colWhite,"numChecks:%d trivialRejects:%d InitialBlobs: %d FinalBlobs: %d",
                       bobStats.numChecks, bobStats.trivialRejects, bobStats.initialBlobs, bobStats.finalBlobs);
        }
#endif
#if AISHIP_STATS
        aishipStatsPrint(&y);
#endif
    }
#endif
#if RND_POLY_STATS
    if (rndDisplayPolyStats)
    {                                                   //display frame rate
        fontPrint(0, MAIN_WindowHeight - fontHeight(rndPolyStatsString),
                  rndPolyStatsColor, rndPolyStatsString);
        rndPolyStatFrameCounter++;
#if MESH_MATERIAL_STATS
        fontPrint(MAIN_WindowWidth - fontWidth(meshMaterialStatsString),
                  MAIN_WindowHeight - fontHeight(rndPolyStatsString),
                  rndPolyStatsColor, meshMaterialStatsString);
#endif //MESH_MATERIAL_STATS
    }
#endif//RND_POLY_STATS
#if RND_XYZ
    if (rndXYZPrint && selSelected.numShips == 1)
    {
        static char string[256];
        if (selSelecting.numTargets == 1)
        {
            sprintf(string, "deltaXYZ = (%.2f, %.2f, %.2f)", selSelecting.TargetPtr[0]->obj.posinfo.position.x - selSelected.ShipPtr[0]->obj.posinfo.position.x, selSelecting.TargetPtr[0]->obj.posinfo.position.y - selSelected.ShipPtr[0]->obj.posinfo.position.y, selSelecting.TargetPtr[0]->obj.posinfo.position.z - selSelected.ShipPtr[0]->obj.posinfo.position.z);
        }
        else
        {
            sprintf(string, "XYZ = (%.2f, %.2f, %.2f)", selSelected.ShipPtr[0]->obj.posinfo.position.x, selSelected.ShipPtr[0]->obj.posinfo.position.y, selSelected.ShipPtr[0]->obj.posinfo.position.z);
        }
        fontPrint(MAIN_WindowWidth - fontWidth(string), 0, colWhite, string);
    }
#endif
#if NIS_PRINT_INFO
    if (nisPrintInfo)
    {
        fontPrintf(MAIN_WindowWidth - fontWidth(nisInfoString) - 10,
                   MAIN_WindowHeight - fontHeight(nisInfoString) - 1,
                   colWhite, nisInfoString);
    }
#endif

#if RND_SCALECAP_TWEAK
    if (RND_CAPSCALECAP_STATS)
    {
        if (selSelected.numShips == 1)
        {
            static Ship* ship;
            static shiptrail* trail;

            ship = selSelected.ShipPtr[0];
            trail = ship->trail[0];

            if (trail != NULL)
            {
                if (keyIsHit(RND_CapScaleCapKeyDec))
                {
                    //decrement
                    if (trail->scalecap == -1.0f)
                    {
                        trail->scalecap = 0.0f;
                    }
                    trail->scalecap -= rndCapScaleCapSlopeDelta;
                    if (trail->scalecap < 0.0f)
                    {
                        trail->scalecap = 0.0f;
                    }
                }
                if (keyIsHit(RND_CapScaleCapKeyInc))
                {
                    //increment
                    if (trail->scalecap == -1.0f)
                    {
                        trail->scalecap = 0.0f;
                    }
                    trail->scalecap += rndCapScaleCapSlopeDelta;
                }
            }
            fontPrint(0, MAIN_WindowHeight - fontHeight(rndCapScaleCapStatsString),
                      colWhite, rndCapScaleCapStatsString);
        }
    }
#endif
}
#endif

/*-----------------------------------------------------------------------------
    Name        : rndDrawScissorBars
    Description : Draw the scissor window bars top and bottom for when
                    scissoring is only partial or not supported.
    Inputs      : scissorEnabled - does the renderer support scissor windows?
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndDrawScissorBars(bool32 scissorEnabled)
{
    sdword y;
    real32 GLy, oneGLy;
    bool32 imm;                         // (the render layer's queue, rlpart.c)

    if (nisScissorFade == 0.0f && !scissorEnabled)
    {
        y = NIS_LetterHeight;
        GLy = primScreenToGLY(y);
        oneGLy = primScreenToGLY(MAIN_WindowHeight - y);
        glColor3f(0.0f, 0.0f, 0.0f);
    }
    else
    {
        y = (sdword)((real32)NIS_LetterHeight * nisScissorFade);
        GLy = primScreenToGLY(y);
        oneGLy = primScreenToGLY(MAIN_WindowHeight - y);
        dbgAssertOrIgnore(!nisFullyScissored || !scissorEnabled);
        dbgAssertOrIgnore((nisScissorFade > 0.0f && nisScissorFade <= 1.0f) || !scissorEnabled);
        glColor3f(MR_LetterboxGrey);
        RL_IMM_BEGIN(imm, GL_TRIANGLES, TRUE);
        //top grey part
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(0));
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), primScreenToGLY(0));
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), GLy);
        
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(0));
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), GLy);
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), GLy);
        
        //bottom scissor part
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), oneGLy);
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), primScreenToGLY(MAIN_WindowHeight));
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(MAIN_WindowHeight));
        
        RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), oneGLy);
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(MAIN_WindowHeight));
        RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), oneGLy);
        RL_IMM_END(imm);

        glEnable(GL_BLEND);
        glColor4f(0.0f, 0.0f, 0.0f, nisScissorFade);
    }
    RL_IMM_BEGIN(imm, GL_TRIANGLES, TRUE);
    //top scissor part
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), primScreenToGLY(0));
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), GLy);
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), GLy);
    
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), primScreenToGLY(0));
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), GLy);
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(0));
    
    //bottom scissor part
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), oneGLy);
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), primScreenToGLY(MAIN_WindowHeight));
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(MAIN_WindowHeight));
    
    RL_IMM_VERTEX2F(imm, primScreenToGLX(-1), oneGLy);
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), primScreenToGLY(MAIN_WindowHeight));
    RL_IMM_VERTEX2F(imm, primScreenToGLX(MAIN_WindowWidth), oneGLy);
    RL_IMM_END(imm);
    glDisable(GL_BLEND);
}

/*-----------------------------------------------------------------------------
    Name        : rndRenderTask
    Description : Main render task
    Inputs      : void
    Outputs     : Clears frame buffer, renders regions, draws mouse, swaps buffers.
    Return      : void
----------------------------------------------------------------------------*/
#ifdef HW_ENABLE_XR
/*-----------------------------------------------------------------------------
    Eye framebuffer: an offscreen colour + depth target (created through gl4es, so
    its state tracking stays right) as large as the eye swapchains. Eye passes draw
    into its bottom-left xrEyeViewport() part, independent of the window size.
----------------------------------------------------------------------------*/
static GLuint rndEyeFramebuffer, rndEyeColour, rndEyeDepth;
static bool32 rndEyeFramebufferFailed = FALSE;

static bool32 rndEyeFramebufferEnsure(void)
{
    sdword w, h;
    GLenum status;

    if (rndEyeFramebuffer) return TRUE;
    if (rndEyeFramebufferFailed) return FALSE;
    xrEyeMaxSize(&w, &h);
    w *= 2;                                             //room for both eyes side by side (4b-11b)

    glGenTextures(1, &rndEyeColour);
    glBindTexture(GL_TEXTURE_2D, rndEyeColour);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);
    trClearCurrent();                                   //the game's texture binding cache

    glGenRenderbuffers(1, &rndEyeDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, rndEyeDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &rndEyeFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, rndEyeFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rndEyeColour, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rndEyeDepth);
    status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        printf("rndEyeFramebufferEnsure: incomplete framebuffer 0x%x\n", status);
        rndEyeFramebufferFailed = TRUE;
        rndEyeFramebuffer = 0;
        return FALSE;
    }
    printf("rndEyeFramebufferEnsure: %dx%d\n", w, h);
    return TRUE;
}

/*-----------------------------------------------------------------------------
    Name        : rndRenderEyePass
    Description : Draw one stereo eye: the main view's 3D scene only, into the
                  eye framebuffer, then hand it to XR (xrPassEnd copies it to the
                  eye's swapchain).
----------------------------------------------------------------------------*/
static void rndRenderEyePass(sdword pass)
{
    sdword w, h;
    bool32 offscreen;

    if (pass == 0)
    {
        rndXrOnePassFrame = FALSE;
    }
    else if (rndXrOnePassFrame)
    {   // drawn by the first eye pass
        rndEyeIndex = -1;
        return;
    }
    offscreen = rndEyeFramebufferEnsure();

    xrEyeViewport(&w, &h);
    if (offscreen)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, rndEyeFramebuffer);
    }
    else
    {   // fallback: the window framebuffer, so at most the window's size
        if (w > MAIN_WindowWidth) w = MAIN_WindowWidth;
        if (h > MAIN_WindowHeight) h = MAIN_WindowHeight;
    }
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    rndScissorEnabled = FALSE;
    // (the sensors manager: its 2D at points of the map is shifted for the right eye,
    // rndXrAnchor2D; HW_RL_SM=0 draws it once per eye)
    rndXrOnePass = pass == 0 && offscreen && xrSinglePassStereo() && (!smSensorsActive || rndXrSensorsOnePass());
    if (rndXrOnePass)
    {
        rndXrMainValid = FALSE;
        rndXrOnePassOffset = w;
        rndXrOnePassHeight = h;
        gl4es_xrStereoBegin(w);
    }
    rlPartDeferPass(TRUE);      // (the render layer's queue: 2D in a row in a few draws, rlpart.c)
    {
        unsigned int gl4esDraws = gl4es_xrDrawCount;
        regFunctionsDrawOnly(mrRegionDraw);
        smViewportEyeDraw();                            //the sensors manager's map, if it is up
        rlPartDeferPass(FALSE);
        xrPerfCount(XRCOUNT_GL4ES_EYE, (int)(gl4es_xrDrawCount - gl4esDraws));
    }
    glDisable(GL_SCISSOR_TEST);
    {
        Uint64 perfBlit = SDL_GetPerformanceCounter();
        glFlush();                                      //(gl4es) submit the batched draws before the copy
        if (rndXrOnePass)
        {
            rlPart2DEyeOffset(0.0f, 0.0f);              //(none left over)
            gl4es_xrStereoEnd();
            xrPassEndStereo();
            rndXrOnePassFrame = TRUE;
            rndXrOnePass = FALSE;
        }
        else
        {
            xrPassEnd(pass);
        }
        xrPerfAdd(XRPERF_EYE_BLIT, SDL_GetPerformanceCounter() - perfBlit);
    }
    if (offscreen)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    glViewport(0, 0, MAIN_WindowWidth, MAIN_WindowHeight);
    rndEyeIndex = -1;
    primModeSet2();                                     //leave 2D mode on, as after a normal pass
}
#endif

DEFINE_TASK(rndRenderTask)
{
    static sdword index;
    static sdword rndRenderPass;
#ifdef PROFILE_TIMERS
    static sdword y;
#endif

    taskBegin;

    taskYield(0);

    while (1)
    {
        primErrorMessagePrint();

        speechEventUpdate();
        subTitlesUpdate();
        xrcmdFrame();                                       //controller command layer: key taps, debug trigger

#if RND_GL_STATE_DEBUG
        if (keyIsHit(GKEY) && keyIsStuck(LKEY))
        {                                                   //if starting a new round of state saving
            static char *fileNameFull;
            static FILE *f;
            keyClearSticky(LKEY);
            rndGLStateSaving = TRUE;
            if (rndGLStateLogIndex < 10)
            {
                sprintf(rndGLStateLogFileName, "gl0%d.state", rndGLStateLogIndex);
            }
            else
            {
                sprintf(rndGLStateLogFileName, "gl%d.state", rndGLStateLogIndex);
            }
            rndGLStateLogIndex++;

            fileNameFull = filePathPrepend(
                rndGLStateLogFileName, FF_UserSettingsPath);
            if (fileMakeDestinationDirectory(fileNameFull))
            {
                f = fopen(fileNameFull, "wt");              //open the file to clean it out
                if (f != NULL)
                {
                    fclose(f);                              //close the file
                }
            }
        }
#endif
        // Multi-pass (phase 4b): the drawing below may run several times per frame, e.g. once
        // per eye. Per-frame side effects only run in pass 0 (or the final pass). XR picks the
        // pass count and copies each pass's framebuffer to its own target.
        // Stereo: the first passes may be eye passes, which draw only the main view's 3D
        // scene into the eye's viewport; the remaining "full" passes draw everything.
#ifdef HW_ENABLE_XR
        rndPassCount = xrFrameBegin();
        xrCheatsUpdate();
        rndXrPicking = xrPickActive();
        if (nisIsRunning || mrDisabled)
        {   // cutscene, or the main view takes no input: no laser, target or 3D cursor
            rndXrPicking = FALSE;
        }
        // (the passes' own "under the mouse" is the parked cursor's in 3D, and nothing while
        // the pointer is on an XR menu of ours)
        selUnderMouseOff = rndXrPicking || xrPointerBlocked();
        rndFirstFullPass = 0;
        while (rndFirstFullPass < rndPassCount - 1 && xrPassEye(rndFirstFullPass) >= 0)
        {
            rndFirstFullPass++;
        }
#else
        rndPassCount = 1;
        rndFirstFullPass = 0;
#endif
#ifdef HW_ENABLE_XR
        Uint64 perfPassStart = SDL_GetPerformanceCounter(), perfEyeTicks = 0;
#endif
        for (rndRenderPass = 0; rndRenderPass < rndPassCount; rndRenderPass++)
        {
            const sdword pass = rndRenderPass;
            rndPassIndex = pass;
#ifdef HW_ENABLE_XR
            rndEyeIndex = xrPassEye(pass);
            if (rndEyeIndex >= 0)
            {
                Uint64 perfEyeStart = SDL_GetPerformanceCounter();
                rndRenderEyePass(pass);
                perfEyeTicks += SDL_GetPerformanceCounter() - perfEyeStart;
                continue;
            }
#endif
            if (pass > rndFirstFullPass)
            {
                tutPointersDrawnThisFrame = FALSE;
            }
#ifdef HW_ENABLE_XR
            // After stereo eye passes that drew the 3D scene, this pass is the transparent UI
            // layer: everything but the 3D scene's pixels, on alpha 0.
            rndUiLayerPass = xrUiLayerPass();
            rndUiPremultipliedSet(rndUiLayerPass);
#endif
            glColor3ub(colRed(RND_StarColor), colGreen(RND_StarColor), colBlue(RND_StarColor));
            if (rndUiLayerPass)
            {
                real32 bgcolor[4];
                glGetFloatv(GL_COLOR_CLEAR_VALUE, (GLfloat*)bgcolor);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                glClearColor(bgcolor[0], bgcolor[1], bgcolor[2], bgcolor[3]);
            }
            else if (lmActive)
            {
                rndClearToBlack();
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            else
            {
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); //clear the buffers
            }

            rndScissorEnabled = glIsEnabled(GL_SCISSOR_TEST);   //can we do scissoring?
            primErrorMessagePrint();
            rlPartDeferPass(TRUE);      // (the render layer's queue: 2D in a row in a few draws, rlpart.c)
            //default rendering scheme is primitives on. any
            //functions which want it off should set it back on when done
            regFunctionsDraw();                                 //render all regions
            primErrorMessagePrint();
            if (pass == rndFirstFullPass)
            {
                rndFrameCount++;                                //update frame count
            }
            //draw partial scissor window, if applicable
            // (stereo: not on the UI layer; the 3D scene fills the eyes' views, the captions go
            // on their own panels)
            if ((nisScissorFade != 0.0f || (nisFullyScissored && !rndScissorEnabled)) && !rndUiLayerPass)
            {
                rndDrawScissorBars(rndScissorEnabled);
            }
            glDisable(GL_SCISSOR_TEST);                         //in case the scene was rendered with scissoring, turn it off properly.


            /* need to update audio event layer */
            if (pass == rndFirstFullPass)
            {
                soundEventUpdate();
            }

            //draw the subtitle text.  It's done here because it has to draw over everything
            for (index = 0; index < SUB_NumberRegions; index++)
            {
                if ((!tutPointersDrawnThisFrame) && index == STR_LetterboxBar)
                {                                           //if this is the subtitle region
                    tutDrawTextPointers(&subRegion[STR_LetterboxBar].rect);//draw any active pointers there may be
                }
                if (subRegion[index].bEnabled && subRegion[index].cardIndex > 0)
                {
                    if (index == STR_NIS)
                    {
                        subTimeElapsed = &thisNisPlaying->timeElapsed;
                    }
                    else
                    {
                        subTimeElapsed = &universe.totaltimeelapsed;
                    }
                    subTitlesDraw(&subRegion[index]);
                }
            }

            rndDrawOnScreenSyncStatus();        // always print sync status, even in HW_BUILD_FOR_DISTRIBUTION mode

    #if RND_VERBOSE_LEVEL >= 1
            rndDrawOnScreenDebugInfo();                         //draw a bunch of debugging crapola
    #endif
    #ifdef PROFILE_TIMERS
            y = 300;
            if (rndDisplayCollStats) profTimerStatsPrint(&y);        // compiled out automatically if PROFILE_TIMERS not defined
    #endif

            // Automatic screenshot generation for render debugging
            if (debugScreenshots && pass == rndPassCount - 1) {
                mouseCursorHide();
            
                char screenshotName[64];
                static MissionEnum screenshotMission = 0;
                static sdword screenshotTimer = 0;

                // Reset the screenshot timer if we've changed missions
                if (screenshotMission != spGetCurrentMission()) {
                    screenshotTimer = 128 * UNIVERSE_UPDATE_RATE_FACTOR;
                    screenshotMission = spGetCurrentMission();
                }

                // Take a screenshot every 112 universe ticks
                if (universe.univUpdateCounter >= screenshotTimer) {
                    printf("debugScreenshots univUpdateCounter: %d\n", universe.univUpdateCounter);
                    screenshotTimer += 112 * UNIVERSE_UPDATE_RATE_FACTOR;
                    sprintf(screenshotName, "golden-%02d-%05d.jpg", spGetCurrentMission(),
                            universe.univUpdateCounter / UNIVERSE_UPDATE_RATE_FACTOR);
                    ssTakeScreenshot(screenshotName);
                }

                // We can't hyperspace early while a NIS is playing - abort any playing NIS
                if (universe.univUpdateCounter > 800 * UNIVERSE_UPDATE_RATE_FACTOR) {
                    if (thisNisPlaying) {
                        printf("debugScreenshots nisGoToEnd()\n");
                        nisGoToEnd(thisNisPlaying);
                    }
                }
            
                // Enough screenshots taken for current mission
                if (universe.univUpdateCounter > 816 * UNIVERSE_UPDATE_RATE_FACTOR) {
                    // Exit game if this is last mission
                    if (spGetCurrentMission() == MISSION_16_HIIGARA) {
                        utyGameQuit(NULL, NULL);    
                    }

                    // Engage docking and hyperspace routine to jump to next mission
                    if (singlePlayerGameInfo.hyperspaceState == NO_HYPERSPACE) {
                        printf("debugScreenshots singlePlayerNextLevel()\n");
                        hyperspaceOverride = TRUE;
                        singlePlayerNextLevel();
                    }
                }
            
                // Keep pressing spacebar to press the quick dock button
                // Sometimes needs multiple presses to work
                if (universe.univUpdateCounter > 832 * UNIVERSE_UPDATE_RATE_FACTOR) {
                    if ((universe.univUpdateCounter % (16 * UNIVERSE_UPDATE_RATE_FACTOR) == 0) &&
                        (singlePlayerGameInfo.hyperspaceState == HYPERSPACE_WAITINGROLLCALL)) {
                        printf("debugScreenshots keyPressDown()\n");
                        keyPressDown(SDL_SCANCODE_SPACE);
                    }
                }
            }

            // set the cursor type, reset the variables then draw the mouse cursor
            if (pass == rndFirstFullPass)
            {
                mouseSelectCursorSetting();
                mouseSetCursorSetting();
            }
        
#ifdef HW_ENABLE_XR
            if (xrMenuIsOpen())
            {
                xrMenuDraw();                                   //XR settings, under the cursor
            }
#endif
            mouseDraw();                                        //draw mouse atop everything
            if (xrCtlHandsHintPreview())
            {   // the headset's first-start hint, to look at on the Mac (xrctlpage.c)
                int hintRect[4];
                xrCtlHandsHintDraw(hintRect);
            }
#ifdef HW_ENABLE_XR
            if (xrIsActive() && xrShowFps())
            {   // frame rate at the top centre (XR menu SHOW FPS, off by default)
                char fpsText[32];
                rectangle fpsRect;
                fonthandle fpsFontSave = fontCurrentGet();
                sdword fpsX, fpsY = MAIN_WindowHeight / 8;

                fontMakeCurrent(selGroupFont2);
                snprintf(fpsText, sizeof(fpsText), "%.1f FPS", xrFramesPerSecond());
                fpsX = (MAIN_WindowWidth - fontWidth(fpsText)) / 2;
                fpsRect.x0 = fpsX - 4;
                fpsRect.y0 = fpsY - 2;
                fpsRect.x1 = fpsX + fontWidth(fpsText) + 4;
                fpsRect.y1 = fpsY + fontHeight(" ") + 2;
                rndTextureEnable(FALSE);
                primRectTranslucent2(&fpsRect, colRGBA(0, 0, 0, 160));
                fontPrint(fpsX, fpsY, colRGB(255, 255, 0), fpsText);
                fontMakeCurrent(fpsFontSave);
            }
            if (xrIsActive())
            {   // the hands' held modifier next to the cursor (xrhands.c: disc pick, Shift pinch)
                xrHandLabelDraw();
            }
            if (xrIsActive() && xrHandTestMode())
            {   // hand tracking test readout (debug.hw.handtest, xrhand.c)
                xrHandTestDraw();
            }
#endif

            if (universePause || !gameIsRunning) {
                fontMakeCurrent(selGroupFont2);
                char buildVersion[] = HOMEWORLD_BUILD_VERSION;
                sdword x = MAIN_WindowWidth - fontWidthN(buildVersion, sizeof(buildVersion)) - 2;
                sdword y = MAIN_WindowHeight - fontHeight(" ") - 2;
                fontPrint(x, y, colWhite, buildVersion);
                x -= fontWidthN(networkVersion, MAX_NETWORKVERSION_STRING_LEN) + 6;
                fontPrint(x, y, colWhite, networkVersion);
            }

            //take a screenshot or sequence thereof
            if (pass != rndPassCount - 1)
            {
                ;   // only from the final pass
            }
            else if (keyIsStuck(SS_SCREENSHOT_KEY)
    #ifdef __APPLE__
            ||  keyIsStuck(SS_SCREENSHOT_KEY_2)
            ||  keyIsStuck(SS_SCREENSHOT_KEY_3)
    #endif
                )
            {
                rndTakeScreenshot = TRUE;

                keyClearSticky(SS_SCREENSHOT_KEY);
    #ifdef __APPLE__
                keyClearSticky(SS_SCREENSHOT_KEY_2);
                keyClearSticky(SS_SCREENSHOT_KEY_3);
    #endif
            }
            else if (keyIsStuck(PAUSEKEY))
            {
                keyClearSticky(PAUSEKEY);
            }

            if (rndTakeScreenshot && pass == rndPassCount - 1)
            {
                rndTakeScreenshot = FALSE;
                ssTakeScreenshot(NULL);
            }

            if (rndFillCounter)
            {
                static rectangle r;
                r.x0 = 0;
                r.y0 = 0;
                r.x1 = MAIN_WindowWidth - 1;
                r.y1 = MAIN_WindowHeight - 1;
                primRectSolid2(&r, rndFillColour);
                if (pass == rndPassCount - 1)
                {
                    rndFillCounter--;
                }
            }
            rlPartDeferPass(FALSE);
#ifdef HW_ENABLE_XR
            if (pass < rndPassCount - 1)
            {
                xrPassEnd(pass);
            }
#endif
        }
#ifdef HW_ENABLE_XR
        xrPerfAdd(XRPERF_EYES, perfEyeTicks);
        xrPerfAdd(XRPERF_UI, SDL_GetPerformanceCounter() - perfPassStart - perfEyeTicks);
        selUnderMouseOff = xrPointerBlocked();     // (the pick pass: no hover on the radial menu)
        if (rndXrPicking && rndUiLayerPass && gameIsRunning)
        {   // the last pass was the UI layer, whose matrices the pick camera builds on
            if (!smXrPickCompute() && mrCamera != NULL)
            {
                rndXrPickCompute(mrCamera);
            }
        }
        if (rndUiLayerPass && xrRadialBegin())
        {   // the radial menu, over the UI layer's pixels after they went to the HUD
            sdword wasPrimMode = primModeEnabled;
            primModeSet2();
            rlPartDeferPass(TRUE);
            xrRadialDraw();
            rlPartDeferPass(FALSE);
            if (!wasPrimMode) primModeClear2();
            xrRadialEnd();
        }
#endif
#if 0
#if defined (HW_GAME_DEMO)
        ;
#else
        {
            extern bool32 mainPlayAVIs;

            if (mainPlayAVIs)
            {
                mainPlayAVIs = FALSE;
                animSmackPlay(-1, (sdword)"Movies\\sierra.smk");
                animSmackPlay(-1, (sdword)"Movies\\relicintro.smk");
            }
        }
#endif
#endif
        //demo-specific update code
        if (demDemoPlaying && gameIsRunning)
        {                                                   //if a demo is playing and we're in the actual game
            if (rndMainViewRender != rndMainViewRenderFunction)
            {                                               //this was a fake render; don't do a swap or flush
                goto afterTheSwap;
            }
        }
        if (mainReinitRenderer > 0)
        {
            mainReinitRenderer--;
        }
        else
        {
            if (animaticJustPlayed > 0)
            {
                animaticJustPlayed--;
            }
            else if (!feDontFlush)
            {
                rndFlushingFrame = TRUE;
#ifdef HW_ENABLE_XR
                Uint64 perfFlushStart = SDL_GetPerformanceCounter();
#endif
                rndFlush();
#ifdef HW_ENABLE_XR
                xrPerfAdd(XRPERF_PRESENT, SDL_GetPerformanceCounter() - perfFlushStart);
#endif
                rndFlushingFrame = FALSE;
            }
            feDontFlush = FALSE;
        }
        primErrorMessagePrint();
afterTheSwap:
#ifdef HW_ENABLE_XR
        xrFrameFinish();    // ends the XR frame if the flush above was skipped
#endif
        rndPassIndex = 0;
        rndEyeIndex = -1;
        rndUiLayerPass = FALSE;
#ifdef HW_ENABLE_XR
        rndUiPremultipliedSet(FALSE);
#endif
        rndFirstFullPass = 0;

#if RND_GL_STATE_DEBUG
        rndGLStateSaving = FALSE;                           //done saving the file for now
#endif //RND_GL_STATE_DEBUG
        tutPointersDrawnThisFrame = FALSE;
        tutHelpUpdate();                                    //tutorial text for controllers or bare hands
        taskYield(0);                                       //hold off to next frame
    }
    taskEnd;
}

/*-----------------------------------------------------------------------------
    Name        : rndLightingEnable
    Description : Enable or disable back-face culling
    Inputs      : bEnable - TRUE enables, FALSE disables
    Outputs     : just calls glEnable/glDisable
    Return      : void
----------------------------------------------------------------------------*/
sdword rndLightingEnable(sdword bEnable)
{
    sdword oldStatus = rndLightingEnabled;

    if (bEnable)
    {
        if (!rndLightingEnabled)
        {
            glEnable(GL_LIGHTING);
            rndLightingEnabled = TRUE;
        }
    }
    else
    {
        if (rndLightingEnabled)
        {
            glDisable(GL_LIGHTING);
            rndLightingEnabled = FALSE;
        }
    }

    return oldStatus;
}

/*-----------------------------------------------------------------------------
    Name        : rndBackFaceCullEnable
    Description : Enable or disable back-face culling
    Inputs      : bEnable - TRUE enables, FALSE disables
    Outputs     : just calls glEnable/glDisable
    Return      : void
----------------------------------------------------------------------------*/
void rndBackFaceCullEnable(sdword bEnable)
{
    if (bEnable)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndTextureEnable
    Description : Enable or disable texturing
    Inputs      : bEnable - TRUE enables, FALSE disables
    Outputs     : toggles rndTextureEnabled
    Return      : previous enabled status
----------------------------------------------------------------------------*/
sdword rndTextureEnable(sdword bEnable)
{
    sdword enabled = rndTextureEnabled;
    if (bEnable)
    {
        if (!rndTextureEnabled)
        {
            glEnable(GL_TEXTURE_2D);
            rndTextureEnabled = TRUE;
        }
    }
    else
    {
        if (rndTextureEnabled)
        {
            glDisable(GL_TEXTURE_2D);
            rndTextureEnabled = FALSE;
        }
    }
    return(enabled);
}

/*-----------------------------------------------------------------------------
    Name        : rndTextureEnvironment
    Description : changes the current texture environment
    Inputs      : textureMode - one of RTE_Modulate, RTE_Replace, RTE_Decal, RTE_Blend
    Outputs     : changes the current texture environment mode
    Return      : old mode
----------------------------------------------------------------------------*/
udword rndTextureEnvironment(udword textureMode)
{
    udword oldMode = rndTextureEnviron;
    
    if (rndTextureEnviron != textureMode)
    {
        rndTextureEnviron = textureMode;
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, rndTextureEnviron);
    }
    
    return oldMode;
}

/*-----------------------------------------------------------------------------
    Name        : rndNormalizeEnable
    Description : enables or disables normalization
    Inputs      : bEnable - TRUE enables, FALSE disables
    Outputs     : toggles rndNormalization
    Return      : previous status
----------------------------------------------------------------------------*/
sdword rndNormalizeEnable(sdword bEnable)
{
    sdword oldStatus = rndNormalization;
    if (bEnable)
    {
        glEnable(GL_NORMALIZE);
        rndNormalization = TRUE;
    }
    else
    {
        glDisable(GL_NORMALIZE);
        rndNormalization = FALSE;
    }
    return(oldStatus);
}

/*-----------------------------------------------------------------------------
    Name        : rndHintInc
    Description : changes the glHint mode of operation
    Inputs      :
    Outputs     : alters rndHint
    Return      :
----------------------------------------------------------------------------*/
void rndHintInc()
{
#if USE_RND_HINT
    rndHint++;
    if (rndHint >= 3) rndHint = 0;
#endif
}

/*-----------------------------------------------------------------------------
    Name        : rndAdditiveBlends
    Description : enables or disables additive blending mode
    Inputs      : bAdditive - TRUE or FALSE
    Outputs     :
    Return      : previous status
----------------------------------------------------------------------------*/
sdword rndAdditiveBlends(sdword bAdditive)
{
    sdword oldStatus;

    oldStatus = rndAdditiveBlending;
    if (bAdditive != rndAdditiveBlending)
    {
        rndAdditiveBlending = bAdditive;
        if (bAdditive)
        {
            rndBlendFunc(GL_SRC_ALPHA, GL_ONE);
        }
        else
        {
            rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
    }

    return(oldStatus);
}

/*-----------------------------------------------------------------------------
    Name        : rndBlendFunc
    Description : glBlendFunc, except while rndUiPremultiplied is set (the stereo UI layer
                  pass and the radial menu): there the canvas is composited as premultiplied
                  alpha over the eye views, so the alpha channel gets its own factors and the
                  canvas stays premultiplied (colour = what the flat game would show times
                  coverage, alpha = coverage):
                    GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA   alpha: GL_ONE / GL_ONE_MINUS_SRC_ALPHA
                        (Porter-Duff over: a + dst * (1 - a); with the game's straight factors
                        applied to alpha too, dst alpha became a * a + dst * (1 - a), so a
                        half-transparent glow over an opaque panel left it 75% opaque and the
                        3D scene showed through: the "ring" around nested dialogs)
                    GL_SRC_ALPHA / GL_ONE (additive)        alpha: GL_ZERO / GL_ONE
                        (adds light, covers nothing)
                    anything else (GL_ONE / GL_ONE_MINUS_SRC_ALPHA: already premultiplied)
                        alpha uses the colour's factors
    Inputs      : src, dst - the colour's blend factors
----------------------------------------------------------------------------*/
void rndBlendFunc(GLenum src, GLenum dst)
{
#ifdef HW_ENABLE_XR
    if (rndUiPremultiplied)
    {
        GLenum srcAlpha = src, dstAlpha = dst;
        if (src == GL_SRC_ALPHA && dst == GL_ONE_MINUS_SRC_ALPHA)
        {
            srcAlpha = GL_ONE;
        }
        else if (src == GL_SRC_ALPHA && dst == GL_ONE)
        {
            srcAlpha = GL_ZERO;
        }
        glBlendFuncSeparate(src, dst, srcAlpha, dstAlpha);
        return;
    }
#endif
    glBlendFunc(src, dst);
}

/*-----------------------------------------------------------------------------
    Name        : rndUiPremultipliedSet
    Description : Turns rndBlendFunc's premultiplied alpha on or off and reapplies the
                  game's current blend function (rndAdditiveBlends' state) under the new rule.
    Inputs      : on - TRUE from the start of the stereo UI layer pass to the end of the frame
----------------------------------------------------------------------------*/
void rndUiPremultipliedSet(bool32 on)
{
    if (on == rndUiPremultiplied)
    {
        return;
    }
    rndUiPremultiplied = on;
    rndBlendFunc(GL_SRC_ALPHA, rndAdditiveBlending ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
}

#define vcSub(a,b,c) \
    (a)->x = (b)->x - (c)->x; \
    (a)->y = (b)->y - (c)->y; \
    (a)->z = (b)->z - (c)->z

#define vcCrossProduct(result,a,b) \
    (result)->x = ((a)->y * (b)->z) - ((a)->z * (b)->y); \
    (result)->y = ((a)->z * (b)->x) - ((a)->x * (b)->z); \
    (result)->z = ((a)->x * (b)->y) - ((a)->y * (b)->x)

#define vcAddToScalarMultiply(dstvec,vec,k) \
    (dstvec)->x += ((vec)->x * (k));       \
    (dstvec)->y += ((vec)->y * (k));       \
    (dstvec)->z += ((vec)->z * (k))

#define vcAddToScalarMultiply(dstvec,vec,k) \
    (dstvec)->x += ((vec)->x * (k));       \
    (dstvec)->y += ((vec)->y * (k));       \
    (dstvec)->z += ((vec)->z * (k))

#define vcScalarMultiply(dstvec,vec,k) \
    (dstvec)->x = (vec)->x * (k);       \
    (dstvec)->y = (vec)->y * (k);       \
    (dstvec)->z = (vec)->z * (k)



#define vcDotProduct(a,b) \
    ( ((a)->x * (b)->x) + ((a)->y * (b)->y) + ((a)->z * (b)->z) )


/*-----------------------------------------------------------------------------
    Name        : rndEnvironmentMap
    Description : calculates parameters for rendering a reflective poly
    Inputs      : vector camera : location of camera
                  vectors A,B,C : vertices of poly


    Outputs     : vectors U,V,W : corners on texture map (.x and .y only!)
    Return      :
----------------------------------------------------------------------------*/

void rndEnvironmentMap(vector* camera, vector* A, vector* B, vector* C,
                       vector* U, vector* V, vector* W)
{
    vector v1,v2,normal;
    real32 length;

    //get normal of triangle
    vcSub(&v1,B,A);
    vcSub(&v2,C,A);
    vcCrossProduct(&normal,&v1,&v2);
    vecNormalizeToLength(&normal, (real32)1.0f);

    //vertex A:

    vcSub(&v1,A,camera);        //v1 is incoming ray
    length = vcDotProduct(&v1,&normal);
    vcAddToScalarMultiply(&v1,&normal,2*length);  //possibly "-2*length"

    //v1 is now reflected ray
    U->x = atan(v1.y/v1.x);                             //azimuth
    U->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;


    //vertex B:

    vcSub(&v1,B,camera);
    length = vcDotProduct(&v1,&normal);
    vcAddToScalarMultiply(&v1,&normal,2*length);  //possibly "-2*length"

    V->x = atan(v1.y/v1.x);                             //azimuth
    V->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;


    //vertex C:

    vcSub(&v1,C,camera);
    length = vcDotProduct(&v1,&normal);
    vcAddToScalarMultiply(&v1,&normal,2*length);  //possibly "-2*length"

    W->x = atan(v1.y/v1.x);                             //azimuth
    W->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;

}

/*-----------------------------------------------------------------------------
    Name        : rndEnvironmentMapConvex
    Description : calculates parameters for rendering a reflective poly with
                    a convex or concave surface
    Inputs      : vector camera : location of camera
                  vectors A,B,C : vertices of poly
                  convex: curvature of surface
                        convex < 1 : concave
                        convex = 1 : flat
                        convex > 1 : convex


    Outputs     : vectors U,V,W : corners on texture map (.x and .y only!)
    Return      :
----------------------------------------------------------------------------*/

void rndEnvironmentMapConvex(vector* camera, vector* A, vector* B, vector* C,
                       real32 convex, vector* U, vector* V, vector* W)
{
    vector v1,v2,normal;
    real32 length;

    //get normal of triangle
    vcSub(&v1,B,A);
    vcSub(&v2,C,A);
    vcCrossProduct(&normal,&v1,&v2);
    vecNormalizeToLength(&normal, (real32)1.0f);

    //vertex A:

    vcSub(&v1,A,camera);        //v1 is incoming ray
    length = vcDotProduct(&v1,&normal);
    vcScalarMultiply(&v2,&normal,length);
    vcAddToScalarMultiply(&v1,&v2,1+convex);

    //v1 is now reflected ray
    U->x = atan(v1.y/v1.x);                             //azimuth
    U->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;


    //vertex B:

    vcSub(&v1,B,camera);
    length = vcDotProduct(&v1,&normal);
    vcScalarMultiply(&v2,&normal,2*length);
    vcAddToScalarMultiply(&v1,&v2,1+convex);

    V->x = atan(v1.y/v1.x);                             //azimuth
    V->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;


    //vertex C:

    vcSub(&v1,C,camera);
    length = vcDotProduct(&v1,&normal);
    vcScalarMultiply(&v2,&normal,2*length);
    vcAddToScalarMultiply(&v1,&v2,1+convex);

    W->x = atan(v1.y/v1.x);                             //azimuth
    W->y = atan(v1.z/(sqrt(v1.x*v1.x + v1.y*v1.y)));    //elevation;



}

/*-----------------------------------------------------------------------------
    Name        : rndSetScreenFill
    Description : set a flag to fill the screen entirely with a rectangle of
                  specified colour immediately before the next Flush
    Inputs      : count - number of frames for fill to occur
                  c - color to fill screen with
    Outputs     : globals are set
    Return      :
-----------------------------------------------------------------------------*/
void rndSetScreenFill(sdword count, color c)
{
    rndFillCounter = count;
    rndFillColour = c;
}

/*-----------------------------------------------------------------------------
    Name        : rndSetClearColor
    Description : set the background clear color, if such a thing is supported by
                  underlying GL
    Inputs      : c - the color to set
    Outputs     : GL_COLOR_CLEAR_VALUE is perhaps modified
    Return      :
----------------------------------------------------------------------------*/
void rndSetClearColor(color c)
{
    rndClearColor[0] = colReal32(colRed(c));
    rndClearColor[1] = colReal32(colGreen(c));
    rndClearColor[2] = colReal32(colBlue(c));
    rndClearColor[3] = 1.0f;

    glClearColor(colReal32(colRed(c)),
                    colReal32(colGreen(c)),
                    colReal32(colBlue(c)),
                    1.0f);
}

void rndGetClearColor(GLfloat c[4])
{
    c[0] = rndClearColor[0];
    c[1] = rndClearColor[1];
    c[2] = rndClearColor[2];
    c[3] = rndClearColor[3];
}

/*-----------------------------------------------------------------------------
    Name        : rndResetGLState
    Description : reset the GL's state after switching renderers
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndResetGLState(void)
{
    trClearCurrent();

    if (rndAdditiveBlending)
    {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    }
    else
    {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    rndAdditiveBlends(rndAdditiveBlending);

    if (rndNormalization)
    {
        glEnable(GL_NORMALIZE);
    }
    else
    {
        glDisable(GL_NORMALIZE);
    }
    rndNormalizeEnable(rndNormalization);
    
    rndTextureEnvironment(RTE_Modulate);

    if (rndTextureEnabled)
    {
        glEnable(GL_TEXTURE_2D);
    }
    else
    {
        glDisable(GL_TEXTURE_2D);
    }
    rndTextureEnable(rndTextureEnabled);

    rndBackFaceCullEnable(TRUE);

    if (rndLightingEnabled)
    {
        glEnable(GL_LIGHTING);
    }
    else
    {
        glDisable(GL_LIGHTING);
    }
    rndLightingEnable(rndLightingEnabled);

    rndSetClearColor(colBlack);
}

/*-----------------------------------------------------------------------------
    Name        : rndComputeOverlap
    Description : compute amount of overlap of collision spheres wrt ships in renderlist
    Inputs      : ship - ship to test
                  scalar - multiplier for strike craft collision radii
    Outputs     :
    Return      : [0..1] amount of obscuring that's going on
----------------------------------------------------------------------------*/
real32 rndComputeOverlap(Ship* ship, real32 scalar)
{
    Node* objnode;
    SpaceObj* spaceobj;
    ShipStaticInfo* shipStaticInfo;
    Ship* testship;
    vector vobj;
    real32 overlap;
    CollInfo* acoll;
    CollInfo* bcoll;
    rectangle arect, brect, crect;
    real32 aarea, carea;
    real32 ratio;
    real32 radius;

    //looking for our ship
    objnode = universe.RenderList.head;
    while (objnode != NULL)
    {
        testship = (Ship*)listGetStructOfNode(objnode);
        if (testship == ship)
        {
            break;
        }
        objnode = objnode->next;
    }

    if (objnode == NULL)
    {
        //couldn't find it
        return 0.0f;
    }

    //move backwards computing overlap
//    objnode = objnode->prev;
    objnode = objnode->next;
    overlap = 0.0f;
    //make screenspace rectangle
    acoll = &ship->impactable.collInfo;
    radius = scalar * acoll->selCircleRadius;
    arect.x0 = primGLToScreenX(acoll->selCircleX - radius);
    arect.x1 = primGLToScreenX(acoll->selCircleX + radius);
    arect.y0 = primGLToScreenY(acoll->selCircleY + radius);
    arect.y1 = primGLToScreenY(acoll->selCircleY - radius);
    aarea = (real32)(2 * (arect.x1 - arect.x0) +
                     2 * (arect.y1 - arect.y0));
    while (objnode != NULL)
    {
        spaceobj = (SpaceObj*)listGetStructOfNode(objnode);
        if (spaceobj->header.objtype == OBJ_ShipType)
        {
            //useful stuff
            testship = (Ship*)spaceobj;
            shipStaticInfo = (ShipStaticInfo*)spaceobj->staticinfo;

            if (ship->staticinfo->shipclass <= CLASS_Frigate)
            {
                if (testship->staticinfo->shipclass > CLASS_Frigate)
                {
                    // don't calculate strikecraft overlapping capital ships
                    goto nextobj;
                }
            }

            //position in cameraspace
            vecSub(vobj, mrCamera->eyeposition, spaceobj->posinfo.position);

            //make screenspace rectangle
            bcoll = &testship->impactable.collInfo;
            radius = scalar * bcoll->selCircleRadius;
            brect.x0 = primGLToScreenX(bcoll->selCircleX - radius);
            brect.x1 = primGLToScreenX(bcoll->selCircleX + radius);
            brect.y0 = primGLToScreenY(bcoll->selCircleY + radius);
            brect.y1 = primGLToScreenY(bcoll->selCircleY - radius);

            //find union of ab
            primRectUnion2(&crect, &arect, &brect);
            if (crect.x0 == crect.x1 || crect.y0 == crect.y1)
            {
                carea = 0.0f;
            }
            else
            {
                carea = (real32)(2 * (crect.x1 - crect.x0) +
                                 2 * (crect.y1 - crect.y0));
            }

            //compute overlap
            ratio = carea / aarea;
            overlap += ratio;
            if (overlap >= 1.0f)
            {
                overlap = 1.0f;
                break;
            }
        }

//        objnode = objnode->prev;
nextobj:
        objnode = objnode->next;
    }

    return overlap;
}

/*-----------------------------------------------------------------------------
    Name        : rndClearToBlack
    Description : clear the screen to black, guaranteed
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndClearToBlack(void)
{
    real32 bgcolor[4];

    //get current clearcolor
    glGetFloatv(GL_COLOR_CLEAR_VALUE, (GLfloat*)bgcolor);
    //set clearcolor to black
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    //clear the screen
    glClear(GL_COLOR_BUFFER_BIT);
    //reset clearcolor
    glClearColor(bgcolor[0], bgcolor[1], bgcolor[2], bgcolor[3]);
}

/*-----------------------------------------------------------------------------
    Name        : rndAllClearToBlack
    Description : clear all buffers to black
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndAllClearToBlack(void)
{
    real32 bgcolor[4];

    //get current clearcolor
    glGetFloatv(GL_COLOR_CLEAR_VALUE, (GLfloat*)bgcolor);
    //set clearcolor to black
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    //clear the screen
    rndClear();
    //reset clearcolor
    glClearColor(bgcolor[0], bgcolor[1], bgcolor[2], bgcolor[3]);
}

/*-----------------------------------------------------------------------------
    Name        : rndClear
    Description : clear front and back buffers
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndClear(void)
{
    sdword i;

    for (i = 0; i < 3; i++)
    {
        glClear(GL_COLOR_BUFFER_BIT);
        rndFlush();
    }
}

/*-----------------------------------------------------------------------------
    Name        : rndFlush
    Description : flush the GL and swap buffers if necessary
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void rndFlush(void)
{
    glFlush();
    primErrorMessagePrint();
#ifdef HW_ENABLE_XR
    if (xrPresentFrame(rndFlushingFrame))
    {
        return;     // the frame went to the headset; the window surface is never shown
    }
#endif
#if defined(HW_ENABLE_GLES) && !defined(__ANDROID__)  // on Android SDL owns the EGL context
    eglSwapBuffers(egl_display, egl_surface);
#else
    SDL_GL_SwapWindow(sdlwindow);
#endif
}
