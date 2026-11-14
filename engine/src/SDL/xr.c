/*=============================================================================
    XR.C: OpenXR platform layer for Quest (phase 4a, "virtual cinema").

    The game keeps rendering into SDL's window surface (a 1280x960 GLES 3 surface;
    gl4es translates its GL 1.x calls). At the end of each frame we blit that
    framebuffer into an OpenXR swapchain image and submit it as a quad layer
    floating in front of the player. Controller aim rays are intersected with the
    quad to drive the mouse cursor; triggers are the left mouse button.

    GL calls here go straight to the driver (libGLESv2 via dlsym), not through
    gl4es, and restore every piece of state they touch, so gl4es's cached state
    stays valid. The OpenXR loader (libopenxr_loader.so, packaged from Maven by
    Gradle) is dlopen()ed; all XR entry points come from xrGetInstanceProcAddr.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include "xr.h"

#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <EGL/egl.h>
#define GL_GLES_PROTOTYPES 0        // no gl* prototypes: they'd resolve to gl4es's exports
#include <GLES3/gl3.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <SDL2/SDL.h>

#define TAG "HWXR"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#ifndef GL_FRAMEBUFFER_SRGB_EXT
#define GL_FRAMEBUFFER_SRGB_EXT 0x8DB9
#endif

/*-----------------------------------------------------------------------------
    Virtual screen placement (LOCAL space: origin at the head when the session
    started, -Z forward, +Y up). 4:3 like the game.
-----------------------------------------------------------------------------*/
#define SCREEN_DISTANCE 2.2f
#define SCREEN_WIDTH_M  2.4f
#define SCREEN_HEIGHT_M 1.8f

/*-----------------------------------------------------------------------------
    OpenXR entry points
-----------------------------------------------------------------------------*/
static PFN_xrGetInstanceProcAddr pxrGetInstanceProcAddr;

#define XR_FUNCS(X) \
    X(xrResultToString) X(xrGetSystem) X(xrGetOpenGLESGraphicsRequirementsKHR) \
    X(xrCreateSession) X(xrCreateReferenceSpace) X(xrEnumerateSwapchainFormats) \
    X(xrCreateSwapchain) X(xrEnumerateSwapchainImages) X(xrPollEvent) \
    X(xrBeginSession) X(xrEndSession) X(xrRequestExitSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) \
    X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage) X(xrReleaseSwapchainImage) \
    X(xrStringToPath) X(xrCreateActionSet) X(xrCreateAction) \
    X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets) X(xrSyncActions) \
    X(xrGetActionStateFloat) X(xrGetActionStateBoolean) X(xrGetActionStateVector2f) \
    X(xrCreateActionSpace) X(xrLocateSpace)

#define XR_DECLARE(name) static PFN_##name p##name;
XR_FUNCS(XR_DECLARE)

/*-----------------------------------------------------------------------------
    Raw driver GL (bypassing gl4es)
-----------------------------------------------------------------------------*/
#define GL_FUNCS(X) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) \
    X(PFNGLGETINTEGERVPROC, glGetIntegerv) \
    X(PFNGLISENABLEDPROC, glIsEnabled) \
    X(PFNGLENABLEPROC, glEnable) \
    X(PFNGLDISABLEPROC, glDisable) \
    X(PFNGLGETSTRINGPROC, glGetString)

#define GL_DECLARE(type, name) static type raw_##name;
GL_FUNCS(GL_DECLARE)

/*-----------------------------------------------------------------------------
    State
-----------------------------------------------------------------------------*/
static int xrActive;                // xrStartup succeeded
static XrInstance instance;
static XrSystemId systemId;
static XrSession session;
static XrSpace localSpace;
static XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
static int sessionRunning;

// One swapchain per render pass (rndPassCount in render.h); each pass's window framebuffer
// is copied to its own target.
#define XR_MAX_PASSES 2
typedef struct
{
    XrSwapchain handle;
    uint32_t imageCount;
    GLuint framebuffers[8];
} PassTarget;
static PassTarget passTargets[XR_MAX_PASSES];
static int scWidth, scHeight;
static int64_t scFormat;
static int scIsSrgb, haveSrgbWriteControl;

// Frame in progress: xrFrameBegin .. (xrPassEnd per pass) .. end.
static int inFrame;
static XrFrameState frameState;
static int passCount = 1;
static unsigned passesDone;         // bit per pass copied this frame
static int debugTwoPasses;          // 4b-2 test: <data>/xr-debug-2pass -> two passes, side-by-side screens

