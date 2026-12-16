/*=============================================================================
    XRHANDS.C: game input from bare hands (Docs/hand-gesture-design.md,
    sections 2 and 8; step H1). See xrhands.h for the layers.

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

    Device per hand: the runtime's current interaction profile of that hand
    (hand_interaction_ext = bare hand). Whether each hand switches on its own
    (XR_META_simultaneous_hands_and_controllers) is the XR menu's MIX HANDS AND
    CONTROLLERS (xr.c, xr-settings.cfg "mixhands="), not this file. A hand
    around a controller produces no gestures: recognition is gated on the
    profile, not on tracking.

    Switches (Android system properties, re-read twice a second):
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

#define CFG_NAME "xr-hands.cfg"
#define CFG_VERSION 2              // 2: per-hand defaults (2026-12-15); 1: H1 (no version line)

/*-----------------------------------------------------------------------------
    Inputs, actions, parameters
-----------------------------------------------------------------------------*/
enum { ROLE_POINTER, ROLE_MODIFIER, ROLE_COUNT };
static const char *roleName[ROLE_COUNT] = {"pointer", "modifier"};

enum { KIND_HOLD, KIND_TAP, KIND_DRAG, KIND_DEPTH };
static const char *kindName[] = {"hold", "tap", "drag", "depth"};

enum
{
    IN_INDEX_HOLD, IN_INDEX_TAP, IN_MIDDLE_HOLD, IN_MIDDLE_TAP, IN_FIST_DRAG, IN_FIST_DEPTH, IN_PALM_UP,
    IN_MICRO_TAP, IN_MICRO_SWIPE_LEFT, IN_MICRO_SWIPE_RIGHT, IN_MICRO_SWIPE_FORWARD, IN_MICRO_SWIPE_BACK,
    IN_COUNT
};
static const struct { const char *name; int kind; int step; } inputInfo[IN_COUNT] = {
    [IN_INDEX_HOLD]          = {"index.hold",          KIND_HOLD, 1},
    [IN_INDEX_TAP]           = {"index.tap",           KIND_TAP,  2},   // quick pinch
    [IN_MIDDLE_HOLD]         = {"middle.hold",         KIND_HOLD, 1},
    [IN_MIDDLE_TAP]          = {"middle.tap",          KIND_TAP,  2},
    // A fist moved in the plane facing the head (fist.drag) or toward / away from the body
    // (fist.depth). With both bound on one hand, the fist's first clear movement direction
    // picks one of them, locked until the fist opens (H3).
    [IN_FIST_DRAG]           = {"fist.drag",           KIND_DRAG,  3},
    [IN_FIST_DEPTH]          = {"fist.depth",          KIND_DEPTH, 3},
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
    P_MIDDLE_OFF_CM, P_PINCH_STEADY_MS, P_TRACK_SETTLE_MS, P_COUNT
};
static Param param[P_COUNT] = {
    [P_QUICK_PINCH_MS]      = {"quick_pinch_ms", 370, 370},     // H0: p90 305 ms, max 334 ms
    [P_DISC_DRAG_CM]        = {"disc_drag_cm", 8, 8},
    [P_PALM_UP_MS]          = {"palm_up_ms", 200, 200},
    [P_MICRO_AFTER_FIST_MS] = {"micro_after_fist_ms", 300, 300},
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
};
#define PARAM(p) (param[p].value)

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

