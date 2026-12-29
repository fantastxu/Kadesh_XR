/*=============================================================================
    XRHAND_OPENXR.C: OpenXR hand data source (xrhandsrc.h), shared by the hand
    recognition test (xrhand.c, step H0 of Docs/hand-gesture-design.md,
    section 10) and the game's hand input (xrhands.c, H1).

    Core: XR_EXT_hand_tracking joints. Optional, used when the runtime offers
    them (Meta Quest): XR_FB_hand_tracking_aim (system pinch strengths and flags,
    aim ray), XR_EXT_hand_interaction (the hand profile's pinch/grasp/aim values
    and ready flags, read through an action set of its own, attached with the
    controller set) and XR_META_hand_tracking_microgestures (five boolean paths
    on that profile), XR_META_simultaneous_hands_and_controllers (one hand
    tracked while the other holds a controller; resumed on request from
    xrhands.c). Fills an HtFrame (xrhandsrc.h) per frame; everything else of
    the test and the game's recognizers is platform-neutral.

    Hands or controllers: the runtime reports each hand's current interaction
    profile (touch controller or /interaction_profiles/ext/hand_interaction_ext,
    which the hand action set below suggests bindings for);
    XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED -> xrHandProfileChanged.

    Joints are located at the frame's predicted display time in LOCAL space,
    like the controllers. A hand the cameras can't see keeps isActive true with
    the palm's location flags 0, and Meta's aim state keeps COMPUTED|VALID with
    a frozen pose (measured 2026-12-15): only the palm flags tell tracking.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <android/log.h>
#include <stdio.h>
#include <string.h>

#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>

#include <SDL2/SDL.h>

#include "xrcaps.h"
#include "xrhand.h"
#include "xrhandsrc.h"

#define TAG "HWHAND"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

_Static_assert(XR_HAND_JOINT_COUNT_EXT == HT_JOINT_COUNT && XR_HAND_JOINT_LITTLE_TIP_EXT == HT_J_LITTLE_TIP,
               "HT_J_* must follow XR_EXT_hand_tracking's joint order");

#define HAND_FUNCS(X) \
    X(xrResultToString) X(xrGetSystemProperties) X(xrStringToPath) X(xrPathToString) \
    X(xrCreateActionSet) X(xrCreateAction) X(xrSuggestInteractionProfileBindings) \
    X(xrGetActionStateFloat) X(xrGetActionStateBoolean) X(xrGetCurrentInteractionProfile) \
    X(xrCreateReferenceSpace) X(xrLocateSpace) X(xrCreateActionSpace)
#define HAND_DECLARE(name) static PFN_##name p##name;
HAND_FUNCS(HAND_DECLARE)
static PFN_xrGetInstanceProcAddr getProcAddr;
static PFN_xrCreateHandTrackerEXT pxrCreateHandTrackerEXT;
static PFN_xrDestroyHandTrackerEXT pxrDestroyHandTrackerEXT;
static PFN_xrLocateHandJointsEXT pxrLocateHandJointsEXT;
static PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA pxrResumeSimultaneous;
static PFN_xrPauseSimultaneousHandsAndControllersTrackingMETA pxrPauseSimultaneous;

static XrInstance instance;
static XrSystemId handSystem;
static XrSession session;
static XrSpace localSpace, viewSpace;
static XrPath handPath[2];

static int haveHandTracking, haveHandInteraction, haveAim, haveMicro, haveSimultaneous;
static int extensionsRead;          // the runtime's list was looked through: the have* flags count
static int systemSupportsHands;
static int simultaneousSupported, simultaneousOn;

static XrActionSet handSet;
static XrAction pinchAction, graspAction, aimActivateAction;
static XrAction pinchReadyAction, graspReadyAction, aimReadyAction;
static XrAction aimPoseAction;          // the profile's aim pose: fallback ray without XR_FB_hand_tracking_aim
static XrSpace aimPoseSpace[2];
static const char *microName[HT_MICRO_COUNT] = {"tap", "swipe_left", "swipe_right", "swipe_forward", "swipe_back"};
static const char *microPath[HT_MICRO_COUNT] = {"tap_thumb_meta", "swipe_left_meta", "swipe_right_meta",
                                                "swipe_forward_meta", "swipe_backward_meta"};
static XrAction microAction[HT_MICRO_COUNT];
static int microBound;

static XrHandTrackerEXT tracker[2];
static int trackersTried, trackersOk;
static char profileName[2][128] = {"none", "none"};
static unsigned profileTicks[2];

static int xrOk(XrResult r, const char *what)
{
    if (XR_SUCCEEDED(r)) return 1;
    char msg[XR_MAX_RESULT_STRING_SIZE] = "";
    if (pxrResultToString && instance) pxrResultToString(instance, r, msg);
    LOGE("%s failed: %d %s", what, r, msg);
    return 0;
}
#define XR_OK(call) xrOk((call), #call)

static XrPath path(const char *s)
{
    XrPath p = XR_NULL_PATH;
    XR_OK(pxrStringToPath(instance, s, &p));
    return p;
}

/*-----------------------------------------------------------------------------
    Instance extensions
-----------------------------------------------------------------------------*/
int xrHandPickExtensions(const XrExtensionProperties *props, uint32_t n, const char **names, int count, int max)
{
    static const char *wanted[] = {
        XR_EXT_HAND_TRACKING_EXTENSION_NAME,
        XR_EXT_HAND_INTERACTION_EXTENSION_NAME,
        XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME,
        XR_META_HAND_TRACKING_MICROGESTURES_EXTENSION_NAME,
        XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME,
    };
    int *flags[] = {&haveHandTracking, &haveHandInteraction, &haveAim, &haveMicro, &haveSimultaneous};
    char line[900];
    size_t len = 0;
    uint32_t i;
    int w;

    // The full list, a few hundred characters per line.
    LOGI("runtime offers %u OpenXR extensions:", n);
    line[0] = 0;
    for (i = 0; i < n; i++)
    {
        size_t l = strlen(props[i].extensionName) + 12;     // with " vN"
        if (len + l + 2 >= sizeof(line))
        {
            LOGI("  %s", line);
            len = 0;
            line[0] = 0;
        }
        len += (size_t)snprintf(line + len, sizeof(line) - len, "%s%s v%u", len ? " " : "",
                                props[i].extensionName, props[i].extensionVersion);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
    }
    if (len) LOGI("  %s", line);

    for (w = 0; w < (int)(sizeof(wanted) / sizeof(wanted[0])); w++)
    {
        for (i = 0; i < n; i++)
        {
            if (!strcmp(props[i].extensionName, wanted[w])) break;
        }
        if (i < n && count < max)
        {
            names[count++] = wanted[w];
            *flags[w] = 1;
        }
        LOGI("hand extension %s: %s", wanted[w], *flags[w] ? "enabled" : "not offered");
    }
    extensionsRead = 1;
    return count;
}

