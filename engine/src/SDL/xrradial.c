/*=============================================================================
    XRRADIAL.C: radial menu for rare commands, driven by the modifier hand's
    stick. See xrradial.h and Docs/controller-ui-plan.md section 3.
=============================================================================*/

#include <stddef.h>

#include "xrradial.h"
#include "xrcmd.h"

/*-----------------------------------------------------------------------------
    Rings (3.3). Sector 0 is up, numbered clockwise. Built on every platform:
    the options' CONTROLLER page (xrctlpage.c) lists them too.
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
        CMD(XRCMD_GAME_MENU, "GAME MENU"), NONE,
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

int xrRadialRingCount(void) { return RING_COUNT; }
const char *xrRadialRingTitle(int r) { return r >= 0 && r < RING_COUNT ? rings[r].title : ""; }
int xrRadialRingSectors(int r) { return r >= 0 && r < RING_COUNT ? rings[r].sectors : 0; }
const char *xrRadialItemLabel(int r, int sector, int *subRing)
{
    const RingItem *it;
    if (subRing != NULL) *subRing = -1;
    if (r < 0 || r >= RING_COUNT || sector < 0 || sector >= rings[r].sectors) return NULL;
    it = &rings[r].items[sector];
    if (it->type == IT_EMPTY) return NULL;
    if (it->type == IT_RING && subRing != NULL) *subRing = it->target;
    return it->label;
}

#ifdef HW_ENABLE_XR

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <android/log.h>
#include <SDL2/SDL.h>

#include "xrradial.h"

#include "Color.h"
#include "FEFlow.h"
#include "font.h"
#include "glinc.h"
#include "prim2d.h"
#include "render.h"
#include "Globals.h"
#include "mainrgn.h"
#include "mainswitches.h"
#include "NIS.h"
#include "SoundEvent.h"
#include "SoundEventDefs.h"
#include "xr.h"
#include "xrcmd.h"
#include "Tutor.h"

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
#define XRR_LATCH_CENTRE     0.15f  // after closing, the stick is the game's again once inside this (xr.c's deadzone)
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

// Event names for the tutorial ("ring_<name>", tutRadialMenuEvent)
static const char *const ringNames[RING_COUNT] = {"main", "groups", "formation", "tactics", "save", "more"};

// Tell the tutorial what happened (the XR tutorial's Quick Menu lesson waits on these).
static void tutEvent(const char *prefix, const char *name)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "%s%s", prefix, name);
    tutRadialMenuEvent(buf);
}

/*-----------------------------------------------------------------------------
    State
-----------------------------------------------------------------------------*/
enum { R_CLOSED, R_PENDING, R_OPEN };
static int state = R_CLOSED;
static int ring = RING_MAIN;
static int held;                // OPEN: the stick is pressed
static int openingPress;        // ... and it is the press that opened the menu
static int noMenuPress;         // CLOSED: this press can't open the menu; Space on release
static int stickLatched;        // CLOSED: the menu closed with the stick off-centre; keep it from
                                // the game (zoom, flicks) until it is back at the centre
static Uint32 pressTicks;
static int highlight = -1;      // sector under the stick
static int lastHighlight = -1;  // the sector the stick left last, at lastHighlightTicks
static Uint32 lastHighlightTicks;
static int hover = -1;          // sector under the pointer ray (XRR_CENTRE: the centre)
#define XRR_CENTRE (-2)
enum { GM_SELECT, GM_ASSIGN, GM_ADD, GM_FOCUS, GM_COUNT };
static const char *groupModeName[GM_COUNT] = {"SELECT", "ASSIGN", "ADD", "FOCUS"};
static int groupMode;           // groups ring, picked by a centre press: GM_FOCUS sends Alt+n (select and
                                // focus); with a bare modifier hand also GM_ASSIGN (Ctrl+n), GM_ADD (Shift+n)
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
    if (last.ctrl || groupMode == GM_ASSIGN) mods |= XRCMD_MOD_CTRL;
    if (last.shift || groupMode == GM_ADD) mods |= XRCMD_MOD_SHIFT;
    if (groupMode == GM_FOCUS) mods |= XRCMD_MOD_ALT;
    return mods;
}

