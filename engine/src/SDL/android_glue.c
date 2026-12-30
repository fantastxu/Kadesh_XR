/*=============================================================================
    ANDROID_GLUE.C: Android-only process setup, run first thing in main().

    - stdout/stderr go nowhere on Android, so pipe them into logcat (tag "Homeworld").
    - The engine finds its data via $HW_Data (else the cwd) and keeps settings in
      $HOME/.homeworld. Point both at the app's external files dir, which adb can
      write to: /sdcard/Android/data/<package>/files.
=============================================================================*/

#ifdef __ANDROID__

#include "android_glue.h"

#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#define LOG_TAG "Homeworld"

static int logPipe[2];

static void *logThread(void *arg)
{
    char buf[1024];
    size_t len = 0;
    ssize_t n;

    (void)arg;
    while ((n = read(logPipe[0], buf + len, sizeof(buf) - 1 - len)) > 0)
    {
        len += (size_t)n;
        buf[len] = '\0';

        // Emit each complete line; flush a full buffer even without a newline.
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n')) != NULL)
        {
            *nl = '\0';
            __android_log_write(ANDROID_LOG_INFO, LOG_TAG, start);
            start = nl + 1;
        }
        len = strlen(start);
        if (len == sizeof(buf) - 1)
        {
            __android_log_write(ANDROID_LOG_INFO, LOG_TAG, start);
            len = 0;
        }
        else
        {
            memmove(buf, start, len + 1);
        }
    }
    return NULL;
}

static void redirectStdioToLogcat(void)
{
    pthread_t thread;

    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    if (pipe(logPipe) != 0)
    {
        __android_log_write(ANDROID_LOG_ERROR, LOG_TAG, "pipe() failed; game output will not reach logcat");
        return;
    }
    dup2(logPipe[1], STDOUT_FILENO);
    dup2(logPipe[1], STDERR_FILENO);

    if (pthread_create(&thread, NULL, logThread, NULL) == 0)
    {
        pthread_detach(thread);
    }
}

static void setupPaths(void)
{
    const char *dir = SDL_AndroidGetExternalStoragePath();
    char path[1024];
    struct stat st;

    if (dir == NULL)
    {
        __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "no external storage (%s), using internal", SDL_GetError());
        dir = SDL_AndroidGetInternalStoragePath();
    }
    if (dir == NULL)
    {
        __android_log_write(ANDROID_LOG_ERROR, LOG_TAG, "no storage path at all");
        return;
    }

    setenv("HW_Data", dir, 0);  // keep an explicit override if one was set
    setenv("HOME", dir, 1);     // settings and saves go to <dir>/.homeworld
    {   // debug switches as system properties (adb shell setprop ...), read at launch
        char value[PROP_VALUE_MAX];
        if (__system_property_get("debug.hw.rltint", value) > 0)
        {
            setenv("HW_RL_TINT", value, 1);     // render layer: tint what it draws (rlmesh.c)
        }
        if (__system_property_get("debug.hw.rlstage", value) > 0)
        {
            setenv("HW_RL_STAGE", value, 1);    // render layer: how far the mesh path goes (rlmesh.c)
        }
        if (__system_property_get("debug.hw.rlnative", value) > 0)
        {
            setenv("HW_RL_NATIVE", value, 1);   // render layer: 0 = stage B path (through gl4es)
        }
        if (__system_property_get("debug.hw.rlbatch", value) > 0)
        {
            setenv("HW_RL_BATCH", value, 1);    // render layer: 0 = don't batch ships (rlmesh.c)
        }
        if (__system_property_get("debug.hw.rlpart", value) > 0)
        {
            setenv("HW_RL_PART", value, 1);     // render layer: 0 = particles the old way (rlpart.c)
        }
        if (__system_property_get("debug.hw.rlprim", value) > 0)
        {
            setenv("HW_RL_PRIM", value, 1);     // render layer: 0 = 3D primitives the old way (prim3d.c)
        }
        if (__system_property_get("debug.hw.rlneb", value) > 0)
        {
            setenv("HW_RL_NEB", value, 1);      // render layer: 0 = nebulae, dust clouds, hyperspace the old way
        }
        if (__system_property_get("debug.hw.rl2d", value) > 0)
        {
            setenv("HW_RL_2D", value, 1);       // render layer: 0 = 2D primitives, text, cursor the old way
        }
        if (__system_property_get("debug.hw.rlui", value) > 0)
        {
            setenv("HW_RL_UI", value, 1);       // render layer: 0 = front-end bitmaps, loading screen the old way
        }
        if (__system_property_get("debug.hw.rlnis", value) > 0)
        {
            setenv("HW_RL_NIS", value, 1);      // render layer: 0 = immediate-mode leftovers (fades, static, ...) the old way
        }
        if (__system_property_get("debug.hw.rlbg", value) > 0)
        {
            setenv("HW_RL_BG", value, 1);       // render layer: 0 = background the old way (rlbg.c)
        }
        if (__system_property_get("debug.hw.fedump", value) > 0)
        {
            setenv("HW_FE_DUMP", value, 1);     // log every loaded front-end screen and atom (xrfepatch.c)
        }
        if (__system_property_get("debug.hw.autostart", value) > 0)
        {
            setenv("HW_AUTOSTART", value, 1);   // start the campaign at once (utility.c)
        }
    }
    if (chdir(dir) != 0)
    {
        __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "chdir(%s) failed", dir);
    }

    snprintf(path, sizeof(path), "%s/.homeworld", dir);
    mkdir(path, 0755);

    snprintf(path, sizeof(path), "%s/Homeworld.big", getenv("HW_Data"));
    if (stat(path, &st) == 0)
    {
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "data dir: %s (Homeworld.big %lld bytes)",
                            getenv("HW_Data"), (long long)st.st_size);
    }
    else
    {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "Homeworld.big not found in %s. Push the game data with: adb push Homeworld.big HW_Comp.vce HW_Music.wxd %s/",
                            getenv("HW_Data"), getenv("HW_Data"));
    }
}

