# Windows Build Guide

This file documents the local Windows/MSVC build path for `homeworld.exe`.
The current known-good path uses Visual Studio 2022, Meson, Ninja, SDL2 from
vcpkg, and WinFlexBison wrappers.
An optional MSYS2/MinGW path is also documented for checking GCC diagnostics on
Windows.

## Requirements

- Visual Studio 2022 with the C++ toolchain.
- Python with Meson installed.
- Ninja. The Visual Studio bundled Ninja works.
- Git.
- vcpkg with `sdl2:x64-windows` installed.
- WinFlexBison-compatible `flex` and `bison` commands.

For the optional GCC/MinGW build, use MSYS2 with the MINGW64 toolchain instead
of the Visual Studio and vcpkg requirements.

## Install Meson

Install Meson with pip:

```powershell
py -m pip install --user meson
```

A `--user` install usually places `meson.exe` under a versioned directory like:

```text
%APPDATA%\Python\Python314\Scripts\meson.exe
```

Adjust `Python314` in the commands below if your Python version is different.
Verify the path with:

```powershell
Get-ChildItem "$env:APPDATA\Python" -Recurse -Filter meson.exe
```

## Install vcpkg And SDL2

The commands below install vcpkg inside the repository under `.tools\vcpkg`.

```powershell
git clone https://github.com/microsoft/vcpkg .tools\vcpkg
.tools\vcpkg\bootstrap-vcpkg.bat
.tools\vcpkg\vcpkg.exe install sdl2:x64-windows
```

## Install Flex And Bison

Install WinFlexBison:

```powershell
winget install --id WinFlexBison.win_flex_bison -e --accept-package-agreements --accept-source-agreements
```

If Meson cannot find `flex` and `bison`, add wrappers under `.tools\bin`.
WinFlexBison installs `win_flex.exe` and `win_bison.exe`; the wrappers expose the
command names expected by Meson:

```batch
:: .tools\bin\flex.cmd
@echo off
"%LOCALAPPDATA%\Microsoft\WinGet\Packages\WinFlexBison.win_flex_bison_Microsoft.Winget.Source_8wekyb3d8bbwe\win_flex.exe" %*
```

```batch
:: .tools\bin\bison.cmd
@echo off
"%LOCALAPPDATA%\Microsoft\WinGet\Packages\WinFlexBison.win_flex_bison_Microsoft.Winget.Source_8wekyb3d8bbwe\win_bison.exe" %*
```

## Configure Debug Build

Run from the repository root. Replace `<cmake-bin>` with the CMake directory
downloaded by vcpkg, for example
`.tools\vcpkg\downloads\tools\cmake-4.3.3-windows\cmake-4.3.3-windows-x86_64\bin`.
The command intentionally uses `cmd.exe /V:ON` and `!PATH!`; `%PATH%` would
expand before `vcvars64.bat` updates the Visual Studio environment.

```powershell
cmd.exe /V:ON /c 'call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" && set "PATH=%APPDATA%\Python\Python314\Scripts;%CD%\.tools\bin;<cmake-bin>;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;!PATH!" && set "CMAKE_PREFIX_PATH=%CD%\.tools\vcpkg\installed\x64-windows" && meson.exe setup build-vcpkg -Dmovies=false -Db_sanitize=none'
```

Expected dependency results include:

```text
Run-time dependency sdl2 found: YES
Run-time dependency gl found: YES
Program flex found: YES
Program bison found: YES
```

## Build Debug Executable

```powershell
cmd.exe /V:ON /c 'call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" && set "PATH=%APPDATA%\Python\Python314\Scripts;%CD%\.tools\bin;<cmake-bin>;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;!PATH!" && set "CMAKE_PREFIX_PATH=%CD%\.tools\vcpkg\installed\x64-windows" && meson.exe compile -C build-vcpkg'
```

The successful debug build writes:

```text
build-vcpkg\homeworld.exe
build-vcpkg\homeworld.pdb
```

Debug builds enable `HW_BUILD_FOR_DEBUGGING` by default. Debug and release
artifacts use the same filename but live in separate build directories.

## Configure Release Build

Use a separate build directory for release builds:

