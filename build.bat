@echo off
rem Local build script (64-bit MinGW-w64 GCC on Windows).
rem Compiler selection: CC env var > ..\tools\w64devkit\bin\cc.exe > gcc on PATH.
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "OUT=%ROOT%build"
if not exist "%OUT%" mkdir "%OUT%"

if not defined CC (
  if exist "%ROOT%..\tools\w64devkit\bin\cc.exe" (
    set "CC=%ROOT%..\tools\w64devkit\bin\cc.exe"
    set "PATH=%ROOT%..\tools\w64devkit\bin;%PATH%"
  ) else (
    set "CC=gcc"
  )
)
echo Using compiler: %CC%

if not exist "%ROOT%src\assets_bmppack.c" (
  echo ERROR: src\assets_bmppack.c is missing.
  echo This file is generated from your own copy of the game's BMPPACK resource
  echo and is not included in the repository for copyright reasons.
  echo See README.md, section "Building locally".
  exit /b 1
)

echo [1/3] compiling pack inspector...
"%CC%" -O2 -Wall -Wextra -std=c99 -D__USE_MINGW_ANSI_STDIO=1 -o "%OUT%\maspack_view.exe" "%ROOT%tools\maspack_view.c"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)

echo [2/3] compiling AirXonix...
"%CC%" -O2 -Wall -Wextra -std=c99 -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0600 -I"%ROOT%include" -o "%OUT%\airx_boot.exe" "%ROOT%src\boot.c" "%ROOT%src\data_packs.c" "%ROOT%src\settings.c" "%ROOT%src\input.c" "%ROOT%src\menu_wheel.c" "%ROOT%src\highscore.c" "%ROOT%src\atlas.c" "%ROOT%src\mesh.c" "%ROOT%src\render3d.c" "%ROOT%src\text.c" "%ROOT%src\sound.c" "%ROOT%src\assets_bmppack.c" "%ROOT%src\shim\log.c" "%ROOT%src\shim\resfile.c" "%ROOT%src\shim\window.c" "%ROOT%src\wheel_mesh.c" "%ROOT%src\gameinf.c" "%ROOT%src\options.c" "%ROOT%src\controls.c" "%ROOT%src\info.c" "%ROOT%src\sky.c" "%ROOT%src\game.c" "%ROOT%src\campaign.c" -lgdi32 -lwinmm
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)

echo [3/3] boot smoke test...
set "BIN=%ROOT%..\analysis\assets\bin"
set "MUS=%ROOT%..\original\music"
if not exist "%BIN%" (
  echo Assets not found at "%BIN%" - skipping boot smoke test ^(compile check only^).
  echo BUILD OK
  exit /b 0
)
if not exist "%MUS%" (
  echo Music directory not found at "%MUS%" - skipping boot smoke test ^(compile check only^).
  echo BUILD OK
  exit /b 0
)
set "AIRX_BOOT_SMOKE=1"
pushd "%OUT%"
"airx_boot.exe" "%BIN%" "%MUS%"
set "RC=%ERRORLEVEL%"
popd
set "AIRX_BOOT_SMOKE="
if not "%RC%"=="0" (
  echo BOOT SMOKE FAILED
  exit /b 1
)
echo BOOT OK
exit /b 0
