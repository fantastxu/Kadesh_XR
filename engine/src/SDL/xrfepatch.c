/*=============================================================================
    Name    : xrfepatch.c
    Purpose : Front-end text patches (S-1, Docs/controller-ui-plan.md 4.6)

    See xrfepatch.h. A patch names its target by screen name plus either the
    atom's name (buttons, sliders, list windows: named in the .fib) or, for
    static texts (unnamed in the .fib), their original English text. A named
    atom can also carry the English text of the label it belongs to as a
    safety check; there is no link between a button and its label in the
    .fib, the label is a separate static text atom placed over the button.

    Static text: atom->pData points at one string per language, NUL separated
    (feStaticTextDraw skips strCurLanguage strings). A text patch points it
    at our own buffer with the new English text in every slot.
=============================================================================*/

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "Debug.h"
#include "FEFlow.h"
#include "StringSupport.h"
#include "xrcaps.h"
#include "xrctlpage.h"
#include "xrfepatch.h"

typedef enum
{
    XRFE_Text,          // static text: replace (all languages)
    XRFE_Hide,          // any atom: hide (buttons, sliders etc. also disabled)
    XRFE_Function,      // button: call `function` instead of its link / function
    XRFE_Region,        // any atom: becomes the user region `region` (drawn by its draw
                        //   callback, no input) at rectangle `rect` (the 640 x 480 layout's
                        //   pixels, as in the .fib; HW_FE_DUMP prints them centred on the screen)
} xrfeop;

typedef struct
{
    char *file;         // .fib file name, without folder (case-insensitive)
    char *screen;       // screen name (exact, as feNamesEqual)
    char *atom;         // atom name, or NULL: static text atoms matched by `english`
    char *english;      // original English text of a static text (case-insensitive, outer
                        //   spaces ignored); NULL with a named atom = no text check
    xrfeop op;
    char *text;         // XRFE_Text: the new text
    fefunction function;// XRFE_Function: called as function(atom->name, atom)
    char *region;       // XRFE_Region: the user region's name (a draw callback's name)
    sword rect[4];      // XRFE_Region: x, y, width, height
    char *textHands;    // XRFE_Text: instead of text on a device without controllers, or NULL
    // filled in at run time
    char *buffer;       // XRFE_Text: the new text in every language slot
}
xrfepatch;

static void xrfeControllerEntry(char *name, featom *atom);
static void xrfeControllerPage0(char *name, featom *atom);
static void xrfeControllerPage1(char *name, featom *atom);

