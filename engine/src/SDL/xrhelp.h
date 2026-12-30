#ifndef ___XRHELP_H
#define ___XRHELP_H

/*=============================================================================
    xrhelp: which input the tutorial explains now, and which part of a tutorial
    string that is (AU-6, Docs/aura-port-plan.md).

    One text at a time, following what the player uses: any hand with a
    controller -> the controllers' text, else a bare hand -> the hands' text,
    of the binding table in use (with or without microgestures). A hand the
    runtime names nothing for says nothing: a hand or controller lost for a
    moment doesn't change the text.

    A tutorial string (Tutorial1.kas) holds its variants as sections:
        <controllers>{h}<hands>                     both kinds of hands
        <controllers>{m}<micro>{n}<no micro>        one each
    and may end with sentences added to whichever is shown:
        {+}<the device has controllers and hands>
        {!}<hands, and the player changed their bindings>
    Inside a section, {right} {Right} {left} {Left} {A} {B} {X} {Y} are resolved
    for the handedness. A string without sections is shown for every input.

    No OpenXR types; built on every platform. Test: scripts/test-tutorial-text.sh.

    Debug override: debug.hw.tuthelp (Android property, re-read twice a second)
    or HW_XR_TUT_HELP (environment, the Mac preview's start value), or xrcmd
    "tut_help <n>": 0 controllers, 1 hands with microgestures, 2 hands without;
    empty or anything else = automatic.
=============================================================================*/

#include <stddef.h>

enum { XRHELP_CONTROLLERS, XRHELP_HANDS_MICRO, XRHELP_HANDS, XRHELP_INPUT_COUNT };

// What a hand is, for the help
enum { XRHELP_DEVICE_UNKNOWN, XRHELP_DEVICE_HAND, XRHELP_DEVICE_CONTROLLER };

// Sentences to add (extras)
#define XRHELP_BOTH_INPUTS      1       // {+}
#define XRHELP_BINDINGS_CHANGED 2       // {!}, shown with the hands' texts only

// A change must hold this long without a break. Longer to the hands: controllers are put down one
// after the other.
#define XRHELP_TO_CONTROLLERS_MS 300
#define XRHELP_TO_HANDS_MS      1000

typedef struct
{
    int hands;                  // shown now: the hands' text (0: the controllers')
    int known;                  // a device was seen: from now on changes wait
    int pending;                // the other one is in use, since:
    unsigned since;
} XrHelpState;                  // all 0 at the start

// The input the tutorial explains now (XRHELP_*), and what to add (XRHELP_BOTH_INPUTS ...).
int xrHelpInput(void);
unsigned xrHelpExtras(void);
// Once per frame (xr.c). device: per hand, XRHELP_DEVICE_*. noMicro: the binding table in use is
// the one without microgestures. bindingsChanged: it isn't the default one.
void xrHelpFrame(const int device[2], int noMicro, int bindingsChanged, unsigned nowMs);
void xrHelpOverride(const char *value);

// Pure: a hand's device from its input profile's name ("none" or empty: unknown).
int xrHelpDevice(const char *profile);
// Pure: one step of the choice; returns XRHELP_*. handsOnly: the device has no controllers.
int xrHelpStep(XrHelpState *s, const int device[2], int handsOnly, int noMicro, unsigned nowMs);
// Pure: string src as shown for this input. Returns the length it has uncut, like snprintf.
int xrHelpText(const char *src, int input, int leftHanded, unsigned extras, char *out, size_t size);

#endif
