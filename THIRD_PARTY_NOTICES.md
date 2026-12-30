# Third-party notices

The Kadesh XR APK for Meta Quest bundles or statically links the components below.
Full licence texts are in [`LICENSES/`](LICENSES/) unless noted otherwise.
The engine's own list (desktop builds: SDL2, FFmpeg, stb, NanoSVG) is in
[`engine/THIRD_PARTY_NOTICES.md`](engine/THIRD_PARTY_NOTICES.md).

The game itself (Relic's Homeworld source code and the changes made to it) is not a
third-party component: see [`README.md`](README.md#licensing), [`engine/COPYING`](engine/COPYING)
and [`engine/COPYING.REULA`](engine/COPYING.REULA). No game data is included.

| Component | Version | Where in the APK | Licence | Text |
|---|---|---|---|---|
| [SDL2](https://www.libsdl.org/) (C library and its Java glue in `org.libsdl.app`) | 2.30.9 | `libSDL2.so`, `classes*.dex` | zlib | [`LICENSES/SDL2.txt`](LICENSES/SDL2.txt) |
| [gl4es](https://github.com/ptitSeb/gl4es) | master `34cd5a0b` plus our patch [`scripts/patches/gl4es-xr-stereo.patch`](scripts/patches/gl4es-xr-stereo.patch) (modified) | statically linked into `libmain.so` | MIT | [`LICENSES/gl4es.txt`](LICENSES/gl4es.txt) |
| [OpenXR loader for Android](https://github.com/KhronosGroup/OpenXR-SDK) (`org.khronos.openxr:openxr_loader_for_android`) and the OpenXR headers | 1.1.63 | `libopenxr_loader.so`, `classes*.dex`; headers compiled into `libmain.so` | Apache-2.0 | [`LICENSES/Apache-2.0.txt`](LICENSES/Apache-2.0.txt) |
| ↳ [JsonCpp](https://github.com/open-source-parsers/jsoncpp), built into the OpenXR loader | as shipped in 1.1.63 | `libopenxr_loader.so` | Public domain or MIT | [`LICENSES/jsoncpp.txt`](LICENSES/jsoncpp.txt) |
| ↳ [jnipp](https://github.com/mitchdowd/jnipp), built into the OpenXR loader | as shipped in 1.1.63 | `libopenxr_loader.so` | MIT | [`LICENSES/jnipp.txt`](LICENSES/jnipp.txt) |
| ↳ android-jni-wrappers (Collabora), built into the OpenXR loader | as shipped in 1.1.63 | `libopenxr_loader.so` | BSL-1.0 | [`LICENSES/BSL-1.0.txt`](LICENSES/BSL-1.0.txt) |
| LLVM libc++ (Android NDK r27, 27.0.11902837) | NDK 27.0.11902837 | `libc++_shared.so` | Apache-2.0 with LLVM Exceptions | [`LICENSES/Apache-2.0.txt`](LICENSES/Apache-2.0.txt) + [`LICENSES/LLVM-exception.txt`](LICENSES/LLVM-exception.txt) |
| [NanoSVG](https://github.com/memononen/nanosvg) (`nanosvg.h`, `nanosvgrast.h`) | commit `239e102e`, unmodified | compiled into `libmain.so` | zlib | [`LICENSES/nanosvg.txt`](LICENSES/nanosvg.txt) (also `engine/src/ThirdParty/nanosvg/LICENSE.txt`) |
| [stb_image, stb_image_write](https://github.com/nothings/stb) | v2.29 / v1.16 | compiled into `libmain.so` | Public domain or MIT (text at the end of each header in `engine/src/ThirdParty/stb/`) | in the headers |

The pictures of hands in the tutorial (`engine/src/SDL/handpics/`, compiled into `libmain.so`)
are not from a third-party library or picture collection: the hands were generated for this
project with OpenAI's image generation through the Codex CLI, the arrows and rings drawn by our
own script.

Not in release APKs: the Meta XR Operator API layer (Meta SDK licence) is bundled only into
local debug builds made with `scripts/build-android.sh --xr-operator`, for automated testing.
`scripts/build-android.sh --release` refuses that option.

Build tools (Android Gradle Plugin, NDK compilers, meson, ninja) are used to build the APK
but are not part of it.
