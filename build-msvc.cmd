@echo off
setlocal EnableDelayedExpansion

:: Usage: build-msvc.cmd [release]
:: If 'release' is passed, configures and builds a release build and packages it.

if "%1"=="release" (
  set BUILD_DIR=build-vcpkg-release
  set SETUP_ARGS=--buildtype=release -Ddebug_asserts=false -Dmovies=false -Db_sanitize=none
  set SDL_DLL=.tools\vcpkg\installed\x64-windows\bin\SDL2.dll
) else (
  set BUILD_DIR=build-vcpkg
  set SETUP_ARGS=-Dmovies=false -Db_sanitize=none
  set SDL_DLL=.tools\vcpkg\installed\x64-windows\debug\bin\SDL2d.dll
)

:: Ensure vcpkg is present and SDL2 installed
if not exist ".tools\vcpkg\vcpkg.exe" (
  echo vcpkg not found in .tools\vcpkg; cloning and bootstrapping...
  git clone https://github.com/microsoft/vcpkg .tools\vcpkg || goto :EOF
  .tools\vcpkg\bootstrap-vcpkg.bat || goto :EOF
  .tools\vcpkg\vcpkg.exe install sdl2:x64-windows || goto :EOF
)

if not exist ".tools\bin" mkdir ".tools\bin"
if not exist ".tools\bin\flex.cmd" (
  for /f "delims=" %%F in ('where.exe win_flex 2^>nul') do (
    > ".tools\bin\flex.cmd" echo @"%%F" %%*
    goto :flex_wrapper_done
  )
)
:flex_wrapper_done

if not exist ".tools\bin\bison.cmd" (
  for /f "delims=" %%B in ('where.exe win_bison 2^>nul') do (
    > ".tools\bin\bison.cmd" echo @"%%B" %%*
    goto :bison_wrapper_done
  )
)
:bison_wrapper_done

echo Configuring Meson and building in %BUILD_DIR%...

set CMAKE_BIN=
for /d %%D in (.tools\vcpkg\downloads\tools\cmake-*-windows\cmake-*-windows-x86_64) do set "CMAKE_BIN=%%~fD\bin"

call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b %ERRORLEVEL%

set "PATH=%APPDATA%\Python\Python314\Scripts;%CD%\.tools\bin;%CMAKE_BIN%;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "CMAKE_PREFIX_PATH=%CD%\.tools\vcpkg\installed\x64-windows"

if exist "%BUILD_DIR%\meson-info" (
  meson.exe setup --reconfigure %BUILD_DIR% %SETUP_ARGS%
) else if exist "%BUILD_DIR%" (
  meson.exe setup --wipe %BUILD_DIR% %SETUP_ARGS%
) else (
  meson.exe setup %BUILD_DIR% %SETUP_ARGS%
)
if errorlevel 1 exit /b %ERRORLEVEL%

meson.exe compile -C %BUILD_DIR%
if errorlevel 1 exit /b %ERRORLEVEL%

:: If release, create a zip that contains the exe and the SDL2 DLL from vcpkg
if "%1"=="release" (
  if exist "%BUILD_DIR%\homeworld.exe" (
    powershell -NoProfile -Command "Compress-Archive -Path '%BUILD_DIR%\homeworld.exe','%SDL_DLL' -DestinationPath '%BUILD_DIR%.zip' -Force; Write-Output 'ZIPPED %BUILD_DIR%.zip'"
  ) else (
    echo Release exe not found in %BUILD_DIR%
  )
)

echo Done.
endlocal