static int isGroupCmd(int c) { return c >= XRCMD_GROUP_0 && c <= XRCMD_GROUP_9; }

static unsigned itemMods(const RingItem *it)
{
    return it->type == IT_CMD && isGroupCmd(it->target) ? groupMods() : 0;
}

// Feedback for a bare hand (no haptics): a sound where the controller gets a pulse.
static void handSound(int event)
{
    if (last.sounds) soundEvent(NULL, event);
}

static void setRing(int r)
{
    ring = r;
    highlight = lastHighlight = hover = -1;
    groupMode = confirmLoad = 0;
}

static void openMenu(const char *how)
{
    state = R_OPEN;
    held = openingPress = 1;
    setRing(RING_MAIN);
    xrHaptic(XR_HAND_MODIFIER, XRR_OPEN_MS, XRR_OPEN_AMP);
    LOGI("radial: open (%s)", how);
    tutEvent("", "open");
}

static void closeMenu(const char *why)
{
    if (state == R_OPEN)
    {
        LOGI("radial: closed (%s)", why);
        stickLatched = 1;
        // a bare hand hears it close (a command run has its own click; a reset is not the player's)
        if (strcmp(why, "ran a command") && strcmp(why, "reset")) handSound(UI_ClickCancel);
    }
    state = R_CLOSED;
    held = openingPress = 0;
    highlight = lastHighlight = hover = -1;
    groupMode = confirmLoad = 0;
}

static void deny(void)
{
    tutEvent("", "deny");
    xrHaptic(XR_HAND_MODIFIER, XRR_DENY_MS, XRR_DENY_AMP);
    handSound(UI_ClickCancel);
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
        handSound(UI_Click);
        tutEvent("ring_", ringNames[it->target]);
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
        handSound(UI_Click);
        return;
    }
    LOGI("radial: run %s", xrcmdName(cmd));
    tutEvent("run_", xrcmdName(cmd));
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
        tutEvent("", "close");
    }
    else if (ring == RING_GROUPS)
    {   // controller: SELECT <-> FOCUS (the trigger / grip held give ASSIGN / ADD); a bare modifier
        // hand can't hold those (its pinch with the palm up is the system menu gesture), so it cycles
        groupMode = last.modifierBare ? (groupMode + 1) % GM_COUNT : groupMode == GM_FOCUS ? GM_SELECT : GM_FOCUS;
        LOGI("radial: groups mode %s", groupModeName[groupMode]);
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
        handSound(UI_Click);
    }
    else
    {
        setRing(RING_MAIN);
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
        handSound(UI_Click);
        tutEvent("", "back");
    }
}

