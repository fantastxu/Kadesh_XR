#ifndef ___ANDROID_GLUE_H
#define ___ANDROID_GLUE_H

#ifdef __ANDROID__
void androidPlatformInit(void);
void androidInputProbeStart(void);  // after SDL is initialized
#endif

#endif
