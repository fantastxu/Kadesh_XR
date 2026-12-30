#ifndef ___XRFEPATCH_H
#define ___XRFEPATCH_H

/*=============================================================================
    xrfepatch: front-end text patches (S-1, Docs/controller-ui-plan.md 4.6)

    After a .fib file is loaded (feScreensLoad), a table of patches in
    xrfepatch.c is applied to its screens in memory: replace a static text
    (all language slots get our English), hide an atom (not drawn, and
    buttons no longer react), or make a button call our function instead of
    its link / function. Nothing is written back; no .fib is generated.

    Active in the XR build (HW_ENABLE_XR); elsewhere only with the environment
    variable HW_XR_FEPATCH set (not "0"), as a Mac preview.
    Every applied patch is logged ("xrfepatch: ..."), and so is every patch
    whose target wasn't found in a file that has its screen, so a different
    data version shows up in the log.

    Dump of every loaded screen and atom (type, name, flags, rectangle, English
    text): environment variable HW_FE_DUMP (Android: debug.hw.fedump), works
    on every build.

    Built on every platform.
=============================================================================*/

#include "FEFlow.h"

// apply the patch table to a freshly loaded .fib (called at the end of feScreensLoad)
void xrfePatchScreens(fibfileheader *header, const char *fileName);

// once per frame: texts that depend on the device (xrcaps.h) follow it
void xrfePatchTextsUpdate(void);

// forget button overrides that point into a .fib about to be freed (feScreensDelete)
void xrfePatchForget(fibfileheader *header);

// feButtonProcess: if this button has an override, call it and return TRUE
bool32 xrfePatchButton(featom *atom);

// for overrides: do what the link button would have done (follow its link); FALSE if no link
bool32 xrfeFollowLink(featom *atom);

// TRUE if the patches are applied in this build / run
bool32 xrfePatchEnabled(void);

#endif