/*-----------------------------------------------------------------------------
    Input state. Controls are assigned by role, not by hand: the pointer hand is
    the mouse, the modifier hand holds the keyboard modifiers
    (Docs/controller-mapping.md). Left-handed mode swaps the roles; it is on when
    the file "xr-left-handed" exists in the data directory.
-----------------------------------------------------------------------------*/
enum { HAND_LEFT, HAND_RIGHT };
static int pointerHand = HAND_RIGHT, modifierHand = HAND_LEFT;

static XrActionSet actionSet;
static XrAction aimAction, triggerAction, gripAction, stickAction, stickClickAction;
static XrAction primaryAction, secondaryAction, menuAction;   // A/X, B/Y, left menu
static XrPath handPath[2];
static XrSpace aimSpace[2];

typedef struct
{
    float trigger, grip;
    XrVector2f stick;
    int stickClick, primary, secondary, menu;
} HandInput;

// Every game key we can hold, with its current state, so all can be released together.
typedef enum
{
    K_SHIFT, K_CTRL, K_ALT, K_Z, K_F, K_ESC, K_M, K_SPACE, K_P, K_TAB, K_LEFT, K_RIGHT, K_COUNT
} GameKey;
static const SDL_Scancode gameKeyScancode[K_COUNT] = {
    SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_Z, SDL_SCANCODE_F,
    SDL_SCANCODE_ESCAPE, SDL_SCANCODE_M, SDL_SCANCODE_SPACE, SDL_SCANCODE_P, SDL_SCANCODE_TAB,
    SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
};
static int gameKeyDown[K_COUNT];
// Taps are held for a few frames, like a real key press: the game drains all queued events
// first and only then asks keyIsHit(), so a modifier released in the same batch would be missed.
#define TAP_FRAMES 3
static int gameKeyTapFrames[K_COUNT];

static int leftButtonDown, rightButtonDown;
static int pointerTrigger, pointerGrip, modifierTrigger, modifierGrip;  // with hysteresis
static int flickArmed = 1;
static int cursorX = -1, cursorY = -1;
static Uint32 lastClickTime;
static int lastClickX, lastClickY, clickCount;

// Camera control: the game's joystick hooks (Camera.c), consumed and reset every frame.
extern short camJoyZoom, camJoyDeclination, camJoyRightAscension;
#define CAM_JOY_ROT_SENS  0.15f     // CAMERA_JOYSTICK_*_SENS in Camera.c
#define CAM_JOY_ZOOM_SENS 0.2f      // CAMERA_JOYSTICK_ZOOM_SENS
#define STICK_DEADZONE    0.15f
#define ROTATE_MAX_RAD_S  1.75f     // ~100 degrees per second at full deflection
#define ZOOM_MAX_PER_S    3.0f      // x3 closer / farther per second at full deflection

static int xrCheck(XrResult r, const char *what)
{
    if (XR_SUCCEEDED(r)) return 1;
    char msg[XR_MAX_RESULT_STRING_SIZE] = "";
    if (pxrResultToString && instance) pxrResultToString(instance, r, msg);
    LOGE("%s failed: %d %s", what, r, msg);
    return 0;
}
#define XR_CHECK(call) xrCheck((call), #call)

static XrPath path(const char *s)
{
    XrPath p = XR_NULL_PATH;
    XR_CHECK(pxrStringToPath(instance, s, &p));
    return p;
}

