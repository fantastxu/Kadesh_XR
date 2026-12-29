#ifndef ___XRCMD_H
#define ___XRCMD_H

/*=============================================================================
    xrcmd: the command layer between controller UI (the XR controls in xr.c, the
    radial menu, later voice) and the game (Docs/controller-ui-plan.md 3.5).

    Two layers:
    - Keys (XrKey): synthesized SDL key events, held or tapped. A key that is
      one of the game's rebindable commands (KeyBindings.c) is sent as the key
      the player bound to it, looked up when the key goes down.
    - Commands (XrCmd): what the player can ask for, each with how it reaches
      the game (keys + modifiers, or a direct call on the main thread) and an
      availability check. Commands go through the game's own key handling
      wherever possible, so tutorial flags, pause rules etc. still apply.

    Platform independent (SDL only): the Mac build has it too. Debug trigger,
    to fire a command by name ("xrcmd_name[+ctrl][+shift][+alt]", or its number):
    - a file <HW_Data>/xrcmd, one command per line, run one line every 0.5 s,
      deleted when read (a line "wait" skips a turn, "state" logs selection, groups,
      formation, tactics, overlay and the bound keys);
    - Android: system property debug.hw.xrcmd, run when its value changes (append
      "#n" to run the same command again, e.g. "group_3+ctrl#2").
=============================================================================*/

#include <SDL2/SDL_events.h>

// Keys we can hold or tap. Order doesn't matter; see xrKeys[] in xrcmd.c.
typedef enum
{
    XRK_SHIFT, XRK_CTRL, XRK_ALT, XRK_ESC, XRK_SPACE, XRK_P, XRK_LEFT, XRK_RIGHT,
    XRK_0, XRK_1, XRK_2, XRK_3, XRK_4, XRK_5, XRK_6, XRK_7, XRK_8, XRK_9,
    XRK_F2, XRK_F3, XRK_F4, XRK_F5, XRK_F6, XRK_F7, XRK_F8, XRK_F9, XRK_F10, XRK_F11,
    XRK_I, XRK_J, XRK_COMMA, XRK_PERIOD,
    // rebindable: sent as the key bound to the command (defaults in brackets)
    XRK_NEXT_FORMATION,     // [Tab]
    XRK_FOCUS,              // [F]
    XRK_MOVE,               // [M]
    XRK_SHIP_SPECIAL,       // [Z]
    XRK_SELECT_ALL_VISIBLE, // [E]
    XRK_TACTICAL_OVERLAY,   // [CapsLock]
    XRK_MOTHERSHIP,         // [Home]
    XRK_NEXT_TACTIC,        // []]
    XRK_PREVIOUS_TACTIC,    // [[]
    XRK_SCUTTLE,            // [S]
    XRK_KAMIKAZE,           // [K]
    XRK_CANCEL_ORDERS,      // [`]
    XRK_COUNT
} XrKey;

// Held state from the caller's input (e.g. a controller button), each frame.
// The key is down while held or while a tap is running.
void xrcmdKeyHold(XrKey k, int held);
// Press now, release a few frames later, like a real key press.
void xrcmdKeyTap(XrKey k);
int xrcmdKeyDown(XrKey k);
// Release every key (e.g. the system menu took input focus).
void xrcmdReleaseKeys(void);

// Modifiers for xrcmdRun: tapped together with the command's key. Modifiers already
// held (the controller's grip/trigger/X) apply as well, as on a keyboard.
enum { XRCMD_MOD_SHIFT = 1, XRCMD_MOD_CTRL = 2, XRCMD_MOD_ALT = 4 };