void androidPlatformInit(void)
{
    redirectStdioToLogcat();
    setupPaths();
}

/*-----------------------------------------------------------------------------
    Questions to HomeworldActivity, see android_glue.h: a method without arguments
    that returns 1, 0 or -1 (not known). If the call fails the result is -1, so
    e.g. nothing waits for a permission that may never come.
-----------------------------------------------------------------------------*/
static int askActivity(const char *method)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject activity;
    jclass cls;
    jmethodID mid;
    int result = -1;

    if (env == NULL)
    {
        return -1;
    }
    activity = (jobject)SDL_AndroidGetActivity();   // a new local reference
    if (activity == NULL)
    {
        return -1;
    }
    cls = (*env)->GetObjectClass(env, activity);
    mid = (*env)->GetMethodID(env, cls, method, "()I");
    if (mid != NULL)
    {
        result = (*env)->CallIntMethod(env, activity, mid);
    }
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionDescribe(env);     // to logcat
        (*env)->ExceptionClear(env);
        result = -1;
    }
    // The SDL thread never returns to Java, so local references must be freed here.
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
    return result;
}

int androidHandPermission(void)
{
    return askActivity("handPermission");
}

int androidControllerHardware(void)
{
    return askActivity("controllerHardware");
}

/*-----------------------------------------------------------------------------
    Input probe: log every input event SDL delivers (tag "HWInput"), to find out
    which Quest controller / hand inputs reach a 2D panel app and in what form.
    The Java side (HomeworldActivity) logs the raw Android events before SDL.
-----------------------------------------------------------------------------*/
#define INPUT_TAG "HWInput"

static Uint32 lastMotionLog = 0;

static void openGameDevice(int index)
{
    if (SDL_IsGameController(index))
    {
        SDL_GameController *c = SDL_GameControllerOpen(index);
        __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "open controller %d '%s' -> %p (%s)",
                            index, SDL_GameControllerNameForIndex(index), (void *)c, c ? "ok" : SDL_GetError());
    }
    else
    {
        SDL_Joystick *j = SDL_JoystickOpen(index);
        __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "open joystick %d '%s' axes=%d buttons=%d hats=%d",
                            index, SDL_JoystickNameForIndex(index),
                            j ? SDL_JoystickNumAxes(j) : -1, j ? SDL_JoystickNumButtons(j) : -1,
                            j ? SDL_JoystickNumHats(j) : -1);
    }
}