```powershell
cmd.exe /V:ON /c 'call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" && set "PATH=%APPDATA%\Python\Python314\Scripts;%CD%\.tools\bin;<cmake-bin>;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;!PATH!" && set "CMAKE_PREFIX_PATH=%CD%\.tools\vcpkg\installed\x64-windows" && meson.exe setup build-vcpkg-release --buildtype=release -Ddebug_asserts=false -Dmovies=false -Db_sanitize=none'
```

Then build it:

```powershell
cmd.exe /V:ON /c 'call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" && set "PATH=%APPDATA%\Python\Python314\Scripts;%CD%\.tools\bin;<cmake-bin>;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;!PATH!" && set "CMAKE_PREFIX_PATH=%CD%\.tools\vcpkg\installed\x64-windows" && meson.exe compile -C build-vcpkg-release'
```

## Using the bundled build script

A convenience helper script `build-msvc.cmd` is included in the repository root to configure and build using Visual Studio + vcpkg. It performs the following:

- If `.tools\vcpkg` is missing, clones and bootstraps vcpkg, then installs
  `sdl2:x64-windows`. If vcpkg already exists, the script assumes SDL2 is
  already installed.
- Creates `.tools\bin\flex.cmd` and `.tools\bin\bison.cmd` wrappers when
  WinFlexBison is installed as `win_flex.exe` and `win_bison.exe`.
- Runs `vcvars64.bat`, adds the vcpkg-downloaded CMake to `PATH`, and sets
  `CMAKE_PREFIX_PATH` to the vcpkg install tree so Meson finds SDL2.
- Invokes `meson setup` and `meson compile` for the selected builddir.
- When run with the `release` argument, it additionally creates `%BUILD_DIR%.zip` containing `homeworld.exe` and the corresponding `SDL2.dll` from vcpkg.

Usage (from repository root):

```
build-msvc.cmd          # debug build (build-vcpkg)
build-msvc.cmd release  # release build + produce build-vcpkg-release.zip
```

The script is intended to match the commands documented above while simplifying one-line invocation for local development.

Then continue with the instructions below.

## Optional GCC/MinGW Build With MSYS2

This build is useful for checking GCC diagnostics from Windows. It is not a
full substitute for a Linux build, but it catches many GCC warnings such as
incompatible pointer types.

Install MSYS2:

```powershell
winget install --id MSYS2.MSYS2 -e --accept-package-agreements --accept-source-agreements
```

Update MSYS2 and install the MINGW64 packages:

```powershell
Windows\build-mingw.cmd deps
```

Then configure and build from the repository root:

```batch
Windows\build-mingw.cmd          # debug build (build-mingw)
Windows\build-mingw.cmd release  # release build (build-mingw-release)
```

The default MinGW debug build writes:

```text
build-mingw\homeworld.exe
```

The release build writes `build-mingw-release\homeworld.exe`.

The helper script uses `C:\msys64` by default. If MSYS2 is installed elsewhere,
set `MSYS2_ROOT` before running it:

```powershell
$env:MSYS2_ROOT="D:\msys64"
.\Windows\build-mingw.cmd
```

For reference, the equivalent manual commands inside an MSYS2 MinGW x64 shell
are:

```bash
meson setup build-mingw -Dmovies=false -Db_sanitize=none
meson compile -C build-mingw
```

If you run the manual commands through PowerShell instead of the MSYS2 MinGW x64
shell, make sure `/mingw64/bin` appears before `/usr/bin` in the MSYS2 command
environment:

```powershell
C:\msys64\usr\bin\bash.exe -lc "export PATH=/mingw64/bin:/usr/bin:`$PATH; cd /c/path/to/gardens-of-kadesh && meson setup build-mingw -Dmovies=false -Db_sanitize=none"
C:\msys64\usr\bin\bash.exe -lc "export PATH=/mingw64/bin:/usr/bin:`$PATH; cd /c/path/to/gardens-of-kadesh && meson compile -C build-mingw"
```

## Run With Homeworld Remastered Data

At runtime the game looks for data through `HW_Data`; if that environment
variable is not set, it uses the current working directory. For a Homeworld
Remastered installation, classic Homeworld 1 data is usually laid out like this:

```text
Homeworld Remastered\
  Homeworld1Classic\
    Data\
      Homeworld.big
      HW_Comp.vce
      HW_Music.wxd
