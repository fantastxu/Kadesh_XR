@echo off
setlocal EnableDelayedExpansion

:: Usage:
::   Windows\build-mingw.cmd          debug build (build-mingw)
::   Windows\build-mingw.cmd release  release build (build-mingw-release)
::   Windows\build-mingw.cmd deps     install required MSYS2/MINGW64 packages

for %%I in ("%~dp0..") do set "REPO_ROOT=%%~fI"

if not defined MSYS2_ROOT set "MSYS2_ROOT=C:\msys64"
set "BASH=%MSYS2_ROOT%\usr\bin\bash.exe"

if not exist "%BASH%" (
  echo MSYS2 not found at %MSYS2_ROOT%.
  echo Install it with:
  echo winget install --id MSYS2.MSYS2 -e --accept-package-agreements --accept-source-agreements
  exit /b 1
)

if /I "%~1"=="deps" (
  "%BASH%" -lc "pacman -Syu --noconfirm"
  if errorlevel 1 exit /b %ERRORLEVEL%
  "%BASH%" -lc "pacman -S --needed --noconfirm mingw-w64-x86_64-gcc mingw-w64-x86_64-meson mingw-w64-x86_64-ninja mingw-w64-x86_64-SDL2 mingw-w64-x86_64-pkgconf flex bison"
  exit /b %ERRORLEVEL%
)

if /I "%~1"=="release" (
  set "BUILD_DIR=build-mingw-release"
  set "SETUP_ARGS=--buildtype=release -Ddebug_asserts=false -Dmovies=false -Db_sanitize=none"
) else if "%~1"=="" (
  set "BUILD_DIR=build-mingw"
  set "SETUP_ARGS=-Dmovies=false -Db_sanitize=none"
) else (
  echo Usage:
  echo   Windows\build-mingw.cmd
  echo   Windows\build-mingw.cmd release
  echo   Windows\build-mingw.cmd deps
  exit /b 1
)

set "MSYSTEM=MINGW64"
set "CHERE_INVOKING=1"
set "MSYS2_ARG_CONV_EXCL=*"

for /f "delims=" %%R in ('""%BASH%" -lc "cygpath -u '%REPO_ROOT%'" "') do set "REPO_UNIX=%%R"
if not defined REPO_UNIX (
  echo Failed to convert repository path for MSYS2.
  exit /b 1
)

echo Checking MSYS2/MINGW64 build tools...
"%BASH%" -lc "export PATH=/mingw64/bin:/usr/bin:$PATH; command -v gcc >/dev/null && command -v meson >/dev/null && command -v ninja >/dev/null && command -v pkg-config >/dev/null && pkg-config --exists sdl2 && command -v flex >/dev/null && command -v bison >/dev/null"
if errorlevel 1 (
  echo Required MSYS2/MINGW64 packages are missing.
  echo Install them with:
  echo Windows\build-mingw.cmd deps
  exit /b 1
)

echo Configuring Meson and building in %BUILD_DIR%...

if exist "%REPO_ROOT%\%BUILD_DIR%\meson-info" (
  "%BASH%" -lc "export PATH=/mingw64/bin:/usr/bin:$PATH; cd '%REPO_UNIX%' && meson setup --reconfigure %BUILD_DIR% %SETUP_ARGS%"
) else if exist "%REPO_ROOT%\%BUILD_DIR%" (
  "%BASH%" -lc "export PATH=/mingw64/bin:/usr/bin:$PATH; cd '%REPO_UNIX%' && meson setup --wipe %BUILD_DIR% %SETUP_ARGS%"
) else (
  "%BASH%" -lc "export PATH=/mingw64/bin:/usr/bin:$PATH; cd '%REPO_UNIX%' && meson setup %BUILD_DIR% %SETUP_ARGS%"
)
if errorlevel 1 exit /b %ERRORLEVEL%

"%BASH%" -lc "export PATH=/mingw64/bin:/usr/bin:$PATH; cd '%REPO_UNIX%' && meson compile -C %BUILD_DIR%"
if errorlevel 1 exit /b %ERRORLEVEL%

echo Done.
endlocal