// A tap and a hold on the same finger the recognizer can't tell apart: a hold that fires at the
// press (command, disc) and a tap of the same pinch would both fire. A held key or button on
// the hold is fine (the key is held briefly, then the tap's command runs: Shift + quick pinch M).
static void checkConflicts(void)
{
    static const int pairs[][2] = {{IN_INDEX_HOLD, IN_INDEX_TAP}, {IN_MIDDLE_HOLD, IN_MIDDLE_TAP}};
    for (int role = 0; role < ROLE_COUNT; role++)
    {
        for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++)
        {
            Action *hold = &binding[role][pairs[i][0]], *tap = &binding[role][pairs[i][1]];
            if (tap->type != ACT_NONE && (hold->type == ACT_CMD || hold->type == ACT_DISC))
            {
                LOGI("hands: %s line %d: conflict: %s.%s = %s and %s.%s = %s can't be told apart, the tap is ignored",
                     CFG_NAME, tap->line, roleName[role], inputInfo[pairs[i][0]].name, hold->text, roleName[role],
                     inputInfo[pairs[i][1]].name, tap->text);
                tap->type = ACT_NONE;
                loadErrors++;
            }
        }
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
            if (a->step <= 1) active++;
            else later++;
            char later_[40] = "";
            if (a->step > 1) snprintf(later_, sizeof(later_), "  (not implemented yet (H%d))", a->step);
            LOGI("hands: binding %s.%s = %s%s", roleName[role], inputInfo[in].name, a->text, later_);
        }
    }
    for (int s = 0; s < SECTOR_COUNT; s++)
    {
        if (sector[s].type == ACT_NONE) continue;
        later++;
        LOGI("hands: binding disc.modifiers.%s = %s  (not implemented yet (H3))", sectorName[s], sector[s].text);
    }
    LOGI("hands: bindings from %s (format %d): %d active, %d for later steps, %d line(s) ignored; quick_pinch_ms %.0f"
         " disc_drag_cm %.1f index pinch %.2f/%.2f middle %.2f/%.2f steady %.0f ms",
         from, cfgVersion, active, later, loadErrors, PARAM(P_QUICK_PINCH_MS), PARAM(P_DISC_DRAG_CM), PARAM(P_INDEX_ON),
         PARAM(P_INDEX_OFF), PARAM(P_MIDDLE_ON), PARAM(P_MIDDLE_OFF), PARAM(P_PINCH_STEADY_MS));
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

