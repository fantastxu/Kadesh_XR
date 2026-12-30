/*=============================================================================
    XRHANDS.C: game input from bare hands (Docs/hand-gesture-design.md,
    sections 2, 8, 13, 14 and 15; steps H1 to H4). See xrhands.h for the layers.

    Platform-neutral (no OpenXR types): the hand data comes from the data
    source (xrhandsrc.h, xrhand_openxr.c on Quest), the same one the H0
    recognition test (xrhand.c) reads.

    Binding file <data>/xr-hands.cfg: written with the defaults when missing,
    re-read when its size or time changes (polled twice a second). Lines:
        version = <n>               format of the file (CFG_VERSION)
        <input> = <action>          e.g. "modifier.index.hold = key:shift"
        disc.modifiers.<dir> = <held key or button>
        param.<name> = <number>
    Inputs are named by role (pointer. / modifier.), so left-handed mode needs
    no second table. Per-hand design (2026-12-15): each hand's defaults are its
    own controller's functions. Invalid lines are logged and ignored; inputs or
    actions of later steps are kept and listed but do nothing ("not implemented
    yet (Hn)"). A file of an older format is replaced if it is exactly that
    format's default text, otherwise kept with a warning.
    Two default tables: with microgestures (Quest) and without (defaultCfgNoMicro: no fist
    either, pinches move the camera), chosen by what the runtime offers (htSourceMicroOffered),
    never by the debug.hw.xrcaps override. A file that is exactly the other table's text was
    never edited and is replaced.

    Device per hand: the runtime's current interaction profile of that hand
    (hand_interaction_ext = bare hand). Whether each hand switches on its own
    (XR_META_simultaneous_hands_and_controllers) is the XR menu's MIX HANDS AND
    CONTROLLERS (xr.c, xr-settings.cfg "mixhands="), not this file. A hand
    around a controller produces no gestures: recognition is gated on the
    profile, not on tracking.

    Switches (Android system properties, re-read twice a second):
      debug.hw.handmicro "<hand> <name>"  inject a microgesture (pollDebugMicro)
      debug.hw.fistlog 1     log the fist recognizer's curls and palm orientation: near
                             misses, closes, opens (fistDiag; HW_FIST_LOG=1 on the Mac)
      debug.hw.handinput 0   bare hands never drive the game
                         1   automatic, from the profile (default)
                         2   both hands treated as bare whatever the profile
                             (tests with injected hands)
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <SDL2/SDL.h>

#ifdef __ANDROID__
#include <android/log.h>
#include <sys/system_properties.h>
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "HWXR", __VA_ARGS__)
#else
#define LOGI(...) (printf(__VA_ARGS__), printf("\n"))
#endif

#include "xrhand.h"
#include "xrhands.h"
#include "xrhelp.h"

#define CFG_NAME "xr-hands.cfg"
#define IMPLEMENTED_STEP 5          // inputs / actions of later steps are parsed but do nothing
#define CFG_VERSION 6              // 6: fist curl thresholds as parameters, on = mean > 0.88 and each > 0.80; 5: disc on the middle pinch, fist = zoom only (after the tutorial run); 4: H3/H4 (fist parameters); 3: H2 (micro_after_fist_ms 500); 2: per-hand defaults (2026-12-15); 1: H1 (no version line)

/*-----------------------------------------------------------------------------
    Inputs, actions, parameters
-----------------------------------------------------------------------------*/
enum { ROLE_POINTER, ROLE_MODIFIER, ROLE_COUNT };
static const char *roleName[ROLE_COUNT] = {"pointer", "modifier"};

enum { KIND_HOLD, KIND_TAP, KIND_DRAG, KIND_DEPTH };
static const char *kindName[] = {"hold", "tap", "drag", "depth"};

enum
{
    IN_INDEX_HOLD, IN_INDEX_TAP, IN_MIDDLE_HOLD, IN_MIDDLE_TAP, IN_INDEX_DRAG, IN_MIDDLE_DRAG, IN_FIST_DRAG,
    IN_FIST_DEPTH, IN_MIDDLE_DEPTH, IN_PALM_UP,
    IN_MICRO_TAP, IN_MICRO_SWIPE_LEFT, IN_MICRO_SWIPE_RIGHT, IN_MICRO_SWIPE_FORWARD, IN_MICRO_SWIPE_BACK,
    IN_COUNT
};
static const struct { const char *name; int kind; int step; } inputInfo[IN_COUNT] = {
    [IN_INDEX_HOLD]          = {"index.hold",          KIND_HOLD, 1},
    [IN_INDEX_TAP]           = {"index.tap",           KIND_TAP,  2},   // quick pinch
    [IN_MIDDLE_HOLD]         = {"middle.hold",         KIND_HOLD, 1},
    [IN_MIDDLE_TAP]          = {"middle.tap",          KIND_TAP,  2},
    // A pinch held and moved in the plane facing the head (2026-12-15, after the tutorial run):
    // takes disc:modifiers (the plane is fixed when the pinch closes, the disc ends when it
    // opens; a pinch without a drag does nothing but that finger's hold, if any, which is
    // released once a sector is picked) or camera:grab (orbit, pinchCamera; a pinch
    // without a drag gives that finger's hold action as a click when it opens).
    [IN_INDEX_DRAG]          = {"index.drag",          KIND_DRAG,  3},
    [IN_MIDDLE_DRAG]         = {"middle.drag",         KIND_DRAG,  3},
    // A fist moved in the plane facing the head (fist.drag) or toward / away from the body
    // (fist.depth). With both bound on one hand, the fist's first clear movement direction
    // picks one of them, locked until the fist opens (H3); with only fist.depth bound (the
    // modifier default since format 5) only the depth component counts, in-plane motion does
    // nothing.
    [IN_FIST_DRAG]           = {"fist.drag",           KIND_DRAG,  3},
    [IN_FIST_DEPTH]          = {"fist.depth",          KIND_DEPTH, 3},
    // A middle pinch pushed / pulled: camera:zoom (pinchCamera). No hold or drag next to it.
    [IN_MIDDLE_DEPTH]        = {"middle.depth",        KIND_DEPTH, 3},
    [IN_PALM_UP]             = {"palm_up",             KIND_HOLD, 5},
    [IN_MICRO_TAP]           = {"micro.tap",           KIND_TAP,  2},
    [IN_MICRO_SWIPE_LEFT]    = {"micro.swipe_left",    KIND_TAP,  2},
    [IN_MICRO_SWIPE_RIGHT]   = {"micro.swipe_right",   KIND_TAP,  2},
    [IN_MICRO_SWIPE_FORWARD] = {"micro.swipe_forward", KIND_TAP,  2},
    [IN_MICRO_SWIPE_BACK]    = {"micro.swipe_back",    KIND_TAP,  2},
};

// The modifier disc's sectors (H3), clockwise from up.
#define SECTOR_COUNT 8
static const char *sectorName[SECTOR_COUNT] = {"up", "up_right", "right", "down_right", "down", "down_left",
                                               "left", "up_left"};

enum { ACT_NONE, ACT_KEY, ACT_BUTTON, ACT_CMD, ACT_DISC, ACT_CAMERA };
enum { DISC_MODIFIERS, DISC_COMMANDS };
enum { CAMERA_GRAB, CAMERA_ZOOM };
#define ACTION_KEYS 4

typedef struct
{
    int type;                       // ACT_*
    int keyCount;
    XrKey keys[ACTION_KEYS];        // ACT_KEY: held together (key:ctrl+alt)
    int button;                     // ACT_BUTTON: 0 left, 1 right
    XrCmd cmd;                      // ACT_CMD
    int disc;                       // ACT_DISC: DISC_*
    int camera;                     // ACT_CAMERA: CAMERA_GRAB (orbit) or CAMERA_ZOOM
    int step;                       // implemented in step Hn (1 = now)
    int line;                       // line in the file (0: built-in)
    char text[48];                  // as written, for the log
} Action;

static Action binding[ROLE_COUNT][IN_COUNT];
static Action sector[SECTOR_COUNT];

// Key names for key: (rebindable game commands are sent as the key the player bound them to).
static const struct { const char *name; XrKey key; } keyNames[] = {
    {"shift", XRK_SHIFT}, {"ctrl", XRK_CTRL}, {"alt", XRK_ALT}, {"esc", XRK_ESC}, {"space", XRK_SPACE},
    {"p", XRK_P}, {"left", XRK_LEFT}, {"right", XRK_RIGHT},
    {"0", XRK_0}, {"1", XRK_1}, {"2", XRK_2}, {"3", XRK_3}, {"4", XRK_4}, {"5", XRK_5}, {"6", XRK_6},
    {"7", XRK_7}, {"8", XRK_8}, {"9", XRK_9},
    {"f2", XRK_F2}, {"f3", XRK_F3}, {"f4", XRK_F4}, {"f5", XRK_F5}, {"f6", XRK_F6}, {"f7", XRK_F7},
    {"f8", XRK_F8}, {"f9", XRK_F9}, {"f10", XRK_F10}, {"f11", XRK_F11},
    {"i", XRK_I}, {"j", XRK_J}, {"comma", XRK_COMMA}, {"period", XRK_PERIOD},
    // rebindable commands, by their default key
    {"tab", XRK_NEXT_FORMATION}, {"f", XRK_FOCUS}, {"m", XRK_MOVE}, {"z", XRK_SHIP_SPECIAL},
    {"e", XRK_SELECT_ALL_VISIBLE}, {"capslock", XRK_TACTICAL_OVERLAY}, {"home", XRK_MOTHERSHIP},
    {"rbracket", XRK_NEXT_TACTIC}, {"lbracket", XRK_PREVIOUS_TACTIC}, {"s", XRK_SCUTTLE},
    {"k", XRK_KAMIKAZE}, {"backquote", XRK_CANCEL_ORDERS},
};

