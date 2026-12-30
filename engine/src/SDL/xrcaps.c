/*=============================================================================
    xrcaps.c: device capabilities: facts, policy, debug override. See xrcaps.h.
    Compiles alone (scripts/test-xrcaps.sh).
=============================================================================*/

#include "xrcaps.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#define VIEW_MARGIN_DEG 1.5f            // kept free at each edge of the view
#define VIEW_MIN_DEG    5.0f            // ... but never less than this from the centre
#define UI_ASPECT       (4.0f / 3.0f)   // the window's (1280 x 960)
#define DEG_TO_RAD      0.017453293f
#define OVERRIDE_FRAMES 36              // re-read the property twice a second
#define OVERRIDE_MAX    128

static XrCapsFacts reported;            // as the platform reports them
static XrCapsFacts effective;           // with the override
static XrCapsPolicy policy;
static char override[OVERRIDE_MAX];
static int version;                     // 0: not set up yet

/*-----------------------------------------------------------------------------
    Facts -> policy
-----------------------------------------------------------------------------*/
void xrCapsFactsInit(XrCapsFacts *facts)
{
    memset(facts, 0, sizeof(*facts));
    facts->handJoints = XRCAP_UNKNOWN;
    facts->handPermission = XRCAP_UNKNOWN;
    facts->microgestures = XRCAP_UNKNOWN;
    facts->systemMenuGesture = XRCAP_UNKNOWN;
    facts->trackedControllers = XRCAP_UNKNOWN;
    facts->controllerHardware = XRCAP_UNKNOWN;
}

// A view edge's tangent, less the margin kept free there.
static float insideEdge(float edgeTan)
{
    float a = atanf(edgeTan) / DEG_TO_RAD - VIEW_MARGIN_DEG;
    return tanf((a < VIEW_MIN_DEG ? VIEW_MIN_DEG : a) * DEG_TO_RAD);
}

// The HUD's vertical angle: the standard one, or as much as the view shows. The HUD is centred
// ahead, so the narrower side counts; its left and right edge each need only one eye.
static float uiFov(const XrCapsFacts *f)
{
    float t = tanf(XRCAPS_UI_FOV_DEG * 0.5f * DEG_TO_RAD);
    const float across[2] = {-f->fovTan[0][0], f->fovTan[1][1]};
    int fits = 1, eye, i;
    for (eye = 0; eye < 2; eye++)
    {
        const float half[3] = {-f->fovTan[eye][2], f->fovTan[eye][3], across[eye]};
        for (i = 0; i < 3; i++)
        {
            float room;
            if (half[i] <= 0.0f) continue;      // not known
            room = insideEdge(half[i]) / (i == 2 ? UI_ASPECT : 1.0f);
            if (room < t) { t = room; fits = 0; }
        }
    }
    return fits ? XRCAPS_UI_FOV_DEG : 2.0f * atanf(t) / DEG_TO_RAD;
}

// Degrees from straight ahead to a view edge, the smaller eye's; 0 = not known.
static float viewDeg(float a, float b)
{
    float t = a < b ? a : b;
    return t > 0.0f ? atanf(t) / DEG_TO_RAD : 0.0f;
}

static int viewNarrow(const XrCapsPolicy *p)
{
    return p->uiFovDeg < XRCAPS_UI_FOV_DEG && p->viewDownDeg > 0.0f && p->viewUpDeg > 0.0f;
}

float xrCapsCaptionFov(const XrCapsPolicy *p, float debugDeg)
{
    return debugDeg > 0.0f ? debugDeg : p->uiFovDeg;
}

float xrCapsHudFov(const XrCapsPolicy *p, int large, float debugDeg)
{
    return debugDeg > 0.0f ? debugDeg : large ? XRCAPS_UI_FOV_DEG : p->uiFovDeg;
}

float xrCapsScreenHeight(float fovDeg, float distance, float standardHeight)
{
    float h = 2.0f * distance * tanf(fovDeg * 0.5f * DEG_TO_RAD);
    return h < standardHeight ? h : standardHeight;
}

float xrCapsCaptionDown(const XrCapsPolicy *p, float standardDeg, float halfDeg)
{
    float down;
    if (!viewNarrow(p)) return standardDeg;
    down = p->viewDownDeg - VIEW_MARGIN_DEG - halfDeg;
    if (down < 0.0f) down = 0.0f;               // taller than the view: centred
    return down < standardDeg ? down : standardDeg;
}