/*-----------------------------------------------------------------------------
    Action set (hand interaction profile)
-----------------------------------------------------------------------------*/
static XrAction makeAction(XrActionType type, const char *name, const char *label)
{
    XrActionCreateInfo aci = {XR_TYPE_ACTION_CREATE_INFO};
    aci.actionType = type;
    strncpy(aci.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    strncpy(aci.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    aci.countSubactionPaths = 2;
    aci.subactionPaths = handPath;
    XrAction action = XR_NULL_HANDLE;
    XR_OK(pxrCreateAction(handSet, &aci, &action));
    return action;
}

static int suggestBindings(int withMicro)
{
    static const char *side[2] = {"left", "right"};
    XrActionSuggestedBinding b[2 * (7 + HT_MICRO_COUNT)];
    char p[128];
    int n = 0, h, m;
    for (h = 0; h < 2; h++)
    {
#define BIND(act, input) \
        snprintf(p, sizeof(p), "/user/hand/%s/input/%s", side[h], input); \
        b[n].action = act; b[n].binding = path(p); n++;
        BIND(pinchAction, "pinch_ext/value")
        BIND(graspAction, "grasp_ext/value")
        BIND(aimActivateAction, "aim_activate_ext/value")
        BIND(pinchReadyAction, "pinch_ext/ready_ext")
        BIND(graspReadyAction, "grasp_ext/ready_ext")
        BIND(aimReadyAction, "aim_activate_ext/ready_ext")
        BIND(aimPoseAction, "aim/pose")
        if (withMicro)
        {
            for (m = 0; m < HT_MICRO_COUNT; m++)
            {
                char in[64];
                snprintf(in, sizeof(in), "%s/click", microPath[m]);
                BIND(microAction[m], in)
            }
        }
#undef BIND
    }
    XrInteractionProfileSuggestedBinding ipsb = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    ipsb.interactionProfile = path("/interaction_profiles/ext/hand_interaction_ext");
    ipsb.countSuggestedBindings = (uint32_t)n;
    ipsb.suggestedBindings = b;
    return XR_OK(pxrSuggestInteractionProfileBindings(instance, &ipsb));
}

// Does the system track hands (now: a runtime may say no until the player allows it)?
static void querySystem(void)
{
    XrSystemHandTrackingPropertiesEXT ht = {XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES};
    sp.next = &ht;
    if (XR_OK(pxrGetSystemProperties(instance, handSystem, &sp)))
        systemSupportsHands = ht.supportsHandTracking != XR_FALSE;
    LOGI("system %s, hand tracking %s", sp.systemName, systemSupportsHands ? "supported" : "not supported");
    if (systemSupportsHands &&
        (!XR_OK(getProcAddr(instance, "xrCreateHandTrackerEXT", (PFN_xrVoidFunction *)&pxrCreateHandTrackerEXT)) ||
         !XR_OK(getProcAddr(instance, "xrDestroyHandTrackerEXT", (PFN_xrVoidFunction *)&pxrDestroyHandTrackerEXT)) ||
         !XR_OK(getProcAddr(instance, "xrLocateHandJointsEXT", (PFN_xrVoidFunction *)&pxrLocateHandJointsEXT))))
    {
        systemSupportsHands = 0;
    }
}

static void reportCaps(void)
{
    XrCapsFacts facts = *xrCapsFacts();
    facts.handJoints = systemSupportsHands ? XRCAP_YES : XRCAP_NO;
    facts.microgestures = microBound ? XRCAP_YES : XRCAP_NO;
    facts.systemMenuGesture = haveAim ? XRCAP_YES : XRCAP_NO;   // (the aim state's MENU_PRESSED bit)
    xrCapsSetFacts(&facts);
}

static XrActionSet setupInput(void)
{
    int m;

#define HAND_LOAD(name) \
    if (!XR_OK(getProcAddr(instance, #name, (PFN_xrVoidFunction *)&p##name))) return XR_NULL_HANDLE;
    HAND_FUNCS(HAND_LOAD)
#undef HAND_LOAD

    if (haveHandTracking)
    {
        querySystem();
        if (haveSimultaneous)
        {
            XrSystemSimultaneousHandsAndControllersPropertiesMETA shc =
                {XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META};
            XrSystemProperties sp2 = {XR_TYPE_SYSTEM_PROPERTIES};
            sp2.next = &shc;
            if (XR_OK(pxrGetSystemProperties(instance, handSystem, &sp2)) && shc.supportsSimultaneousHandsAndControllers &&
                XR_OK(getProcAddr(instance, "xrResumeSimultaneousHandsAndControllersTrackingMETA",
                          (PFN_xrVoidFunction *)&pxrResumeSimultaneous)) &&
                XR_OK(getProcAddr(instance, "xrPauseSimultaneousHandsAndControllersTrackingMETA",
                          (PFN_xrVoidFunction *)&pxrPauseSimultaneous)))
            {
                simultaneousSupported = 1;
            }
            LOGI("simultaneous hands and controllers: %s", simultaneousSupported ? "supported" : "not supported");
        }
    }

    {   // the head, for the hand's position and palm direction relative to it
        XrReferenceSpaceCreateInfo rs = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        rs.poseInReferenceSpace.orientation.w = 1.0f;
        if (!XR_OK(pxrCreateReferenceSpace(session, &rs, &viewSpace))) viewSpace = XR_NULL_HANDLE;
    }

    if (!haveHandInteraction) return XR_NULL_HANDLE;

    XrActionSetCreateInfo asci = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(asci.actionSetName, "handtest");
    strcpy(asci.localizedActionSetName, "Hand test");
    if (!XR_OK(pxrCreateActionSet(instance, &asci, &handSet))) return XR_NULL_HANDLE;

    pinchAction       = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,   "hand_pinch",        "Pinch");
    graspAction       = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,   "hand_grasp",        "Grasp");
    aimActivateAction = makeAction(XR_ACTION_TYPE_FLOAT_INPUT,   "hand_aim_activate", "Aim activate");
    pinchReadyAction  = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "hand_pinch_ready",  "Pinch ready");
    graspReadyAction  = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "hand_grasp_ready",  "Grasp ready");
    aimReadyAction    = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "hand_aim_ready",    "Aim activate ready");
    aimPoseAction     = makeAction(XR_ACTION_TYPE_POSE_INPUT,    "hand_aim_pose",     "Hand aim");
    for (m = 0; m < HT_MICRO_COUNT; m++)
    {
        char name[64], label[64];
        snprintf(name, sizeof(name), "hand_micro_%s", microName[m]);
        snprintf(label, sizeof(label), "Microgesture %s", microName[m]);
        microAction[m] = makeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, name, label);
    }

    if (haveMicro && suggestBindings(1))
    {
        microBound = 1;
    }
    else if (!suggestBindings(0))
    {
        LOGE("hand interaction bindings refused; hand test without the profile's values");
        return XR_NULL_HANDLE;
    }
    for (m = 0; m < 2; m++)
    {
        XrActionSpaceCreateInfo asc = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        asc.action = aimPoseAction;
        asc.subactionPath = handPath[m];
        asc.poseInActionSpace.orientation.w = 1.0f;
        if (!XR_OK(pxrCreateActionSpace(session, &asc, &aimPoseSpace[m]))) aimPoseSpace[m] = XR_NULL_HANDLE;
    }
    LOGI("hand action set ready: hand_interaction_ext bindings%s", microBound ? " with microgestures" : "");
    return handSet;
}