typedef struct { const char *name; float value, def; } Param;
enum
{
    P_QUICK_PINCH_MS, P_DISC_DRAG_CM, P_PALM_UP_MS, P_MICRO_AFTER_FIST_MS,
    P_INDEX_ON, P_INDEX_OFF, P_MIDDLE_ON, P_MIDDLE_OFF, P_INDEX_ON_CM, P_INDEX_OFF_CM, P_MIDDLE_ON_CM,
    P_MIDDLE_OFF_CM, P_PINCH_STEADY_MS, P_TRACK_SETTLE_MS,
    P_FIST_DECIDE_CM, P_GRAB_DEADZONE_CM, P_ZOOM_CM_PER_DOUBLE, P_DISC_SHOW_MS, P_MICRO_REPEAT_MS,
    P_INDEX_OFF_DRAG, P_MIDDLE_OFF_DRAG, P_FIST_ON_MEAN, P_FIST_ON_MIN, P_FIST_OFF_MIDDLE, P_FIST_OFF_OTHERS,
    P_PINCH_DEADZONE_CM, P_PALM_UP_ON, P_PALM_UP_OFF, P_MICRO_STILL_CM, P_COUNT
};
static Param param[P_COUNT] = {
    [P_QUICK_PINCH_MS]      = {"quick_pinch_ms", 370, 370},     // H0: p90 305 ms, max 334 ms
    [P_DISC_DRAG_CM]        = {"disc_drag_cm", 8, 8},
    [P_PALM_UP_MS]          = {"palm_up_ms", 200, 200},
    [P_MICRO_AFTER_FIST_MS] = {"micro_after_fist_ms", 500, 500}, // after the hand was open (H0: false taps 306-376 ms)
    [P_INDEX_ON]            = {"index_pinch_on", 0.83f, 0.83f}, // runtime pinch strength (H0)
    [P_INDEX_OFF]           = {"index_pinch_off", 0.75f, 0.75f},
    [P_MIDDLE_ON]           = {"middle_pinch_on", 0.61f, 0.61f},
    [P_MIDDLE_OFF]          = {"middle_pinch_off", 0.58f, 0.58f},
    [P_INDEX_ON_CM]         = {"index_pinch_on_cm", 2.1f, 2.1f}, // fallback: thumb-tip distance
    [P_INDEX_OFF_CM]        = {"index_pinch_off_cm", 2.8f, 2.8f},
    [P_MIDDLE_ON_CM]        = {"middle_pinch_on_cm", 2.5f, 2.5f},
    [P_MIDDLE_OFF_CM]       = {"middle_pinch_off_cm", 3.2f, 3.2f},
    [P_PINCH_STEADY_MS]     = {"pinch_steady_ms", 100, 100},    // ray held still after a pinch closes, 0 off
    [P_TRACK_SETTLE_MS]     = {"track_settle_ms", 150, 150},    // a pinch closed this soon after tracking starts: ignored until released
    [P_FIST_DECIDE_CM]      = {"fist_decide_cm", 3, 3},         // modifier fist: disc (in plane) or zoom (depth) decided here
    [P_GRAB_DEADZONE_CM]    = {"grab_deadzone_cm", 2, 2},       // pointer fist: no camera motion within this
    [P_ZOOM_CM_PER_DOUBLE]  = {"zoom_cm_per_double", 10, 10},   // zoom: this much toward the head = x2 closer
    [P_DISC_SHOW_MS]        = {"disc_show_ms", 300, 300},       // disc shown after the fist / pinch was held this long (0: when moved)
    [P_MICRO_REPEAT_MS]     = {"micro_repeat_ms", 350, 350},    // the same microgesture again this soon: taken as one (tutorial run: a 188 ms double)
    [P_INDEX_OFF_DRAG]      = {"index_pinch_off_drag", 0.60f, 0.60f},   // off threshold while that pinch drives a disc
    [P_MIDDLE_OFF_DRAG]     = {"middle_pinch_off_drag", 0.45f, 0.45f},  // (the hand moves: keep the pinch through the drag)
    [P_FIST_ON_MEAN]        = {"fist_on_mean", 0.88f, 0.88f},   // fist: mean curl of the four fingers above this ...
    [P_FIST_ON_MIN]         = {"fist_on_min", 0.80f, 0.80f},    // ... and every finger above this (real hands 2026-12-15)
    [P_FIST_OFF_MIDDLE]     = {"fist_off_middle", 0.80f, 0.80f}, // fist ends: middle below this ...
    [P_FIST_OFF_OTHERS]     = {"fist_off_others", 0.70f, 0.70f}, // ... or the mean of index, ring, little below this
    [P_PINCH_DEADZONE_CM]   = {"pinch_deadzone_cm", 2.5f, 2.5f}, // pinch drag = camera:grab: within this it is a click, beyond it orbits
    [P_PALM_UP_ON]          = {"palm_up_on", 0.70f, 0.70f},     // palm up: cosine of its tilt from level, above this ...
    [P_PALM_UP_OFF]         = {"palm_up_off", 0.59f, 0.59f},    // ... until below this
    [P_MICRO_STILL_CM]      = {"micro_still_cm", 1.2f, 1.2f},  // a microgesture ends a fist drag if the palm moved less in the last MICRO_STILL_MS
};
#define PARAM(p) (param[p].value)

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverlength-strings"   // (format 6 passed 4095 characters)
static const char defaultCfg[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag (in the plane facing the head): index.drag middle.drag (pinch held), fist.drag\n"
    "#   depth: fist.depth (fist pushed / pulled; with fist.drag also bound the first clear\n"
    "#   movement picks one, else in-plane motion does nothing)\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: hold: key, button, command or disc; tap: command; index/middle.drag: disc:modifiers\n"
    "# (that finger's hold then ignored); fist.drag: camera:grab or disc:modifiers; fist.depth:\n"
    "# camera:zoom; disc sectors: keys or buttons. Index + middle pinch at once: the first counts.\n"
    "# Fixed: the pointer ray, the menu gesture (left palm facing the head + pinch).\n"
    "\n"
    "version = 6\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.middle.drag         = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.middle.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "disc.modifiers.left          = key:f\n"
    "disc.modifiers.right         = key:m\n"
    "disc.modifiers.down_right    = key:tab\n"
    "\n"
    "# tuning\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 500   # ignored while the hand is open and this long after\n"
    "param.micro_repeat_ms        = 350   # the same one again within this: taken as one\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.index_pinch_off_drag   = 0.60  # off while that pinch drives the disc\n"
    "param.middle_pinch_off_drag  = 0.45\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n"
    "param.fist_decide_cm         = 3\n"
    "param.grab_deadzone_cm       = 2\n"
    "param.zoom_cm_per_double     = 10\n"
    "param.disc_show_ms           = 300\n"
    "# fist on: mean curl of the 4 fingers > on_mean, each > on_min; off: middle < off_middle\n"
    "# or mean of index/ring/little < off_others\n"
    "param.fist_on_mean           = 0.88\n"
    "param.fist_on_min            = 0.80\n"
    "param.fist_off_middle        = 0.80\n"
    "param.fist_off_others        = 0.70\n";

// The defaults for a device without microgestures (Aura, 2026-12-28: a real fist with the back of
// the hand up measures the same curls as a relaxed hand, pinches are reliable). Same format.
static const char defaultCfgNoMicro[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   (this device reports no microgestures: the micro.* inputs never fire)\n"
    "#   drag (in the plane facing the head): index.drag middle.drag (pinch held), fist.drag\n"
    "#   depth: fist.depth (fist pushed / pulled; with fist.drag also bound the first clear\n"
    "#   movement picks one, else in-plane motion does nothing), middle.depth (pinch pushed / pulled)\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: hold: key, button, command or disc; tap: command; index/middle.drag: disc:modifiers\n"
    "# (that finger's hold is released when a sector is picked) or camera:grab (its hold then is a\n"
    "# click, given when the pinch opens without having moved); middle.depth: camera:zoom (without\n"
    "# a hold or drag on that finger); fist.drag: camera:grab or disc:modifiers; fist.depth:\n"
    "# camera:zoom; disc sectors: keys or buttons. Index + middle pinch at once: the first counts.\n"
    "# Fixed: the pointer ray, the menu gesture (left palm facing the head + pinch).\n"
    "\n"
    "version = 6\n"
    "\n"
    "# Middle pinch = camera on both hands. No fist bindings: a fist can't be told from a relaxed\n"
    "# hand here. The disc has what microgestures do elsewhere (move, focus, next formation).\n"
    "\n"
    "# pointer hand\n"
    "pointer.index.hold           = button:left\n"
    "pointer.middle.hold          = button:right          # pinched and opened without moving\n"
    "pointer.middle.drag          = camera:grab           # held and moved: orbit\n"
    "\n"
    "# modifier hand\n"
    "modifier.index.hold          = key:shift             # until the disc picks a sector\n"
    "modifier.index.drag          = disc:modifiers        # held and moved (not after a pointer pinch\n"
    "                                                     # or in move mode: Shift is in use then)\n"
    "modifier.middle.depth        = camera:zoom           # pushed / pulled\n"
    "modifier.middle.tap          = cmd:sensors           # pinched and opened without moving\n"
    "modifier.palm_up             = disc:commands         # radial menu\n"
    "\n"
    "# modifier disc (modifier.index.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.right         = key:m                 # move\n"
    "disc.modifiers.down_right    = key:tab               # next formation\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.left          = key:f                 # focus\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning (pinch strengths measured on the XREAL Aura 2026-12-28: a relaxed hand reaches 0.95\n"
    "# index / 0.73 middle, a real pinch 1.00; quick middle pinches take 430-780 ms)\n"
    "param.quick_pinch_ms         = 900\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.palm_up_on             = 0.87  # cosine of the palm's tilt from level (30 deg): a palm\n"
    "param.palm_up_off            = 0.70  # facing the head for the menu gesture is not palm up\n"
    "param.micro_after_fist_ms    = 500   # ignored while the hand is open and this long after\n"
    "param.micro_repeat_ms        = 350   # the same one again within this: taken as one\n"
    "param.index_pinch_on         = 0.97\n"
    "param.index_pinch_off        = 0.85\n"
    "param.middle_pinch_on        = 0.95\n"
    "param.middle_pinch_off       = 0.80\n"
    "param.index_pinch_off_drag   = 0.75  # off while that pinch drives the disc or camera\n"
    "param.middle_pinch_off_drag  = 0.75\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n"
    "param.pinch_deadzone_cm      = 2.5   # middle.drag = camera:grab: moved less = click, more = orbit\n"
    "param.fist_decide_cm         = 3     # also middle.depth: pushed / pulled this far = zoom\n"
    "param.grab_deadzone_cm       = 2\n"
    "param.zoom_cm_per_double     = 10\n"
    "param.disc_show_ms           = 300\n"
    "# fist on: mean curl of the 4 fingers > on_mean, each > on_min; off: middle < off_middle\n"
    "# or mean of index/ring/little < off_others\n"
    "param.fist_on_mean           = 0.88\n"
    "param.fist_on_min            = 0.80\n"
    "param.fist_off_middle        = 0.80\n"
    "param.fist_off_others        = 0.70\n";

// Format 6 as first released: without move, focus and next formation on the disc.
static const char defaultCfgV6a[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag (in the plane facing the head): index.drag middle.drag (pinch held), fist.drag\n"
    "#   depth: fist.depth (fist pushed / pulled; with fist.drag also bound the first clear\n"
    "#   movement picks one, else in-plane motion does nothing)\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: hold: key, button, command or disc; tap: command; index/middle.drag: disc:modifiers\n"
    "# (that finger's hold then ignored); fist.drag: camera:grab or disc:modifiers; fist.depth:\n"
    "# camera:zoom; disc sectors: keys or buttons. Index + middle pinch at once: the first counts.\n"
    "# Fixed: the pointer ray, the menu gesture (left palm facing the head + pinch).\n"
    "\n"
    "version = 6\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.middle.drag         = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.middle.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 500   # ignored while the hand is open and this long after\n"
    "param.micro_repeat_ms        = 350   # the same one again within this: taken as one\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.index_pinch_off_drag   = 0.60  # off while that pinch drives the disc\n"
    "param.middle_pinch_off_drag  = 0.45\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n"
    "param.fist_decide_cm         = 3\n"
    "param.grab_deadzone_cm       = 2\n"
    "param.zoom_cm_per_double     = 10\n"
    "param.disc_show_ms           = 300\n"
    "# fist on: mean curl of the 4 fingers > on_mean, each > on_min; off: middle < off_middle\n"
    "# or mean of index/ring/little < off_others\n"
    "param.fist_on_mean           = 0.88\n"
    "param.fist_on_min            = 0.80\n"
    "param.fist_off_middle        = 0.80\n"
    "param.fist_off_others        = 0.70\n";
#pragma GCC diagnostic pop

// The format 5 defaults, exactly as written then: a file equal to this was never edited and is
// replaced by the current defaults (format 6: the fist curl thresholds became parameters, new on rule).
static const char defaultCfgV5[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag (in the plane facing the head): index.drag middle.drag (pinch held), fist.drag\n"
    "#   depth: fist.depth (fist pushed / pulled; with fist.drag also bound the first clear\n"
    "#   movement picks one, else in-plane motion does nothing)\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: hold: key, button, command or disc; tap: command; index/middle.drag: disc:modifiers\n"
    "# (that finger's hold then ignored); fist.drag: camera:grab or disc:modifiers; fist.depth:\n"
    "# camera:zoom; disc sectors: keys or buttons. Index + middle pinch at once: the first counts.\n"
    "# Fixed: the pointer ray, the menu gesture (left palm facing the head + pinch).\n"
    "\n"
    "version = 5\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.middle.drag         = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.middle.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 500   # ignored while the hand is open and this long after\n"
    "param.micro_repeat_ms        = 350   # the same one again within this: taken as one\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.index_pinch_off_drag   = 0.60  # off while that pinch drives the disc\n"
    "param.middle_pinch_off_drag  = 0.45\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n"
    "param.fist_decide_cm         = 3\n"
    "param.grab_deadzone_cm       = 2\n"
    "param.zoom_cm_per_double     = 10\n"
    "param.disc_show_ms           = 300\n";

// The H3/H4 defaults (format 4), exactly as written then: a file equal to this was never edited and
// is replaced by the current defaults (format 5: the modifier disc moved to the middle pinch).
static const char defaultCfgV4[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag: fist.drag (fist moved in the plane facing the head)\n"
    "#   depth: fist.depth (fist pushed forward / pulled back). With fist.drag and fist.depth both\n"
    "#   bound on one hand, the fist's first clear movement picks one, kept until the fist opens.\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: a hold input takes a key, button, command or disc; a tap input only a command;\n"
    "# fist.drag camera:grab or disc:modifiers; fist.depth camera:zoom; the disc's sectors only\n"
    "# keys or buttons. Fixed, not bindable: the pointer ray, the system menu gesture (left palm\n"
    "# facing the head + pinch). Mixing hands and controllers: XR menu > CONTROLS.\n"
    "\n"
    "version = 4\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.fist.drag           = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.fist.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning (quick_pinch_ms: a quicker pinch is a tap; with a tap bound on a finger, its hold\n"
    "# starts after quick_pinch_ms)\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 500   # microgestures ignored while the hand is open and this long after\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n"
    "# fist: decide = moved this far: in the plane = disc, toward/away = zoom; zoom x2 per cm;\n"
    "# disc shown after the fist was held this long (0: once moved)\n"
    "param.fist_decide_cm         = 3\n"
    "param.grab_deadzone_cm       = 2\n"
    "param.zoom_cm_per_double     = 10\n"
    "param.disc_show_ms           = 300\n";

// The H2 defaults (format 3), exactly as written then: a file equal to this was never edited and
// is replaced by the current defaults (H3/H4 added the fist parameters).
static const char defaultCfgV3[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag: fist.drag (fist moved in the plane facing the head)\n"
    "#   depth: fist.depth (fist pushed forward / pulled back). With fist.drag and fist.depth both\n"
    "#   bound on one hand, the fist's first clear movement picks one, kept until the fist opens.\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: a hold input takes a key, button, command or disc; a tap input only a command;\n"
    "# fist.drag camera:grab or disc:modifiers; fist.depth camera:zoom; the disc's sectors only\n"
    "# keys or buttons. Fixed, not bindable: the pointer ray, the system menu gesture (left palm\n"
    "# facing the head + pinch). Mixing hands and controllers: XR menu > CONTROLS.\n"
    "\n"
    "version = 3\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.fist.drag           = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.fist.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning (quick_pinch_ms: a pinch released sooner is a tap, index.tap / middle.tap; with a tap\n"
    "# bound on a finger, that finger's hold starts only after quick_pinch_ms)\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 500   # microgestures ignored while the hand is open and this long after\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n";

// The per-hand defaults of format 2 (2026-12-15, H1), exactly as written then: a file equal to
// this was never edited and is replaced by the current defaults (H2 changed micro_after_fist_ms).
static const char defaultCfgV2[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "# Each hand replaces its own controller: the pointer hand (right; left when left-handed)\n"
    "# does what the pointer controller does, the modifier hand what the modifier controller does.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back\n"
    "#   drag: fist.drag (fist moved in the plane facing the head)\n"
    "#   depth: fist.depth (fist pushed forward / pulled back). With fist.drag and fist.depth both\n"
    "#   bound on one hand, the fist's first clear movement picks one, kept until the fist opens.\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab (orbit), camera:zoom\n"
    "# Rules: a hold input takes a key, button, command or disc; a tap input only a command;\n"
    "# fist.drag camera:grab or disc:modifiers; fist.depth camera:zoom; the disc's sectors only\n"
    "# keys or buttons. Fixed, not bindable: the pointer ray, the system menu gesture (left palm\n"
    "# facing the head + pinch). Mixing hands and controllers: XR menu > CONTROLS.\n"
    "\n"
    "version = 2\n"
    "\n"
    "# pointer hand = pointer controller\n"
    "pointer.index.hold           = button:left           # trigger\n"
    "pointer.middle.hold          = button:right          # grip\n"
    "pointer.fist.drag            = camera:grab           # stick: orbit\n"
    "pointer.micro.tap            = cmd:move              # stick press\n"
    "pointer.micro.swipe_forward  = cmd:focus             # A\n"
    "pointer.micro.swipe_back     = cmd:esc               # B\n"
    "\n"
    "# modifier hand = modifier controller\n"
    "modifier.index.hold          = key:shift             # grip\n"
    "modifier.fist.drag           = disc:modifiers        # trigger, X, Y and their combinations\n"
    "modifier.fist.depth          = camera:zoom           # stick up / down\n"
    "modifier.micro.swipe_left    = cmd:formation_previous  # stick flick left\n"
    "modifier.micro.swipe_right   = cmd:formation_next      # stick flick right\n"
    "modifier.micro.swipe_back    = cmd:focus_back          # X + flick\n"
    "modifier.micro.swipe_forward = cmd:focus_forward       # X + flick\n"
    "modifier.micro.tap           = cmd:sensors           # stick short press\n"
    "modifier.palm_up             = disc:commands         # stick held: radial menu\n"
    "\n"
    "# modifier disc (modifier.fist.drag), its sectors\n"
    "disc.modifiers.up            = key:alt\n"
    "disc.modifiers.up_right      = key:z\n"
    "disc.modifiers.down          = key:ctrl+shift\n"
    "disc.modifiers.down_left     = key:ctrl\n"
    "disc.modifiers.up_left       = key:ctrl+alt\n"
    "\n"
    "# tuning\n"
    "param.quick_pinch_ms         = 370\n"
    "param.disc_drag_cm           = 8\n"
    "param.palm_up_ms             = 200\n"
    "param.micro_after_fist_ms    = 300\n"
    "param.index_pinch_on         = 0.83\n"
    "param.index_pinch_off        = 0.75\n"
    "param.middle_pinch_on        = 0.61\n"
    "param.middle_pinch_off       = 0.58\n"
    "param.pinch_steady_ms        = 100\n"
    "param.track_settle_ms        = 150\n";

// The H1 defaults (format 1, no version line), exactly as written then: a file equal to this
// was never edited and is replaced by the current defaults.
static const char defaultCfgV1[] =
    "# Kadesh XR hand bindings (Docs/hand-gesture-design.md, section 8).\n"
    "# <input> = <action>. Delete this file to get the defaults back. Re-read when changed.\n"
    "#\n"
    "# Inputs, by role (pointer = right hand, modifier = left hand; swapped when left-handed):\n"
    "#   hold: index.hold middle.hold palm_up            tap: index.tap middle.tap\n"
    "#   tap (microgestures): micro.tap micro.swipe_left micro.swipe_right micro.swipe_forward\n"
    "#   micro.swipe_back                                drag: fist.drag\n"
    "# Actions:\n"
    "#   key:<k>[+<k>...]  held while the input is held (shift ctrl alt esc space tab f m z e p\n"
    "#                     left right 0-9 f2-f11 i j comma period capslock home s k backquote\n"
    "#                     rbracket lbracket; tab f m z e capslock home s k backquote rbracket\n"
    "#                     lbracket send the key the game command is bound to)\n"
    "#   button:left|right held while the input is held\n"
    "#   cmd:<name>        once (on press for a hold input): any xrcmd command, e.g. move focus esc\n"
    "#                     sensors formation_next formation_previous focus_back focus_forward\n"
    "#   disc:modifiers|commands, camera:grab\n"
    "# Rules: a hold input takes a key, button, command or disc; a tap input only a command; a drag\n"
    "# input camera:grab or disc:modifiers; the disc's sectors only keys or buttons. Fixed, not\n"
    "# bindable: the pointer ray, the system menu gesture (left palm facing the head + pinch).\n"
    "\n"
    "pointer.index.hold        = button:left\n"
    "pointer.middle.tap        = cmd:esc\n"
    "pointer.fist.drag         = camera:grab\n"
    "\n"
    "modifier.index.hold       = key:shift\n"
    "modifier.index.tap        = cmd:move\n"
    "modifier.middle.tap       = cmd:focus\n"
    "modifier.fist.drag        = disc:modifiers\n"
    "modifier.palm_up          = disc:commands\n"
    "modifier.micro.swipe_left    = cmd:formation_previous\n"
    "modifier.micro.swipe_right   = cmd:formation_next\n"
    "modifier.micro.swipe_back    = cmd:focus_back\n"
    "modifier.micro.swipe_forward = cmd:focus_forward\n"
    "modifier.micro.tap        = cmd:sensors\n"
    "\n"
    "# modifier disc (modifier.fist.drag), its sectors\n"
    "disc.modifiers.up         = key:alt\n"
    "disc.modifiers.up_right   = key:z\n"
    "disc.modifiers.down_right = button:right\n"
    "disc.modifiers.down       = key:ctrl+shift\n"
    "disc.modifiers.down_left  = key:ctrl\n"
    "disc.modifiers.up_left    = key:ctrl+alt\n"
    "\n"
    "# tuning\n"
    "param.quick_pinch_ms      = 370\n"
    "param.disc_drag_cm        = 8\n"
    "param.palm_up_ms          = 200\n"
    "param.micro_after_fist_ms = 300\n"
    "param.index_pinch_on      = 0.83\n"
    "param.index_pinch_off     = 0.75\n"
    "param.middle_pinch_on     = 0.61\n"
    "param.middle_pinch_off    = 0.58\n"
    "param.pinch_steady_ms     = 100\n"
    "param.track_settle_ms     = 150\n"
    "param.simultaneous        = 1\n";

/*-----------------------------------------------------------------------------
    Parsing
-----------------------------------------------------------------------------*/
static int loadErrors;
static int cfgVersion;              // "version =" of the file last parsed (1 when it has none)

static void lineLog(int line, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void lineLog(int line, const char *fmt, ...)
{
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    LOGI("hands: %s line %d: %s", CFG_NAME, line, msg);
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static int parseAction(const char *text, Action *a, int line)
{
    char buf[64], *p, *tok, *save = NULL;
    memset(a, 0, sizeof(*a));
    a->line = line;
    snprintf(a->text, sizeof(a->text), "%s", text);
    snprintf(buf, sizeof(buf), "%s", text);
    for (p = buf; *p; p++) *p = (char)tolower((unsigned char)*p);
    a->step = 1;
    if (!strncmp(buf, "key:", 4))
    {
        a->type = ACT_KEY;
        for (tok = strtok_r(buf + 4, "+", &save); tok; tok = strtok_r(NULL, "+", &save))
        {
            unsigned i;
            tok = trim(tok);
            for (i = 0; i < sizeof(keyNames) / sizeof(keyNames[0]); i++)
                if (!strcmp(tok, keyNames[i].name)) break;
            if (i == sizeof(keyNames) / sizeof(keyNames[0]))
            {
                lineLog(line, "unknown key '%s' in '%s', line ignored", tok, text);
                return 0;
            }
            if (a->keyCount >= ACTION_KEYS)
            {
                lineLog(line, "more than %d keys in '%s', line ignored", ACTION_KEYS, text);
                return 0;
            }
            a->keys[a->keyCount++] = keyNames[i].key;
        }
        if (a->keyCount == 0)
        {
            lineLog(line, "no key in '%s', line ignored", text);
            return 0;
        }
        return 1;
    }
    if (!strncmp(buf, "button:", 7))
    {
        a->type = ACT_BUTTON;
        if (!strcmp(trim(buf + 7), "left")) a->button = 0;
        else if (!strcmp(trim(buf + 7), "right")) a->button = 1;
        else
        {
            lineLog(line, "button must be left or right: '%s', line ignored", text);
            return 0;
        }
        return 1;
    }
    if (!strncmp(buf, "cmd:", 4))
    {
        int id = xrcmdFind(trim(buf + 4));
        if (id < 0)
        {
            lineLog(line, "unknown command '%s', line ignored", text);
            return 0;
        }
        a->type = ACT_CMD;
        a->cmd = (XrCmd)id;
        return 1;
    }
    if (!strcmp(buf, "disc:modifiers") || !strcmp(buf, "disc:commands"))
    {
        a->type = ACT_DISC;
        a->disc = !strcmp(buf, "disc:modifiers") ? DISC_MODIFIERS : DISC_COMMANDS;
        a->step = a->disc == DISC_MODIFIERS ? 3 : 5;
        return 1;
    }
    if (!strcmp(buf, "camera:grab") || !strcmp(buf, "camera:zoom"))
    {   // grab: orbit only (azimuth / elevation), H4; zoom: the modifier fist pushed / pulled, H3
        a->type = ACT_CAMERA;
        a->camera = !strcmp(buf, "camera:grab") ? CAMERA_GRAB : CAMERA_ZOOM;
        a->step = a->camera == CAMERA_GRAB ? 4 : 3;
        return 1;
    }
    lineLog(line, "unknown action '%s', line ignored", text);
    return 0;
}

// Compatibility rules (design section 8).
static int compatible(int kind, const Action *a)
{
    switch (kind)
    {
        case KIND_HOLD: return a->type == ACT_KEY || a->type == ACT_BUTTON || a->type == ACT_CMD || a->type == ACT_DISC;
        case KIND_TAP:  return a->type == ACT_CMD;
        case KIND_DRAG: return (a->type == ACT_CAMERA && a->camera == CAMERA_GRAB) ||
                               (a->type == ACT_DISC && a->disc == DISC_MODIFIERS);
        case KIND_DEPTH: return a->type == ACT_CAMERA && a->camera == CAMERA_ZOOM;
    }
    return 0;
}

static void parseLine(char *raw, int line)
{
    char *eq, *lhs, *rhs, *hash = strchr(raw, '#');
    Action a;
    if (hash) *hash = 0;
    raw = trim(raw);
    if (!*raw) return;
    eq = strchr(raw, '=');
    if (!eq)
    {
        lineLog(line, "no '=' in '%s', line ignored", raw);
        loadErrors++;
        return;
    }
    *eq = 0;
    lhs = trim(raw);
    rhs = trim(eq + 1);
    for (char *p = lhs; *p; p++) *p = (char)tolower((unsigned char)*p);

    if (!strcmp(lhs, "version"))
    {
        char *end;
        long v = strtol(rhs, &end, 10);
        if (end == rhs || *trim(end) || v < 1)
        {
            lineLog(line, "bad version '%s', line ignored", rhs);
            loadErrors++;
            return;
        }
        cfgVersion = (int)v;
        return;
    }
    if (!strcmp(lhs, "param.simultaneous"))
    {   // one source of truth: the XR menu's switch (xr-settings.cfg "mixhands=")
        lineLog(line, "'param.simultaneous' is no longer read: mixing hands and controllers is the XR menu's "
                      "CONTROLS > MIX HANDS AND CONTROLLERS (xr-settings.cfg mixhands=), line ignored");
        loadErrors++;
        return;
    }
    if (!strncmp(lhs, "param.", 6))
    {
        char *end;
        float v = strtof(rhs, &end);
        int i;
        for (i = 0; i < P_COUNT && strcmp(lhs + 6, param[i].name); i++) {}
        if (i == P_COUNT || end == rhs || *trim(end))
        {
            lineLog(line, i == P_COUNT ? "unknown parameter '%s', line ignored" : "bad number for '%s', line ignored", lhs);
            loadErrors++;
            return;
        }
        param[i].value = v;
        return;
    }
    if (!strncmp(lhs, "disc.modifiers.", 15))
    {
        int s;
        for (s = 0; s < SECTOR_COUNT && strcmp(lhs + 15, sectorName[s]); s++) {}
        if (s == SECTOR_COUNT)
        {
            lineLog(line, "unknown disc sector '%s', line ignored", lhs);
            loadErrors++;
            return;
        }
        if (!parseAction(rhs, &a, line)) { loadErrors++; return; }
        if (a.type != ACT_KEY && a.type != ACT_BUTTON)
        {
            lineLog(line, "'%s': a disc sector takes only a held key or button, line ignored", lhs);
            loadErrors++;
            return;
        }
        if (sector[s].type != ACT_NONE)
        {
            lineLog(line, "conflict: '%s' already bound on line %d, line ignored", lhs, sector[s].line);
            loadErrors++;
            return;
        }
        a.step = 3;
        sector[s] = a;
        return;
    }
    {
        int role, in;
        const char *dot = strchr(lhs, '.');
        for (role = 0; role < ROLE_COUNT; role++)
            if (dot && (size_t)(dot - lhs) == strlen(roleName[role]) && !strncmp(lhs, roleName[role], (size_t)(dot - lhs))) break;
        if (role == ROLE_COUNT)
        {
            lineLog(line, "unknown input '%s' (pointer.*, modifier.*, disc.modifiers.*, param.*), line ignored", lhs);
            loadErrors++;
            return;
        }
        if (!strcmp(dot + 1, "ray") || !strcmp(dot + 1, "aim") || !strcmp(dot + 1, "menu") || !strcmp(dot + 1, "system"))
        {
            lineLog(line, "'%s' is fixed, not bindable (pointer ray, system menu gesture), line ignored", lhs);
            loadErrors++;
            return;
        }
        for (in = 0; in < IN_COUNT && strcmp(dot + 1, inputInfo[in].name); in++) {}
        if (in == IN_COUNT)
        {
            lineLog(line, "unknown input '%s', line ignored", lhs);
            loadErrors++;
            return;
        }
        if (!parseAction(rhs, &a, line)) { loadErrors++; return; }
        if (!compatible(inputInfo[in].kind, &a))
        {
            lineLog(line, "'%s' is a %s input and can't take '%s', line ignored", lhs, kindName[inputInfo[in].kind], rhs);
            loadErrors++;
            return;
        }
        if (binding[role][in].type != ACT_NONE)
        {
            lineLog(line, "conflict: '%s' already bound on line %d, line ignored", lhs, binding[role][in].line);
            loadErrors++;
            return;
        }
        if (a.step < inputInfo[in].step) a.step = inputInfo[in].step;
        binding[role][in] = a;
    }
}

// A tap and a hold on the same finger (H2): no conflict any more. With a tap bound on a finger,
// that finger's hold action (whatever its kind) starts only once the pinch was held for
// quick_pinch_ms; a pinch released sooner is the tap and the hold never fires. Logged once per
// load so the added latency is visible.
// A drag and a hold on the same finger: with disc:modifiers the hold is down from the start and
// released once a sector is picked (pinchDisc); with camera:grab it becomes a click (pinchCamera).
// middle.depth stands alone on its finger: a drag there wins over it, and it over a hold.
enum { RAW_INDEX, RAW_MIDDLE, RAW_COUNT };
static int pinchOrbitBound(int role, int r)
{
    const Action *a = &binding[role][r == RAW_INDEX ? IN_INDEX_DRAG : IN_MIDDLE_DRAG];
    return a->type == ACT_CAMERA && a->camera == CAMERA_GRAB;
}

static int pinchZoomBound(int role, int r)
{
    return r == RAW_MIDDLE && binding[role][IN_MIDDLE_DEPTH].type == ACT_CAMERA;   // (camera:zoom only: compatible)
}

static void checkConflicts(void)
{
    static const int pairs[][2] = {{IN_INDEX_HOLD, IN_INDEX_TAP}, {IN_MIDDLE_HOLD, IN_MIDDLE_TAP}};
    for (int role = 0; role < ROLE_COUNT; role++)
    {
        {
            Action *hold = &binding[role][IN_MIDDLE_HOLD], *drag = &binding[role][IN_MIDDLE_DRAG];
            Action *depth = &binding[role][IN_MIDDLE_DEPTH], *loser = drag->type != ACT_NONE ? depth : hold;
            if (depth->type != ACT_NONE && loser->type != ACT_NONE)
            {
                lineLog(loser->line, "conflict: %s.middle.depth on one finger with its drag or hold: %s ignored",
                        roleName[role], loser->text);
                memset(loser, 0, sizeof(*loser));
                loadErrors++;
            }
        }
        for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++)
        {
            Action *hold = &binding[role][pairs[i][0]], *tap = &binding[role][pairs[i][1]];
            if (tap->type != ACT_NONE && hold->type != ACT_NONE)
            {
                LOGI("hands: %s.%s = %s and %s.%s = %s: the hold starts only after %.0f ms (quick_pinch_ms), "
                     "a quicker pinch is the tap", roleName[role], inputInfo[pairs[i][0]].name, hold->text,
                     roleName[role], inputInfo[pairs[i][1]].name, tap->text, PARAM(P_QUICK_PINCH_MS));
            }
        }
    }
}

// What a held key action does, for the label next to the cursor and the modifier disc (design
// section 7): the game's names for the modifier keys, else the keys themselves.
#define KEYBIT(k) (1ull << (k))     // (XRK_COUNT > 32)
static int hasKeys(const Action *a, unsigned long long want)
{
    unsigned long long have = 0;
    for (int k = 0; k < a->keyCount; k++) have |= KEYBIT(a->keys[k]);
    return have == want;
}

static const char *actionLabel(const Action *a)
{
    static char other[SECTOR_COUNT + 4][32];
    static int next;
    if (a->type == ACT_KEY)
    {
        if (hasKeys(a, KEYBIT(XRK_CTRL))) return "ATTACK";
        if (hasKeys(a, (KEYBIT(XRK_CTRL)) | (KEYBIT(XRK_SHIFT)))) return "FORCE ATTACK";
        if (hasKeys(a, KEYBIT(XRK_ALT))) return "FOCUS ON";
        if (hasKeys(a, (KEYBIT(XRK_CTRL)) | (KEYBIT(XRK_ALT)))) return "GUARD";
        if (hasKeys(a, KEYBIT(XRK_SHIP_SPECIAL))) return "SPECIAL";
        if (hasKeys(a, KEYBIT(XRK_SHIFT))) return "SHIFT";
        if (hasKeys(a, KEYBIT(XRK_FOCUS))) return "FOCUS";
        if (hasKeys(a, KEYBIT(XRK_MOVE))) return "MOVE";
        if (hasKeys(a, KEYBIT(XRK_NEXT_FORMATION))) return "NEXT FORMATION";
    }
    if (a->type == ACT_BUTTON) return a->button ? "RIGHT BUTTON" : "LEFT BUTTON";
    {   // the keys as written, upper case
        char *o = other[next++ % (SECTOR_COUNT + 4)];
        const char *t = strchr(a->text, ':');
        size_t i = 0;
        for (t = t ? t + 1 : a->text; *t && i + 1 < sizeof(other[0]); t++) o[i++] = (char)toupper((unsigned char)*t);
        o[i] = 0;
        return o;
    }
}

static void listBindings(const char *from)
{
    int active = 0, later = 0;
    for (int role = 0; role < ROLE_COUNT; role++)
    {
        for (int in = 0; in < IN_COUNT; in++)
        {
            const Action *a = &binding[role][in];
            if (a->type == ACT_NONE) continue;
            if (a->step <= IMPLEMENTED_STEP) active++;
            else later++;
            char later_[40] = "";
            if (a->step > IMPLEMENTED_STEP) snprintf(later_, sizeof(later_), "  (not implemented yet (H%d))", a->step);
            LOGI("hands: binding %s.%s = %s%s", roleName[role], inputInfo[in].name, a->text, later_);
        }
    }
    for (int s = 0; s < SECTOR_COUNT; s++)
    {
        if (sector[s].type == ACT_NONE) continue;
        active++;
        LOGI("hands: binding disc.modifiers.%s = %s (%s)", sectorName[s], sector[s].text, actionLabel(&sector[s]));
    }
    LOGI("hands: bindings from %s (format %d): %d active, %d for later steps, %d line(s) ignored; quick_pinch_ms %.0f"
         " disc_drag_cm %.1f index pinch %.2f/%.2f middle %.2f/%.2f steady %.0f ms; fist: decide %.1f cm,"
         " grab dead zone %.1f cm, zoom x2 per %.1f cm, disc shown after %.0f ms; drag off index %.2f middle %.2f;"
         " micro repeat %.0f ms; fist on mean > %.2f, each > %.2f, off middle < %.2f or others < %.2f",
         from, cfgVersion, active, later, loadErrors, PARAM(P_QUICK_PINCH_MS), PARAM(P_DISC_DRAG_CM), PARAM(P_INDEX_ON),
         PARAM(P_INDEX_OFF), PARAM(P_MIDDLE_ON), PARAM(P_MIDDLE_OFF), PARAM(P_PINCH_STEADY_MS), PARAM(P_FIST_DECIDE_CM),
         PARAM(P_GRAB_DEADZONE_CM), PARAM(P_ZOOM_CM_PER_DOUBLE), PARAM(P_DISC_SHOW_MS), PARAM(P_INDEX_OFF_DRAG),
         PARAM(P_MIDDLE_OFF_DRAG), PARAM(P_MICRO_REPEAT_MS), PARAM(P_FIST_ON_MEAN), PARAM(P_FIST_ON_MIN),
         PARAM(P_FIST_OFF_MIDDLE), PARAM(P_FIST_OFF_OTHERS));
    for (int role = 0; role < ROLE_COUNT; role++)
        for (int r = 0; r < RAW_COUNT; r++)
        {
            const char *finger = r == RAW_INDEX ? "index" : "middle";
            if (pinchOrbitBound(role, r))
                LOGI("hands: %s.%s pinch orbits from %.1f cm in the plane; its hold is a click", roleName[role], finger,
                     PARAM(P_PINCH_DEADZONE_CM));
            if (pinchZoomBound(role, r))
                LOGI("hands: %s.%s pinch zooms from %.1f cm in depth, x2 per %.1f cm", roleName[role], finger,
                     PARAM(P_FIST_DECIDE_CM), PARAM(P_ZOOM_CM_PER_DOUBLE));
        }
}

static void parseText(char *text)
{
    int line = 0;
    char *l;
    memset(binding, 0, sizeof(binding));
    memset(sector, 0, sizeof(sector));
    for (int i = 0; i < P_COUNT; i++) param[i].value = param[i].def;
    loadErrors = 0;
    cfgVersion = 1;
    for (l = text; l && *l; )
    {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        parseLine(l, ++line);
        l = nl ? nl + 1 : NULL;
    }
    checkConflicts();
}

static char cfgPath[1024];
static long long cfgStamp = -1;     // size and mtime of the file last read; -1 not read

static long long fileStamp(void)
{
    struct stat st;
    if (stat(cfgPath, &st) != 0) return -2;
    return (long long)st.st_size * 1000003LL + (long long)st.st_mtime;
}

static void masksSet(const char *why);

static int noMicro;                 // the runtime offers no microgestures: defaultCfgNoMicro is the default table

static int bindingsChanged;         // the table in use is not the default one (help texts)

static int sameAction(const Action *a, const Action *b)
{
    unsigned long long keys[2] = {0, 0};
    if (a->type != b->type) return 0;
    for (int k = 0; k < a->keyCount; k++) keys[0] |= KEYBIT(a->keys[k]);
    for (int k = 0; k < b->keyCount; k++) keys[1] |= KEYBIT(b->keys[k]);
    return keys[0] == keys[1] && a->button == b->button && a->cmd == b->cmd && a->disc == b->disc && a->camera == b->camera;
}

// Compare the table just parsed with the defaults: parse those in its place, then put it back.
static void compareWithDefaults(const char *defaults)
{
    static Action ownBinding[ROLE_COUNT][IN_COUNT], ownSector[SECTOR_COUNT];
    static Param ownParam[P_COUNT];
    char text[16384];
    int errors = loadErrors, fileVersion = cfgVersion;

    memcpy(ownBinding, binding, sizeof(binding));
    memcpy(ownSector, sector, sizeof(sector));
    memcpy(ownParam, param, sizeof(param));
    snprintf(text, sizeof(text), "%s", defaults);
    parseText(text);
    bindingsChanged = 0;
    for (int role = 0; role < ROLE_COUNT; role++)
        for (int in = 0; in < IN_COUNT; in++)
            if (!sameAction(&binding[role][in], &ownBinding[role][in])) bindingsChanged = 1;
    for (int s = 0; s < SECTOR_COUNT; s++)
        if (!sameAction(&sector[s], &ownSector[s])) bindingsChanged = 1;
    memcpy(binding, ownBinding, sizeof(binding));
    memcpy(sector, ownSector, sizeof(sector));
    memcpy(param, ownParam, sizeof(param));
    loadErrors = errors;
    cfgVersion = fileVersion;
    LOGI("hands: bindings %s the defaults", bindingsChanged ? "differ from" : "are");
}

static void loadBindings(void)
{
    FILE *f;
    long long stamp;
    // (not known before the XR instance exists, e.g. the help page up early: as with microgestures;
    // looked at again on every poll)
    int offered = htSourceMicroOffered(), tableChanged = (offered == 0) != noMicro;
    const char *defaults = offered == 0 ? defaultCfgNoMicro : defaultCfg;
    noMicro = offered == 0;
    if (!cfgPath[0])
    {
        const char *data = getenv("HW_Data");
        snprintf(cfgPath, sizeof(cfgPath), "%s/%s", data ? data : ".", CFG_NAME);
    }
    stamp = fileStamp();
    if (stamp == cfgStamp && !tableChanged) return;
    if (stamp == -2)
    {   // missing: write the defaults
        f = fopen(cfgPath, "w");
        if (f)
        {
            fputs(defaults, f);
            fclose(f);
            LOGI("hands: wrote the default bindings to %s", cfgPath);
            stamp = fileStamp();
        }
        if (stamp == -2)
        {   // can't write it: built-in defaults, try again later
            if (cfgStamp != -3 || tableChanged)
            {
                char text[16384];
                snprintf(text, sizeof(text), "%s", defaults);
                parseText(text);
                listBindings("built-in defaults (can't write " CFG_NAME ")");
                bindingsChanged = 0;
            }
            cfgStamp = -3;
            return;
        }
    }
    f = fopen(cfgPath, "r");
    if (!f) return;
    {
        char text[16384];
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        int unmodifiedV1, otherTable, earlyV6;
        text[n] = 0;
        fclose(f);
        unmodifiedV1 = !strcmp(text, defaultCfgV1) || !strcmp(text, defaultCfgV2) || !strcmp(text, defaultCfgV3) ||
                       !strcmp(text, defaultCfgV4) || !strcmp(text, defaultCfgV5);   // (an old format's defaults)
        // the current defaults of the other kind of device, never edited
        otherTable = (offered == 0 && !strcmp(text, defaultCfg)) || (offered == 1 && !strcmp(text, defaultCfgNoMicro));
        earlyV6 = !strcmp(text, defaultCfgV6a);
        parseText(text);
        if ((cfgVersion < CFG_VERSION && unmodifiedV1) || otherTable || earlyV6)
        {   // the old defaults, never edited: replace them with the per-hand defaults
            f = fopen(cfgPath, "w");
            if (f)
            {
                fputs(defaults, f);
                fclose(f);
                LOGI("hands: %s held the unmodified format %d defaults: replaced with the current defaults (format %d%s)",
                     cfgPath, cfgVersion, CFG_VERSION, noMicro ? ", without microgestures" : "");
                stamp = fileStamp();
            }
            else LOGI("hands: can't rewrite %s with the per-hand defaults: using them without writing", cfgPath);
            snprintf(text, sizeof(text), "%s", defaults);
            parseText(text);
        }
        else if (cfgVersion < CFG_VERSION)
        {
            LOGI("hands: WARNING: %s is format %d and was edited, so it is kept: it predates the per-hand defaults "
                 "(each hand = its own controller, 2026-12-15), H2's (micro_after_fist_ms 500), format 5's (modifier disc on "
                 "the middle pinch, the modifier fist zooms only) or format 6's (fist_on_mean/fist_on_min, missing lines take "
                 "the defaults). Delete it to get them, or add 'version = %d'.",
                 cfgPath, cfgVersion, CFG_VERSION);
        }
    }
    listBindings(cfgPath);
    compareWithDefaults(defaults);
    if (cfgStamp != -1) masksSet("bindings re-read");   // a pinch held now doesn't fire the new action
    cfgStamp = stamp;
}

/*-----------------------------------------------------------------------------
    Recognizers (per physical hand)
-----------------------------------------------------------------------------*/
static const char *pinchName[RAW_COUNT] = {"index pinch", "middle pinch"};

#define PALM_TRAIL 64               // frames of palm positions kept (300 ms at up to 120 Hz and more)
typedef struct
{
    HtHand src;
    int device;                     // XRHANDS_*
    int tracked, wasTracked;
    unsigned trackedSince;          // ticks of the first tracked frame (pinches closed before settling are masked)
    unsigned usableSince;           // switch to bare hand: ticks of the profile change, 0 = logged
    int raw[RAW_COUNT];             // recognizer state with hysteresis (whatever the bindings)
    int rawPrev[RAW_COUNT];         // raw last tracked frame (which pinch closed first)
    float strength[RAW_COUNT];      // 0..1 (runtime strength, or from the tip distance: see byDistance)
    int byDistance[RAW_COUNT];      // this frame's strength / raw came from the tip distance
    // is the runtime's strength filled at all for this finger? (pinchSource; kept for the whole run)
    int strengthSeen[RAW_COUNT];    // it was above STRENGTH_REAL once: trusted from then on
    int strengthDead[RAW_COUNT];    // at 0 while the finger touched the thumb: tip distance used instead
    unsigned touchStart[RAW_COUNT], touchLast[RAW_COUNT];   // the current touch at strength 0 (ticks)
    unsigned touchMs[RAW_COUNT];    // summed over touches
    unsigned masked;                // bit per RAW_*: on when masked, counts again after release
    int systemGesture;
    int prevHold[IN_COUNT];         // for commands fired at the press of a hold input
    // ray steadying while the index pinch closes (the hand ray moves as the fingers close)
    int steadying;
    HtPose steadyPose, lastRay;
    unsigned steadyStart, steadyPress, blendStart;
    int blending;
    unsigned steadyExtra;           // ms the ray stays held beyond pinch_steady_ms (a delayed hold, H2)
    // microgestures and quick pinches (H2)
    unsigned microPending;          // bit per HT_MICRO_*: reported by the source, not handled yet
    unsigned microLast[HT_MICRO_COUNT];     // ticks of the last one taken (repeat guard)
    HtVec3 trail[PALM_TRAIL];       // the palm's last tracked positions, a ring
    unsigned trailTicks[PALM_TRAIL];
    int trailNext, trailCount;
    int open;                       // middle/ring/little fingers straight-ish (mean curl < OPEN_CURL)
    unsigned lastOpen;              // ticks of the last frame the hand was open (0: never seen)
    int pressed[RAW_COUNT];         // the pinch as the bindings see it (live, not masked), last frame
    unsigned pressTicks[RAW_COUNT]; // when it closed
    int tapOk[RAW_COUNT];           // still a tap candidate (no click on the other hand meanwhile)
    // the fist (H3, H4)
    int fist;                       // recognizer with hysteresis (fistShape)
    int fistMode;                   // FIST_*
    unsigned fistTicks;             // when it closed
    HtVec3 fistStart;               // palm where it closed (LOCAL)
    HtVec3 fistPivot;               // head position then: grab angles are measured around it
    HtVec3 fistRight, fistUp, fistNormal;   // the plane facing the head there (normal towards the head)
    HtVec3 fistRef;                 // zoom: palm when the zoom was decided
    float grabYaw, grabPitch;       // grab: angles last applied
    float grabTotalYaw, grabTotalPitch;     // grab: summed, for the log
    float zoomApplied;              // zoom: ln(distance multiplier) given so far
    // the modifier disc (fist.drag or a pinch drag): its plane, fixed when it started
    HtVec3 discOrigin, discRight, discUp, discNormal;
    int pdFinger;                   // pinch disc (index.drag / middle.drag): RAW_* of the pinch driving it, -1 none
    unsigned pdTicks;               // when that pinch closed
    unsigned loose;                 // bit per RAW_*: a disc pinch released only below *_pinch_off_drag now
    float pdMinStrength;            // lowest pinch strength during it (log: tunes *_pinch_off_drag)
    int discSector;                 // disc: locked sector, -1 none
    int discEmptyLogged;            // disc: a drag into an unbound sector was logged
    int prevSector;                 // the sector's hold action, last frame (for ACT_CMD)
    HtPose frozenRay;               // grab: the ray at its start
    // a pinch as the camera (pinchCamera; uses the fist's plane, angles and zoom state above)
    int pcMode;                     // PCAM_*
    int pcFinger;                   // RAW_* driving it
    unsigned pcTicks;               // when that pinch closed
    int pcFrames;                   // click: frames given so far
    int pcRay;                      // orbit: frozenRay is valid, the ray stays there
    float pcMaxPlane, pcMaxDepth;   // furthest from where it closed, cm (log: tunes the thresholds)
    float pcMinStrength;
    HtPose lastOut;                 // the ray as last given out (steadied), and whether there was one
    int lastOutValid;
    int steadyFinger;               // RAW_* the ray is steadied for
    int middleLow;                  // the middle strength was clearly below STEADY_START since the last steadying
    float discAlpha;                // disc drawing, fading
    unsigned discFadeTicks;
    // palm up (H5): the command disc on the modifier palm
    int palmRaw;                    // palm-up recognizer with hysteresis (tracked frames only)
    int palmState;                  // PALM_*
    unsigned palmTicks;             // RISING: since; FALLING: since
    int prevPalmHold;               // palm_up bound to a held key / button / command
    // the system menu gesture (H5): left hand only
    int menuPinch;                  // an index pinch closed while the system gesture was on, still closed
    int menuRawPrev;
    int menuOut;                    // out->menu as last given
    unsigned menuOnTicks, menuLastOn;
    int menuBitFrames;              // frames the runtime's MENU_PRESSED bit was on during this press
} HandState;

enum { PALM_DOWN, PALM_RISING, PALM_HELD, PALM_FALLING, PALM_WAIT };
static const char *palmStateName[] = {"down", "rising", "held", "falling", "wait"};

enum { FIST_NONE, FIST_ARMED, FIST_DISC, FIST_ZOOM, FIST_GRAB, FIST_IGNORED };
static const char *fistModeName[] = {"none", "armed", "disc", "zoom", "grab", "ignored"};

// ARMED: not moved yet; SPENT: nothing more until it opens; CLICK: opened without having moved,
// its hold action is down.
enum { PCAM_NONE, PCAM_ARMED, PCAM_ORBIT, PCAM_ZOOM, PCAM_SPENT, PCAM_CLICK };
static const char *pcamModeName[] = {"none", "armed", "orbit", "zoom", "ignored", "click"};

static HandState hand[2] = {{.pdFinger = -1}, {.pdFinger = -1}};
static unsigned debugMicro[2];      // debug.hw.handmicro: injected microgestures per physical hand
static HtFrame lastFrame;
static int frameFresh;
static int inputMode = 1;           // debug.hw.handinput
static int fistLog;                 // debug.hw.fistlog (HW_FIST_LOG on the Mac): fistDiag lines

const char *xrHandsDeviceName(int device)
{
    return device == XRHANDS_HANDS ? "hands" : "controller";
}

void xrHandsFrame(const HtFrame *f)
{
    lastFrame = *f;
    frameFresh = 1;
}

int xrHandsWanted(void)
{
    return inputMode != 0 && (hand[0].device == XRHANDS_HANDS || hand[1].device == XRHANDS_HANDS);
}

// The ray glides from where it was frozen back to the live ray (handRay).
static void rayGlide(HandState *h)
{
    h->steadyPose = h->frozenRay;
    h->steadying = 0;
    h->blending = 1;
    h->blendStart = SDL_GetTicks();
}

static int pinchCameraFrozen(const HandState *h)
{
    return h->pcRay && h->pcMode != PCAM_NONE && h->pcMode != PCAM_SPENT;
}

static void pinchCameraSet(HandState *h, int mode)
{
    if (pinchCameraFrozen(h) && (mode == PCAM_NONE || mode == PCAM_SPENT)) rayGlide(h);
    h->pcMode = mode;
}

static void masksSet(const char *why)
{
    unsigned before[2] = {hand[0].masked, hand[1].masked};
    for (int h = 0; h < 2; h++)
    {
        for (int r = 0; r < RAW_COUNT; r++)
        {
            if (hand[h].raw[r]) hand[h].masked |= 1u << r;
        }
        if (hand[h].pcMode != PCAM_NONE)
        {   // a pinch camera drag ends, a click not given yet is dropped
            LOGI("hands: %s hand pinch camera %s ended (%s)", h ? "right" : "left", pcamModeName[hand[h].pcMode], why);
            pinchCameraSet(&hand[h], PCAM_NONE);
        }
        if (hand[h].fistMode != FIST_NONE && hand[h].fistMode != FIST_IGNORED)
        {   // a fist going on (drag, zoom, disc) ends: no key or camera motion until it opens again
            LOGI("hands: %s hand fist %s ended (%s): counts again after the fist opens", h ? "right" : "left",
                 fistModeName[hand[h].fistMode], why);
            hand[h].fistMode = FIST_IGNORED;
        }
        else if (hand[h].fist) hand[h].fistMode = FIST_IGNORED;
        if (hand[h].palmState == PALM_HELD || hand[h].palmState == PALM_FALLING || hand[h].palmState == PALM_RISING)
            hand[h].palmState = PALM_WAIT;      // palm up counts again after it went down
    }
    if (before[0] != hand[0].masked || before[1] != hand[1].masked) LOGI("hands: %s: pinches held now count after release (left 0x%x right 0x%x)", why,
                  hand[0].masked, hand[1].masked);
}

void xrHandsMaskHeld(const char *why)
{
    masksSet(why);
}

// Finger curl 0 (straight) .. 1 (fully curled), as the H0 test computes it (xrhand.c): the bends
// between consecutive bones over ~250 degrees.
static float fingerCurl(const HtHand *s, int first)
{
    float sum = 0.0f, c;
    for (int i = 0; i + 1 < 4; i++)
    {
        HtVec3 p0 = s->joint[first + i].p, p1 = s->joint[first + i + 1].p, p2 = s->joint[first + i + 2].p;
        float ax = p1.x - p0.x, ay = p1.y - p0.y, az = p1.z - p0.z;
        float bx = p2.x - p1.x, by = p2.y - p1.y, bz = p2.z - p1.z;
        float la = sqrtf(ax * ax + ay * ay + az * az), lb = sqrtf(bx * bx + by * by + bz * bz), d;
        if (la < 1e-6f || lb < 1e-6f) continue;
        d = (ax * bx + ay * by + az * bz) / (la * lb);
        sum += acosf(d < -1.0f ? -1.0f : d > 1.0f ? 1.0f : d);
    }
    c = sum / (250.0f * (float)M_PI / 180.0f);
    return c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
}

// Open hand for microgesture gating (H0 data, runs 20261215-154722-r1 / -163016-r2): the
// microgesture pose has middle/ring/little curled 0.66-0.96, a relaxed or pinching hand 0.1-0.45.
// Every false microgesture of the fist open/close steps came 306-376 ms after the hand was open,
// while the fingers closed; real ones came >= 1 s after it. (A held fist can't be told from the
// microgesture pose by the curls: the pose reads as the test's "fist" in 79-100% of its frames.)
#define OPEN_CURL 0.5f

static float dist(HtVec3 a, HtVec3 b)
{
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static HtPose poseLerp(HtPose a, HtPose b, float t)
{
    HtPose o;
    float d = a.q.x * b.q.x + a.q.y * b.q.y + a.q.z * b.q.z + a.q.w * b.q.w, s = d < 0.0f ? -1.0f : 1.0f, len;
    o.p.x = a.p.x + (b.p.x - a.p.x) * t;
    o.p.y = a.p.y + (b.p.y - a.p.y) * t;
    o.p.z = a.p.z + (b.p.z - a.p.z) * t;
    o.q.x = a.q.x + (s * b.q.x - a.q.x) * t;
    o.q.y = a.q.y + (s * b.q.y - a.q.y) * t;
    o.q.z = a.q.z + (s * b.q.z - a.q.z) * t;
    o.q.w = a.q.w + (s * b.q.w - a.q.w) * t;
    len = sqrtf(o.q.x * o.q.x + o.q.y * o.q.y + o.q.z * o.q.z + o.q.w * o.q.w);
    if (len > 1e-6f)
    {
        o.q.x /= len; o.q.y /= len; o.q.z /= len; o.q.w /= len;
    }
    return o;
}

static float thumbTipCm(const HtHand *s, int r)
{
    return dist(s->joint[HT_J_THUMB_TIP].p, s->joint[r == RAW_MIDDLE ? HT_J_MIDDLE_TIP : HT_J_INDEX_TIP].p) * 100.0f;
}

// Which source a finger's pinch uses while the runtime's aim data is valid (AU-0.6): 1 = the
// thumb-tip distance, 0 = the runtime's strength. A runtime may leave a finger's strength at 0
// for good; the right button (middle) or the modifier disc would then fail without a sign. So a
// finger whose strength was never above STRENGTH_REAL while its tip clearly touched the thumb for
// STRENGTH_DEAD_MS goes to the tip distance, and back as soon as a real strength shows up (not in
// the middle of a pinch, unless the strength agrees that it is closed).
// Must never happen on Quest, where every closing finger gets a strength:
// - one real value, e.g. the first pinch or a finger coming near the thumb, trusts it for the run;
// - fist and microgestures (thumb on the index side: tips close, strength may stay low) have
//   middle/ring/little curled 0.66-0.96, so only an open hand counts (OPEN_CURL; pinching 0.1-0.45);
// - occlusion: both tips must be tracked, not only inferred; the system gesture doesn't count;
// - start-up: nothing counts within track_settle_ms, nor the first TOUCH_SKIP_MS of any touch;
// - the thumb between two fingers, or one finger passing near the thumb while the other pinches:
//   the tip must be TOUCH_IN_CM inside the on distance and TOUCH_CLEAR_CM closer than the other.
// The time is summed over touches: a player whose quick right clicks (H0: median 194 ms) do nothing
// would never hold one long enough.
#define STRENGTH_REAL     0.05f
#define STRENGTH_DEAD_MS  500
#define TOUCH_SKIP_MS     100
#define TOUCH_IN_CM       0.4f      // index < 1.7 cm, middle < 2.1 cm with the default thresholds
#define TOUCH_CLEAR_CM    0.5f
static int pinchSource(HandState *h, int r, float v, float d, int pOn, int pOnCm)
{
    const HtHand *s = &h->src;
    unsigned now = SDL_GetTicks(), tips = 1u << HT_J_THUMB_TIP | 1u << (r == RAW_MIDDLE ? HT_J_MIDDLE_TIP : HT_J_INDEX_TIP);
    const char *side = h == &hand[1] ? "right" : "left";
    if (v > STRENGTH_REAL) h->strengthSeen[r] = 1;
    if (h->strengthSeen[r])
    {
        if (h->strengthDead[r] && (!h->raw[r] || v > PARAM(pOn)))
        {
            h->strengthDead[r] = 0;
            LOGI("hands: %s hand %s: the runtime reports a strength after all: used again instead of the tip distance",
                 side, pinchName[r]);
        }
        return h->strengthDead[r];
    }
    if (h->strengthDead[r]) return 1;
    if (!h->wasTracked || now - h->trackedSince < (unsigned)PARAM(P_TRACK_SETTLE_MS) || !h->open ||
        (s->jointTracked & tips) != tips || (s->sys & (HT_SYS_SYSTEM_GESTURE | HT_SYS_MENU_PRESSED)) ||
        d >= PARAM(pOnCm) - TOUCH_IN_CM || d + TOUCH_CLEAR_CM > thumbTipCm(s, r == RAW_MIDDLE ? RAW_INDEX : RAW_MIDDLE))
    {
        h->touchStart[r] = 0;
        return 0;
    }
    if (!h->touchStart[r] || now - h->touchLast[r] > TOUCH_SKIP_MS) h->touchStart[r] = now ? now : 1;   // a new touch
    else if (now - h->touchStart[r] > TOUCH_SKIP_MS) h->touchMs[r] += now - h->touchLast[r];
    h->touchLast[r] = now;
    if (h->touchMs[r] < STRENGTH_DEAD_MS) return 0;
    h->strengthDead[r] = 1;
    LOGI("hands: %s hand %s: the runtime's strength stayed at 0 (%.2f) while the finger touched the thumb "
         "(%.1f cm): using the tip distance", side, pinchName[r], v, d);
    return 1;
}

// One pinch with hysteresis: the runtime's strength when it gives one (XR_FB_hand_tracking_aim),
// else the thumb-tip distance (H0: the joint distance misfired during microgesture swipes, the
// runtime strength didn't). Decided per finger (pinchSource): one finger of a hand can use the
// strength and the other the distance.
// While the pinch drives the modifier disc (pdFinger) or the camera (pcFinger) it is released only below pOffDrag (the
// hand moves during the drag, and a pinch dropping for a frame would end the disc); with the
// joint-distance fallback the off distance grows by DRAG_OFF_EXTRA_CM.
#define DRAG_OFF_EXTRA_CM 1.0f
static void pinch(HandState *h, int r, int finger, int pOn, int pOff, int pOffDrag, int pOnCm, int pOffCm)
{
    const HtHand *s = &h->src;
    int dragging = (h->loose & (1u << r)) || (h->pcFinger == r && (h->pcMode == PCAM_ARMED || h->pcMode == PCAM_ORBIT ||
                                                                   h->pcMode == PCAM_ZOOM));
    float d = thumbTipCm(s, r);
    h->byDistance[r] = !(s->sys & HT_SYS_AIM_VALID) || pinchSource(h, r, s->pinch[finger], d, pOn, pOnCm);
    if (!h->byDistance[r])
    {
        float v = s->pinch[finger];
        h->strength[r] = v;
        h->raw[r] = h->raw[r] ? v > PARAM(dragging ? pOffDrag : pOff) : v > PARAM(pOn);
    }
    else
    {
        float v = (5.0f - d) / (5.0f - 1.5f);
        h->strength[r] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        h->raw[r] = h->raw[r] ? d < PARAM(pOffCm) + (dragging ? DRAG_OFF_EXTRA_CM : 0.0f) : d < PARAM(pOnCm);
    }
}

// One thumb, two pinches (2026-12-15): the thumb touching index and middle at once must not give
// both (the modifier hand's index is Shift, its middle the disc; the pointer's index the left
// button, its middle the right). The pinch that closed first keeps counting and the other one is
// masked until released; if both close in the same frame, the one further above its on threshold
// wins (strength minus threshold; with the joint-distance fallback, the closer fingertip, also when
// only one finger is on the fallback: a strength and a distance have no common scale).
static void pinchExclusive(HandState *h, int phys)
{
    int both = h->raw[RAW_INDEX] && h->raw[RAW_MIDDLE];
    if (both)
    {
        int roseI = !h->rawPrev[RAW_INDEX], roseM = !h->rawPrev[RAW_MIDDLE], loser = -1;
        int di = h->byDistance[RAW_INDEX], dm = h->byDistance[RAW_MIDDLE];
        float mi = h->strength[RAW_INDEX] - (di ? 0.0f : PARAM(P_INDEX_ON));
        float mm = h->strength[RAW_MIDDLE] - (dm ? 0.0f : PARAM(P_MIDDLE_ON));
        if (di != dm)
        {
            mi = -thumbTipCm(&h->src, RAW_INDEX);
            mm = -thumbTipCm(&h->src, RAW_MIDDLE);
        }
        if (roseI && roseM) loser = mi >= mm ? RAW_MIDDLE : RAW_INDEX;
        else if (roseI) loser = RAW_INDEX;
        else if (roseM) loser = RAW_MIDDLE;
        if (loser >= 0 && !(h->masked & (1u << loser)))
        {
            h->masked |= 1u << loser;
            LOGI("hands: %s hand index and middle pinch both closed (strength %.2f / %.2f): the %s pinch counts, "
                 "the %s one is ignored until released (%s)", phys ? "right" : "left", h->strength[RAW_INDEX],
                 h->strength[RAW_MIDDLE], loser == RAW_INDEX ? "middle" : "index", loser == RAW_INDEX ? "index" : "middle",
                 roseI && roseM ? "same frame: the stronger" : "the first one");
        }
    }
    h->rawPrev[RAW_INDEX] = h->raw[RAW_INDEX];
    h->rawPrev[RAW_MIDDLE] = h->raw[RAW_MIDDLE];
}

// The ray: the runtime's aim (XR_FB_hand_tracking_aim), else the profile's aim pose. While the
// index pinch closes, the hand ray moves with the fingers: from the moment the strength passes
// halfway the ray is held where it was, until pinch_steady_ms after the pinch closed (or the
// fingers open again, or 300 ms without a pinch), then it glides back to the live ray in 80 ms.
// The click lands where the player pointed with the hand open; a drag follows the live ray.
// (Only the index strength counts here, whatever the middle finger uses. On the tip distance 0.5
// is 3.25 cm and the pinch closes at 0.83 = 2.1 cm, as with the runtime's strength.)
// With an orbit on the middle pinch (middleOrbit) its closing is steadied the same way, and from
// then on the ray stays frozen until that pinch's drag or click is over: the click lands where
// the player pointed. Started once per rise of the middle strength, and only while it is ahead of
// the index: a relaxed middle finger near the thumb (Aura: up to 0.6) must not keep stopping the ray.
#define STEADY_START   0.5f
#define STEADY_GIVE_UP 300
#define STEADY_BLEND   80
static int handRay(HandState *h, int middleOrbit, HtPose *out)
{
    const HtHand *s = &h->src;
    HtPose live;
    unsigned now = SDL_GetTicks();
    if (pinchCameraFrozen(h))
    {   // (whether or not there is a live ray now)
        h->steadying = h->blending = 0;
        h->middleLow = 0;
        *out = h->frozenRay;
        if (s->sys & HT_SYS_AIM_VALID) h->lastRay = s->aimPose;
        else if (s->extAimValid) h->lastRay = s->extAimPose;
        return 1;
    }
    if (s->sys & HT_SYS_AIM_VALID) live = s->aimPose;
    else if (s->extAimValid) live = s->extAimPose;
    else return 0;
    if (h->fistMode == FIST_GRAB)
    {   // grabbing the world (H4): the ray stays where it was when the grab started
        h->steadying = h->blending = 0;
        *out = h->frozenRay;
        h->lastRay = live;
        return 1;
    }

    if (PARAM(P_PINCH_STEADY_MS) <= 0.0f)
    {
        h->steadying = h->blending = 0;
    }
    else if (!h->steadying)
    {
        if (h->strength[RAW_INDEX] >= STEADY_START && !h->raw[RAW_INDEX] && !h->blending)
        {
            h->steadying = 1;
            h->steadyFinger = RAW_INDEX;
            h->steadyPose = h->lastRay;     // last frame's ray: before this frame's finger motion
            h->steadyStart = now;
            h->steadyPress = 0;
        }
    }
    if (middleOrbit && PARAM(P_PINCH_STEADY_MS) > 0.0f)
    {
        float m = h->strength[RAW_MIDDLE];
        if (h->steadying && h->steadyFinger == RAW_MIDDLE && !h->raw[RAW_MIDDLE] &&
            h->strength[RAW_INDEX] >= STEADY_START && h->strength[RAW_INDEX] > m)
        {   // it is the index that closes: the same held ray, for its click
            h->steadyFinger = RAW_INDEX;
            h->steadyStart = now;
            h->steadyPress = 0;
        }
        if (m < STEADY_START - 0.1f) h->middleLow = 1;
        else if (m >= STEADY_START && h->middleLow && m > h->strength[RAW_INDEX])
        {
            h->middleLow = 0;
            if (!h->steadying && h->lastOutValid)
            {
                h->steadying = 1;
                h->blending = 0;
                h->steadyFinger = RAW_MIDDLE;
                h->steadyPose = h->lastOut;
                h->steadyStart = now;
                h->steadyPress = 0;
            }
        }
    }
    if (h->steadying)
    {
        int end, r = h->steadyFinger;
        if (h->raw[r] && !h->steadyPress) h->steadyPress = now ? now : 1;
        end = h->steadyPress ? (now - h->steadyPress >= (unsigned)PARAM(P_PINCH_STEADY_MS) + h->steadyExtra ||
                                !h->raw[r])
                             : (h->strength[r] < STEADY_START - 0.1f || now - h->steadyStart >= STEADY_GIVE_UP);
        if (end)
        {
            h->steadying = 0;
            h->blending = 1;
            h->blendStart = now;
        }
    }
    if (h->steadying) *out = h->steadyPose;
    else if (h->blending)
    {
        float t = (float)(now - h->blendStart) / (float)STEADY_BLEND;
        if (t >= 1.0f)
        {
            h->blending = 0;
            *out = live;
        }
        else *out = poseLerp(h->steadyPose, live, t);
    }
    else *out = live;
    h->lastRay = live;
    return 1;
}

/*-----------------------------------------------------------------------------
    Per frame
-----------------------------------------------------------------------------*/
static void readSwitches(void)
{
#ifdef __ANDROID__
    static unsigned frames;
    if (frames++ % 36 == 0)
    {
        char value[PROP_VALUE_MAX] = "";
        int fl = __system_property_get("debug.hw.fistlog", value) > 0 ? atoi(value) != 0 : 0;
        if (fl != fistLog) LOGI("hands: debug.hw.fistlog %d -> %d", fistLog, fl);
        fistLog = fl;
        value[0] = 0;
        int m = __system_property_get("debug.hw.handinput", value) > 0 ? atoi(value) : 1;
        if (m < 0 || m > 2) m = 1;
        if (m != inputMode)
        {
            LOGI("hands: debug.hw.handinput %d -> %d (%s)", inputMode, m,
                 m == 0 ? "bare hands never drive the game" : m == 1 ? "automatic" : "both hands forced bare");
            inputMode = m;
        }
    }
#else
    static int once;
    if (!once)
    {
        const char *e = getenv("HW_FIST_LOG");
        once = 1;
        fistLog = e && atoi(e) != 0;
    }
#endif
}

static void holdAction(const Action *a, int held, int *prev, XrHandsOutput *out)
{
    if (a->type == ACT_NONE || a->step > IMPLEMENTED_STEP) return;
    switch (a->type)
    {
        case ACT_KEY:
            for (int k = 0; held && k < a->keyCount; k++) out->key[a->keys[k]] = 1;
            break;
        case ACT_BUTTON:
            if (held && a->button == 0) out->buttonLeft = 1;
            if (held && a->button == 1) out->buttonRight = 1;
            break;
        case ACT_CMD:
            if (held && !*prev && out->cmdCount < XRHANDS_MAX_CMDS) out->cmd[out->cmdCount++] = a->cmd;
            break;
    }
    *prev = held;
}

static const char *microInputName[HT_MICRO_COUNT] = {"micro.tap", "micro.swipe_left", "micro.swipe_right",
                                                     "micro.swipe_forward", "micro.swipe_back"};
static const int microInput[HT_MICRO_COUNT] = {IN_MICRO_TAP, IN_MICRO_SWIPE_LEFT, IN_MICRO_SWIPE_RIGHT,
                                               IN_MICRO_SWIPE_FORWARD, IN_MICRO_SWIPE_BACK};

// Microgestures of one role's hand (H2). The source reports each at the end of the thumb motion
// (one sync's rising edge; bits collected in microPending, so none is lost or taken twice). Ignored,
// with a log line, while the hand can't mean one: tracking lost or settling, system gesture, an
// index or middle pinch held, the hand open or opened within micro_after_fist_ms (the fingers
// closing into a fist gave false taps in H0), or the same one again within micro_repeat_ms (350;
// was 150 until the tutorial run, where one modifier tap fired twice 188 ms apart).
//
// During a fist drag (orbit, zoom) one counts only with the palm still: the pose for thumb gestures,
// all fingers curled, reads as a fist (see OPEN_CURL), so a hand that moved 2 cm before the swipe
// orbits, and until 2026-12-29 every swipe was then ignored until the fingers opened. The palm moves
// 0.1-0.6 cm in the 300 ms before a real one (runs of 2026-12-15), 0.9-6.8 cm before most false ones,
// and a fist held still gave none. Taking it ends the drag; another one needs the dead zone again.
#define MICRO_STILL_MS 300
static void fistEnd(int role, HandState *h, const char *why, XrHandsOutput *out);

// How far the palm was from where it is now, at most, within the last ms (cm).
static float palmTravelCm(const HandState *h, unsigned now, unsigned ms)
{
    HtVec3 p = h->src.joint[HT_J_PALM].p;
    float most = 0.0f;
    for (int k = 1; k <= h->trailCount; k++)
    {
        int i = (h->trailNext - k + PALM_TRAIL) % PALM_TRAIL;
        float d = dist(h->trail[i], p) * 100.0f;
        if (now - h->trailTicks[i] > ms) break;
        if (d > most) most = d;
    }
    return most;
}

static void microgestures(int role, HandState *h, int live, XrHandsOutput *out, unsigned now)
{
    unsigned pending = h->microPending;
    h->microPending = 0;
    for (int m = 0; pending && m < HT_MICRO_COUNT; m++)
    {
        char why[64] = "";
        const Action *a = &binding[role][microInput[m]];
        int dragging = h->fistMode == FIST_GRAB || h->fistMode == FIST_ZOOM;
        float travel = dragging ? palmTravelCm(h, now, MICRO_STILL_MS) : 0.0f;
        if (!(pending & (1u << m))) continue;
        if (!h->tracked) snprintf(why, sizeof(why), "tracking lost");
        else if (h->systemGesture) snprintf(why, sizeof(why), "system gesture");
        else if (now - h->trackedSince < (unsigned)PARAM(P_TRACK_SETTLE_MS))
            snprintf(why, sizeof(why), "tracking started %u ms ago", now - h->trackedSince);
        else if (h->fistMode == FIST_DISC) snprintf(why, sizeof(why), "fist disc");
        else if (dragging && travel > PARAM(P_MICRO_STILL_CM))
            snprintf(why, sizeof(why), "fist %s, palm moved %.1f cm", fistModeName[h->fistMode], travel);
        else if (h->pdFinger >= 0)
            snprintf(why, sizeof(why), "%s disc", h->pdFinger == RAW_INDEX ? "index pinch" : "middle pinch");
        else if (h->raw[RAW_INDEX] || h->raw[RAW_MIDDLE])
            snprintf(why, sizeof(why), "pinch held: %s", h->raw[RAW_INDEX] ? "index" : "middle");
        else if (h->open) snprintf(why, sizeof(why), "fist: hand open");
        else if (h->lastOpen && now - h->lastOpen < (unsigned)PARAM(P_MICRO_AFTER_FIST_MS))
            snprintf(why, sizeof(why), "fist: hand open %u ms ago", now - h->lastOpen);
        else if (h->microLast[m] && now - h->microLast[m] < (unsigned)PARAM(P_MICRO_REPEAT_MS))
            snprintf(why, sizeof(why), "repeat after %u ms", now - h->microLast[m]);
        else if (!live) snprintf(why, sizeof(why), "hand not usable");
        if (why[0])
        {
            LOGI("hands: micro %s.%s ignored (%s)", roleName[role], microInputName[m], why);
            continue;
        }
        h->microLast[m] = now ? now : 1;
        if (a->type != ACT_CMD)
        {
            LOGI("hands: micro %s.%s: unbound", roleName[role], microInputName[m]);
            continue;
        }
        if (dragging)
        {   // (fistMode is none now: the still closed hand arms again from here)
            char end[48];
            snprintf(end, sizeof(end), "thumb gesture, palm moved %.1f cm", travel);
            fistEnd(role, h, end, out);
        }
        LOGI("hands: micro %s.%s -> %s", roleName[role], microInputName[m], a->text);
        if (out->cmdCount < XRHANDS_MAX_CMDS)
        {
            static char from[ROLE_COUNT][HT_MICRO_COUNT][32];
            snprintf(from[role][m], sizeof(from[role][m]), "%s.%s", roleName[role], microInputName[m]);
            out->cmdFrom[out->cmdCount] = from[role][m];
            out->cmdTap[out->cmdCount] = 1;
            out->cmd[out->cmdCount++] = a->cmd;
        }
    }
}

// Debug: debug.hw.handmicro "<left|right|pointer|modifier> <tap|swipe_left|swipe_right|
// swipe_forward|swipe_back>" injects a microgesture as if the source reported it for that hand
// (same gating and dispatch). Runs when the value changes; append "#n" to repeat. XR Operator
// can inject hand shapes but not microgestures (2026-12-15).
static void pollDebugMicro(int pointerHand)
{
#ifdef __ANDROID__
    static char last[PROP_VALUE_MAX];
    static int first = 1;
    char value[PROP_VALUE_MAX] = "", who[16], what[32];
    __system_property_get("debug.hw.handmicro", value);
    if (first)
    {   // a value left from before launch doesn't run
        first = 0;
        strcpy(last, value);
        return;
    }
    if (!strcmp(value, last)) return;
    strcpy(last, value);
    if (sscanf(value, "%15s %31[a-z_]", who, what) != 2)
    {
        if (value[0]) LOGI("hands: debug.hw.handmicro '%s': want '<left|right|pointer|modifier> <tap|swipe_left|...>'", value);
        return;
    }
    int h = !strcmp(who, "left") ? 0 : !strcmp(who, "right") ? 1 : !strcmp(who, "pointer") ? pointerHand :
            !strcmp(who, "modifier") ? 1 - pointerHand : -1;
    int m;
    for (m = 0; m < HT_MICRO_COUNT && strcmp(what, microInputName[m] + 6); m++) {}
    if (h < 0 || m == HT_MICRO_COUNT)
    {
        LOGI("hands: debug.hw.handmicro '%s': unknown hand or microgesture", value);
        return;
    }
    LOGI("hands: debug: microgesture %s on the %s hand injected", what, h ? "right" : "left");
    debugMicro[h] |= 1u << m;
#else
    (void)pointerHand;
#endif
}


/*-----------------------------------------------------------------------------
    The fist (H3, H4; Docs/hand-gesture-design.md section 15)

    Recognizer: all four fingers curled (H0: fist vs relaxed / open separable by the
    middle finger's curl, > 0.95 in 90% of fist frames; index, ring and little
    curls overlap a little, so they get a lower bar). Pointing and the three-finger
    curl (index straight) are not fists. With hysteresis.

    A fist alone does nothing (H0: idle hands often read as a fist); only its
    movement does, and what it does is decided once and kept until it opens:
    - fist.drag = camera:grab (pointer hand): past grab_deadzone_cm the world follows
      the fist around the head (orbit, 1:1 times CAMERA SENSITIVITY); its ray freezes.
    - fist.depth = camera:zoom alone (modifier hand, default since format 5): once
      the fist has moved fist_decide_cm toward / away from the head = zoom; in-plane
      motion does nothing.
    - fist.drag = disc:modifiers and fist.depth = camera:zoom (formats 1-4): once
      the fist has moved fist_decide_cm, mostly toward / away from the head = zoom,
      mostly in the plane facing the head = the modifier disc; on the disc, past
      disc_drag_cm the sector in that direction is locked and its keys held.
    Opening the fist, tracking loss, a controller in that hand, xrHandsMaskHeld
    (XR menu, focus lost, handedness, ...) end it: keys up, no camera motion.
-----------------------------------------------------------------------------*/
// Fist curl thresholds: params fist_on_mean / fist_on_min (on: mean curl of the four fingers above
// the first and every finger above the second; 2026-12-15 real hands: the old middle > 0.92 and
// others > 0.85 bars were passed by tiny margins, a back-up fist's middle 0.93-0.97, a raised fist's
// little 0.85-0.89), fist_off_middle / fist_off_others (off: middle below the first or the mean of
// index, ring and little below the second).
#define DISC_FADE_IN_MS  150
#define DISC_FADE_OUT_MS 250

/*
    Diagnostics (debug.hw.fistlog 1, HW_FIST_LOG=1 on the Mac; logging only, the recognizer
    above is unchanged). Per physical hand:
      hands: <side> fist closed: curl i/m/r/l ..., palm <label> (up .. head .. thumb ..), ...
      hands: <side> fist opened: ...
      hands: <side> fist near miss: ..., mean <m>, short: mean 0.861 < 0.88, i 0.785 < 0.80; <ms> ms near, ...
    A near miss is an approach: frames not a fist with the mean curl of the four fingers >
    fist_on_mean - FIST_NEAR_MEAN_BELOW and every finger > fist_on_min - FIST_NEAR_MIN_BELOW. One
    line when it ends (open, tracking lost, or the fist closed after >= FIST_NEAR_MIN_MS), with its
    frame closest to the on rule and what failed there; at most one near-miss line per
    FIST_NEAR_GAP_MS per hand. No approach starts within FIST_NEAR_AFTER_OPEN_MS of a fist opening
    (an opening hand passes through the zone: that is not a miss).
*/
#define FIST_NEAR_MEAN_BELOW   0.10f
#define FIST_NEAR_MIN_BELOW    0.20f
#define FIST_NEAR_GAP_MS       300
#define FIST_NEAR_MIN_MS       300
#define FIST_NEAR_AFTER_OPEN_MS 300

typedef struct
{
    int active;
    unsigned start, lastLog, opened;   // opened: ticks of the last fist opening (0 none)
    float score;                    // min(mean - fist_on_mean, min finger - fist_on_min) (> 0 = a fist)
    char text[384];                 // the closest frame, formatted
} FistNear;
static FistNear fistNear[2];

static HtVec3 qrot(HtQuat q, HtVec3 v)
{   // v + 2w (u x v) + 2 u x (u x v)
    float ux = q.x, uy = q.y, uz = q.z;
    float tx = 2.0f * (uy * v.z - uz * v.y), ty = 2.0f * (uz * v.x - ux * v.z), tz = 2.0f * (ux * v.y - uy * v.x);
    HtVec3 r = {v.x + q.w * tx + (uy * tz - uz * ty), v.y + q.w * ty + (uz * tx - ux * tz), v.z + q.w * tz + (ux * ty - uy * tx)};
    return r;
}

// One frame's curls, palm orientation and tracking flags, for the fist lines.
static void fistDiagText(const HandState *h, int phys, const HtFrame *fr, const float c[4], char *buf, size_t size)
{
    HtQuat q = h->src.joint[HT_J_PALM].q;
    HtVec3 palm = h->src.joint[HT_J_PALM].p;
    HtVec3 n = qrot(q, (HtVec3){0.0f, -1.0f, 0.0f});                        // palm normal (out of the palm)
    HtVec3 th = qrot(q, (HtVec3){phys ? -1.0f : 1.0f, 0.0f, 0.0f});         // toward the thumb side
    HtVec3 fw = qrot(q, (HtVec3){0.0f, 0.0f, -1.0f});                       // wrist to knuckles
    float up = n.y, head = 0.0f, thumb = th.y, knuck = fw.y;
    const char *label, *facing = "";
    unsigned tr = h->src.jointTracked, all = 0;
    HtVec3 tt = h->src.joint[HT_J_THUMB_TIP].p, ip = h->src.joint[HT_J_INDEX_INTERMEDIATE].p;
    float tdx = tt.x - ip.x, tdy = tt.y - ip.y, tdz = tt.z - ip.z;
    if (fr->headValid)
    {
        float dx = fr->head.p.x - palm.x, dy = fr->head.p.y - palm.y, dz = fr->head.p.z - palm.z;
        float l = sqrtf(dx * dx + dy * dy + dz * dz);
        if (l > 1e-4f) head = (n.x * dx + n.y * dy + n.z * dz) / l;
    }
    if (up < -0.6f) label = "back up";
    else if (up > 0.6f) label = "palm up";
    else if (thumb > 0.6f) label = "thumb up/vertical";
    else if (thumb < -0.6f) label = "thumb down";
    else if (knuck > 0.6f) label = "knuckles up";
    else if (knuck < -0.6f) label = "knuckles down";
    else label = "tilted";
    if (head > 0.6f) facing = ", palm to head";
    else if (head < -0.6f) facing = ", palm away from head";
    for (int j = 0; j < HT_JOINT_COUNT; j++) all += (tr >> j) & 1u;
    snprintf(buf, size, "curl i/m/r/l = %.2f %.2f %.2f %.2f, palm %s%s (up %+.2f head %+.2f thumb %+.2f knuckles %+.2f), "
             "tips tracked i/m/r/l %u%u%u%u, joints tracked %u/%d, thumb tip-index %.1f cm%s%s",
             c[0], c[1], c[2], c[3], label, facing, up, head, thumb, knuck,
             (tr >> HT_J_INDEX_TIP) & 1u, (tr >> HT_J_MIDDLE_TIP) & 1u, (tr >> HT_J_RING_TIP) & 1u, (tr >> HT_J_LITTLE_TIP) & 1u,
             all, HT_JOINT_COUNT, 100.0f * sqrtf(tdx * tdx + tdy * tdy + tdz * tdz),
             h->raw[RAW_INDEX] ? ", index pinch" : "", h->raw[RAW_MIDDLE] ? ", middle pinch" : "");
}

static void fistNearEnd(int phys, unsigned now, const char *why)
{
    FistNear *f = &fistNear[phys];
    if (!f->active) return;
    f->active = 0;
    if (now - f->lastLog < FIST_NEAR_GAP_MS) return;
    f->lastLog = now;
    LOGI("hands: %s fist near miss: %s; %u ms near, ended by %s", phys ? "right" : "left", f->text, now - f->start, why);
}

// Debug: called when a tracked hand's frame lost tracking (ends an approach).
static void fistDiagLost(int phys, unsigned now)
{
    if (fistLog) fistNearEnd(phys, now, "tracking lost");
    else fistNear[phys].active = 0;
}

static void fistDiag(const HandState *h, int phys, const HtFrame *fr, int was, const float c[4], unsigned now)
{
    FistNear *f = &fistNear[phys];
    const char *side = phys ? "right" : "left";
    char buf[384];
    if (!fistLog) { f->active = 0; return; }
    if (!was && h->fist)
    {
        unsigned nearMs = f->active ? now - f->start : 0;
        if (f->active && nearMs >= FIST_NEAR_MIN_MS) fistNearEnd(phys, now, "the fist closing");
        f->active = 0;
        fistDiagText(h, phys, fr, c, buf, sizeof(buf));
        LOGI("hands: %s fist closed: %s, mean %.2f (on: mean > %.2f, each > %.2f); %u ms near before", side, buf,
             (c[0] + c[1] + c[2] + c[3]) * 0.25f, PARAM(P_FIST_ON_MEAN), PARAM(P_FIST_ON_MIN), nearMs);
        return;
    }
    if (was && !h->fist)
    {
        fistDiagText(h, phys, fr, c, buf, sizeof(buf));
        LOGI("hands: %s fist opened: %s, mean %.2f", side, buf, (c[0] + c[1] + c[2] + c[3]) * 0.25f);
        f->opened = now ? now : 1;
    }
    if (h->fist) return;
    {
        float onMean = PARAM(P_FIST_ON_MEAN), onMin = PARAM(P_FIST_ON_MIN);
        float mean = (c[0] + c[1] + c[2] + c[3]) * 0.25f, mn = c[0];
        for (int i = 1; i < 4; i++) if (c[i] < mn) mn = c[i];
        if (mean > onMean - FIST_NEAR_MEAN_BELOW && mn > onMin - FIST_NEAR_MIN_BELOW)
        {
            float score = mean - onMean < mn - onMin ? mean - onMean : mn - onMin;
            if (!f->active && f->opened && now - f->opened < FIST_NEAR_AFTER_OPEN_MS) return;   // still opening
            if (!f->active || score > f->score)
            {
                static const char fingerName[4] = {'i', 'm', 'r', 'l'};
                size_t n;
                const char *sep = "";
                if (!f->active) f->start = now;
                f->active = 1;
                f->score = score;
                fistDiagText(h, phys, fr, c, f->text, sizeof(f->text));
                n = strlen(f->text);
                n += snprintf(f->text + n, sizeof(f->text) - n, ", mean %.2f, short:", mean);
                if (n < sizeof(f->text) && !(mean > onMean))
                {
                    n += snprintf(f->text + n, sizeof(f->text) - n, " mean %.3f < %.2f", mean, onMean);
                    sep = ",";
                }
                for (int i = 0; i < 4 && n < sizeof(f->text); i++)
                    if (!(c[i] > onMin))
                    {
                        n += snprintf(f->text + n, sizeof(f->text) - n, "%s %c %.3f < %.2f", sep, fingerName[i], c[i], onMin);
                        sep = ",";
                    }
            }
        }
        else fistNearEnd(phys, now, "opening");
    }
}

static void fistShape(HandState *h, int phys, const HtFrame *fr, unsigned now)
{
    float ci = fingerCurl(&h->src, HT_J_INDEX_METACARPAL), cm = fingerCurl(&h->src, HT_J_MIDDLE_METACARPAL);
    float cr = fingerCurl(&h->src, HT_J_RING_METACARPAL), cl = fingerCurl(&h->src, HT_J_LITTLE_METACARPAL);
    int was = h->fist;
    if (!h->fist)
    {
        float onMin = PARAM(P_FIST_ON_MIN);
        h->fist = (ci + cm + cr + cl) * 0.25f > PARAM(P_FIST_ON_MEAN) && ci > onMin && cm > onMin && cr > onMin && cl > onMin;
    }
    else h->fist = !(cm < PARAM(P_FIST_OFF_MIDDLE) || (ci + cr + cl) / 3.0f < PARAM(P_FIST_OFF_OTHERS));
    if (fistLog || fistNear[phys].active)
    {
        float c[4] = {ci, cm, cr, cl};
        fistDiag(h, phys, fr, was, c, now);
    }
}

static HtVec3 hv(float x, float y, float z) { HtVec3 v = {x, y, z}; return v; }
static HtVec3 hsub(HtVec3 a, HtVec3 b) { return hv(a.x - b.x, a.y - b.y, a.z - b.z); }
static float hdot(HtVec3 a, HtVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static HtVec3 hcross(HtVec3 a, HtVec3 b)
{
    return hv(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static HtVec3 hnorm(HtVec3 a)
{
    float l = sqrtf(hdot(a, a));
    return l > 1e-6f ? hv(a.x / l, a.y / l, a.z / l) : hv(0.0f, 0.0f, 0.0f);
}

// The fist's direction from the pivot (the head when it closed): yaw about +Y (left positive,
// 0 = -Z) and pitch (up positive), radians.
static void fistAngles(const HandState *h, HtVec3 palm, float *yaw, float *pitch)
{
    HtVec3 v = hsub(palm, h->fistPivot);
    *yaw = atan2f(-v.x, -v.z);
    *pitch = atan2f(v.y, sqrtf(v.x * v.x + v.z * v.z));
}

// Sector of an in-plane direction (x right, y up), clockwise from up (as xrradial.c).
static int discSectorOf(float x, float y)
{
    const float twoPi = 2.0f * (float)M_PI, w = twoPi / SECTOR_COUNT;
    float a = atan2f(x, y);
    if (a < 0.0f) a += twoPi;
    return (int)floorf(a / w + 0.5f) % SECTOR_COUNT;
}

// Sets the disc plane at a hand position: normal from there to the head, right = up x normal.
static void planeAt(HtVec3 palm, const HtFrame *fr, HtVec3 *pivot, HtVec3 *right, HtVec3 *up, HtVec3 *normal)
{
    *pivot = fr->headValid ? fr->head.p : hv(palm.x, palm.y + 0.25f, palm.z + 0.35f);
    *normal = hnorm(hsub(*pivot, palm));
    *right = hnorm(hcross(hv(0.0f, 1.0f, 0.0f), *normal));
    if (hdot(*right, *right) < 0.5f) *right = hv(1.0f, 0.0f, 0.0f);   // straight below the head
    *up = hcross(*normal, *right);
}

// The modifier disc's selection (fist.drag or a pinch drag), one frame: the hand's offset from
// the disc's centre in its plane, metres. Past disc_drag_cm the sector in that direction is locked
// and its keys held until the disc ends. Returns whether the disc is to be shown (not after a pick).
static int discStep(int role, HandState *h, const char *who, unsigned since, XrHandsOutput *out, unsigned now)
{
    HtVec3 d = hsub(h->src.joint[HT_J_PALM].p, h->discOrigin);
    float x = hdot(d, h->discRight), y = hdot(d, h->discUp);
    if (h->discSector < 0 && sqrtf(x * x + y * y) * 100.0f >= PARAM(P_DISC_DRAG_CM))
    {
        int sct = discSectorOf(x, y);
        if (sector[sct].type != ACT_NONE)
        {
            h->discSector = sct;
            h->prevSector = 0;
            out->sounds |= XRHANDS_SOUND_PICK;
            LOGI("hands: %s %s -> disc %s (%s, sector %s, %.1f cm, %u ms after closing)", who, roleName[role],
                 sector[sct].text, actionLabel(&sector[sct]), sectorName[sct], sqrtf(x * x + y * y) * 100.0f, now - since);
        }
        else if (!h->discEmptyLogged)
        {
            h->discEmptyLogged = 1;
            LOGI("hands: %s %s disc: sector %s is unbound, nothing picked", who, roleName[role], sectorName[sct]);
        }
    }
    if (h->discSector >= 0)
    {
        holdAction(&sector[h->discSector], 1, &h->prevSector, out);
        out->label = actionLabel(&sector[h->discSector]);
        return 0;
    }
    return 1;
}

static void discRelease(int role, HandState *h, const char *who, const char *why, XrHandsOutput *out)
{
    if (h->discSector >= 0)
    {
        LOGI("hands: %s %s disc %s released (%s)", roleName[role], who, actionLabel(&sector[h->discSector]), why);
        out->sounds |= XRHANDS_SOUND_END;
    }
    else LOGI("hands: %s %s disc closed without a pick (%s)", roleName[role], who, why);
    h->discSector = -1;
}

// Orbit and zoom, for the fist and the pinch camera. Start: this palm position is the reference
// (no jump); step: what the palm did since the last frame.
static void orbitStart(HandState *h, HtVec3 palm)
{
    fistAngles(h, palm, &h->grabYaw, &h->grabPitch);
    h->grabTotalYaw = h->grabTotalPitch = 0.0f;
}

static void orbitStep(HandState *h, HtVec3 palm, XrHandsOutput *out)
{
    float yaw, pitch, dy;
    fistAngles(h, palm, &yaw, &pitch);
    dy = yaw - h->grabYaw;
    if (dy > (float)M_PI) dy -= 2.0f * (float)M_PI;
    if (dy < -(float)M_PI) dy += 2.0f * (float)M_PI;
    out->orbitYaw += dy;
    out->orbitPitch += pitch - h->grabPitch;
    h->grabTotalYaw += dy;
    h->grabTotalPitch += pitch - h->grabPitch;
    h->grabYaw = yaw;
    h->grabPitch = pitch;
}

static void zoomStart(HandState *h, HtVec3 palm)
{
    h->fistRef = palm;
    h->zoomApplied = 0.0f;
}

static void zoomStep(HandState *h, HtVec3 palm, XrHandsOutput *out)
{   // pulled toward the head = closer: x2 per zoom_cm_per_double (CAMERA SENSITIVITY in xr.c)
    float towardsCm = hdot(hsub(palm, h->fistRef), h->fistNormal) * 100.0f;
    float per = PARAM(P_ZOOM_CM_PER_DOUBLE) > 0.5f ? PARAM(P_ZOOM_CM_PER_DOUBLE) : 0.5f;
    float target = -towardsCm / per * (float)M_LN2;
    out->zoomLog += target - h->zoomApplied;
    h->zoomApplied = target;
    out->zooming = 1;
}

static void fistEnd(int role, HandState *h, const char *why, XrHandsOutput *out)
{
    switch (h->fistMode)
    {
        case FIST_GRAB:
            LOGI("hands: %s fist grab ended (%s): turned %.0f deg, %.0f deg up (before CAMERA SENSITIVITY)",
                 roleName[role], why, h->grabTotalYaw * 180.0f / (float)M_PI, h->grabTotalPitch * 180.0f / (float)M_PI);
            out->sounds |= XRHANDS_SOUND_END;
            rayGlide(h);
            break;
        case FIST_ZOOM:
            LOGI("hands: %s fist zoom ended (%s), x%.2f", roleName[role], why, expf(h->zoomApplied));
            out->sounds |= XRHANDS_SOUND_END;
            break;
        case FIST_DISC:
            discRelease(role, h, "fist", why, out);
            break;
    }
    h->fistMode = FIST_NONE;
    h->discSector = -1;
}

// One role's fist this frame. live: a bare hand, tracked, no system gesture. Returns whether the
// modifier disc of fist.drag is to be shown.
static int fistUpdate(int role, int phys, HandState *h, int live, int fistAllowed, const HtFrame *fr,
                      XrHandsOutput *out, unsigned now)
{
    const Action *drag = &binding[role][IN_FIST_DRAG], *depth = &binding[role][IN_FIST_DEPTH];
    int grabBound = drag->type == ACT_CAMERA && drag->camera == CAMERA_GRAB;
    int discBound = drag->type == ACT_DISC && drag->disc == DISC_MODIFIERS;
    int zoomBound = depth->type == ACT_CAMERA && depth->camera == CAMERA_ZOOM;
    HtVec3 palm = h->src.joint[HT_J_PALM].p, d;

    if (!live || !h->fist || (!grabBound && !discBound && !zoomBound))
    {
        const char *why = !live ? (h->device != XRHANDS_HANDS ? "controller" : !h->tracked ? "tracking lost" : "system gesture")
                                : !h->fist ? "fist opened" : "unbound";
        if (h->fistMode != FIST_NONE && h->fistMode != FIST_ARMED && h->fistMode != FIST_IGNORED) fistEnd(role, h, why, out);
        h->fistMode = FIST_NONE;
        if (h->pdFinger < 0) h->discSector = -1;
        return 0;
    }
    if (h->fistMode == FIST_NONE)
    {   // it just closed (or tracking found it closed: xrHandsUpdate made it FIST_IGNORED)
        if (!fistAllowed)
        {
            h->fistMode = FIST_IGNORED;
            LOGI("hands: %s fist closed while the XR or radial menu has the input: ignored until it opens", roleName[role]);
            return 0;
        }
        h->fistMode = FIST_ARMED;
        h->fistTicks = now ? now : 1;
        h->fistStart = palm;
        planeAt(palm, fr, &h->fistPivot, &h->fistRight, &h->fistUp, &h->fistNormal);
        if (discBound)
        {   // (no pinch disc now: the fist masked the pinches, which ended it)
            h->discOrigin = palm;
            h->discRight = h->fistRight;
            h->discUp = h->fistUp;
            h->discNormal = h->fistNormal;
            h->discSector = -1;
            h->discEmptyLogged = 0;
        }
    }
    if (h->fistMode == FIST_IGNORED) return 0;
    d = hsub(palm, h->fistStart);

    if (h->fistMode == FIST_ARMED)
    {
        float inPlaneX = hdot(d, h->fistRight), inPlaneY = hdot(d, h->fistUp);
        float inPlane = sqrtf(inPlaneX * inPlaneX + inPlaneY * inPlaneY), towards = hdot(d, h->fistNormal);
        float moved = sqrtf(hdot(d, d)) * 100.0f;
        int depthOnly = zoomBound && !grabBound && !discBound;
        float decideCm = grabBound && !zoomBound ? PARAM(P_GRAB_DEADZONE_CM) : PARAM(P_FIST_DECIDE_CM);
        // depth only (the modifier default since format 5): only the depth component counts, so a
        // fist drifting sideways or up doesn't start anything
        if (depthOnly ? fabsf(towards) * 100.0f >= decideCm : moved >= decideCm)
        {
            int depthWins = zoomBound && (depthOnly || fabsf(towards) > inPlane);
            if (depthWins)
            {
                h->fistMode = FIST_ZOOM;
                zoomStart(h, palm);
                out->sounds |= XRHANDS_SOUND_START;
                LOGI("hands: fist %s -> zoom (moved %.1f cm: %.1f cm %s, %.1f cm in the plane%s, %u ms after closing)",
                     roleName[role], moved, fabsf(towards) * 100.0f, towards > 0.0f ? "toward the head" : "away",
                     inPlane * 100.0f, depthOnly ? " (ignored: depth only)" : "", now - h->fistTicks);
            }
            else if (grabBound)
            {
                h->fistMode = FIST_GRAB;
                orbitStart(h, palm);
                h->frozenRay = h->lastRay;
                out->sounds |= XRHANDS_SOUND_START;
                LOGI("hands: fist %s -> grab (moved %.1f cm, %u ms after closing): orbit", roleName[role], moved,
                     now - h->fistTicks);
            }
            else if (discBound)
            {
                h->fistMode = FIST_DISC;
                LOGI("hands: fist %s -> disc (moved %.1f cm: %.1f cm in the plane, %.1f cm %s, %u ms after closing)",
                     roleName[role], moved, inPlane * 100.0f, fabsf(towards) * 100.0f,
                     towards > 0.0f ? "toward the head" : "away", now - h->fistTicks);
            }
        }
        if (h->fistMode == FIST_ARMED)
        {   // not decided yet: the disc may show as a reminder (no keys)
            return discBound && PARAM(P_DISC_SHOW_MS) > 0.0f && now - h->fistTicks >= (unsigned)PARAM(P_DISC_SHOW_MS);
        }
    }

    switch (h->fistMode)
    {
        case FIST_GRAB:
            orbitStep(h, palm, out);
            out->grabbing[phys] = 1;
            break;
        case FIST_ZOOM:
            zoomStep(h, palm, out);
            break;
        case FIST_DISC:
            return discStep(role, h, "fist", h->fistTicks, out, now);
    }
    return 0;
}

/*-----------------------------------------------------------------------------
    The pinch disc (index.drag / middle.drag = disc:modifiers; the modifier
    default since format 5 is the middle pinch, 2026-12-15 after the tutorial
    run, where the fist's disc and zoom kept being mistaken for each other).
    The pinch closing fixes the disc (centre at the palm, plane facing the head);
    the hand dragged disc_drag_cm in that plane picks the sector there, locked
    until the pinch opens. A pinch without a drag does nothing (the disc shows as
    a reminder after disc_show_ms, or once the hand moved fist_decide_cm in the
    plane). While it goes on, that pinch is released only below its
    *_pinch_off_drag threshold. Ends: the pinch opens, tracking loss, a controller,
    a system gesture, a mask (xrHandsMaskHeld) or a fist (it masks the pinches).
    Not started while the XR or radial menu has the input (fistAllowed).
    With a hold on the same finger (Shift on the index, the default without
    microgestures) the hold is down until a sector is picked, the lower off threshold
    counts once the disc shows, and while the hold is in use (a pointer click before
    the pick, or move mode, where Shift is the height) the pinch stays the hold until
    it opens. Only the pointer's index counts for that: its middle pinch is the camera,
    and an idle Aura hand can read as one for seconds.
-----------------------------------------------------------------------------*/
static int pinchDisc(int role, HandState *h, int r, int down, int live, int fistAllowed, int moveMode, int pointerClick,
                     const HtFrame *fr, XrHandsOutput *out, unsigned now)
{
    const Action *a = &binding[role][r == RAW_INDEX ? IN_INDEX_DRAG : IN_MIDDLE_DRAG];
    int bound = a->type == ACT_DISC && a->disc == DISC_MODIFIERS && a->step <= IMPLEMENTED_STEP;
    int holdBound = binding[role][r == RAW_INDEX ? IN_INDEX_HOLD : IN_MIDDLE_HOLD].type != ACT_NONE;
    if (!down || !bound) h->loose &= ~(1u << r);
    if (h->pdFinger == r && (!down || !bound))
    {
        const char *why = !bound ? "unbound" : !live ? (h->device != XRHANDS_HANDS ? "controller" : !h->tracked ? "tracking lost" :
                                                         "system gesture")
                        : h->fist ? "fist" : h->raw[r] ? "masked" : "pinch opened";
        discRelease(role, h, pinchName[r], why, out);
        if (h->byDistance[r])   // (strength = (5 cm - distance) / 3.5 cm)
            LOGI("hands: %s %s disc: held %u ms, lowest strength while held %.2f (from the tip distance, off at %.1f cm)",
                 roleName[role], pinchName[r], now - h->pdTicks, h->pdMinStrength,
                 PARAM(r == RAW_INDEX ? P_INDEX_OFF_CM : P_MIDDLE_OFF_CM) + DRAG_OFF_EXTRA_CM);
        else
            LOGI("hands: %s %s disc: held %u ms, lowest strength while held %.2f (off threshold %.2f)", roleName[role],
                 pinchName[r], now - h->pdTicks, h->pdMinStrength,
                 PARAM(r == RAW_INDEX ? P_INDEX_OFF_DRAG : P_MIDDLE_OFF_DRAG));
        h->pdFinger = -1;
        return 0;
    }
    if (!bound) return 0;
    if (h->pdFinger < 0 && down && !h->pressed[r])
    {   // the pinch just closed
        if (!fistAllowed)
        {
            LOGI("hands: %s %s closed while the XR or radial menu has the input: no disc", roleName[role], pinchName[r]);
            return 0;
        }
        if (h->fistMode != FIST_NONE && h->fistMode != FIST_IGNORED) return 0;
        h->pdFinger = r;
        if (!holdBound) h->loose |= 1u << r;
        h->pdTicks = now ? now : 1;
        h->pdMinStrength = h->strength[r];
        h->discOrigin = h->src.joint[HT_J_PALM].p;
        {
            HtVec3 pivot;
            planeAt(h->discOrigin, fr, &pivot, &h->discRight, &h->discUp, &h->discNormal);
        }
        h->discSector = -1;
        h->discEmptyLogged = 0;
        LOGI("hands: %s %s closed (strength %.2f): modifier disc armed", roleName[role], pinchName[r], h->strength[r]);
    }
    if (h->pdFinger != r) return 0;
    if (holdBound && h->discSector < 0 && (pointerClick || moveMode))
    {
        LOGI("hands: %s %s: %s, no disc from this pinch", roleName[role], pinchName[r],
             pointerClick ? "the pointer hand clicked" : "move mode");
        h->pdFinger = -1;
        return 0;
    }
    if (h->strength[r] < h->pdMinStrength) h->pdMinStrength = h->strength[r];
    {
        int show = discStep(role, h, pinchName[r], h->pdTicks, out, now);
        if (h->discSector >= 0) h->tapOk[r] = 0;   // a drag that picked is not a tap
        if (show && h->discSector < 0)
        {   // before a pick: shown after disc_show_ms, or once the hand moved in the plane
            HtVec3 d = hsub(h->src.joint[HT_J_PALM].p, h->discOrigin);
            float x = hdot(d, h->discRight), y = hdot(d, h->discUp);
            int moved = sqrtf(x * x + y * y) * 100.0f >= PARAM(P_FIST_DECIDE_CM);
            show = (PARAM(P_DISC_SHOW_MS) > 0.0f && now - h->pdTicks >= (unsigned)PARAM(P_DISC_SHOW_MS)) || moved;
            if (show) h->loose |= 1u << r;
        }
        if (h->discSector >= 0) h->loose |= 1u << r;
        return show;
    }
}

/*-----------------------------------------------------------------------------
    The pinch camera, the default on devices without microgestures (where the fist
    is unusable): index.drag / middle.drag = camera:grab (the pointer's middle pinch
    held and moved = orbit) and middle.depth = camera:zoom (the modifier's middle pinch
    pushed / pulled = zoom).
    - Orbit: the pinch closing freezes the ray. Past pinch_deadzone_cm in the plane
      facing the head it orbits as the fist does. Opened without that, however
      slowly: a click, the finger's hold action down for PCAM_CLICK_FRAMES at the
      frozen ray. The hold can't go down earlier: a right button held and moved is
      the game's own camera drag.
    - Zoom: past fist_decide_cm toward / away from the head it zooms as the fist does;
      in-plane motion and the pointer hand don't matter.
    Tracking loss, a controller, a system gesture or a mask (xrHandsMaskHeld) end it
    without a click. While the XR or radial menu has the input (fistAllowed) nothing
    starts; a still pinch clicks as ever.
    Returns whether the click is down this frame.
-----------------------------------------------------------------------------*/
// The game polls the button's state once a frame; one frame more than it needs.
#define PCAM_CLICK_FRAMES 2
static int pinchCamera(int role, int phys, HandState *h, int r, int down, int live, int clickAllowed, int fistAllowed,
                       const HtFrame *fr, XrHandsOutput *out, unsigned now)
{
    int orbit = pinchOrbitBound(role, r), bound = orbit || pinchZoomBound(role, r);
    HtVec3 palm = h->src.joint[HT_J_PALM].p, d;
    float x, y, inPlane, towards;

    if (h->pcMode == PCAM_CLICK && h->pcFinger == r)
    {
        if (orbit && live && !down && h->pcFrames < PCAM_CLICK_FRAMES)
        {
            h->pcFrames++;
            return 1;
        }
        pinchCameraSet(h, PCAM_NONE);
    }
    else if (h->pcMode != PCAM_NONE && h->pcFinger == r && (!down || !bound))
    {
        int click = orbit && live && !h->raw[r] && h->pcMode == PCAM_ARMED && clickAllowed;
        const char *why = !bound ? "unbound" : !live ? (h->device != XRHANDS_HANDS ? "controller" : !h->tracked ? "tracking lost" :
                                                         "system gesture")
                        : h->raw[r] ? "masked" : "pinch opened";
        char did[96] = "";
        if (h->pcMode == PCAM_ORBIT)
            snprintf(did, sizeof(did), ": turned %.0f deg, %.0f deg up (before CAMERA SENSITIVITY)",
                     h->grabTotalYaw * 180.0f / (float)M_PI, h->grabTotalPitch * 180.0f / (float)M_PI);
        else if (h->pcMode == PCAM_ZOOM) snprintf(did, sizeof(did), ": x%.2f", expf(h->zoomApplied));
        else if (h->pcMode == PCAM_ARMED && orbit) snprintf(did, sizeof(did), click ? ": click" : ": no click");
        LOGI("hands: %s %s camera %s ended (%s)%s; held %u ms, at most %.1f cm in the plane, %.1f cm in depth, "
             "lowest strength %.2f%s", roleName[role], pinchName[r], pcamModeName[h->pcMode], why, did, now - h->pcTicks,
             h->pcMaxPlane, h->pcMaxDepth, h->pcMinStrength, h->byDistance[r] ? " (from the tip distance)" : "");
        if (h->pcMode == PCAM_ORBIT || h->pcMode == PCAM_ZOOM) out->sounds |= XRHANDS_SOUND_END;
        if (click)
        {
            pinchCameraSet(h, PCAM_CLICK);
            h->pcFrames = 1;
            return 1;
        }
        pinchCameraSet(h, PCAM_NONE);
    }
    if (!bound) return 0;
    if (h->pcMode == PCAM_NONE && down && !h->pressed[r])
    {   // the pinch just closed
        h->pcMode = PCAM_ARMED;
        h->pcFinger = r;
        h->pcTicks = now;
        h->pcMaxPlane = h->pcMaxDepth = 0.0f;
        h->pcMinStrength = h->strength[r];
        h->pcRay = orbit && h->lastOutValid;
        h->frozenRay = h->lastOut;      // (this frame's, steadied while the pinch closed)
        h->fistStart = palm;
        planeAt(palm, fr, &h->fistPivot, &h->fistRight, &h->fistUp, &h->fistNormal);
    }
    if (h->pcMode == PCAM_NONE || h->pcFinger != r) return 0;

    if (h->strength[r] < h->pcMinStrength) h->pcMinStrength = h->strength[r];
    d = hsub(palm, h->fistStart);
    x = hdot(d, h->fistRight) * 100.0f;
    y = hdot(d, h->fistUp) * 100.0f;
    inPlane = sqrtf(x * x + y * y);
    towards = hdot(d, h->fistNormal) * 100.0f;
    if (inPlane > h->pcMaxPlane) h->pcMaxPlane = inPlane;
    if (fabsf(towards) > h->pcMaxDepth) h->pcMaxDepth = fabsf(towards);

    if (h->pcMode == PCAM_ARMED && (orbit ? inPlane >= PARAM(P_PINCH_DEADZONE_CM) : fabsf(towards) >= PARAM(P_FIST_DECIDE_CM)))
    {
        int mode = !fistAllowed ? PCAM_SPENT : orbit ? PCAM_ORBIT : PCAM_ZOOM;
        LOGI("hands: %s %s camera -> %s (moved %.1f cm in the plane: %.1f right, %.1f up; %.1f cm %s; %u ms after closing)%s",
             roleName[role], pinchName[r], pcamModeName[mode], inPlane, x, y, fabsf(towards),
             towards > 0.0f ? "toward the head" : "away", now - h->pcTicks,
             fistAllowed ? "" : ": the XR or radial menu has the input");
        pinchCameraSet(h, mode);
        if (mode != PCAM_SPENT)
        {
            h->tapOk[r] = 0;        // (a drag is not a tap)
            out->sounds |= XRHANDS_SOUND_START;
        }
        if (mode == PCAM_ORBIT) orbitStart(h, palm);
        else if (mode == PCAM_ZOOM) zoomStart(h, palm);
    }
    if (h->pcMode == PCAM_ORBIT)
    {
        orbitStep(h, palm, out);
        out->grabbing[phys] = 1;
    }
    else if (h->pcMode == PCAM_ZOOM) zoomStep(h, palm, out);
    return 0;
}

// The disc's picture (xr.c draws it through xrradial.c): fades in while shown, out after a pick or end.
static void discDraw(HandState *h, int show, XrHandsOutput *out, unsigned now)
{
    float ms = h->discFadeTicks ? (float)(now - h->discFadeTicks) : 0.0f;
    h->discFadeTicks = now ? now : 1;
    if (ms > 100.0f) ms = 100.0f;
    h->discAlpha += show ? ms / DISC_FADE_IN_MS : -ms / DISC_FADE_OUT_MS;
    if (h->discAlpha > 1.0f) h->discAlpha = 1.0f;
    if (h->discAlpha <= 0.0f)
    {
        h->discAlpha = 0.0f;
        return;
    }
    out->discShown = 1;
    out->discAlpha = h->discAlpha;
    out->discCentre = h->discOrigin;
    out->discRight = h->discRight;
    out->discUp = h->discUp;
    out->discNormal = h->discNormal;
    out->discRadiusM = PARAM(P_DISC_DRAG_CM) * 0.01f;
    if (h->tracked)
    {
        HtVec3 dd = hsub(h->src.joint[HT_J_PALM].p, h->discOrigin);
        out->discHandX = hdot(dd, h->discRight);
        out->discHandY = hdot(dd, h->discUp);
    }
    out->discSector = h->discSector;
    for (int i = 0; i < SECTOR_COUNT; i++)
    {
        out->discLabel[i] = sector[i].type != ACT_NONE ? actionLabel(&sector[i]) : NULL;
        out->discKeys[i] = sector[i].type != ACT_NONE ? strchr(sector[i].text, ':') + 1 : NULL;
    }
}

/*-----------------------------------------------------------------------------
    Palm up (H5; Docs/hand-gesture-design.md sections 5 and 16): the modifier
    hand's palm turned up and held palm_up_ms. Bound to disc:commands (default) it
    asks xr.c to open the radial menu above the palm (palmOpen, once); the tracked
    palm turned down again for PALM_CLOSE_MS asks to close it (palmClose). Toggle
    edges, not a level: after it opened, the palm has to go down before it can open
    the menu again (a command that closed the menu while the palm is still up
    doesn't reopen it). Tracking loss keeps the state (the pointer hand reaching
    over the palm to poke the disc hides it from the cameras); a controller in the
    hand forgets it. Bound to a key, button or command it is a plain hold input.

    "Palm up" is the palm's normal against world up (palm_up_on, palm_up_off; H0: dot on > 0.70, off <
    0.59), not "palm facing the head", so on the right hand (left-handed mode) it
    stays clear of the system gesture as far as the pose allows. A fist or a pinch
    on that hand doesn't start it (a pinch with the palm facing the head is the
    system menu gesture on the left hand, Meta home on the right).
-----------------------------------------------------------------------------*/
#define PALM_CLOSE_MS  300

static float palmUpDot(const HtHand *s)
{   // the palm faces the joint's -Y: n = q * (0, -1, 0), its world y
    HtQuat q = s->joint[HT_J_PALM].q;
    return -(1.0f - 2.0f * (q.x * q.x + q.z * q.z));
}

static void palmUpdate(int role, HandState *h, int bare, XrHandsOutput *out, unsigned now)
{
    const Action *a = &binding[role][IN_PALM_UP];
    int disc = a->type == ACT_DISC && a->disc == DISC_COMMANDS;
    int held;
    if (a->type == ACT_NONE || !bare)
    {
        if (h->palmState != PALM_DOWN) LOGI("hands: %s palm up forgotten (%s)", roleName[role], bare ? "unbound" : "controller");
        h->palmState = PALM_DOWN;
        h->palmRaw = 0;
        holdAction(a, 0, &h->prevPalmHold, out);
        return;
    }
    if (h->tracked)
    {
        float up = palmUpDot(&h->src);
        h->palmRaw = h->palmRaw ? up > PARAM(P_PALM_UP_OFF) : up > PARAM(P_PALM_UP_ON);
    }
    switch (h->palmState)
    {
        case PALM_DOWN:
            if (h->tracked && h->palmRaw && !h->fist && !h->raw[RAW_INDEX] && !h->raw[RAW_MIDDLE] &&
                (h->fistMode == FIST_NONE || h->fistMode == FIST_IGNORED))
            {
                h->palmState = PALM_RISING;
                h->palmTicks = now ? now : 1;
            }
            break;
        case PALM_RISING:
            if (!h->tracked || !h->palmRaw || h->fist || h->raw[RAW_INDEX] || h->raw[RAW_MIDDLE]) h->palmState = PALM_DOWN;
            else if (now - h->palmTicks >= (unsigned)PARAM(P_PALM_UP_MS))
            {
                h->palmState = PALM_HELD;
                LOGI("hands: %s palm up %u ms -> %s", roleName[role], now - h->palmTicks, a->text);
                if (disc) out->palmOpen = 1;
            }
            break;
        case PALM_HELD:
            if (h->tracked && !h->palmRaw)
            {
                h->palmState = PALM_FALLING;
                h->palmTicks = now ? now : 1;
            }
            break;
        case PALM_FALLING:
            if (!h->tracked) break;
            if (h->palmRaw) h->palmState = PALM_HELD;
            else if (now - h->palmTicks >= PALM_CLOSE_MS)
            {
                h->palmState = PALM_DOWN;
                LOGI("hands: %s palm turned down (%u ms)", roleName[role], now - h->palmTicks);
                if (disc) out->palmClose = 1;
            }
            break;
        case PALM_WAIT:     // (masked while up: counts again once it went down)
            if (h->tracked && !h->palmRaw) h->palmState = PALM_DOWN;
            break;
    }
    held = h->palmState == PALM_HELD || h->palmState == PALM_FALLING;
    if (!disc) holdAction(a, held, &h->prevPalmHold, out);
}

/*-----------------------------------------------------------------------------
    The system menu gesture (H5): left palm facing the head + index pinch, which
    Meta reports as XR_FB_hand_tracking_aim's MENU_PRESSED bit; it is the left
    controller's menu button (xr.c: short = pause, long = XR settings menu).
    Whether the runtime keeps the bit on while the pinch is held or gives a short
    pulse (at the press or at the release) is not documented, so the press is
    taken as: the bit, or an index pinch that closed while the system gesture was
    on (the pinch the system reads as the menu press), as long as it stays closed,
    with MENU_HOLDOVER_MS to bridge a pulse that comes right after the pinch opens.
    Every way gives one press of the pinch's real length. Logged with how the bit
    behaved, to settle the open question (design section 12).
-----------------------------------------------------------------------------*/
#define MENU_HOLDOVER_MS 150
static unsigned debugMenuUntil;     // debug.hw.handmenu: the bit simulated until then

static void menuGesture(HandState *h, XrHandsOutput *out, unsigned now)
{
    int bit = (h->src.sys & HT_SYS_MENU_PRESSED) != 0 || (debugMenuUntil && (int)(debugMenuUntil - now) > 0);
    int on, rawIndex = h->tracked && h->raw[RAW_INDEX];
    if (rawIndex && !h->menuRawPrev) h->menuPinch = h->systemGesture;   // closed in the system gesture
    if (!rawIndex) h->menuPinch = 0;
    h->menuRawPrev = rawIndex;
    on = bit || h->menuPinch;
    if (on) h->menuLastOn = now ? now : 1;
    if (bit) h->menuBitFrames++;
    if (!h->menuOut && on)
    {
        h->menuOut = 1;
        h->menuOnTicks = now;
        h->menuBitFrames = bit ? 1 : 0;
        LOGI("hands: menu gesture down (%s)", bit && h->menuPinch ? "runtime bit + pinch" : bit ? "runtime bit" : "pinch in the system gesture");
    }
    else if (h->menuOut && !on && now - h->menuLastOn >= MENU_HOLDOVER_MS)
    {
        h->menuOut = 0;
        LOGI("hands: menu gesture up after %u ms (runtime bit on %d frame(s) of it)", h->menuLastOn - h->menuOnTicks,
             h->menuBitFrames);
    }
    if (h->menuOut) out->menu = 1;
}

// Debug: debug.hw.handmenu "<ms>" simulates the runtime's menu bit on the left hand for that long
// (20 = a pulse, 800 = a long press); runs when the value changes, "#n" to repeat. XR Operator
// can't inject the system menu gesture (its hand tools only shape the joints).
static void pollDebugMenu(void)
{
#ifdef __ANDROID__
    static char last[PROP_VALUE_MAX];
    static int first = 1;
    char value[PROP_VALUE_MAX] = "";
    int ms;
    __system_property_get("debug.hw.handmenu", value);
    if (first)
    {
        first = 0;
        strcpy(last, value);
        return;
    }
    if (!strcmp(value, last)) return;
    strcpy(last, value);
    ms = atoi(value);
    if (ms <= 0) return;
    debugMenuUntil = SDL_GetTicks() + (unsigned)ms;
    if (!debugMenuUntil) debugMenuUntil = 1;
    LOGI("hands: debug: menu gesture bit for %d ms injected", ms);
#endif
}

int xrHandsHelpDevice(int i)
{
    int device = xrHelpDevice(htSourceProfile(i));
    if (inputMode == 2) return XRHELP_DEVICE_HAND;
    if (inputMode == 0 && device == XRHELP_DEVICE_HAND) return XRHELP_DEVICE_CONTROLLER;
    return device;
}
int xrHandsNoMicro(void) { return noMicro; }
int xrHandsBindingsChanged(void) { return bindingsChanged; }

void xrHandsUpdate(int pointerHand, int fistAllowed, int moveMode, XrHandsOutput *out)
{
    static unsigned bindingPoll;
    int testing = xrHandTestMode() != 0;
    unsigned now = SDL_GetTicks();

    memset(out, 0, sizeof(*out));
    readSwitches();
    pollDebugMicro(pointerHand);
    pollDebugMenu();
    if (now - bindingPoll >= 500 || bindingPoll == 0)
    {
        bindingPoll = now ? now : 1;
        loadBindings();
    }

    for (int i = 0; i < 2; i++)
    {
        HandState *h = &hand[i];
        int role = i == pointerHand ? ROLE_POINTER : ROLE_MODIFIER;
        int device;
        const char *profile = htSourceProfile(i);
        device = inputMode == 2 ? XRHANDS_HANDS :
                 strstr(profile, "hand_interaction") ? XRHANDS_HANDS : XRHANDS_CONTROLLER;
        if (inputMode == 0) device = XRHANDS_CONTROLLER;
        if (device != h->device)
        {
            unsigned since = htSourceProfileChangeTicks(i);
            LOGI("hands: %s -> %s (profile %s, %u ms after the profile event)", i ? "right" : "left",
                 xrHandsDeviceName(device), profile, since ? now - since : 0);
            h->device = device;
            h->usableSince = device == XRHANDS_HANDS ? (since ? since : now) : 0;
            h->wasTracked = 0;      // a bare hand's pinches count only after an open hand was seen
            memset(h->prevHold, 0, sizeof(h->prevHold));
            memset(h->pressed, 0, sizeof(h->pressed));
            memset(h->tapOk, 0, sizeof(h->tapOk));
            h->microPending = 0;
            h->steadying = h->blending = 0;
            if (device == XRHANDS_HANDS && !htSourceStart()) LOGI("hands: hand trackers unavailable");
        }
        out->device[i] = device;
        if (h->menuOut && (device != XRHANDS_HANDS || !frameFresh || !lastFrame.hand[i].tracked))
        {   // (a held menu gesture ends with the hand: no stuck menu button)
            LOGI("hands: menu gesture up (%s)", device != XRHANDS_HANDS ? "controller" : "tracking lost");
            h->menuOut = h->menuPinch = h->menuRawPrev = 0;
        }
        if (device != XRHANDS_HANDS)
        {
            memset(h->raw, 0, sizeof(h->raw));
            h->masked = 0;
            h->tracked = 0;
            h->fist = 0;
            h->microPending = 0;
            continue;
        }
        h->microPending |= debugMicro[i];   // (debug.hw.handmicro: as if the source reported it)
        debugMicro[i] = 0;
        if (!frameFresh)
        {   // (no new frame: nothing held; pending microgestures wait for one)
            memset(h->raw, 0, sizeof(h->raw));
            h->masked = 0;
            h->tracked = 0;
            h->fist = 0;
            continue;
        }
        h->src = lastFrame.hand[i];
        h->microPending |= h->src.microMask;
        h->tracked = h->src.tracked;
        if (!h->tracked)
        {
            if (h->wasTracked) LOGI("hands: %s hand lost by tracking: everything it held is released", i ? "right" : "left");
            fistDiagLost(i, now);
            h->wasTracked = 0;
            memset(h->raw, 0, sizeof(h->raw));
            memset(h->prevHold, 0, sizeof(h->prevHold));
            h->steadying = h->blending = 0;
            h->fist = 0;
            continue;
        }
        {   // open hand (microgesture gating): middle, ring and little fingers mostly straight
            float c = (fingerCurl(&h->src, HT_J_MIDDLE_METACARPAL) + fingerCurl(&h->src, HT_J_RING_METACARPAL) +
                       fingerCurl(&h->src, HT_J_LITTLE_METACARPAL)) / 3.0f;
            h->open = c < OPEN_CURL;
            if (h->open) h->lastOpen = now ? now : 1;
        }
        pinch(h, RAW_INDEX, 0, P_INDEX_ON, P_INDEX_OFF, P_INDEX_OFF_DRAG, P_INDEX_ON_CM, P_INDEX_OFF_CM);
        pinch(h, RAW_MIDDLE, 1, P_MIDDLE_ON, P_MIDDLE_OFF, P_MIDDLE_OFF_DRAG, P_MIDDLE_ON_CM, P_MIDDLE_OFF_CM);
        pinchExclusive(h, i);
        // Without microgestures an unbound fist is no fist at all: a relaxed hand may read as one
        // there, and it would mask the pinches. (With them it still masks: in the microgesture
        // pose the thumb rests on the curled index.)
        if (noMicro && binding[role][IN_FIST_DRAG].type == ACT_NONE && binding[role][IN_FIST_DEPTH].type == ACT_NONE)
            h->fist = 0;
        else fistShape(h, i, &lastFrame, now);
        if (h->fist)
        {   // fist and pinch never both act: a pinch held as the fist closes, or seen while it is
            // closed (the thumb resting on the curled index), counts only after it was released
            for (int r = 0; r < RAW_COUNT; r++)
                if (h->raw[r] && !(h->masked & (1u << r)))
                {
                    h->masked |= 1u << r;
                    LOGI("hands: %s hand pinch %d while a fist: ignored until released", i ? "right" : "left", r);
                }
        }
        if (!h->wasTracked)
        {   // tracked again (or newly bare): a pinch already closed counts only after release
            h->wasTracked = 1;
            h->trackedSince = now;
            h->lastOutValid = h->middleLow = 0;
            for (int r = 0; r < RAW_COUNT; r++)
                if (h->raw[r]) h->masked |= 1u << r;
            if (h->fist) h->fistMode = FIST_IGNORED;
            LOGI("hands: %s hand tracked%s%s", i ? "right" : "left", h->masked ? " (pinch held: ignored until released)" : "",
                 h->fist ? " (fist closed: ignored until opened)" : "");
        }
        if (now - h->trackedSince < (unsigned)PARAM(P_TRACK_SETTLE_MS))
        {   // the tracker may still be settling on the hand's shape: a pinch seen now was most
            // likely closed before the hand came into view (a fist likewise)
            if (h->fist && h->fistMode == FIST_NONE) h->fistMode = FIST_IGNORED;
            for (int r = 0; r < RAW_COUNT; r++)
                if (h->raw[r] && !(h->masked & (1u << r)))
                {
                    h->masked |= 1u << r;
                    LOGI("hands: %s hand pinch %d closed %u ms after tracking started: ignored until released",
                         i ? "right" : "left", r, now - h->trackedSince);
                }
        }
        for (int r = 0; r < RAW_COUNT; r++)
            if (!h->raw[r]) h->masked &= ~(1u << r);
        {   // the system gesture (palm facing the head): no inputs while it is on, and a pinch it
            // used counts only after release
            int sg = (h->src.sys & HT_SYS_SYSTEM_GESTURE) != 0;
            if (sg != h->systemGesture)
            {
                h->systemGesture = sg;
                LOGI("hands: %s hand system gesture %s", i ? "right" : "left", sg ? "on" : "off");
            }
            if (sg)
                for (int r = 0; r < RAW_COUNT; r++)
                    if (h->raw[r]) h->masked |= 1u << r;
        }
        out->tracked[i] = 1;
        {   // a delayed index hold (a tap bound on the same finger): the ray stays held until it starts
            int tapBound = binding[role][IN_INDEX_TAP].type == ACT_CMD && binding[role][IN_INDEX_HOLD].type != ACT_NONE;
            h->steadyExtra = tapBound ? (unsigned)PARAM(P_QUICK_PINCH_MS) : 0;
        }
        out->aimValid[i] = !h->systemGesture && handRay(h, pinchOrbitBound(role, RAW_MIDDLE), &out->aim[i]);
        h->lastOutValid = out->aimValid[i];
        if (h->lastOutValid) h->lastOut = out->aim[i];
        if (h->usableSince && out->aimValid[i])
        {
            LOGI("hands: %s hand usable %u ms after the profile event", i ? "right" : "left", now - h->usableSince);
            h->usableSince = 0;
        }
        // The system menu gesture (left hand only; the right one belongs to the system).
        if (i == 0 && !testing) menuGesture(h, out, now);
        out->palmValid[i] = 1;
        out->palm[i] = h->src.joint[HT_J_PALM].p;
        h->trail[h->trailNext] = out->palm[i];
        h->trailTicks[h->trailNext] = now;
        h->trailNext = (h->trailNext + 1) % PALM_TRAIL;
        if (h->trailCount < PALM_TRAIL) h->trailCount++;
        out->tipValid[i] = 1;
        out->tip[i] = h->src.joint[HT_J_INDEX_TIP].p;
    }
    frameFresh = 0;

    if (testing)
    {   // the hand recognition test measures only: hands don't drive the game
        for (int i = 0; i < 2; i++)
        {
            out->aimValid[i] = 0;
            hand[i].microPending = 0;   // (the test counts them)
            hand[i].pdFinger = -1;      // (a pinch disc ends: the binding loop doesn't run)
            hand[i].discSector = -1;
            hand[i].loose = 0;
            memset(hand[i].pressed, 0, sizeof(hand[i].pressed));
        }
        masksSet("hand test");
        return;
    }

    // Bindings: role -> physical hand.
    {
        int live[ROLE_COUNT], phys[ROLE_COUNT], pressedNow[ROLE_COUNT][RAW_COUNT], pressEdge[ROLE_COUNT];
        for (int role = 0; role < ROLE_COUNT; role++)
        {
            int i = phys[role] = role == ROLE_POINTER ? pointerHand : 1 - pointerHand;
            HandState *h = &hand[i];
            live[role] = h->device == XRHANDS_HANDS && h->tracked && !h->systemGesture;
            pressEdge[role] = 0;
            for (int r = 0; r < RAW_COUNT; r++)
            {
                pressedNow[role][r] = live[role] && h->raw[r] && !(h->masked & (1u << r));
                if (pressedNow[role][r] && !h->pressed[r]) pressEdge[role] = 1;
            }
        }
        for (int role = 0; role < ROLE_COUNT; role++)
        {
            HandState *h = &hand[phys[role]];
            int showDisc = 0, discBound;
            // For the disc next to Shift (a controller's trigger in the pointer hand is not seen here).
            // Only a pinch that counts: an idle hand low in the view may read as pinching when tracking
            // finds it again, which is masked (Aura, 2026-12-28).
            int pointerClick = role == ROLE_MODIFIER && pressedNow[ROLE_POINTER][RAW_INDEX];
            static const int holdIn[RAW_COUNT] = {IN_INDEX_HOLD, IN_MIDDLE_HOLD};
            static const int tapIn[RAW_COUNT] = {IN_INDEX_TAP, IN_MIDDLE_TAP};
            for (int r = 0; r < RAW_COUNT; r++)
            {
                const Action *tap = &binding[role][tapIn[r]];
                int tapBound = tap->type == ACT_CMD;
                int down = pressedNow[role][r], held, click;
                if (down && !h->pressed[r])
                {
                    h->pressTicks[r] = now;
                    h->tapOk[r] = 1;
                }
                if (down && pressEdge[1 - role] && h->tapOk[r])
                {   // a click on the other hand meanwhile: not a tap (e.g. Shift held for a click)
                    h->tapOk[r] = 0;
                    if (tapBound) LOGI("hands: %s.%s: other hand clicked meanwhile, not a tap", roleName[role],
                                       inputInfo[tapIn[r]].name);
                }
                if (down && now - h->pressTicks[r] >= (unsigned)PARAM(P_QUICK_PINCH_MS)) h->tapOk[r] = 0;
                if (!down && h->pressed[r])
                {   // released: a tap only if the fingers opened (not tracking loss, system gesture,
                    // a mask), quickly, with no click on the other hand meanwhile
                    unsigned ms = now - h->pressTicks[r];
                    int fingersOpened = live[role] && !h->raw[r];
                    if (tapBound && h->tapOk[r] && fingersOpened && ms < (unsigned)PARAM(P_QUICK_PINCH_MS))
                    {
                        if (out->cmdCount < XRHANDS_MAX_CMDS)
                        {
                            static char from[ROLE_COUNT][RAW_COUNT][32];
                            snprintf(from[role][r], sizeof(from[role][r]), "%s.%s", roleName[role], inputInfo[tapIn[r]].name);
                            out->cmdFrom[out->cmdCount] = from[role][r];
                            out->cmdTap[out->cmdCount] = 1;
                            out->cmd[out->cmdCount++] = tap->cmd;
                        }
                        LOGI("hands: %s.%s: quick pinch %u ms -> %s", roleName[role], inputInfo[tapIn[r]].name, ms,
                             tap->text);
                    }
                    else if (tapBound && fingersOpened && h->tapOk[r])
                        LOGI("hands: %s.%s: pinch %u ms, not quick (limit %.0f ms)", roleName[role],
                             inputInfo[tapIn[r]].name, ms, PARAM(P_QUICK_PINCH_MS));
                    h->tapOk[r] = 0;
                }
                if (pinchDisc(role, h, r, down, live[role], fistAllowed, moveMode, pointerClick, &lastFrame, out, now)) showDisc = 1;
                // (with a tap bound a pinch shorter than quick_pinch_ms is never the hold)
                click = pinchCamera(role, phys[role], h, r, down, live[role],
                                    !tapBound || now - h->pressTicks[r] >= (unsigned)PARAM(P_QUICK_PINCH_MS), fistAllowed,
                                    &lastFrame, out, now);
                h->pressed[r] = down;
                // the hold: with a tap bound on this finger it starts only after quick_pinch_ms
                held = down && (!tapBound || now - h->pressTicks[r] >= (unsigned)PARAM(P_QUICK_PINCH_MS));
                if (pinchOrbitBound(role, r)) held = click;     // that pinch may become a drag: a click when it opens
                else if (h->pdFinger == r && h->discSector >= 0) held = 0;      // the disc's keys instead, until it opens
                holdAction(&binding[role][holdIn[r]], held, &h->prevHold[holdIn[r]], out);
                if (held && binding[role][holdIn[r]].type == ACT_KEY && !out->label)
                    out->label = actionLabel(&binding[role][holdIn[r]]);   // e.g. SHIFT next to the cursor
            }
            if (fistUpdate(role, phys[role], h, live[role], fistAllowed, &lastFrame, out, now)) showDisc = 1;
            discBound = 0;
            for (int in = IN_INDEX_DRAG; in <= IN_FIST_DRAG; in++)
                if (binding[role][in].type == ACT_DISC && binding[role][in].disc == DISC_MODIFIERS) discBound = 1;
            if (discBound) discDraw(h, showDisc, out, now);
            microgestures(role, h, live[role], out, now);
            palmUpdate(role, h, h->device == XRHANDS_HANDS, out, now);
        }
    }

    {   // a line per change of what the hands hold, for tests
        static char last[160];
        char now2[160];
        int n = snprintf(now2, sizeof(now2), "left %s%s%s right %s%s%s buttons %s%s",
                         hand[0].device == XRHANDS_HANDS ? (hand[0].tracked ? "tracked" : "lost") : "controller",
                         hand[0].raw[RAW_INDEX] ? " index" : "", hand[0].raw[RAW_MIDDLE] ? " middle" : "",
                         hand[1].device == XRHANDS_HANDS ? (hand[1].tracked ? "tracked" : "lost") : "controller",
                         hand[1].raw[RAW_INDEX] ? " index" : "", hand[1].raw[RAW_MIDDLE] ? " middle" : "",
                         out->buttonLeft ? "L" : "-", out->buttonRight ? "R" : "-");
        for (int k = 0; k < XRK_COUNT && n < (int)sizeof(now2) - 8; k++)
            if (out->key[k]) n += snprintf(now2 + n, sizeof(now2) - n, " key%d", k);
        if (strcmp(now2, last))
        {
            strcpy(last, now2);
            LOGI("hands: %s", now2);
        }
    }
}

/*-----------------------------------------------------------------------------
    Help text (the options' CONTROLLER page and the XR menu's CONTROLS page,
    xrctlpage.c): the bindings as they are loaded now, so the help never goes
    stale. Upper case, no parentheses (the options font draws '(' as a bar).
-----------------------------------------------------------------------------*/
static const char *inputHelp[IN_COUNT] = {
    [IN_INDEX_HOLD]          = "INDEX PINCH",
    [IN_INDEX_TAP]           = "QUICK INDEX PINCH",
    [IN_MIDDLE_HOLD]         = "MIDDLE PINCH",
    [IN_MIDDLE_TAP]          = "QUICK MIDDLE PINCH",
    [IN_INDEX_DRAG]          = "INDEX PINCH + MOVE",
    [IN_MIDDLE_DRAG]         = "MIDDLE PINCH + MOVE",
    [IN_FIST_DRAG]           = "FIST + MOVE",
    [IN_FIST_DEPTH]          = "FIST PUSH / PULL",
    [IN_MIDDLE_DEPTH]        = "MIDDLE PINCH PUSH / PULL",
    [IN_PALM_UP]             = "PALM UP",
    [IN_MICRO_TAP]           = "THUMB TAP",
    [IN_MICRO_SWIPE_LEFT]    = "THUMB SWIPE LEFT",
    [IN_MICRO_SWIPE_RIGHT]   = "THUMB SWIPE RIGHT",
    [IN_MICRO_SWIPE_FORWARD] = "THUMB SWIPE FWD",
    [IN_MICRO_SWIPE_BACK]    = "THUMB SWIPE BACK",
};
// the order rows are listed in: what the controller page lists first comes first
static const int helpOrder[IN_COUNT] = {IN_INDEX_HOLD, IN_MIDDLE_HOLD, IN_INDEX_DRAG, IN_MIDDLE_DRAG,
                                        IN_MIDDLE_DEPTH, IN_FIST_DRAG, IN_FIST_DEPTH, IN_MICRO_TAP,
                                        IN_MICRO_SWIPE_FORWARD, IN_MICRO_SWIPE_BACK, IN_MICRO_SWIPE_LEFT,
                                        IN_MICRO_SWIPE_RIGHT, IN_INDEX_TAP, IN_MIDDLE_TAP, IN_PALM_UP};

static void actionHelp(const Action *a, int held, char *out, int size)
{
    switch (a->type)
    {
        case ACT_BUTTON:
            snprintf(out, size, "%s", a->button ? "ORDERS MENU = RIGHT CLICK" : "CLICK, DRAG TO SELECT");
            return;
        case ACT_KEY:
        {
            const char *l = actionLabel(a);
            if (hasKeys(a, KEYBIT(XRK_SHIFT))) snprintf(out, size, "%s", held ? "HOLD = SHIFT: ADD, HEIGHT" : "SHIFT");
            else snprintf(out, size, "%s%s", held ? "HOLD = " : "", l);
            return;
        }
        case ACT_CMD:
            switch (a->cmd)
            {
                case XRCMD_FOCUS: snprintf(out, size, "FOCUS ON SELECTION"); return;
                case XRCMD_ESC: snprintf(out, size, "BACK / CANCEL / GAME MENU"); return;
                case XRCMD_FORMATION_NEXT: snprintf(out, size, "NEXT FORMATION"); return;
                case XRCMD_FORMATION_PREVIOUS: snprintf(out, size, "PREVIOUS FORMATION"); return;
                default: snprintf(out, size, "%s", xrcmdLabel(a->cmd)); return;
            }
        case ACT_DISC:
            if (a->disc == DISC_COMMANDS)
            {
                snprintf(out, size, "RADIAL MENU");
                return;
            }
            {   // the modifier disc: its sectors' names
                int n = snprintf(out, size, "MODIFIER DISC:");
                for (int i = 0; i < SECTOR_COUNT && n < size; i++)
                {
                    static const int order[SECTOR_COUNT] = {5, 4, 0, 7, 1, 2, 3, 6};   // attack first
                    const Action *sct = &sector[order[i]];
                    if (sct->type == ACT_NONE) continue;
                    n += snprintf(out + n, size - n, "%s %s", n > 15 ? "," : "", actionLabel(sct));
                }
            }
            return;
        case ACT_CAMERA:
            snprintf(out, size, "%s", a->camera == CAMERA_GRAB ? "ROTATE CAMERA" : "ZOOM");
            return;
    }
    out[0] = 0;
}

int xrHandsHelpRow(int role, int i, char *part, int partSize, char *action, int actionSize)
{
    int k = 0;
    if (cfgStamp == -1) loadBindings();     // (the page may be up before the first hand frame)
    role = role ? ROLE_MODIFIER : ROLE_POINTER;
    if (role == ROLE_POINTER)
    {   // fixed: the ray
        if (i == k++)
        {
            snprintf(part, partSize, "RAY");
            snprintf(action, actionSize, "CURSOR, POINT AT SHIPS");
            return 1;
        }
    }
    for (int o = 0; o < IN_COUNT; o++)
    {
        int in = helpOrder[o];
        const Action *a = &binding[role][in];
        if (a->type == ACT_NONE || a->step > IMPLEMENTED_STEP) continue;
        if (i == k++)
        {
            snprintf(part, partSize, "%s", inputHelp[in]);
            // (a hold next to an orbit on that finger is a click)
            actionHelp(a, inputInfo[in].kind == KIND_HOLD && !(in == IN_INDEX_HOLD && pinchOrbitBound(role, RAW_INDEX)) &&
                          !(in == IN_MIDDLE_HOLD && pinchOrbitBound(role, RAW_MIDDLE)), action, actionSize);
            return 1;
        }
    }
    return 0;
}

#endif