/*-----------------------------------------------------------------------------
    The patch table. Screen and atom names were read from the loaded data
    (HW_FE_DUMP); see Docs/controller-ui-plan.md 4.6 for the list.
    Texts match exactly apart from case and outer spaces, including the '&'
    that marks the hotkey letter (drawn brighter by the font code).
-----------------------------------------------------------------------------*/
static xrfepatch xrfePatches[] =
{
    // Options: the KEY BINDINGS tab / button becomes CONTROLLER (S-2 puts a read-only
    // controller mapping page behind it). Front_end.fib: the main menu's options tabs.
    {"Front_end.fib", "Audio_Options",    NULL, "&KEY BINDINGS", XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"Front_end.fib", "Video_Options",    NULL, "&KEY BINDINGS", XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"Front_end.fib", "Gameplay_Options", NULL, "&KEY BINDINGS", XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"Front_end.fib", "Keyboard",         NULL, "&KEY BINDINGS", XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"Front_end.fib", "Audio_Options",    "Audio_Options-TO-Keyboard",    NULL, XRFE_Function, NULL, xrfeControllerEntry},
    {"Front_end.fib", "Video_Options",    "Video_Options-TO-Keyboard",    NULL, XRFE_Function, NULL, xrfeControllerEntry},
    {"Front_end.fib", "Gameplay_Options", "Gameplay_Options-TO-Keyboard", NULL, XRFE_Function, NULL, xrfeControllerEntry},
    // In_game_ESC_menu.fib: Esc menu > OPTIONS
    {"In_game_ESC_menu.fib", "Game_options",     NULL, "&KEY BINDINGS", XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"In_game_ESC_menu.fib", "Game_options",     "Game_options-TO-Keys",         NULL, XRFE_Function, NULL, xrfeControllerEntry},

    // The key binding page becomes the read-only CONTROLLER page (S-2, xrctlpage.c): same frame,
    // title, tabs and ACCEPT / CANCEL; the binding list becomes our drawn region over the frame's
    // inner area, the two buttons under it switch between its two pages. Nothing on the page
    // leads to the key pool / "press the key" screens any more (their links, the list's clicks
    // and the buttons' hotkeys all went through the list or these buttons).
    {"Front_end.fib", "Keyboard", NULL, "KEY BINDINGS",       XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"Front_end.fib", "Keyboard", "OP_KeyBindingsList", NULL, XRFE_Region, NULL, NULL, XRCTL_REGION_NAME, {20, 55, 440, 287}},
    {"Front_end.fib", "Keyboard", NULL, "&RESET TO DEFAULT",  XRFE_Text, "CONTROLLERS / HANDS", .textHands = "HANDS"},
    {"Front_end.fib", "Keyboard", NULL, "&LIST KEY POOL",     XRFE_Text, "RADIAL MENU"},
    {"Front_end.fib", "Keyboard", "OP_KeyResetToDefault",           NULL, XRFE_Function, NULL, xrfeControllerPage0},
    {"Front_end.fib", "Keyboard", "Keyboard-TO-List_Mappable_Keys", NULL, XRFE_Function, NULL, xrfeControllerPage1},
    {"In_game_ESC_menu.fib", "Keys", NULL, "KEY BINDINGS",       XRFE_Text, "CONTROLLER", .textHands = "HANDS"},
    {"In_game_ESC_menu.fib", "Keys", "OP_KeyBindingsList", NULL, XRFE_Region, NULL, NULL, XRCTL_REGION_NAME, {101, 69, 440, 281}},
    {"In_game_ESC_menu.fib", "Keys", NULL, "&RESET TO DEFAULT",  XRFE_Text, "CONTROLLERS / HANDS", .textHands = "HANDS"},
    {"In_game_ESC_menu.fib", "Keys", NULL, "&LIST KEY POOL",     XRFE_Text, "RADIAL MENU"},
    {"In_game_ESC_menu.fib", "Keys", "OP_KeyResetToDefault",     NULL, XRFE_Function, NULL, xrfeControllerPage0},
    {"In_game_ESC_menu.fib", "Keys", "Keys-TO-In_Game_Key_Pool", NULL, XRFE_Function, NULL, xrfeControllerPage1},

    // Gameplay: MOUSE SENSITIVITY (opMouseSens -> cameraSensitivitySet -> CAMERA_MOUSE_SENS)
    // scales the game's mouse camera moves; the controller's stick turn and zoom (xr.c) are
    // scaled by it too, so it is shown as CAMERA SENSITIVITY (S-3 hid it before that).
    {"Front_end.fib", "Gameplay_Options", NULL, "MOUSE SENSITIVITY", XRFE_Text, "CAMERA SENSITIVITY"},
    {"In_game_ESC_menu.fib", "Gameplay", NULL, "MOUSE SENSITIVITY", XRFE_Text, "CAMERA SENSITIVITY"},
    {NULL}
};

#define XRFE_NUM_PATCHES ((sdword)(sizeof(xrfePatches) / sizeof(xrfePatches[0])) - 1)

// button overrides: atoms in loaded .fib files that call our function
#define XRFE_MAX_OVERRIDES 32
static struct
{
    featom *atom;
    fefunction function;
}
xrfeOverride[XRFE_MAX_OVERRIDES];
static sdword xrfeNumOverrides = 0;

static bool32 envOn(const char *name)
{
    const char *e = getenv(name);
    return e != NULL && e[0] != 0 && strcmp(e, "0") != 0;
}

bool32 xrfePatchEnabled(void)
{
#ifdef HW_ENABLE_XR
    return TRUE;
#else
    return envOn("HW_XR_FEPATCH");
#endif
}

// the English string of a static text atom (the first language slot)
static char *xrfeEnglish(featom *atom)
{
    if (atom->type != FA_StaticText || atom->pData == NULL)
    {
        return NULL;
    }
    return (char *)atom->pData;
}