XrActionSet xrHandSetup(PFN_xrGetInstanceProcAddr gpa, XrInstance inst, XrSystemId systemId,
                        XrSession sess, XrSpace local, const XrPath handPaths[2])
{
    XrActionSet set;
    getProcAddr = gpa;
    instance = inst;
    handSystem = systemId;
    session = sess;
    localSpace = local;
    handPath[0] = handPaths[0];
    handPath[1] = handPaths[1];
    set = setupInput();
    reportCaps();
    return set;
}

void xrHandProfileChanged(void)
{
    int h;
    for (h = 0; h < 2; h++)
    {
        XrInteractionProfileState st = {XR_TYPE_INTERACTION_PROFILE_STATE};
        char name[XR_MAX_PATH_LENGTH] = "none";
        uint32_t len = 0;
        if (!pxrGetCurrentInteractionProfile || !XR_OK(pxrGetCurrentInteractionProfile(session, handPath[h], &st)))
            continue;
        if (st.interactionProfile != XR_NULL_PATH)
            pxrPathToString(instance, st.interactionProfile, sizeof(name), &len, name);
        {
            const char *shortName = strncmp(name, "/interaction_profiles/", 22) ? name : name + 22;
            if (strcmp(profileName[h], shortName))
            {
                LOGI("interaction profile %s hand: %s (was %s)", h ? "right" : "left", shortName, profileName[h]);
                strncpy(profileName[h], shortName, sizeof(profileName[h]) - 1);
                profileTicks[h] = SDL_GetTicks();
            }
        }
    }
}