/*-----------------------------------------------------------------------------
    Startup
-----------------------------------------------------------------------------*/
static int loadGl(void)
{
    void *lib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { LOGE("dlopen libGLESv2.so: %s", dlerror()); return 0; }
#define GL_LOAD(type, name) \
    if (!(raw_##name = (type)dlsym(lib, #name))) { LOGE("missing %s", #name); return 0; }
    GL_FUNCS(GL_LOAD)
    return 1;
}

static int loadLoader(void)
{
    void *lib = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { LOGE("dlopen libopenxr_loader.so: %s", dlerror()); return 0; }
    pxrGetInstanceProcAddr = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
    if (!pxrGetInstanceProcAddr) { LOGE("missing xrGetInstanceProcAddr"); return 0; }
    return 1;
}

static int createInstance(JavaVM *vm, jobject activity)
{
    PFN_xrInitializeLoaderKHR initLoader = NULL;
    pxrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&initLoader);
    if (initLoader)
    {
        XrLoaderInitInfoAndroidKHR li = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM = vm;
        li.applicationContext = activity;
        if (!XR_CHECK(initLoader((XrLoaderInitInfoBaseHeaderKHR *)&li))) return 0;
    }

    PFN_xrCreateInstance createInstanceFn = NULL;
    pxrGetInstanceProcAddr(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&createInstanceFn);
    if (!createInstanceFn) { LOGE("missing xrCreateInstance"); return 0; }

    const char *extensions[] = {
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
        XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
    };
    XrInstanceCreateInfoAndroidKHR android = {XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = activity;

    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    ci.next = &android;
    strncpy(ci.applicationInfo.applicationName, "Homeworld XR", XR_MAX_APPLICATION_NAME_SIZE - 1);
    ci.applicationInfo.applicationVersion = 1;
    strncpy(ci.applicationInfo.engineName, "HomeworldSDL", XR_MAX_ENGINE_NAME_SIZE - 1);
    ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ci.enabledExtensionCount = sizeof(extensions) / sizeof(extensions[0]);
    ci.enabledExtensionNames = extensions;
    if (!XR_CHECK(createInstanceFn(&ci, &instance))) return 0;

#define XR_LOAD(name) \
    if (!XR_CHECK(pxrGetInstanceProcAddr(instance, #name, (PFN_xrVoidFunction *)&p##name))) return 0;
    XR_FUNCS(XR_LOAD)
    return 1;
}

static int createSession(void)
{
    XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!XR_CHECK(pxrGetSystem(instance, &sgi, &systemId))) return 0;

    // Required before xrCreateSession.
    XrGraphicsRequirementsOpenGLESKHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    if (!XR_CHECK(pxrGetOpenGLESGraphicsRequirementsKHR(instance, systemId, &req))) return 0;
    LOGI("GLES requirement: %d.%d - %d.%d",
         XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
         XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));

    // Bind to the context SDL created and made current.
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext context = eglGetCurrentContext();
    EGLint configId = 0, count = 0;
    EGLConfig config = 0;
    eglQueryContext(display, context, EGL_CONFIG_ID, &configId);
    EGLint attribs[] = {EGL_CONFIG_ID, configId, EGL_NONE};
    if (!eglChooseConfig(display, attribs, &config, 1, &count) || count < 1)
    {
        LOGE("no EGLConfig for config id %d", configId);
        return 0;
    }

    XrGraphicsBindingOpenGLESAndroidKHR binding = {XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    binding.display = display;
    binding.config = config;
    binding.context = context;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &binding;
    sci.systemId = systemId;
    if (!XR_CHECK(pxrCreateSession(instance, &sci, &session))) return 0;

    XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rs.poseInReferenceSpace.orientation.w = 1.0f;
    return XR_CHECK(pxrCreateReferenceSpace(session, &rs, &localSpace));
}

static int createPassTarget(PassTarget *target);

static int createSwapchain(void)
{
    SDL_Window *window = SDL_GL_GetCurrentWindow();
    SDL_GL_GetDrawableSize(window, &scWidth, &scHeight);

    uint32_t n = 0;
    if (!XR_CHECK(pxrEnumerateSwapchainFormats(session, 0, &n, NULL)) || n == 0) return 0;
    int64_t *formats = SDL_malloc(n * sizeof(int64_t));
    if (!XR_CHECK(pxrEnumerateSwapchainFormats(session, n, &n, formats))) { SDL_free(formats); return 0; }

    // The game writes gamma-encoded colours. Quest treats UNORM swapchains as linear, so use
    // an sRGB swapchain and copy the bytes unchanged (sRGB write conversion switched off).
    const char *ext = (const char *)raw_glGetString(GL_EXTENSIONS);
    haveSrgbWriteControl = ext && strstr(ext, "GL_EXT_sRGB_write_control") != NULL;
    int64_t chosen = 0;
    for (uint32_t i = 0; i < n; i++)
    {
        if (formats[i] == GL_SRGB8_ALPHA8 && haveSrgbWriteControl) { chosen = formats[i]; break; }
    }
    if (!chosen)
    {
        for (uint32_t i = 0; i < n; i++)
        {
            if (formats[i] == GL_RGBA8) { chosen = formats[i]; break; }
        }
    }
    if (!chosen) chosen = formats[0];
    SDL_free(formats);
    scFormat = chosen;
    scIsSrgb = chosen == GL_SRGB8_ALPHA8;
    LOGI("swapchain %dx%d format 0x%llx (sRGB write control %s)", scWidth, scHeight,
         (unsigned long long)chosen, haveSrgbWriteControl ? "yes" : "no");

    for (int i = 0; i < XR_MAX_PASSES; i++)
    {
        if (!createPassTarget(&passTargets[i])) return 0;
    }
    return 1;
}

static int createPassTarget(PassTarget *target)
{
    XrSwapchainCreateInfo sci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sci.format = scFormat;
    sci.sampleCount = 1;
    sci.width = scWidth;
    sci.height = scHeight;
    sci.faceCount = 1;
    sci.arraySize = 1;
    sci.mipCount = 1;
    if (!XR_CHECK(pxrCreateSwapchain(session, &sci, &target->handle))) return 0;

    XrSwapchainImageOpenGLESKHR images[8];
    for (int i = 0; i < 8; i++)
    {
        images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
        images[i].next = NULL;
    }
    if (!XR_CHECK(pxrEnumerateSwapchainImages(target->handle, 8, &target->imageCount,
                                              (XrSwapchainImageBaseHeader *)images))) return 0;

    GLint oldDraw = 0;
    raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    raw_glGenFramebuffers(target->imageCount, target->framebuffers);
    for (uint32_t i = 0; i < target->imageCount; i++)
    {
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target->framebuffers[i]);
        raw_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, images[i].image, 0);
        GLenum status = raw_glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) LOGE("swapchain FBO %u incomplete: 0x%x", i, status);
    }
    raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    return 1;
}

static XrAction makeAction(XrActionType type, const char *name, const char *label)
{
    XrActionCreateInfo aci = {XR_TYPE_ACTION_CREATE_INFO};
    aci.actionType = type;
    strncpy(aci.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    strncpy(aci.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    aci.countSubactionPaths = 2;
    aci.subactionPaths = handPath;
    XrAction action = XR_NULL_HANDLE;
    XR_CHECK(pxrCreateAction(actionSet, &aci, &action));
    return action;
}

static int createActions(void)
{
    XrActionSetCreateInfo asci = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(asci.actionSetName, "gameplay");
    strcpy(asci.localizedActionSetName, "Gameplay");
    if (!XR_CHECK(pxrCreateActionSet(instance, &asci, &actionSet))) return 0;

    handPath[HAND_LEFT] = path("/user/hand/left");
    handPath[HAND_RIGHT] = path("/user/hand/right");

    aimAction        = makeAction(XR_ACTION_TYPE_POSE_INPUT,     "aim",         "Aim");
    triggerAction    = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,    "trigger",     "Trigger");
    gripAction       = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,    "grip",        "Grip");
    stickAction      = makeAction(XR_ACTION_TYPE_VECTOR2F_INPUT, "stick",       "Thumbstick");
    stickClickAction = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "stick_click", "Thumbstick click");
    primaryAction    = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "primary",     "A / X");
    secondaryAction  = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "secondary",   "B / Y");
    menuAction       = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT,  "menu",        "Menu");

    XrActionSuggestedBinding bindings[] = {
        {aimAction,        path("/user/hand/left/input/aim/pose")},
        {aimAction,        path("/user/hand/right/input/aim/pose")},
        {triggerAction,    path("/user/hand/left/input/trigger/value")},
        {triggerAction,    path("/user/hand/right/input/trigger/value")},
        {gripAction,       path("/user/hand/left/input/squeeze/value")},
        {gripAction,       path("/user/hand/right/input/squeeze/value")},
        {stickAction,      path("/user/hand/left/input/thumbstick")},
        {stickAction,      path("/user/hand/right/input/thumbstick")},
        {stickClickAction, path("/user/hand/left/input/thumbstick/click")},
        {stickClickAction, path("/user/hand/right/input/thumbstick/click")},
        {primaryAction,    path("/user/hand/left/input/x/click")},
        {primaryAction,    path("/user/hand/right/input/a/click")},
        {secondaryAction,  path("/user/hand/left/input/y/click")},
        {secondaryAction,  path("/user/hand/right/input/b/click")},
        {menuAction,       path("/user/hand/left/input/menu/click")},
    };
    XrInteractionProfileSuggestedBinding ipsb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    ipsb.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    ipsb.countSuggestedBindings = sizeof(bindings) / sizeof(bindings[0]);
    ipsb.suggestedBindings = bindings;
    if (!XR_CHECK(pxrSuggestInteractionProfileBindings(instance, &ipsb))) return 0;

    XrSessionActionSetsAttachInfo ai = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    ai.countActionSets = 1;
    ai.actionSets = &actionSet;
    if (!XR_CHECK(pxrAttachSessionActionSets(session, &ai))) return 0;

    for (int h = 0; h < 2; h++)
    {
        XrActionSpaceCreateInfo asc = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        asc.action = aimAction;
        asc.subactionPath = handPath[h];
        asc.poseInActionSpace.orientation.w = 1.0f;
        if (!XR_CHECK(pxrCreateActionSpace(session, &asc, &aimSpace[h]))) return 0;
    }

    // Handedness (to become an in-game option): touch <data>/xr-left-handed to swap roles.
    char flag[1024];
    const char *data = getenv("HW_Data");
    snprintf(flag, sizeof(flag), "%s/xr-left-handed", data ? data : ".");
    if (access(flag, F_OK) == 0)
    {
        pointerHand = HAND_LEFT;
        modifierHand = HAND_RIGHT;
    }
    LOGI("pointer hand: %s", pointerHand == HAND_RIGHT ? "right" : "left");

    snprintf(flag, sizeof(flag), "%s/xr-debug-2pass", data ? data : ".");
    debugTwoPasses = access(flag, F_OK) == 0;
    if (debugTwoPasses) LOGI("debug: two render passes, side-by-side screens");
    return 1;
}