static void loadBindings(void)
{
    FILE *f;
    long long stamp;
    if (!cfgPath[0])
    {
        const char *data = getenv("HW_Data");
        snprintf(cfgPath, sizeof(cfgPath), "%s/%s", data ? data : ".", CFG_NAME);
    }
    stamp = fileStamp();
    if (stamp == cfgStamp) return;
    if (stamp == -2)
    {   // missing: write the defaults
        f = fopen(cfgPath, "w");
        if (f)
        {
            fputs(defaultCfg, f);
            fclose(f);
            LOGI("hands: wrote the default bindings to %s", cfgPath);
            stamp = fileStamp();
        }
        if (stamp == -2)
        {   // can't write it: built-in defaults, try again later
            char text[sizeof(defaultCfg)];
            memcpy(text, defaultCfg, sizeof(defaultCfg));
            if (cfgStamp != -3)
            {
                parseText(text);
                listBindings("built-in defaults (can't write " CFG_NAME ")");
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
        int unmodifiedV1;
        text[n] = 0;
        fclose(f);
        unmodifiedV1 = !strcmp(text, defaultCfgV1);
        parseText(text);
        if (cfgVersion < CFG_VERSION && unmodifiedV1)
        {   // the old defaults, never edited: replace them with the per-hand defaults
            f = fopen(cfgPath, "w");
            if (f)
            {
                fputs(defaultCfg, f);
                fclose(f);
                LOGI("hands: %s held the unmodified format %d defaults: replaced with the per-hand defaults (format %d)",
                     cfgPath, cfgVersion, CFG_VERSION);
                stamp = fileStamp();
            }
            else LOGI("hands: can't rewrite %s with the per-hand defaults: using them without writing", cfgPath);
            memcpy(text, defaultCfg, sizeof(defaultCfg));
            parseText(text);
        }
        else if (cfgVersion < CFG_VERSION)
        {
            LOGI("hands: WARNING: %s is format %d and was edited, so it is kept: it predates the per-hand defaults "
                 "(each hand = its own controller, 2026-12-15). Delete it to get them, or add 'version = %d'.",
                 cfgPath, cfgVersion, CFG_VERSION);
        }
    }
    listBindings(cfgPath);
    if (cfgStamp != -1) masksSet("bindings re-read");   // a pinch held now doesn't fire the new action
    cfgStamp = stamp;
}

/*-----------------------------------------------------------------------------
    Recognizers (per physical hand)
-----------------------------------------------------------------------------*/
enum { RAW_INDEX, RAW_MIDDLE, RAW_COUNT };

typedef struct
{
    HtHand src;
    int device;                     // XRHANDS_*
    int tracked, wasTracked;
    unsigned trackedSince;          // ticks of the first tracked frame (pinches closed before settling are masked)
    unsigned usableSince;           // switch to bare hand: ticks of the profile change, 0 = logged
    int raw[RAW_COUNT];             // recognizer state with hysteresis (whatever the bindings)
    float strength[RAW_COUNT];      // 0..1 (runtime strength, or from the tip distance)
    unsigned masked;                // bit per RAW_*: on when masked, counts again after release
    int systemGesture;
    int prevHold[IN_COUNT];         // for commands fired at the press of a hold input
    // ray steadying while the index pinch closes (the hand ray moves as the fingers close)
    int steadying;
    HtPose steadyPose, lastRay;
    unsigned steadyStart, steadyPress, blendStart;
    int blending;
} HandState;

static HandState hand[2];
static HtFrame lastFrame;
static int frameFresh;
static int inputMode = 1;           // debug.hw.handinput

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

static void masksSet(const char *why)
{
    unsigned before[2] = {hand[0].masked, hand[1].masked};
    for (int h = 0; h < 2; h++)
    {
        for (int r = 0; r < RAW_COUNT; r++)
        {
            if (hand[h].raw[r]) hand[h].masked |= 1u << r;
        }
    }
    if (before[0] != hand[0].masked || before[1] != hand[1].masked) LOGI("hands: %s: pinches held now count after release (left 0x%x right 0x%x)", why,
                  hand[0].masked, hand[1].masked);
}

void xrHandsMaskHeld(const char *why)
{
    masksSet(why);
}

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

// One pinch with hysteresis: the runtime's strength when it gives one (XR_FB_hand_tracking_aim),
// else the thumb-tip distance (H0: the joint distance misfired during microgesture swipes, the
// runtime strength didn't).
static void pinch(HandState *h, int r, int finger, int pOn, int pOff, int pOnCm, int pOffCm)
{
    const HtHand *s = &h->src;
    if (s->sys & HT_SYS_AIM_VALID)
    {
        float v = s->pinch[finger];
        h->strength[r] = v;
        h->raw[r] = h->raw[r] ? v > PARAM(pOff) : v > PARAM(pOn);
    }
    else
    {
        float d = dist(s->joint[HT_J_THUMB_TIP].p, s->joint[finger ? HT_J_MIDDLE_TIP : HT_J_INDEX_TIP].p) * 100.0f;
        float v = (5.0f - d) / (5.0f - 1.5f);
        h->strength[r] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        h->raw[r] = h->raw[r] ? d < PARAM(pOffCm) : d < PARAM(pOnCm);
    }
}

// The ray: the runtime's aim (XR_FB_hand_tracking_aim), else the profile's aim pose. While the
// index pinch closes, the hand ray moves with the fingers: from the moment the strength passes
// halfway the ray is held where it was, until pinch_steady_ms after the pinch closed (or the
// fingers open again, or 300 ms without a pinch), then it glides back to the live ray in 80 ms.
// The click lands where the player pointed with the hand open; a drag follows the live ray.
#define STEADY_START   0.5f
#define STEADY_GIVE_UP 300
#define STEADY_BLEND   80
static int handRay(HandState *h, HtPose *out)
{
    const HtHand *s = &h->src;
    HtPose live;
    unsigned now = SDL_GetTicks();
    if (s->sys & HT_SYS_AIM_VALID) live = s->aimPose;
    else if (s->extAimValid) live = s->extAimPose;
    else return 0;

    if (PARAM(P_PINCH_STEADY_MS) <= 0.0f)
    {
        h->steadying = h->blending = 0;
    }
    else if (!h->steadying)
    {
        if (h->strength[RAW_INDEX] >= STEADY_START && !h->raw[RAW_INDEX] && !h->blending)
        {
            h->steadying = 1;
            h->steadyPose = h->lastRay;     // last frame's ray: before this frame's finger motion
            h->steadyStart = now;
            h->steadyPress = 0;
        }
    }
    if (h->steadying)
    {
        int end;
        if (h->raw[RAW_INDEX] && !h->steadyPress) h->steadyPress = now ? now : 1;
        end = h->steadyPress ? (now - h->steadyPress >= (unsigned)PARAM(P_PINCH_STEADY_MS) || !h->raw[RAW_INDEX])
                             : (h->strength[RAW_INDEX] < STEADY_START - 0.1f || now - h->steadyStart >= STEADY_GIVE_UP);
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
        int m = __system_property_get("debug.hw.handinput", value) > 0 ? atoi(value) : 1;
        if (m < 0 || m > 2) m = 1;
        if (m != inputMode)
        {
            LOGI("hands: debug.hw.handinput %d -> %d (%s)", inputMode, m,
                 m == 0 ? "bare hands never drive the game" : m == 1 ? "automatic" : "both hands forced bare");
            inputMode = m;
        }
    }
#endif
}

static void holdAction(const Action *a, int held, int *prev, XrHandsOutput *out)
{
    if (a->type == ACT_NONE || a->step > 1) return;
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

void xrHandsUpdate(int pointerHand, XrHandsOutput *out)
{
    static unsigned bindingPoll;
    int testing = xrHandTestMode() != 0;
    unsigned now = SDL_GetTicks();

    memset(out, 0, sizeof(*out));
    readSwitches();
    if (now - bindingPoll >= 500 || bindingPoll == 0)
    {
        bindingPoll = now ? now : 1;
        loadBindings();
    }

    for (int i = 0; i < 2; i++)
    {
        HandState *h = &hand[i];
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
            h->steadying = h->blending = 0;
            if (device == XRHANDS_HANDS && !htSourceStart()) LOGI("hands: hand trackers unavailable");
        }
        out->device[i] = device;
        if (device != XRHANDS_HANDS || !frameFresh)
        {
            memset(h->raw, 0, sizeof(h->raw));
            h->masked = 0;
            h->tracked = 0;
            continue;
        }
        h->src = lastFrame.hand[i];
        h->tracked = h->src.tracked;
        if (!h->tracked)
        {
            if (h->wasTracked) LOGI("hands: %s hand lost by tracking: everything it held is released", i ? "right" : "left");
            h->wasTracked = 0;
            memset(h->raw, 0, sizeof(h->raw));
            memset(h->prevHold, 0, sizeof(h->prevHold));
            h->steadying = h->blending = 0;
            continue;
        }
        pinch(h, RAW_INDEX, 0, P_INDEX_ON, P_INDEX_OFF, P_INDEX_ON_CM, P_INDEX_OFF_CM);
        pinch(h, RAW_MIDDLE, 1, P_MIDDLE_ON, P_MIDDLE_OFF, P_MIDDLE_ON_CM, P_MIDDLE_OFF_CM);
        if (!h->wasTracked)
        {   // tracked again (or newly bare): a pinch already closed counts only after release
            h->wasTracked = 1;
            h->trackedSince = now;
            for (int r = 0; r < RAW_COUNT; r++)
                if (h->raw[r]) h->masked |= 1u << r;
            LOGI("hands: %s hand tracked%s", i ? "right" : "left", h->masked ? " (pinch held: ignored until released)" : "");
        }
        if (now - h->trackedSince < (unsigned)PARAM(P_TRACK_SETTLE_MS))
        {   // the tracker may still be settling on the hand's shape: a pinch seen now was most
            // likely closed before the hand came into view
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
        out->aimValid[i] = !h->systemGesture && handRay(h, &out->aim[i]);
        if (h->usableSince && out->aimValid[i])
        {
            LOGI("hands: %s hand usable %u ms after the profile event", i ? "right" : "left", now - h->usableSince);
            h->usableSince = 0;
        }
        // The system menu gesture (left hand only; the right one belongs to the system).
        if (i == 0 && (h->src.sys & HT_SYS_MENU_PRESSED) && !testing) out->menu = 1;
    }
    frameFresh = 0;

    if (testing)
    {   // the hand recognition test measures only: hands don't drive the game
        for (int i = 0; i < 2; i++) out->aimValid[i] = 0;
        masksSet("hand test");
        return;
    }

    // Bindings: role -> physical hand.
    for (int role = 0; role < ROLE_COUNT; role++)
    {
        int i = role == ROLE_POINTER ? pointerHand : 1 - pointerHand;
        HandState *h = &hand[i];
        int live = h->device == XRHANDS_HANDS && h->tracked && !h->systemGesture;
        int index = live && h->raw[RAW_INDEX] && !(h->masked & (1u << RAW_INDEX));
        int middle = live && h->raw[RAW_MIDDLE] && !(h->masked & (1u << RAW_MIDDLE));
        holdAction(&binding[role][IN_INDEX_HOLD], index, &h->prevHold[IN_INDEX_HOLD], out);
        holdAction(&binding[role][IN_MIDDLE_HOLD], middle, &h->prevHold[IN_MIDDLE_HOLD], out);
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

#endif
