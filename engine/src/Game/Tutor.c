/*
    Tutor.c - Functions for the Tutorial System
*/

#include "Tutor.h"
#include "Tutorial1.h"

#include <math.h>

#include <SDL2/SDL.h>

#include "AIPlayer.h"
#include "CameraCommand.h"
#include "Collision.h"
#include "ConsMgr.h"
#include "FastMath.h"
#include "File.h"
#include "FontReg.h"
#include "GamePick.h"
#include "glinc.h"
#include "KAS.h"
#include "LevelLoad.h"
#include "main.h"
#include "mainrgn.h"
#include "Memory.h"
#include "mouse.h"
#include "PiePlate.h"
#include "Region.h"
#include "render.h"
#include "SaveGame.h"
#include "Select.h"
#include "SinglePlayer.h"
#include "SoundEvent.h"
#include "SpeechEvent.h"
#include "StringSupport.h"
#include "Subtitle.h"
#include "TaskBar.h"
#include "texreg.h"
#include "UIControls.h"
#include "utility.h"
#include "xr.h"
#include "xrglyph.h"
#include "xrhandpic.h"
#include "xrhelp.h"

#ifdef _WIN32
    #include <windows.h>
#endif

#ifdef _MSC_VER
    #define strcasecmp _stricmp
#else
    #include <strings.h>
#endif


//hack to get the speech to work when game is paused
bool32 FalkosFuckedUpTutorialFlag = FALSE;

// Function declarations
void utySinglePlayerGameStart(char *name, featom *atom);
char *tutGetNextTextLine(char *pDest, char *pString, long Width, int pDestSize);
udword tutProcessNextButton(struct tagRegion *reg, smemsize ID, udword event, udword data);
udword tutProcessBackButton(struct tagRegion *reg, smemsize ID, udword event, udword data);
udword uicButtonProcess(regionhandle region, smemsize ID, udword event, udword data);

// flags for controlling game elements from the tutorial
tutGameEnableFlags tutEnable;
char tutBuildRestrict[TOTAL_STD_SHIPS];
char tutGameMessageList[16][256];
long tutGameMessageIndex = 0;
ShipType tutFEContextMenuShipType;

static char tutLastLessonName[256] = "";
static char tutCurrLessonName[256] = "";

/*
sdword  tutTextPointerType = 0;
sdword  tutPointerX, tutPointerY;
rectangle tutPointerRegion;
hvector tutPointerAIPoint;
*/
ShipPtr tutPointerShip;
rectangle *tutPointerShipHealthRect;
rectangle *tutPointerShipGroupRect;
//list of named tutorial pointers
static tutpointer tutPointer[TUT_NumberPointers];
bool32 tutPointersDrawnThisFrame = FALSE;


static sdword  tutTextPosX, tutTextPosY;
static sdword  tutTextSizeX, tutTextSizeY;

static rectangle   tutTextRect;
static fonthandle tutTextFont = 0;

static regionhandle    tutRootRegion;
static sdword tutRootRegionCount = 0;

// visibility flag & region handle for the displayed text
sdword  tutTextVisible = FALSE;
regionhandle tutTextRegion = NULL;
void tutDrawTextFunction(regionhandle reg);

// visibility flag & region handle for the displayed images
sdword  tutImageVisible = FALSE;
regionhandle tutImageRegion = NULL;
void tutDrawImageFunction(regionhandle reg);

// visibility flag & region handle for the "next" button
sdword tutNextVisible = FALSE;
buttonhandle tutNextRegion = NULL;
sdword  tutNextButtonState = 0;
void tutDrawNextButtonFunction(regionhandle reg);

// visibility flag & region handle for the "back" button
sdword tutBackVisible = FALSE;
sdword tutPrevVisible = FALSE;
buttonhandle tutBackRegion = NULL;
void tutDrawBackButtonFunction(regionhandle reg);

// List of image indices for the displayed images
static char szImageIndexList[16];
// Controller glyphs (XR build or the HW_XR_GLYPHS preview): the separator drawn in each gap of
// the strip, left to right (XRG_SEP_*), from tutXrSeparators; whether the glyphs keep the
// script's order (a sequence, THEN) instead of left controller first; and whether the strip sits
// by the text box, under it or beside it (then pointer lines start at the edge of text box +
// strip).
static char tutImageSeparators[16];
static bool32 tutImageScriptOrder = FALSE;
static bool32 tutImageByText = FALSE;

// What the texts and pictures explain now (xrhelp.h). Taken over once a frame (tutHelpUpdate), so
// that the text as measured, as drawn and its pictures always go together.
typedef struct
{
    int input;                  // XRHELP_*
    int leftHanded;
    unsigned extras;            // XRHELP_BOTH_INPUTS ...
} TutHelp;
static TutHelp tutHelp;


// Construction manager exports
extern shipavailable *cmShipsAvailable;
extern LinkedList listofShipsInProgress;

featom tutRootAtom =
{
    "TutorialWrapper",      //  char  *name;                                //optional name of control
    FAF_Function,           //  udword flags;                               //flags to control behavior
    0,                      //  udword status;                              //status flags for this atom, checked etc.
    FA_UserRegion,          //  ubyte  type;                                //type of control (button, scroll bar, etc.)
    0,                      //  ubyte  borderWidth;                         //width, in pixels, of the border
    0,                      //  uword  tabstop;                             //denotes the tab ordering of UI controls
    150,                    //  color  borderColor;                         //optional color of border
    4,                      //  color  contentColor;                        //optional color of content
    0,0,                      //  sdword x;                                   //-+
    0,0,                      //  sdword y;                                   // |>rectangle of region
    640,0,                    //  sdword width;                               // |
    480,0,                    //  sdword height;                              //-+
    NULL,                   //  ubyte *pData;                               //pointer to type-specific data
    NULL,                   //  ubyte *attribs;                             //sound(button atom) or font(static text atom) reference
    0,                      //  char   hotKeyModifiers;
    {0},                    //  char   hotKey[FE_NumberLanguages];
    {0},                    //  char   pad2[2]
    {0},                    //  udword drawstyle[2];
    0,                      //  void*  region;
    {0}                     //  udword pad[2];
};


featom tutTextAtom =
{
    "TutorialText",         //  char  *name;                                //optional name of control
    FAF_Function,           //  udword flags;                               //flags to control behavior
    0,                      //  udword status;                              //status flags for this atom, checked etc.
    FA_UserRegion,          //  ubyte  type;                                //type of control (button, scroll bar, etc.)
    0,                      //  ubyte  borderWidth;                         //width, in pixels, of the border
    0,                      //  uword  tabstop;                             //denotes the tab ordering of UI controls
    150,                    //  color  borderColor;                         //optional color of border
    4,                      //  color  contentColor;                        //optional color of content
    0,0,                      //  sdword x;                                   //-+
    0,0,                      //  sdword y;                                   // |>rectangle of region
    0,0,                      //  sdword width;                               // |
    0,0,                      //  sdword height;                              //-+
    NULL,                   //  ubyte *pData;                               //pointer to type-specific data
    NULL,                   //  ubyte *attribs;                             //sound(button atom) or font(static text atom) reference
    0,                      //  char   hotKeyModifiers;
    {0},                    //  char   hotKey[FE_NumberLanguages];
    {0},                    //  char   pad2[2]
    {0},                    //  udword drawstyle[2];
    0,                      //  void*  region;
    {0}                     //  udword pad[2];
};

featom tutImageAtom =
{
    "TutorialImage",        //  char  *name;                                //optional name of control
    FAF_Function,           //  udword flags;                               //flags to control behavior
    0,                      //  udword status;                              //status flags for this atom, checked etc.
    FA_UserRegion,          //  ubyte  type;                                //type of control (button, scroll bar, etc.)
    0,                      //  ubyte  borderWidth;                         //width, in pixels, of the border
    0,                      //  uword  tabstop;                             //denotes the tab ordering of UI controls
    150,                    //  color  borderColor;                         //optional color of border
    4,                      //  color  contentColor;                        //optional color of content
    0,0,                      //  sdword x;                                   //-+
    0,0,                      //  sdword y;                                   // |>rectangle of region
    0,0,                      //  sdword width;                               // |
    0,0,                      //  sdword height;                              //-+
    NULL,                   //  ubyte *pData;                               //pointer to type-specific data
    NULL,                   //  ubyte *attribs;                             //sound(button atom) or font(static text atom) reference
    0,                      //  char   hotKeyModifiers;
    {0},                    //  char   hotKey[FE_NumberLanguages];
    {0},                    //  char   pad2[2]
    {0},                    //  udword drawstyle[2];
    0,                      //  void*  region;
    {0}                     //  udword pad[2];
};

featom tutNextAtom =
{
    "TutorialNext",         //  char  *name;                                //optional name of control
    FAF_Function,           //  udword flags;                               //flags to control behavior
    0,                      //  udword status;                              //status flags for this atom, checked etc.
    FA_Button,              //  ubyte  type;                                //type of control (button, scroll bar, etc.)
    0,                      //  ubyte  borderWidth;                         //width, in pixels, of the border
    0,                      //  uword  tabstop;                             //denotes the tab ordering of UI controls
    150,                    //  color  borderColor;                         //optional color of border
    4,                      //  color  contentColor;                        //optional color of content
    0,0,                      //  sdword x;                                   //-+
    0,0,                      //  sdword y;                                   // |>rectangle of region
    0,0,                      //  sdword width;                               // |
    0,0,                      //  sdword height;                              //-+
    NULL,                   //  ubyte *pData;                               //pointer to type-specific data
    NULL,                   //  ubyte *attribs;                             //sound(button atom) or font(static text atom) reference
    0,                      //  char   hotKeyModifiers;
    {0},                    //  char   hotKey[FE_NumberLanguages];
    {0},                    //  char   pad2[2]
    {0},                    //  udword drawstyle[2];
    0,                      //  void*  region;
    {0}                     //  udword pad[2];
};

featom tutBackAtom =
{
    "TutorialBack",         //  char  *name;                                //optional name of control
    FAF_Function,           //  udword flags;                               //flags to control behavior
    0,                      //  udword status;                              //status flags for this atom, checked etc.
    FA_Button,              //  ubyte  type;                                //type of control (button, scroll bar, etc.)
    0,                      //  ubyte  borderWidth;                         //width, in pixels, of the border
    0,                      //  uword  tabstop;                             //denotes the tab ordering of UI controls
    150,                    //  color  borderColor;                         //optional color of border
    4,                      //  color  contentColor;                        //optional color of content
    0,0,                      //  sdword x;                                   //-+
    0,0,                      //  sdword y;                                   // |>rectangle of region
    0,0,                      //  sdword width;                               // |
    0,0,                      //  sdword height;                              //-+
    NULL,                   //  ubyte *pData;                               //pointer to type-specific data
    NULL,                   //  ubyte *attribs;                             //sound(button atom) or font(static text atom) reference
    0,                      //  char   hotKeyModifiers;
    {0},                    //  char   hotKey[FE_NumberLanguages];
    {0},                    //  char   pad2[2]
    {0},                    //  udword drawstyle[2];
    0,                      //  void*  region;
    {0}                     //  udword pad[2];
};


#define TUT_NUM_IMAGES 38

#define TUT_NEXT_ON     0
#define TUT_NEXT_OFF    1
#define TUT_NEXT_MOUSE  2
#define TUT_PREV_ON     3
#define TUT_PREV_OFF    4
#define TUT_PREV_MOUSE  5
#define TUT_REST_ON     6
#define TUT_REST_OFF    7
#define TUT_REST_MOUSE  8

char *tutImageList[TUT_NUM_IMAGES] =
{
    "Tut_Next_On",
    "Tut_Next_Off",
    "Tut_Next_Mouse",
    "Tut_previous_on",
    "Tut_previous_off",
    "Tut_previous_mouse",
    "Tut_restart_on",
    "Tut_restart_off",
    "Tut_restart_mouse",
    "Tut_Rightclick",
    "Tut_Key_F",
    "Tut_Key_M",
    "Tut_Key_Shift",
    "Tut_Key_Ctrl",
    "Tut_Key_Alt",
    "Tut_Key_Space",
    "Tut_Key_Tab",
    "Tut_Mouse_ButtonR",
    "Tut_Mouse_ButtonR_MoveLRUD",
    "Tut_Mouse_ButtonR_MoveLR",
    "Tut_Mouse_ButtonR_MoveU",
    "Tut_Mouse_ButtonR_MoveD",
    "Tut_Mouse_ButtonLR_MoveUD",
    "Tut_Mouse_ButtonLR_MoveU",
    "Tut_Mouse_ButtonLR_MoveD",
    "Tut_Mouse_ButtonL",
    "Tut_Mouse_ButtonL_MoveLRUD",
    "Tut_Mouse_ButtonM",
    "Tut_Mouse_Middle_RollD",
    "Tut_Mouse_Middle_RollU",
    "Tut_Mouse_Middle_RollUD",
    "Tut_Mouse_Lbandbox",
    "Tut_XR_ButtonB",           // XR build only: glyph, no image file
    "Tut_XR_Menu",
    "Tut_XR_Radial",
    "Tut_XR_RadialPick",
    "Tut_XR_StickPress",
    ""
};

char *tutFrenchImageList[TUT_NUM_IMAGES] =
{
    "Tut_fr_Next_On",
    "Tut_fr_Next_Off",
    "Tut_fr_Next_Mouse",
    "Tut_fr_previous_on",
    "Tut_fr_previous_off",
    "Tut_fr_previous_mouse",
    "Tut_fr_restart_on",
    "Tut_fr_restart_off",
    "Tut_fr_restart_mouse",
    "Tut_Rightclick",
    "Tut_Key_F",
    "Tut_Key_D",
    "Tut_fr_Key_Shift",
    "Tut_fr_Key_Ctrl",
    "Tut_Key_Alt",
    "Tut_fr_Key_Space",
    "Tut_Key_Tab",
    "Tut_Mouse_ButtonR",
    "Tut_Mouse_ButtonR_MoveLRUD",
    "Tut_Mouse_ButtonR_MoveLR",
    "Tut_Mouse_ButtonR_MoveU",
    "Tut_Mouse_ButtonR_MoveD",
    "Tut_Mouse_ButtonLR_MoveUD",
    "Tut_Mouse_ButtonLR_MoveU",
    "Tut_Mouse_ButtonLR_MoveD",
    "Tut_Mouse_ButtonL",
    "Tut_Mouse_ButtonL_MoveLRUD",
    "Tut_Mouse_ButtonM",
    "Tut_Mouse_Middle_RollD",
    "Tut_Mouse_Middle_RollU",
    "Tut_Mouse_Middle_RollUD",
    "Tut_Mouse_Lbandbox",
    "Tut_XR_ButtonB",           // XR build only: glyph, no image file
    "Tut_XR_Menu",
    "Tut_XR_Radial",
    "Tut_XR_RadialPick",
    "Tut_XR_StickPress",
    ""
};

