#ifndef ___XRCHEATS_H
#define ___XRCHEATS_H

#ifdef HW_ENABLE_XR

// Cheats for testing in the headset (XR menu > CHEATS). Single-player campaign missions only:
// they never act in multiplayer games or the tutorial. The toggles are saved with the XR
// settings (xr.c) and take effect whenever a campaign mission is running.

enum
{
    XRCHEAT_INFINITE_RU,        // keep the player's RUs topped up
    XRCHEAT_FAST_BUILD,         // ships build XRCHEAT_BUILD_SPEED times faster
    XRCHEAT_FULL_SENSORS,       // sensor level 2: the sensors manager shows every enemy
    XRCHEAT_TOGGLE_COUNT
};

int xrCheatGet(int cheat);
void xrCheatSet(int cheat, int on);

int xrCheatAvailable(void);             // a campaign mission is running
int xrCheatSkipMissionPossible(void);   // ... and not in a cutscene or hyperspace jump
void xrCheatAllTechnology(void);
void xrCheatSkipMissionRequest(void);   // done at the next xrCheatsUpdate
int xrCheatCutscenePossible(void);      // the mission has an opening cutscene, and now is a good time
void xrCheatCutsceneRequest(void);      // replay it, at the next xrCheatsUpdate

void xrCheatsUpdate(void);              // once per frame (render task)
int xrCheatBuildSpeed(void);            // construction ticks per game tick (ConsMgr.c)

#endif

#endif
