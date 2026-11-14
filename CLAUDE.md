# Homeworld XR

Feasibility research: port Homeworld 1 (1999 RTS, Relic source release) to XR. Target is **Meta Quest 3** (standalone Android/OpenXR). Apple Vision Pro is deferred — it would need a full Metal renderer rewrite.

Dev machine: MacBook Pro M3. Quest Link is Windows-only, so every on-device test means rebuilding the APK and sideloading with adb.

## Dev log (required)

Daily log lives in `Docs/devlog/YYYY-MM-DD.md`, written in Chinese.
- At session start, read the most recent one or two entries to pick up where we left off.
- Whenever meaningful work is done (code change, build result, decision, finding), append it to today's file; create the file if it doesn't exist. Sections: `## Done` / `## Conclusions / decisions` / `## Issues found` / `## Next steps`. Don't wait for the user to ask.
- Record facts, not chat transcripts: commit hashes, file paths, versions, error causes, and why decisions were made.
- When a phase or milestone in `Docs/implementation-plan.md` completes, also update the plan's status.

## Layout

- `TenhauserGate/` — **base we build on.** Continuation of Gardens of Kadesh (README still says GoK). Meson build, SDL2, supports linux/darwin/windows/emscripten. Upstream: gitlab.com/homeworldsdl/TenhauserGate. Our work lives on branch `android-port`; never push upstream.
- `Hiigara/` — reference only, do not modify. Autotools build, REULA license, author is mid-rewrite.
- `Docs/implementation-plan.md` — phased plan (Chinese), milestones M0–M6, risks, open decisions. Keep it updated as phases complete.
- `android-deps/` — outside any repo: SDL2 2.30.9 source + NDK build (`build-sdl2/`), install sysroot (`sysroot/`), `local-paths.ini`, and the Gradle APK project (`apk/`, based on SDL's `android-project` template).

Both repos were cloned with `--depth 1`.

## Licensing

Homeworld source is under Relic's REULA (not GPL/open source). TenhauserGate is MIT on top of REULA. Game data (`Homeworld.big` etc.) is not in either repo and must come from a legally owned copy — never download it.

## Renderer facts

- Legacy immediate-mode, fixed-function OpenGL (`glBegin/glEnd`, `glVertexPointer`, GL lighting/matrix stack). No shaders anywhere.
- `src/SDL/glinc.h` has an `HW_ENABLE_GLES` shim that turns immediate mode into GLES **1.x** client arrays. Shim state is per translation unit (static) and buffers are fixed at 16K floats.
- GLES 1.1 is fine for a flat Android app. OpenXR on Quest (`XR_KHR_opengl_es_enable`) requires ES 3.x, so stereo VR needs the fixed-function path replaced (custom shader layer or gl4es).
- macOS: desktop GL (4.1, legacy profile works) is the fast iteration target for game logic. For testing GLES paths on the Mac, use ANGLE.

## Android build (flat, non-VR)

Toolchain: NDK 27.0.11902837 at `~/Library/Android/sdk/ndk/27.0.11902837`, API 32, arm64-v8a. meson/ninja/cmake from Homebrew. JDK 17 = Android Studio's bundled JBR.

```sh
# configure (from TenhauserGate/); local-paths.ini must come first — it defines `ndk` and `deps`
meson setup build-android \
  --cross-file ../android-deps/local-paths.ini \
  --cross-file android/aarch64-android32.meson-cross-build-definition.txt \
  -Dmovies=false
ninja -C build-android

# package: copy libmain.so into the APK project, then build
cp build-android/libmain.so ../android-deps/apk/app/libs/arm64-v8a/
cd ../android-deps/apk && JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home" ./gradlew assembleDebug
# output: app/build/outputs/apk/debug/app-debug.apk

adb install -r app/build/outputs/apk/debug/app-debug.apk && adb logcat -s SDL
```

The game logs with `printf`, which doesn't reach logcat on Android. Route it through `__android_log_print` before debugging on device.

The Android meson branch builds `libmain.so` (SDL's Java activity loads it), links GLESv1_CM/EGL/log, and defines `HW_ENABLE_GLES`. `tools/kas2c` is a host-side code generator and builds against the Mac's SDL2.

## Status

- Done: full link plus debug APK (commit `e8a474c` on `android-port`).
- Not yet: running it on the Quest, game-data path lookup on Android, mapping Quest controllers to mouse/keyboard, runtime validation of the GLES shim.
- Later: GLES3 renderer, then OpenXR stereo, then RTS interaction design for VR.
