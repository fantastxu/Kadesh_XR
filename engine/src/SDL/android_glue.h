#ifndef ___ANDROID_GLUE_H
#define ___ANDROID_GLUE_H

#ifdef __ANDROID__
// The SDL surface size, fixed by HomeworldActivity (SURFACE_WIDTH/HEIGHT there). The game
// renders at exactly this resolution, whatever Homeworld.cfg says.
#define ANDROID_SURFACE_WIDTH  1280
#define ANDROID_SURFACE_HEIGHT 960

void androidPlatformInit(void);
void androidInputProbeStart(void);  // after SDL is initialized
#endif

#endif
