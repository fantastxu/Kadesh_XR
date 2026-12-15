/*=============================================================================
    XRHAND.C: hand tracking recognition test (step H0, Docs/hand-gesture-design.md
    section 10).

    Reads both hands each frame while debug.hw.handtest is on: joints
    (XR_EXT_hand_tracking), the system aim state with pinch strengths and flags
    (XR_FB_hand_tracking_aim), and the hand interaction profile's values and
    microgestures (XR_EXT_hand_interaction, XR_META_hand_tracking_microgestures)
    through an action set of its own, attached with the controller set. Derived
    features (finger curls, palm direction, hand position, shapes) are computed
    with simple thresholds; every raw value is logged as well, so the thresholds
    can be re-derived offline.

      debug.hw.handtest 0   off: the hand set isn't synced, no trackers, no cost
      debug.hw.handtest 1   live readout on the HUD + a compact HWHAND logcat line at 2 Hz
      debug.hw.handtest 2   guided test: prompted steps (3 s get ready, 10 s hold),
                            per-frame CSV and per-step summaries in <data>/handtest/
      debug.hw.handtest_next <any new value>: next step ("prev": back, "restart": first)

    Nothing here drives the game: the controller actions are bound only to the
    Touch profile, so with hands the game gets no input.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <android/log.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>

#include <SDL2/SDL.h>

#include "xrhand.h"

#define TAG "HWHAND"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*-----------------------------------------------------------------------------
    Entry points and handles
-----------------------------------------------------------------------------*/
#define HAND_FUNCS(X) \
    X(xrResultToString) X(xrGetSystemProperties) X(xrStringToPath) X(xrPathToString) \
    X(xrCreateActionSet) X(xrCreateAction) X(xrSuggestInteractionProfileBindings) \
    X(xrGetActionStateFloat) X(xrGetActionStateBoolean) X(xrGetCurrentInteractionProfile) \
    X(xrCreateReferenceSpace) X(xrLocateSpace)
#define HAND_DECLARE(name) static PFN_##name p##name;
HAND_FUNCS(HAND_DECLARE)
static PFN_xrCreateHandTrackerEXT pxrCreateHandTrackerEXT;
static PFN_xrLocateHandJointsEXT pxrLocateHandJointsEXT;

static XrInstance instance;
static XrSession session;
static XrSpace localSpace, viewSpace;
static XrPath handPath[2];

// Extensions enabled at instance creation.
static int haveHandTracking, haveHandInteraction, haveAim, haveMicro;
static int systemSupportsHands;

static XrActionSet handSet;
static XrAction pinchAction, graspAction, aimActivateAction;
static XrAction pinchReadyAction, graspReadyAction, aimReadyAction;
enum { MICRO_TAP, MICRO_SWIPE_LEFT, MICRO_SWIPE_RIGHT, MICRO_SWIPE_FORWARD, MICRO_SWIPE_BACK, MICRO_COUNT };
static const char *microName[MICRO_COUNT] = {"tap", "swipe_left", "swipe_right", "swipe_forward", "swipe_back"};
static const char *microPath[MICRO_COUNT] = {"tap_thumb_meta", "swipe_left_meta", "swipe_right_meta",
                                             "swipe_forward_meta", "swipe_backward_meta"};
static XrAction microAction[MICRO_COUNT];
static int microBound;              // the microgesture paths were accepted in the suggested bindings

