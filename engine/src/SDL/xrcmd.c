/*=============================================================================
    xrcmd.c: command layer for the controller UI. See xrcmd.h.
=============================================================================*/

#include "xrcmd.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#include "CommandLayer.h"
#include "FEFlow.h"
#include "File.h"
#include "Formation.h"
#include "FormationDefs.h"
#include "GamePick.h"
#include "Globals.h"
#include "KAS.h"
#include "Key.h"
#include "KeyBindings.h"
#include "mainrgn.h"
#include "mainswitches.h"
#include "NIS.h"
#include "ObjTypes.h"
#include "PiePlate.h"
#include "Select.h"
#include "SpeechEvent.h"
#include "UIControls.h"
#include "Universe.h"
#include "Tutor.h"
#include "render.h"
#include "xrhelp.h"

extern bool32 mrDrawTactical;           // mainrgn.c
extern char SinglePlayerSavedGamesPath[];   // GamePick.c

/*-----------------------------------------------------------------------------
    Keys
-----------------------------------------------------------------------------*/
#define BOUND 0x10000                   // xrKeys[].key: a CommandsToBind entry, not a scancode

static const int xrKeys[XRK_COUNT] = {
    [XRK_SHIFT] = SDL_SCANCODE_LSHIFT, [XRK_CTRL] = SDL_SCANCODE_LCTRL, [XRK_ALT] = SDL_SCANCODE_LALT,
    [XRK_ESC] = SDL_SCANCODE_ESCAPE, [XRK_SPACE] = SDL_SCANCODE_SPACE, [XRK_P] = SDL_SCANCODE_P,
    [XRK_LEFT] = SDL_SCANCODE_LEFT, [XRK_RIGHT] = SDL_SCANCODE_RIGHT,
    [XRK_0] = SDL_SCANCODE_0, [XRK_1] = SDL_SCANCODE_1, [XRK_2] = SDL_SCANCODE_2,
    [XRK_3] = SDL_SCANCODE_3, [XRK_4] = SDL_SCANCODE_4, [XRK_5] = SDL_SCANCODE_5,
    [XRK_6] = SDL_SCANCODE_6, [XRK_7] = SDL_SCANCODE_7, [XRK_8] = SDL_SCANCODE_8,
    [XRK_9] = SDL_SCANCODE_9,
    [XRK_F2] = SDL_SCANCODE_F2, [XRK_F3] = SDL_SCANCODE_F3, [XRK_F4] = SDL_SCANCODE_F4,
    [XRK_F5] = SDL_SCANCODE_F5, [XRK_F6] = SDL_SCANCODE_F6, [XRK_F7] = SDL_SCANCODE_F7,
    [XRK_F8] = SDL_SCANCODE_F8, [XRK_F9] = SDL_SCANCODE_F9, [XRK_F10] = SDL_SCANCODE_F10,
    [XRK_F11] = SDL_SCANCODE_F11,
    [XRK_I] = SDL_SCANCODE_I, [XRK_J] = SDL_SCANCODE_J,
    [XRK_COMMA] = SDL_SCANCODE_COMMA, [XRK_PERIOD] = SDL_SCANCODE_PERIOD,
    [XRK_NEXT_FORMATION] = BOUND | kbNEXT_FORMATION,
    [XRK_FOCUS] = BOUND | kbFOCUS,
    [XRK_MOVE] = BOUND | kbMOVE,
    [XRK_SHIP_SPECIAL] = BOUND | kbSHIP_SPECIAL,
    [XRK_SELECT_ALL_VISIBLE] = BOUND | kbSELECT_ALL_VISIBLE,
    [XRK_TACTICAL_OVERLAY] = BOUND | kbTACTICAL_OVERLAY,
    [XRK_MOTHERSHIP] = BOUND | kbMOTHERSHIP,
    [XRK_NEXT_TACTIC] = BOUND | kbNEXT_TACTIC,
    [XRK_PREVIOUS_TACTIC] = BOUND | kbPREVIOUS_TACTIC,
    [XRK_SCUTTLE] = BOUND | kbSCUTTLE,
    [XRK_KAMIKAZE] = BOUND | kbKAMIKAZE,
    [XRK_CANCEL_ORDERS] = BOUND | kbCANCEL_ORDERS,
};