int xrStartup(void)
{
    if (xrActive) return 1;

    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject localActivity = (jobject)SDL_AndroidGetActivity();
    JavaVM *vm = NULL;
    if (!env || !localActivity || (*env)->GetJavaVM(env, &vm) != 0)
    {
        LOGE("no JNI environment / activity");
        return 0;
    }
    jobject activity = (*env)->NewGlobalRef(env, localActivity);  // OpenXR keeps it
    (*env)->DeleteLocalRef(env, localActivity);

    if (!loadGl() || !loadLoader() || !createInstance(vm, activity) || !createSession() ||
        !createSwapchain() || !createActions())
    {
        LOGE("OpenXR startup failed; staying a flat app");
        return 0;
    }
    xrActive = 1;
    LOGI("OpenXR ready");
    return 1;
}

/*-----------------------------------------------------------------------------
    Per-frame
-----------------------------------------------------------------------------*/
static void handleSessionState(XrSessionState state)
{
    sessionState = state;
    LOGI("session state %d", state);
    switch (state)
    {
        case XR_SESSION_STATE_READY:
        {
            XrSessionBeginInfo bi = {XR_TYPE_SESSION_BEGIN_INFO};
            bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (XR_CHECK(pxrBeginSession(session, &bi))) sessionRunning = 1;
            break;
        }
        case XR_SESSION_STATE_STOPPING:
            XR_CHECK(pxrEndSession(session));
            sessionRunning = 0;
            break;
        case XR_SESSION_STATE_EXITING:
        case XR_SESSION_STATE_LOSS_PENDING:
        {
            // The user quit from the system menu: let the game shut down normally.
            SDL_Event quit;
            SDL_zero(quit);
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
            sessionRunning = 0;
            break;
        }
        default:
            break;
    }
}

