@echo off
rem Build the Emscripten/WebAssembly version of AirXonix.
rem Requires the Emscripten SDK (emcc on PATH, or set EMSDK to the emsdk folder).
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "OUT=%ROOT%dist"
where emcc >nul 2>nul
if errorlevel 1 (
  if defined EMSDK (
    if exist "%EMSDK%\emsdk_env.bat" call "%EMSDK%\emsdk_env.bat" >nul 2>nul
  )
)
where emcc >nul 2>nul
if errorlevel 1 (
  echo ERROR: emcc not found. Install/activate emsdk and add emcc to PATH first.
  exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"
pushd "%ROOT%"
call emcc -O2 -Wall -Wextra -std=c99 -Iinclude ^
  src/boot.c src/data_packs.c src/settings.c src/input.c src/menu_wheel.c ^
  src/highscore.c src/atlas.c src/mesh.c src/render3d.c src/text.c src/sound.c ^
  src/assets_bmppack.c src/shim/log.c src/shim/resfile.c src/shim/window.c ^
  src/wheel_mesh.c src/gameinf.c src/options.c src/controls.c src/info.c ^
  src/sky.c src/game.c src/campaign.c ^
  -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=65536 -sSTACK_SIZE=1048576 ^
  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=134217728 -sMAXIMUM_MEMORY=536870912 ^
  -sEXPORTED_FUNCTIONS=_main,_web_key_down,_web_key_up,_web_release_keys,_web_cycle_resolution,_web_toggle_fullscreen,_WebAudio_Fill ^
  -sENVIRONMENT=web ^
  --preload-file assets@/assets ^
  -o "%OUT%\airxonix.js"
if errorlevel 1 (
  popd
  echo WASM BUILD FAILED
  exit /b 1
)
copy /Y "%ROOT%web\index.html" "%OUT%\index.html" >nul
popd
echo WASM BUILD OK - output in "%OUT%"
echo Serve it with: python -m http.server -d "%OUT%" 8080
exit /b 0