// Taps are held for a few frames, like a real key press: the game drains all queued events
// first and only then asks keyIsHit(), so a modifier released in the same batch would be missed.
#define TAP_FRAMES 3

static int keyHeld[XRK_COUNT];
static int keyTapFrames[XRK_COUNT];
static SDL_Scancode keyDownScancode[XRK_COUNT];   // the scancode sent at key down; 0 = up
static int capsPending;     // CapsLock presses we pushed that HandleEvent hasn't seen yet
static int capsToggle;      // ... and those it has, as a toggle (xrcmdCapsLockToggle)

static SDL_Scancode keyScancode(XrKey k)
{
    int key = xrKeys[k];
    if (key & BOUND)
    {   // the player's binding (Options > Key bindings), e.g. FOCUS may be on G instead of F
        udword bound = kbKeyBoundToCommand((udword)(key & ~BOUND));
        return bound > 0 && bound < SDL_NUM_SCANCODES ? (SDL_Scancode)bound : SDL_SCANCODE_UNKNOWN;
    }
    return (SDL_Scancode)key;
}

static void pushKey(SDL_Scancode sc, int down)
{
    SDL_Event e;
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    SDL_zero(e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = sc;
    e.key.keysym.sym = SDL_GetKeyFromScancode(sc);
    e.key.windowID = w ? SDL_GetWindowID(w) : 0;
    if (SDL_PushEvent(&e) == 1 && down && sc == SDL_SCANCODE_CAPSLOCK) capsPending++;
}

static void setKey(XrKey k, int down)
{
    if (down && keyDownScancode[k] == SDL_SCANCODE_UNKNOWN)
    {
        SDL_Scancode sc = keyScancode(k);
        if (sc == SDL_SCANCODE_UNKNOWN)
        {
            static int warned[XRK_COUNT];
            if (!warned[k]++) printf("xrcmd: key %d has no binding, not sent\n", (int)k);
            return;
        }
        keyDownScancode[k] = sc;
        pushKey(sc, 1);
    }
    else if (!down && keyDownScancode[k] != SDL_SCANCODE_UNKNOWN)
    {   // release what was pressed, even if the binding changed meanwhile
        pushKey(keyDownScancode[k], 0);
        keyDownScancode[k] = SDL_SCANCODE_UNKNOWN;
    }
}

void xrcmdKeyHold(XrKey k, int held)
{
    keyHeld[k] = held;
    setKey(k, held || keyTapFrames[k] > 0);
}

void xrcmdKeyTap(XrKey k)
{
    keyTapFrames[k] = TAP_FRAMES;
    setKey(k, 1);
}

int xrcmdKeyDown(XrKey k)
{
    return keyDownScancode[k] != SDL_SCANCODE_UNKNOWN;
}

void xrcmdReleaseKeys(void)
{
    for (int k = 0; k < XRK_COUNT; k++)
    {
        keyHeld[k] = keyTapFrames[k] = 0;
        setKey((XrKey)k, 0);
    }
}

static void tickTaps(void)
{
    for (int k = 0; k < XRK_COUNT; k++)
    {
        if (keyTapFrames[k] > 0 && --keyTapFrames[k] == 0) setKey((XrKey)k, keyHeld[k]);
    }
}

/*-----------------------------------------------------------------------------
    Commands
-----------------------------------------------------------------------------*/
enum { HOW_KEY, HOW_CALL };
// availability (xrcmdAvailable)
enum
{
    NEED_GAME = 1,          // a game is running and its main view takes commands
    NEED_SELECTION = 2,     // ships selected
    NEED_FORMATION = 4,     // enough ships selected for a formation
    NEED_SINGLE = 8,        // not multiplayer
    NEED_NO_SCREEN = 16,    // no front-end screen up (menus, managers, sensors manager)
};

typedef struct
{
    const char *name, *label;
    unsigned char how;
    unsigned char key;      // XrKey (HOW_KEY)
    unsigned char mods;     // XRCMD_MOD_* always sent with the key
    unsigned char needs;
} CmdInfo;

#define G NEED_GAME
#define S (NEED_GAME | NEED_SELECTION)
static const CmdInfo cmds[XRCMD_COUNT] = {
    [XRCMD_GROUP_0] = {"group_0", "0", HOW_KEY, XRK_0, 0, G},
    [XRCMD_GROUP_1] = {"group_1", "1", HOW_KEY, XRK_1, 0, G},
    [XRCMD_GROUP_2] = {"group_2", "2", HOW_KEY, XRK_2, 0, G},
    [XRCMD_GROUP_3] = {"group_3", "3", HOW_KEY, XRK_3, 0, G},
    [XRCMD_GROUP_4] = {"group_4", "4", HOW_KEY, XRK_4, 0, G},
    [XRCMD_GROUP_5] = {"group_5", "5", HOW_KEY, XRK_5, 0, G},
    [XRCMD_GROUP_6] = {"group_6", "6", HOW_KEY, XRK_6, 0, G},
    [XRCMD_GROUP_7] = {"group_7", "7", HOW_KEY, XRK_7, 0, G},
    [XRCMD_GROUP_8] = {"group_8", "8", HOW_KEY, XRK_8, 0, G},
    [XRCMD_GROUP_9] = {"group_9", "9", HOW_KEY, XRK_9, 0, G},
    [XRCMD_GROUP_DELETE] = {"group_delete", "DELETE GROUP", HOW_KEY, XRK_CANCEL_ORDERS, XRCMD_MOD_CTRL, S},
    [XRCMD_SELECT_ALL_VISIBLE] = {"select_all", "SELECT ALL", HOW_KEY, XRK_SELECT_ALL_VISIBLE, 0, G},
    [XRCMD_SELECT_NONE] = {"select_none", "SELECT NONE", HOW_KEY, XRK_CANCEL_ORDERS, XRCMD_MOD_SHIFT, S},
    [XRCMD_TACTICAL_OVERLAY] = {"tactical_overlay", "TACTICAL OVERLAY", HOW_KEY, XRK_TACTICAL_OVERLAY, 0, G},
    [XRCMD_FOCUS] = {"focus", "FOCUS", HOW_KEY, XRK_FOCUS, 0, S},
    [XRCMD_FOCUS_MOTHERSHIP] = {"focus_mothership", "MOTHERSHIP", HOW_KEY, XRK_MOTHERSHIP, 0, G},
    [XRCMD_FOCUS_BACK] = {"focus_back", "FOCUS BACK", HOW_KEY, XRK_LEFT, XRCMD_MOD_ALT, G},
    [XRCMD_FOCUS_FORWARD] = {"focus_forward", "FOCUS FORWARD", HOW_KEY, XRK_RIGHT, XRCMD_MOD_ALT, G},
    [XRCMD_FORMATION_DELTA] = {"formation_delta", "DELTA", HOW_KEY, XRK_F5, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_BROAD] = {"formation_broad", "BROAD", HOW_KEY, XRK_F6, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_X] = {"formation_x", "X", HOW_KEY, XRK_F7, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_CLAW] = {"formation_claw", "CLAW", HOW_KEY, XRK_F8, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_WALL] = {"formation_wall", "WALL", HOW_KEY, XRK_F9, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_SPHERE] = {"formation_sphere", "SPHERE", HOW_KEY, XRK_F10, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_PICKET] = {"formation_picket", "PICKET", HOW_KEY, XRK_F11, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_NEXT] = {"formation_next", "NEXT FORMATION", HOW_KEY, XRK_NEXT_FORMATION, 0, G | NEED_FORMATION},
    [XRCMD_FORMATION_PREVIOUS] = {"formation_previous", "PREVIOUS FORMATION", HOW_KEY, XRK_NEXT_FORMATION, XRCMD_MOD_SHIFT, G | NEED_FORMATION},
    [XRCMD_TACTICS_EVASIVE] = {"tactics_evasive", "EVASIVE", HOW_KEY, XRK_F2, 0, S},
    [XRCMD_TACTICS_NEUTRAL] = {"tactics_neutral", "NEUTRAL", HOW_KEY, XRK_F3, 0, S},
    [XRCMD_TACTICS_AGGRESSIVE] = {"tactics_aggressive", "AGGRESSIVE", HOW_KEY, XRK_F4, 0, S},
    [XRCMD_TACTICS_NEXT] = {"tactics_next", "NEXT TACTICS", HOW_KEY, XRK_NEXT_TACTIC, 0, S},
    [XRCMD_TACTICS_PREVIOUS] = {"tactics_previous", "PREVIOUS TACTICS", HOW_KEY, XRK_PREVIOUS_TACTIC, 0, S},
    [XRCMD_QUICK_SAVE] = {"quick_save", "QUICK SAVE", HOW_CALL, 0, 0, G | NEED_SINGLE},
    [XRCMD_QUICK_LOAD] = {"quick_load", "QUICK LOAD", HOW_CALL, 0, 0, G | NEED_SINGLE},
    [XRCMD_CANCEL_ORDERS] = {"cancel_orders", "CANCEL ORDERS", HOW_KEY, XRK_CANCEL_ORDERS, 0, G},
    [XRCMD_RETIRE] = {"retire", "RETIRE", HOW_KEY, XRK_I, 0, S},
    [XRCMD_SCUTTLE] = {"scuttle", "SCUTTLE", HOW_KEY, XRK_SCUTTLE, 0, S},
    [XRCMD_KAMIKAZE] = {"kamikaze", "KAMIKAZE", HOW_KEY, XRK_KAMIKAZE, 0, S},
    [XRCMD_HYPERSPACE] = {"hyperspace", "HYPERSPACE", HOW_KEY, XRK_J, 0, G},
    [XRCMD_MOVE] = {"move", "MOVE", HOW_KEY, XRK_MOVE, 0, S},
    [XRCMD_SENSORS] = {"sensors", "SENSORS MANAGER", HOW_KEY, XRK_SPACE, 0, G},
    [XRCMD_PAUSE] = {"pause", "PAUSE", HOW_KEY, XRK_P, 0, NEED_GAME | NEED_SINGLE},
    [XRCMD_MUSIC_PREVIOUS] = {"music_previous", "PREVIOUS TRACK", HOW_KEY, XRK_COMMA, 0, G},
    [XRCMD_MUSIC_NEXT] = {"music_next", "NEXT TRACK", HOW_KEY, XRK_PERIOD, 0, G},
    [XRCMD_ESC] = {"esc", "BACK", HOW_KEY, XRK_ESC, 0, 0},
    [XRCMD_GAME_MENU] = {"game_menu", "GAME MENU", HOW_CALL, 0, 0, G | NEED_NO_SCREEN},
};
#undef G
#undef S

static const TypeOfFormation cmdFormation[] = {
    DELTA_FORMATION, BROAD_FORMATION, DELTA3D_FORMATION, CLAW_FORMATION,
    WALL_FORMATION, SPHERE_FORMATION, CUSTOM_FORMATION,
};

static int isGroup(XrCmd id) { return id >= XRCMD_GROUP_0 && id <= XRCMD_GROUP_9; }

const char *xrcmdName(XrCmd id)
{
    return (unsigned)id < XRCMD_COUNT ? cmds[id].name : "?";
}

const char *xrcmdLabel(XrCmd id)
{
    return (unsigned)id < XRCMD_COUNT ? cmds[id].label : "?";
}

int xrcmdFind(const char *name)
{
    if (isdigit((unsigned char)name[0]))
    {
        int n = atoi(name);
        return n >= 0 && n < XRCMD_COUNT ? n : -1;
    }
    for (int i = 0; i < XRCMD_COUNT; i++)
    {
        if (strcmp(cmds[i].name, name) == 0) return i;
    }
    return -1;
}

// The quick save gpQuickLoad would load (gpQuickSetup's choice, without its side effects).
// Skirmish games save elsewhere: assume there is one.
static int quickSaveExists(void)
{
    char filename[256];
    if (!singlePlayerGame) return 1;
    snprintf(filename, sizeof(filename), "%sQuick Save",     // GamePick.c QuickSaveName
             tutorial == TUTORIAL_ONLY ? TutorialSavedGamesPath : SinglePlayerSavedGamesPath);
    return fileExists(filename, FF_UserSettingsPath);
}

int xrcmdAvailable(XrCmd id, unsigned mods)
{
    if ((unsigned)id >= XRCMD_COUNT) return 0;
    unsigned needs = cmds[id].needs;
    if ((needs & NEED_GAME) && (!gameIsRunning || nisIsRunning || mrDisabled || playPackets)) return 0;
    if ((needs & NEED_SINGLE) && multiPlayerGame) return 0;
    if ((needs & NEED_NO_SCREEN) && feStack[feStackIndex].screen != NULL) return 0;
    if ((needs & NEED_SELECTION) && selSelected.numShips == 0) return 0;
    if ((needs & NEED_FORMATION) && selSelected.numShips < MIN_SHIPS_IN_FORMATION) return 0;
    if (isGroup(id))
    {   // Ctrl: assign the selection; otherwise the group must have ships
        if (mods & XRCMD_MOD_CTRL) return selSelected.numShips > 0;
        return selHotKeyGroup[id - XRCMD_GROUP_0].numShips > 0;
    }
    if (id == XRCMD_QUICK_LOAD) return quickSaveExists();
    return 1;
}

int xrcmdState(XrCmd id)
{
    if (isGroup(id)) return gameIsRunning ? selHotKeyGroup[id - XRCMD_GROUP_0].numShips : 0;
    if (id == XRCMD_TACTICAL_OVERLAY) return mrDrawTactical ? 1 : 0;
    if (!gameIsRunning || selSelected.numShips == 0) return 0;
    if (id >= XRCMD_FORMATION_DELTA && id <= XRCMD_FORMATION_PICKET)
    {
        if (selSelected.numShips < MIN_SHIPS_IN_FORMATION) return 0;
        TypeOfFormation f = clSelectionAlreadyInFormation(&universe.mainCommandLayer, (SelectCommand *)&selSelected);
        return f == cmdFormation[id - XRCMD_FORMATION_DELTA];
    }
    if (id >= XRCMD_TACTICS_EVASIVE && id <= XRCMD_TACTICS_AGGRESSIVE)
    {
        return selSelected.ShipPtr[0]->tacticstype == (TacticsType)(Evasive + (id - XRCMD_TACTICS_EVASIVE));
    }
    return 0;
}

static void tapModifiers(unsigned mods)
{
    if (mods & XRCMD_MOD_SHIFT) xrcmdKeyTap(XRK_SHIFT);
    if (mods & XRCMD_MOD_CTRL) xrcmdKeyTap(XRK_CTRL);
    if (mods & XRCMD_MOD_ALT) xrcmdKeyTap(XRK_ALT);
}

int xrcmdRun(XrCmd id, unsigned mods)
{
    if ((unsigned)id >= XRCMD_COUNT) return 0;
    const CmdInfo *c = &cmds[id];
    mods |= c->mods;
    printf("xrcmd: %s%s%s%s (%s)\n", c->name,
           mods & XRCMD_MOD_CTRL ? "+ctrl" : "", mods & XRCMD_MOD_SHIFT ? "+shift" : "",
           mods & XRCMD_MOD_ALT ? "+alt" : "", xrcmdAvailable(id, mods) ? "available" : "not available");
    if (c->how == HOW_CALL)
    {   // on the main thread, between tasks (main.c HandleEvent -> xrcmdUserEvent)
        SDL_Event e;
        SDL_zero(e);
        e.user.type = SDL_USEREVENT;
        e.user.code = XRCMD_USER_EVENT_CODE;
        e.user.data1 = (void *)(intptr_t)id;
        return SDL_PushEvent(&e) == 1;
    }
    if (xrcmdKeyDown((XrKey)c->key))
    {   // already down (held, or a tap still running): release first so this is a new press
        keyTapFrames[c->key] = 0;
        setKey((XrKey)c->key, 0);
    }
    tapModifiers(mods);     // modifiers go down first
    xrcmdKeyTap((XrKey)c->key);
    return xrcmdKeyDown((XrKey)c->key);
}

void xrcmdKeyEvent(const SDL_KeyboardEvent *e)
{
    if (e->type == SDL_KEYDOWN && e->keysym.scancode == SDL_SCANCODE_CAPSLOCK && capsPending > 0)
    {   // A real CapsLock press toggles the keyboard's caps lock state, which the tactical
        // overlay follows every frame when bound to CapsLock (mrTacticalOverlayState).
        // A synthesized one doesn't (and SDL_SetModState doesn't last: the Mac re-reads the
        // OS state), so we keep our own toggle, flipped when the game gets the key. Ours are
        // counted, not marked: sdl2-compat drops keysym.unused.
        capsPending--;
        capsToggle ^= 1;
    }
}

int xrcmdCapsLockToggle(void)
{
    return capsToggle;
}

void xrcmdUserEvent(const SDL_UserEvent *e)
{
    XrCmd id = (XrCmd)(intptr_t)e->data1;
    switch (id)
    {
        case XRCMD_QUICK_SAVE:
            if (xrcmdAvailable(id, 0))
            {
                printf("xrcmd: quick save -> %s\n", gpQuickSave() ? "ok" : "failed");
            }
            else printf("xrcmd: quick save not available now\n");
            break;
        case XRCMD_QUICK_LOAD:
            if (xrcmdAvailable(id, 0))
            {
                printf("xrcmd: quick load\n");
                (void)gpQuickLoad();
            }
            else printf("xrcmd: quick load not available now (no quick save, or no game)\n");
            break;
        case XRCMD_GAME_MENU:
            if (xrcmdAvailable(id, 0))
            {
                printf("xrcmd: game menu\n");
                if (piePointSpecMode != PSM_Idle) piePointModeOnOff();     // a move being given is cancelled, as by Esc
                mrGameMenuStart();
            }
            else printf("xrcmd: game menu not available now\n");
            break;
        default:
            break;
    }
}

/*-----------------------------------------------------------------------------
    Debug trigger: "name[+ctrl][+shift][+alt]" or "number[+...]"
-----------------------------------------------------------------------------*/
static void debugRun(const char *spec)
{
    char name[64];
    unsigned mods = 0;
    size_t n = strcspn(spec, "+# \t\r\n");     // "#n" suffix: repeat a property value
    if (n == 0 || n >= sizeof(name)) return;
    memcpy(name, spec, n);
    name[n] = 0;
    if (strcmp(name, "wait") == 0) return;
    if (strcmp(name, "tut_images") == 0)
    {   // T-2 check: show these tutorial images now ("tut_images Tut_Key_Ctrl,Tut_Mouse_Lbandbox")
        static char images[64];
        snprintf(images, sizeof(images), "%s", spec + n + strspn(spec + n, " \t"));
        images[strcspn(images, "#")] = 0;      // a "#n" suffix only makes the property change
        if (tutorial != TUTORIAL_ONLY || !gameIsRunning)
        {
            printf("xrcmd: tut_images: not in the tutorial\n");
            return;
        }
        printf("xrcmd: tut_images '%s'\n", images);
        tutShowImages(images);
        return;
    }
    if (strcmp(name, "tut_help") == 0)
    {   // tutorial test: the text for "tut_help 0" controllers, 1 hands with microgestures, 2 hands
        // without, -1 automatic
        char value[8];
        snprintf(value, sizeof(value), "%s", spec + n + strspn(spec + n, " \t"));
        value[strcspn(value, "# ")] = 0;
        xrHelpOverride(value);
        return;
    }
    if (strcmp(name, "tut_next") == 0)
    {   // tutorial test: as if the Next button was clicked (only while it is shown)
        printf("xrcmd: tut_next: %s\n", tutNextButtonPress() ? "clicked" : "no Next button shown");
        return;
    }
    if (strcmp(name, "tut_goto") == 0)
    {   // tutorial test: jump the tutorial script to a state ("tut_goto LessonTitleMove"); only
        // the script moves on, the ships and screens earlier steps set up are not made
        char state[64];
        snprintf(state, sizeof(state), "%s", spec + n + strspn(spec + n, " \t"));
        state[strcspn(state, "#")] = 0;         // a "#n" suffix only makes the property change
        if (tutorial != TUTORIAL_ONLY || !gameIsRunning || !state[0])
        {
            printf("xrcmd: tut_goto: not in the tutorial, or no state given\n");
            return;
        }
        // what the state we leave showed: a state hides its own text and buttons only when
        // its watch moves on, which the jump skips
        tutHideText();
        tutHideNextButton();
        tutHideBackButton();
        tutHideImages();
        tutRemoveAllPointers();
        kasDebugJumpRequest("Tutorial10", state);
        return;
    }
    if (strcmp(name, "tut_mute_check") == 0)
    {   // T-3 check: run every fleet command tutorial event number through the mute table
        int muted = 0;
        for (int e = 0; e <= SPEECH_EVENT_MASK; e++)
            muted += tutVoiceMuted(e + SPEECH_ACTOR_FLEET_COMMAND + SPEECH_TYPE_TUTORIAL) ? 1 : 0;
        printf("xrcmd: tut_mute_check: %d tutorial lines muted\n", muted);
        return;
    }
    if (strcmp(name, "fe_click") == 0)
    {   // front-end test: click a named button of the current front-end screen as the mouse
        // would ("fe_click Gameplay_Options-TO-Keyboard"; names from the HW_FE_DUMP dump)
        char atomName[96];
        fescreen *screen = feStackIndex >= 0 ? feStack[feStackIndex].screen : NULL;
        featom *atom;
        snprintf(atomName, sizeof(atomName), "%s", spec + n + strspn(spec + n, " \t"));
        atomName[strcspn(atomName, "#\r\n")] = 0;
        atom = feAtomFindInScreen(screen, atomName);
        if (atom == NULL || atom->region == NULL)
        {
            printf("xrcmd: fe_click: no button '%s' in screen '%s'\n", atomName, screen ? screen->name : "(none)");
            return;
        }
        printf("xrcmd: fe_click '%s' in screen '%s'\n", atomName, screen->name);
        feButtonProcess((regionhandle)atom->region, (smemsize)atom, CM_ButtonClick, 0);
        return;
    }
    if (strcmp(name, "screenshot") == 0)
    {   // the game's own screenshot (ScreenShots/ in the data directory), at the end of the frame
        rndTakeScreenshot = TRUE;
        return;
    }
    if (strcmp(name, "state") == 0)
    {   // what the commands changed, for tests
        char groups[128] = "";
        for (int g = 0; g < 10; g++)
        {
            int n = xrcmdState((XrCmd)(XRCMD_GROUP_0 + g));
            if (n > 0) snprintf(groups + strlen(groups), sizeof(groups) - strlen(groups), " %d:%d", g, n);
        }
        int formation = -1, tactics = -1;
        for (int i = XRCMD_FORMATION_DELTA; i <= XRCMD_FORMATION_PICKET; i++)
            if (xrcmdState((XrCmd)i)) formation = i;
        for (int i = XRCMD_TACTICS_EVASIVE; i <= XRCMD_TACTICS_AGGRESSIVE; i++)
            if (xrcmdState((XrCmd)i)) tactics = i;
        printf("xrcmd: state: game %d selected %d groups%s formation %s tactics %s overlay %d quickload %d"
               " keys F=%d M=%d Z=%d Tab=%d\n",
               (int)gameIsRunning, gameIsRunning ? (int)selSelected.numShips : 0, groups[0] ? groups : " none",
               formation >= 0 ? cmds[formation].label : "-", tactics >= 0 ? cmds[tactics].label : "-",
               xrcmdState(XRCMD_TACTICAL_OVERLAY), xrcmdAvailable(XRCMD_QUICK_LOAD, 0),
               (int)keyScancode(XRK_FOCUS), (int)keyScancode(XRK_MOVE), (int)keyScancode(XRK_SHIP_SPECIAL),
               (int)keyScancode(XRK_NEXT_FORMATION));
        return;
    }
    if (strstr(spec + n, "+ctrl")) mods |= XRCMD_MOD_CTRL;
    if (strstr(spec + n, "+shift")) mods |= XRCMD_MOD_SHIFT;
    if (strstr(spec + n, "+alt")) mods |= XRCMD_MOD_ALT;
    int id = xrcmdFind(name);
    if (id < 0)
    {
        printf("xrcmd: unknown command '%s'\n", name);
        return;
    }
    printf("xrcmd: debug trigger '%s'\n", spec);
    xrcmdRun((XrCmd)id, mods);
}

#define DEBUG_QUEUE 64
static char debugQueue[DEBUG_QUEUE][64];
static int debugQueueHead, debugQueueCount;

static void debugPoll(void)
{
    static Uint32 next;
    Uint32 now = SDL_GetTicks();
    if (now < next) return;
    next = now + 500;

    if (debugQueueCount > 0)
    {   // one queued line per poll
        debugRun(debugQueue[debugQueueHead]);
        debugQueueHead = (debugQueueHead + 1) % DEBUG_QUEUE;
        debugQueueCount--;
    }

    const char *data = getenv("HW_Data");
    char path[1024];
    snprintf(path, sizeof(path), "%s/xrcmd", data ? data : ".");
    FILE *f = fopen(path, "r");
    if (f != NULL)
    {
        char line[64];
        while (fgets(line, sizeof(line), f) != NULL && debugQueueCount < DEBUG_QUEUE)
        {
            if (line[0] == '\n' || line[0] == '#') continue;
            line[strcspn(line, "\r\n")] = 0;
            strcpy(debugQueue[(debugQueueHead + debugQueueCount) % DEBUG_QUEUE], line);
            debugQueueCount++;
        }
        fclose(f);
        unlink(path);
        printf("xrcmd: %d debug command(s) queued from %s\n", debugQueueCount, path);
    }

#ifdef __ANDROID__
    {   // adb shell setprop debug.hw.xrcmd <spec>: runs when the value changes
        static char last[PROP_VALUE_MAX];
        static int first = 1;
        char value[PROP_VALUE_MAX] = "";
        __system_property_get("debug.hw.xrcmd", value);
        if (strcmp(value, last) != 0)
        {
            strcpy(last, value);
            if (!first && value[0] != 0) debugRun(value);   // a value left from before launch doesn't run
        }
        first = 0;
    }
#endif
}

void xrcmdFrame(void)
{
    tickTaps();
    debugPoll();
}
