/*=============================================================================
    Name    : render.h
    Purpose : Initialise rendering system and provide a scene render entry point.

    Created 6/21/1997 by lmoloney
    Copyright Relic Entertainment, Inc.  All rights reserved.
=============================================================================*/

#ifndef ___RENDER_H
#define ___RENDER_H

#include "glinc.h"
#include "Camera.h"
#include "Color.h"
#include "Matrix.h"
#include "SpaceObj.h"
#include "Types.h"
#include "Task.h"

/*=============================================================================
    Switches:
=============================================================================*/
#ifdef HW_BUILD_FOR_DEBUGGING
    #define RND_BACKGROUND_CHECK    1    // check if we should display background
    #define RND_BACKGROUND_STATIC   1    // attach background to camera so it doesn't move at all
    #define RND_CAMERA_OFFSET       1    // offset camera by a certain amount to avoid lighting problems
    #define RND_DOCKLIGHT_TWEAK     0    // allow adjusting (and printing) of dock lights
    #define RND_ERROR_CHECKING      1    // basic error checking
    #define RND_FRAME_RATE          1    // display frame rate
    #define RND_GL_STATE_DEBUG      1    // dump the GL state to a file
    #define RND_GL_STATE_WINDOW     1    // dump the GL state to debug window
    #define RND_POLY_STATS          1    // display polygon stats
    #define RND_SCALECAP_TWEAK      0    // allow adjusting (and printing) of the scaling cap crap
    #define RND_VERBOSE_LEVEL       1    // control verbose printing
    #define RND_VISUALIZATION       1    // enable special visualization options
    #define RND_XYZ                 1    // display position of selected ship
#else
    #define RND_BACKGROUND_CHECK    1
    #define RND_BACKGROUND_STATIC   1
    #define RND_CAMERA_OFFSET       1
    #define RND_DOCKLIGHT_TWEAK     0
    #define RND_ERROR_CHECKING      0
    #define RND_FRAME_RATE          0
    #define RND_GL_STATE_DEBUG      0
    #define RND_GL_STATE_WINDOW     0
    #define RND_POLY_STATS          0
    #define RND_SCALECAP_TWEAK      0
    #define RND_VERBOSE_LEVEL       0
    #define RND_VISUALIZATION       0
    #define RND_XYZ                 0
#endif

/*=============================================================================
    Definitions:
=============================================================================*/
#define RND_StackSize           (1024 * 10)

#define RND_StarColor           colRGB(180, 180, 200)
#define RND_Race1BulletColor    colRGB(254, 189, 39)
#define RND_Race2BulletColor    colRGB(4, 251, 66)

#define RND_CameraOffsetX       3.0f

#define RTE_Modulate        GL_MODULATE
#define RTE_Replace         GL_REPLACE
#define RTE_Decal           GL_DECAL
#define RTE_Blend           GL_BLEND

//scale cap debug stuff
#define RND_CapScaleCapKey          NUMPAD4
#define RND_CapScaleCapKeyDec       NUMPAD2
#define RND_CapScaleCapKeyInc       NUMPAD3
#define rndCapScaleCapSlopeDelta    0.000001f

/*=============================================================================
    Type definitions:
=============================================================================*/

//structure for info passed to the rndInit() functions
typedef struct
{
    sdword width;
    sdword height;
    void   *hWnd;    // don't want to include windows.h just for this!
}
rndinitdata;

//user-defined render callback functions
typedef void (*rendercallback)(void);
typedef void (*renderfunction)(Camera *camera);

/*=============================================================================
    Data:
=============================================================================*/
extern rendercallback rndPreObjectCallback, rndPostObjectCallback;
extern udword rndFrameCount;

// Multi-pass rendering (phase 4b): the drawing part of rndRenderTask can run several times
// per frame (e.g. once per eye). Per-frame side effects must only run in pass 0.
extern sdword rndPassIndex;     // pass being drawn, 0-based
extern sdword rndPassCount;     // passes this frame
extern sdword rndEyeIndex;      // stereo eye drawn by this pass (0 left, 1 right), -1 = a normal pass
extern bool32 rndUiLayerPass;   // stereo: this full pass is the transparent UI layer (3D not drawn)
extern bool32 rndUiPremultiplied;   // the UI layer's canvas keeps premultiplied alpha (rndBlendFunc)
extern sdword rndFirstFullPass; // first normal pass: per-frame work that follows the 3D view runs there
#ifdef HW_ENABLE_XR
extern bool32 rndXrPicking;     // XR ray picking this frame (4b-8)
bool32 rndXrStereoRight(const GLfloat *proj, GLfloat *right, sdword *offsetX);
void rndXrStereoSuspend(bool32 suspend);
void rndXrPointerDraw(Camera *camera);
void rndXrDepthOverlaysDraw(void (*draw)(void *data), void *data);
void rndXrMoveReadoutDraw(Camera *camera);
bool32 rndXrPointerWorldRay(Camera *camera, vector *origin, vector *dir);
bool32 rndXrCardAtWorld(vector *p);
bool32 rndXrCardAtWorldMatrices(vector *p, hmatrix *modelView, hmatrix *projection);
void rndXrCardNdcToWorld(real32 x, real32 y, vector *out);
bool32 rndXrHudPixelToWorld(Camera *camera, real32 x, real32 y, vector *out);
void rndXrSensorsProjection(real32 fieldOfView, real32 zNear, real32 zFar);
void rndXrSensorsViewApply(Camera *camera, bool32 rotationOnly);
void rndXrPickMatrices(Camera *camera, hmatrix *lookAt, hmatrix *uiProjection,
                       hmatrix *modelView, hmatrix *projection);