```

For the MSVC debug build, copy the executable and debug SDL2 DLL into that
`Data` directory:

```powershell
copy build-vcpkg\homeworld.exe "C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data\"
copy .tools\vcpkg\installed\x64-windows\debug\bin\SDL2d.dll "C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data\"
```

For release builds, copy the release executable and release SDL2 DLL instead:

```powershell
copy build-vcpkg-release\homeworld.exe "C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data\"
copy .tools\vcpkg\installed\x64-windows\bin\SDL2.dll "C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data\"
```

Then run from the `Data` directory:

```powershell
cd "C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data"
.\homeworld.exe
```

Alternatively, leave the executable in the build directory and point `HW_Data`
at the data directory.

Debug:

```powershell
$env:HW_Data="C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data"
$env:PATH="$PWD\.tools\vcpkg\installed\x64-windows\debug\bin;$env:PATH"
.\build-vcpkg\homeworld.exe
```

Release:

```powershell
$env:HW_Data="C:\Path\To\Homeworld Remastered\Homeworld1Classic\Data"
$env:PATH="$PWD\.tools\vcpkg\installed\x64-windows\bin;$env:PATH"
.\build-vcpkg-release\homeworld.exe
```

Do not mix SDL2 DLL types: debug executables expect `SDL2d.dll`; release
executables expect `SDL2.dll`.

## Troubleshooting

- If `meson.exe` is not recognized, add the user Python scripts directory to the
  command `PATH`, for example `%APPDATA%\Python\Python314\Scripts`.
- If Meson cannot find `flex` or `bison`, verify `.tools\bin\flex.cmd` and
  `.tools\bin\bison.cmd`, then rerun the configure or compile command.
- If `cl` is not found, run through `vcvars64.bat` as shown above; do not run
  bare `ninja` from a plain PowerShell session.
- If vcpkg downloads a newer CMake tool, adjust the
  `.tools\vcpkg\downloads\tools\cmake-...\bin` path to the directory that
  contains `cmake.exe`.
- Meson can print `Unknown generator expression` warnings while reading vcpkg's
  SDL2 CMake metadata. They are not a blocker if SDL2 is found and linking
  succeeds.
- If the MSYS2 build cannot find SDL2, verify that
  `mingw-w64-x86_64-SDL2` is installed and that the build runs from an MSYS2
  MinGW x64 shell, not the plain MSYS shell.
- If the MSYS2 build uses the wrong compiler, verify that `/mingw64/bin`
  appears before `/usr/bin` in `PATH`.

## MSVC Portability Notes

The project uses old GNU C idioms in several asset-conversion paths. MSVC can
warn or fail on those conversions, especially where serialized 32-bit offsets
are stored in pointer-typed fields. Prefer a focused loader refactor over adding
casts throughout the old conversion code.

```c
/* GNU C accepts this as an extension; MSVC may reject it. */
ptr = ptr + size;

/* If a local fix is unavoidable, keep byte-pointer arithmetic explicit. */
ptr = (ubyte *)ptr + size;
```

The same applies when reading from serialized asset buffers:

```c
memcpy(dst, (ubyte *)base + offset, size);
```

Useful diagnostics:

- `error C2036: 'void *': unknown size` means the source still contains GNU C
  pointer arithmetic. Prefer refactoring the loader; use explicit byte-pointer
  arithmetic only for narrow local fixes.
- `unresolved external symbol main` can happen if SDL rewrites `main` to
  `SDL_main` without the SDL2main entry-point library. This project keeps
  `src/SDL/main.c` in the SDL static library and defines `SDL_MAIN_HANDLED`
  locally before including `SDL.h`, so the object exports the regular `main`
  symbol and the linker extracts it from the library.
- KAS script generation should use `cl /EP /TC`; `/E` emits line markers that can
  break the `kas2c` lexer.
- If Meson warns that `gnu11` is not supported by MSVC, verify whether the code
  can be built with a Windows GCC/Clang toolchain before changing the global C
  standard for every platform.
- WinFlexBison-generated files should not include `unistd.h` on MSVC. Use
  `%option nounistd` for flex output and guard direct `unistd.h` includes.
- The codebase still contains many suppressed MSVC warnings. Pointer truncation
  warnings such as `C4311` and `C4312` are the most important follow-up risk for
  a real 64-bit runtime; they are not just cosmetic.
