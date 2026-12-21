#!/usr/bin/env bash
# Build the Emscripten/WebAssembly version of AirXonix.
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
OUT="$ROOT/dist"
cd "$ROOT"
mkdir -p "$OUT"
emcc -O2 -Wall -Wextra -std=c99 -Iinclude \
  src/boot.c src/data_packs.c src/settings.c src/input.c src/menu_wheel.c \
  src/highscore.c src/atlas.c src/mesh.c src/render3d.c src/text.c src/sound.c \
  src/assets_bmppack.c src/shim/log.c src/shim/resfile.c src/shim/window.c \
  src/wheel_mesh.c src/gameinf.c src/options.c src/controls.c src/info.c \
  src/sky.c src/game.c src/campaign.c \
  -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=65536 -sSTACK_SIZE=1048576 \
  -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=134217728 -sMAXIMUM_MEMORY=536870912 \
  -sEXPORTED_FUNCTIONS=_main,_web_key_down,_web_key_up,_web_release_keys,_web_cycle_resolution,_web_toggle_fullscreen,_WebAudio_Fill \
  -sENVIRONMENT=web \
  --preload-file assets@/assets \
  -o "$OUT/airxonix.js"
cp "$ROOT/web/index.html" "$OUT/index.html"
echo "WASM BUILD OK - output in $OUT"
echo "Serve it with: python -m http.server -d \"$OUT\" 8080"