void rndXrPickPointSet(vector *point);
void rndXrCursorDraw(Camera *camera);
bool32 rndXrSensorsOnePass(void);
void rndXrAnchor2D(const vector *p);
#endif
extern real32 rndAspectRatio;                                      //aspect ratio of rendering context
extern bool8  rndFogOn;
extern hmatrix rndCameraMatrix;
void rndViewEyePosition(vector *out);   // where the view being drawn is seen from (world)
void rndViewEyeBackward(vector *out);   // ... and its backward direction (world)
extern hmatrix rndProjectionMatrix;
extern bool32 rndNormalization;
extern bool32 rndTakeScreenshot;
extern udword rndLightingEnabled;
extern bool32 rndScissorEnabled;
extern GLfloat rndClearColor[4];

#if RND_POLY_STATS
extern sdword rndDisplayPolyStats;
extern sdword rndNumberPolys;
extern sdword rndNumberTextured;
extern sdword rndNumberSmoothed;
extern sdword rndNumberDots;
extern sdword rndNumberLines;
#endif

extern renderfunction rndMainViewRender;

/*=============================================================================
    Functions:
=============================================================================*/

//startup/shutdown the rendering module.
sdword rndInit(rndinitdata *initData);
sdword rndSmallInit(rndinitdata* initData, bool32 GL);
void rndClose(void);

//render a mission sphere using a specific camera.  Or don't render; it's your call.
void rndMainViewRenderFunction(Camera *camera);             //normal rendering mode
void rndMainViewRenderNothingFunction(Camera *camera);      //don't do anything; just return
void rndMainViewAllButRenderFunction(Camera *camera);       //compute selection info but don't render
void rndBackgroundRender(real32 radius, Camera *camera, bool32 bDrawStars);

//main render task
DECLARE_TASK(rndRenderTask);

//enable certain renderer options
void rndHintInc(void);
void rndBackFaceCullEnable(sdword bEnable);
sdword rndLightingEnable(sdword bEnable);
sdword rndTextureEnable(sdword bEnable);
void rndBillboardEnable(vector *centre);
void rndBillboardDisable(void);
udword rndTextureEnvironment(udword mode);
sdword rndNormalizeEnable(sdword bEnable);
sdword rndAdditiveBlends(sdword bAdditive);
void rndBlendFunc(GLenum src, GLenum dst);
void rndUiPremultipliedSet(bool32 on);
sdword rndMaterialfv(sdword face, sdword pname, real32* params);
void rndSetClearColor(color c);
void rndGetClearColor(GLfloat c[4]);

real32 rndComputeOverlap(Ship* ship, real32 scalar);

void rndEnvironmentMap(vector* camera, vector* A, vector* B, vector* C,
                       vector* U, vector* V, vector* W);
void rndEnvironmentMapConvex(vector* camera, vector* A, vector* B, vector* C,
                       real32 convex, vector* U, vector* V, vector* W);

void rndSetScreenFill(sdword count, color c);


void rndResetGLState(void);

void rndClearToBlack(void);
void rndAllClearToBlack(void);
void rndClear(void);
void rndFlush(void);

//render utility functions
void rndRenderAHomeworld(void* camera, void *world);
bool32 rndShipVisible(SpaceObj* spaceobj, Camera* camera);
bool32 rndShipVisibleUsingCoordSys(SpaceObj* spaceobj, Camera* camera);
void rndDrawScissorBars(bool32 scissorEnabled);

#if RND_GL_STATE_DEBUG
extern bool32 rndGLStateSaving;
void rndGLStateLogFunction(char *location);
#define rndGLStateLog(s) if (rndGLStateSaving) rndGLStateLogFunction(s);
#else
#define rndGLStateLog(s)
#endif

#endif