static int inputProbeWatch(void *userdata, SDL_Event *e)
{
    (void)userdata;
    switch (e->type)
    {
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL key %s scancode=%d (%s) sym=0x%x repeat=%d",
                                e->type == SDL_KEYDOWN ? "down" : "up", e->key.keysym.scancode,
                                SDL_GetScancodeName(e->key.keysym.scancode), e->key.keysym.sym, e->key.repeat);
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL mouse %s button=%d clicks=%d at %d,%d which=%u",
                                e->type == SDL_MOUSEBUTTONDOWN ? "down" : "up", e->button.button,
                                e->button.clicks, e->button.x, e->button.y, e->button.which);
            break;
        case SDL_MOUSEMOTION:
            // Throttled: one line per 250 ms, or every event while a button is held.
            if (e->motion.state || SDL_GetTicks() - lastMotionLog > 250)
            {
                lastMotionLog = SDL_GetTicks();
                __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL motion %d,%d rel %d,%d state=0x%x which=%u",
                                    e->motion.x, e->motion.y, e->motion.xrel, e->motion.yrel,
                                    e->motion.state, e->motion.which);
            }
            break;
        case SDL_MOUSEWHEEL:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL wheel x=%d y=%d which=%u",
                                e->wheel.x, e->wheel.y, e->wheel.which);
            break;
        case SDL_FINGERDOWN:
        case SDL_FINGERUP:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL finger %s id=%lld %.3f,%.3f",
                                e->type == SDL_FINGERDOWN ? "down" : "up", (long long)e->tfinger.fingerId,
                                e->tfinger.x, e->tfinger.y);
            break;
        case SDL_JOYAXISMOTION:
            if (e->jaxis.value > 8000 || e->jaxis.value < -8000)
            {
                __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL joy %d axis %d = %d",
                                    e->jaxis.which, e->jaxis.axis, e->jaxis.value);
            }
            break;
        case SDL_JOYBUTTONDOWN:
        case SDL_JOYBUTTONUP:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL joy %d button %d %s",
                                e->jbutton.which, e->jbutton.button, e->type == SDL_JOYBUTTONDOWN ? "down" : "up");
            break;
        case SDL_JOYHATMOTION:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL joy %d hat %d = %d",
                                e->jhat.which, e->jhat.hat, e->jhat.value);
            break;
        case SDL_JOYDEVICEADDED:
            openGameDevice(e->jdevice.which);
            break;
        case SDL_JOYDEVICEREMOVED:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL joystick removed %d", e->jdevice.which);
            break;
        case SDL_CONTROLLERAXISMOTION:
            if (e->caxis.value > 8000 || e->caxis.value < -8000)
            {
                __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL controller %d axis %s = %d", e->caxis.which,
                                    SDL_GameControllerGetStringForAxis(e->caxis.axis), e->caxis.value);
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "SDL controller %d button %s %s", e->cbutton.which,
                                SDL_GameControllerGetStringForButton(e->cbutton.button),
                                e->type == SDL_CONTROLLERBUTTONDOWN ? "down" : "up");
            break;
        default:
            break;
    }
    return 0;
}

void androidInputProbeStart(void)
{
    int i;

    if (SDL_InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0)
    {
        __android_log_print(ANDROID_LOG_WARN, INPUT_TAG, "joystick/controller init failed: %s", SDL_GetError());
    }
    __android_log_print(ANDROID_LOG_INFO, INPUT_TAG, "%d joystick device(s) at startup", SDL_NumJoysticks());
    for (i = 0; i < SDL_NumJoysticks(); i++)
    {
        openGameDevice(i);
    }
    SDL_AddEventWatch(inputProbeWatch, NULL);
}

#endif