static void pollEvents(void)
{
    XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
    while (pxrPollEvent(instance, &ev) == XR_SUCCESS)
    {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
        {
            handleSessionState(((XrEventDataSessionStateChanged *)&ev)->state);
        }
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        ev.next = NULL;
    }
}

static void copyFrameToSwapchain(int pass)
{
    XrSwapchain swapchain = passTargets[pass].handle;
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!XR_CHECK(pxrAcquireSwapchainImage(swapchain, &ai, &index))) return;
    XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_CHECK(pxrWaitSwapchainImage(swapchain, &wi)))
    {
        GLint oldRead = 0, oldDraw = 0;
        GLboolean scissor = raw_glIsEnabled(GL_SCISSOR_TEST);
        raw_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
        raw_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
        if (scissor) raw_glDisable(GL_SCISSOR_TEST);
        if (scIsSrgb) raw_glDisable(GL_FRAMEBUFFER_SRGB_EXT);   // copy bytes, don't re-encode

        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);           // the window surface the game drew
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, passTargets[pass].framebuffers[index]);
        raw_glBlitFramebuffer(0, 0, scWidth, scHeight, 0, 0, scWidth, scHeight,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);

        if (scIsSrgb) raw_glEnable(GL_FRAMEBUFFER_SRGB_EXT);
        if (scissor) raw_glEnable(GL_SCISSOR_TEST);
        raw_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
        raw_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
    }
    XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR_CHECK(pxrReleaseSwapchainImage(swapchain, &ri));
}

static Uint32 currentWindowId(void)
{
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    return w ? SDL_GetWindowID(w) : 0;
}

