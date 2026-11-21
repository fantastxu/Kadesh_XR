/*=============================================================================
    XRCHEATS.C: cheats for testing in the headset, from the XR menu (xrmenu.c,
    items in xr.c). Based on the debug build's keyboard cheats (mainrgn.c
    mrDebugFunctions, SinglePlayer.c singlePlayerCheckDebugKeys), which the
    Android build doesn't compile and the headset has no keyboard for.
=============================================================================*/

#ifdef HW_ENABLE_XR

#include <stdio.h>

#include "xrcheats.h"

#include "Globals.h"
#include "NIS.h"
#include "ResearchAPI.h"
#include "SinglePlayer.h"
#include "Universe.h"

#define XRCHEAT_RU              99999   // INFINITE RU keeps the player at least this rich
#define XRCHEAT_BUILD_SPEED     10

extern bool32 hyperspaceOverride;       // SinglePlayer.c

static int cheatOn[XRCHEAT_TOGGLE_COUNT];
static bool32 sensorsForced = FALSE;    // FULL SENSORS set the level; sensorsSaved is the old one
static ubyte sensorsSaved;
static bool32 skipPending = FALSE;
static bool32 cutscenePending = FALSE;

int xrCheatGet(int cheat)
{
    return cheat >= 0 && cheat < XRCHEAT_TOGGLE_COUNT && cheatOn[cheat];
}

void xrCheatSet(int cheat, int on)
{
    if (cheat >= 0 && cheat < XRCHEAT_TOGGLE_COUNT)
    {
        cheatOn[cheat] = on ? 1 : 0;
    }
}

int xrCheatAvailable(void)
{
    return gameIsRunning && singlePlayerGame && !multiPlayerGame && tutorial != TUTORIAL_ONLY &&
           universe.curPlayerPtr != NULL;
}

int xrCheatSkipMissionPossible(void)
{
    return xrCheatAvailable() && !nisIsRunning &&
           singlePlayerGameInfo.hyperspaceState == NO_HYPERSPACE;
}

void xrCheatAllTechnology(void)
{
    if (xrCheatAvailable())
    {
        rmInitializeResearchStruct(universe.curPlayerPtr, TRUE, TECH_ALLTECHNOLOGY);
        printf("xrcheats: all technology\n");
    }
}

void xrCheatSkipMissionRequest(void)
{
    skipPending = TRUE;
}

int xrCheatCutscenePossible(void)
{
    return xrCheatSkipMissionPossible() && singlePlayerMissionNisExists();
}

void xrCheatCutsceneRequest(void)
{
    cutscenePending = TRUE;
}

int xrCheatBuildSpeed(void)
{
    return xrCheatAvailable() && cheatOn[XRCHEAT_FAST_BUILD] ? XRCHEAT_BUILD_SPEED : 1;
}

void xrCheatsUpdate(void)
{
    bool32 available = xrCheatAvailable();
    Player *player = universe.curPlayerPtr;

    if (available && cheatOn[XRCHEAT_INFINITE_RU] && player->resourceUnits < XRCHEAT_RU)
    {
        player->resourceUnits = XRCHEAT_RU;
    }

    if (available && cheatOn[XRCHEAT_FULL_SENSORS])
    {
        if (!sensorsForced)
        {
            sensorsSaved = player->sensorLevel;
            sensorsForced = TRUE;
        }
        player->sensorLevel = 2;
    }
    else if (sensorsForced)
    {
        if (available && player->playerState != PLAYER_DEAD)
        {   // (a dead player's level is 2 for good)
            player->sensorLevel = sensorsSaved;
        }
        sensorsForced = FALSE;
    }

    if (cutscenePending)
    {
        cutscenePending = FALSE;
        if (xrCheatCutscenePossible())
        {
            printf("xrcheats: replay the opening cutscene of mission %d\n", spGetCurrentMission());
            singlePlayerMissionNisReplay();
        }
    }

    if (skipPending)
    {   // the same as the debug build's W+C
        skipPending = FALSE;
        if (xrCheatSkipMissionPossible())
        {
            printf("xrcheats: skip mission %d\n", spGetCurrentMission());
            hyperspaceOverride = TRUE;
            singlePlayerNextLevel();
        }
    }
}

#endif