static XrHandTrackerEXT tracker[2];
static int trackersTried, trackersOk;
static char profileName[2][128] = {"none", "none"};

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
    };
    int *flags[] = {&haveHandTracking, &haveHandInteraction, &haveAim, &haveMicro};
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
    XrActionSuggestedBinding b[2 * (6 + MICRO_COUNT)];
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
        if (withMicro)
        {
            for (m = 0; m < MICRO_COUNT; m++)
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

XrActionSet xrHandSetup(PFN_xrGetInstanceProcAddr gpa, XrInstance inst, XrSystemId systemId,
                        XrSession sess, XrSpace local, const XrPath handPaths[2])
{
    int m;
    instance = inst;
    session = sess;
    localSpace = local;
    handPath[0] = handPaths[0];
    handPath[1] = handPaths[1];

#define HAND_LOAD(name) \
    if (!XR_OK(gpa(instance, #name, (PFN_xrVoidFunction *)&p##name))) return XR_NULL_HANDLE;
    HAND_FUNCS(HAND_LOAD)
#undef HAND_LOAD

    if (haveHandTracking)
    {
        XrSystemHandTrackingPropertiesEXT ht = {XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
        XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES};
        sp.next = &ht;
        if (XR_OK(pxrGetSystemProperties(instance, systemId, &sp)))
            systemSupportsHands = ht.supportsHandTracking != XR_FALSE;
        LOGI("system %s, hand tracking %s", sp.systemName, systemSupportsHands ? "supported" : "not supported");
        if (systemSupportsHands &&
            (!XR_OK(gpa(instance, "xrCreateHandTrackerEXT", (PFN_xrVoidFunction *)&pxrCreateHandTrackerEXT)) ||
             !XR_OK(gpa(instance, "xrLocateHandJointsEXT", (PFN_xrVoidFunction *)&pxrLocateHandJointsEXT))))
        {
            systemSupportsHands = 0;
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
    for (m = 0; m < MICRO_COUNT; m++)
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
    LOGI("hand action set ready: hand_interaction_ext bindings%s", microBound ? " with microgestures" : "");
    return handSet;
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
            }
        }
    }
}

/*-----------------------------------------------------------------------------
    Per-hand state and derived features
-----------------------------------------------------------------------------*/
// Thresholds (first guesses; the H0 data re-derives them).
#define CURL_BENT          0.55f    // a finger counts as curled above this
#define CURL_STRAIGHT      0.30f    // ... as straight below this
#define FIST_OFF           0.40f    // fist ends when a finger opens below this
#define THUMB_STRAIGHT     0.35f    // thumbs up: thumb curl below this
#define THUMB_UP_DOT       0.60f    // thumbs up: thumb direction's world up component
#define THUMB_SIDE_M       0.020f   // thumb tip to the index's middle phalanx
#define THUMB_TUCK_M       0.035f   // pointing: thumb tip to the middle finger
#define PINCH_JOINT_ON_M   0.015f   // pinch from joints: thumb tip to fingertip
#define PINCH_JOINT_OFF_M  0.030f
#define PINCH_STRENGTH_ON  0.90f
#define PINCH_STRENGTH_OFF 0.50f
#define PALM_DIR_DOT       0.60f

enum { PALM_NONE, PALM_UP, PALM_DOWN, PALM_HEAD, PALM_SIDE };
static const char *palmName[] = {"-", "up", "down", "facing_head", "sideways"};

enum {
    SH_FIST, SH_THREE_CURL, SH_INDEX_CURL, SH_POINTING, SH_THUMBS_UP, SH_THUMB_SIDE,
    SH_PINCH_INDEX, SH_PINCH_MIDDLE, SH_PALM_UP, SH_PALM_DOWN, SH_PALM_HEAD, SH_COUNT
};
static const char *shapeName[SH_COUNT] = {
    "fist", "three_curl", "index_curl", "pointing", "thumbs_up", "thumb_side",
    "pinch_index", "pinch_middle", "palm_up", "palm_down", "palm_head",
};

// Raw values (summaries and CSV share this order).
enum {
    RV_PINCH_I, RV_PINCH_M, RV_PINCH_R, RV_PINCH_L, RV_EXT_PINCH, RV_EXT_GRASP, RV_EXT_AIM,
    RV_CURL_T, RV_CURL_I, RV_CURL_M, RV_CURL_R, RV_CURL_L,
    RV_TIP_TI, RV_TIP_TM, RV_THUMB_SIDE, RV_THUMB_TUCK,
    RV_PALM_NX, RV_PALM_NY, RV_PALM_NZ, RV_PALM_UP, RV_PALM_HEAD,
    RV_POS_RIGHT, RV_POS_UP, RV_POS_FWD, RV_COUNT
};
static const char *rawName[RV_COUNT] = {
    "pinch_i", "pinch_m", "pinch_r", "pinch_l", "ext_pinch", "ext_grasp", "ext_aim",
    "curl_t", "curl_i", "curl_m", "curl_r", "curl_l",
    "tip_ti_m", "tip_tm_m", "thumb_side_m", "thumb_tuck_m",
    "palm_nx", "palm_ny", "palm_nz", "palm_up_dot", "palm_head_dot",
    "pos_right_m", "pos_up_m", "pos_fwd_m",
};

// Counted events (edges), cumulative per hand.
enum {
    EV_PINCH_I_FLAG, EV_PINCH_I_EXT, EV_PINCH_I_STRENGTH, EV_PINCH_I_JOINT,
    EV_PINCH_M_FLAG, EV_PINCH_M_STRENGTH, EV_PINCH_M_JOINT, EV_FIST,
    EV_MICRO, EV_COUNT = EV_MICRO + MICRO_COUNT
};
static const char *eventName[EV_COUNT] = {
    "pinch_i_flag", "pinch_i_ext", "pinch_i_strength", "pinch_i_joint",
    "pinch_m_flag", "pinch_m_strength", "pinch_m_joint", "fist",
    "micro_tap", "micro_swipe_left", "micro_swipe_right", "micro_swipe_forward", "micro_swipe_back",
};

typedef struct
{
    int tracked;                        // joints active, palm pose valid
    int jointsActive;                   // XrHandJointLocationsEXT.isActive
    unsigned palmFlags;                 // the palm joint's locationFlags
    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandTrackingAimFlagsFB aimFlags;
    XrPosef aimPose;
    int extActive;                      // the hand interaction profile's values are active
    int ready[3];                       // pinch / grasp / aim activate ready_ext
    float raw[RV_COUNT];
    int palmDir;
    unsigned shapes;                    // bit per SH_*
    int edgeState[EV_MICRO];            // hysteresis state per counted edge
    unsigned events[EV_COUNT];          // cumulative counts
    int microThisFrame;                 // MICRO_* fired this frame, -1 none
    int lastMicro;
    Uint32 lastMicroTicks;
} Hand;
static Hand hands[2];
static XrPosef headPose;
static int headValid;
static XrVector3f headRight, headFwd;   // horizontal head frame (yaw only), LOCAL space

static XrVector3f v3(float x, float y, float z) { XrVector3f v = {x, y, z}; return v; }
static XrVector3f v3sub(XrVector3f a, XrVector3f b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static float v3dot(XrVector3f a, XrVector3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float v3len(XrVector3f a) { return sqrtf(v3dot(a, a)); }
static XrVector3f v3norm(XrVector3f a)
{
    float l = v3len(a);
    return l > 1e-6f ? v3(a.x / l, a.y / l, a.z / l) : v3(0.0f, 0.0f, 0.0f);
}
static XrVector3f rotate(XrQuaternionf q, XrVector3f v)
{   // v + 2w (u x v) + 2 u x (u x v)
    XrVector3f u = v3(q.x, q.y, q.z);
    XrVector3f t = v3(2.0f * (u.y * v.z - u.z * v.y), 2.0f * (u.z * v.x - u.x * v.z), 2.0f * (u.x * v.y - u.y * v.x));
    return v3(v.x + q.w * t.x + (u.y * t.z - u.z * t.y),
              v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
              v.z + q.w * t.z + (u.x * t.y - u.y * t.x));
}
static float angleBetween(XrVector3f a, XrVector3f b)
{
    float la = v3len(a), lb = v3len(b), c;
    if (la < 1e-6f || lb < 1e-6f) return 0.0f;
    c = v3dot(a, b) / (la * lb);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    return acosf(c);
}
static XrVector3f jointPos(const Hand *h, int j) { return h->joints[j].pose.position; }

// Point to segment distance.
static float segmentDistance(XrVector3f p, XrVector3f a, XrVector3f b)
{
    XrVector3f ab = v3sub(b, a), ap = v3sub(p, a);
    float t = v3dot(ab, ab) > 1e-9f ? v3dot(ap, ab) / v3dot(ab, ab) : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return v3len(v3sub(p, v3(a.x + ab.x * t, a.y + ab.y * t, a.z + ab.z * t)));
}

// Curl 0 (straight) .. 1 (fully curled): sum of the bends between consecutive bones, over the
// bend of a fully curled finger (~250 degrees for a finger, ~140 for the thumb).
static float fingerCurl(const Hand *h, int firstJoint, int bones, float fullDegrees)
{
    float sum = 0.0f, c;
    int i;
    for (i = 0; i + 1 < bones; i++)
    {
        XrVector3f a = v3sub(jointPos(h, firstJoint + i + 1), jointPos(h, firstJoint + i));
        XrVector3f b = v3sub(jointPos(h, firstJoint + i + 2), jointPos(h, firstJoint + i + 1));
        sum += angleBetween(a, b);
    }
    c = sum / (fullDegrees * (float)M_PI / 180.0f);
    return c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
}

// Edge counting with hysteresis: counts each off -> on transition.
static void edge(Hand *h, int ev, int on, int off)
{
    if (!h->edgeState[ev] && on)
    {
        h->edgeState[ev] = 1;
        h->events[ev]++;
    }
    else if (h->edgeState[ev] && off)
    {
        h->edgeState[ev] = 0;
    }
}

static void computeFeatures(Hand *h)
{
    float *r = h->raw;
    XrVector3f palm, n, toHead, rel, thumbTip, thumbDir;
    unsigned s = 0;
    int fist, threeCurl;

    r[RV_CURL_T] = fingerCurl(h, XR_HAND_JOINT_THUMB_METACARPAL_EXT, 3, 140.0f);
    r[RV_CURL_I] = fingerCurl(h, XR_HAND_JOINT_INDEX_METACARPAL_EXT, 4, 250.0f);
    r[RV_CURL_M] = fingerCurl(h, XR_HAND_JOINT_MIDDLE_METACARPAL_EXT, 4, 250.0f);
    r[RV_CURL_R] = fingerCurl(h, XR_HAND_JOINT_RING_METACARPAL_EXT, 4, 250.0f);
    r[RV_CURL_L] = fingerCurl(h, XR_HAND_JOINT_LITTLE_METACARPAL_EXT, 4, 250.0f);

    thumbTip = jointPos(h, XR_HAND_JOINT_THUMB_TIP_EXT);
    r[RV_TIP_TI] = v3len(v3sub(thumbTip, jointPos(h, XR_HAND_JOINT_INDEX_TIP_EXT)));
    r[RV_TIP_TM] = v3len(v3sub(thumbTip, jointPos(h, XR_HAND_JOINT_MIDDLE_TIP_EXT)));
    // the index's middle phalanx: intermediate joint to distal joint
    r[RV_THUMB_SIDE] = segmentDistance(thumbTip, jointPos(h, XR_HAND_JOINT_INDEX_INTERMEDIATE_EXT),
                                       jointPos(h, XR_HAND_JOINT_INDEX_DISTAL_EXT));
    r[RV_THUMB_TUCK] = segmentDistance(thumbTip, jointPos(h, XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT),
                                       jointPos(h, XR_HAND_JOINT_MIDDLE_DISTAL_EXT));

    // Palm: the joint's +Y points out of the back of the hand, so the palm faces -Y.
    palm = jointPos(h, XR_HAND_JOINT_PALM_EXT);
    n = rotate(h->joints[XR_HAND_JOINT_PALM_EXT].pose.orientation, v3(0.0f, -1.0f, 0.0f));
    toHead = headValid ? v3norm(v3sub(headPose.position, palm)) : v3(0.0f, 0.0f, 0.0f);
    rel = headValid ? v3sub(palm, headPose.position) : v3(0.0f, 0.0f, 0.0f);
    r[RV_PALM_NX] = v3dot(n, headRight);
    r[RV_PALM_NY] = n.y;
    r[RV_PALM_NZ] = v3dot(n, headFwd);
    r[RV_PALM_UP] = n.y;
    r[RV_PALM_HEAD] = v3dot(n, toHead);
    r[RV_POS_RIGHT] = v3dot(rel, headRight);
    r[RV_POS_UP] = rel.y;
    r[RV_POS_FWD] = v3dot(rel, headFwd);

    if (r[RV_PALM_UP] > PALM_DIR_DOT && r[RV_PALM_UP] >= r[RV_PALM_HEAD]) h->palmDir = PALM_UP;
    else if (r[RV_PALM_HEAD] > PALM_DIR_DOT) h->palmDir = PALM_HEAD;
    else if (r[RV_PALM_UP] < -PALM_DIR_DOT) h->palmDir = PALM_DOWN;
    else h->palmDir = PALM_SIDE;

    fist = r[RV_CURL_I] > CURL_BENT && r[RV_CURL_M] > CURL_BENT && r[RV_CURL_R] > CURL_BENT && r[RV_CURL_L] > CURL_BENT;
    threeCurl = r[RV_CURL_M] > CURL_BENT && r[RV_CURL_R] > CURL_BENT && r[RV_CURL_L] > CURL_BENT &&
                r[RV_CURL_I] < CURL_STRAIGHT;
    thumbDir = v3norm(v3sub(thumbTip, jointPos(h, XR_HAND_JOINT_THUMB_PROXIMAL_EXT)));
    if (fist) s |= 1u << SH_FIST;
    if (threeCurl) s |= 1u << SH_THREE_CURL;
    if (r[RV_CURL_I] > 0.45f && r[RV_CURL_M] < CURL_STRAIGHT && r[RV_CURL_R] < CURL_STRAIGHT && r[RV_CURL_L] < CURL_STRAIGHT)
        s |= 1u << SH_INDEX_CURL;
    if (threeCurl && r[RV_THUMB_TUCK] < THUMB_TUCK_M) s |= 1u << SH_POINTING;
    if (fist && r[RV_CURL_T] < THUMB_STRAIGHT && thumbDir.y > THUMB_UP_DOT) s |= 1u << SH_THUMBS_UP;
    if (r[RV_THUMB_SIDE] < THUMB_SIDE_M && r[RV_TIP_TI] > PINCH_JOINT_OFF_M) s |= 1u << SH_THUMB_SIDE;
    if (h->aimFlags & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB) s |= 1u << SH_PINCH_INDEX;
    if (h->aimFlags & XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB) s |= 1u << SH_PINCH_MIDDLE;
    if (h->palmDir == PALM_UP) s |= 1u << SH_PALM_UP;
    if (h->palmDir == PALM_DOWN) s |= 1u << SH_PALM_DOWN;
    if (h->palmDir == PALM_HEAD) s |= 1u << SH_PALM_HEAD;
    h->shapes = s;

    edge(h, EV_PINCH_I_FLAG, (h->aimFlags & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB) != 0,
         !(h->aimFlags & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB));
    edge(h, EV_PINCH_I_EXT, r[RV_EXT_PINCH] > PINCH_STRENGTH_ON, r[RV_EXT_PINCH] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_I_STRENGTH, r[RV_PINCH_I] > PINCH_STRENGTH_ON, r[RV_PINCH_I] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_I_JOINT, r[RV_TIP_TI] < PINCH_JOINT_ON_M, r[RV_TIP_TI] > PINCH_JOINT_OFF_M);
    edge(h, EV_PINCH_M_FLAG, (h->aimFlags & XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB) != 0,
         !(h->aimFlags & XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB));
    edge(h, EV_PINCH_M_STRENGTH, r[RV_PINCH_M] > PINCH_STRENGTH_ON, r[RV_PINCH_M] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_M_JOINT, r[RV_TIP_TM] < PINCH_JOINT_ON_M, r[RV_TIP_TM] > PINCH_JOINT_OFF_M);
    edge(h, EV_FIST, fist, r[RV_CURL_I] < FIST_OFF || r[RV_CURL_M] < FIST_OFF || r[RV_CURL_R] < FIST_OFF ||
                           r[RV_CURL_L] < FIST_OFF);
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

static void readHand(int i, XrTime time)
{
    Hand *h = &hands[i];
    XrHandTrackingAimStateFB aim = {XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
    XrHandJointLocationsEXT loc = {XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    XrHandJointsLocateInfoEXT li = {XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    int m;

    h->tracked = 0;
    h->aimFlags = 0;
    h->microThisFrame = -1;
    if (trackersOk)
    {
        li.baseSpace = localSpace;
        li.time = time;
        loc.jointCount = XR_HAND_JOINT_COUNT_EXT;
        loc.jointLocations = h->joints;
        if (haveAim) loc.next = &aim;
        h->jointsActive = 0;
        h->palmFlags = 0;
        if (XR_SUCCEEDED(pxrLocateHandJointsEXT(tracker[i], &li, &loc)) && loc.isActive)
        {
            XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            h->jointsActive = 1;
            h->palmFlags = (unsigned)h->joints[XR_HAND_JOINT_PALM_EXT].locationFlags;
            h->tracked = (h->joints[XR_HAND_JOINT_PALM_EXT].locationFlags & need) == need;
        }
        if (haveAim)
        {
            h->aimFlags = aim.status;
            h->aimPose = aim.aimPose;
            h->raw[RV_PINCH_I] = aim.pinchStrengthIndex;
            h->raw[RV_PINCH_M] = aim.pinchStrengthMiddle;
            h->raw[RV_PINCH_R] = aim.pinchStrengthRing;
            h->raw[RV_PINCH_L] = aim.pinchStrengthLittle;
        }
    }
    h->extActive = 0;
    if (handSet)
    {
        h->raw[RV_EXT_PINCH] = actionFloat(pinchAction, i, &h->extActive);
        h->raw[RV_EXT_GRASP] = actionFloat(graspAction, i, &h->extActive);
        h->raw[RV_EXT_AIM] = actionFloat(aimActivateAction, i, &h->extActive);
        h->ready[0] = actionBool(pinchReadyAction, i, NULL);
        h->ready[1] = actionBool(graspReadyAction, i, NULL);
        h->ready[2] = actionBool(aimReadyAction, i, NULL);
        for (m = 0; microBound && m < MICRO_COUNT; m++)
        {
            int pressed;
            actionBool(microAction[m], i, &pressed);
            if (pressed)
            {
                h->events[EV_MICRO + m]++;
                h->microThisFrame = m;
                h->lastMicro = m;
                h->lastMicroTicks = SDL_GetTicks();
                LOGI("microgesture %s hand: %s", i ? "right" : "left", microName[m]);
            }
        }
    }
    if (h->tracked) computeFeatures(h);
}

/*-----------------------------------------------------------------------------
    Switches
-----------------------------------------------------------------------------*/
static int mode;                        // debug.hw.handtest
static char nextValue[PROP_VALUE_MAX];  // last debug.hw.handtest_next seen
static int nextPending;                 // 1 next, -1 previous, 2 restart

static void startRun(void);
static void endRun(const char *why);

int xrHandTestMode(void) { return mode; }

int xrHandFrameStart(void)
{
    static unsigned frames;
    if (frames++ % 36 == 0)
    {   // re-read twice a second
        char value[PROP_VALUE_MAX] = "";
        int m = __system_property_get("debug.hw.handtest", value) > 0 ? atoi(value) : 0;
        if (m < 0 || m > 2) m = 0;
        value[0] = 0;
        __system_property_get("debug.hw.handtest_next", value);
        if (strcmp(value, nextValue))
        {
            if (mode == 2 && m == 2)
                nextPending = !strcmp(value, "prev") ? -1 : !strcmp(value, "restart") ? 2 : 1;
            strcpy(nextValue, value);
        }
        if (m != mode)
        {
            if (m && !systemSupportsHands)
            {
                LOGE("debug.hw.handtest %d: no hand tracking (extension or system support missing)", m);
                m = 0;
            }
            if (m && !trackersTried)
            {
                int i;
                trackersTried = 1;
                trackersOk = 1;
                for (i = 0; i < 2; i++)
                {
                    XrHandTrackerCreateInfoEXT ci = {XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
                    ci.hand = i ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
                    ci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
                    if (!XR_OK(pxrCreateHandTrackerEXT(session, &ci, &tracker[i]))) trackersOk = 0;
                }
                LOGI("hand trackers %s", trackersOk ? "created" : "FAILED");
            }
            if (mode == 2) endRun("switched off");
            LOGI("hand test mode %d -> %d", mode, m);
            mode = m;
            if (mode == 2) startRun();
        }
    }
    return mode != 0;
}

/*-----------------------------------------------------------------------------
    Guided test (mode 2)
-----------------------------------------------------------------------------*/
#define READY_MS 3000
#define HOLD_MS  10000

enum { HAND_L, HAND_R, HAND_BOTH };
enum { K_HOLD, K_COUNT, K_DRAG, K_MICRO };
typedef struct
{
    const char *id;
    int hand;
    int kind;
    int arg;                // K_COUNT: event index; K_DRAG: direction; K_MICRO: MICRO_*
    const char *prompt;
} Step;

enum { DRAG_UP, DRAG_DOWN, DRAG_LEFT, DRAG_RIGHT, DRAG_FORWARD, DRAG_BACK };
static const char *dragName[] = {"UP", "DOWN", "LEFT", "RIGHT", "FORWARD, away from you", "BACK, toward you"};

#define LR(id, kind, arg, prompt) \
    {id "_L", HAND_L, kind, arg, "LEFT hand: " prompt}, {id "_R", HAND_R, kind, arg, "RIGHT hand: " prompt}
static const Step steps[] = {
    {"relaxed", HAND_BOTH, K_HOLD, 0, "BOTH hands relaxed and loose in front of you, no gesture"},
    LR("index_pinch", K_HOLD, 0, "INDEX PINCH, thumb on index tip, hold it"),
    LR("middle_pinch", K_HOLD, 0, "MIDDLE PINCH, thumb on middle fingertip, hold it"),
    LR("fist", K_HOLD, 0, "FIST, hold it"),
    LR("fist_forward", K_HOLD, 0, "FIST with the wrist forward, hand away from the body"),
    LR("palm_up", K_HOLD, 0, "PALM UP, toward your face"),
    LR("palm_down", K_HOLD, 0, "PALM DOWN"),
    LR("three_curl", K_HOLD, 0, "curl MIDDLE, RING, LITTLE fingers, index straight"),
    LR("index_curl", K_HOLD, 0, "curl only the INDEX finger, others straight"),
    LR("thumb_side", K_HOLD, 0, "THUMB pressed on the SIDE of the index finger"),
    LR("pointing", K_HOLD, 0, "POINTING with the index finger"),
    LR("thumbs_up", K_HOLD, 0, "THUMBS UP"),
    LR("quick_index", K_COUNT, EV_PINCH_I_FLAG, "10 QUICK INDEX PINCHES"),
    LR("quick_middle", K_COUNT, EV_PINCH_M_FLAG, "10 QUICK MIDDLE PINCHES"),
    LR("fist_open", K_COUNT, EV_FIST, "make a FIST and OPEN it, 10 times"),
    {"drag_up", HAND_L, K_DRAG, DRAG_UP, "LEFT hand: make a FIST now; on HOLD drag it 5 cm UP and keep it there"},
    {"drag_down", HAND_L, K_DRAG, DRAG_DOWN, "LEFT hand: make a FIST now; on HOLD drag it 5 cm DOWN and keep it there"},
    {"drag_left", HAND_L, K_DRAG, DRAG_LEFT, "LEFT hand: make a FIST now; on HOLD drag it 5 cm LEFT and keep it there"},
    {"drag_right", HAND_L, K_DRAG, DRAG_RIGHT, "LEFT hand: make a FIST now; on HOLD drag it 5 cm RIGHT and keep it there"},
    {"drag_forward", HAND_L, K_DRAG, DRAG_FORWARD, "LEFT hand: make a FIST now; on HOLD drag it 5 cm FORWARD and keep it there"},
    {"drag_back", HAND_L, K_DRAG, DRAG_BACK, "LEFT hand: make a FIST now; on HOLD drag it 5 cm BACK toward you and keep it there"},
    LR("micro_tap", K_MICRO, MICRO_TAP, "microgesture: thumb TAP on the index side, 5 times"),
    LR("micro_swipe_left", K_MICRO, MICRO_SWIPE_LEFT, "microgesture: thumb SWIPE LEFT along the index, 5 times"),
    LR("micro_swipe_right", K_MICRO, MICRO_SWIPE_RIGHT, "microgesture: thumb SWIPE RIGHT along the index, 5 times"),
    LR("micro_swipe_forward", K_MICRO, MICRO_SWIPE_FORWARD, "microgesture: thumb SWIPE FORWARD along the index, 5 times"),
    LR("micro_swipe_back", K_MICRO, MICRO_SWIPE_BACK, "microgesture: thumb SWIPE BACK along the index, 5 times"),
};
#define STEP_COUNT ((int)(sizeof(steps) / sizeof(steps[0])))

enum { PH_READY, PH_HOLD, PH_DONE };
static int stepIndex, phase;
static Uint32 phaseStart, runStart;
static FILE *csv, *summary;
static char runName[64], runDir[512];

// Statistics over the hold phase of a step, per hand.
typedef struct
{
    unsigned frames, tracked;
    double sum[RV_COUNT], sumSq[RV_COUNT];
    float min[RV_COUNT], max[RV_COUNT];
    unsigned shapeFrames[SH_COUNT];
    unsigned eventsAtStart[EV_COUNT];
    int dragStartValid;
    float dragStart[3], dragLast[3], dragMax[3];
    float dragMaxLen;
} Stats;
static Stats stats[2];

static void statsReset(void)
{
    int i, v;
    memset(stats, 0, sizeof(stats));
    for (i = 0; i < 2; i++)
    {
        for (v = 0; v < RV_COUNT; v++)
        {
            stats[i].min[v] = 1e9f;
            stats[i].max[v] = -1e9f;
        }
        memcpy(stats[i].eventsAtStart, hands[i].events, sizeof(hands[i].events));
    }
}

static void statsAdd(void)
{
    int i, v;
    for (i = 0; i < 2; i++)
    {
        Stats *s = &stats[i];
        const Hand *h = &hands[i];
        s->frames++;
        if (!h->tracked) continue;
        s->tracked++;
        for (v = 0; v < RV_COUNT; v++)
        {
            float x = h->raw[v];
            s->sum[v] += x;
            s->sumSq[v] += (double)x * x;
            if (x < s->min[v]) s->min[v] = x;
            if (x > s->max[v]) s->max[v] = x;
        }
        for (v = 0; v < SH_COUNT; v++)
        {
            if (h->shapes & (1u << v)) s->shapeFrames[v]++;
        }
        {   // drag: the palm's offset from where it was when the hold began (head frame, metres)
            float p[3] = {h->raw[RV_POS_RIGHT], h->raw[RV_POS_UP], h->raw[RV_POS_FWD]};
            float len;
            if (!s->dragStartValid)
            {
                memcpy(s->dragStart, p, sizeof(p));
                s->dragStartValid = 1;
            }
            for (v = 0; v < 3; v++) s->dragLast[v] = p[v] - s->dragStart[v];
            len = sqrtf(s->dragLast[0] * s->dragLast[0] + s->dragLast[1] * s->dragLast[1] +
                        s->dragLast[2] * s->dragLast[2]);
            if (len > s->dragMaxLen)
            {
                s->dragMaxLen = len;
                memcpy(s->dragMax, s->dragLast, sizeof(s->dragMax));
            }
        }
    }
}

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...)
{   // a summary line: logcat and the summary file
    char line[3000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    LOGI("%s", line);
    if (summary) fprintf(summary, "%s\n", line);
}

static void stepSummary(const char *how)
{
    const Step *st = &steps[stepIndex];
    int i, v;
    out("=== step %d/%d %s (%s): %s", stepIndex + 1, STEP_COUNT, st->id, how, st->prompt);
    for (i = 0; i < 2; i++)
    {
        const Stats *s = &stats[i];
        const Hand *h = &hands[i];
        char buf[2800];
        size_t len = 0;
        int target = st->hand == HAND_BOTH || st->hand == i;
        out("%s hand%s: frames %u, tracking lost %.3f", i ? "right" : "left", target ? " (prompted)" : "",
            s->frames, s->frames ? 1.0 - (double)s->tracked / s->frames : 1.0);
        buf[0] = 0;
        for (v = 0; v < SH_COUNT && len < sizeof(buf); v++)
            len += (size_t)snprintf(buf + len, sizeof(buf) - len, " %s %.3f", shapeName[v],
                                    s->tracked ? (double)s->shapeFrames[v] / s->tracked : 0.0);
        out("  shapes fired:%s", buf);
        len = 0;
        buf[0] = 0;
        for (v = 0; v < EV_COUNT && len < sizeof(buf); v++)
            len += (size_t)snprintf(buf + len, sizeof(buf) - len, " %s %u", eventName[v],
                                    h->events[v] - s->eventsAtStart[v]);
        out("  events:%s", buf);
        len = 0;
        buf[0] = 0;
        for (v = 0; v < RV_COUNT && len < sizeof(buf); v++)
        {
            double mean = s->tracked ? s->sum[v] / s->tracked : 0.0;
            double var = s->tracked ? s->sumSq[v] / s->tracked - mean * mean : 0.0;
            len += (size_t)snprintf(buf + len, sizeof(buf) - len, " %s %.3f/%.3f/%.3f/%.3f", rawName[v], mean,
                                    var > 0.0 ? sqrt(var) : 0.0, s->tracked ? s->min[v] : 0.0f,
                                    s->tracked ? s->max[v] : 0.0f);
        }
        out("  raw mean/sd/min/max:%s", buf);
        if (st->kind == K_DRAG && target)
        {
            out("  drag %s: final right %.3f up %.3f fwd %.3f m, largest %.3f m at right %.3f up %.3f fwd %.3f",
                dragName[st->arg], s->dragLast[0], s->dragLast[1], s->dragLast[2], s->dragMaxLen,
                s->dragMax[0], s->dragMax[1], s->dragMax[2]);
        }
    }
    if (summary) fflush(summary);
    if (csv) fflush(csv);
}

static void setPhase(int p)
{
    phase = p;
    phaseStart = SDL_GetTicks();
    if (p == PH_HOLD) statsReset();
    if (p == PH_READY && stepIndex < STEP_COUNT)
        LOGI("step %d/%d %s: %s", stepIndex + 1, STEP_COUNT, steps[stepIndex].id, steps[stepIndex].prompt);
}

static void startRun(void)
{
    const char *data = getenv("HW_Data");
    time_t now = time(NULL);
    struct tm tmv;
    char file[640];
    int i, j;

    localtime_r(&now, &tmv);
    strftime(runName, sizeof(runName), "%Y%m%d-%H%M%S", &tmv);
    snprintf(runDir, sizeof(runDir), "%s/handtest", data ? data : ".");
    mkdir(runDir, 0775);
    snprintf(file, sizeof(file), "%s/%s.csv", runDir, runName);
    csv = fopen(file, "w");
    if (!csv) LOGE("can't write %s", file);
    snprintf(file, sizeof(file), "%s/%s-summary.txt", runDir, runName);
    summary = fopen(file, "w");
    if (!summary) LOGE("can't write %s", file);
    LOGI("guided hand test %s: %d steps, results in %s/%s*", runName, STEP_COUNT, runDir, runName);
    if (summary)
    {
        fprintf(summary, "Kadesh XR hand recognition test (H0) %s\n", runName);
        fprintf(summary, "extensions: hand_tracking %d hand_interaction %d fb_aim %d microgestures %d (bound %d)\n",
                haveHandTracking, haveHandInteraction, haveAim, haveMicro, microBound);
        fprintf(summary, "profiles at start: left %s, right %s\n", profileName[0], profileName[1]);
        fprintf(summary, "Per step, over the %d ms hold phase: tracking lost = fraction of frames without a\n"
                         "tracked palm; shapes fired = fraction of tracked frames; events = edges counted\n"
                         "during the hold; raw = mean/sd/min/max over tracked frames (metres, curls 0..1).\n",
                HOLD_MS);
        fflush(summary);
    }
    if (csv)
    {   // one row per hand per frame
        fprintf(csv, "# shapes bits:");
        for (i = 0; i < SH_COUNT; i++) fprintf(csv, " %d=%s", i, shapeName[i]);
        fprintf(csv, "; positions in LOCAL space (metres, -Z forward at app start, +Y up);"
                     " joints in XR_EXT_hand_tracking order\n");
        fprintf(csv, "t_ms,step,step_id,phase,hand,tracked,joints_active,palm_flags,aim_flags,ext_active,pinch_ready,grasp_ready,aim_ready");
        for (i = 0; i < RV_COUNT; i++) fprintf(csv, ",%s", rawName[i]);
        fprintf(csv, ",palm_dir,shapes,micro,head_px,head_py,head_pz,head_qx,head_qy,head_qz,head_qw,"
                     "aim_px,aim_py,aim_pz,aim_qx,aim_qy,aim_qz,aim_qw,palm_qx,palm_qy,palm_qz,palm_qw");
        for (j = 0; j < XR_HAND_JOINT_COUNT_EXT; j++) fprintf(csv, ",j%d_x,j%d_y,j%d_z,j%d_r", j, j, j, j);
        fprintf(csv, "\n");
    }
    runStart = SDL_GetTicks();
    stepIndex = 0;
    nextPending = 0;
    setPhase(PH_READY);
}

static void endRun(const char *why)
{
    if (phase == PH_HOLD && stepIndex < STEP_COUNT) stepSummary(why);
    LOGI("guided hand test %s ended: %s", runName, why);
    if (summary) { fprintf(summary, "run ended: %s\n", why); fclose(summary); }
    if (csv) fclose(csv);
    summary = csv = NULL;
    phase = PH_DONE;
}

static void csvRows(void)
{
    static const char *phaseName[] = {"ready", "hold", "done"};
    int i, v, j;
    if (!csv) return;
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        const XrPosef *hp = &headPose, *ap = &h->aimPose;
        const XrQuaternionf *pq = &h->joints[XR_HAND_JOINT_PALM_EXT].pose.orientation;
        fprintf(csv, "%u,%d,%s,%s,%s,%d,%d,%u,%u,%d,%d,%d,%d", SDL_GetTicks() - runStart, stepIndex + 1,
                stepIndex < STEP_COUNT ? steps[stepIndex].id : "done", phaseName[phase], i ? "R" : "L",
                h->tracked, h->jointsActive, h->palmFlags, (unsigned)h->aimFlags, h->extActive, h->ready[0], h->ready[1], h->ready[2]);
        for (v = 0; v < RV_COUNT; v++) fprintf(csv, ",%.4f", h->tracked || v < RV_CURL_T ? h->raw[v] : 0.0f);
        fprintf(csv, ",%s,%u,%s", h->tracked ? palmName[h->palmDir] : "-", h->tracked ? h->shapes : 0,
                h->microThisFrame >= 0 ? microName[h->microThisFrame] : "");
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", hp->position.x, hp->position.y, hp->position.z,
                hp->orientation.x, hp->orientation.y, hp->orientation.z, hp->orientation.w);
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", ap->position.x, ap->position.y, ap->position.z,
                ap->orientation.x, ap->orientation.y, ap->orientation.z, ap->orientation.w);
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f", pq->x, pq->y, pq->z, pq->w);
        for (j = 0; j < XR_HAND_JOINT_COUNT_EXT; j++)
        {
            const XrHandJointLocationEXT *jl = &h->joints[j];
            if (h->tracked)
                fprintf(csv, ",%.4f,%.4f,%.4f,%.4f", jl->pose.position.x, jl->pose.position.y, jl->pose.position.z,
                        jl->radius);
            else
                fprintf(csv, ",,,,");
        }
        fprintf(csv, "\n");
    }
}

static void guidedFrame(void)
{
    Uint32 now = SDL_GetTicks();
    if (phase == PH_DONE) return;
    if (nextPending)
    {   // steered: debug.hw.handtest_next
        int to = nextPending == 2 ? 0 : stepIndex + nextPending;
        nextPending = 0;
        if (phase == PH_HOLD) stepSummary("advanced early");
        else LOGI("step %d/%d %s skipped", stepIndex + 1, STEP_COUNT, steps[stepIndex].id);
        if (to < 0) to = 0;
        stepIndex = to;
        if (stepIndex >= STEP_COUNT)
        {
            endRun("all steps done");
            return;
        }
        setPhase(PH_READY);
    }
    if (phase == PH_HOLD) statsAdd();
    csvRows();
    if (phase == PH_READY && now - phaseStart >= READY_MS) setPhase(PH_HOLD);
    else if (phase == PH_HOLD && now - phaseStart >= HOLD_MS)
    {
        stepSummary("done");
        if (++stepIndex >= STEP_COUNT) endRun("all steps done");
        else setPhase(PH_READY);
    }
}

/*-----------------------------------------------------------------------------
    Per frame
-----------------------------------------------------------------------------*/
static void logLine(void);

void xrHandUpdate(XrTime time)
{
    int i;
    headValid = 0;
    if (viewSpace)
    {
        XrSpaceLocation sl = {XR_TYPE_SPACE_LOCATION};
        XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (XR_SUCCEEDED(pxrLocateSpace(viewSpace, localSpace, time, &sl)) && (sl.locationFlags & need) == need)
        {
            XrVector3f f;
            headPose = sl.pose;
            headValid = 1;
            f = rotate(headPose.orientation, v3(0.0f, 0.0f, -1.0f));
            f.y = 0.0f;
            headFwd = v3len(f) > 1e-3f ? v3norm(f) : v3(0.0f, 0.0f, -1.0f);
            headRight = v3(-headFwd.z, 0.0f, headFwd.x);     // forward x up
        }
    }
    for (i = 0; i < 2; i++) readHand(i, time);
    if (mode == 2) guidedFrame();

    {   // compact log line at ~2 Hz
        static Uint32 lastLog;
        Uint32 now = SDL_GetTicks();
        if (now - lastLog >= 500)
        {
            lastLog = now;
            logLine();
        }
    }
}

static int shapeList(const Hand *h, char *buf, size_t size)
{
    size_t len = 0;
    int v;
    buf[0] = 0;
    for (v = 0; v < SH_COUNT; v++)
    {
        if (v >= SH_PALM_UP) break;         // palm direction is shown on its own
        if (h->shapes & (1u << v))
            len += (size_t)snprintf(buf + len, size - len, "%s%s", len ? " " : "", shapeName[v]);
        if (len >= size) break;
    }
    if (!len) snprintf(buf, size, "none");
    return (int)len;
}

static void logLine(void)
{
    char line[2][400];
    int i;
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        const float *r = h->raw;
        char shapes[160];
        if (!h->tracked)
        {
            snprintf(line[i], sizeof(line[i]), "%s untracked (joints active %d palm 0x%x) flags 0x%x ext %d %.2f/%.2f/%.2f",
                     i ? "R" : "L", h->jointsActive, h->palmFlags, (unsigned)h->aimFlags, h->extActive, r[RV_EXT_PINCH], r[RV_EXT_GRASP], r[RV_EXT_AIM]);
            continue;
        }
        shapeList(h, shapes, sizeof(shapes));
        snprintf(line[i], sizeof(line[i]),
                 "%s flags 0x%x pinch %.2f/%.2f/%.2f/%.2f ext %.2f/%.2f/%.2f curl %.2f/%.2f/%.2f/%.2f/%.2f "
                 "tips %.3f/%.3f side %.3f palm %s up %.2f head %.2f pos r%.2f u%.2f f%.2f shapes %s",
                 i ? "R" : "L", (unsigned)h->aimFlags, r[RV_PINCH_I], r[RV_PINCH_M], r[RV_PINCH_R], r[RV_PINCH_L],
                 r[RV_EXT_PINCH], r[RV_EXT_GRASP], r[RV_EXT_AIM], r[RV_CURL_T], r[RV_CURL_I], r[RV_CURL_M],
                 r[RV_CURL_R], r[RV_CURL_L], r[RV_TIP_TI], r[RV_TIP_TM], r[RV_THUMB_SIDE], palmName[h->palmDir],
                 r[RV_PALM_UP], r[RV_PALM_HEAD], r[RV_POS_RIGHT], r[RV_POS_UP], r[RV_POS_FWD], shapes);
    }
    LOGI("%s | %s", line[0], line[1]);
}

/*-----------------------------------------------------------------------------
    Readout text (drawn by xrHandTestDraw in xrmenu.c)
-----------------------------------------------------------------------------*/
#define MAX_LINES 24
static char lines[MAX_LINES][160];
static int lineKind[MAX_LINES];
static int lineCount;

static void addLine(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void addLine(int kind, const char *fmt, ...)
{
    va_list ap;
    if (lineCount >= MAX_LINES) return;
    va_start(ap, fmt);
    vsnprintf(lines[lineCount], sizeof(lines[lineCount]), fmt, ap);
    va_end(ap);
    lineKind[lineCount++] = kind;
}

static void buildLines(void)
{
    int i;
    lineCount = 0;
    if (!mode) return;
    addLine(XRHAND_LINE_TITLE, "HAND TEST  mode %d  -  profiles: left %s, right %s", mode, profileName[0],
            profileName[1]);
    if (mode == 2)
    {
        if (phase == PH_DONE)
        {
            addLine(XRHAND_LINE_PROMPT, "TEST COMPLETE - thank you");
            addLine(XRHAND_LINE_DIM, "results: handtest/%s.csv and %s-summary.txt", runName, runName);
        }
        else
        {
            const Step *st = &steps[stepIndex];
            Uint32 el = SDL_GetTicks() - phaseStart;
            int left = (int)(((phase == PH_READY ? READY_MS : HOLD_MS) - (int)el + 999) / 1000);
            addLine(XRHAND_LINE_DIM, "step %d of %d: %s", stepIndex + 1, STEP_COUNT, st->id);
            addLine(XRHAND_LINE_PROMPT, "%s", st->prompt);
            addLine(phase == PH_READY ? XRHAND_LINE_WARN : XRHAND_LINE_PROMPT, "%s  %d",
                    phase == PH_READY ? "GET READY" : "HOLD", left < 0 ? 0 : left);
            if (phase == PH_HOLD && st->kind != K_HOLD && st->hand != HAND_BOTH)
            {
                const Hand *h = &hands[st->hand];
                const Stats *s = &stats[st->hand];
                if (st->kind == K_COUNT)
                    addLine(XRHAND_LINE_TEXT, "counted: %u", h->events[st->arg] - s->eventsAtStart[st->arg]);
                else if (st->kind == K_MICRO)
                    addLine(XRHAND_LINE_TEXT, "counted: %u", h->events[EV_MICRO + st->arg] - s->eventsAtStart[EV_MICRO + st->arg]);
                else
                    addLine(XRHAND_LINE_TEXT, "moved: right %.0f up %.0f forward %.0f cm", s->dragLast[0] * 100.0f,
                            s->dragLast[1] * 100.0f, s->dragLast[2] * 100.0f);
            }
        }
        addLine(XRHAND_LINE_DIM, " ");
    }
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        const float *r = h->raw;
        char shapes[160];
        const char *side = i ? "RIGHT" : "LEFT";
        if (!h->tracked)
        {
            addLine(XRHAND_LINE_WARN, "%s  not tracked", side);
            continue;
        }
        shapeList(h, shapes, sizeof(shapes));
        addLine(XRHAND_LINE_TITLE, "%s  %s%s%s%s", side, shapes,
                h->aimFlags & XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB ? "  MENU" : "",
                h->aimFlags & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB ? "  SYSTEM GESTURE" : "",
                h->aimFlags & XR_HAND_TRACKING_AIM_VALID_BIT_FB ? "" : "  aim invalid");
        addLine(XRHAND_LINE_TEXT, "  pinch strength  index %.2f  middle %.2f  ring %.2f  little %.2f",
                r[RV_PINCH_I], r[RV_PINCH_M], r[RV_PINCH_R], r[RV_PINCH_L]);
        addLine(XRHAND_LINE_TEXT, "  profile values  pinch %.2f  grasp %.2f  aim %.2f%s", r[RV_EXT_PINCH],
                r[RV_EXT_GRASP], r[RV_EXT_AIM], h->extActive ? "" : "  - inactive");
        addLine(XRHAND_LINE_TEXT, "  curl  thumb %.2f  index %.2f  middle %.2f  ring %.2f  little %.2f",
                r[RV_CURL_T], r[RV_CURL_I], r[RV_CURL_M], r[RV_CURL_R], r[RV_CURL_L]);
        addLine(XRHAND_LINE_TEXT, "  thumb to index tip %.1f cm  middle tip %.1f cm  index side %.1f cm",
                r[RV_TIP_TI] * 100.0f, r[RV_TIP_TM] * 100.0f, r[RV_THUMB_SIDE] * 100.0f);
        addLine(XRHAND_LINE_TEXT, "  palm %s  up %.2f  to head %.2f   hand fwd %.0f cm  up %.0f cm  right %.0f cm",
                palmName[h->palmDir], r[RV_PALM_UP], r[RV_PALM_HEAD], r[RV_POS_FWD] * 100.0f, r[RV_POS_UP] * 100.0f,
                r[RV_POS_RIGHT] * 100.0f);
        if (microBound)
        {
            if (h->lastMicroTicks)
                addLine(XRHAND_LINE_TEXT, "  last microgesture %s, %.1f s ago", microName[h->lastMicro],
                        (SDL_GetTicks() - h->lastMicroTicks) / 1000.0f);
            else
                addLine(XRHAND_LINE_DIM, "  no microgesture yet");
        }
    }
}

int xrHandTestLineCount(void)
{
    buildLines();
    return lineCount;
}

const char *xrHandTestLine(int i, int *kind)
{
    if (i < 0 || i >= lineCount) return "";
    if (kind) *kind = lineKind[i];
    return lines[i];
}

#endif