float xrCapsCaptionKeep(const XrCapsPolicy *p, float offsetDeg, float halfDeg)
{
    // (half the margin is slack: small head movements don't push the stack)
    float low, high;
    if (!viewNarrow(p)) return offsetDeg;
    low = -(p->viewDownDeg - VIEW_MARGIN_DEG * 0.5f - halfDeg);
    high = p->viewUpDeg - VIEW_MARGIN_DEG * 0.5f - halfDeg;
    if (low > 0.0f) low = 0.0f;
    if (high < 0.0f) high = 0.0f;
    return offsetDeg < low ? low : offsetDeg > high ? high : offsetDeg;
}

void xrCapsDerive(const XrCapsFacts *facts, XrCapsPolicy *out)
{
    memset(out, 0, sizeof(*out));
    // Nothing known counts as opaque: every VR headset has it, and it is what the game was made for.
    out->displayMode = XRDISPLAY_OPAQUE;
    if (facts->displayModes && !(facts->displayModes & (1u << XRDISPLAY_OPAQUE)))
    {
        out->displayMode = facts->displayModes & (1u << XRDISPLAY_ADDITIVE) ? XRDISPLAY_ADDITIVE
                                                                           : XRDISPLAY_ALPHA_BLEND;
    }
    out->uiFovDeg = uiFov(facts);
    out->viewDownDeg = viewDeg(-facts->fovTan[0][2], -facts->fovTan[1][2]);
    out->viewUpDeg = viewDeg(facts->fovTan[0][3], facts->fovTan[1][3]);
    out->handBindings = facts->microgestures == XRCAP_YES ? XRHANDBIND_MICRO : XRHANDBIND_NO_MICRO;
    out->menuGestureFromJoints = facts->systemMenuGesture != XRCAP_YES && facts->handJoints == XRCAP_YES;
    out->handPermissionHint = facts->handPermission == XRCAP_NO;
    // Either fact can rule controllers out; not knowing doesn't.
    out->handsOnly = facts->trackedControllers == XRCAP_NO || facts->controllerHardware == XRCAP_NO;
    out->showControllerHelp = facts->trackedControllers == XRCAP_YES && !out->handsOnly;
    out->showMicroHelp = facts->microgestures == XRCAP_YES;
    out->controllersAndHands = out->showControllerHelp && facts->handJoints == XRCAP_YES && !out->handPermissionHint;
    out->handsHint = out->handsOnly && !out->handPermissionHint;
}

int xrCapsHelpHandsFirst(const XrCapsPolicy *p, int bareHand)
{
    return !p->showControllerHelp || bareHand;
}

/*-----------------------------------------------------------------------------
    Debug override
-----------------------------------------------------------------------------*/
int xrCapsOverride(const char *spec, XrCapsFacts *facts)
{
    const struct { const char *key; XrCap *cap; } caps[] = {
        {"micro",       &facts->microgestures},
        {"menu",        &facts->systemMenuGesture},
        {"joints",      &facts->handJoints},
        {"perm",        &facts->handPermission},
        {"controllers", &facts->trackedControllers},
    };
    const int capCount = (int)(sizeof(caps) / sizeof(caps[0]));
    int bad = 0;

    while (*spec)
    {
        char item[32], *value, *end;
        size_t n = strcspn(spec, ", ");
        float v;
        int i;
        if (n > 0)
        {
            snprintf(item, sizeof(item), "%.*s", (int)n, spec);
            value = strchr(item, '=');
            if (value) *value++ = 0;
            v = value ? strtof(value, &end) : 0.0f;
            if (n >= sizeof(item) || !value || end == value || *end)
            {
                bad++;
            }
            else if (!strcmp(item, "fov") && v > 0.0f && v < 180.0f)
            {
                for (i = 0; i < 2; i++)
                {
                    facts->fovTan[i][3] = tanf(v * 0.5f * DEG_TO_RAD);
                    facts->fovTan[i][2] = -facts->fovTan[i][3];
                }
            }
            else
            {
                for (i = 0; i < capCount && strcmp(item, caps[i].key); i++) ;
                if (i < capCount && (v == -1.0f || v == 0.0f || v == 1.0f))
                {
                    *caps[i].cap = (XrCap)(int)v;
                    if (caps[i].cap == &facts->trackedControllers) facts->controllerHardware = *caps[i].cap;
                }
                else bad++;
            }
        }
        spec += n;
        spec += strspn(spec, ", ");
    }
    return bad;
}