/*-----------------------------------------------------------------------------
    Data source interface (xrhandsrc.h)
-----------------------------------------------------------------------------*/
int htSourceAvailable(void) { return systemSupportsHands; }
const char *htSourceName(void) { return "openxr"; }
const char *htSourceProfile(int hand) { return profileName[hand ? 1 : 0]; }
int htSourceHasMicro(void) { return microBound; }
int htSourceMicroOffered(void) { return extensionsRead ? haveMicro : -1; }
unsigned htSourceProfileChangeTicks(int hand) { return profileTicks[hand ? 1 : 0]; }

int htSourceSimultaneousState(void)
{
    return simultaneousSupported ? simultaneousOn : -1;
}

int htSourceSimultaneous(int on)
{
    XrResult r;
    if (!simultaneousSupported) return -1;
    on = on != 0;
    if (on == simultaneousOn) return on;
    if (on)
    {
        XrSimultaneousHandsAndControllersTrackingResumeInfoMETA ri =
            {XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META};
        r = pxrResumeSimultaneous(session, &ri);
    }
    else
    {
        XrSimultaneousHandsAndControllersTrackingPauseInfoMETA pi =
            {XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_PAUSE_INFO_META};
        r = pxrPauseSimultaneous(session, &pi);
    }
    LOGI("simultaneous hands and controllers %s: %d", on ? "resume" : "pause", (int)r);
    if (XR_SUCCEEDED(r)) simultaneousOn = on;
    else
    {
        xrOk(r, on ? "xrResumeSimultaneousHandsAndControllersTrackingMETA" : "xrPauseSimultaneousHandsAndControllersTrackingMETA");
        simultaneousSupported = 0;      // don't retry every frame
    }
    return simultaneousOn;
}