typedef enum
{
    // hot key groups: plain = select, +Ctrl = assign, +Shift = add to selection,
    // +Alt = select and focus
    XRCMD_GROUP_0, XRCMD_GROUP_1, XRCMD_GROUP_2, XRCMD_GROUP_3, XRCMD_GROUP_4,
    XRCMD_GROUP_5, XRCMD_GROUP_6, XRCMD_GROUP_7, XRCMD_GROUP_8, XRCMD_GROUP_9,
    XRCMD_GROUP_DELETE,         // Ctrl+`: delete the selected group
    XRCMD_SELECT_ALL_VISIBLE,   // E (again: select nothing)
    XRCMD_SELECT_NONE,          // Shift+`
    XRCMD_TACTICAL_OVERLAY,     // CapsLock
    XRCMD_FOCUS,                // F
    XRCMD_FOCUS_MOTHERSHIP,     // Home
    XRCMD_FOCUS_BACK,           // Alt+Left
    XRCMD_FOCUS_FORWARD,        // Alt+Right
    XRCMD_FORMATION_DELTA,      // F5 .. F11
    XRCMD_FORMATION_BROAD,
    XRCMD_FORMATION_X,
    XRCMD_FORMATION_CLAW,
    XRCMD_FORMATION_WALL,
    XRCMD_FORMATION_SPHERE,
    XRCMD_FORMATION_PICKET,
    XRCMD_FORMATION_NEXT,       // Tab
    XRCMD_FORMATION_PREVIOUS,   // Shift+Tab
    XRCMD_TACTICS_EVASIVE,      // F2 .. F4
    XRCMD_TACTICS_NEUTRAL,
    XRCMD_TACTICS_AGGRESSIVE,
    XRCMD_TACTICS_NEXT,         // ]
    XRCMD_TACTICS_PREVIOUS,     // [
    XRCMD_QUICK_SAVE,           // direct call (Shift+F6 would also set Broad formation)
    XRCMD_QUICK_LOAD,           // direct call (Shift+F7 would also set X formation)
    XRCMD_CANCEL_ORDERS,        // ` (undo)
    XRCMD_RETIRE,               // I
    XRCMD_SCUTTLE,              // S (the game asks to confirm)
    XRCMD_KAMIKAZE,             // K
    XRCMD_HYPERSPACE,           // J
    XRCMD_MOVE,                 // M
    XRCMD_SENSORS,              // Space
    XRCMD_PAUSE,                // P
    XRCMD_MUSIC_PREVIOUS,       // <
    XRCMD_MUSIC_NEXT,           // >
    XRCMD_ESC,                  // Esc: cancel / back / game menu (hand bindings, xrhands.c)
    XRCMD_GAME_MENU,            // direct call: the in-game menu (Esc would first clear a selection etc.)
    XRCMD_COUNT
} XrCmd;

// Issue a command. mods: XRCMD_MOD_*. Returns 1 if sent (the game may still ignore it,
// e.g. a tutorial step that doesn't allow it). Unavailable commands are sent anyway:
// availability is for highlighting, the game has the last word.
int xrcmdRun(XrCmd id, unsigned mods);
// Whether the command can do something now (for greying out menu items). mods matter
// for groups: plain/Alt need a non-empty group, Ctrl needs a selection.
int xrcmdAvailable(XrCmd id, unsigned mods);
// Current state, for highlighting: groups: ship count; formations: 1 if the selection is in
// it; tactics: 1 if the (first) selected ship uses it; tactical overlay: 1 if on; else 0.
int xrcmdState(XrCmd id);
const char *xrcmdName(XrCmd id);    // "group_3", "quick_save", ... (debug trigger names)
const char *xrcmdLabel(XrCmd id);   // English menu label
int xrcmdFind(const char *name);    // by name or number, -1 if unknown

// Once per frame (render task), before xr.c reads the controllers: runs taps and the
// debug trigger.
void xrcmdFrame(void);
// main.c HandleEvent: SDL_USEREVENT with code XRCMD_USER_EVENT_CODE (direct-call commands
// run here, on the main thread between tasks).
#define XRCMD_USER_EVENT_CODE 0x7872    // 'xr'
void xrcmdUserEvent(const SDL_UserEvent *e);
// main.c HandleEvent: every key event.
void xrcmdKeyEvent(const SDL_KeyboardEvent *e);
// Our synthesized CapsLock presses, as a toggle: utyCapsLockToggleState() XORs it in.
int xrcmdCapsLockToggle(void);

#endif