static void overrideRead(char *out, size_t size)
{
#ifdef __ANDROID__
    char value[PROP_VALUE_MAX] = "";
    __system_property_get("debug.hw.xrcaps", value);
    snprintf(out, size, "%s", value);
#else
    const char *value = getenv("HW_XR_CAPS");
    snprintf(out, size, "%s", value ? value : "");
#endif
}

/*-----------------------------------------------------------------------------
    The current state
-----------------------------------------------------------------------------*/
static const char *capName(XrCap c)
{
    return c == XRCAP_YES ? "yes" : c == XRCAP_NO ? "no" : "unknown";
}

static void logState(void)
{
    static const char *displayName[XRDISPLAY_COUNT] = {"unknown", "opaque", "additive", "alpha blend"};
    const XrCapsFacts *f = &effective;
    char modes[64] = "";
    int i;
    for (i = 1; i < XRDISPLAY_COUNT; i++)
    {
        if (!(f->displayModes & (1u << i))) continue;
        snprintf(modes + strlen(modes), sizeof(modes) - strlen(modes), "%s%s", modes[0] ? " + " : "", displayName[i]);
    }
    printf("xrcaps: %d facts: system '%s', display %s, eye %dx%d, fov tan L %.3f %.3f %.3f %.3f R %.3f %.3f %.3f %.3f,"
           " joints %s, permission %s, micro %s, menu gesture %s, controllers %s (hardware %s)%s%s\n",
           version, f->systemName, modes[0] ? modes : "unknown", f->eyeWidth, f->eyeHeight,
           f->fovTan[0][0], f->fovTan[0][1], f->fovTan[0][2], f->fovTan[0][3],
           f->fovTan[1][0], f->fovTan[1][1], f->fovTan[1][2], f->fovTan[1][3],
           capName(f->handJoints), capName(f->handPermission), capName(f->microgestures),
           capName(f->systemMenuGesture), capName(f->trackedControllers), capName(f->controllerHardware),
           override[0] ? ", override " : "", override);
    printf("xrcaps: %d policy: display %s, ui fov %.1f, hand bindings %s, menu gesture from joints %d,"
           " permission hint %d, hands only %d, controller help %d, micro help %d, controllers and hands %d,"
           " hands hint %d\n",
           version, displayName[policy.displayMode], policy.uiFovDeg,
           policy.handBindings == XRHANDBIND_MICRO ? "micro" : "no micro", policy.menuGestureFromJoints,
           policy.handPermissionHint, policy.handsOnly, policy.showControllerHelp, policy.showMicroHelp,
           policy.controllersAndHands, policy.handsHint);
}

static void update(void)
{
    effective = reported;
    xrCapsOverride(override, &effective);
    xrCapsDerive(&effective, &policy);
    version++;
}

static void overrideSet(const char *spec)
{
    XrCapsFacts scratch;
    int bad;
    snprintf(override, sizeof(override), "%s", spec);
    xrCapsFactsInit(&scratch);
    bad = xrCapsOverride(override, &scratch);
    if (bad) printf("xrcaps: override '%s': %d item(s) not understood\n", override, bad);
}

static void setup(void)
{
    char spec[OVERRIDE_MAX];
    if (version) return;
    xrCapsFactsInit(&reported);
    overrideRead(spec, sizeof(spec));
    overrideSet(spec);
    update();
}

const XrCapsFacts *xrCapsFacts(void)
{
    setup();
    return &reported;
}

void xrCapsSetFacts(const XrCapsFacts *facts)
{
    setup();
    if (!memcmp(facts, &reported, sizeof(reported))) return;
    reported = *facts;
    update();
    logState();
}

const XrCapsPolicy *xrCapsPolicy(void)
{
    setup();
    return &policy;
}

int xrCapsVersion(void)
{
    setup();
    return version;
}

void xrCapsFrame(void)
{
    static unsigned frames;
    char spec[OVERRIDE_MAX];
    setup();
    if (frames++ % OVERRIDE_FRAMES) return;
    overrideRead(spec, sizeof(spec));
    if (!strcmp(spec, override)) return;
    overrideSet(spec);
    update();
    logState();
}