static void goBack(void)
{
    if (ring == RING_MAIN)
    {
        closeMenu("B");
        tutEvent("", "close");
    }
    else
    {
        LOGI("radial: back to the main ring");
        setRing(RING_MAIN);
        xrHaptic(XR_HAND_MODIFIER, XRR_TICK_MS, XRR_TICK_AMP);
        handSound(UI_Click);
        tutEvent("", "back");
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
            if (stickLatched)
            {   // the stick that drove the menu is still pushed: no zoom or flick from it
                if (fabsf(in->stickX) < XRR_LATCH_CENTRE && fabsf(in->stickY) < XRR_LATCH_CENTRE)
                {
                    if (stickLatched == 2) LOGI("radial: stick back at the centre");
                    stickLatched = 0;
                }
                else
                {
                    stickLatched = 2;   // (held something back)
                    took |= XRR_TOOK_STICK;
                }
            }
            if (in->handOpen)
            {   // the modifier palm turned up (H5): open, toggle style (no press to release)
                if (in->canOpen)
                {
                    openMenu("palm up");
                    held = openingPress = 0;
                }
                else LOGI("radial: palm up can't open the menu now (canOpen 0)");
                return took;
            }
            if (press)
            {
                noMenuPress = !in->canOpen || mag > XRR_PRESS_CENTRE_MAX;
                if (noMenuPress)
                {
                    int screenOk = feStack[feStackIndex].screen == NULL ||
                                   (smSensorsActive && !smFleetIntel && feStack[feStackIndex].baseRegion == smBaseRegion);
                    LOGI("radial: press can't open the menu (canOpen %d: game %d nis %d mrDisabled %d packets %d screen %d %s; stick %.2f)",
                         in->canOpen, gameIsRunning, nisIsRunning, mrDisabled, playPackets, screenOk,
                         feStack[feStackIndex].screen ? feStack[feStackIndex].screen->name : "-", mag);
                }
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
                stickLatched = 1;       // (if it was pushed meanwhile)
                xrcmdKeyTap(XRK_SPACE);
                LOGI("radial: Space (short press, %u ms)", (unsigned)(now - pressTicks));
            }
            else if (!in->canOpen)
            {
                state = R_CLOSED;
                noMenuPress = 1;
                stickLatched = 1;
            }
            else if (now - pressTicks >= XRR_HOLD_MS)
            {
                openMenu("stick held");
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
    if (state == R_OPEN && in->handClose)
    {
        closeMenu("palm turned down");
        tutEvent("", "close");
        return took;
    }
    if (state == R_OPEN && (triggerPress || in->pokePress) && in->rayOnMenu && xrRadialRayOnDisc(in->rayX, in->rayY))
    {   // (not on the transparent corners: the laser goes on past them)
        if (triggerPress) took |= XRR_TOOK_TRIGGER;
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

int xrRadialRayOnDisc(float rayX, float rayY)
{
    float dx = rayX - XRR_SIZE * 0.5f, dy = XRR_SIZE * 0.5f - rayY;
    return dx * dx + dy * dy <= (float)(XRR_OUTER * XRR_OUTER);
}

#define COL_DISC        colRGBA(10, 12, 20, 255)
#define COL_CENTRE      colRGB(16, 20, 30)
#define COL_BORDER      colRGB(255, 170, 0)
#define COL_SEPARATOR   colRGB(110, 75, 0)
#define COL_HIGHLIGHT   colRGB(40, 80, 170)     // the stick's sector
#define COL_HOVER       colRGB(28, 55, 110)     // the pointer ray's sector
#define COL_CURRENT     colRGB(70, 48, 8)       // current formation / tactics, overlay on, group in use
#define COL_ARMED       colRGB(120, 30, 20)     // quick load waiting for its confirmation
#define COL_TEXT        colRGB(255, 255, 255)
#define COL_TEXT_ON     colRGB(255, 200, 60)
#define COL_TEXT_OFF    colRGB(105, 105, 105)
#define COL_SUB         colRGB(150, 170, 200)
#define COL_TITLE       colRGB(255, 200, 60)
#define COL_HINT        colRGB(140, 140, 140)
#define COL_RAY_DOT     colRGB(80, 200, 255)    // render.c's RND_XR_LASER_COLOR

extern fonthandle ghDefaultFont;

static void polar(float r, float a, float *x, float *y)
{
    *x = XRR_SIZE * 0.5f + r * sinf(a);
    *y = XRR_SIZE * 0.5f - r * cosf(a);
}

// Ring segment between radii r0, r1 and angles a0, a1 (clockwise from up), opaque.
static void wedge(float r0, float r1, float a0, float a1, color c)
{
    int steps = (int)ceilf((a1 - a0) / ((float)M_PI / 24.0f));
    if (steps < 1) steps = 1;
    for (int k = 0; k < steps; k++)
    {
        float b0 = a0 + (a1 - a0) * k / steps, b1 = a0 + (a1 - a0) * (k + 1) / steps;
        float x[4], y[4];
        triangle t;
        polar(r0, b0, &x[0], &y[0]);
        polar(r1, b0, &x[1], &y[1]);
        polar(r1, b1, &x[2], &y[2]);
        polar(r0, b1, &x[3], &y[3]);
        t.x0 = (sdword)x[0]; t.y0 = (sdword)y[0];
        t.x1 = (sdword)x[1]; t.y1 = (sdword)y[1];
        t.x2 = (sdword)x[2]; t.y2 = (sdword)y[2];
        primTriSolid2(&t, c);
        t.x1 = (sdword)x[2]; t.y1 = (sdword)y[2];
        t.x2 = (sdword)x[3]; t.y2 = (sdword)y[3];
        primTriSolid2(&t, c);
    }
}

static void circleOutline(float r, sdword thickness, color c)
{
    const int n = 72;
    float x0, y0, x1, y1;
    polar(r, 0.0f, &x0, &y0);
    for (int i = 1; i <= n; i++)
    {
        polar(r, 2.0f * (float)M_PI * i / n, &x1, &y1);
        primLineThick2((sdword)x0, (sdword)y0, (sdword)x1, (sdword)y1, thickness, c);
        x0 = x1;
        y0 = y1;
    }
}

// Text centred on (x, y); split at a space onto two lines when wider than maxWidth.
// Returns the lines' total height.
static sdword printCentred(float x, float y, color c, const char *text, sdword maxWidth)
{
    char buf[64];
    sdword h = fontHeight(" ");
    snprintf(buf, sizeof(buf), "%s", text);
    char *space = strchr(buf, ' ');
    if (space != NULL && fontWidth(buf) > maxWidth)
    {   // two lines, at the space nearest the middle
        char *best = space;
        size_t len = strlen(buf);
        for (char *s = space; s != NULL; s = strchr(s + 1, ' '))
        {
            if (labs((long)(s - buf) - (long)len / 2) < labs((long)(best - buf) - (long)len / 2)) best = s;
        }
        *best = 0;
        fontPrint((sdword)x - fontWidth(buf) / 2, (sdword)y - h, c, buf);
        fontPrint((sdword)x - fontWidth(best + 1) / 2, (sdword)y, c, best + 1);
        return h * 2;
    }
    fontPrint((sdword)x - fontWidth(buf) / 2, (sdword)y - h / 2, c, buf);
    return h;
}

// An item's state line under its label (NULL: none), and whether it is "on".
static const char *itemState(const RingItem *it, int *on, char *buf, size_t size)
{
    *on = 0;
    if (it->type == IT_RING)
    {
        int first = -1, lastCmd = -1;
        if (it->target == RING_FORMATIONS) { first = XRCMD_FORMATION_DELTA; lastCmd = XRCMD_FORMATION_PICKET; }
        if (it->target == RING_TACTICS) { first = XRCMD_TACTICS_EVASIVE; lastCmd = XRCMD_TACTICS_AGGRESSIVE; }
        for (int c = first; c >= 0 && c <= lastCmd; c++)
        {
            if (xrcmdState((XrCmd)c)) return xrcmdLabel((XrCmd)c);
        }
        return NULL;
    }
    if (it->type != IT_CMD) return NULL;
    XrCmd cmd = (XrCmd)it->target;
    if (isGroupCmd(cmd))
    {
        int n = xrcmdState(cmd);
        if (n <= 0) return NULL;
        *on = 1;
        snprintf(buf, size, "x%d", n);
        return buf;
    }
    if (cmd == XRCMD_TACTICAL_OVERLAY)
    {
        *on = xrcmdState(cmd);
        return *on ? "ON" : "OFF";
    }
    if (cmd == XRCMD_QUICK_LOAD && confirmLoad) return "AGAIN TO LOAD";
    if ((cmd >= XRCMD_FORMATION_DELTA && cmd <= XRCMD_FORMATION_PICKET) ||
        (cmd >= XRCMD_TACTICS_EVASIVE && cmd <= XRCMD_TACTICS_AGGRESSIVE))
    {
        *on = xrcmdState(cmd);
        return *on ? "CURRENT" : NULL;
    }
    return NULL;
}

// A sub-ring is greyed out (it still opens) when none of its commands can run now, e.g.
// formations and tactics with no ships selected.
static int ringAvailable(int r)
{
    for (int i = 0; i < rings[r].sectors; i++)
    {
        const RingItem *it = &rings[r].items[i];
        if (it->type == IT_RING || (it->type == IT_CMD && xrcmdAvailable((XrCmd)it->target, itemMods(it)))) return 1;
    }
    return 0;
}

// The centre: where we are, and what a pick does now.
static void drawCentre(void)
{
    const float c = XRR_SIZE * 0.5f;
    sdword h = fontHeight(" ");
    const char *title = rings[ring].title, *hint;
    static char next[32];
    if (ring == RING_GROUPS)
    {
        title = groupMode != GM_SELECT ? groupModeName[groupMode] : last.ctrl ? "ASSIGN" : last.shift ? "ADD" : "SELECT";
        snprintf(next, sizeof(next), "%s: %s", last.pointerBare || last.modifierBare ? "CENTRE" : "PRESS",
                 groupModeName[last.modifierBare ? (groupMode + 1) % GM_COUNT : groupMode == GM_FOCUS ? GM_SELECT : GM_FOCUS]);
        hint = next;
    }
    else if (last.pointerBare) hint = ring == RING_MAIN ? "CENTRE: CLOSE" : "CENTRE: BACK";   // (or a thumb swipe back)
    else if (xrLeftHanded()) hint = ring == RING_MAIN ? "Y: CLOSE" : "Y: BACK";   // the pointer hand's back button
    else hint = ring == RING_MAIN ? "B: CLOSE" : "B: BACK";
    if (ring != RING_MAIN && ring != RING_GROUPS)
    {
        printCentred(c, c - h, COL_HINT, "MENU >", 1000);
    }
    else if (ring == RING_GROUPS)
    {
        printCentred(c, c - h, COL_HINT, "GROUPS", 1000);
    }
    printCentred(c, c, COL_TITLE, title, 1000);
    printCentred(c, c + h + 2, COL_HINT, hint, 1000);
}

/*-----------------------------------------------------------------------------
    The hands' modifier disc (H3) and the held-modifier label (design section 7)
-----------------------------------------------------------------------------*/
static XrModDisc modDisc;

void xrModDiscSet(const XrModDisc *disc)
{
    if (disc != NULL) modDisc = *disc;
    else modDisc.shown = 0;
}

#define COL_MD_DISC     colRGBA(10, 12, 20, 255)
#define COL_MD_PICK     colRGB(40, 80, 170)
#define COL_MD_NEAR     colRGB(28, 55, 110)     // the sector the fist is heading for
#define COL_MD_HAND     colRGB(255, 200, 60)

// A ring of sectors around the selection circle (inside: nothing is picked yet), the fist as a dot.
// Fades with modDisc.alpha (primAlphaScale scales every 2D primitive and the text).
static void modDiscDraw(void)
{
    const float c = XRR_SIZE * 0.5f, w = 2.0f * (float)M_PI / 8.0f, gap = 0.015f;
    float inner = modDisc.innerPx, outer = XRR_SIZE * 0.5f - 6.0f;
    float labelR = (inner + outer) * 0.5f;
    float hx = modDisc.handX - c, hy = c - modDisc.handY, hr = sqrtf(hx * hx + hy * hy);
    int near = -1;
    ubyte oldScale = primAlphaScale;
    fonthandle oldFont = fontMakeCurrent(ghDefaultFont);
    bool32 cull = glIsEnabled(GL_CULL_FACE), blend = glIsEnabled(GL_BLEND);
    sdword fh = fontHeight(" ");

    if (inner > outer - 30.0f) inner = outer - 30.0f;
    if (modDisc.sector < 0 && hr > inner * 0.35f)
    {   // where the fist is heading
        float a = atan2f(hx, hy);
        if (a < 0.0f) a += 2.0f * (float)M_PI;
        near = (int)floorf(a / w + 0.5f) % 8;
    }
    primAlphaScale = (ubyte)(modDisc.alpha < 0.0f ? 0 : modDisc.alpha > 1.0f ? 255 : modDisc.alpha * 255.0f);
    glDisable(GL_CULL_FACE);
    rndTextureEnable(FALSE);
    glEnable(GL_BLEND);
    rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    primCircleSolid2((sdword)c, (sdword)c, (sdword)outer, 72, COL_MD_DISC);
    for (int i = 0; i < 8; i++)
    {
        float a0 = i * w - w * 0.5f + gap, a1 = i * w + w * 0.5f - gap;
        if (modDisc.label[i] == NULL) continue;
        if (i == modDisc.sector) wedge(inner + 3, outer - 3, a0, a1, COL_MD_PICK);
        else if (i == near) wedge(inner + 3, outer - 3, a0, a1, COL_MD_NEAR);
    }
    for (int i = 0; i < 8; i++)
    {   // separators
        float x0, y0, x1, y1, a = i * w - w * 0.5f;
        polar(inner, a, &x0, &y0);
        polar(outer, a, &x1, &y1);
        primLine2((sdword)x0, (sdword)y0, (sdword)x1, (sdword)y1, COL_SEPARATOR);
    }
    circleOutline(inner, 1, COL_SEPARATOR);
    circleOutline(outer, 2, COL_BORDER);
    for (int i = 0; i < 8; i++)
    {   // what each sector does, and its keys
        float x, y;
        if (modDisc.label[i] == NULL) continue;
        polar(labelR, i * w, &x, &y);
        printCentred(x, y - fh * 0.5f, i == modDisc.sector ? COL_TEXT_ON : COL_TEXT, modDisc.label[i],
                     (sdword)(2.0f * labelR * sinf(w * 0.5f)) - 4);
        if (modDisc.keys[i] != NULL)
        {
            char k[24];
            size_t n = 0;
            for (const char *t = modDisc.keys[i]; *t && n + 1 < sizeof(k); t++) k[n++] = (char)toupper((unsigned char)*t);
            k[n] = 0;
            printCentred(x, y + fh * 0.5f + 1, COL_SUB, k, 1000);
        }
    }
    if (modDisc.sector < 0)
    {   // the fist
        float x = modDisc.handX, y = modDisc.handY;
        if (x < 6.0f) x = 6.0f;
        if (y < 6.0f) y = 6.0f;
        if (x > XRR_SIZE - 6.0f) x = XRR_SIZE - 6.0f;
        if (y > XRR_SIZE - 6.0f) y = XRR_SIZE - 6.0f;
        primCircleSolid2((sdword)x, (sdword)y, 7, 12, COL_MD_HAND);
        primCircleSolid2((sdword)x, (sdword)y, 3, 10, COL_TEXT);
    }
    primAlphaScale = oldScale;
    if (cull) glEnable(GL_CULL_FACE);
    if (!blend) glDisable(GL_BLEND);
    fontMakeCurrent(oldFont);
}

static char labelText[32];
static int labelShown, labelX, labelY;

void xrHandLabelSet(const char *text, int x, int y)
{
    labelShown = text != NULL;
    if (text != NULL) snprintf(labelText, sizeof(labelText), "%s", text);
    labelX = x;
    labelY = y;
}

// Next to the cursor (the ray's spot on the HUD), below right of it, on a dark box.
void xrHandLabelDraw(void)
{
    extern fonthandle selGroupFont2;
    fonthandle old;
    rectangle r;
    sdword x, y, w, h;
    if (!labelShown) return;
    old = fontMakeCurrent(selGroupFont2 ? selGroupFont2 : ghDefaultFont);
    w = fontWidth(labelText);
    h = fontHeight(" ");
    x = labelX + 18;
    y = labelY + 14;
    if (x + w + 4 > MAIN_WindowWidth) x = labelX - 18 - w;
    if (y + h + 2 > MAIN_WindowHeight) y = labelY - 14 - h;
    r.x0 = x - 4;
    r.y0 = y - 2;
    r.x1 = x + w + 4;
    r.y1 = y + h + 2;
    rndTextureEnable(FALSE);
    primRectTranslucent2(&r, colRGBA(0, 0, 0, 170));
    fontPrint(x, y, colRGB(255, 200, 60), labelText);
    fontMakeCurrent(old);
}

void xrRadialDraw(void)
{
    if (state != R_OPEN)
    {
        if (modDisc.shown) modDiscDraw();
        return;
    }
    const Ring *rg = &rings[ring];
    const int n = rg->sectors;
    const float w = 2.0f * (float)M_PI / (float)n, gap = 0.012f;
    const float labelR = (XRR_INNER + XRR_OUTER) * 0.5f + 4.0f;
    const sdword maxWidth = (sdword)(2.0f * labelR * sinf(w * 0.5f)) - 6;
    fonthandle oldFont = fontMakeCurrent(ghDefaultFont);
    bool32 cull = glIsEnabled(GL_CULL_FACE), blend = glIsEnabled(GL_BLEND);
    char buf[32];

    glDisable(GL_CULL_FACE);
    rndTextureEnable(FALSE);
    glEnable(GL_BLEND);
    rndBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    primCircleSolid2(XRR_SIZE / 2, XRR_SIZE / 2, XRR_OUTER, 72, COL_DISC);

    for (int i = 0; i < n; i++)
    {   // sector backgrounds
        const RingItem *it = &rg->items[i];
        float a0 = i * w - w * 0.5f + gap, a1 = i * w + w * 0.5f - gap;
        int on = 0;
        if (it->type == IT_EMPTY) continue;
        (void)itemState(it, &on, buf, sizeof(buf));
        if (i == highlight) wedge(XRR_INNER + 4, XRR_OUTER - 3, a0, a1, COL_HIGHLIGHT);
        else if (i == hover) wedge(XRR_INNER + 4, XRR_OUTER - 3, a0, a1, COL_HOVER);
        else if (it->type == IT_CMD && it->target == XRCMD_QUICK_LOAD && confirmLoad)
            wedge(XRR_INNER + 4, XRR_OUTER - 3, a0, a1, COL_ARMED);
        else if (on) wedge(XRR_INNER + 4, XRR_OUTER - 3, a0, a1, COL_CURRENT);
    }
    for (int i = 0; i < n; i++)
    {   // separators
        float x0, y0, x1, y1, a = i * w - w * 0.5f;
        polar(XRR_INNER, a, &x0, &y0);
        polar(XRR_OUTER, a, &x1, &y1);
        primLine2((sdword)x0, (sdword)y0, (sdword)x1, (sdword)y1, COL_SEPARATOR);
    }
    primCircleSolid2(XRR_SIZE / 2, XRR_SIZE / 2, XRR_INNER, 48, hover == XRR_CENTRE ? COL_HOVER : COL_CENTRE);
    circleOutline(XRR_INNER, 1, COL_SEPARATOR);
    circleOutline(XRR_OUTER, 2, COL_BORDER);

    for (int i = 0; i < n; i++)
    {   // labels
        const RingItem *it = &rg->items[i];
        float x, y;
        int on = 0;
        if (it->type == IT_EMPTY) continue;
        const char *st = itemState(it, &on, buf, sizeof(buf));
        int avail = it->type == IT_RING ? ringAvailable(it->target) : xrcmdAvailable((XrCmd)it->target, itemMods(it));
        color c = !avail ? COL_TEXT_OFF : on ? COL_TEXT_ON : COL_TEXT;
        char label[48];
        snprintf(label, sizeof(label), "%s%s", it->label, it->type == IT_RING ? " >" : "");
        polar(labelR, i * w, &x, &y);
        if (st != NULL)
        {
            sdword h = fontHeight(" ");
            sdword lines = fontWidth(label) > maxWidth && strchr(label, ' ') ? 2 : 1;
            float top = y - (lines + 1) * h * 0.5f;
            printCentred(x, top + (lines == 2 ? h : h * 0.5f), c, label, maxWidth);
            printCentred(x, top + lines * h + h * 0.5f + 1, avail ? COL_SUB : COL_TEXT_OFF, st, 1000);
        }
        else
        {
            printCentred(x, y, c, label, maxWidth);
        }
    }
    drawCentre();

    if (last.rayOnMenu && xrRadialRayOnDisc(last.rayX, last.rayY))
    {   // the pointer's spot: the laser ends here (render.c), in the laser's colour
        primCircleSolid2((sdword)last.rayX, (sdword)last.rayY, 6, 12, COL_RAY_DOT);
        primCircleSolid2((sdword)last.rayX, (sdword)last.rayY, 3, 10, COL_TEXT);
    }

    if (cull) glEnable(GL_CULL_FACE);
    if (!blend) glDisable(GL_BLEND);
    fontMakeCurrent(oldFont);
}

#endif