// case-insensitive compare, leading/trailing spaces ignored
static bool32 xrfeTextEqual(const char *a, const char *b)
{
    const char *ae, *be;
    while (*a == ' ') a++;
    while (*b == ' ') b++;
    ae = a + strlen(a);
    be = b + strlen(b);
    while (ae > a && ae[-1] == ' ') ae--;
    while (be > b && be[-1] == ' ') be--;
    if (ae - a != be - b)
    {
        return FALSE;
    }
    for (; a < ae; a++, b++)
    {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
        {
            return FALSE;
        }
    }
    return TRUE;
}

// fileName ("FEMan\\Front_end.fib" or with '/') names the file `name`
static bool32 xrfeFileIs(const char *fileName, const char *name)
{
    const char *base = fileName, *c;
    for (c = fileName; *c; c++)
    {
        if (*c == '\\' || *c == '/')
        {
            base = c + 1;
        }
    }
    return strcasecmp(base, name) == 0;
}

static const char *xrfeTypeName(ubyte type)
{
    static const char *names[] =
    {
        "?", "UserRegion", "StaticText", "Button", "CheckBox", "ToggleButton", "ScrollBar",
        "StatusBar", "TextEntry", "ListViewExpand", "TitleBar", "MenuItem", "RadioButton",
        "Cutout", "Decorative", "Divider", "ListWindow", "BitmapButton", "HorizSlider",
        "VertSlider", "DragButton", "OpaqueDecorative"
    };
    return type < sizeof(names) / sizeof(names[0]) ? names[type] : "?";
}

static void xrfeDump(fibfileheader *header, const char *fileName)
{
    fescreen *screen = (fescreen *)((ubyte *)header + sizeof(fibfileheader));
    sdword s, i;

    dbgMessagef("fedump: file %s, %d screens", fileName, header->nScreens);
    for (s = 0; s < header->nScreens; s++, screen++)
    {
        dbgMessagef("fedump: screen '%s' (%d atoms, %d links)", screen->name, screen->nAtoms, screen->nLinks);
        for (i = 0; i < screen->nLinks; i++)
        {
            if (bitTest(screen->links[i].flags, FL_Enabled))
            {
                dbgMessagef("fedump:   link '%s' -> '%s'", screen->links[i].name, screen->links[i].linkToName);
            }
        }
        for (i = 0; i < screen->nAtoms; i++)
        {
            featom *atom = &screen->atoms[i];
            char *english = xrfeEnglish(atom);
            dbgMessagef("fedump:   [%d] %s name '%s' flags 0x%x at %d,%d %dx%d%s%s%s",
                        i, xrfeTypeName(atom->type), atom->name ? atom->name : "",
                        atom->flags, atom->x, atom->y, atom->width, atom->height,
                        english ? " text '" : "", english ? english : "", english ? "'" : "");
        }
    }
}

static char *xrfeText(const xrfepatch *patch)
{
    return patch->textHands != NULL && xrCapsPolicy()->handsOnly ? patch->textHands : patch->text;
}

// the text for this device, once per language slot
static void xrfeTextWrite(xrfepatch *patch)
{
    const char *text = xrfeText(patch);
    size_t len = strlen(text) + 1;
    sdword i;
    for (i = 0; i < FE_NumberLanguages; i++)
    {
        memcpy(patch->buffer + len * i, text, len);
    }
}

static char *xrfeTextBuffer(xrfepatch *patch)
{
    if (patch->buffer == NULL)
    {
        size_t len = strlen(patch->text) + 1;
        if (patch->textHands != NULL)
        {
            len = max(len, strlen(patch->textHands) + 1);
        }
        patch->buffer = malloc(len * FE_NumberLanguages);
        xrfeTextWrite(patch);
    }
    return patch->buffer;
}

void xrfePatchTextsUpdate(void)
{
    static int version;
    sdword p;
    if (version == xrCapsVersion())
    {
        return;
    }
    version = xrCapsVersion();
    for (p = 0; p < XRFE_NUM_PATCHES; p++)
    {
        if (xrfePatches[p].buffer != NULL && xrfePatches[p].textHands != NULL)
        {
            xrfeTextWrite(&xrfePatches[p]);     // (the atoms point at the buffer)
        }
    }
}

