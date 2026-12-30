#ifndef ___ANDROID_GLUE_H
#define ___ANDROID_GLUE_H

#ifdef __ANDROID__
// The SDL surface size, fixed by HomeworldActivity (SURFACE_WIDTH/HEIGHT there). The game
// renders at exactly this resolution, whatever Homeworld.cfg says.
#define ANDROID_SURFACE_WIDTH  1280
#define ANDROID_SURFACE_HEIGHT 960

void androidPlatformInit(void);
void androidInputProbeStart(void);  // after SDL is initialized

// Android XR's run-time permission for hand joints (android.permission.HAND_TRACKING), which
// HomeworldActivity asks for at launch. 1 granted, 0 not granted, -1 this device doesn't use
// that permission (Quest). Cheap enough to poll about once a second; call it from the SDL thread.
int androidHandPermission(void);
// Tracked controllers among the device's inputs: 1 yes, 0 no, -1 it doesn't say (Quest).
int androidControllerHardware(void);
#endif

#endif