static void pushMouseButton(Uint8 button, int down, int x, int y)
{
    SDL_Event e;
    SDL_zero(e);
    if (down && button == SDL_BUTTON_LEFT)
    {   // SDL can't see these clicks, so count double-clicks ourselves
        Uint32 now = SDL_GetTicks();
        if (now - lastClickTime < 400 && abs(x - lastClickX) < 12 && abs(y - lastClickY) < 12) clickCount++;
        else clickCount = 1;
        lastClickTime = now;
        lastClickX = x;
        lastClickY = y;
    }
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.button = button;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.clicks = button == SDL_BUTTON_LEFT ? (Uint8)(clickCount > 2 ? 2 : clickCount) : 1;
    e.button.x = x;
    e.button.y = y;
    e.button.windowID = currentWindowId();
    SDL_PushEvent(&e);
}

static void setGameKey(GameKey k, int down)
{
    if (gameKeyDown[k] == down) return;
    gameKeyDown[k] = down;
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = gameKeyScancode[k];
    e.key.keysym.sym = SDL_GetKeyFromScancode(gameKeyScancode[k]);
    e.key.windowID = currentWindowId();
    SDL_PushEvent(&e);
}

static void tapGameKey(GameKey k)
{
    setGameKey(k, 1);
    gameKeyTapFrames[k] = TAP_FRAMES;
}

// Held state for a key = what the controller says, or a tap still running.
static void holdGameKey(GameKey k, int held)
{
    setGameKey(k, held || gameKeyTapFrames[k] > 0);
}

static void tickTaps(void)
{
    for (int k = 0; k < K_COUNT; k++)
    {
        if (gameKeyTapFrames[k] > 0 && --gameKeyTapFrames[k] == 0) holdGameKey((GameKey)k, 0);
    }
}

// Release everything we hold, e.g. when the system menu takes input focus.
static void releaseAll(void)
{
    for (int k = 0; k < K_COUNT; k++)
    {
        gameKeyTapFrames[k] = 0;
        setGameKey((GameKey)k, 0);
    }
    if (leftButtonDown) pushMouseButton(SDL_BUTTON_LEFT, 0, cursorX, cursorY);
    if (rightButtonDown) pushMouseButton(SDL_BUTTON_RIGHT, 0, cursorX, cursorY);
    leftButtonDown = rightButtonDown = 0;
    pointerTrigger = pointerGrip = modifierTrigger = modifierGrip = 0;
    camJoyZoom = camJoyDeclination = camJoyRightAscension = 0;
}

static float getFloat(XrAction a, int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    XrActionStateFloat st = {XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(pxrGetActionStateFloat(session, &gi, &st)) && st.isActive ? st.currentState : 0.0f;
}

static int getBool(XrAction a, int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(pxrGetActionStateBoolean(session, &gi, &st)) && st.isActive && st.currentState;
}

static XrVector2f getStick(int hand)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = stickAction;
    gi.subactionPath = handPath[hand];
    XrActionStateVector2f st = {XR_TYPE_ACTION_STATE_VECTOR2F};
    XrVector2f zero = {0.0f, 0.0f};
    return XR_SUCCEEDED(pxrGetActionStateVector2f(session, &gi, &st)) && st.isActive ? st.currentState : zero;
}

static void readHand(int hand, HandInput *in)
{
    in->trigger = getFloat(triggerAction, hand);
    in->grip = getFloat(gripAction, hand);
    in->stick = getStick(hand);
    in->stickClick = getBool(stickClickAction, hand);
    in->primary = getBool(primaryAction, hand);
    in->secondary = getBool(secondaryAction, hand);
    in->menu = getBool(menuAction, hand);
}

static int analogPressed(float value, int wasDown)
{
    return wasDown ? value > 0.45f : value > 0.55f;     // hysteresis
}

static float deadzone(float v)
{
    if (fabsf(v) < STICK_DEADZONE) return 0.0f;
    return (v - copysignf(STICK_DEADZONE, v)) / (1.0f - STICK_DEADZONE);
}

static short toCamJoy(float v)
{
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return (short)(v * 32767.0f);
}

