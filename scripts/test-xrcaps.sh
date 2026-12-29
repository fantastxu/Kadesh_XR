#!/bin/sh
# Compile engine/src/SDL/xrcaps.c alone on this machine and check the capability policy
# (xrCapsDerive) for made-up devices, and the debug override. No game, no headset.
#   scripts/test-xrcaps.sh
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cat > "$OUT/test.c" <<'EOF'
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "xrcaps.h"

static int checks, failed;
#define CHECK(cond) \
    do { checks++; if (!(cond)) { failed++; printf("FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

static float tanDeg(float d) { return tanf(d * 3.14159265f / 180.0f); }

// degrees: out(er side), in(ner side), down, up
static void fov(XrCapsFacts *f, float out, float in, float down, float up)
{
    f->fovTan[0][0] = -tanDeg(out); f->fovTan[0][1] = tanDeg(in);
    f->fovTan[1][0] = -tanDeg(in);  f->fovTan[1][1] = tanDeg(out);
    f->fovTan[0][2] = f->fovTan[1][2] = -tanDeg(down);
    f->fovTan[0][3] = f->fovTan[1][3] = tanDeg(up);
}

int main(void)
{
    XrCapsFacts f, quest;
    XrCapsPolicy p;

    // Quest 3: must give the game's constants from before xrcaps
    xrCapsFactsInit(&f);
    f.displayModes = 1u << XRDISPLAY_OPAQUE | 1u << XRDISPLAY_ALPHA_BLEND;
    fov(&f, 54.0f, 40.0f, 55.0f, 44.0f);
    f.handJoints = f.microgestures = f.systemMenuGesture = f.trackedControllers = XRCAP_YES;
    quest = f;
    xrCapsDerive(&f, &p);
    CHECK(p.displayMode == XRDISPLAY_OPAQUE);
    CHECK(p.uiFovDeg == 60.0f);
    CHECK(p.handBindings == XRHANDBIND_MICRO);
    CHECK(!p.menuGestureFromJoints);
    CHECK(!p.handPermissionHint);
    CHECK(p.showControllerHelp && p.showMicroHelp);

    // Aura (expected): see-through, narrow, hands only, permission asked
    xrCapsFactsInit(&f);
    f.displayModes = 1u << XRDISPLAY_ADDITIVE;
    fov(&f, 30.5f, 30.5f, 20.5f, 20.5f);
    f.handJoints = XRCAP_YES;
    f.handPermission = XRCAP_NO;
    f.microgestures = f.systemMenuGesture = f.trackedControllers = XRCAP_NO;
    xrCapsDerive(&f, &p);
    CHECK(p.displayMode == XRDISPLAY_ADDITIVE);
    CHECK(fabsf(p.uiFovDeg - 41.0f) < 0.1f);
    CHECK(p.handBindings == XRHANDBIND_NO_MICRO);
    CHECK(p.menuGestureFromJoints);
    CHECK(p.handPermissionHint);
    CHECK(!p.showControllerHelp && !p.showMicroHelp);
    f.handPermission = XRCAP_YES;
    xrCapsDerive(&f, &p);
    CHECK(!p.handPermissionHint);

    // all unknown: never read as yes, and never as a refused permission
    xrCapsFactsInit(&f);
    xrCapsDerive(&f, &p);
    CHECK(p.displayMode == XRDISPLAY_OPAQUE);
    CHECK(p.uiFovDeg == 60.0f);
    CHECK(p.handBindings == XRHANDBIND_NO_MICRO);
    CHECK(!p.menuGestureFromJoints);
    CHECK(!p.handPermissionHint);
    CHECK(!p.showControllerHelp && !p.showMicroHelp);

    // AVP-like: opaque, wide, hands with permission, no microgestures, no menu gesture, no controllers
    xrCapsFactsInit(&f);
    f.displayModes = 1u << XRDISPLAY_OPAQUE;
    fov(&f, 50.0f, 45.0f, 45.0f, 45.0f);
    f.handJoints = f.handPermission = XRCAP_YES;
    f.microgestures = f.systemMenuGesture = f.trackedControllers = XRCAP_NO;
    xrCapsDerive(&f, &p);
    CHECK(p.displayMode == XRDISPLAY_OPAQUE);
    CHECK(p.uiFovDeg == 60.0f);
    CHECK(p.handBindings == XRHANDBIND_NO_MICRO);
    CHECK(p.menuGestureFromJoints);
    CHECK(!p.handPermissionHint && !p.showControllerHelp);

    // display: the platform's own mode when it has neither opaque nor additive
    f.displayModes = 1u << XRDISPLAY_ALPHA_BLEND;
    xrCapsDerive(&f, &p);
    CHECK(p.displayMode == XRDISPLAY_ALPHA_BLEND);
    // a view that is only too narrow sideways (30 deg at 4:3)
    fov(&f, 30.0f, 30.0f, 45.0f, 45.0f);
    xrCapsDerive(&f, &p);
    CHECK(fabsf(p.uiFovDeg - 46.8f) < 0.1f);

    // override parsing, on Quest facts
    f = quest;
    CHECK(xrCapsOverride("micro=0,menu=0,fov=40", &f) == 0);
    CHECK(f.microgestures == XRCAP_NO && f.systemMenuGesture == XRCAP_NO);
    CHECK(f.trackedControllers == XRCAP_YES && f.handJoints == XRCAP_YES);
    xrCapsDerive(&f, &p);
    CHECK(fabsf(p.uiFovDeg - 40.0f) < 0.1f);
    CHECK(p.menuGestureFromJoints && !p.showMicroHelp && p.showControllerHelp);
    f = quest;
    CHECK(xrCapsOverride("perm=0, controllers=-1, joints=0", &f) == 0);
    CHECK(f.handPermission == XRCAP_NO && f.trackedControllers == XRCAP_UNKNOWN && f.handJoints == XRCAP_NO);
    f = quest;
    CHECK(xrCapsOverride("", &f) == 0);
    CHECK(xrCapsOverride("micro,menu=,joints=2,fov=0,perm=yes,nothing=1,"
                         "averyveryverylongkeythatdoesnotfit=1", &f) == 7);
    CHECK(f.microgestures == XRCAP_YES && f.systemMenuGesture == XRCAP_YES && f.handJoints == XRCAP_YES);
    CHECK(f.handPermission == XRCAP_UNKNOWN && f.fovTan[0][3] == quest.fovTan[0][3]);

    // the stored state: version, and an override replacing what is reported
    setenv("HW_XR_CAPS", "micro=0", 1);
    int v = xrCapsVersion();
    xrCapsSetFacts(&quest);
    CHECK(xrCapsVersion() == v + 1);
    CHECK(xrCapsFacts()->microgestures == XRCAP_YES && !xrCapsPolicy()->showMicroHelp);
    xrCapsSetFacts(&quest);
    CHECK(xrCapsVersion() == v + 1);
    setenv("HW_XR_CAPS", "", 1);
    xrCapsFrame();
    CHECK(xrCapsVersion() == v + 2 && xrCapsPolicy()->showMicroHelp);

    printf("test-xrcaps: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
EOF
cc -std=c11 -Wall -Wextra -Werror -I"$ROOT/engine/src/SDL" "$OUT/test.c" "$ROOT/engine/src/SDL/xrcaps.c" -lm -o "$OUT/test"
"$OUT/test"