static void xrfeOverrideAdd(featom *atom, fefunction function)
{
    sdword i;
    for (i = 0; i < xrfeNumOverrides; i++)
    {
        if (xrfeOverride[i].atom == atom)
        {
            xrfeOverride[i].function = function;
            return;
        }
    }
    if (xrfeNumOverrides >= XRFE_MAX_OVERRIDES)
    {
        dbgMessagef("xrfepatch: too many button overrides (%d)", XRFE_MAX_OVERRIDES);
        return;
    }
    xrfeOverride[xrfeNumOverrides].atom = atom;
    xrfeOverride[xrfeNumOverrides].function = function;
    xrfeNumOverrides++;
}

static void xrfeApply(xrfepatch *patch, fescreen *screen, featom *atom, sdword index)
{
    const char *what = "";
    switch (patch->op)
    {
        case XRFE_Text:
            if (atom->type != FA_StaticText || atom->pData == NULL)
            {
                dbgMessagef("xrfepatch: %s atom %d '%s' is not a static text, text patch skipped",
                            screen->name, index, atom->name ? atom->name : "");
                return;
            }
            atom->pData = (ubyte *)xrfeTextBuffer(patch);
            what = "text";
            break;
        case XRFE_Hide:
            bitSet(atom->flags, FAF_Hidden | FAF_Disabled);
            what = "hidden";
            if (atom->name != NULL)
            {   // a control's frame: an unnamed plain rectangle atom (type 0, drawn by
                // feStaticRectangleDraw) at the control's corner
                sdword j;
                for (j = 0; j < screen->nAtoms; j++)
                {
                    featom *frame = &screen->atoms[j];
                    if (frame->type == 0 && frame->name == NULL && frame != atom &&
                        frame->x == atom->x && frame->y == atom->y)
                    {
                        bitSet(frame->flags, FAF_Hidden | FAF_Disabled);
                        dbgMessagef("xrfepatch: %s atom %d (frame of '%s'): hidden", screen->name, j, atom->name);
                    }
                }
            }
            break;
        case XRFE_Function:
            xrfeOverrideAdd(atom, patch->function);
            what = "function";
            break;
        case XRFE_Region:
            // a user region gets its draw function from the name at screen start (feScreenStart);
            // no list window, scroll bar, create/delete callbacks or tab stop of the old atom
            atom->type = FA_UserRegion;
            atom->name = patch->region;
            atom->flags = FAF_ContentsVisible;
            atom->tabstop = 0;
            atom->pData = NULL;
            atom->loadedX = patch->rect[0];
            atom->loadedY = patch->rect[1];
            atom->x = (sword)feResRepositionCentredX(atom->loadedX);   // as feScreensLoad did to the rest
            atom->y = (sword)feResRepositionCentredY(atom->loadedY);
            atom->width = atom->loadedWidth = patch->rect[2];
            atom->height = atom->loadedHeight = patch->rect[3];
            what = "region";
            break;
    }
    dbgMessagef("xrfepatch: %s atom %d '%s'%s%s%s: %s%s%s%s", screen->name, index,
                atom->name ? atom->name : "",
                patch->english ? " ('" : "", patch->english ? patch->english : "", patch->english ? "')" : "",
                what, patch->op == XRFE_Text ? " -> '" : "", patch->op == XRFE_Text ? xrfeText(patch) : "",
                patch->op == XRFE_Text ? "'" : "");
}

