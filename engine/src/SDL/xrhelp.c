/*=============================================================================
    XRHELP.C: the tutorial's text follows what the player uses. See xrhelp.h.
=============================================================================*/

#include "xrhelp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#include "xrcaps.h"

/*-----------------------------------------------------------------------------
    Which input
-----------------------------------------------------------------------------*/
int xrHelpDevice(const char *profile)
{
    if (!profile[0] || !strcmp(profile, "none")) return XRHELP_DEVICE_UNKNOWN;
    return strstr(profile, "hand_interaction") ? XRHELP_DEVICE_HAND : XRHELP_DEVICE_CONTROLLER;
}

int xrHelpStep(XrHelpState *s, const int device[2], int handsOnly, int noMicro, unsigned nowMs)
{
    const int hands = noMicro ? XRHELP_HANDS : XRHELP_HANDS_MICRO;
    int want;
    if (handsOnly)
    {   // (whatever profile the runtime claims)
        s->hands = 1;
        s->pending = 0;
        return hands;
    }
    if (device[0] == XRHELP_DEVICE_CONTROLLER || device[1] == XRHELP_DEVICE_CONTROLLER) want = 0;
    else if (device[0] == XRHELP_DEVICE_HAND || device[1] == XRHELP_DEVICE_HAND) want = 1;
    else want = -1;
    if (want >= 0 && !s->known)
    {
        s->known = 1;
        s->hands = want;
    }
    if (want < 0 || want == s->hands) s->pending = 0;
    else if (!s->pending)
    {
        s->pending = 1;
        s->since = nowMs;
    }
    else if (nowMs - s->since >= (want ? XRHELP_TO_HANDS_MS : XRHELP_TO_CONTROLLERS_MS))
    {
        s->hands = want;
        s->pending = 0;
    }
    return s->hands ? hands : XRHELP_CONTROLLERS;
}

/*-----------------------------------------------------------------------------
    Which text
-----------------------------------------------------------------------------*/
// The next section marker in s, or the string's end.
static const char *sectionEnd(const char *s)
{
    for (; *s; s++)
        if (s[0] == '{' && s[1] && strchr("hmn+!", s[1]) && s[2] == '}') break;
    return s;
}

// The text of section 'mark', NULL if the string has none.
static const char *sectionFind(const char *src, char mark)
{
    const char *s;
    for (s = sectionEnd(src); *s; s = sectionEnd(s + 3))
        if (s[1] == mark) return s + 3;
    return NULL;
}

static void put(char *out, size_t size, size_t *n, const char *s, size_t len)
{
    for (; len; len--, s++, (*n)++)
        if (*n + 1 < size) out[*n] = *s;
}

int xrHelpText(const char *src, int input, int leftHanded, unsigned extras, char *out, size_t size)
{
    static const struct { const char *token, *right, *left; } words[] =
    {
        { "{right}", "right", "left" }, { "{Right}", "Right", "Left" },
        { "{left}", "left", "right" },  { "{Left}", "Left", "Right" },
        { "{A}", "A", "X" }, { "{B}", "B", "Y" },
        { "{X}", "X", "A" }, { "{Y}", "Y", "B" },
    };
    const char *section[3] = {src, NULL, NULL};
    size_t n = 0, i;
    int k;

    if (input != XRHELP_CONTROLLERS)
    {
        const char *own = sectionFind(src, input == XRHELP_HANDS_MICRO ? 'm' : 'n');
        if (!own) own = sectionFind(src, 'h');
        if (own) section[0] = own;
        if (extras & XRHELP_BINDINGS_CHANGED) section[2] = sectionFind(src, '!');
    }
    if (extras & XRHELP_BOTH_INPUTS) section[1] = sectionFind(src, '+');
    for (k = 0; k < 3; k++)
    {
        const char *s = section[k], *end = s ? sectionEnd(s) : NULL;
        while (s < end)
        {
            for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
                if (!strncmp(s, words[i].token, strlen(words[i].token))) break;
            if (*s == '{' && i < sizeof(words) / sizeof(words[0]))
            {
                const char *with = leftHanded ? words[i].left : words[i].right;
                put(out, size, &n, with, strlen(with));
                s += strlen(words[i].token);
            }
            else put(out, size, &n, s++, 1);
        }
    }
    if (size) out[n < size ? n : size - 1] = 0;
    return (int)n;
}

/*-----------------------------------------------------------------------------
    The current state
-----------------------------------------------------------------------------*/
#define OVERRIDE_FRAMES 36              // frames between two reads

static int shown = XRHELP_CONTROLLERS, changedBindings;
static int override = -1;               // XRHELP_*, -1: automatic

void xrHelpOverride(const char *value)
{
    override = value[0] >= '0' && value[0] < '0' + XRHELP_INPUT_COUNT && !value[1] ? value[0] - '0' : -1;
    printf("xrhelp: tutorial text override: %s\n", override >= 0 ? value : "off");
}

// (a value counts when it changes, so that xrcmd's tut_help isn't undone)
static void overridePoll(void)
{
    static char last[92];
    static unsigned frames;
    char value[92] = "";
    if (frames++ % OVERRIDE_FRAMES) return;
#ifdef __ANDROID__
    __system_property_get("debug.hw.tuthelp", value);
#else
    const char *e = getenv("HW_XR_TUT_HELP");
    snprintf(value, sizeof(value), "%s", e ? e : "");
#endif
    if (!strcmp(value, last)) return;
    strcpy(last, value);
    xrHelpOverride(value);
}

void xrHelpFrame(const int device[2], int noMicro, int bindingsChanged, unsigned nowMs)
{
    static const char *name[XRHELP_INPUT_COUNT] = {"controllers", "hands with microgestures", "hands without microgestures"};
    static XrHelpState state;
    int input = xrHelpStep(&state, device, xrCapsPolicy()->handsOnly, noMicro, nowMs);
    if (input != shown) printf("xrhelp: tutorial text for %s (was %s)\n", name[input], name[shown]);
    shown = input;
    changedBindings = bindingsChanged;
}

int xrHelpInput(void)
{
    overridePoll();
    return override >= 0 ? override : shown;
}

unsigned xrHelpExtras(void)
{
    return (xrCapsPolicy()->controllersAndHands ? XRHELP_BOTH_INPUTS : 0) |
           (changedBindings ? XRHELP_BINDINGS_CHANGED : 0);
}