const char *htSourceInfo(void)
{
    static char info[200];
    snprintf(info, sizeof(info), "source openxr: hand_tracking %d hand_interaction %d fb_aim %d microgestures %d (bound %d)"
             " simultaneous %d (on %d)",
             haveHandTracking, haveHandInteraction, haveAim, haveMicro, microBound, simultaneousSupported, simultaneousOn);
    return info;
}

int htSourceStart(void)
{
    int i;
    if (trackersTried) return trackersOk;
    trackersTried = 1;
    if (!systemSupportsHands) return 0;
    trackersOk = 1;
    for (i = 0; i < 2; i++)
    {
        XrHandTrackerCreateInfoEXT ci = {XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
        if (tracker[i]) continue;       // (from an attempt that failed for the other hand)
        ci.hand = i ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
        ci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        if (!XR_OK(pxrCreateHandTrackerEXT(session, &ci, &tracker[i]))) trackersOk = 0;
    }
    LOGI("hand trackers %s", trackersOk ? "created" : "FAILED");
    return trackersOk;
}

void htSourcePermission(int state)
{
    static int last = -1;
    XrCapsFacts facts = *xrCapsFacts();
    facts.handPermission = state > 0 ? XRCAP_YES : state == 0 ? XRCAP_NO : XRCAP_UNKNOWN;
    xrCapsSetFacts(&facts);
    if (state > 0 && last <= 0)
    {   // (also at the first call: it may have been granted after the setup asked the system)
        LOGI("hand tracking permission granted");
        if (haveHandTracking && !systemSupportsHands)
        {
            querySystem();
            reportCaps();
        }
        // Trackers made while it was denied may exist and never deliver anything: make them anew.
        if (trackersTried && (last == 0 || !trackersOk))
        {
            int i;
            for (i = 0; i < 2; i++)
            {
                if (tracker[i]) XR_OK(pxrDestroyHandTrackerEXT(tracker[i]));
                tracker[i] = XR_NULL_HANDLE;
            }
            trackersTried = trackersOk = 0;
            htSourceStart();
        }
        xrHandProfileChanged();
    }
    last = state;
}

static HtPose pose(XrPosef p)
{
    HtPose o;
    o.p.x = p.position.x; o.p.y = p.position.y; o.p.z = p.position.z;
    o.q.x = p.orientation.x; o.q.y = p.orientation.y; o.q.z = p.orientation.z; o.q.w = p.orientation.w;
    return o;
}

static float actionFloat(XrAction a, int hand, int *active)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    XrActionStateFloat st = {XR_TYPE_ACTION_STATE_FLOAT};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    if (!XR_SUCCEEDED(pxrGetActionStateFloat(session, &gi, &st)) || !st.isActive) return 0.0f;
    if (active) *active = 1;
    return st.currentState;
}

// Returns 1 if held; *pressed = a press since the last sync.
static int actionBool(XrAction a, int hand, int *pressed)
{
    XrActionStateGetInfo gi = {XR_TYPE_ACTION_STATE_GET_INFO};
    XrActionStateBoolean st = {XR_TYPE_ACTION_STATE_BOOLEAN};
    gi.action = a;
    gi.subactionPath = handPath[hand];
    if (pressed) *pressed = 0;
    if (!XR_SUCCEEDED(pxrGetActionStateBoolean(session, &gi, &st)) || !st.isActive) return 0;
    if (pressed) *pressed = st.changedSinceLastSync && st.currentState;
    return st.currentState != XR_FALSE;
}

