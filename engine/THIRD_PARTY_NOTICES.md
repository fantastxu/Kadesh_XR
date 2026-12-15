# Third-Party Libraries

This project makes use of the following third-party libraries

## SDL2 

The Simple DirectMedia Layer (SDL) library is licensed under the zlib license
(SDL 2.0 and later; SDL 1.2 was LGPL).
It is a key component of this project and the foundation for cross-platform compatibility.
The source code to SDL is available at

- http://www.libsdl.org/

## FFmpeg

FFmpeg libraries provide Bink movie demuxing/decoding, timing, and video pixel
conversion. FFmpeg is generally available under LGPL 2.1 or later, but the
effective license depends on build options and external libraries.

- Project: https://ffmpeg.org/
- Source: https://github.com/FFmpeg/FFmpeg
- License overview: https://github.com/FFmpeg/FFmpeg/blob/master/LICENSE.md

## stb headers

`src/ThirdParty/stb` contains single-header libraries from the stb project.
Their dual MIT/public-domain notices are embedded in the source headers.

- https://github.com/nothings/stb

## NanoSVG

`src/ThirdParty/nanosvg` contains `nanosvg.h` and `nanosvgrast.h` (SVG parser and
rasterizer, used for the Quest build's controller glyphs), unmodified from
commit `239e102e` of the upstream repository. zlib licence, see
`src/ThirdParty/nanosvg/LICENSE.txt`.

- https://github.com/memononen/nanosvg
