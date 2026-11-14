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
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

#endif