// Intersect a hand's aim ray with the virtual screen. A ray slightly past an edge is clamped onto
// that edge, like a mouse stopped by the screen border, so pointing below the screen reaches the
// bottom row and pops up the taskbar. Returns 1 and window pixel coords on a hit.
static int aimAtScreen(int hand, XrTime time, int *px, int *py)
{
    XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
    if (!XR_SUCCEEDED(pxrLocateSpace(aimSpace[hand], localSpace, time, &loc))) return 0;
    if ((loc.locationFlags & (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) !=
        (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) return 0;

    XrQuaternionf q = loc.pose.orientation;
    XrVector3f o = loc.pose.position;
    // forward = q * (0,0,-1)
    float dx = -2.0f * (q.x * q.z + q.w * q.y);
    float dy = -2.0f * (q.y * q.z - q.w * q.x);
    float dz = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    if (dz > -1e-4f) return 0;                       // pointing away from the screen
    float t = (-SCREEN_DISTANCE - o.z) / dz;
    float hx = o.x + t * dx, hy = o.y + t * dy;
    float u = hx / SCREEN_WIDTH_M + 0.5f;            // 0..1 left to right
    float v = 0.5f - hy / SCREEN_HEIGHT_M;           // 0..1 top to bottom
    const float margin = 0.25f;
    if (u < -margin || u > 1.0f + margin || v < -margin || v > 1.0f + margin) return 0;
    if (u < 0.0f) u = 0.0f;
    if (v < 0.0f) v = 0.0f;
    *px = u >= 1.0f ? scWidth - 1 : (int)(u * scWidth);
    *py = v >= 1.0f ? scHeight - 1 : (int)(v * scHeight);
    return 1;
}

static void updateInput(XrTime time, XrDuration period)
{
    if (sessionState != XR_SESSION_STATE_FOCUSED)
    {   // system menu etc. has the input
        releaseAll();
        return;
    }

    XrActiveActionSet active = {actionSet, XR_NULL_PATH};
    XrActionsSyncInfo si = {XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    if (!XR_SUCCEEDED(pxrSyncActions(session, &si))) return;

    tickTaps();

    HandInput p, m;
    readHand(pointerHand, &p);
    readHand(modifierHand, &m);
    float dt = period > 0 ? (float)period * 1e-9f : 1.0f / 72.0f;

    // --- Pointer hand: the mouse. While the right button is held the game itself steers the
    // cursor (it centres it and measures drags), so the ray must leave it alone then.
    int x, y;
    if (!rightButtonDown && aimAtScreen(pointerHand, time, &x, &y) && (x != cursorX || y != cursorY))
    {
        cursorX = x;
        cursorY = y;
        SDL_WarpMouseInWindow(NULL, x, y);
    }
    pointerTrigger = analogPressed(p.trigger, pointerTrigger);
    pointerGrip = analogPressed(p.grip, pointerGrip);
    if (cursorX >= 0)
    {
        if (pointerTrigger != leftButtonDown)
        {
            leftButtonDown = pointerTrigger;
            pushMouseButton(SDL_BUTTON_LEFT, leftButtonDown, cursorX, cursorY);
        }
        if (pointerGrip != rightButtonDown)
        {
            rightButtonDown = pointerGrip;
            pushMouseButton(SDL_BUTTON_RIGHT, rightButtonDown, cursorX, cursorY);
        }
    }
    holdGameKey(K_F, p.primary);         // focus
    holdGameKey(K_ESC, p.secondary);     // cancel / back / game menu
    holdGameKey(K_M, p.stickClick);      // move

    // Camera orbit, like dragging with the right mouse button: stick right = drag right.
    float rx = deadzone(p.stick.x), ry = deadzone(p.stick.y);
    camJoyRightAscension = toCamJoy(-rx * ROTATE_MAX_RAD_S * dt / CAM_JOY_ROT_SENS);
    camJoyDeclination = toCamJoy(ry * ROTATE_MAX_RAD_S * dt / CAM_JOY_ROT_SENS);

    // --- Modifier hand: keyboard modifiers, held.
    modifierGrip = analogPressed(m.grip, modifierGrip);
    modifierTrigger = analogPressed(m.trigger, modifierTrigger);
    holdGameKey(K_SHIFT, modifierGrip);
    holdGameKey(K_CTRL, modifierTrigger);
    holdGameKey(K_ALT, m.primary);
    holdGameKey(K_Z, m.secondary);
    holdGameKey(K_SPACE, m.stickClick);  // sensors manager
    holdGameKey(K_P, m.menu || p.menu);  // pause (only the left controller has a menu button)

    // Zoom: push forward to zoom in. camJoyZoom > 0 zooms out (multiplier 1 + 0.2 * v).
    float mz = deadzone(m.stick.y);
    float factor = powf(ZOOM_MAX_PER_S, -mz * dt);
    camJoyZoom = toCamJoy((factor - 1.0f) / CAM_JOY_ZOOM_SENS);

    // Flicks, re-armed near the centre:
    //   right = Tab (next formation), left = Shift+Tab (previous; tutorial lesson 7 needs Tab)
    //   with X (Alt) held: left/right = Alt+arrow, the game's own keys for focus back/forward
    if (flickArmed && fabsf(m.stick.x) > 0.8f)
    {
        int right = m.stick.x > 0.0f;
        if (gameKeyDown[K_ALT])
        {
            tapGameKey(right ? K_RIGHT : K_LEFT);
        }
        else if (right)
        {
            tapGameKey(K_TAB);
        }
        else
        {
            tapGameKey(K_SHIFT);    // pressed before Tab, released a few frames later
            tapGameKey(K_TAB);
        }
        flickArmed = 0;
    }
    else if (fabsf(m.stick.x) < 0.3f)
    {
        flickArmed = 1;
    }
}

int xrFrameBegin(void)
{
    if (!xrActive) return 1;

    pollEvents();
    passCount = debugTwoPasses ? 2 : 1;
    if (!sessionRunning)
    {
        SDL_Delay(10);          // headset off / not ready: don't spin
        return 1;
    }

    XrFrameWaitInfo fwi = {XR_TYPE_FRAME_WAIT_INFO};
    frameState.type = XR_TYPE_FRAME_STATE;
    frameState.next = NULL;
    if (!XR_CHECK(pxrWaitFrame(session, &fwi, &frameState))) return 1;
    XrFrameBeginInfo fbi = {XR_TYPE_FRAME_BEGIN_INFO};
    if (!XR_CHECK(pxrBeginFrame(session, &fbi))) return 1;
    inFrame = 1;
    passesDone = 0;

    updateInput(frameState.predictedDisplayTime, frameState.predictedDisplayPeriod);
    return passCount;
}

void xrPassEnd(int pass)
{
    if (!inFrame || !frameState.shouldRender || pass < 0 || pass >= passCount) return;
    copyFrameToSwapchain(pass);
    passesDone |= 1u << pass;
}

static void endFrame(void)
{
    XrCompositionLayerQuad quads[XR_MAX_PASSES];
    const XrCompositionLayerBaseHeader *layers[XR_MAX_PASSES];
    uint32_t layerCount = 0;

    for (int pass = 0; pass < passCount; pass++)
    {
        if (!(passesDone & (1u << pass))) continue;
        XrCompositionLayerQuad *quad = &quads[layerCount];
        memset(quad, 0, sizeof(*quad));
        quad->type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        quad->space = localSpace;
        quad->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad->subImage.swapchain = passTargets[pass].handle;
        quad->subImage.imageRect.extent.width = scWidth;
        quad->subImage.imageRect.extent.height = scHeight;
        quad->pose.orientation.w = 1.0f;
        quad->pose.position.z = -SCREEN_DISTANCE;
        if (passCount == 1)
        {
            quad->size.width = SCREEN_WIDTH_M;
            quad->size.height = SCREEN_HEIGHT_M;
        }
        else
        {   // debug: passes side by side (input still maps to the single-screen area)
            quad->size.width = SCREEN_WIDTH_M * 0.65f;
            quad->size.height = SCREEN_HEIGHT_M * 0.65f;
            quad->pose.position.x = (pass == 0 ? -0.5f : 0.5f) * SCREEN_WIDTH_M * 0.7f;
        }
        layers[layerCount++] = (const XrCompositionLayerBaseHeader *)quad;
    }

    XrFrameEndInfo fei = {XR_TYPE_FRAME_END_INFO};
    fei.displayTime = frameState.predictedDisplayTime;
    fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fei.layerCount = layerCount;
    fei.layers = layers;
    XR_CHECK(pxrEndFrame(session, &fei));
    inFrame = 0;
}

int xrPresentFrame(int taskFrame)
{
    if (!xrActive) return 0;

    if (inFrame)
    {
        if (taskFrame)
        {   // end of rndRenderTask: the final pass is in the window framebuffer
            xrPassEnd(passCount - 1);
            endFrame();
        }
        return 1;               // a flush in the middle of a frame (e.g. rndClear) shows nothing
    }
    if (taskFrame)
    {
        return 1;               // the task's frame had no XR frame (session not running)
    }

    // A flush outside rndRenderTask (rndClear during loading etc.): present it as its own frame.
    xrFrameBegin();
    if (inFrame)
    {
        xrPassEnd(0);
        endFrame();
    }
    return 1;
}

void xrFrameFinish(void)
{
    if (inFrame) endFrame();
}

#endif
