/*=============================================================================
    XRRADIAL.C: radial menu for rare commands, driven by the modifier hand's
    stick. See xrradial.h and Docs/controller-ui-plan.md section 3.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <android/log.h>
#include <SDL2/SDL.h>

#include "xrradial.h"

#include "FEFlow.h"
#include "Globals.h"
#include "mainrgn.h"
#include "mainswitches.h"
#include "NIS.h"
#include "SoundEvent.h"
#include "SoundEventDefs.h"
#include "xr.h"
#include "xrcmd.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "HWXR", __VA_ARGS__)

extern bool32 mrDisabled;               // mainrgn.c
extern bool32 smSensorsActive, smFleetIntel;    // Sensors.c
extern regionhandle smBaseRegion;

/*-----------------------------------------------------------------------------
    Tuning
-----------------------------------------------------------------------------*/
#define XRR_HOLD_MS          300    // stick held pressed this long opens the menu
#define XRR_PRESS_CENTRE_MAX 0.4f   // pressed further off-centre (zooming): no menu, just Space
#define XRR_SELECT_IN        0.5f   // stick pushed this far highlights a sector ...
#define XRR_SELECT_OUT       0.4f   // ... until it comes back below this
#define XRR_HYSTERESIS_DEG   5.0f   // a highlighted sector holds this far past its edges
#define XRR_RELEASE_GRACE_MS 120    // a sector left this recently still counts at release (thumb lift)
#define XRR_TICK_MS          10     // haptics: sector change
#define XRR_TICK_AMP         0.25f
#define XRR_OPEN_MS          12     // menu opens / ring changes
#define XRR_OPEN_AMP         0.35f
#define XRR_RUN_MS           30     // command run
#define XRR_RUN_AMP          0.6f
#define XRR_DENY_MS          12     // greyed-out item: two short pulses
#define XRR_DENY_AMP         0.4f
#define XRR_DENY_GAP_MS      90

/*-----------------------------------------------------------------------------
    Rings (3.3). Sector 0 is up, numbered clockwise.
-----------------------------------------------------------------------------*/
enum { IT_EMPTY, IT_CMD, IT_RING };
enum { RING_MAIN, RING_GROUPS, RING_FORMATIONS, RING_TACTICS, RING_SAVE, RING_MORE, RING_COUNT };
#define XRR_MAX_SECTORS 10

typedef struct
{
    unsigned char type;
    unsigned char target;       // XrCmd (IT_CMD) or ring (IT_RING)
    const char *label;
} RingItem;

typedef struct
{
    const char *title;
    int sectors;
    RingItem items[XRR_MAX_SECTORS];
} Ring;