char *tutGermanImageList[TUT_NUM_IMAGES] =
{
    "Tut_ger_Next_On",
    "Tut_ger_Next_Off",
    "Tut_ger_Next_Mouse",
    "Tut_ger_previous_on",
    "Tut_ger_previous_off",
    "Tut_ger_previous_mouse",
    "Tut_ger_restart_on",
    "Tut_ger_restart_off",
    "Tut_ger_restart_mouse",
    "Tut_Rightclick",
    "Tut_Key_F",
    "Tut_Key_W",
    "Tut_ger_Key_Shift",
    "Tut_ger_Key_Ctrl",
    "Tut_Key_Alt",
    "Tut_ger_Key_Space",
    "Tut_Key_Tab",
    "Tut_Mouse_ButtonR",
    "Tut_Mouse_ButtonR_MoveLRUD",
    "Tut_Mouse_ButtonR_MoveLR",
    "Tut_Mouse_ButtonR_MoveU",
    "Tut_Mouse_ButtonR_MoveD",
    "Tut_Mouse_ButtonLR_MoveUD",
    "Tut_Mouse_ButtonLR_MoveU",
    "Tut_Mouse_ButtonLR_MoveD",
    "Tut_Mouse_ButtonL",
    "Tut_Mouse_ButtonL_MoveLRUD",
    "Tut_Mouse_ButtonM",
    "Tut_Mouse_Middle_RollD",
    "Tut_Mouse_Middle_RollU",
    "Tut_Mouse_Middle_RollUD",
    "Tut_Mouse_Lbandbox",
    "Tut_XR_ButtonB",           // XR build only: glyph, no image file
    "Tut_XR_Menu",
    "Tut_XR_Radial",
    "Tut_XR_RadialPick",
    "Tut_XR_StickPress",
    ""
};

char *tutSpanishImageList[TUT_NUM_IMAGES] =
{
    "Tut_sp_Next_On",
    "Tut_sp_Next_Off",
    "Tut_sp_Next_Mouse",
    "Tut_sp_previous_on",
    "Tut_sp_previous_off",
    "Tut_sp_previous_mouse",
    "Tut_sp_restart_on",
    "Tut_sp_restart_off",
    "Tut_sp_restart_mouse",
    "Tut_Rightclick",
    "Tut_Key_F",
    "Tut_Key_D",
    "Tut_sp_Key_Shift",
    "Tut_Key_Ctrl",
    "Tut_Key_Alt",
    "Tut_sp_Key_Space",
    "Tut_Key_Tab",
    "Tut_Mouse_ButtonR",
    "Tut_Mouse_ButtonR_MoveLRUD",
    "Tut_Mouse_ButtonR_MoveLR",
    "Tut_Mouse_ButtonR_MoveU",
    "Tut_Mouse_ButtonR_MoveD",
    "Tut_Mouse_ButtonLR_MoveUD",
    "Tut_Mouse_ButtonLR_MoveU",
    "Tut_Mouse_ButtonLR_MoveD",
    "Tut_Mouse_ButtonL",
    "Tut_Mouse_ButtonL_MoveLRUD",
    "Tut_Mouse_ButtonM",
    "Tut_Mouse_Middle_RollD",
    "Tut_Mouse_Middle_RollU",
    "Tut_Mouse_Middle_RollUD",
    "Tut_Mouse_Lbandbox",
    "Tut_XR_ButtonB",           // XR build only: glyph, no image file
    "Tut_XR_Menu",
    "Tut_XR_Radial",
    "Tut_XR_RadialPick",
    "Tut_XR_StickPress",
    ""
};

char *tutItalianImageList[TUT_NUM_IMAGES] =
{
    "Tut_it_Next_On",
    "Tut_it_Next_Off",
    "Tut_it_Next_Mouse",
    "Tut_it_previous_on",
    "Tut_it_previous_off",
    "Tut_it_previous_mouse",
    "Tut_it_restart_on",
    "Tut_it_restart_off",
    "Tut_it_restart_mouse",
    "Tut_Rightclick",
    "Tut_Key_F",
    "Tut_Key_M",
    "Tut_Key_Shift",
    "Tut_Key_Ctrl",
    "Tut_Key_Alt",
    "Tut_it_Key_Space",
    "Tut_Key_Tab",
    "Tut_Mouse_ButtonR",
    "Tut_Mouse_ButtonR_MoveLRUD",
    "Tut_Mouse_ButtonR_MoveLR",
    "Tut_Mouse_ButtonR_MoveU",
    "Tut_Mouse_ButtonR_MoveD",
    "Tut_Mouse_ButtonLR_MoveUD",
    "Tut_Mouse_ButtonLR_MoveU",
    "Tut_Mouse_ButtonLR_MoveD",
    "Tut_Mouse_ButtonL",
    "Tut_Mouse_ButtonL_MoveLRUD",
    "Tut_Mouse_ButtonM",
    "Tut_Mouse_Middle_RollD",
    "Tut_Mouse_Middle_RollU",
    "Tut_Mouse_Middle_RollUD",
    "Tut_Mouse_Lbandbox",
    "Tut_XR_ButtonB",           // XR build only: glyph, no image file
    "Tut_XR_Menu",
    "Tut_XR_Radial",
    "Tut_XR_RadialPick",
    "Tut_XR_StickPress",
    ""
};

// This string structure must match the tutGameEnableFlags struct
char *tutGameEnableString[] =
{
    "KASFrame",     // FOR INTERAL USE ONLY
    "GameRunning",


    "BuildManager",
    "SensorsManager",
    "ResearchManager",
    "PauseGame",
    "Dock",
    "Formation",
    "Launch",
    "Move",
    "MoveIssue",
    "Attack",
    "Harvest",
    "CancelCommand",
    "Scuttle",
    "Retire",
    "ClickSelect",
    "BandSelect",
    "CancelSelect",
    "Special",
    "BuildBuildShips",
    "BuildPauseJobs",
    "BuildCancelJobs",
    "BuildClose",
    "BuildArrows",
    "SensorsClose",
    "ContextMenus",
    "ContextFormDelta",
    "ContextFormBroad",
    "ContextFormX",
    "ContextFormClaw",
    "ContextFormWall",
    "ContextFormSphere",
    "ContextFormCustom",
    "Evasive",
    "Neutral",
    "Agressive",
    "TaskbarOpen",
    "TaskbarClose",
    "ResearchSelectTech",
    "ResearchSelectLab",
    "ResearchResearch",
    "ResearchClearLab",
    "ResearchClose",
    "Focus",
    "FocusCancel",
    "MothershipFocus",
    "LaunchSelectShips",
    "LaunchLaunch",
    "LaunchLaunchAll",
    "LaunchClose",
    ""
};

color       tutTexture[TUT_NUM_IMAGES];
lifheader   *tutImage[TUT_NUM_IMAGES];


static char *tutTutorialNames[4] = {"", "Tutorial1"};

void tutPreInitTutorial(char *dirfile, char *levelfile)
{
#ifdef _WIN32
    sprintf(dirfile, "Tutorials\\%s\\", tutTutorialNames[tutorial]);
#else
    sprintf(dirfile, "Tutorials/%s/", tutTutorialNames[tutorial]);
#endif
    sprintf(levelfile, "%s.mission", tutTutorialNames[tutorial]);

    tutEnableEverything();

    //perform a level pass to see what ships we need to load
    levelPreInit(dirfile, levelfile);
}


void tutInitTutorial(char *dirfile, char *levelfile)
{
    levelInit(dirfile, levelfile);
    tutLastLessonName[0] = '\0';
    tutCurrLessonName[0] = '\0';

    switch(tutorial)
    {
    case 1:
        // savegames record the current mission to pick the KAS function table on load
        spSetCurrentMission(MISSION_TUTORIAL);
        kasMissionStart("tutorial1", Init_Tutorial1, Watch_Tutorial1);
        break;
    }
}

void tutSaveLesson(sdword Num, char *pName)
{
    collUpdateCollBlobs();
    collUpdateObjsInCollBlobs();

    strcpy(tutLastLessonName, tutCurrLessonName);

    sprintf(tutCurrLessonName, "%s%s", TutorialSavedGamesPath, pName);
    SaveGame(tutCurrLessonName);
}

static void SaveLong(sdword Val)
{
    SaveStructureOfSize( &Val, 4 );
}

static sdword LoadLong(void)
{
sdword Val;

    LoadStructureOfSizeToAddress( &Val, 4 );
    return Val;
}

void tutSaveTutorialGame(void)
{
    Save_String(tutCurrLessonName);
    Save_String(tutLastLessonName);

    SaveStructureOfSize( &tutEnable, sizeof(tutGameEnableFlags) );
    SaveStructureOfSize( tutBuildRestrict, sizeof(tutBuildRestrict) );

    SaveLong(tutTextPosX);
    SaveLong(tutTextPosY);
    SaveLong(tutTextSizeX);
    SaveLong(tutTextSizeY);

    SaveStructureOfSize( &tutTextRect, sizeof(rectangle) );

    SaveLong(tutTextVisible);
    SaveLong(tutNextVisible);
    SaveLong(tutBackVisible);
    SaveLong(FalkosFuckedUpTutorialFlag);
}

void tutLoadTutorialGame(void)
{
    sdword index;

    Load_StringToAddress(tutCurrLessonName);
    Load_StringToAddress(tutLastLessonName);

    LoadStructureOfSizeToAddress( &tutEnable, sizeof(tutGameEnableFlags) );
    LoadStructureOfSizeToAddress( tutBuildRestrict, sizeof(tutBuildRestrict) );

    tutTextPosX = LoadLong();
    tutTextPosY = LoadLong();
    tutTextSizeX = LoadLong();
    tutTextSizeY = LoadLong();

    LoadStructureOfSizeToAddress( &tutTextRect, sizeof(rectangle) );

    tutTextVisible = LoadLong();
    tutNextVisible = LoadLong();
    tutBackVisible = LoadLong();
    FalkosFuckedUpTutorialFlag = LoadLong();

    tutResetGameMessageQueue();

    tutNextButtonState = 0;
    //tutTextPointerType = 0;

    //clear out all the pointers
    for (index = 0; index < TUT_NumberPointers; index++)
    {
        tutPointer[index].pointerType = TUT_PointerTypeNone;
        tutPointerShip = NULL;
        tutPointerShipGroupRect = tutPointerShipHealthRect = NULL;
    }
    tutFEContextMenuShipType = 0;
}

void tutTutorial1(char *name, featom *atom)
{
    static bool32 beginning;

    if (FEFIRSTCALL(atom))
    {
        beginning = FALSE;
    }
    else if (FELASTCALL(atom))
    {
        if (!beginning)
        {
            tutorial = 0;
        }
    }
    else
    {
        beginning = TRUE;
        tutorial = 1;
        dbgAssertOrIgnore(startingGame == FALSE);

#ifdef HW_BUILD_FOR_DEBUGGING
        dbgMessage("Tutorial1 started");
#endif

        utySinglePlayerGameStart(name, atom);
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutPointerAllocate
    Description : Allocate a tutorial pointer from the pointer list.
    Inputs      : name - name of pointer.  Will overwrite pointers of same name.
                  type - type of pointer to allocate.
    Outputs     :
    Return      : pointer to pointer.  Quaint isn't it?
----------------------------------------------------------------------------*/
tutpointer *tutPointerAllocate(char *name, sdword type)
{
    sdword index, freeIndex = -1;

    for (index = 0; index < TUT_NumberPointers; index++)
    {                                                       //make sure this name is unique
        if (!strcmp(name, tutPointer[index].name))
        {                                                   //if this one is the same name
            if (tutPointer[index].ship == tutPointerShip)
            {
                tutPointerShip = NULL;
                tutPointerShipGroupRect = tutPointerShipHealthRect = NULL;
            }
            freeIndex = index;
            break;
        }
        if (tutPointer[index].pointerType == TUT_PointerTypeNone)
        {                                                   //if this one is free
            freeIndex = index;
        }
    }
    
#ifdef HW_BUILD_FOR_DEBUGGING
    if (freeIndex < 0)
    {
        dbgFatalf(DBG_Loc, "Cannot allocate tutorial pointer '%s'.", name);
    }
#endif

    memStrncpy(tutPointer[freeIndex].name, name, TUT_PointerNameMax);
    tutPointer[freeIndex].pointerType = type;
    tutPointer[freeIndex].xrSourceFrame = 0;
    return(&tutPointer[freeIndex]);
}

void tutSetPointerTargetXY(char *name, sdword x, sdword y)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeXY);
    pointer->x = x;
    pointer->y = y;
}

//sets the tutorial pointer relative to the right side of the screen
void tutSetPointerTargetXYRight(char *name, sdword x, sdword y)
{
    tutSetPointerTargetXY(name, MAIN_WindowWidth+x-640, y);
}

//sets the tutorial pointer relative to the bottom right corner of the screen
void tutSetPointerTargetXYBottomRight(char *name, sdword x, sdword y)
{
    if (xrGlyphEnabled() && y >= 480 - 64)
    {   // the script points at the 64 px image strip in the bottom-right corner (lesson 1's
        // CameraMoveDescription and CameraZoomDescription). The controller glyphs sit right
        // under the text box (tutImageStripPlace): a line from the text to them is only noise.
        tutRemovePointerByName(name);
        return;
    }
    tutSetPointerTargetXY(name, MAIN_WindowWidth+x-640, MAIN_WindowHeight+y-480);
}

void tutSetPointerTargetXYTaskbar(char *name, sdword x, sdword y)
{
    tutSetPointerTargetXY(name, feResRepositionCentredX(x), MAIN_WindowHeight+y-480);
}

void tutSetPointerTargetXYFE(char *name, sdword x, sdword y)
{
    tutSetPointerTargetXY(name, feResRepositionCentredX(x), feResRepositionCentredY(y));
}

void tutSetPointerTargetShip(char *name, ShipPtr ship)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeShip);
    pointer->ship = ship;
}

void tutSetPointerTargetShipSelection(char *name, SelectCommand *ships)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeShips);
    pointer->selection = ships;
}

void tutSetPointerTargetShipHealth(char *name, ShipPtr ship)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeShipHealth);
    pointer->ship = ship;
    tutPointerShip = ship;
    tutPointerShipHealthRect = &pointer->rect;
}

void tutSetPointerTargetShipGroup(char *name, ShipPtr ship)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeShipGroup);
    pointer->ship = ship;
    tutPointerShip = ship;
    tutPointerShipGroupRect = &pointer->rect;
}