static void readHand(int i, XrTime time, HtHand *h)
{
    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandTrackingAimStateFB aim = {XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
    XrHandJointLocationsEXT loc = {XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    XrHandJointsLocateInfoEXT li = {XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    int m, j;

    memset(h, 0, sizeof(*h));
    h->micro = -1;
    if (trackersOk)
    {
        li.baseSpace = localSpace;
        li.time = time;             // the frame's predicted display time, as for the controllers
        loc.jointCount = XR_HAND_JOINT_COUNT_EXT;
        loc.jointLocations = joints;
        if (haveAim) loc.next = &aim;
        if (XR_SUCCEEDED(pxrLocateHandJointsEXT(tracker[i], &li, &loc)) && loc.isActive)
        {
            XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            h->active = 1;
            h->nativeJointFlags = (unsigned)joints[XR_HAND_JOINT_PALM_EXT].locationFlags;
            h->tracked = (joints[XR_HAND_JOINT_PALM_EXT].locationFlags & need) == need;
            for (j = 0; j < XR_HAND_JOINT_COUNT_EXT; j++)
            {
                h->joint[j] = pose(joints[j].pose);
                h->radius[j] = joints[j].radius;
                if (j < 32 && (joints[j].locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT)) h->jointTracked |= 1u << j;
            }
        }
        if (haveAim)
        {
            h->nativeStatus = (unsigned)aim.status;
            h->aimPose = pose(aim.aimPose);
            if (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB) h->sys |= HT_SYS_INDEX_PINCH;
            if (aim.status & XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB) h->sys |= HT_SYS_MIDDLE_PINCH;
            if (aim.status & XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB) h->sys |= HT_SYS_MENU_PRESSED;
            if (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB) h->sys |= HT_SYS_SYSTEM_GESTURE;
            if (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) h->sys |= HT_SYS_AIM_VALID;
            h->pinch[0] = aim.pinchStrengthIndex;
            h->pinch[1] = aim.pinchStrengthMiddle;
            h->pinch[2] = aim.pinchStrengthRing;
            h->pinch[3] = aim.pinchStrengthLittle;
        }
    }
    if (handSet)
    {
        h->profPinch = actionFloat(pinchAction, i, &h->haveProfile);
        h->profGrasp = actionFloat(graspAction, i, &h->haveProfile);
        h->profAim = actionFloat(aimActivateAction, i, &h->haveProfile);
        h->ready[0] = actionBool(pinchReadyAction, i, NULL);
        h->ready[1] = actionBool(graspReadyAction, i, NULL);
        h->ready[2] = actionBool(aimReadyAction, i, NULL);
        if (aimPoseSpace[i])
        {
            XrSpaceLocation sl = {XR_TYPE_SPACE_LOCATION};
            XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            if (XR_SUCCEEDED(pxrLocateSpace(aimPoseSpace[i], localSpace, time, &sl)) && (sl.locationFlags & need) == need)
            {
                h->extAimValid = 1;
                h->extAimPose = pose(sl.pose);
            }
        }
        for (m = 0; microBound && m < HT_MICRO_COUNT; m++)
        {
            int pressed;
            actionBool(microAction[m], i, &pressed);
            if (pressed)
            {   // the path is true "for a very short duration" at the end of the motion (Meta):
                // changedSinceLastSync && true is its rising edge, seen once per sync
                h->micro = m;
                h->microMask |= 1u << m;
                LOGI("microgesture %s hand: %s", i ? "right" : "left", microName[m]);
            }
        }
    }
}

void xrHandUpdate(XrTime time)
{
    HtFrame f;
    int i;
    memset(&f, 0, sizeof(f));
    if (viewSpace)
    {
        XrSpaceLocation sl = {XR_TYPE_SPACE_LOCATION};
        XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (XR_SUCCEEDED(pxrLocateSpace(viewSpace, localSpace, time, &sl)) && (sl.locationFlags & need) == need)
        {
            f.head = pose(sl.pose);
            f.headValid = 1;
        }
    }
    for (i = 0; i < 2; i++) readHand(i, time, &f.hand[i]);
    if (xrHandTestMode()) htFrame(&f);      // the test (measures and shows only)
    xrHandsFrame(&f);                       // the game's hand input (ignores hands while the test runs)
}

#endif