#define CMD(c, l) {IT_CMD, c, l}
#define SUB(r, l) {IT_RING, r, l}
#define NONE {IT_EMPTY, 0, NULL}
static const Ring rings[RING_COUNT] = {
    [RING_MAIN] = {"MENU", 8, {
        SUB(RING_GROUPS, "GROUPS"),
        CMD(XRCMD_TACTICAL_OVERLAY, "OVERLAY"),
        CMD(XRCMD_SELECT_ALL_VISIBLE, "SELECT ALL"),
        SUB(RING_FORMATIONS, "FORMATION"),
        SUB(RING_TACTICS, "TACTICS"),
        SUB(RING_SAVE, "SAVE / LOAD"),
        CMD(XRCMD_FOCUS_MOTHERSHIP, "MOTHERSHIP"),
        SUB(RING_MORE, "MORE"),
    }},
    [RING_GROUPS] = {"GROUPS", 10, {
        CMD(XRCMD_GROUP_0, "0"), CMD(XRCMD_GROUP_1, "1"), CMD(XRCMD_GROUP_2, "2"),
        CMD(XRCMD_GROUP_3, "3"), CMD(XRCMD_GROUP_4, "4"), CMD(XRCMD_GROUP_5, "5"),
        CMD(XRCMD_GROUP_6, "6"), CMD(XRCMD_GROUP_7, "7"), CMD(XRCMD_GROUP_8, "8"),
        CMD(XRCMD_GROUP_9, "9"),
    }},
    [RING_FORMATIONS] = {"FORMATION", 8, {
        CMD(XRCMD_FORMATION_NEXT, "NEXT"),      // Tab (tutorial lesson 7)
        CMD(XRCMD_FORMATION_DELTA, "DELTA"),
        CMD(XRCMD_FORMATION_BROAD, "BROAD"),
        CMD(XRCMD_FORMATION_X, "X"),
        CMD(XRCMD_FORMATION_CLAW, "CLAW"),
        CMD(XRCMD_FORMATION_WALL, "WALL"),
        CMD(XRCMD_FORMATION_SPHERE, "SPHERE"),
        CMD(XRCMD_FORMATION_PICKET, "PICKET"),
    }},
    [RING_TACTICS] = {"TACTICS", 8, {
        CMD(XRCMD_TACTICS_NEUTRAL, "NEUTRAL"), NONE,
        CMD(XRCMD_TACTICS_AGGRESSIVE, "AGGRESSIVE"), NONE,
        NONE, NONE,
        CMD(XRCMD_TACTICS_EVASIVE, "EVASIVE"), NONE,
    }},
    [RING_SAVE] = {"SAVE / LOAD", 8, {
        NONE, NONE,
        CMD(XRCMD_QUICK_LOAD, "QUICK LOAD"), NONE,
        NONE, NONE,
        CMD(XRCMD_QUICK_SAVE, "QUICK SAVE"), NONE,
    }},
    [RING_MORE] = {"MORE", 8, {
        CMD(XRCMD_CANCEL_ORDERS, "CANCEL ORDERS"),
        CMD(XRCMD_RETIRE, "RETIRE"),
        CMD(XRCMD_SCUTTLE, "SCUTTLE"),
        CMD(XRCMD_KAMIKAZE, "KAMIKAZE"),
        CMD(XRCMD_HYPERSPACE, "HYPERSPACE"),
        CMD(XRCMD_GROUP_DELETE, "DELETE GROUP"),
        CMD(XRCMD_MUSIC_PREVIOUS, "PREVIOUS TRACK"),
        CMD(XRCMD_MUSIC_NEXT, "NEXT TRACK"),
    }},
};
#undef CMD
#undef SUB
#undef NONE

/*-----------------------------------------------------------------------------
    State
-----------------------------------------------------------------------------*/
enum { R_CLOSED, R_PENDING, R_OPEN };
static int state = R_CLOSED;
static int ring = RING_MAIN;
static int held;                // OPEN: the stick is pressed
static int openingPress;        // ... and it is the press that opened the menu
static int noMenuPress;         // CLOSED: this press can't open the menu; Space on release
static Uint32 pressTicks;
static int highlight = -1;      // sector under the stick
static int lastHighlight = -1;  // the sector the stick left last, at lastHighlightTicks
static Uint32 lastHighlightTicks;
static int hover = -1;          // sector under the pointer ray (XRR_CENTRE: the centre)
#define XRR_CENTRE (-2)
static int focusMode;           // groups ring: picks send Alt+n (select and focus)
static int confirmLoad;         // quick load picked once: pick again to load
static int prevClick = 1, prevBack = 1, prevTrigger = 1;   // (a press held at start doesn't count)
static Uint32 denyPulseTicks;   // second pulse of the "greyed out" double pulse
static XrRadialInput last;      // this frame's input (for drawing)

int xrRadialIsOpen(void) { return state == R_OPEN; }

int xrRadialGameReady(void)
{   // no front-end screen up (in-game menu, options, ...), except the sensors manager's own
    int screenOk = feStack[feStackIndex].screen == NULL ||
                   (smSensorsActive && !smFleetIntel && feStack[feStackIndex].baseRegion == smBaseRegion);
    return gameIsRunning && !nisIsRunning && !mrDisabled && !playPackets && screenOk;
}

static const RingItem *item(int r, int sector)
{
    return sector >= 0 && sector < rings[r].sectors ? &rings[r].items[sector] : NULL;
}

// Modifiers a group pick runs with: the modifier hand's trigger (Ctrl = assign) and grip
// (Shift = add), and the ring's focus mode (Alt = select and focus).
static unsigned groupMods(void)
{
    unsigned mods = 0;
    if (last.ctrl) mods |= XRCMD_MOD_CTRL;
    if (last.shift) mods |= XRCMD_MOD_SHIFT;
    if (focusMode) mods |= XRCMD_MOD_ALT;
    return mods;
}

static int isGroupCmd(int c) { return c >= XRCMD_GROUP_0 && c <= XRCMD_GROUP_9; }

static unsigned itemMods(const RingItem *it)
{
    return it->type == IT_CMD && isGroupCmd(it->target) ? groupMods() : 0;
}