void xrfePatchScreens(fibfileheader *header, const char *fileName)
{
    fescreen *screens = (fescreen *)((ubyte *)header + sizeof(fibfileheader));
    sdword p, s, i, found;

    if (envOn("HW_FE_DUMP"))
    {
        xrfeDump(header, fileName);
    }
    if (!xrfePatchEnabled())
    {
        return;
    }
    xrCtlPageRegister();

    for (p = 0; p < XRFE_NUM_PATCHES; p++)
    {
        xrfepatch *patch = &xrfePatches[p];
        fescreen *screen = NULL;

        for (s = 0; s < header->nScreens; s++)
        {
            if (feNamesEqual(screens[s].name, patch->screen))
            {
                screen = &screens[s];
                break;
            }
        }
        if (!xrfeFileIs(fileName, patch->file))
        {
            continue;               // a patch for another file
        }
        if (screen == NULL)
        {
            dbgMessagef("xrfepatch: NOT FOUND in %s: screen '%s'", fileName, patch->screen);
            continue;
        }

        found = 0;
        for (i = 0; i < screen->nAtoms; i++)
        {
            featom *atom = &screen->atoms[i];
            char *english = xrfeEnglish(atom);

            if (patch->atom != NULL)
            {
                if (atom->name == NULL || !feNamesEqual(atom->name, patch->atom))
                {
                    continue;
                }
                if (patch->english != NULL && english != NULL && !xrfeTextEqual(english, patch->english))
                {
                    continue;
                }
            }
            else if (english == NULL || patch->english == NULL || !xrfeTextEqual(english, patch->english))
            {
                continue;
            }
            xrfeApply(patch, screen, atom, i);
            found++;
        }
        if (found == 0)
        {
            dbgMessagef("xrfepatch: NOT FOUND in %s: screen '%s' atom '%s' text '%s'", fileName,
                        patch->screen, patch->atom ? patch->atom : "", patch->english ? patch->english : "");
        }
    }
}

void xrfePatchForget(fibfileheader *header)
{
    fescreen *screen = (fescreen *)((ubyte *)header + sizeof(fibfileheader));
    sdword s, i;

    for (s = 0; s < header->nScreens; s++, screen++)
    {
        for (i = 0; i < xrfeNumOverrides; )
        {
            if (xrfeOverride[i].atom >= screen->atoms && xrfeOverride[i].atom < screen->atoms + screen->nAtoms)
            {
                xrfeOverride[i] = xrfeOverride[--xrfeNumOverrides];
            }
            else
            {
                i++;
            }
        }
    }
}

/*-----------------------------------------------------------------------------
    Follow a link button's own link, as feButtonProcess would without the
    override (the link is looked up in the current screen by the atom's name).
-----------------------------------------------------------------------------*/
bool32 xrfeFollowLink(featom *atom)
{
    fescreen *screen = feStack[feStackIndex].screen;
    sdword i;

    if (atom->name == NULL || !bitTest(atom->flags, FAF_Link) || screen == NULL)
    {
        return FALSE;
    }
    for (i = 0; i < screen->nLinks; i++)
    {
        if (bitTest(screen->links[i].flags, FL_Enabled) && feNamesEqual(atom->name, screen->links[i].name))
        {
            feScreenStart(feStack[feStackIndex].parentRegion, screen->links[i].linkToName);
            return TRUE;
        }
    }
    dbgMessagef("xrfepatch: no link '%s' in screen '%s'", atom->name, screen->name);
    return FALSE;
}

/*-----------------------------------------------------------------------------
    Options' CONTROLLER button (was KEY BINDINGS): opens the key binding screen,
    which the patches above made the read-only controller page (S-2), on the page
    for what the player uses now. Its two buttons (were RESET TO DEFAULT / LIST KEY POOL) pick
    the page.
-----------------------------------------------------------------------------*/
static void xrfeControllerEntry(char *name, featom *atom)
{
    xrCtlPageShow(xrCtlPageFirst());
    xrfeFollowLink(atom);
}

// (H5) the first tab toggles the controllers' page and the bare hands' page
static void xrfeControllerPage0(char *name, featom *atom)
{
    const int now = xrCtlPageCurrent();
    xrCtlPageShow(now == XRCTL_PAGE_CONTROLLERS ? XRCTL_PAGE_HANDS :
                  now == XRCTL_PAGE_HANDS ? XRCTL_PAGE_CONTROLLERS : xrCtlPageFirst());
}

static void xrfeControllerPage1(char *name, featom *atom)
{
    xrCtlPageShow(XRCTL_PAGE_RADIAL);
}

bool32 xrfePatchButton(featom *atom)
{
    sdword i;
    for (i = 0; i < xrfeNumOverrides; i++)
    {
        if (xrfeOverride[i].atom == atom)
        {
            dbgMessagef("xrfepatch: button '%s' -> our function", atom->name ? atom->name : "");
            xrfeOverride[i].function(atom->name, atom);
            return TRUE;
        }
    }
    return FALSE;
}