void tutPlayerShipDied(ShipPtr ship)
{
    sdword index;

    for (index = 0; index < TUT_NumberPointers; index++)
    {
        if (tutPointer[index].ship == ship)
        {
            tutPointer[index].pointerType = TUT_PointerTypeNone;
            tutPointer[index].ship = NULL;
        }
    }
    if(ship == tutPointerShip)
    {
        //tutTextPointerType = TUT_PointerTypeNone;
        tutPointerShip = NULL;
        tutPointerShipGroupRect = tutPointerShipHealthRect = NULL;
    }
}

void tutSetPointerTargetFERegion(char *name, char *pAtomName)
{
    regionhandle    reg;

    reg = regFindChildByAtomName(&regRootRegion, pAtomName);

    if(reg)
    {
        tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeRegion);
        pointer->rect = reg->rect;
        pointer->rect.x0 -= 1;
        pointer->rect.y0 -= 1;
        pointer->rect.y1 += 2;
    }
}

void tutSetPointerTargetRect(char *name, sdword x0, sdword y0, sdword x1, sdword y1)
{
    tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeRegion);
    pointer->rect.x0 = x0;
    pointer->rect.y0 = y0;
    pointer->rect.x1 = x1;
    pointer->rect.y1 = y1;
}

void tutSetPointerTargetAIVolume(char *name, Volume *volume)
{
    if (volume != NULL)
    {
        tutpointer *pointer = tutPointerAllocate(name, TUT_PointerTypeAIVolume);
        pointer->volume = volume;
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutRemovePointerByName
    Description : Turn off a named pointer.
    Inputs      : name - name of pointer to remove
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutRemovePointerByName(char *name)
{
    sdword index;

    for (index = 0; index < TUT_NumberPointers; index++)
    {
        if (!strcmp(tutPointer[index].name, name))
        {
            tutPointer[index].pointerType = TUT_PointerTypeNone;
            if (tutPointer[index].ship == tutPointerShip)
            {
                tutPointerShip = NULL;
                tutPointerShipGroupRect = tutPointerShipHealthRect = NULL;
            }
            return;
        }
    }

#ifdef HW_BUILD_FOR_DEBUGGING
    dbgMessagef("tutRemovePointerByName: '%s' not found.", name);
#endif
}

/*-----------------------------------------------------------------------------
    Name        : tutRemoveAllPointers
    Description : Remove all pointers.  Gone.
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutRemoveAllPointers(void)
{
    sdword index;

    for (index = 0; index < TUT_NumberPointers; index++)
    {
        if (tutPointer[index].pointerType != TUT_PointerTypeNone)
        {
            tutPointer[index].pointerType = TUT_PointerTypeNone;
            if (tutPointer[index].ship == tutPointerShip)
            {
                tutPointerShip = NULL;
                tutPointerShipGroupRect = tutPointerShipHealthRect = NULL;
            }
        }
    }
}

// This function sets the current text display position and size
void tutSetTextDisplayBox(sdword x, sdword y, sdword width, sdword height, bool32 bScale)
{
    if(bScale)
    {
        x = (long)( ((real32)x / 640.0f) * (real32)MAIN_WindowWidth );
        y = (long)( ((real32)y / 480.0f) * (real32)MAIN_WindowHeight );
    }
    else
    {
        x += ((MAIN_WindowWidth - 640) / 2);
        y += ((MAIN_WindowHeight - 480) / 2);
    }

    tutTextPosX = x+5;
    tutTextPosY = y+5;
    tutTextSizeX = width-10;
    tutTextSizeY = height-10;

    tutTextRect.x0 = x;
    tutTextRect.y0 = y;
    tutTextRect.x1 = x + width;
    tutTextRect.y1 = y + height;
}

/*-----------------------------------------------------------------------------
    Name        : tutSetTextDisplayBoxToSubtitleRegion
    Description : Causes pointers to be clipped to the subtitle region
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutSetTextDisplayBoxToSubtitleRegion(void)
{
    tutTextRect = subRegion[STR_LetterboxBar].rect;
}

void tutRootDrawFunction(regionhandle reg)
{
    sdword index;
    regionhandle escapeRegion = NULL;

    if (reg->previous)
    {
        for (index = 0; index <= feStackIndex; index++)
        {
            if (feStack[index].screen != NULL)
            {
                if (strcmp(feStack[index].screen->name, "Construction_manager") &&
                    strcmp(feStack[index].screen->name, "Launch_Manager") &&
                    strcmp(feStack[index].screen->name, "Research_Manager") &&
                    strcmp(feStack[index].screen->name, "Sensors_manager"))
                {                                           //if it's not one of the screens the turorial teaches
                    escapeRegion = feStack[index].baseRegion;
                    break;
                }
            }
        }
        //we want the tutorial stuff to be on top of all menu screens EXCEPT the in-game escape menu and it's minions
        if (escapeRegion == NULL)
        {                                                   //don't put it on top of the build manager or any other base-level manager.
            regSiblingMoveToFront(reg);
        }
    }
}

void tutAllocateRootRegion(void)
{
    if(tutRootRegionCount == 0)
    {
        tutRootRegion = regChildAlloc(ghMainRegion, (smemsize)&tutRootAtom,
            tutRootAtom.x, tutRootAtom.y, tutRootAtom.width, tutRootAtom.height, 0, RPE_DrawEveryFrame);

        tutRootAtom.region = (void*)tutRootRegion;
        tutRootRegion->atom = &tutRootAtom;
        tutRootAtom.pData = NULL;

        regDrawFunctionSet(tutRootRegion, tutRootDrawFunction);
    }

    tutRootRegionCount++;
}

void tutDeallocateRootRegion(void)
{
    tutRootRegionCount--;

    if(tutRootRegionCount == 0)
    {
        if(tutRootRegion)
            regRegionDelete(tutRootRegion);

        tutRootRegion = NULL;
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutXrResolveText
    Description : The Quest build's English tutorial text (Tutorial1.kas,
                  HW_ENABLE_XR) has sections for controllers and bare hands, and
                  marks the words that depend on the handedness ({right}, {A} ...):
                  xrhelp.h. Resolved when measured and every time it is drawn;
                  tutHelpUpdate lays the box out again when the result changes.
    Inputs      : src - text as stored in the mission
    Outputs     :
    Return      : src itself if it has no '{', else a static buffer (valid until
                  the next call)
----------------------------------------------------------------------------*/
static char *tutXrResolveText(char *src)
{
    static char buf[1024];

    if (src == NULL || strchr(src, '{') == NULL)
        return src;
    xrHelpText(src, tutHelp.input, tutHelp.leftHanded, tutHelp.extras, buf, sizeof(buf));
    return buf;
}

// Size of the text box for szText, at the current position: tutTextAtom and tutTextRect.
static void tutTextLayout(char *szText)
{
fonthandle  currFont;
sdword      Height;
char        Line[256], *pString;

    Height = 0;
    pString = tutXrResolveText(szText);
    currFont = fontMakeCurrent(tutTextFont);

    do {
        pString = tutGetNextTextLine(Line, pString, tutTextSizeX, 256); // 256 defined above as size of Line
        Height += fontHeight(" ");
    } while(pString && pString[0]);

    fontMakeCurrent(currFont);

    tutTextAtom.x = tutTextPosX-5;
    tutTextAtom.y = tutTextPosY-5;
    tutTextAtom.width = tutTextSizeX + 10;
    tutTextAtom.height = max(Height, tutTextSizeY)+10;

    tutTextRect.x0 = tutTextPosX-5;
    tutTextRect.y0 = tutTextPosY-5;
    tutTextRect.x1 = tutTextRect.x0 + tutTextSizeX + 10;
    tutTextRect.y1 = tutTextRect.y0 + max(Height, tutTextSizeY) + 10;
}

// This function will accept a string to be displayed in the current text box.
// The current text box is set up with the tutSetTextDisplayBox() function.
void tutShowText(char *szText)
{
    if(tutTextVisible)
        tutHideText();

    if (MAIN_WindowWidth >= 1024)
    {
        tutTextFont = frFontRegister("ScrollingText.hff");
    }
    else
    {
        tutTextFont = frFontRegister("SimplixSSK_13.hff");
    }

    tutTextLayout(szText);

    tutAllocateRootRegion();

    tutTextRegion = regChildAlloc(tutRootRegion, (smemsize)&tutTextAtom,
        tutTextAtom.x, tutTextAtom.y, tutTextAtom.width, tutTextAtom.height, 0, 0);

    tutTextAtom.region = (void*)tutTextRegion;
    tutTextRegion->atom = &tutTextAtom;
    tutTextAtom.pData = (ubyte *)szText;

    tutTextVisible = TRUE;

    regDrawFunctionSet(tutTextRegion, tutDrawTextFunction);
}

void tutHideText(void)
{
//    sdword index;

    if(tutTextRegion)
    {
        regRegionDelete(tutTextRegion);
        tutDeallocateRootRegion();
    }

    tutTextRegion = NULL;
    tutTextVisible = FALSE;

    tutRemoveAllPointers();

    //kills the speech associated with the text
    speechEventActorStop(SPEECH_ACTOR_FLEET_COMMAND, 0.1f);
}


// Move a button under the text box to the box's new lower edge.
static void tutButtonFollowText(regionhandle reg, featom *atom)
{
    atom->y = tutTextRect.y1;
    reg->rect.y0 = atom->y;
    reg->rect.y1 = atom->y + atom->height;
}

/*-----------------------------------------------------------------------------
    Name        : tutHelpUpdate
    Description : Once per frame, outside the drawing of regions: when the player
                  changes between controllers and bare hands, or the handedness,
                  while a text or pictures are up, lay them out again. The step
                  goes on as it was: pointers, voice and game events are not touched.
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutHelpUpdate(void)
{
    TutHelp now;
    rectangle old;
    sdword index;

    now.input = xrHelpInput();
    now.leftHanded = xrGlyphLeftHanded();
    now.extras = xrHelpExtras();
    if (now.input == tutHelp.input && now.leftHanded == tutHelp.leftHanded && now.extras == tutHelp.extras)
    {
        return;
    }
    tutHelp = now;
    if (tutTextRegion != NULL)
    {
        old = tutTextRegion->rect;
        tutTextLayout((char *)tutTextAtom.pData);
        tutTextRegion->rect = tutTextRect;
        for (index = 0; index < TUT_NumberPointers; index++)
        {   // a frame around the text box itself (tutSetPointerTargetFERegion): keep it around
            rectangle *frame = &tutPointer[index].rect;

            if (tutPointer[index].pointerType == TUT_PointerTypeRegion && frame->x0 == old.x0 - 1 &&
                frame->y0 == old.y0 - 1 && frame->x1 == old.x1 && frame->y1 == old.y1 + 2)
            {
                frame->y1 = tutTextRect.y1 + 2;
            }
        }
        if (tutNextRegion != NULL)
        {
            tutButtonFollowText((regionhandle)tutNextRegion, &tutNextAtom);
        }
        if (tutBackRegion != NULL)
        {
            tutButtonFollowText((regionhandle)tutBackRegion, &tutBackAtom);
        }
        bitSet(regRootRegion.status, RSF_ReallyDirty);
    }
    if (tutImageVisible)
    {
        tutShowImages((char *)tutImageAtom.pData);
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutIsspace
    Description : Returns TRUE if the character is a "space" character
    Inputs      : c - the character to test
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
bool32 tutIsspace(char c)
{
    if (c==' '||c=='\n')
    {
        return TRUE;
    }
    return FALSE;
}

// This function gets a line of text that is up to Width pixels wide, and returns a
// pointer to the start of the next line.  Assumes the current font is set.
char *tutGetNextTextLine(char *pDest, char *pString, long Width, int pDestSize)
{
long    WordLen, StringLen;
char    *pstr;
long    Done = FALSE;
char    temp;

    StringLen = 0;
    WordLen = 0;
    *pDest = 0;

    if(pString[0] == 0)
        return NULL;

    if (strlen(pString) < pDestSize) {
	memStrncpy(pDest, pString, strlen(pString) +1);
    }
    else {
	memStrncpy(pDest, pString, pDestSize -1);
	memStrncpy(pDest + pDestSize -1, '\0', 1);
    }

    do {
        // Skip leading whitespace
        pstr = &pDest[StringLen];
        while( *pstr && *pstr != '\n' && (*pstr == '-' || tutIsspace(*pstr)) )
        {
            WordLen++;
            pstr++;
        }

        if(*pstr && *pstr != '\n')
        {
            while( *pstr && *pstr != '\n' && *pstr != '-' && !tutIsspace(*pstr) )
            {
                WordLen++;
                pstr++;
            }

            temp = *pstr;
            *pstr = 0;
            if(fontWidth(pDest) > Width)
                Done = TRUE;
            else
            {
                StringLen += WordLen;
                WordLen = 0;
            }
            *pstr = temp;
        }
        else
        {
            Done = TRUE;
            StringLen += WordLen;
        }
    } while(!Done);

    if(StringLen)
    {
        // memStrncpy(pDest, pString, StringLen+1);
        pDest[StringLen] = 0;

        while( pString[StringLen] && tutIsspace(pString[StringLen]) )
            StringLen++;
    }
    else
        return NULL;

    return pString + StringLen;
}

static long PulseVal(long Val)
{
static long pulseDir = TUT_PointerPulseInc;

    Val += pulseDir;
    if(Val >= 255 || Val <= TUT_PointerPulseMin)
    {
        pulseDir = -pulseDir;
        Val += pulseDir;
    }
    return Val;
}

// long vector type for the clipper
typedef struct {
    sdword x,y;
} lvector;


// Clips segment to a horizontal line at y.
// Puts the intersection point in the return vector at *pDest
// returns true if clipped, false otherwise
sdword tutClipSegToHorizontal(lvector *pSeg, lvector *pDest, sdword y)
{
sdword dy0, dy1;
real32 t;

    dy0 = pSeg[1].y - pSeg[0].y;
    dy1 = y - pSeg[0].y;

    t = (real32)dy1 / dy0;

    if(t > 0.0f && t < 1.0f)
    {
        pDest->y = y;
        pDest->x = pSeg[0].x + (sdword)((real32)(pSeg[1].x - pSeg[0].x) * t + 0.5f);

        return 1;
    }
    else
        return 0;
}

// Clips segment to a vertical line at x.
// Puts the intersection point in the return vector at *pDest
// returns true if clipped, false otherwise
sdword tutClipSegToVertical(lvector *pSeg, lvector *pDest, sdword x)
{
sdword dx0, dx1;
real32 t;

    dx0 = pSeg[1].x - pSeg[0].x;
    dx1 = x - pSeg[0].x;

    t = (real32)dx1 / dx0;

    if(t > 0.0f && t < 1.0f)
    {
        pDest->x = x;
        pDest->y = pSeg[0].y + (sdword)((real32)(pSeg[1].y - pSeg[0].y) * t + 0.5f);

        return 1;
    }
    else
        return 0;
}


/*-----------------------------------------------------------------------------
    Controller glyph strip placement (XR build / HW_XR_GLYPHS preview; 2026-12-11, user
    request, Docs/controller-ui-plan.md 4.4): in the headset the text box (top left) and a
    strip in the bottom-right corner can't be read at once, so the strip goes right under the
    text box, below its Restart Lesson / Next row, left-aligned with it. Placed every frame:
    text boxes grow with their text and the buttons come and go. In the build manager it would
    cover the ship list and totals there, so it goes in the margin left of the manager, level
    with the text; in the sensors manager it goes right of the text, keeping the middle of the
    map clear. The flat game keeps the bottom-right corner.
-----------------------------------------------------------------------------*/
#define TUT_ImageStripGap   6           // pixels between the text box / button row and the strip

// Which of the screens the tutorial teaches is open: 1 one of the 640x480 managers (build,
// research, launch), 2 the sensors manager (full screen), 0 none.
sdword tutManagerScreenOpen(void)
{
    sdword index;

    for (index = 0; index <= feStackIndex; index++)
    {
        if (feStack[index].screen == NULL)
        {
            continue;
        }
        if (strcmp(feStack[index].screen->name, "Construction_manager") == 0 ||
            strcmp(feStack[index].screen->name, "Research_Manager") == 0 ||
            strcmp(feStack[index].screen->name, "Launch_Manager") == 0)
        {
            return 1;
        }
        if (strcmp(feStack[index].screen->name, "Sensors_manager") == 0)
        {
            return 2;
        }
    }
    return 0;
}

static void tutImageStripPlace(sdword width, sdword height, sdword *x, sdword *y)
{
    sdword top;

    tutImageByText = FALSE;
    if (!xrGlyphEnabled() || !tutTextVisible)
    {
        *x = MAIN_WindowWidth - width;
        *y = MAIN_WindowHeight - height;
        return;
    }
    top = tutTextRect.y1;
    if (tutNextVisible)
    {
        top = max(top, tutNextAtom.y + tutNextAtom.height);
    }
    if (tutBackVisible)
    {
        top = max(top, tutBackAtom.y + tutBackAtom.height);
    }
    *x = tutTextRect.x0;
    *y = top + TUT_ImageStripGap;
    switch (tutManagerScreenOpen())
    {
        case 1:
            if (*y < feResRepositionCentredY(480))
            {   // the build (research, launch) manager: under the text the strip would cover
                // the ship list and the totals; go left of the 640x480 screen instead, level
                // with the text, if there is room in the margin
                sdword left = feResRepositionCentredX(0) - TUT_ImageStripGap * 2 - width;
                if (left < 0 && feResRepositionCentredX(0) - width >= 0)
                {   // a strip with a connector word can be a few pixels wider than the
                    // margin less the gap: take the whole margin
                    left = 0;
                }
                if (left >= 0)
                {
                    *x = left;
                    *y = tutTextRect.y0;
                }
            }
            break;
        case 2:
            if (tutTextRect.x1 + TUT_ImageStripGap * 2 + width <= MAIN_WindowWidth)
            {   // the sensors manager: its text box sits above the middle of the map, where the
                // fleet usually is; right of the text the strip keeps the middle clear
                *x = tutTextRect.x1 + TUT_ImageStripGap * 2;
                *y = tutTextRect.y0;
            }
            break;
    }
    if (*x + width > MAIN_WindowWidth)
    {
        *x = MAIN_WindowWidth - width;
    }
    if (*y + height > MAIN_WindowHeight)
    {
        *y = MAIN_WindowHeight - height;
    }
    tutImageByText = TRUE;
}

// Where pointer lines start from: the text box, or with the glyph strip under it, the box
// around both (so a line never crosses the glyphs).
static rectangle tutPointerSourceRect(void)
{
    rectangle r = tutTextRect, strip;
    sdword x, y;

    if (tutImageRegion != NULL && xrGlyphEnabled())
    {
        tutImageStripPlace(tutImageAtom.width, tutImageAtom.height, &x, &y);
        if (tutImageByText && y >= tutTextRect.y1)
        {   // under the text (beside it, in the build manager's margin, lines leave the text
            // to the right or up and don't cross the strip)
            strip.x0 = x;
            strip.y0 = y;
            strip.x1 = x + tutImageAtom.width;
            strip.y1 = y + tutImageAtom.height;
            r.x0 = min(r.x0, strip.x0);         // (primRectUnion2 is an intersection)
            r.y0 = min(r.y0, strip.y0);
            r.x1 = max(r.x1, strip.x1);
            r.y1 = max(r.y1, strip.y1);
        }
    }
    return r;
}

void tutClipSegToTextBox(sdword *x0, sdword *y0, sdword *x1, sdword *y1)
{
lvector ClipSeg[2];
lvector Clipped;
rectangle tutTextRect = tutPointerSourceRect();

    ClipSeg[0].x = *x0; ClipSeg[0].y = *y0;
    ClipSeg[1].x = *x1; ClipSeg[1].y = *y1;

    if(tutClipSegToHorizontal(ClipSeg, &Clipped, tutTextRect.y0))
    {
        if(Clipped.x >= tutTextRect.x0 && Clipped.x <= tutTextRect.x1)
            ClipSeg[0] = Clipped;
    }

    if(tutClipSegToHorizontal(ClipSeg, &Clipped, tutTextRect.y1))
    {
        if(Clipped.x >= tutTextRect.x0 && Clipped.x <= tutTextRect.x1)
            ClipSeg[0] = Clipped;
    }

    if(tutClipSegToVertical(ClipSeg, &Clipped, tutTextRect.x0))
    {
        if(Clipped.y >= tutTextRect.y0 && Clipped.y <= tutTextRect.y1)
            ClipSeg[0] = Clipped;
    }

    if(tutClipSegToVertical(ClipSeg, &Clipped, tutTextRect.x1))
    {
        if(Clipped.y >= tutTextRect.y0 && Clipped.y <= tutTextRect.y1)
            ClipSeg[0] = Clipped;
    }

    *x0 = ClipSeg[0].x; *y0 = ClipSeg[0].y;
    *x1 = ClipSeg[1].x; *y1 = ClipSeg[1].y;
}



/*-----------------------------------------------------------------------------
    Name        : tutDrawTextPointers
    Description : Draw all active tutorial pointers
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
static long tutPulse = TUT_PointerPulseMin;   // pointers' brightness, pulsing

#ifdef HW_ENABLE_XR
/*-----------------------------------------------------------------------------
    Stereo (XR): pointers at 3D targets (ships, selections of ships, AI volumes, a ship's
    health bar). Drawn flat on the UI layer, their circles sat on the HUD at the focus distance
    while the target is drawn at its own depth, so in the headset they looked misplaced. The
    UI layer pass only notes where each line leaves the text box (window pixels); the eye
    passes draw the circle on a card facing the eye at the target (like the health bars,
    rndXrOverlayObject) and the line in 3D, from that point of the HUD quad to the circle's
    edge, so it starts at the text box and reaches into the scene. Pointers at 2D targets
    (buttons, the taskbar, screen points) stay on the UI layer.
-----------------------------------------------------------------------------*/
#define TUT_XR_SOURCE_FRAMES    2       // a line start this many frames old is still used

static bool32 tutXrStereoUiPass(void)
{
    return rndUiLayerPass;
}

static void tutXrSourceSet(tutpointer *pointer, sdword x, sdword y)
{
    if (rndUiLayerPass)
    {
        pointer->xrSourceX = (real32)x;
        pointer->xrSourceY = (real32)y;
        pointer->xrSourceFrame = rndFrameCount + 1;
    }
}

// The line from world point source to the edge of the circle (centre, world radius on a card
// facing the eye at the centre), or to the centre itself if radius is 0. Projection: the eye's.
static void tutXrLineDraw(vector *source, vector *centre, real32 radius, color c)
{
    const real32 *cm = (const real32 *)&rndCameraMatrix;
    vector eye, a, b, q, end = *centre;
    real32 tanCircle, lo, hi, t, cosA, lenA, lenB;
    sdword j;

    if (radius > 0.0f)
    {   // where the line, seen from the eye, enters the circle: the angle from the centre
        // equals the circle's angular radius (bisection; it shrinks along the line)
        for (j = 0; j < 3; j++)
        {   // eye position: inverse of the rigid camera matrix
            ((real32 *)&eye)[j] = -(cm[j * 4 + 0] * cm[12] + cm[j * 4 + 1] * cm[13] + cm[j * 4 + 2] * cm[14]);
        }
        vecSub(b, *centre, eye);
        lenB = fsqrt(vecMagnitudeSquared(b));
        if (lenB < 1e-3f)
        {
            return;
        }
        tanCircle = radius / lenB;
        lo = 0.0f;
        hi = 1.0f;
        for (j = 0; j < 24; j++)
        {
            t = j == 0 ? 0.0f : (lo + hi) * 0.5f;
            q.x = source->x + (centre->x - source->x) * t;
            q.y = source->y + (centre->y - source->y) * t;
            q.z = source->z + (centre->z - source->z) * t;
            vecSub(a, q, eye);
            lenA = fsqrt(vecMagnitudeSquared(a));
            cosA = lenA < 1e-3f ? 1.0f : vecDotProduct(a, b) / (lenA * lenB);
            // tan^2 of the angle >= tanCircle^2  <=>  1 - cos^2 >= tanCircle^2 * cos^2
            if (cosA > 0.0f && 1.0f - cosA * cosA < tanCircle * tanCircle * cosA * cosA)
            {   // inside the circle
                if (j == 0)
                {
                    return;                     // the line would start inside it
                }
                hi = t;
            }
            else if (j > 0)
            {
                lo = t;
            }
        }
        end.x = source->x + (centre->x - source->x) * lo;
        end.y = source->y + (centre->y - source->y) * lo;
        end.z = source->z + (centre->z - source->z) * lo;
    }
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf((GLfloat *)&rndProjectionMatrix);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadMatrixf((GLfloat *)&rndCameraMatrix);
    primLine3(source, &end, c);
    glPopMatrix();
}

// A circle around world point centre (world radius) on a card facing the eye, with the line
// to it from the pointer's start on the HUD.
static void tutXrCircleDraw(Camera *camera, tutpointer *pointer, vector *centre, real32 worldRadius, color c)
{
    hmatrix modelView, projection;
    real32 x, y, rad;
    vector source, middle, edge;

    if (!rndXrCardAtWorldMatrices(centre, &modelView, &projection))
    {
        return;
    }
    selCircleComputeGeneral(&modelView, &projection, centre, worldRadius, &x, &y, &rad);
    if (rad <= 0.0f)
    {
        return;
    }
    rad = max(rad, TUT_ShipCircleSizeMin);
    primGLCircleOutline2(x, y, rad, pieCircleSegmentsCompute(rad), c);
    if (rndXrHudPixelToWorld(camera, pointer->xrSourceX, pointer->xrSourceY, &source))
    {
        rndXrCardNdcToWorld(x, y, &middle);
        rndXrCardNdcToWorld(x + rad, y, &edge);
        vecSubFrom(edge, middle);
        tutXrLineDraw(&source, &middle, fsqrt(vecMagnitudeSquared(edge)), c);
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutXrPointersEyeDraw
    Description : Stereo eye pass: draw the pointers at 3D targets (see above).
    Inputs      : camera - the camera drawn (main view or sensors manager)
                  sensors - TRUE for the sensors manager's map
    Note        : Called in 2D mode after the eye's 3D scene and the objects' overlays, with
                  MAIN_WindowWidth/Height set to the eye viewport. Leaves the projection at
                  identity.
----------------------------------------------------------------------------*/
void tutXrPointersEyeDraw(Camera *camera, bool32 sensors)
{
    sdword index;
    tutpointer *pointer;
    color c = colRGB(tutPulse / 2, tutPulse, tutPulse / 2);
    vector centre, source, end;
    real32 radius, averageSize;
    Ship *ship;
    GLboolean depthTest;

    if (rndEyeIndex < 0)
    {
        return;
    }
    depthTest = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_TEST);           // (on top, like the 2D pointers)
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    for (pointer = tutPointer, index = 0; index < TUT_NumberPointers; index++, pointer++)
    {
        if (pointer->xrSourceFrame == 0 || pointer->xrSourceFrame + TUT_XR_SOURCE_FRAMES < rndFrameCount + 1)
        {                                               //not (lately) on screen in the UI layer
            continue;
        }
        switch (pointer->pointerType)
        {
            case TUT_PointerTypeShip:
                ship = pointer->ship;
                radius = ship->staticinfo->common.staticCollInfo.collspheresize;
                if (!sensors)
                {                                       //N-LIPS: distant ships are drawn enlarged
                    radius *= ship->magnitudeSquared;
                }
                tutXrCircleDraw(camera, pointer, &ship->impactable.collInfo.collPosition, radius, c);
                break;

            case TUT_PointerTypeShips:
                if (pointer->selection == NULL || pointer->selection->numShips <= 0)
                {
                    break;
                }
                centre = selCentrePointComputeGeneral((MaxSelection *)pointer->selection, &averageSize);
                {
                    hmatrix modelView, projection;
                    real32 x, y, rad;
                    vector middle, edge;
                    if (!rndXrCardAtWorldMatrices(&centre, &modelView, &projection))
                    {
                        break;
                    }
                    selSelectionDimensions(&modelView, &projection, pointer->selection, &x, &y, &rad);
                    if (rad > 0.0f)
                    {
                        rad = max(rad, TUT_ShipCircleSizeMin);
                        primGLCircleOutline2(x, y, rad, pieCircleSegmentsCompute(rad), c);
                        if (rndXrHudPixelToWorld(camera, pointer->xrSourceX, pointer->xrSourceY, &source))
                        {
                            rndXrCardNdcToWorld(x, y, &middle);
                            rndXrCardNdcToWorld(x + rad, y, &edge);
                            vecSubFrom(edge, middle);
                            tutXrLineDraw(&source, &middle, fsqrt(vecMagnitudeSquared(edge)), c);
                        }
                    }
                }
                break;

            case TUT_PointerTypeAIVolume:
                centre = volFindCenter(pointer->volume);
                tutXrCircleDraw(camera, pointer, &centre, volFindRadius(pointer->volume), c);
                break;

            case TUT_PointerTypeShipHealth:
            case TUT_PointerTypeShipGroup:
                // the rectangle the overlays just wrote on the ship's card, in this eye
                // viewport's pixels (rndXrOverlayObject); invalid unless written since
                ship = pointer->ship;
                if (sensors || ship == NULL || pointer->rect.x1 <= pointer->rect.x0)
                {
                    break;
                }
                rndXrOverlayObject((SpaceObjRotImpTarg *)ship);
                if (ship->impactable.collInfo.selCircleRadius > 0.0f)
                {
                    primRectOutline2(&pointer->rect, 1, c);
                    if (rndXrHudPixelToWorld(camera, pointer->xrSourceX, pointer->xrSourceY, &source))
                    {
                        rndXrCardNdcToWorld(primScreenToGLX((pointer->rect.x0 + pointer->rect.x1) / 2),
                                            primScreenToGLY(pointer->rect.y0), &end);
                        tutXrLineDraw(&source, &end, 0.0f, c);
                    }
                }
                pointer->rect.x0 = 1;           //used: invalid until the overlays write it again
                pointer->rect.x1 = 0;
                break;

            default:
                break;
        }
    }
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
}
#else
#define tutXrStereoUiPass()             FALSE
#define tutXrSourceSet(pointer, x, y)
#endif

void tutDrawTextPointers(rectangle *pRect)
{
    sdword  x0, y0, x1, y1, index;
    real32  x, y, rad, angle, dx, dy, magnitude;
    // stereo (XR): circles and lines at 3D targets are drawn by the eye passes, at the
    // target's depth (tutXrPointersEyeDraw); this pass only notes where the lines start
    bool32 stereo = tutXrStereoUiPass();
    //hmatrix modelview, projection;
    real32  sx, sy;
    tutpointer *pointer;
    color c;
    vector temp;

    for (pointer = tutPointer, index = 0; index < TUT_NumberPointers; index++, pointer++)
    {                                                       //for each pointer
        switch(pointer->pointerType)
        {
            case TUT_PointerTypeNone:
                break;                                      //not active; ignore

            case TUT_PointerTypeXY:
                x0 = (pRect->x0 + pRect->x1) / 2;
                y0 = (pRect->y0 + pRect->y1) / 2;
                x1 = pointer->x;//tutPointerX;
                y1 = pointer->y;//tutPointerY;

                tutClipSegToTextBox(&x0, &y0, &x1, &y1);
                c = colRGB(tutPulse, tutPulse, tutPulse);
                primLine2(x0, y0, x1, y1, c);
                dx = (real32)(x0 - x1);                     //vector from arrowhead to source
                dy = (real32)(y0 - y1);
                if (dx != 0.0f || dy != 0.0f)
                {                                           //if not zero-length vector
                    magnitude = fmathSqrt(dx * dx + dy * dy);   //magnitude of vector
                    dx /= magnitude;
                    dy /= magnitude;                        //normalize the vector
                    if (dx == 0.0f)
                    {                                       //singularity: vertical axis
                        if (dy > 0.0f)
                        {
                            angle = PI / 2.0f;              //90
                        }
                        else
                        {
                            angle = PI * 3.0f / 2.0f;       //270
                        }
                    }
                    else if (dy > 0.0f)
                    {                                       //0..180
                        if (dx > 0.0f)
                        {                                   //0..90
                            angle = (real32)atan((double)(dy / dx));
                        }
                        else
                        {                                   //90..180
                            angle = PI - (real32)atan((double)(dy / -dx));
                        }
                    }
                    else
                    {                                       //180..360
                        if (dx < 0.0f)
                        {                                   //180..270
                            angle = (real32)atan((double)(dy / dx)) + PI;
                        }
                        else
                        {                                   //270..360
                            angle = 2.0 * PI - (real32)atan((double)(-dy / dx));
                        }
                    }
                    //now we have angle of main vector; offset that to get arrowhead vectors
                    x0 = x1 + (sdword)(cos((double)(angle - TUT_ArrowheadAngle)) * TUT_ArrowheadLength);
                    y0 = y1 + (sdword)(sin((double)(angle - TUT_ArrowheadAngle)) * TUT_ArrowheadLength);
                    primLine2(x0, y0, x1, y1, c);
                    x0 = x1 + (sdword)(cos((double)(angle + TUT_ArrowheadAngle)) * TUT_ArrowheadLength);
                    y0 = y1 + (sdword)(sin((double)(angle + TUT_ArrowheadAngle)) * TUT_ArrowheadLength);
                    primLine2(x0, y0, x1, y1, c);
                }
                break;

            case TUT_PointerTypeShip:
                rad = pointer->ship->impactable.collInfo.selCircleRadius;
                x = pointer->ship->impactable.collInfo.selCircleX;
                y = pointer->ship->impactable.collInfo.selCircleY;
                goto shipsCase;                             //rest of code is common

            case TUT_PointerTypeShips:
                selSelectionDimensions(&rndCameraMatrix, &rndProjectionMatrix, pointer->selection, &x, &y, &rad);
shipsCase:
                if(rad > 0.0)
                {                                           //if ship is on-screen
                    real32 sx, sy, deltx, delty, len;

                    rad = max(rad, TUT_ShipCircleSizeMin);
                    //x = pointer->ship->impactable.collInfo.selCircleX;
                    //y = pointer->ship->impactable.collInfo.selCircleY;

                    if (!stereo)
                    {
                        primGLCircleOutline2(x, y, rad, pieCircleSegmentsCompute(rad), colRGB(tutPulse/2, tutPulse, tutPulse/2));
                    }

                    sx = primScreenToGLX((pRect->x0 + pRect->x1) / 2);
                    sy = primScreenToGLY((pRect->y0 + pRect->y1) / 2);

                    deltx = x-sx;
                    delty = y-sy;

                    len = (real32)fsqrt(deltx*deltx + delty*delty);
                    len = (len - rad) / len;

                    if (len > 0.0f)
                    {
                        x0 = primGLToScreenX(sx);
                        y0 = primGLToScreenY(sy);

                        x1 = primGLToScreenX(sx + deltx * len);
                        y1 = primGLToScreenY(sy + delty * len);

                        tutClipSegToTextBox(&x0, &y0, &x1, &y1);
                        tutXrSourceSet(pointer, x0, y0);
                        if (!stereo)
                        {
                            primLine2(x0, y0, x1, y1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                        }
                    }

                }
                break;

            case TUT_PointerTypeShipHealth:
                rad = pointer->ship->impactable.collInfo.selCircleRadius;
                if(rad > 0.0)
                {                                           //if ship on-screen
                    x0 = (pRect->x0 + pRect->x1) / 2;
                    y0 = (pRect->y0 + pRect->y1) / 2;

                    x1 = (pointer->rect.x0 + pointer->rect.x1) / 2;
                    y1 = pointer->rect.y0;

                    tutClipSegToTextBox(&x0, &y0, &x1, &y1);    // (was &x0, &x1, &y0, &y1)
                    tutXrSourceSet(pointer, x0, y0);
                    if (!stereo)
                    {
                        primLine2(x0, y0, x1, y1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                        primRectOutline2(&pointer->rect, 1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                    }
                    else
                    {   // (in HUD pixels: invalid for the eye passes until their overlays write it)
                        pointer->rect.x0 = 1;
                        pointer->rect.x1 = 0;
                    }
                }
                break;

            case TUT_PointerTypeShipGroup:
                rad = pointer->ship->impactable.collInfo.selCircleRadius;
                if(rad > 0.0)
                {                                           //if ship on-screen
                    x0 = (pRect->x0 + pRect->x1) / 2;
                    y0 = (pRect->y0 + pRect->y1) / 2;

                    x1 = (pointer->rect.x0 + pointer->rect.x1) / 2;
                    y1 = pointer->rect.y0;

                    tutClipSegToTextBox(&x0, &y0, &x1, &y1);
                    tutXrSourceSet(pointer, x0, y0);
                    if (!stereo)
                    {
                        primLine2(x0, y0, x1, y1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                        primRectOutline2(&pointer->rect, 1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                    }
                    else
                    {   // (in HUD pixels: invalid for the eye passes until their overlays write it)
                        pointer->rect.x0 = 1;
                        pointer->rect.x1 = 0;
                    }
                }
                break;

            case TUT_PointerTypeRegion:
                primRectOutline2(&pointer->rect, 3, colRGB(tutPulse, tutPulse, tutPulse));
                break;

            case TUT_PointerTypeAIVolume:
                temp = volFindCenter(pointer->volume);

                selCircleComputeGeneral(&rndCameraMatrix, &rndProjectionMatrix,
                    (vector *)&temp, volFindRadius(pointer->volume),
                    &sx, &sy, &rad);

                if(rad > 0.0)
                {
                    real32 x, y, deltx, delty, len;

                    rad = max(rad, TUT_ShipCircleSizeMin);
                    x = sx;
                    y = sy;
                    if (!stereo)
                    {
                        primGLCircleOutline2(x, y, rad, pieCircleSegmentsCompute(rad), colRGB(tutPulse/2, tutPulse, tutPulse/2));
                    }

                    sx = primScreenToGLX((pRect->x0 + pRect->x1) / 2);
                    sy = primScreenToGLY((pRect->y0 + pRect->y1) / 2);

                    deltx = x-sx;
                    delty = y-sy;

                    len = (real32)fsqrt(deltx*deltx + delty*delty);
                    len = (len - rad) / len;

                    x0 = primGLToScreenX(sx);
                    y0 = primGLToScreenY(sy);

                    x1 = primGLToScreenX(sx + deltx * len);
                    y1 = primGLToScreenY(sy + delty * len);

                    tutClipSegToTextBox(&x0, &y0, &x1, &y1);
                    tutXrSourceSet(pointer, x0, y0);
                    if (!stereo)
                    {
                        primLine2(x0, y0, x1, y1, colRGB(tutPulse/2, tutPulse, tutPulse/2));
                    }
                }
                break;
        }
    }
    tutPulse = PulseVal(tutPulse);
    tutPointersDrawnThisFrame = TRUE;
}

// This function actually handles drawing the text in the region added by tutShowText
void tutDrawTextFunction(regionhandle reg)
{
char    *pString;
char    Line[256];
long    x, y, Width;
fonthandle  currFont;
featom  *pAtom = (featom *)reg->atom;
rectangle   rect;

    rect = reg->rect;
//    if(tutTextPointerType != TUT_PointerTypeNone)
    if (!tutPointersDrawnThisFrame)
    {
        tutDrawTextPointers(&rect);
    }

    // Draw the translucent blue box behind the text
    primRectTranslucent2(&rect, colRGBA(0, 0, 64, 192));

    currFont = fontMakeCurrent(tutTextFont);

    x = rect.x0+5;
    y = rect.y0+5;
    Width = (rect.x1 - rect.x0) - 10;

    pString = tutXrResolveText((char *)pAtom->pData);

    do {
        pString = tutGetNextTextLine(Line, pString, Width, 256); //256 defined above as size of Line
        if(Line[0])
            fontPrintf(x, y, colRGB(255, 255, 128), "%s", Line);
        y += fontHeight(" ");
    } while(pString && pString[0]);

    fontMakeCurrent(currFont);
}

void tutShowNextButton(void)
{
    if(tutNextVisible)
        tutHideNextButton();

    tutAllocateRootRegion();

    tutNextAtom.x = tutTextRect.x0 + 128;
    tutNextAtom.y = tutTextRect.y1;
    tutNextAtom.width = 64;
    tutNextAtom.height = 32;

    tutNextRegion = (buttonhandle)regChildAlloc(tutRootRegion, (smemsize)&tutNextAtom,
        tutNextAtom.x, tutNextAtom.y, tutNextAtom.width, tutNextAtom.height, sizeof(buttonhandle) - sizeof(regionhandle), 0);

    tutNextAtom.region = (void*)tutNextRegion;
    tutNextRegion->reg.atom = &tutNextAtom;
    tutNextRegion->reg.flags |= RPM_MouseEvents;
    tutNextAtom.pData = NULL;

    tutNextRegion->reg.processFunction = uicButtonProcess;
    tutNextRegion->processFunction = tutProcessNextButton;
    tutNextVisible = TRUE;

    regDrawFunctionSet((regionhandle)tutNextRegion, tutDrawNextButtonFunction);
}

void tutHideNextButton(void)
{
    if(tutNextRegion)
    {
        regRegionDelete((regionhandle)tutNextRegion);
        tutDeallocateRootRegion();
    }

    tutNextRegion = NULL;
    tutNextVisible = FALSE;

}

udword tutProcessNextButton(struct tagRegion *reg, smemsize ID, udword event, udword data)
{
    if(event == CM_ButtonClick)
    {
        tutNextButtonState = 1;
        return 1;
    }

    return 0;
}

void tutDrawNextButtonFunction(regionhandle reg)
{
    if(mouseInRect(&reg->rect))
    {
        if(mouseLeftButton())
            trRGBTextureMakeCurrent(tutTexture[TUT_NEXT_ON]);
        else
            trRGBTextureMakeCurrent(tutTexture[TUT_NEXT_MOUSE]);
    }
    else
        trRGBTextureMakeCurrent(tutTexture[TUT_NEXT_OFF]);

//  glEnable(GL_BLEND);
    primRectSolidTextured2(&reg->rect);
//  glDisable(GL_BLEND);
}

// Debug (xrcmd tut_next): click the Next button if it is shown.
bool32 tutNextButtonPress(void)
{
    if (!tutNextVisible)
    {
        return FALSE;
    }
    tutNextButtonState = 1;
    return TRUE;
}

sdword tutNextButtonClicked(void)
{
sdword  RetVal;

    RetVal = tutNextButtonState;
    tutNextButtonState = 0;

    return RetVal;
}


void tutShowBackButton(void)
{
    if(tutBackVisible)
    {
        tutPrevVisible = FALSE;
        tutHideBackButton();
    }

    tutAllocateRootRegion();

    tutBackAtom.x = tutTextRect.x0;
    tutBackAtom.y = tutTextRect.y1;
    tutBackAtom.width = 128;
    tutBackAtom.height = 32;

    tutBackRegion = (buttonhandle)regChildAlloc(tutRootRegion, (smemsize)&tutBackAtom,
        tutBackAtom.x, tutBackAtom.y, tutBackAtom.width, tutBackAtom.height, sizeof(buttonhandle) - sizeof(regionhandle), 0);

    tutBackAtom.region = (void*)tutBackRegion;
    tutBackRegion->reg.atom = &tutBackAtom;
    tutBackRegion->reg.flags |= RPM_MouseEvents;
    tutBackAtom.pData = NULL;

    tutBackRegion->reg.processFunction = uicButtonProcess;
    tutBackRegion->processFunction = tutProcessBackButton;
    tutBackVisible = TRUE;

    regDrawFunctionSet((regionhandle)tutBackRegion, tutDrawBackButtonFunction);
}

void tutShowPrevButton(void)
{
    if (tutBackVisible)
    {
        tutHideBackButton();
    }
    tutPrevVisible = TRUE;
    tutShowBackButton();
}

void tutHideBackButton(void)
{
    if(tutBackRegion)
    {
        regRegionDelete((regionhandle)tutBackRegion);
        tutDeallocateRootRegion();
    }

    tutBackRegion = NULL;
    tutBackVisible = FALSE;
    tutPrevVisible = FALSE;

}

udword tutProcessBackButton(struct tagRegion *reg, smemsize ID, udword event, udword data)
{
    if(event == CM_ButtonClick)
    {
        if((tutPrevVisible) && (tutLastLessonName[0]))
            strcpy(tutCurrLessonName, tutLastLessonName);

        // Saves live under the user settings path (SaveGame, VerifySaveFile). With flags 0 this
        // looked in the data dir: the same folder on Windows and the Mac, but not on Android or
        // Linux (<home>/.homeworld), where Restart Lesson did nothing.
        if (fileExists(tutCurrLessonName, FF_UserSettingsPath) && (VerifySaveFile(tutCurrLessonName) == VERIFYSAVEFILE_OK))
        {
            tutEnableEverything();
            spMainScreen();
            tbForceTaskbar(FALSE);
            gameEnd();

            tutorial = 1;

            utyLoadSinglePlayerGameGivenFilename(tutCurrLessonName);
            return 1;
        }
    }

    return 0;
}

void tutDrawBackButtonFunction(regionhandle reg)
{
    if (tutPrevVisible)
    {
        //put in pointer to prevlesson texture here
        if(mouseInRect(&reg->rect))
        {
            if(mouseLeftButton())
                trRGBTextureMakeCurrent(tutTexture[TUT_PREV_ON]);
            else
                trRGBTextureMakeCurrent(tutTexture[TUT_PREV_MOUSE]);
        }
        else
            trRGBTextureMakeCurrent(tutTexture[TUT_PREV_OFF]);
    }
    else
    {
        //the back button is displayed as a "Restart Lesson"
        if(mouseInRect(&reg->rect))
        {
            if(mouseLeftButton())
                trRGBTextureMakeCurrent(tutTexture[TUT_REST_ON]);
            else
                trRGBTextureMakeCurrent(tutTexture[TUT_REST_MOUSE]);
        }
        else
            trRGBTextureMakeCurrent(tutTexture[TUT_REST_OFF]);
    }

//  glEnable(GL_BLEND);
    primRectSolidTextured2(&reg->rect);
//  glDisable(GL_BLEND);
}


// Returns the next "StartFrom" value, and copies the token into pDest
long GetNextCommaDelimitedToken(char *pString, char *pDest, long StartFrom)
{
static char *pSrc = NULL;
long Index = 0, Len;

    if(pString)
    {
        pSrc = pString;
        Index = 0;
    }

    if(pSrc)
    {
        Index = StartFrom;
        Len = 0;

        while(pSrc[Index] && pSrc[Index] != ',' && pSrc[Index] != 0x0a && pSrc[Index] != 0x0d)
        {
            pDest[Len] = pSrc[Index];
            Len++;
            Index++;
        }
        pDest[Len] = 0;

        if(pSrc[Index] == ',')
            Index++;
        else
            pSrc = NULL;
    }
    else
        return 0;

    return Index;
}

long tutFindTokenIndex(char *pTokenList[], char *pToken)
{
long    i;

    i = 0;
    while(pTokenList[i][0])
    {
        if(strcasecmp(pTokenList[i], pToken) == 0)
            return i;
        i++;
    }

    return -1;
}

/*-----------------------------------------------------------------------------
    T-2 (Docs/controller-ui-plan.md 4.4): in the XR build the mouse and keyboard
    images are replaced by controller glyphs (xrglyph.c), the same for every
    language, or by pictures of hands when the texts are the hands' (AU-6): with
    microgestures, then without. Drawn by role: "pointer" is the right controller
    or hand and "modifier" the left one unless left-handed. Images not listed here
    (Next, Previous, Restart: language-dependent "NEXT" text) keep the original.
    A hand picture's file and arrows follow from its name, arrow and hand (xrhandpic.c).
-----------------------------------------------------------------------------*/
enum { TUT_HAND_POINTER, TUT_HAND_MODIFIER, TUT_HAND_LEFT };   // (the last: whatever the handedness)
typedef struct
{
    const char *picture;        // NULL: none for this step
    int hand;                   // TUT_HAND_*
    const char *arrow;          // L R U D across the view, PULL / PUSH, or the thumb's way
    const char *label;          // the words under it: the gesture, or what it does
} TutHandPicture;

static const struct { const char *image; XrGlyph glyph; TutHandPicture micro, noMicro; } tutXrGlyphMap[] =
{
    { "Tut_Mouse_ButtonR_MoveLRUD", XRG_ROTATE, // pointer stick: rotate the camera
      { "FIST_DRAG", TUT_HAND_POINTER, "LRUD", "FIST" },
      { "MIDDLE_DRAG", TUT_HAND_POINTER, "LRUD", "MIDDLE PINCH" } },
    { "Tut_Mouse_ButtonR_MoveLR", XRG_ROTATE_LR,
      { "FIST_DRAG", TUT_HAND_POINTER, "LR", "FIST" },
      { "MIDDLE_DRAG", TUT_HAND_POINTER, "LR", "MIDDLE PINCH" } },
    { "Tut_Mouse_ButtonR_MoveU", XRG_ROTATE_U,
      { "FIST_DRAG", TUT_HAND_POINTER, "U", "FIST" },
      { "MIDDLE_DRAG", TUT_HAND_POINTER, "U", "MIDDLE PINCH" } },
    { "Tut_Mouse_ButtonR_MoveD", XRG_ROTATE_D,
      { "FIST_DRAG", TUT_HAND_POINTER, "D", "FIST" },
      { "MIDDLE_DRAG", TUT_HAND_POINTER, "D", "MIDDLE PINCH" } },
    { "Tut_Mouse_ButtonLR_MoveUD", XRG_ZOOM, // modifier stick up/down: zoom
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PULL+PUSH", "ZOOM" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PULL+PUSH", "ZOOM" } },
    { "Tut_Mouse_Middle_RollUD", XRG_ZOOM,
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PULL+PUSH", "ZOOM" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PULL+PUSH", "ZOOM" } },
    { "Tut_Mouse_ButtonLR_MoveU", XRG_ZOOM_IN,
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PULL", "ZOOM IN" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PULL", "ZOOM IN" } },
    { "Tut_Mouse_Middle_RollU", XRG_ZOOM_IN,
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PULL", "ZOOM IN" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PULL", "ZOOM IN" } },
    { "Tut_Mouse_ButtonLR_MoveD", XRG_ZOOM_OUT,
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PUSH", "ZOOM OUT" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PUSH", "ZOOM OUT" } },
    { "Tut_Mouse_Middle_RollD", XRG_ZOOM_OUT,
      { "FIST_PUSHPULL", TUT_HAND_MODIFIER, "PUSH", "ZOOM OUT" },
      { "MIDDLE_PUSHPULL", TUT_HAND_MODIFIER, "PUSH", "ZOOM OUT" } },
    { "Tut_Mouse_ButtonL", XRG_CLICK, // pointer trigger
      { "PINCH", TUT_HAND_POINTER, NULL, "PINCH" },
      { "PINCH", TUT_HAND_POINTER, NULL, "PINCH" } },
    { "Tut_Mouse_ButtonR", XRG_CLICK, // only in MoveUpRelease: "pull the trigger to move"
      { "PINCH", TUT_HAND_POINTER, NULL, "PINCH" },
      { "PINCH", TUT_HAND_POINTER, NULL, "PINCH" } },
    { "Tut_Mouse_Lbandbox", XRG_BAND,
      { "PINCH_DRAG", TUT_HAND_POINTER, NULL, "PINCH + DRAG" },
      { "PINCH_DRAG", TUT_HAND_POINTER, NULL, "PINCH + DRAG" } },
    { "Tut_Mouse_ButtonL_MoveLRUD", XRG_BAND, // left-drag (not used by the script)
      { "PINCH_DRAG", TUT_HAND_POINTER, NULL, "PINCH + DRAG" },
      { "PINCH_DRAG", TUT_HAND_POINTER, NULL, "PINCH + DRAG" } },
    { "Tut_Mouse_ButtonM", XRG_FOCUS, // pointer A (left-handed: X)
      { "THUMB_FORWARD", TUT_HAND_POINTER, "FORWARD", "FOCUS" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "FOCUS" } },
    { "Tut_Key_F", XRG_FOCUS,
      { "THUMB_FORWARD", TUT_HAND_POINTER, "FORWARD", "FOCUS" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "FOCUS" } },
    { "Tut_Rightclick", XRG_GRIP, // pointer grip: context menu
      { "MIDDLE", TUT_HAND_POINTER, NULL, "MIDDLE PINCH" },
      { "MIDDLE", TUT_HAND_POINTER, NULL, "MIDDLE PINCH" } },
    { "Tut_Key_M", XRG_MOVE, // pointer stick press
      { "THUMB_TAP", TUT_HAND_POINTER, NULL, "MOVE" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "MOVE" } },
    { "Tut_Key_Shift", XRG_SHIFT, // modifier grip
      { "PINCH", TUT_HAND_MODIFIER, NULL, "HOLD" },
      { "PINCH", TUT_HAND_MODIFIER, NULL, "HOLD" } },
    { "Tut_Key_Ctrl", XRG_CTRL, // modifier trigger
      { "MIDDLE_DRAG", TUT_HAND_MODIFIER, NULL, "ATTACK" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "ATTACK" } },
    { "Tut_Key_Alt", XRG_ALT, // modifier X (left-handed: A)
      { "MIDDLE_DRAG", TUT_HAND_MODIFIER, NULL, "FOCUS ON" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "FOCUS ON" } },
    { "Tut_Key_Space", XRG_SENSORS, // modifier stick, short press
      { "THUMB_TAP", TUT_HAND_MODIFIER, NULL, "SENSORS" },
      { "MIDDLE", TUT_HAND_MODIFIER, NULL, "SENSORS" } },
    { "Tut_Key_Tab", XRG_NEXT_FORMATION, // modifier stick pushed right and held
      { "THUMB_RIGHT", TUT_HAND_MODIFIER, "RIGHT", "NEXT FORMATION" },
      { "PINCH_DRAG", TUT_HAND_MODIFIER, NULL, "NEXT FORMATION" } },
    { "Tut_XR_ButtonB", XRG_BACK, // pointer B (left-handed: Y): Escape
      { "THUMB_BACK", TUT_HAND_POINTER, "BACK", "BACK" },
      { NULL, TUT_HAND_POINTER, NULL, NULL } },
    { "Tut_XR_Menu", XRG_MENU, // the left controller's menu button: pause
      { "PALM_FACE_PINCH", TUT_HAND_LEFT, NULL, "PALM + PINCH" },
      { "PALM_FACE_PINCH", TUT_HAND_LEFT, NULL, "PALM + PINCH" } },
    { "Tut_XR_Radial", XRG_RADIAL, // modifier stick held down: open the radial menu
      { "PALM_UP", TUT_HAND_MODIFIER, NULL, "PALM UP" },
      { "PALM_UP", TUT_HAND_MODIFIER, NULL, "PALM UP" } },
    { "Tut_XR_RadialPick", XRG_RADIAL_PICK, // modifier stick held, pushed to a sector, let go
      { "POKE", TUT_HAND_POINTER, NULL, "TOUCH" },
      { "POKE", TUT_HAND_POINTER, NULL, "TOUCH" } },
    { "Tut_XR_StickPress", XRG_SENSORS, // modifier stick pressed (radial menu centre: back / close)
      { "PALM_DOWN", TUT_HAND_MODIFIER, NULL, "PALM DOWN" },
      { "PALM_DOWN", TUT_HAND_MODIFIER, NULL, "PALM DOWN" } },
};

// tutImageList[index]'s entry in tutXrGlyphMap, or -1 (no glyphs, or kept as it is).
static sdword tutImageMapped(long index)
{
    udword i;

    if (index < 0 || index >= TUT_NUM_IMAGES || !xrGlyphEnabled())
    {
        return -1;
    }
    for (i = 0; i < sizeof(tutXrGlyphMap) / sizeof(tutXrGlyphMap[0]); i++)
    {
        if (strcasecmp(tutXrGlyphMap[i].image, tutImageList[index]) == 0)
        {
            return i;
        }
    }
    return -1;
}

// The controller glyph that replaces image tutImageList[index], or -1.
static sdword tutImageGlyph(long index)
{
    sdword i = tutImageMapped(index);

    return i >= 0 && tutHelp.input == XRHELP_CONTROLLERS ? (sdword)tutXrGlyphMap[i].glyph : -1;
}

// The hand picture that replaces it, or NULL (controllers are explained, or it has none).
static const TutHandPicture *tutImageHand(long index)
{
    sdword i = tutImageMapped(index);
    const TutHandPicture *p;

    if (i < 0 || tutHelp.input == XRHELP_CONTROLLERS)
    {
        return NULL;
    }
    p = tutHelp.input == XRHELP_HANDS_MICRO ? &tutXrGlyphMap[i].micro : &tutXrGlyphMap[i].noMicro;
    return p->picture != NULL ? p : NULL;
}

// Whether image index has something to show for the input in use.
static bool32 tutImageShown(long index)
{
    const TutHandPicture *p;

    if (tutHelp.input == XRHELP_CONTROLLERS || tutImageMapped(index) < 0)
    {
        return TRUE;
    }
    p = tutImageHand(index);
    return p != NULL && xrHandPicFind(p->picture, p->arrow) >= 0;
}

// Whether two images show the same thing (button M and key F).
static bool32 tutImageSame(long a, long b)
{
    const TutHandPicture *p = tutImageHand(a), *q = tutImageHand(b);

    if (p != NULL && q != NULL)
    {
        return strcmp(p->picture, q->picture) == 0 && p->hand == q->hand &&
               strcmp(p->arrow ? p->arrow : "", q->arrow ? q->arrow : "") == 0 &&
               strcmp(p->label ? p->label : "", q->label ? q->label : "") == 0;
    }
    return tutImageGlyph(a) >= 0 && tutImageGlyph(a) == tutImageGlyph(b);
}

// Whether image index shows the left controller or hand (else the right one).
static bool32 tutImageOnLeft(long index)
{
    const TutHandPicture *p = tutImageHand(index);

    if (p != NULL)
    {
        return p->hand == TUT_HAND_LEFT || (p->hand == TUT_HAND_MODIFIER) != (tutHelp.leftHanded != 0);
    }
    return xrGlyphOnLeftController(tutImageGlyph(index), xrGlyphLeftHanded());
}

// Size of one image cell: the glyphs are twice the original 64 px images, the pictures of hands
// a little more, with their labels under them. Cells are set apart a little, so the labels don't
// run together.
static sdword tutHandPictureSize = XRHANDPIC_SIZE;      // chosen for the strip (tutShowImages)

static sdword tutImageCellSize(void)
{
    if (!xrGlyphEnabled())
    {
        return 64;
    }
    return tutHelp.input == XRHELP_CONTROLLERS ? XRG_SIZE : tutHandPictureSize;
}

static sdword tutImageCellHeight(void)
{
    const bool32 hands = xrGlyphEnabled() && tutHelp.input != XRHELP_CONTROLLERS;

    return tutImageCellSize() + (hands ? XRHANDPIC_LABEL : 0);
}

/*-----------------------------------------------------------------------------
    Connector words between the glyphs (2026-12-11, user decision, Docs/controller-ui-plan.md
    4.4): AND where the step needs both controls at once, OR where either one does, THEN
    where one follows the other; a single glyph, or controls listed side by side to try out
    (rotate and zoom), get none. Per TutShowImages list, as the script writes it (case
    ignored); one character per gap of the strip as drawn, left to right (XRG_SEP_*: '&'
    AND, '|' OR, '>' THEN, ' ' none). Lists not here: no words.
    Order: the strip normally puts the left controller's glyphs first, so a list without
    THEN that has both controllers must use one kind throughout (then the order doesn't
    matter), mixed kinds only within one controller's glyphs. A list with THEN is drawn in
    script order instead (tutImageScriptOrder), so a sequence always reads in its order.
-----------------------------------------------------------------------------*/
static const struct { const char *images; const char *separators; } tutXrSeparators[] =
{
    // AND: both together
    { "Tut_Key_Ctrl,Tut_Mouse_Lbandbox",    "&" },  // BandboxAttack: hold modifier trigger and drag a box
    { "Tut_Key_Alt,Tut_Mouse_ButtonL",      "&" },  // AltFocus: hold X and click a ship
    { "Tut_Key_Alt,Tut_Mouse_Lbandbox",     "&" },  // AltFocusBandbox: hold X and drag a box
    // OR: either one
    { "Tut_Mouse_ButtonL,Tut_Mouse_Lbandbox", "|" },    // MoveSelectScouts: click or drag a box
    { "Tut_Key_M,Tut_Rightclick",           "|" },  // MoveHitM, MoveHitM2, MovePractice: stick press or the menu's Move
    { "Tut_Rightclick,Tut_Key_Tab",         "|" },  // FormationPractice: the menu's Formation or the next-formation flick
    { "Tut_Mouse_ButtonL,Tut_XR_ButtonB",   "|" },  // BuildManagerClose: click Close or press B
    { "Tut_XR_RadialPick,Tut_Mouse_ButtonL", "|" }, // QuickMenuOverlay, QuickMenuSubRing (XR): stick pick or ray + trigger
    { "Tut_XR_ButtonB,Tut_XR_StickPress",   "|" },  // QuickMenuClose (XR): B or a press at the menu's centre
    // THEN: a sequence
    { "Tut_Mouse_ButtonL,Tut_Mouse_Lbandbox,Tut_Mouse_ButtonM,Tut_Key_F", "|>" },  // SelectFocusPractice: (click or box) then focus
};

static void tutImageSeparatorsSet(char *szImages, long count)
{
    udword i;
    long gap;
    const char *sep = "";

    for (i = 0; i < sizeof(tutXrSeparators) / sizeof(tutXrSeparators[0]); i++)
    {
        if (strcasecmp(tutXrSeparators[i].images, szImages) == 0)
        {
            sep = tutXrSeparators[i].separators;
            break;
        }
    }
    for (gap = 0; gap < count - 1 && gap < (long)sizeof(tutImageSeparators) - 1; gap++)
    {
        tutImageSeparators[gap] = *sep ? *sep++ : XRG_SEP_NONE;
    }
    tutImageSeparators[max(gap, 0)] = 0;
    tutImageScriptOrder = strchr(tutImageSeparators, XRG_SEP_THEN) != NULL;
}

// Width of gap i of the strip (between drawn cells i and i + 1).
static sdword tutImageGapWidth(long gap)
{
    if (!xrGlyphEnabled())
    {
        return 0;
    }
    return xrGlyphSeparatorWidth(tutImageSeparators[gap]);
}

long tutParseImagesIntoIndices(char *szImages)
{
char    szToken[256];
long    StrIndex, Count, TokenIndex;

    Count = 0;
    StrIndex = GetNextCommaDelimitedToken(szImages, szToken, 0);
    while(StrIndex)
    {
        TokenIndex = tutFindTokenIndex(tutImageList, szToken);

        if (xrGlyphEnabled())
        {
            long i;

            if (TokenIndex == -1 && strcasecmp(szToken, "Tut_MouseButtonM") == 0)
            {   // a typo in Tutorial1.kas (lesson 3); it used to end the list there
                TokenIndex = tutFindTokenIndex(tutImageList, "Tut_Mouse_ButtonM");
            }
            if (TokenIndex == -1)
            {   // skip unknown names instead of ending the list
                StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
                continue;
            }
            for (i = 0; i < Count; i++)
            {   // two images for the same control (button M and key F): draw one glyph
                if (tutImageSame(szImageIndexList[i], TokenIndex))
                {
                    break;
                }
            }
            if (i < Count || !tutImageShown(TokenIndex))
            {
                StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
                continue;
            }
        }

        if(TokenIndex != -1)
            szImageIndexList[Count] = TokenIndex;
        else
            szImageIndexList[Count] = 0;

        Count++;
        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }

    szImageIndexList[Count] = 0;
    return Count;
}


/*
This function will accept a comma delimited list of images to be displayed, in
order of appearance in this list, from left to right on the screen.  The image
list is included in the header.
*/
void tutShowImages(char *szImages)
{
long    ImageCount, i;
sdword  x, y;

    if(tutImageVisible)
        tutHideImages();

    ImageCount = tutParseImagesIntoIndices(szImages);
    tutImageAtom.pData = (ubyte *) szImages;
    tutImageVisible = TRUE;
    if (ImageCount == 0)
    {   // nothing to show for the input in use; the list is kept for when that changes (tutHelpUpdate)
        return;
    }

    tutAllocateRootRegion();

    tutImageSeparatorsSet(szImages, xrGlyphEnabled() ? ImageCount : 0);

    // two hands at full size are wider than the margin beside the build manager
    tutHandPictureSize = ImageCount > 1 && tutManagerScreenOpen() == 1 ? XRHANDPIC_SIZE_SMALL : XRHANDPIC_SIZE;
    tutImageAtom.width = ImageCount * tutImageCellSize();
    for (i = 0; i < ImageCount - 1; i++)
    {
        tutImageAtom.width += tutImageGapWidth(i);
    }
    tutImageAtom.height = tutImageCellHeight();
    tutImageStripPlace(tutImageAtom.width, tutImageAtom.height, &x, &y);
    tutImageAtom.x = (sword)x;
    tutImageAtom.y = (sword)y;

    tutImageRegion = regChildAlloc(tutRootRegion, (smemsize)&tutImageAtom,
        tutImageAtom.x, tutImageAtom.y, tutImageAtom.width, tutImageAtom.height, 0, 0);

    tutImageAtom.region = (void*)tutImageRegion;
    tutImageRegion->atom = &tutImageAtom;

    regDrawFunctionSet(tutImageRegion, tutDrawImageFunction);
}

// The glyphs' highlight: a triangle wave over the range of the pointers' tutPulse (about the
// same rate), from the clock, since tutPulse only moves while a pointer is drawn.
static sdword tutGlyphPulse(void)
{
    const udword period = 1100;                 // ms
    udword t = SDL_GetTicks() % period;
    real32 f = t < period / 2 ? (real32)t / (period / 2) : (real32)(period - t) / (period / 2);
    return (sdword)(f * 255.0f);
}

void tutDrawImageFunction(regionhandle reg)
{
rectangle   rect;
long    i, Index;
sdword  x, y;
sdword  cell = tutImageCellSize(), glyph;
const TutHandPicture *hand;

long    pass, slot = 0;

    // follow the text box (its height and buttons change while the strip is up)
    tutImageStripPlace(tutImageAtom.width, tutImageAtom.height, &x, &y);
    if (x != reg->rect.x0 || y != reg->rect.y0)
    {
        tutImageAtom.x = x;
        tutImageAtom.y = y;
        reg->rect.x0 = x;
        reg->rect.y0 = y;
        reg->rect.x1 = x + tutImageAtom.width;
        reg->rect.y1 = y + tutImageAtom.height;
    }

//  glEnable(GL_BLEND);
    // Glyphs of the left controller go left of the right controller's (script order within
    // each), like the controllers in the hands; the L/R tags then sit at the outer corners
    // instead of side by side in the middle ("R L"). Decided per frame: handedness can change.
    // A sequence (THEN) keeps the script's order in one pass, whatever the hands.
    for (pass = 0; pass < (tutImageScriptOrder ? 1 : 2); pass++)
    {
        for (i = 0; szImageIndexList[i]; i++)
        {
            Index = szImageIndexList[i];

            glyph = tutImageGlyph(Index);
            hand = tutImageHand(Index);
            if (glyph >= 0 || hand != NULL)
            {
                if (!tutImageScriptOrder && tutImageOnLeft(Index) != (pass == 0))
                {
                    continue;
                }
                if (slot > 0)
                {
                    xrGlyphDrawSeparator(tutImageSeparators[slot - 1], x - tutImageGapWidth(slot - 1),
                                         y + (cell - XRG_SIZE) * 2 / 5,
                                         tutImageGapWidth(slot - 1));
                }
                if (hand != NULL)
                {
                    xrHandPicDraw(xrHandPicFind(hand->picture, hand->arrow), tutImageOnLeft(Index), x, y, cell,
                                  tutGlyphPulse(), hand->label, tutTextFont);
                }
                else
                {
                    xrGlyphDraw(glyph, x, y, tutGlyphPulse(), tutTextFont);
                }
                x += cell + tutImageGapWidth(slot);
                slot++;
                continue;
            }
            if (pass != 0)
            {
                continue;
            }
            trRGBTextureMakeCurrent(tutTexture[Index]);
            rect.x0 = x;
            rect.y0 = y;
            rect.x1 = x + cell;
            rect.y1 = y + cell;
            primRectSolidTextured2(&rect);
            x += cell + tutImageGapWidth(slot);
            slot++;
        }
    }
//  glDisable(GL_BLEND);
}


void tutHideImages(void)
{
    if(tutImageRegion)
    {
        regRegionDelete(tutImageRegion);
        tutDeallocateRootRegion();
    }

    tutImageRegion = NULL;
    tutImageVisible = FALSE;
}

/*-----------------------------------------------------------------------------
    Name        : tutStartup
    Description : tutorial init function called at game startup
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutStartup(void)
{
    sdword index;

    for (index = 0; tutImageList[index][0]; index++)
    {
        tutTexture[index] = TR_InvalidInternalHandle;
        tutImage[index] = NULL;
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutShutdown
    Description : Shutdown function called at game shutdown time
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutShutdown(void)
{
    ;
}

/*-----------------------------------------------------------------------------
    Name        : tutInitialize
    Description : Tutorial init function called once for every tutorial load
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutInitialize(void)
{
    long    i;
    char    Filename[256];

    i = 0;

    if (xrGlyphEnabled())
    {
        xrGlyphsLoad();
    }
    while( tutImageList[i][0] )
    {
        if (tutImageMapped(i) >= 0 || strncasecmp(tutImageList[i], "Tut_XR_", 7) == 0)
        {   // replaced by a controller glyph, or a glyph only (no image file): not loaded
            i++;
            continue;
        }
        if (tutTexture[i] == TR_InvalidInternalHandle)
        {
            dbgAssertOrIgnore(tutImage[i] == NULL);
#ifdef _WIN32
            strcpy(Filename, "feman\\texdecorative\\");
#else
            strcpy(Filename, "feman/texdecorative/");
#endif

            //load the correct texture depending on language
            if (strCurLanguage == languageEnglish)
            {
                strcat(Filename, tutImageList[i]);
            }
            else if (strCurLanguage == languageFrench)
            {
                strcat(Filename, tutFrenchImageList[i]);
            }
            else if (strCurLanguage == languageGerman)
            {
                strcat(Filename, tutGermanImageList[i]);
            }
            else if (strCurLanguage == languageSpanish)
            {
                strcat(Filename, tutSpanishImageList[i]);
            }
            else if (strCurLanguage == languageItalian)
            {
                strcat(Filename, tutItalianImageList[i]);
            }
            else
            {
                //defaults to english
                strcat(Filename, tutImageList[i]);
            }

            strcat(Filename, ".LiF");
            tutImage[i] = trLIFFileLoad(Filename, NonVolatile);

            dbgAssertOrIgnore(tutImage[i] != NULL);
            tutTexture[i] = trRGBTextureCreate((color *)tutImage[i]->data, tutImage[i]->width, tutImage[i]->height, TRUE);
        }
        i++;    // was inside the if: an image already loaded looped here for ever
    }
}

/*-----------------------------------------------------------------------------
    Name        : tutUnInitialize
    Description : Tutorial shutdown function called at the end of a tutorial game
    Inputs      :
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void tutUnInitialize(void)
{
long    i;

    tutHideText();
    tutHideImages();
    tutHideNextButton();
    tutHideBackButton();

    i = 0;
    while( tutImageList[i][0] )
    {
        if(tutImage[i] != NULL)
        {
            memFree(tutImage[i]);
            tutImage[i] = NULL;
        }

        if (tutTexture[i] != TR_InvalidInternalHandle)
        {
            trRGBTextureDelete(tutTexture[i]);
            tutTexture[i] = TR_InvalidInternalHandle;
        }
        i++;
    }
    xrGlyphsUnload();
    xrHandPicsUnload();
    tutEnableEverything();
}

void tutSetFlagIndex(sdword Index, sdword Val)
{
sdword *pFlagMem;
sdword FlagBit;

    //hack code to get speech to work when game paused
    if (Index == 1)
    {
        FalkosFuckedUpTutorialFlag = !Val;
    }

    pFlagMem = (sdword *)&tutEnable;
	pFlagMem += Index/32;

	FlagBit = 1 << (Index & 31);

    if(Val)
        *pFlagMem |= FlagBit;
    else
        *pFlagMem &= ~FlagBit;
}

void tutEnableEverything(void)
{
long    i;

    for(i=0; i<sizeof(tutGameEnableFlags)*8; i++)
        tutSetFlagIndex(i, 1);
}

void tutDisableEverything(void)
{
long    i;

    for(i=0; i<sizeof(tutGameEnableFlags)*8; i++)
        tutSetFlagIndex(i, 0);
}

void tutSetEnableFlags(char *pFlagString, long Val)
{
char    szToken[256];
long    StrIndex, TokenIndex;

    StrIndex = GetNextCommaDelimitedToken(pFlagString, szToken, 0);
    while(StrIndex)
    {
        TokenIndex = tutFindTokenIndex(tutGameEnableString, szToken);
        tutSetFlagIndex(TokenIndex, Val);
        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }
}

void tutBuilderSetRestrictions(char *pShipTypes, bool32 bRestricted)
{
ShipType    st;
char    szToken[256];
long    StrIndex;

    StrIndex = GetNextCommaDelimitedToken(pShipTypes, szToken, 0);
    while(StrIndex)
    {
        st = StrToShipType(szToken);
        tutBuildRestrict[st] = bRestricted;

        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }

    // usually BuildArrows are on when the player can build things
    // but the arrows can be disabled seperately if needed
    tutSetEnableFlags("BuildArrows", !bRestricted);
}

void tutBuilderRestrictAll(void)
{
int i;

    for(i=0; i<TOTAL_STD_SHIPS; i++)
        tutBuildRestrict[i] = 1;

    tutSetEnableFlags("BuildArrows", 0);
}

void tutBuilderRestrictNone(void)
{
int i;

    for(i=0; i<TOTAL_STD_SHIPS; i++)
        tutBuildRestrict[i] = 0;

    tutSetEnableFlags("BuildArrows", 1);
}

sdword tutIsBuildShipRestricted(sdword shipType)
{
    return tutBuildRestrict[shipType];
}

sdword tutSelectedContainsShipType(ShipType st)
{
long i, j;

    for(i=0, j=0; i<selSelected.numShips; i++)
    {
        if(selSelected.ShipPtr[i]->shiptype == st)
            j++;
    }
    return j;
}

sdword tutSelectedContainsShipTypes(char *pShipTypes)
{
ShipType    st;
char    szToken[256];
long    StrIndex, Count;

    Count = 0;
    StrIndex = GetNextCommaDelimitedToken(pShipTypes, szToken, 0);
    while(StrIndex)
    {
        st = StrToShipType(szToken);

        Count += tutSelectedContainsShipType(st);

        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }

    return Count;
}

void tutGameMessage(char *eventName)
{
    if (!tutorial)
    {
        return;
    }

#ifdef HW_BUILD_FOR_DEBUGGING
    dbgMessagef("%s: '%s'", __func__, eventName);
#endif

    if( !tutGameMessageInQueue(eventName) && tutGameMessageIndex < 16 )
    {
        strcpy(tutGameMessageList[ tutGameMessageIndex ], eventName);
        tutGameMessageIndex++;
    }
}

bool32 tutGameSentMessage(char *eventNames)
{
    bool32 in_queue = tutGameMessageInQueue(eventNames);

    tutResetGameMessageQueue();
    
    return in_queue;
}

bool32 tutGameMessageInQueue(char *eventNames)
{
    udword  i;
    char    szToken[256];
    long    StrIndex;

    StrIndex = GetNextCommaDelimitedToken(eventNames, szToken, 0);
    while (StrIndex)
    {
        for (i=0; i<tutGameMessageIndex; i++)
        {
            if (strcasecmp(szToken, tutGameMessageList[i]) == 0)
            {
                return TRUE;
            }
        }
        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }

    return FALSE;
}

void tutResetGameMessageQueue(void)
{
    tutGameMessageIndex = 0;
}

/*-----------------------------------------------------------------------------
    Radial menu events for the XR tutorial's Quick Menu lesson (xrradial.c reports
    them; Tutorial1.kas waits on them with TutRadialMenuEvent): "open", "ring_<name>"
    (a sub-ring entered, e.g. "ring_formation"), "run_<xrcmd name>" (a command run,
    e.g. "run_tactical_overlay"), "back" (a sub-ring back to the main ring), "close"
    (closed with B / the centre on the main ring), "deny" (a greyed-out item picked).
    Unlike the game message queue, a query doesn't clear them: only
    TutResetRadialMenuEvents does.
-----------------------------------------------------------------------------*/
#define TUT_RADIAL_EVENTS       32
#define TUT_RADIAL_EVENT_LEN    40
static char tutRadialEventList[TUT_RADIAL_EVENTS][TUT_RADIAL_EVENT_LEN];
static udword tutRadialEventCount;

void tutRadialMenuEvent(const char *eventName)
{
    udword i;

    if (!tutorial)
    {
        return;
    }
    for (i = 0; i < tutRadialEventCount; i++)
    {
        if (strcasecmp(tutRadialEventList[i], eventName) == 0)
        {
            return;
        }
    }
    if (tutRadialEventCount < TUT_RADIAL_EVENTS)
    {
        strncpy(tutRadialEventList[tutRadialEventCount], eventName, TUT_RADIAL_EVENT_LEN - 1);
        tutRadialEventList[tutRadialEventCount][TUT_RADIAL_EVENT_LEN - 1] = 0;
        tutRadialEventCount++;
    }
}

bool32 tutRadialMenuEventSeen(char *eventNames)
{
    udword  i;
    char    szToken[256];
    long    StrIndex;

    StrIndex = GetNextCommaDelimitedToken(eventNames, szToken, 0);
    while (StrIndex)
    {
        for (i = 0; i < tutRadialEventCount; i++)
        {
            if (strcasecmp(szToken, tutRadialEventList[i]) == 0)
            {
                return TRUE;
            }
        }
        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }
    return FALSE;
}

void tutResetRadialMenuEvents(void)
{
    tutRadialEventCount = 0;
}

sdword tutContextMenuDisplayedForShipType(char *pShipType)
{
    ShipType st;

    st = StrToShipType(pShipType);
    return (tutFEContextMenuShipType == st);
}

void tutResetContextMenuShipTypeTest(void)
{
    tutFEContextMenuShipType = (ShipType)-1;
}


sdword tutBuildManagerShipTypeInBatchQueue(char *pShipType)
{
    long        i;
    ShipType    st;

    st = StrToShipType(pShipType);
    for (i=0; cmShipsAvailable[i].nJobs != -1; i++)
    {
        if(cmShipsAvailable[i].type == st)
            return cmShipsAvailable[i].nJobs;
    }

    return 0;
}

sdword tutBuildManagerShipTypeInBuildQueue(char *pShipType)
{
    long        index;
    ShipType    st;
    Node        *node;
    Ship        *factoryship;
    shipsinprogress *sinprogress;
    shipinprogress  *progress;

    st = StrToShipType(pShipType);

    node = listofShipsInProgress.head;
    while (node != NULL)
    {
        sinprogress = (shipsinprogress *)listGetStructOfNode(node);
        factoryship = sinprogress->ship;

        if (factoryship->playerowner == universe.curPlayerPtr)
        {
            for (index = 0, progress = &sinprogress->progress[0]; index < TOTAL_STD_SHIPS; index++, progress++)
            {
                if(progress->info && progress->info->shiptype == st)
                    return progress->nJobs;
            }
        }
        node = node->next;
    }

    return 0;
}

//external function definition
shipinprogress *cmSIP(udword index);

/*-----------------------------------------------------------------------------
    Name        : tutBuildManagerShipTypeSelected
    Description : Returns TRUE if the shiptype is selected in the build manager
    Inputs      : pShipType - string of shiptypes
    Outputs     :
    Return      : TRUE or FALSE
----------------------------------------------------------------------------*/

sdword tutBuildManagerShipTypeSelected(char *pShipType)
{
    ShipType shiptype;
    shipinprogress *shipprog;

    shiptype = StrToShipType(pShipType);
    shipprog = cmSIP(shiptype);

    if (shipprog->selected)
    {
        return 1;
    }
    else
    {
        return 0;
    }
}



long tutCameraFocusShipCount(ShipType st)
{
long Count = 0;
CameraStackEntry *entry;
long    i;

    entry = currentCameraStackEntry(&universe.mainCameraCommand);

    for(i=0; i<entry->focus.numShips; i++)
    {
        if(entry->focus.ShipPtr[i]->shiptype == st)
            Count++;
    }
    return Count;
}


sdword tutCameraFocusedOnShipType(char *pShipTypes)
{
char    szToken[256];
long    StrIndex, Count;
ShipType st;

    if (smSensorsActive)
    {
        //camera can't be focused on a ship in the Sensors Manager
        return 0;
    }
    Count = 0;
    StrIndex = GetNextCommaDelimitedToken(pShipTypes, szToken, 0);
    while(StrIndex)
    {
        st = StrToShipType(szToken);
        Count += tutCameraFocusShipCount(st);
        StrIndex = GetNextCommaDelimitedToken(NULL, szToken, StrIndex);
    }
    return Count;
}


/*-----------------------------------------------------------------------------
    Tutorial voice lines muted in the XR build (T-3, Docs/controller-ui-plan.md
    4.5 b). The original recordings can't be changed, and these 28 tell the
    player to use the mouse or keyboard, which contradicts the controller text
    on screen (T-1). Muting only drops the voice: the tutorial script never
    waits for speech (its steps advance on Next or game state), and the
    subtitle of a line only appears when its stream plays (sstream.c).
-----------------------------------------------------------------------------*/
static const struct
{
    sdword event;
    const char *name;
} tutMutedVoice[] =
{
    // "hold the right mouse button and drag the mouse"
    { TUT_CameraMoveDescription,        "TUT_CameraMoveDescription" },
    // "hold both mouse buttons and drag ... mouse wheel"
    { TUT_CameraZoomDescription,        "TUT_CameraZoomDescription" },
    // "leftclick on the Close button or press (ESCAPE)"
    { TUT_BuildManagerClose,            "TUT_BuildManagerClose" },
    // "hold down the left mouse button and drag a selection box"
    { TUT_BandboxMothership,            "TUT_BandboxMothership" },
    // "click your middle mouse button or press the (F) key"
    { TUT_4_12_FocusResCollect,         "TUT_4_12_FocusResCollect" },
    // "click the middle mouse button again, or press the (F) key"
    { TUT_4_14_CameraFocusAgain,        "TUT_4_14_CameraFocusAgain" },
    // "hold down the left mouse button and drag a selection box"
    { TUT_4_16_SelectScouts,            "TUT_4_16_SelectScouts" },
    // "click the middle mouse button or press the (F) key"
    { TUT_4_17_SelectFocusScouts,       "TUT_4_17_SelectFocusScouts" },
    // "click the middle mouse button or press the (F) key again"
    { TUT_4_18_ScoutsCenteredFocusIn,   "TUT_4_18_ScoutsCenteredFocusIn" },
    // "its rightclick menu. Right click on the Resource Collector"
    { TUT_SelectResCollContextMenu,     "TUT_SelectResCollContextMenu" },
    // "rightclick on one of the Scouts to bring up its menu"
    { TUT_MoveContextMenu,              "TUT_MoveContextMenu" },
    // "bring up the Movement Disc by pressing the (M) key"
    { TUT_MoveHitM,                     "TUT_MoveHitM" },
    // "hold the (SHIFT) key and drag the mouse up or down"
    { TUT_MoveUp,                       "TUT_MoveUp" },
    // "drag the mouse to move the destination cursor"
    { TUT_6_14_MoveUpRelease,           "TUT_6_14_MoveUpRelease" },
    // "use the taskbar or press (SPACE)"
    { TUT_SMExit,                       "TUT_SMExit" },
    // "press (F) or click the middle mouse button"
    { TUT_SMFocus,                      "TUT_SMFocus" },
    // "right click on the scouts to bring up their menu"
    { TUT_FormationIntro,               "TUT_FormationIntro" },
    // "use the rightclick menu again"
    { TUT_FormationDeltaBroad,          "TUT_FormationDeltaBroad" },
    // "assigned using the (TAB) key. Press (TAB)"
    { TUT_FormationXClaw,               "TUT_FormationXClaw" },
    // "(TAB) will cycle ... Press (TAB) again"
    { TUT_FormationClawWall,            "TUT_FormationClawWall" },
    // "press (TAB) for Sphere formation"
    { TUT_FormationWallSphere,          "TUT_FormationWallSphere" },
    // "hold down (CTRL) and drag a selection box"
    { TUT_9_2_AttackingBandbox,         "TUT_9_2_AttackingBandbox" },
    // "Lesson 10: (ALT)-Focusing" (the controller has no ALT key)
    { TUT_10_ALT_Focusing,              "TUT_10_ALT_Focusing" },
    // "hold down the (ALT) key and leftclick on any ship"
    { TUT_10_1_AltFocus,                "TUT_10_1_AltFocus" },
    // "holding (ALT) and dragging a selection box"
    { TUT_10_2_AltFocusBandbox,         "TUT_10_2_AltFocusBandbox" },
    // "press (P) to unpause the action"
    { TUT_10_3_PracticeAndUnPause,      "TUT_10_3_PracticeAndUnPause" },
    // "first bring up the rightclick menu"
    { TUT_11_0_Docking,                 "TUT_11_0_Docking" },
    // "rightclick on the Scouts and bring up their menu"
    { TUT_12_1_CommandCancelContextMenu, "TUT_12_1_CommandCancelContextMenu" },
};

/*-----------------------------------------------------------------------------
    Name        : tutVoiceMuted
    Description : TRUE if a tutorial speech event is one of the muted
                    mouse/keyboard lines (logs it). Always on in the XR build;
                    elsewhere only with the debug environment variable
                    HW_XR_TUT_MUTE set (and not "0").
    Inputs      : event - speech event number from the mission script
    Outputs     :
    Return      : TRUE if the line must not be played
----------------------------------------------------------------------------*/
bool32 tutVoiceMuted(sdword event)
{
    udword i;

#ifndef HW_ENABLE_XR
    const char *e = getenv("HW_XR_TUT_MUTE");
    if (e == NULL || e[0] == 0 || strcmp(e, "0") == 0)
    {
        return FALSE;
    }
#endif
    if (!(event & SPEECH_TYPE_TUTORIAL))
    {
        return FALSE;
    }
    for (i = 0; i < sizeof(tutMutedVoice) / sizeof(tutMutedVoice[0]); i++)
    {
        if (tutMutedVoice[i].event == event)
        {
            dbgMessagef("tutorial voice muted: %s (%d)", tutMutedVoice[i].name,
                        event & SPEECH_EVENT_MASK);
            return TRUE;
        }
    }
    return FALSE;
}