static void setRing(int r)
{
    ring = r;
    highlight = lastHighlight = hover = -1;
    focusMode = confirmLoad = 0;
}

static void openMenu(void)
{
    state = R_OPEN;
    held = openingPress = 1;
    setRing(RING_MAIN);
    xrHaptic(XR_HAND_MODIFIER, XRR_OPEN_MS, XRR_OPEN_AMP);
    LOGI("radial: open");
}

static void closeMenu(const char *why)
{
    if (state == R_OPEN) LOGI("radial: closed (%s)", why);
    state = R_CLOSED;
    held = openingPress = 0;
    highlight = lastHighlight = hover = -1;
    focusMode = confirmLoad = 0;
}

static void deny(void)
{
    xrHaptic(XR_HAND_MODIFIER, XRR_DENY_MS, XRR_DENY_AMP);
    denyPulseTicks = SDL_GetTicks() + XRR_DENY_GAP_MS;
}

// Pick a sector: run its command or open its ring.
static void activate(int sector)
{
    const RingItem *it = item(ring, sector);
    if (it == NULL || it->type == IT_EMPTY)
    {
        LOGI("radial: %s sector %d is empty", rings[ring].title, sector);
        return;
    }
    if (it->type == IT_RING)
    {
        LOGI("radial: ring %s", rings[it->target].title);
        setRing(it->target);
        xrHaptic(XR_HAND_MODIFIER, XRR_OPEN_MS, XRR_OPEN_AMP);
        return;
    }
    XrCmd cmd = (XrCmd)it->target;
    unsigned mods = itemMods(it);
    if (!xrcmdAvailable(cmd, mods))
    {
        LOGI("radial: %s%s%s%s not available", xrcmdName(cmd), mods & XRCMD_MOD_CTRL ? "+ctrl" : "",
             mods & XRCMD_MOD_SHIFT ? "+shift" : "", mods & XRCMD_MOD_ALT ? "+alt" : "");
        deny();
        return;
    }
    if (cmd == XRCMD_QUICK_LOAD && !confirmLoad)
    {   // loading throws the game away: pick it twice
        confirmLoad = 1;
        LOGI("radial: quick load armed, pick again to load");
        xrHaptic(XR_HAND_MODIFIER, XRR_OPEN_MS, XRR_OPEN_AMP);
        return;
    }
    LOGI("radial: run %s", xrcmdName(cmd));
    xrcmdRun(cmd, mods);
    xrHaptic(XR_HAND_MODIFIER, XRR_RUN_MS, XRR_RUN_AMP);
    soundEvent(NULL, UI_Click);
    closeMenu("ran a command");
}

// The centre picked (a press released at the centre, or the ray's trigger there).
static void activateCentre(void)
{
    if (ring == RING_MAIN)
    {
        closeMenu("centre");
    }
    else if (ring == RING_GROUPS)
    {
        focusMode ^= 1;
        LOGI("radial: groups focus mode %s", focusMode ? "on" : "off");
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
    }
    else
    {
        setRing(RING_MAIN);
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
    }
}

static void goBack(void)
{
    if (ring == RING_MAIN) closeMenu("B");
    else
    {
        LOGI("radial: back to the main ring");
        setRing(RING_MAIN);
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
    }
}

// Sector of a direction (x right, y up), clockwise from up; -1 when none (n sectors).
static int sectorOf(float x, float y, int n, int current)
{
    const float twoPi = 2.0f * (float)M_PI, w = twoPi / (float)n;
    float a = atan2f(x, y);                 // 0 = up, clockwise
    if (a < 0.0f) a += twoPi;
    if (current >= 0 && current < n)
    {   // hysteresis: stay while within the sector widened by XRR_HYSTERESIS_DEG
        float d = fabsf(a - (float)current * w);
        if (d > (float)M_PI) d = twoPi - d;
        if (d <= w * 0.5f + XRR_HYSTERESIS_DEG * (float)M_PI / 180.0f) return current;
    }
    return (int)floorf(a / w + 0.5f) % n;
}

// The stick's sector, with the deadzone's hysteresis.
static void updateHighlight(const XrRadialInput *in)
{
    float mag = sqrtf(in->stickX * in->stickX + in->stickY * in->stickY);
    int h = highlight;
    if (mag >= XRR_SELECT_IN || (h >= 0 && mag >= XRR_SELECT_OUT))
    {
        h = sectorOf(in->stickX, in->stickY, rings[ring].sectors, h);
    }
    else h = -1;
    if (h != highlight)
    {
        if (highlight >= 0)
        {
            lastHighlight = highlight;
            lastHighlightTicks = SDL_GetTicks();
        }
        const RingItem *it = item(ring, h);
        if (it != NULL && it->type != IT_EMPTY) xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
        highlight = h;
    }
}

