/*=============================================================================
    XRHAND.C: hand tracking recognition test (step H0, Docs/hand-gesture-design.md
    section 10). Platform-neutral part: switches, derived features, the guided
    step runner, statistics, CSV and summary output, prompt cards and voice
    lines, the HUD readout text. The hand data comes from a data source
    (xrhandsrc.h; on Quest xrhand_openxr.c) as one HtFrame per frame.

      debug.hw.handtest 0   off: no trackers located, no cost
      debug.hw.handtest 1   live readout on the HUD + a compact HWHAND logcat line at 2 Hz
      debug.hw.handtest 2   guided round 1 (basic shapes held)
      debug.hw.handtest 3   guided round 2 (quick pinches, fist open/close, drags, microgestures)
      debug.hw.handtest_next next | prev | restart, optionally with a "#n" suffix
                            (every setprop counts, even with the same value: the
                            property's serial is watched)

    Guided step: the prompt card (image + voice line, from
    <data>/handtest/, made by scripts/handtest/gen-assets.py) waits until the
    maintainer presses the trigger (or A/X) of either controller, then 10 s to
    put the controller down and form the gesture, then 10 s recording, then the
    step's result for 3 s and the next card. B/Y goes back (on a card: to the
    previous step's card; later in a step: to that step's card, to redo it).
    While a guided round runs, the controllers steer only the test (xr.c).

    The step list is data: <data>/handtest/steps.txt (scripts/handtest/steps.txt),
    with a built-in copy as fallback.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <android/log.h>
#include <jni.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL2/SDL.h>

#include "xrhand.h"
#include "xrhandsrc.h"

#define TAG "HWHAND"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const char *microName[HT_MICRO_COUNT] = {"tap", "swipe_left", "swipe_right", "swipe_forward", "swipe_back"};

/*-----------------------------------------------------------------------------
    Vector helpers
-----------------------------------------------------------------------------*/
static HtVec3 v3(float x, float y, float z) { HtVec3 v = {x, y, z}; return v; }
static HtVec3 v3sub(HtVec3 a, HtVec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static float v3dot(HtVec3 a, HtVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float v3len(HtVec3 a) { return sqrtf(v3dot(a, a)); }
static HtVec3 v3norm(HtVec3 a)
{
    float l = v3len(a);
    return l > 1e-6f ? v3(a.x / l, a.y / l, a.z / l) : v3(0.0f, 0.0f, 0.0f);
}
static HtVec3 rotate(HtQuat q, HtVec3 v)
{   // v + 2w (u x v) + 2 u x (u x v)
    HtVec3 u = v3(q.x, q.y, q.z);
    HtVec3 t = v3(2.0f * (u.y * v.z - u.z * v.y), 2.0f * (u.z * v.x - u.x * v.z), 2.0f * (u.x * v.y - u.y * v.x));
    return v3(v.x + q.w * t.x + (u.y * t.z - u.z * t.y),
              v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
              v.z + q.w * t.z + (u.x * t.y - u.y * t.x));
}
static float angleBetween(HtVec3 a, HtVec3 b)
{
    float la = v3len(a), lb = v3len(b), c;
    if (la < 1e-6f || lb < 1e-6f) return 0.0f;
    c = v3dot(a, b) / (la * lb);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    return acosf(c);
}
// Point to segment distance.
static float segmentDistance(HtVec3 p, HtVec3 a, HtVec3 b)
{
    HtVec3 ab = v3sub(b, a), ap = v3sub(p, a);
    float t = v3dot(ab, ab) > 1e-9f ? v3dot(ap, ab) / v3dot(ab, ab) : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return v3len(v3sub(p, v3(a.x + ab.x * t, a.y + ab.y * t, a.z + ab.z * t)));
}

/*-----------------------------------------------------------------------------
    Per-hand state and derived features
-----------------------------------------------------------------------------*/
// Thresholds (first guesses; scripts/handtest/analyze.py re-derives them from the data).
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
    EV_MICRO, EV_COUNT = EV_MICRO + HT_MICRO_COUNT
};
static const char *eventName[EV_COUNT] = {
    "pinch_i_flag", "pinch_i_ext", "pinch_i_strength", "pinch_i_joint",
    "pinch_m_flag", "pinch_m_strength", "pinch_m_joint", "fist",
    "micro_tap", "micro_swipe_left", "micro_swipe_right", "micro_swipe_forward", "micro_swipe_back",
};

typedef struct
{
    HtHand src;                         // this frame, from the data source
    float raw[RV_COUNT];
    int palmDir;
    unsigned shapes;                    // bit per SH_*
    int edgeState[EV_MICRO];            // hysteresis state per counted edge
    unsigned events[EV_COUNT];          // cumulative counts
    int lastMicro;
    Uint32 lastMicroTicks;
} Hand;
static Hand hands[2];
static HtPose headPose;
static int headValid;
static HtVec3 headRight, headFwd;       // horizontal head frame (yaw only)

static HtVec3 jointPos(const Hand *h, int j) { return h->src.joint[j].p; }

// Curl 0 (straight) .. 1 (fully curled): sum of the bends between consecutive bones, over the
// bend of a fully curled finger (~250 degrees for a finger, ~140 for the thumb).
static float fingerCurl(const Hand *h, int firstJoint, int bones, float fullDegrees)
{
    float sum = 0.0f, c;
    int i;
    for (i = 0; i + 1 < bones; i++)
    {
        HtVec3 a = v3sub(jointPos(h, firstJoint + i + 1), jointPos(h, firstJoint + i));
        HtVec3 b = v3sub(jointPos(h, firstJoint + i + 2), jointPos(h, firstJoint + i + 1));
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
    HtVec3 palm, n, toHead, rel, thumbTip, thumbDir;
    unsigned s = 0;
    int fist, threeCurl;

    r[RV_CURL_T] = fingerCurl(h, HT_J_THUMB_METACARPAL, 3, 140.0f);
    r[RV_CURL_I] = fingerCurl(h, HT_J_INDEX_METACARPAL, 4, 250.0f);
    r[RV_CURL_M] = fingerCurl(h, HT_J_MIDDLE_METACARPAL, 4, 250.0f);
    r[RV_CURL_R] = fingerCurl(h, HT_J_RING_METACARPAL, 4, 250.0f);
    r[RV_CURL_L] = fingerCurl(h, HT_J_LITTLE_METACARPAL, 4, 250.0f);

    thumbTip = jointPos(h, HT_J_THUMB_TIP);
    r[RV_TIP_TI] = v3len(v3sub(thumbTip, jointPos(h, HT_J_INDEX_TIP)));
    r[RV_TIP_TM] = v3len(v3sub(thumbTip, jointPos(h, HT_J_MIDDLE_TIP)));
    // the index's middle phalanx: intermediate joint to distal joint
    r[RV_THUMB_SIDE] = segmentDistance(thumbTip, jointPos(h, HT_J_INDEX_INTERMEDIATE), jointPos(h, HT_J_INDEX_DISTAL));
    r[RV_THUMB_TUCK] = segmentDistance(thumbTip, jointPos(h, HT_J_MIDDLE_PROXIMAL), jointPos(h, HT_J_MIDDLE_DISTAL));

    // Palm: the joint's +Y points out of the back of the hand, so the palm faces -Y.
    palm = jointPos(h, HT_J_PALM);
    n = rotate(h->src.joint[HT_J_PALM].q, v3(0.0f, -1.0f, 0.0f));
    toHead = headValid ? v3norm(v3sub(headPose.p, palm)) : v3(0.0f, 0.0f, 0.0f);
    rel = headValid ? v3sub(palm, headPose.p) : v3(0.0f, 0.0f, 0.0f);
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
    thumbDir = v3norm(v3sub(thumbTip, jointPos(h, HT_J_THUMB_PROXIMAL)));
    if (fist) s |= 1u << SH_FIST;
    if (threeCurl) s |= 1u << SH_THREE_CURL;
    if (r[RV_CURL_I] > 0.45f && r[RV_CURL_M] < CURL_STRAIGHT && r[RV_CURL_R] < CURL_STRAIGHT && r[RV_CURL_L] < CURL_STRAIGHT)
        s |= 1u << SH_INDEX_CURL;
    if (threeCurl && r[RV_THUMB_TUCK] < THUMB_TUCK_M) s |= 1u << SH_POINTING;
    if (fist && r[RV_CURL_T] < THUMB_STRAIGHT && thumbDir.y > THUMB_UP_DOT) s |= 1u << SH_THUMBS_UP;
    if (r[RV_THUMB_SIDE] < THUMB_SIDE_M && r[RV_TIP_TI] > PINCH_JOINT_OFF_M) s |= 1u << SH_THUMB_SIDE;
    if (h->src.sys & HT_SYS_INDEX_PINCH) s |= 1u << SH_PINCH_INDEX;
    if (h->src.sys & HT_SYS_MIDDLE_PINCH) s |= 1u << SH_PINCH_MIDDLE;
    if (h->palmDir == PALM_UP) s |= 1u << SH_PALM_UP;
    if (h->palmDir == PALM_DOWN) s |= 1u << SH_PALM_DOWN;
    if (h->palmDir == PALM_HEAD) s |= 1u << SH_PALM_HEAD;
    h->shapes = s;

    edge(h, EV_PINCH_I_FLAG, (h->src.sys & HT_SYS_INDEX_PINCH) != 0, !(h->src.sys & HT_SYS_INDEX_PINCH));
    edge(h, EV_PINCH_I_EXT, r[RV_EXT_PINCH] > PINCH_STRENGTH_ON, r[RV_EXT_PINCH] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_I_STRENGTH, r[RV_PINCH_I] > PINCH_STRENGTH_ON, r[RV_PINCH_I] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_I_JOINT, r[RV_TIP_TI] < PINCH_JOINT_ON_M, r[RV_TIP_TI] > PINCH_JOINT_OFF_M);
    edge(h, EV_PINCH_M_FLAG, (h->src.sys & HT_SYS_MIDDLE_PINCH) != 0, !(h->src.sys & HT_SYS_MIDDLE_PINCH));
    edge(h, EV_PINCH_M_STRENGTH, r[RV_PINCH_M] > PINCH_STRENGTH_ON, r[RV_PINCH_M] < PINCH_STRENGTH_OFF);
    edge(h, EV_PINCH_M_JOINT, r[RV_TIP_TM] < PINCH_JOINT_ON_M, r[RV_TIP_TM] > PINCH_JOINT_OFF_M);
    edge(h, EV_FIST, fist, r[RV_CURL_I] < FIST_OFF || r[RV_CURL_M] < FIST_OFF || r[RV_CURL_R] < FIST_OFF ||
                           r[RV_CURL_L] < FIST_OFF);
}

/*-----------------------------------------------------------------------------
    Steps (data: <data>/handtest/steps.txt, else the built-in copy below)
-----------------------------------------------------------------------------*/
enum { HAND_L, HAND_R, HAND_BOTH };
enum { K_HOLD, K_COUNT, K_DRAG, K_MICRO };
enum { DRAG_UP, DRAG_DOWN, DRAG_LEFT, DRAG_RIGHT, DRAG_FORWARD, DRAG_BACK, DRAG_COUNT };
static const char *dragName[DRAG_COUNT] = {"up", "down", "left", "right", "forward", "back"};

typedef struct
{
    char id[40];
    int round;
    int hand;               // HAND_*
    int kind;               // K_*
    int arg;                // K_COUNT: EV_*; K_DRAG: DRAG_*; K_MICRO: HT_MICRO_*
    int expect;             // SH_* the step should show, -1 none
    char prompt[200];       // card text / voice line
} Step;

#define MAX_STEPS 96
static Step allSteps[MAX_STEPS];
static int allStepCount;
static char stepsSource[64] = "built-in";

// The built-in copy of scripts/handtest/steps.txt (keep the two in step). Same format.
static const char *builtinSteps[] = {
    "relaxed|1|B|hold|-|relaxed|Both hands: relax them in front of you, no gesture.",
    "index_pinch_L|1|L|hold|pinch_index|index_pinch|Left hand: index pinch. Thumb tip on the index fingertip, hold it.",
    "index_pinch_R|1|R|hold|pinch_index|index_pinch|Right hand: index pinch. Thumb tip on the index fingertip, hold it.",
    "middle_pinch_L|1|L|hold|pinch_middle|middle_pinch|Left hand: middle pinch. Thumb tip on the middle fingertip, hold it.",
    "middle_pinch_R|1|R|hold|pinch_middle|middle_pinch|Right hand: middle pinch. Thumb tip on the middle fingertip, hold it.",
    "fist_L|1|L|hold|fist|fist|Left hand: make a fist and hold it.",
    "fist_R|1|R|hold|fist|fist|Right hand: make a fist and hold it.",
    "fist_forward_L|1|L|hold|fist|fist_forward|Left hand: make a fist and reach forward, away from your body.",
    "fist_forward_R|1|R|hold|fist|fist_forward|Right hand: make a fist and reach forward, away from your body.",
    "palm_up_L|1|L|hold|palm_up|palm_up|Left hand: open hand, palm up.",
    "palm_up_R|1|R|hold|palm_up|palm_up|Right hand: open hand, palm up.",
    "palm_down_L|1|L|hold|palm_down|palm_down|Left hand: open hand, palm down.",
    "palm_down_R|1|R|hold|palm_down|palm_down|Right hand: open hand, palm down.",
    "palm_head_L|1|L|hold|palm_head|palm_head|Left hand: open hand, palm facing your face. Don't pinch.",
    "palm_head_R|1|R|hold|palm_head|palm_head|Right hand: open hand, palm facing your face. Don't pinch.",
    "three_curl_L|1|L|hold|three_curl|three_curl|Left hand: curl the middle, ring and little fingers, keep the index straight.",
    "three_curl_R|1|R|hold|three_curl|three_curl|Right hand: curl the middle, ring and little fingers, keep the index straight.",
    "index_curl_L|1|L|hold|index_curl|index_curl|Left hand: curl only the index finger, keep the others straight.",
    "index_curl_R|1|R|hold|index_curl|index_curl|Right hand: curl only the index finger, keep the others straight.",
    "pointing_L|1|L|hold|pointing|pointing|Left hand: point forward with the index finger, other fingers curled, thumb on the middle finger.",
    "pointing_R|1|R|hold|pointing|pointing|Right hand: point forward with the index finger, other fingers curled, thumb on the middle finger.",
    "thumbs_up_L|1|L|hold|thumbs_up|thumbs_up|Left hand: make a fist with the thumb up.",
    "thumbs_up_R|1|R|hold|thumbs_up|thumbs_up|Right hand: make a fist with the thumb up.",
    "thumb_side_L|1|L|hold|thumb_side|thumb_side|Left hand: fingers slightly bent, thumb pressed on the side of the index finger.",
    "thumb_side_R|1|R|hold|thumb_side|thumb_side|Right hand: fingers slightly bent, thumb pressed on the side of the index finger.",
    "quick_index_L|2|L|count:pinch_i_flag|-|quick_index|Left hand: quick index pinch and release, 10 times.",
    "quick_index_R|2|R|count:pinch_i_flag|-|quick_index|Right hand: quick index pinch and release, 10 times.",
    "quick_middle_L|2|L|count:pinch_m_flag|-|quick_middle|Left hand: quick middle pinch and release, 10 times.",
    "quick_middle_R|2|R|count:pinch_m_flag|-|quick_middle|Right hand: quick middle pinch and release, 10 times.",
    "fist_open_L|2|L|count:fist|-|fist_open|Left hand: make a fist and open it, 10 times.",
    "fist_open_R|2|R|count:fist|-|fist_open|Right hand: make a fist and open it, 10 times.",
    "drag_up|2|L|drag:up|fist|drag_up|Left hand: make a fist. When recording starts, move it 5 cm up and stop.",
    "drag_down|2|L|drag:down|fist|drag_down|Left hand: make a fist. When recording starts, move it 5 cm down and stop.",
    "drag_left|2|L|drag:left|fist|drag_left|Left hand: make a fist. When recording starts, move it 5 cm left and stop.",
    "drag_right|2|L|drag:right|fist|drag_right|Left hand: make a fist. When recording starts, move it 5 cm right and stop.",
    "drag_forward|2|L|drag:forward|fist|drag_forward|Left hand: make a fist. When recording starts, push it 5 cm forward and stop.",
    "drag_back|2|L|drag:back|fist|drag_back|Left hand: make a fist. When recording starts, pull it 5 cm back toward you and stop.",
    "micro_tap_L|2|L|micro:tap|-|micro_tap|Left hand microgesture: fingers slightly bent, lift the thumb and tap the middle of the index finger, 5 times.",
    "micro_tap_R|2|R|micro:tap|-|micro_tap|Right hand microgesture: fingers slightly bent, lift the thumb and tap the middle of the index finger, 5 times.",
    "micro_swipe_left_L|2|L|micro:swipe_left|-|micro_swipe_left|Left hand microgesture: slide the thumb left along the index finger, toward its base, 5 times.",
    "micro_swipe_left_R|2|R|micro:swipe_left|-|micro_swipe_left|Right hand microgesture: slide the thumb left along the index finger, toward its tip, 5 times.",
    "micro_swipe_right_L|2|L|micro:swipe_right|-|micro_swipe_right|Left hand microgesture: slide the thumb right along the index finger, toward its tip, 5 times.",
    "micro_swipe_right_R|2|R|micro:swipe_right|-|micro_swipe_right|Right hand microgesture: slide the thumb right along the index finger, toward its base, 5 times.",
    "micro_swipe_forward_L|2|L|micro:swipe_forward|-|micro_swipe_forward|Left hand microgesture: push the thumb forward over the index finger, away from you, 5 times.",
    "micro_swipe_forward_R|2|R|micro:swipe_forward|-|micro_swipe_forward|Right hand microgesture: push the thumb forward over the index finger, away from you, 5 times.",
    "micro_swipe_back_L|2|L|micro:swipe_back|-|micro_swipe_back|Left hand microgesture: pull the thumb back over the index finger, toward you, 5 times.",
    "micro_swipe_back_R|2|R|micro:swipe_back|-|micro_swipe_back|Right hand microgesture: pull the thumb back over the index finger, toward you, 5 times.",
};

static int nameIndex(const char *name, const char *const *names, int n)
{
    int i;
    for (i = 0; i < n; i++)
    {
        if (!strcmp(name, names[i])) return i;
    }
    return -1;
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

// One line: id | round | hand (L/R/B) | kind | expect | diagram | prompt (extra fields are ignored).
// kind: hold, count:<event>, drag:<direction>, micro:<microgesture>. Returns 1 if valid.
static int parseStep(const char *text, Step *st, int lineNo)
{
    char buf[1024], *f[8], *p, *colon;
    int n = 0;
    strncpy(buf, text, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    p = trim(buf);
    if (!*p || *p == '#') return 0;
    while (n < 8)
    {
        char *bar = strchr(p, '|');
        if (bar) *bar = 0;
        f[n++] = trim(p);
        if (!bar) break;
        p = bar + 1;
    }
    if (n < 7)
    {
        LOGE("steps line %d: %d fields, need at least 7: %s", lineNo, n, text);
        return 0;
    }
    memset(st, 0, sizeof(*st));
    strncpy(st->id, f[0], sizeof(st->id) - 1);
    st->round = atoi(f[1]);
    st->hand = f[2][0] == 'L' ? HAND_L : f[2][0] == 'R' ? HAND_R : HAND_BOTH;
    colon = strchr(f[3], ':');
    if (colon) *colon++ = 0;
    st->kind = !strcmp(f[3], "hold") ? K_HOLD : !strcmp(f[3], "count") ? K_COUNT :
               !strcmp(f[3], "drag") ? K_DRAG : !strcmp(f[3], "micro") ? K_MICRO : -1;
    st->arg = 0;
    if (st->kind == K_COUNT) st->arg = colon ? nameIndex(colon, eventName, EV_COUNT) : -1;
    else if (st->kind == K_DRAG) st->arg = colon ? nameIndex(colon, dragName, DRAG_COUNT) : -1;
    else if (st->kind == K_MICRO) st->arg = colon ? nameIndex(colon, microName, HT_MICRO_COUNT) : -1;
    st->expect = strcmp(f[4], "-") ? nameIndex(f[4], shapeName, SH_COUNT) : -1;
    strncpy(st->prompt, f[6], sizeof(st->prompt) - 1);
    if (!st->id[0] || st->round <= 0 || st->kind < 0 || st->arg < 0 || (strcmp(f[4], "-") && st->expect < 0))
    {
        LOGE("steps line %d: invalid (id, round, kind or expected shape): %s", lineNo, text);
        return 0;
    }
    return 1;
}

static const char *dataDir(void)
{
    const char *d = getenv("HW_Data");
    return d ? d : ".";
}

static void loadSteps(void)
{
    char file[512], line[1024];
    FILE *fp;
    int lineNo = 0;
    allStepCount = 0;
    snprintf(file, sizeof(file), "%s/handtest/steps.txt", dataDir());
    fp = fopen(file, "r");
    if (fp)
    {
        while (fgets(line, sizeof(line), fp) && allStepCount < MAX_STEPS)
        {
            if (parseStep(line, &allSteps[allStepCount], ++lineNo)) allStepCount++;
        }
        fclose(fp);
        snprintf(stepsSource, sizeof(stepsSource), "handtest/steps.txt");
    }
    if (!allStepCount)
    {
        int i;
        if (fp) LOGE("%s has no valid steps, using the built-in list", file);
        for (i = 0; i < (int)(sizeof(builtinSteps) / sizeof(builtinSteps[0])) && allStepCount < MAX_STEPS; i++)
        {
            if (parseStep(builtinSteps[i], &allSteps[allStepCount], i + 1)) allStepCount++;
        }
        snprintf(stepsSource, sizeof(stepsSource), "built-in");
    }
    LOGI("steps: %d from %s", allStepCount, stepsSource);
}

/*-----------------------------------------------------------------------------
    Voice lines: <data>/handtest/audio/<name>.m4a, played by the activity's
    MediaPlayer (HomeworldActivity.playHandtestAudio), beside the game's audio.
-----------------------------------------------------------------------------*/
static void playVoice(const char *name)
{
    char file[512];
    struct stat sb;
    JNIEnv *env;
    jobject activity;
    jclass cls;
    jmethodID mid;
    jstring js;

    snprintf(file, sizeof(file), "%s/handtest/audio/%s.m4a", dataDir(), name);
    if (stat(file, &sb) != 0)
    {
        LOGI("voice %s: no file (scripts/handtest/push-assets.sh)", name);
        return;
    }
    env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    activity = (jobject)SDL_AndroidGetActivity();
    if (!env || !activity) return;
    cls = (*env)->GetObjectClass(env, activity);
    mid = cls ? (*env)->GetStaticMethodID(env, cls, "playHandtestAudio", "(Ljava/lang/String;)V") : NULL;
    if (mid)
    {
        js = (*env)->NewStringUTF(env, file);
        (*env)->CallStaticVoidMethod(env, cls, mid, js);
        (*env)->DeleteLocalRef(env, js);
        LOGI("voice %s", name);
    }
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
        LOGE("voice %s: playback failed", name);
    }
    if (cls) (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
}

/*-----------------------------------------------------------------------------
    Switches
-----------------------------------------------------------------------------*/
static int mode;                        // debug.hw.handtest
static unsigned nextSerial;             // debug.hw.handtest_next: last serial seen
static char nextValue[PROP_VALUE_MAX];  // ... and value (where there's no serial)
static int nextSeen;

enum { ACT_NONE, ACT_NEXT, ACT_BACK, ACT_RESTART };
static int pendingAction, pendingFromController;

static void startRun(void);
static void endRun(const char *why);

int xrHandTestMode(void) { return mode; }

typedef struct { char value[PROP_VALUE_MAX]; unsigned serial; } PropRead;
static void propCallback(void *cookie, const char *name, const char *value, uint32_t serial)
{
    PropRead *r = (PropRead *)cookie;
    (void)name;
    strncpy(r->value, value, sizeof(r->value) - 1);
    r->serial = serial;
}

// Returns 1 if the property exists. The serial changes with every setprop, even to the same value.
static int readProp(const char *name, PropRead *r)
{
    const prop_info *pi = __system_property_find(name);
    memset(r, 0, sizeof(*r));
    if (!pi) return 0;
    __system_property_read_callback(pi, propCallback, r);
    return 1;
}

static void steer(int action, int fromController)
{
    pendingAction = action;
    pendingFromController = fromController;
}

int xrHandFrameStart(void)
{
    static unsigned frames;
    if (frames++ % 36 == 0)
    {   // re-read twice a second
        PropRead r;
        int m = readProp("debug.hw.handtest", &r) ? atoi(r.value) : 0;
        if (m < 0 || m > 3) m = 0;
        if (readProp("debug.hw.handtest_next", &r))
        {
            if (nextSeen && (r.serial != nextSerial || strcmp(r.value, nextValue)) && mode >= 2 && m == mode)
            {
                char *hash = strchr(r.value, '#');      // "prev#3": the suffix only makes it new
                char v[PROP_VALUE_MAX];
                strcpy(v, r.value);
                if (hash) v[hash - r.value] = 0;
                LOGI("debug.hw.handtest_next = %s", r.value);
                steer(!strcmp(v, "prev") || !strcmp(v, "back") ? ACT_BACK :
                      !strcmp(v, "restart") ? ACT_RESTART : ACT_NEXT, 0);
            }
            nextSeen = 1;
            nextSerial = r.serial;
            strcpy(nextValue, r.value);
        }
        if (m != mode)
        {
            if (m && !htSourceAvailable())
            {
                LOGE("debug.hw.handtest %d: no hand tracking (extension or system support missing)", m);
                m = 0;
            }
            if (m && !htSourceStart())
            {
                LOGE("debug.hw.handtest %d: hand trackers failed", m);
                m = 0;
            }
            if (mode >= 2) endRun("switched off");
            LOGI("hand test mode %d -> %d", mode, m);
            mode = m;
            if (mode >= 2) startRun();
        }
    }
    return mode != 0;
}

/*-----------------------------------------------------------------------------
    Guided rounds (modes 2 and 3)
-----------------------------------------------------------------------------*/
#define PREP_MS   10000
#define REC_MS    10000
#define RESULT_MS 3000

enum { PH_CARD, PH_PREP, PH_REC, PH_RESULT, PH_DONE, PH_CLOSED };
static const char *phaseName[] = {"card", "prep", "rec", "result", "done", "closed"};
static const Step *runSteps[MAX_STEPS];
static int runStepCount, runRound;
static int attempts[MAX_STEPS];
static int stepIndex, phase = PH_CLOSED;
static Uint32 phaseStart, runStart;
static FILE *csv, *summary;
static char runName[64], runDir[512];
static char resultLine[3][160];
static int resultCount;

// Statistics over the recording phase of a step, per hand.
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

static const Step *curStep(void) { return stepIndex < runStepCount ? runSteps[stepIndex] : NULL; }
static int prompted(const Step *st, int hand) { return st && (st->hand == HAND_BOTH || st->hand == hand); }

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
        if (!h->src.tracked) continue;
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
        {   // drag: the palm's offset from where it was when recording began (head frame, metres)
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

static unsigned stepCount(const Step *st, int hand)
{   // the step's counted events so far in this recording
    int ev = st->kind == K_COUNT ? st->arg : st->kind == K_MICRO ? EV_MICRO + st->arg : -1;
    return ev < 0 ? 0 : hands[hand].events[ev] - stats[hand].eventsAtStart[ev];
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
    const Step *st = curStep();
    int i, v;
    if (!st) return;
    out("=== step %d/%d %s attempt %d (%s): %s", stepIndex + 1, runStepCount, st->id, attempts[stepIndex], how,
        st->prompt);
    resultCount = 0;
    for (i = 0; i < 2; i++)
    {
        const Stats *s = &stats[i];
        const Hand *h = &hands[i];
        char buf[2800];
        size_t len = 0;
        int target = prompted(st, i);
        double trackedFrac = s->frames ? (double)s->tracked / s->frames : 0.0;
        out("%s hand%s: frames %u, tracking lost %.3f", i ? "right" : "left", target ? " (prompted)" : "",
            s->frames, 1.0 - trackedFrac);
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
        if (target && resultCount < 3)
        {   // the short result shown on the HUD
            char *r = resultLine[resultCount++];
            int n = snprintf(r, sizeof(resultLine[0]), "%s: tracked %.0f%%", i ? "RIGHT" : "LEFT", trackedFrac * 100.0);
            if (n < 0 || n >= (int)sizeof(resultLine[0])) continue;
            if (st->expect >= 0)
                snprintf(r + n, sizeof(resultLine[0]) - n, ", %s in %.0f%% of tracked frames", shapeName[st->expect],
                         s->tracked ? 100.0 * s->shapeFrames[st->expect] / s->tracked : 0.0);
            else if (st->kind == K_COUNT || st->kind == K_MICRO)
                snprintf(r + n, sizeof(resultLine[0]) - n, ", counted %u", stepCount(st, i));
            if (st->kind == K_DRAG)
                snprintf(r + strlen(r), sizeof(resultLine[0]) - strlen(r), ", moved right %.0f up %.0f fwd %.0f cm",
                         s->dragLast[0] * 100.0f, s->dragLast[1] * 100.0f, s->dragLast[2] * 100.0f);
        }
    }
    if (summary) fflush(summary);
    if (csv) fflush(csv);
}

static void setPhase(int p)
{
    const Step *st = curStep();
    phase = p;
    phaseStart = SDL_GetTicks();
    switch (p)
    {
    case PH_CARD:
        LOGI("step %d/%d %s: card, waiting for the trigger: %s", stepIndex + 1, runStepCount, st->id, st->prompt);
        playVoice(st->id);
        break;
    case PH_PREP:
        attempts[stepIndex]++;
        LOGI("step %d/%d %s attempt %d: prepare %d s", stepIndex + 1, runStepCount, st->id, attempts[stepIndex],
             PREP_MS / 1000);
        playVoice("_prep");
        break;
    case PH_REC:
        statsReset();
        LOGI("step %d/%d %s: recording %d s", stepIndex + 1, runStepCount, st->id, REC_MS / 1000);
        playVoice("_rec");
        break;
    case PH_RESULT:
        playVoice("_stop");
        break;
    case PH_DONE:
        out("round %d complete (%d steps)", runRound, runStepCount);
        if (summary) fflush(summary);
        if (csv) fflush(csv);
        playVoice("_done");
        break;
    default:
        break;
    }
}

static void goCard(int index)
{
    if (index < 0) index = 0;
    if (index >= runStepCount) index = runStepCount - 1;
    stepIndex = index;
    resultCount = 0;
    setPhase(PH_CARD);
}

static void startRun(void)
{
    time_t now = time(NULL);
    struct tm tmv;
    char file[640];
    int i, j;

    loadSteps();
    runRound = mode - 1;
    runStepCount = 0;
    for (i = 0; i < allStepCount; i++)
    {
        if (allSteps[i].round == runRound) runSteps[runStepCount++] = &allSteps[i];
    }
    memset(attempts, 0, sizeof(attempts));
    if (!runStepCount)
    {
        LOGE("round %d: no steps (%s)", runRound, stepsSource);
        phase = PH_CLOSED;
        return;
    }

    localtime_r(&now, &tmv);
    strftime(runName, sizeof(runName), "%Y%m%d-%H%M%S", &tmv);
    snprintf(runName + strlen(runName), sizeof(runName) - strlen(runName), "-r%d", runRound);
    // Readable and deletable over adb: the directories may have been made by adb's shell user
    // (push-assets.sh), so give everything explicit modes instead of the umask's.
    snprintf(runDir, sizeof(runDir), "%s/handtest", dataDir());
    mkdir(runDir, 0777);
    snprintf(runDir, sizeof(runDir), "%s/handtest/runs", dataDir());
    mkdir(runDir, 0777);
    chmod(runDir, 0777);
    snprintf(file, sizeof(file), "%s/%s.csv", runDir, runName);
    csv = fopen(file, "w");
    if (!csv) LOGE("can't write %s", file);
    else chmod(file, 0666);
    snprintf(file, sizeof(file), "%s/%s-summary.txt", runDir, runName);
    summary = fopen(file, "w");
    if (!summary) LOGE("can't write %s", file);
    else chmod(file, 0666);
    LOGI("guided hand test %s: round %d, %d steps from %s, results in %s/%s*", runName, runRound, runStepCount,
         stepsSource, runDir, runName);
    if (summary)
    {
        fprintf(summary, "Kadesh XR hand recognition test (H0) %s, round %d, %d steps from %s\n", runName, runRound,
                runStepCount, stepsSource);
        fprintf(summary, "%s\n", htSourceInfo());
        fprintf(summary, "profiles at start: left %s, right %s\n", htSourceProfile(0), htSourceProfile(1));
        fprintf(summary, "Per step attempt, over the %d ms recording: tracking lost = fraction of frames without a\n"
                         "tracked palm; shapes fired = fraction of tracked frames; events = edges counted\n"
                         "during the recording; raw = mean/sd/min/max over tracked frames (metres, curls 0..1).\n",
                REC_MS);
        fflush(summary);
    }
    if (csv)
    {   // one row per hand per frame, in the prepare, recording and result phases
        fprintf(csv, "# shapes bits:");
        for (i = 0; i < SH_COUNT; i++) fprintf(csv, " %d=%s", i, shapeName[i]);
        fprintf(csv, "; sys bits: 1=index_pinch 2=middle_pinch 4=menu 8=system_gesture 16=aim_valid;"
                     " source %s; positions in its world space (metres, +Y up);"
                     " joints in XR_EXT_hand_tracking order\n", htSourceName());
        fprintf(csv, "t_ms,round,step,step_id,attempt,phase,hand,prompted,tracked,active,native_joint_flags,"
                     "native_status,sys,ext_active,pinch_ready,grasp_ready,aim_ready");
        for (i = 0; i < RV_COUNT; i++) fprintf(csv, ",%s", rawName[i]);
        fprintf(csv, ",palm_dir,shapes,micro,head_px,head_py,head_pz,head_qx,head_qy,head_qz,head_qw,"
                     "aim_px,aim_py,aim_pz,aim_qx,aim_qy,aim_qz,aim_qw,palm_qx,palm_qy,palm_qz,palm_qw");
        for (j = 0; j < HT_JOINT_COUNT; j++) fprintf(csv, ",j%d_x,j%d_y,j%d_z,j%d_r", j, j, j, j);
        fprintf(csv, "\n");
    }
    runStart = SDL_GetTicks();
    pendingAction = ACT_NONE;
    goCard(0);
}

static void endRun(const char *why)
{
    if (phase == PH_REC) stepSummary(why);
    if (phase != PH_CLOSED) LOGI("guided hand test %s ended: %s", runName, why);
    if (summary) { fprintf(summary, "run ended: %s\n", why); fclose(summary); }
    if (csv) fclose(csv);
    summary = csv = NULL;
    phase = PH_CLOSED;
}

static void csvRows(void)
{
    const Step *st = curStep();
    int i, v, j;
    if (!csv || !st) return;
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        const HtHand *s = &h->src;
        const HtPose *hp = &headPose, *ap = &s->aimPose;
        const HtQuat *pq = &s->joint[HT_J_PALM].q;
        fprintf(csv, "%u,%d,%d,%s,%d,%s,%s,%d,%d,%d,%u,%u,%u,%d,%d,%d,%d", SDL_GetTicks() - runStart, runRound,
                stepIndex + 1, st->id, attempts[stepIndex], phaseName[phase], i ? "R" : "L", prompted(st, i),
                s->tracked, s->active, s->nativeJointFlags, s->nativeStatus, s->sys, s->haveProfile, s->ready[0],
                s->ready[1], s->ready[2]);
        for (v = 0; v < RV_COUNT; v++) fprintf(csv, ",%.4f", s->tracked || v < RV_CURL_T ? h->raw[v] : 0.0f);
        fprintf(csv, ",%s,%u,%s", s->tracked ? palmName[h->palmDir] : "-", s->tracked ? h->shapes : 0,
                s->micro >= 0 ? microName[s->micro] : "");
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", hp->p.x, hp->p.y, hp->p.z, hp->q.x, hp->q.y, hp->q.z, hp->q.w);
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", ap->p.x, ap->p.y, ap->p.z, ap->q.x, ap->q.y, ap->q.z, ap->q.w);
        fprintf(csv, ",%.4f,%.4f,%.4f,%.4f", pq->x, pq->y, pq->z, pq->w);
        for (j = 0; j < HT_JOINT_COUNT; j++)
        {
            if (s->tracked)
                fprintf(csv, ",%.4f,%.4f,%.4f,%.4f", s->joint[j].p.x, s->joint[j].p.y, s->joint[j].p.z, s->radius[j]);
            else
                fprintf(csv, ",,,,");
        }
        fprintf(csv, "\n");
    }
}

// Steering. From the controllers only on a card, the result and the end screen (a trigger
// brushed while putting the controller down must not cut a step short); B/Y always.
static void applyAction(int action, int fromController)
{
    const char *by = fromController ? "controller" : "setprop";
    if (phase == PH_CLOSED) return;
    if (action == ACT_RESTART)
    {
        LOGI("steer (%s): restart", by);
        if (phase == PH_REC) stepSummary("restarted");
        goCard(0);
        return;
    }
    if (action == ACT_BACK)
    {
        LOGI("steer (%s): back in %s of step %d", by, phaseName[phase], stepIndex + 1);
        if (phase == PH_CARD) goCard(stepIndex - 1);
        else if (phase == PH_DONE) goCard(runStepCount - 1);
        else
        {
            if (phase == PH_REC) stepSummary("aborted for a redo");
            goCard(stepIndex);      // redo this step
        }
        return;
    }
    if (action != ACT_NEXT) return;
    if (fromController && (phase == PH_PREP || phase == PH_REC))
    {
        LOGI("steer (controller): next ignored while %s", phaseName[phase]);
        return;
    }
    LOGI("steer (%s): next in %s of step %d", by, phaseName[phase], stepIndex + 1);
    switch (phase)
    {
    case PH_CARD:   setPhase(PH_PREP); break;
    case PH_PREP:   setPhase(PH_REC); break;
    case PH_REC:    stepSummary("ended early"); setPhase(PH_RESULT); break;
    case PH_RESULT:
        if (stepIndex + 1 >= runStepCount) setPhase(PH_DONE);
        else goCard(stepIndex + 1);
        break;
    case PH_DONE:   endRun("closed at the end"); break;
    }
}

int xrHandTestTakesControllers(void)
{
    return mode >= 2 && phase != PH_CLOSED;
}

void xrHandTestControl(int next, int back)
{
    if (back) steer(ACT_BACK, 1);
    else if (next) steer(ACT_NEXT, 1);
}

static void guidedFrame(void)
{
    Uint32 now;
    if (pendingAction)
    {
        int a = pendingAction;
        pendingAction = ACT_NONE;
        applyAction(a, pendingFromController);
    }
    now = SDL_GetTicks();       // (after a phase change: phaseStart must not be in the future)
    if (phase == PH_CLOSED) return;
    if (phase == PH_REC) statsAdd();
    if (phase == PH_PREP || phase == PH_REC || phase == PH_RESULT) csvRows();
    if (phase == PH_PREP && now - phaseStart >= PREP_MS) setPhase(PH_REC);
    else if (phase == PH_REC && now - phaseStart >= REC_MS)
    {
        stepSummary("done");
        setPhase(PH_RESULT);
    }
    else if (phase == PH_RESULT && now - phaseStart >= RESULT_MS)
    {
        if (stepIndex + 1 >= runStepCount) setPhase(PH_DONE);
        else goCard(stepIndex + 1);
    }
}

/*-----------------------------------------------------------------------------
    Per frame (called by the data source)
-----------------------------------------------------------------------------*/
static void logLine(void);

void htFrame(const HtFrame *f)
{
    int i;
    headValid = f->headValid;
    if (headValid)
    {
        HtVec3 fw;
        headPose = f->head;
        fw = rotate(headPose.q, v3(0.0f, 0.0f, -1.0f));
        fw.y = 0.0f;
        headFwd = v3len(fw) > 1e-3f ? v3norm(fw) : v3(0.0f, 0.0f, -1.0f);
        headRight = v3(-headFwd.z, 0.0f, headFwd.x);     // forward x up
    }
    for (i = 0; i < 2; i++)
    {
        Hand *h = &hands[i];
        const HtHand *s = &f->hand[i];
        h->src = *s;
        h->raw[RV_PINCH_I] = s->pinch[0];
        h->raw[RV_PINCH_M] = s->pinch[1];
        h->raw[RV_PINCH_R] = s->pinch[2];
        h->raw[RV_PINCH_L] = s->pinch[3];
        h->raw[RV_EXT_PINCH] = s->profPinch;
        h->raw[RV_EXT_GRASP] = s->profGrasp;
        h->raw[RV_EXT_AIM] = s->profAim;
        if (s->micro >= 0)
        {
            h->events[EV_MICRO + s->micro]++;
            h->lastMicro = s->micro;
            h->lastMicroTicks = SDL_GetTicks();
        }
        if (s->tracked) computeFeatures(h);
    }
    if (mode >= 2) guidedFrame();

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
        if (!h->src.tracked)
        {
            snprintf(line[i], sizeof(line[i]), "%s untracked (active %d palm 0x%x) status 0x%x ext %d %.2f/%.2f/%.2f",
                     i ? "R" : "L", h->src.active, h->src.nativeJointFlags, h->src.nativeStatus, h->src.haveProfile,
                     r[RV_EXT_PINCH], r[RV_EXT_GRASP], r[RV_EXT_AIM]);
            continue;
        }
        shapeList(h, shapes, sizeof(shapes));
        snprintf(line[i], sizeof(line[i]),
                 "%s status 0x%x pinch %.2f/%.2f/%.2f/%.2f ext %.2f/%.2f/%.2f curl %.2f/%.2f/%.2f/%.2f/%.2f "
                 "tips %.3f/%.3f side %.3f palm %s up %.2f head %.2f pos r%.2f u%.2f f%.2f shapes %s",
                 i ? "R" : "L", h->src.nativeStatus, r[RV_PINCH_I], r[RV_PINCH_M], r[RV_PINCH_R], r[RV_PINCH_L],
                 r[RV_EXT_PINCH], r[RV_EXT_GRASP], r[RV_EXT_AIM], r[RV_CURL_T], r[RV_CURL_I], r[RV_CURL_M],
                 r[RV_CURL_R], r[RV_CURL_L], r[RV_TIP_TI], r[RV_TIP_TM], r[RV_THUMB_SIDE], palmName[h->palmDir],
                 r[RV_PALM_UP], r[RV_PALM_HEAD], r[RV_POS_RIGHT], r[RV_POS_UP], r[RV_POS_FWD], shapes);
    }
    LOGI("%s | %s", line[0], line[1]);
}

/*-----------------------------------------------------------------------------
    Readout (drawn by xrHandTestDraw in xrmenu.c)
-----------------------------------------------------------------------------*/
#define MAX_LINES 24
static char lines[MAX_LINES][200];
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

static int secondsLeft(int total)
{
    int left = (int)((total - (int)(SDL_GetTicks() - phaseStart) + 999) / 1000);
    return left < 0 ? 0 : left;
}

// One compact line per hand: what is recognized right now.
static void liveLines(void)
{
    int i;
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        char shapes[160];
        if (!h->src.tracked)
        {
            addLine(XRHAND_LINE_WARN, "%s  not tracked", i ? "RIGHT" : "LEFT");
            continue;
        }
        shapeList(h, shapes, sizeof(shapes));
        addLine(XRHAND_LINE_TEXT, "%s  tracked   %s   palm %s   pinch index %.2f  middle %.2f", i ? "RIGHT" : "LEFT",
                shapes, palmName[h->palmDir], h->raw[RV_PINCH_I], h->raw[RV_PINCH_M]);
    }
}

static void guidedLines(void)
{
    const Step *st = curStep();
    if (phase == PH_CLOSED || !st)
    {
        addLine(XRHAND_LINE_WARN, "HAND TEST round %d: %s", runRound,
                runStepCount ? "closed (debug.hw.handtest 0, then 2 or 3 for a new run)" : "no steps for this round");
        return;
    }
    addLine(XRHAND_LINE_DIM, "HAND TEST round %d   step %d of %d: %s%s", runRound, stepIndex + 1, runStepCount, st->id,
            attempts[stepIndex] > (phase == PH_CARD ? 0 : 1) ? "   (redo)" : "");
    if (!xrHandTestCardPath() || phase == PH_DONE) addLine(XRHAND_LINE_PROMPT, "%s", st->prompt);
    switch (phase)
    {
    case PH_CARD:
        addLine(XRHAND_LINE_BIG, "Press the TRIGGER (or A / X) to start");
        addLine(XRHAND_LINE_DIM, "B / Y: back one step");
        break;
    case PH_PREP:
        addLine(XRHAND_LINE_BIG, "Put the controller down, get ready   %d", secondsLeft(PREP_MS));
        break;
    case PH_REC:
        addLine(XRHAND_LINE_BIG, "RECORDING   %d", secondsLeft(REC_MS));
        if (st->kind == K_COUNT || st->kind == K_MICRO)
        {
            if (st->hand != HAND_BOTH) addLine(XRHAND_LINE_PROMPT, "counted: %u", stepCount(st, st->hand));
        }
        else if (st->kind == K_DRAG && st->hand != HAND_BOTH)
        {
            const Stats *s = &stats[st->hand];
            addLine(XRHAND_LINE_PROMPT, "moved: right %.0f  up %.0f  forward %.0f cm", s->dragLast[0] * 100.0f,
                    s->dragLast[1] * 100.0f, s->dragLast[2] * 100.0f);
        }
        break;
    case PH_RESULT:
    {
        int i;
        addLine(XRHAND_LINE_BIG, "Step done   next card in %d", secondsLeft(RESULT_MS));
        for (i = 0; i < resultCount; i++) addLine(XRHAND_LINE_PROMPT, "%s", resultLine[i]);
        addLine(XRHAND_LINE_DIM, "B / Y: redo this step    trigger: next now");
        break;
    }
    case PH_DONE:
        addLine(XRHAND_LINE_BIG, "ROUND %d COMPLETE - thank you", runRound);
        addLine(XRHAND_LINE_DIM, "results: handtest/runs/%s.csv and -summary.txt", runName);
        addLine(XRHAND_LINE_DIM, "trigger: close the test    B / Y: redo the last step");
        break;
    }
    if (phase != PH_DONE) liveLines();
}

static void readoutLines(void)
{
    int i;
    addLine(XRHAND_LINE_TITLE, "HAND TEST  mode %d  -  profiles: left %s, right %s", mode, htSourceProfile(0),
            htSourceProfile(1));
    for (i = 0; i < 2; i++)
    {
        const Hand *h = &hands[i];
        const float *r = h->raw;
        char shapes[160];
        const char *side = i ? "RIGHT" : "LEFT";
        if (!h->src.tracked)
        {
            addLine(XRHAND_LINE_WARN, "%s  not tracked", side);
            continue;
        }
        shapeList(h, shapes, sizeof(shapes));
        addLine(XRHAND_LINE_TITLE, "%s  %s%s%s%s", side, shapes,
                h->src.sys & HT_SYS_MENU_PRESSED ? "  MENU" : "",
                h->src.sys & HT_SYS_SYSTEM_GESTURE ? "  SYSTEM GESTURE" : "",
                h->src.sys & HT_SYS_AIM_VALID ? "" : "  aim invalid");
        addLine(XRHAND_LINE_TEXT, "  pinch strength  index %.2f  middle %.2f  ring %.2f  little %.2f",
                r[RV_PINCH_I], r[RV_PINCH_M], r[RV_PINCH_R], r[RV_PINCH_L]);
        addLine(XRHAND_LINE_TEXT, "  profile values  pinch %.2f  grasp %.2f  aim %.2f%s", r[RV_EXT_PINCH],
                r[RV_EXT_GRASP], r[RV_EXT_AIM], h->src.haveProfile ? "" : "  - inactive");
        addLine(XRHAND_LINE_TEXT, "  curl  thumb %.2f  index %.2f  middle %.2f  ring %.2f  little %.2f",
                r[RV_CURL_T], r[RV_CURL_I], r[RV_CURL_M], r[RV_CURL_R], r[RV_CURL_L]);
        addLine(XRHAND_LINE_TEXT, "  thumb to index tip %.1f cm  middle tip %.1f cm  index side %.1f cm",
                r[RV_TIP_TI] * 100.0f, r[RV_TIP_TM] * 100.0f, r[RV_THUMB_SIDE] * 100.0f);
        addLine(XRHAND_LINE_TEXT, "  palm %s  up %.2f  to head %.2f   hand fwd %.0f cm  up %.0f cm  right %.0f cm",
                palmName[h->palmDir], r[RV_PALM_UP], r[RV_PALM_HEAD], r[RV_POS_FWD] * 100.0f, r[RV_POS_UP] * 100.0f,
                r[RV_POS_RIGHT] * 100.0f);
        if (htSourceHasMicro())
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
    lineCount = 0;
    if (mode == 1) readoutLines();
    else if (mode >= 2) guidedLines();
    return lineCount;
}

const char *xrHandTestLine(int i, int *kind)
{
    if (i < 0 || i >= lineCount) return "";
    if (kind) *kind = lineKind[i];
    return lines[i];
}

int xrHandTestBar(float *remaining)
{
    int total = phase == PH_PREP ? PREP_MS : phase == PH_REC ? REC_MS : phase == PH_RESULT ? RESULT_MS : 0;
    float r;
    if (mode < 2 || !total) return XRHAND_BAR_NONE;
    r = 1.0f - (float)(SDL_GetTicks() - phaseStart) / (float)total;
    *remaining = r < 0.0f ? 0.0f : r > 1.0f ? 1.0f : r;
    return phase == PH_PREP ? XRHAND_BAR_PREP : phase == PH_REC ? XRHAND_BAR_REC : XRHAND_BAR_RESULT;
}

const char *xrHandTestCardPath(void)
{   // <data>/handtest/cards/<step id>.png (scripts/handtest/gen-assets.py), checked once per step
    static char path[512];
    static const Step *checked;
    static int exists;
    const Step *st = curStep();
    if (mode < 2 || phase == PH_CLOSED || phase == PH_DONE || !st) return NULL;
    if (st != checked)
    {
        struct stat sb;
        checked = st;
        snprintf(path, sizeof(path), "%s/handtest/cards/%s.png", dataDir(), st->id);
        exists = stat(path, &sb) == 0;
        if (!exists) LOGI("card %s: no file (scripts/handtest/push-assets.sh)", path);
    }
    return exists ? path : NULL;
}

#endif