// The pointer ray's sector on the menu image.
static int hoverOf(const XrRadialInput *in);

int xrRadialUpdate(const XrRadialInput *in)
{
    Uint32 now = SDL_GetTicks();
    int press = in->stickClick && !prevClick, release = !in->stickClick && prevClick;
    int backPress = in->back && !prevBack, triggerPress = in->trigger && !prevTrigger;
    int took = 0;
    float mag = sqrtf(in->stickX * in->stickX + in->stickY * in->stickY);
    last = *in;
    prevClick = in->stickClick;
    prevBack = in->back;
    prevTrigger = in->trigger;
    if (denyPulseTicks && now >= denyPulseTicks)
    {
        denyPulseTicks = 0;
        xrHaptic(XR_HAND_MODIFIER, XRR_DENY_MS, XRR_DENY_AMP);
    }

    switch (state)
    {
        case R_CLOSED:
            if (press)
            {
                noMenuPress = !in->canOpen || mag > XRR_PRESS_CENTRE_MAX;
                if (!noMenuPress)
                {
                    state = R_PENDING;
                    pressTicks = now;
                    took |= XRR_TOOK_STICK;
                }
            }
            else if (release && noMenuPress)
            {   // a press that couldn't open the menu: the sensors manager, as before
                noMenuPress = 0;
                xrcmdKeyTap(XRK_SPACE);
                LOGI("radial: Space (press without menu)");
            }
            return took;

        case R_PENDING:
            took |= XRR_TOOK_STICK;
            if (release)
            {   // a short press: the sensors manager
                state = R_CLOSED;
                xrcmdKeyTap(XRK_SPACE);
                LOGI("radial: Space (short press, %u ms)", (unsigned)(now - pressTicks));
            }
            else if (!in->canOpen)
            {
                state = R_CLOSED;
                noMenuPress = 1;
            }
            else if (now - pressTicks >= XRR_HOLD_MS)
            {
                openMenu();
                updateHighlight(in);
            }
            return took;

        default:
            break;
    }

    // open
    if (!in->canOpen)
    {
        closeMenu("not allowed now");
        noMenuPress = 0;
        return XRR_TOOK_STICK;
    }
    took |= XRR_TOOK_STICK | XRR_TOOK_BACK | XRR_TOOK_MODIFIERS;
    updateHighlight(in);
    hover = in->rayOnMenu ? hoverOf(in) : -1;
    if (press)
    {
        held = 1;
        openingPress = 0;
    }
    else if (release)
    {
        int pick = highlight;
        if (pick < 0 && lastHighlight >= 0 && now - lastHighlightTicks <= XRR_RELEASE_GRACE_MS) pick = lastHighlight;
        int opening = openingPress;
        held = openingPress = 0;
        if (pick >= 0) activate(pick);
        else if (!opening) activateCentre();
        else LOGI("radial: released at the centre, menu stays open");
    }
    if (state == R_OPEN && backPress) goBack();
    if (state == R_OPEN && triggerPress && in->rayOnMenu)
    {
        took |= XRR_TOOK_TRIGGER;
        if (hover >= 0) activate(hover);
        else if (hover == XRR_CENTRE) activateCentre();
    }
    return took;
}

void xrRadialReset(void)
{
    closeMenu("reset");
    noMenuPress = 0;
    prevClick = prevBack = prevTrigger = 1;     // presses held now don't count
}

/*-----------------------------------------------------------------------------
    Layout and drawing
-----------------------------------------------------------------------------*/
#define XRR_OUTER  190      // radius of the disc
#define XRR_INNER  62       // radius of the centre

static int hoverOf(const XrRadialInput *in)
{
    float dx = in->rayX - XRR_SIZE * 0.5f, dy = XRR_SIZE * 0.5f - in->rayY;
    float r = sqrtf(dx * dx + dy * dy);
    if (r < XRR_INNER) return XRR_CENTRE;
    if (r > XRR_OUTER) return -1;
    return sectorOf(dx, dy, rings[ring].sectors, -1);
}

void xrRadialDraw(void)
{
}

#endif
